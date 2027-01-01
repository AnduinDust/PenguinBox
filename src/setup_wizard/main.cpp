/**
 * PenguinBox.SetupWizard - 纯原生 C++20 Win32 便携式自解压释放向导（x64 /MT 零依赖）。
 *
 * 特点：
 * - 不依赖 .NET Framework、不依赖 VC++ 运行库、不依赖 WebView2，在 Win10 20H2 / Server 2022 / Win11 甚至 WinPE 均可运行；
 * - 从同级目录读取标准 manifest.json 与 package.zip；
 * - 默认释放路径从 manifest 读取（默认 C:\Program Files\PenguinBox），用户可自定义选择目录；
 * - 若释放时目标文件夹已存在，弹窗提醒用户确认是否覆盖释放；若路径不存在，自动生成不存在的各级文件夹；
 * - 智能权限处理：释放到受 UAC 保护的目录（如 C:\Program Files\PenguinBox）时，自动提示并提权子进程完成文件释放，
 *   父进程等待期间保活 IExpress 临时解压目录，完成后仍由原登录用户身份创建桌面/开始菜单快捷方式并启动主程序。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "nlohmann/json.hpp"
#include "common/AppVersion.h"
#include "common/StringUtil.h"
#include "common/ZipHelper.h"

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {

constexpr int kIdEditPath = 1001;
constexpr int kIdBtnBrowse = 1002;
constexpr int kIdChkDesktop = 1003;
constexpr int kIdChkStartMenu = 1004;
constexpr int kIdProgress = 1005;
constexpr int kIdStatus = 1006;
constexpr int kIdBtnExtract = 1007;
constexpr int kIdBtnClose = 1008;

constexpr UINT WM_WIZARD_PROGRESS = WM_APP + 10;
constexpr UINT WM_WIZARD_DONE = WM_APP + 11;
constexpr UINT WM_WIZARD_NEED_ELEVATION = WM_APP + 12;

struct PackageManifest {
    std::wstring appName = L"PenguinBox";
    std::wstring appVersion = pbox::AppVersion::kCurrentW;
    std::wstring exeRelPath = L"PenguinBox.exe";
    std::wstring defaultExtractPath = L"C:\\Program Files\\PenguinBox";
    bool desktopByDefault = true;
    bool startMenuByDefault = true;
};

struct WizardState {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;
    HWND hEditPath = nullptr;
    HWND hBtnBrowse = nullptr;
    HWND hChkDesktop = nullptr;
    HWND hChkStartMenu = nullptr;
    HWND hProgress = nullptr;
    HWND hStatus = nullptr;
    HWND hBtnExtract = nullptr;
    HWND hBtnClose = nullptr;
    HFONT hFont = nullptr;
    HFONT hTitleFont = nullptr;
    HFONT hSmallFont = nullptr;
    HICON hAppIcon = nullptr;
    HICON hHeaderIcon = nullptr;
    HBRUSH hBgBrush = nullptr;

    // 提权子进程纯释放模式参数
    bool elevatedChildMode = false;
    fs::path elevatedErrFile;
    int childExitCode = 0;

    fs::path selfExePath;
    fs::path archivePath;
    PackageManifest manifest;
    std::map<std::string, std::wstring> text;

    std::atomic<bool> extracting{ false };
    std::thread worker;
    std::wstring lastTargetDir;
    bool pendingDesktop = true;
    bool pendingStartMenu = true;
    bool lastSuccess = false;
    bool lastPermError = false;
    std::wstring lastErrorMsg;

    std::mutex progMtx;
    int lastPercent = 0;
    std::wstring lastProgressText;
};

WizardState g_state;

const std::wstring& T(const std::string& key) {
    static const std::wstring kEmpty;
    auto it = g_state.text.find(key);
    return it != g_state.text.end() ? it->second : kEmpty;
}

/// 判断当前进程是否已具备管理员权限令牌。
bool IsCurrentProcessElevated() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) return false;
    TOKEN_ELEVATION elev{};
    DWORD sz = sizeof(elev);
    bool elevated = false;
    if (GetTokenInformation(hToken, TokenElevation, &elev, sizeof(elev), &sz)) {
        elevated = (elev.TokenIsElevated != 0);
    }
    CloseHandle(hToken);
    return elevated;
}

/// 按当前 Windows 系统界面语言初始化简中 / 繁中 / 英语三套文案（未匹配时回退英语）。
void InitLocalizedText() {
    LANGID langId = GetUserDefaultUILanguage();
    WORD primary = PRIMARYLANGID(langId);
    WORD sub = SUBLANGID(langId);

    if (primary == LANG_CHINESE && (sub == SUBLANG_CHINESE_SIMPLIFIED || sub == SUBLANG_CHINESE_SINGAPORE)) {
        g_state.text = {
            {"title", L"{0} v{1} 便携式释放程序"},
            {"subtitle", L"纯净便携释放，不写入系统注册表与多余服务"},
            {"target_label", L"目标释放路径："},
            {"browse", L"浏览..."},
            {"desktop_cb", L"在当前用户桌面创建快捷方式"},
            {"startmenu_cb", L"在开始菜单创建快捷方式"},
            {"notice", L"本工具箱安装时仅向目标路径释放文件，并按勾选创建桌面/开始菜单快捷方式；\n删除上述文件与快捷方式即可完全从本机移除。"},
            {"ready", L"准备就绪，点击「开始释放」即可解压。"},
            {"start", L"开始释放"},
            {"close", L"关闭"},
            {"err_title", L"提示"},
            {"err_empty", L"请先指定有效的目标释放路径。"},
            {"confirm_title", L"文件夹已存在"},
            {"confirm_overwrite", L"目标文件夹已存在：\n{0}\n\n是否覆盖释放其中的同名文件？"},
            {"elevate_title", L"需要管理员权限"},
            {"elevate_prompt", L"目标目录受系统权限保护，需要管理员权限才能写入：\n{0}\n\n是否立即以管理员身份继续释放？"},
            {"elevating", L"正在通过管理员权限释放文件，请稍候..."},
            {"extracting", L"正在释放 ({0}/{1})：{2}"},
            {"done", L"释放完成！"},
            {"done_title", L"释放完成"},
            {"success_msg", L"已成功将 PenguinBox 释放至：\n{0}\n\n是否立即启动 PenguinBox？"},
            {"err_perm", L"向目标目录写入权限不足：\n{0}\n\n请右键选择「以管理员身份运行」本释放程序，或改选其他可写入目录。"},
            {"err_in_use", L"无法覆盖目标文件，可能正被正在运行的 PenguinBox 占用。\n请先关闭已打开的 PenguinBox 后重试。\n\n明细：{0}"},
            {"err_fail", L"释放过程中发生错误：\n{0}"}
        };
    } else if (primary == LANG_CHINESE) {
        g_state.text = {
            {"title", L"{0} v{1} 可攜式釋放程式"},
            {"subtitle", L"純淨可攜釋放，不寫入系統登錄檔與多餘服務"},
            {"target_label", L"目標釋放路徑："},
            {"browse", L"瀏覽..."},
            {"desktop_cb", L"在目前使用者桌面建立捷徑"},
            {"startmenu_cb", L"在開始功能表建立捷徑"},
            {"notice", L"本工具箱安裝時僅向目標路徑釋放檔案，並依勾選建立桌面/開始功能表捷徑；\n刪除上述檔案與捷徑即可完全從本機移除。"},
            {"ready", L"準備就緒，點擊「開始釋放」即可解壓。"},
            {"start", L"開始釋放"},
            {"close", L"關閉"},
            {"err_title", L"提示"},
            {"err_empty", L"請先指定有效的目標釋放路徑。"},
            {"confirm_title", L"資料夾已存在"},
            {"confirm_overwrite", L"目標資料夾已存在：\n{0}\n\n是否覆蓋釋放其中的同名檔案？"},
            {"elevate_title", L"需要系統管理員權限"},
            {"elevate_prompt", L"目標資料夾受系統權限保護，需要系統管理員權限才能寫入：\n{0}\n\n是否立即以系統管理員身分繼續釋放？"},
            {"elevating", L"正在透過系統管理員權限釋放檔案，請稍候..."},
            {"extracting", L"正在釋放 ({0}/{1})：{2}"},
            {"done", L"釋放完成！"},
            {"done_title", L"釋放完成"},
            {"success_msg", L"已成功將 PenguinBox 釋放至：\n{0}\n\n是否立即啟動 PenguinBox？"},
            {"err_perm", L"向目標資料夾寫入權限不足：\n{0}\n\n請右鍵選擇「以系統管理員身分執行」本程式，或改選其他可寫入資料夾。"},
            {"err_in_use", L"無法覆蓋目標檔案，可能正被執行中的 PenguinBox 佔用。\n請先關閉已開啟的 PenguinBox 後重試。\n\n明細：{0}"},
            {"err_fail", L"釋放過程中發生錯誤：\n{0}"}
        };
    } else {
        g_state.text = {
            {"title", L"{0} v{1} Portable Extractor"},
            {"subtitle", L"Clean portable extraction with zero registry or service footprint"},
            {"target_label", L"Target Extraction Folder:"},
            {"browse", L"Browse..."},
            {"desktop_cb", L"Create Desktop shortcut (current user)"},
            {"startmenu_cb", L"Create Start Menu shortcut"},
            {"notice", L"Installation ONLY extracts files to the target folder and creates selected shortcuts.\nDeleting them completely removes PenguinBox from this computer."},
            {"ready", L"Ready. Click Extract to continue."},
            {"start", L"Extract"},
            {"close", L"Close"},
            {"err_title", L"Notice"},
            {"err_empty", L"Please enter a valid target extraction path."},
            {"confirm_title", L"Folder Already Exists"},
            {"confirm_overwrite", L"The target folder already exists:\n{0}\n\nDo you want to overwrite existing files?"},
            {"elevate_title", L"Administrator Permission Required"},
            {"elevate_prompt", L"The target folder is protected and requires Administrator privileges:\n{0}\n\nContinue with Administrator elevation?"},
            {"elevating", L"Extracting with Administrator privileges, please wait..."},
            {"extracting", L"Extracting ({0}/{1}): {2}"},
            {"done", L"Extraction complete!"},
            {"done_title", L"Completed"},
            {"success_msg", L"PenguinBox has been extracted to:\n{0}\n\nLaunch PenguinBox now?"},
            {"err_perm", L"Access denied writing to:\n{0}\n\nPlease run as Administrator, or choose a user-writable folder."},
            {"err_in_use", L"Cannot overwrite a file because it is currently in use.\nPlease close any running PenguinBox window and try again.\n\nDetails: {0}"},
            {"err_fail", L"Extraction failed:\n{0}"}
        };
    }
}

/// 读取打包时随附的 manifest.json 元数据配置。
PackageManifest LoadManifest(const fs::path& path) {
    PackageManifest m{};
    try {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs) return m;
        auto j = nlohmann::json::parse(ifs);
        if (j.contains("AppName") && j["AppName"].is_string()) m.appName = pbox::str::Utf8ToWide(j["AppName"]);
        if (j.contains("AppVersion") && j["AppVersion"].is_string()) m.appVersion = pbox::str::Utf8ToWide(j["AppVersion"]);
        if (j.contains("ExecutableRelativePath") && j["ExecutableRelativePath"].is_string()) m.exeRelPath = pbox::str::Utf8ToWide(j["ExecutableRelativePath"]);
        if (j.contains("DefaultExtractPath") && j["DefaultExtractPath"].is_string()) m.defaultExtractPath = pbox::str::Utf8ToWide(j["DefaultExtractPath"]);
        if (j.contains("CreateDesktopShortcutByDefault") && j["CreateDesktopShortcutByDefault"].is_boolean()) m.desktopByDefault = j["CreateDesktopShortcutByDefault"];
        if (j.contains("CreateStartMenuShortcutByDefault") && j["CreateStartMenuShortcutByDefault"].is_boolean()) m.startMenuByDefault = j["CreateStartMenuShortcutByDefault"];
    } catch (...) {}
    return m;
}

/// 获取当前用户的桌面或开始菜单程序路径。
std::wstring GetKnownFolder(REFKNOWNFOLDERID fid) {
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(fid, 0, nullptr, &raw)) && raw) {
        out = raw;
        CoTaskMemFree(raw);
    }
    return out;
}

/// 通过原生 COM IShellLinkW + IPersistFile 创建标准 Windows .lnk 快捷方式。
bool CreateShortcutLink(const fs::path& lnkPath, const fs::path& targetExe, const fs::path& workDir, const std::wstring& desc) {
    std::error_code ec;
    fs::create_directories(lnkPath.parent_path(), ec);

    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        return false;
    }

    link->SetPath(targetExe.c_str());
    link->SetWorkingDirectory(workDir.c_str());
    link->SetDescription(desc.c_str());
    link->SetIconLocation(targetExe.c_str(), 0);

    ComPtr<IPersistFile> pf;
    if (FAILED(link.As(&pf))) return false;
    return SUCCEEDED(pf->Save(lnkPath.c_str(), TRUE));
}

/// 仅按勾选在当前登录用户桌面及开始菜单创建快捷方式（始终由原始非提权登录用户执行）。
void CreateRequestedShortcuts(const fs::path& targetDir, bool createDesktop, bool createStartMenu) {
    fs::path targetExe = targetDir / pbox::str::ReplaceAll(g_state.manifest.exeRelPath, L"/", L"\\");
    std::error_code fEc;
    if (!fs::exists(targetExe, fEc)) return;

    std::wstring linkName = g_state.manifest.appName + L".lnk";
    if (createDesktop) {
        std::wstring desk = GetKnownFolder(FOLDERID_Desktop);
        if (!desk.empty()) {
            CreateShortcutLink(fs::path(desk) / linkName, targetExe, targetDir, g_state.manifest.appName);
        }
    }
    if (createStartMenu) {
        std::wstring progs = GetKnownFolder(FOLDERID_Programs);
        if (!progs.empty()) {
            CreateShortcutLink(fs::path(progs) / linkName, targetExe, targetDir, g_state.manifest.appName);
        }
    }
}

/// 弹出 Win10/11 现代原生文件夹选择对话框（IFileOpenDialog + FOS_PICKFOLDERS）。
std::wstring BrowseFolderModern(HWND owner, const std::wstring& initial) {
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        return {};
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);

    if (!initial.empty() && fs::exists(initial)) {
        ComPtr<IShellItem> initItem;
        if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&initItem)))) {
            dlg->SetFolder(initItem.Get());
        }
    }

    if (SUCCEEDED(dlg->Show(owner))) {
        ComPtr<IShellItem> res;
        if (SUCCEEDED(dlg->GetResult(&res))) {
            PWSTR psz = nullptr;
            if (SUCCEEDED(res->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                std::wstring out = psz;
                CoTaskMemFree(psz);
                return out;
            }
        }
    }
    return {};
}

void SetControlsEnabled(bool enabled) {
    BOOL e = enabled ? TRUE : FALSE;
    if (g_state.hEditPath) EnableWindow(g_state.hEditPath, e);
    if (g_state.hBtnBrowse) EnableWindow(g_state.hBtnBrowse, e);
    if (g_state.hChkDesktop) EnableWindow(g_state.hChkDesktop, e);
    if (g_state.hChkStartMenu) EnableWindow(g_state.hChkStartMenu, e);
    if (g_state.hBtnExtract) EnableWindow(g_state.hBtnExtract, e);
    if (g_state.hBtnClose) EnableWindow(g_state.hBtnClose, e);
}

int ScalePx(int v, UINT dpi) { return MulDiv(v, static_cast<int>(dpi), 96); }

/// 精准探测目标目录创建与写入权限，彻底避免 create_directories 权限失败后误报 Win32 error 3。
bool EnsureTargetWritable(const fs::path& targetDir, bool& outAccessDenied, std::wstring& outErr) {
    outAccessDenied = false;
    outErr.clear();

    std::error_code mkEc;
    fs::create_directories(targetDir, mkEc);
    if (mkEc) {
        if (mkEc.value() == ERROR_ACCESS_DENIED || mkEc == std::errc::permission_denied) {
            outAccessDenied = true;
            return false;
        }
        // 某些情况下检查最近存在的父目录是否拒绝写入（例如 C:\Program Files\a\b）
        fs::path ancestor = targetDir;
        std::error_code exEc;
        while (!ancestor.empty() && !fs::exists(ancestor, exEc)) {
            fs::path p = ancestor.parent_path();
            if (p == ancestor) break;
            ancestor = p;
        }
        if (!ancestor.empty() && fs::exists(ancestor, exEc)) {
            fs::path ancProbe = ancestor / (L".pbox_perm_" + pbox::str::GenerateGuidHex() + L".tmp");
            HANDLE hAnc = CreateFileW(ancProbe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            if (hAnc == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED) {
                outAccessDenied = true;
                return false;
            }
            if (hAnc != INVALID_HANDLE_VALUE) CloseHandle(hAnc);
        }
        outErr = L"Cannot create target directory (Win32 error " + std::to_wstring(mkEc.value()) + L").";
        return false;
    }

    fs::path probe = targetDir / (L".pbox_probe_" + pbox::str::GenerateGuidHex() + L".tmp");
    HANDLE hProbe = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (hProbe == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            outAccessDenied = true;
            return false;
        }
        outErr = L"Unable to write to target directory (Win32 error " + std::to_wstring(err) + L").";
        return false;
    }
    CloseHandle(hProbe);
    return true;
}

void UpdateProgressSafe(int pct, const std::wstring& statusText) {
    {
        std::lock_guard<std::mutex> lk(g_state.progMtx);
        g_state.lastPercent = pct;
        g_state.lastProgressText = statusText;
    }
    if (g_state.hwnd && IsWindow(g_state.hwnd)) {
        PostMessageW(g_state.hwnd, WM_WIZARD_PROGRESS, 0, 0);
    }
}

/// 执行本地解压任务（普通模式与提权子进程模式共用）。
void RunDirectExtractionWorker(const fs::path& targetDir, bool createDesktop, bool createStartMenu, bool isElevatedChild) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    g_state.lastSuccess = false;
    g_state.lastPermError = false;
    g_state.lastErrorMsg.clear();

    bool permDenied = false;
    std::wstring writeErr;
    if (!EnsureTargetWritable(targetDir, permDenied, writeErr)) {
        if (permDenied && !isElevatedChild && !IsCurrentProcessElevated()) {
            // 通知主 UI 线程弹出 UAC 提权确认
            CoUninitialize();
            PostMessageW(g_state.hwnd, WM_WIZARD_NEED_ELEVATION, 0, 0);
            return;
        }
        g_state.lastPermError = permDenied;
        g_state.lastErrorMsg = writeErr;
        CoUninitialize();
        PostMessageW(g_state.hwnd, WM_WIZARD_DONE, 0, 0);
        return;
    }

    auto exRes = pbox::zip::ExtractZipToDirectory(
        g_state.archivePath,
        targetDir,
        [](const pbox::zip::ZipProgress& prog) {
            int pct = prog.totalFiles > 0 ? std::min(96, (prog.processedFiles * 100) / prog.totalFiles) : 96;
            std::wstring txt = pbox::str::FormatPlaceholders(
                T("extracting"),
                { std::to_wstring(prog.processedFiles), std::to_wstring(prog.totalFiles), prog.currentFile });
            UpdateProgressSafe(pct, txt);
        });

    if (!exRes.success) {
        if (exRes.sharingViolation) {
            g_state.lastErrorMsg = pbox::str::FormatPlaceholders(T("err_in_use"), { exRes.errorMessage });
        } else {
            g_state.lastErrorMsg = exRes.errorMessage;
        }
        CoUninitialize();
        PostMessageW(g_state.hwnd, WM_WIZARD_DONE, 0, 0);
        return;
    }

    if (!isElevatedChild) {
        CreateRequestedShortcuts(targetDir, createDesktop, createStartMenu);
        fs::path targetExe = targetDir / pbox::str::ReplaceAll(g_state.manifest.exeRelPath, L"/", L"\\");
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSH, targetExe.c_str(), nullptr);
        SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW, targetDir.c_str(), nullptr);
    }

    g_state.lastSuccess = true;
    CoUninitialize();
    PostMessageW(g_state.hwnd, WM_WIZARD_DONE, 0, 0);
}

void StartExtraction() {
    if (g_state.extracting.load()) return;

    int len = GetWindowTextLengthW(g_state.hEditPath);
    std::wstring rawPath(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(g_state.hEditPath, rawPath.data(), len + 1);
    rawPath.resize(static_cast<size_t>(len));
    rawPath = pbox::str::Trim(rawPath);

    if (rawPath.empty()) {
        MessageBoxW(g_state.hwnd, T("err_empty").c_str(), T("err_title").c_str(), MB_OK | MB_ICONWARNING);
        return;
    }

    fs::path targetDir = fs::path(rawPath).lexically_normal();

    // 规则：若释放时目标文件夹已存在，必须弹窗提醒用户是否覆盖释放
    std::error_code ec;
    if (fs::exists(targetDir, ec)) {
        std::wstring msg = pbox::str::FormatPlaceholders(T("confirm_overwrite"), { targetDir.wstring() });
        if (MessageBoxW(g_state.hwnd, msg.c_str(), T("confirm_title").c_str(), MB_YESNO | MB_ICONQUESTION) != IDYES) {
            return;
        }
    }

    bool createDesktop = (SendMessageW(g_state.hChkDesktop, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool createStartMenu = (SendMessageW(g_state.hChkStartMenu, BM_GETCHECK, 0, 0) == BST_CHECKED);

    g_state.extracting.store(true);
    g_state.lastTargetDir = targetDir.wstring();
    g_state.pendingDesktop = createDesktop;
    g_state.pendingStartMenu = createStartMenu;
    SetControlsEnabled(false);
    SendMessageW(g_state.hProgress, PBM_SETPOS, 0, 0);

    if (g_state.worker.joinable()) g_state.worker.join();
    g_state.worker = std::thread([targetDir, createDesktop, createStartMenu]() {
        RunDirectExtractionWorker(targetDir, createDesktop, createStartMenu, false);
    });
}

/// 发起管理员提权子进程释放，并由父进程保持等待直至完成（防止 IExpress 提前清理 package.zip）。
void LaunchElevatedChildAndWait() {
    std::wstring prompt = pbox::str::FormatPlaceholders(T("elevate_prompt"), { g_state.lastTargetDir });
    if (MessageBoxW(g_state.hwnd, prompt.c_str(), T("elevate_title").c_str(), MB_YESNO | MB_ICONWARNING) != IDYES) {
        g_state.extracting.store(false);
        SetControlsEnabled(true);
        SetWindowTextW(g_state.hStatus, T("ready").c_str());
        return;
    }

    wchar_t tmpDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmpDir);
    fs::path errFile = fs::path(tmpDir) / (L"pbox_elev_err_" + pbox::str::GenerateGuidHex() + L".txt");

    std::wstring args = L"--elevated-extract \"" + g_state.archivePath.wstring() + L"\" \"" +
                        g_state.lastTargetDir + L"\" \"" + errFile.wstring() + L"\"";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = g_state.hwnd;
    sei.lpVerb = L"runas";
    sei.lpFile = g_state.selfExePath.c_str();
    sei.lpParameters = args.c_str();
    sei.lpDirectory = g_state.selfExePath.parent_path().c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        DWORD err = GetLastError();
        g_state.extracting.store(false);
        SetControlsEnabled(true);
        SetWindowTextW(g_state.hStatus, T("ready").c_str());
        if (err != ERROR_CANCELLED) {
            std::wstring notice = pbox::str::FormatPlaceholders(T("err_perm"), { g_state.lastTargetDir });
            MessageBoxW(g_state.hwnd, notice.c_str(), T("err_title").c_str(), MB_OK | MB_ICONWARNING);
        }
        return;
    }

    // 隐藏父窗口避免双窗口重叠，后台线程等待提权子进程完成以保活 IExpress 临时目录
    ShowWindow(g_state.hwnd, SW_HIDE);
    SetWindowTextW(g_state.hStatus, T("elevating").c_str());

    HANDLE hChild = sei.hProcess;
    fs::path targetDir(g_state.lastTargetDir);
    bool wantDesk = g_state.pendingDesktop;
    bool wantStart = g_state.pendingStartMenu;

    if (g_state.worker.joinable()) g_state.worker.join();
    g_state.worker = std::thread([hChild, errFile, targetDir, wantDesk, wantStart]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        WaitForSingleObject(hChild, INFINITE);
        DWORD exitCode = 1;
        GetExitCodeProcess(hChild, &exitCode);
        CloseHandle(hChild);

        g_state.lastSuccess = false;
        g_state.lastPermError = false;
        g_state.lastErrorMsg.clear();

        if (exitCode == 0) {
            // 始终由原非提权登录用户创建桌面与开始菜单快捷方式，确保快捷方式落到正确用户目录
            CreateRequestedShortcuts(targetDir, wantDesk, wantStart);
            fs::path targetExe = targetDir / pbox::str::ReplaceAll(g_state.manifest.exeRelPath, L"/", L"\\");
            SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSH, targetExe.c_str(), nullptr);
            SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW, targetDir.c_str(), nullptr);
            g_state.lastSuccess = true;
        } else {
            std::ifstream ifs(errFile, std::ios::binary);
            if (ifs) {
                std::string utf8((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                g_state.lastErrorMsg = pbox::str::Utf8ToWide(utf8);
            }
            if (g_state.lastErrorMsg.empty()) {
                g_state.lastErrorMsg = L"Elevated extraction failed (exit code " + std::to_wstring(exitCode) + L").";
            }
        }
        std::error_code ec;
        fs::remove(errFile, ec);

        CoUninitialize();
        PostMessageW(g_state.hwnd, WM_WIZARD_DONE, 1, 0); // wp=1 表示需先恢复父窗口可见
    });
}

LRESULT CALLBACK WizardWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_state.hwnd = hwnd;
            UINT dpi = GetDpiForWindow(hwnd);
            auto S = [dpi](int v) { return ScalePx(v, dpi); };

            g_state.hBgBrush = CreateSolidBrush(RGB(244, 247, 251));
            int hdrIconPx = S(44);
            g_state.hHeaderIcon = static_cast<HICON>(LoadImageW(
                g_state.hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, hdrIconPx, hdrIconPx, LR_DEFAULTCOLOR));
            g_state.hFont = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
            g_state.hTitleFont = CreateFontW(-S(19), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
            g_state.hSmallFont = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

            auto makeCtrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle, int x, int y, int w, int h, int id, HFONT font) {
                HWND c = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                    S(x), S(y), S(w), S(h), hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_state.hInst, nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
                return c;
            };

            // 头部标题
            std::wstring hdr = g_state.manifest.appName + L" v" + g_state.manifest.appVersion;
            makeCtrl(L"STATIC", hdr.c_str(), SS_LEFT, 0, 74, 14, 420, 26, 0, g_state.hTitleFont);
            makeCtrl(L"STATIC", T("subtitle").c_str(), SS_LEFT, 0, 75, 42, 425, 20, 0, g_state.hSmallFont);

            if (g_state.elevatedChildMode) {
                // 提权子进程精简进度界面：自动开始释放，释放结束自动退出返回父进程
                makeCtrl(L"STATIC", (T("target_label") + L" " + g_state.lastTargetDir).c_str(),
                    SS_LEFT | SS_PATHELLIPSIS, 0, 22, 86, 476, 22, 0, g_state.hFont);
                g_state.hProgress = makeCtrl(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, 22, 118, 476, 20, kIdProgress, g_state.hFont);
                SendMessageW(g_state.hProgress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
                g_state.hStatus = makeCtrl(L"STATIC", T("elevating").c_str(), SS_LEFT | SS_PATHELLIPSIS, 0, 22, 146, 476, 22, kIdStatus, g_state.hSmallFont);

                g_state.extracting.store(true);
                fs::path targetDir(g_state.lastTargetDir);
                g_state.worker = std::thread([targetDir]() {
                    RunDirectExtractionWorker(targetDir, false, false, true);
                });
                return 0;
            }

            // 目标路径
            makeCtrl(L"STATIC", T("target_label").c_str(), SS_LEFT, 0, 22, 82, 470, 20, 0, g_state.hFont);
            g_state.hEditPath = makeCtrl(L"EDIT", g_state.manifest.defaultExtractPath.c_str(),
                ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 22, 106, 382, 26, kIdEditPath, g_state.hFont);
            g_state.hBtnBrowse = makeCtrl(L"BUTTON", T("browse").c_str(),
                BS_PUSHBUTTON | WS_TABSTOP, 0, 412, 105, 86, 28, kIdBtnBrowse, g_state.hFont);

            // 快捷方式选项
            g_state.hChkDesktop = makeCtrl(L"BUTTON", T("desktop_cb").c_str(),
                BS_AUTOCHECKBOX | WS_TABSTOP, 0, 24, 148, 460, 22, kIdChkDesktop, g_state.hFont);
            SendMessageW(g_state.hChkDesktop, BM_SETCHECK, g_state.manifest.desktopByDefault ? BST_CHECKED : BST_UNCHECKED, 0);

            g_state.hChkStartMenu = makeCtrl(L"BUTTON", T("startmenu_cb").c_str(),
                BS_AUTOCHECKBOX | WS_TABSTOP, 0, 24, 176, 460, 22, kIdChkStartMenu, g_state.hFont);
            SendMessageW(g_state.hChkStartMenu, BM_SETCHECK, g_state.manifest.startMenuByDefault ? BST_CHECKED : BST_UNCHECKED, 0);

            // 纯净卸载声明
            makeCtrl(L"STATIC", T("notice").c_str(), SS_LEFT, 0, 22, 210, 476, 44, 0, g_state.hSmallFont);

            // 进度条与状态栏
            g_state.hProgress = makeCtrl(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, 22, 262, 476, 18, kIdProgress, g_state.hFont);
            SendMessageW(g_state.hProgress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

            g_state.hStatus = makeCtrl(L"STATIC", T("ready").c_str(), SS_LEFT | SS_PATHELLIPSIS, 0, 22, 286, 476, 20, kIdStatus, g_state.hSmallFont);

            // 底部按钮
            g_state.hBtnExtract = makeCtrl(L"BUTTON", T("start").c_str(),
                BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 304, 316, 94, 30, kIdBtnExtract, g_state.hFont);
            g_state.hBtnClose = makeCtrl(L"BUTTON", T("close").c_str(),
                BS_PUSHBUTTON | WS_TABSTOP, 0, 406, 316, 92, 30, kIdBtnClose, g_state.hFont);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            UINT dpi = GetDpiForWindow(hwnd);
            auto S = [dpi](int v) { return ScalePx(v, dpi); };

            RECT client{};
            GetClientRect(hwnd, &client);
            FillRect(hdc, &client, g_state.hBgBrush);

            // 白色顶部横幅 + 底部分割线 + 20A-S1 品牌小企鹅图标
            RECT headerRc{ 0, 0, client.right, S(70) };
            FillRect(hdc, &headerRc, reinterpret_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));

            HPEN pen = CreatePen(PS_SOLID, 1, RGB(214, 224, 236));
            HGDIOBJ oldPen = SelectObject(hdc, pen);
            MoveToEx(hdc, 0, S(70), nullptr);
            LineTo(hdc, client.right, S(70));
            SelectObject(hdc, oldPen);
            DeleteObject(pen);

            HICON drawIc = g_state.hHeaderIcon ? g_state.hHeaderIcon : g_state.hAppIcon;
            if (drawIc) {
                DrawIconEx(hdc, S(18), S(13), drawIc, S(44), S(44), 0, nullptr, DI_NORMAL);
            }

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            HWND ctrl = reinterpret_cast<HWND>(lp);
            RECT rc{};
            GetWindowRect(ctrl, &rc);
            MapWindowPoints(nullptr, hwnd, reinterpret_cast<LPPOINT>(&rc), 2);
            UINT dpi = GetDpiForWindow(hwnd);
            if (rc.top < ScalePx(68, dpi)) {
                SetBkColor(hdc, RGB(255, 255, 255));
                SetTextColor(hdc, RGB(31, 42, 68));
                return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
            }
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(45, 58, 80));
            return reinterpret_cast<LRESULT>(g_state.hBgBrush);
        }

        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == kIdBtnBrowse) {
                int len = GetWindowTextLengthW(g_state.hEditPath);
                std::wstring cur(static_cast<size_t>(len) + 1, L'\0');
                GetWindowTextW(g_state.hEditPath, cur.data(), len + 1);
                cur.resize(static_cast<size_t>(len));
                std::wstring picked = BrowseFolderModern(hwnd, cur);
                if (!picked.empty()) {
                    SetWindowTextW(g_state.hEditPath, picked.c_str());
                }
            } else if (id == kIdBtnExtract) {
                StartExtraction();
            } else if (id == kIdBtnClose) {
                SendMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            return 0;
        }

        case WM_WIZARD_PROGRESS: {
            int pct = 0;
            std::wstring txt;
            {
                std::lock_guard<std::mutex> lk(g_state.progMtx);
                pct = g_state.lastPercent;
                txt = g_state.lastProgressText;
            }
            SendMessageW(g_state.hProgress, PBM_SETPOS, pct, 0);
            SetWindowTextW(g_state.hStatus, txt.c_str());
            return 0;
        }

        case WM_WIZARD_NEED_ELEVATION: {
            LaunchElevatedChildAndWait();
            return 0;
        }

        case WM_WIZARD_DONE: {
            g_state.extracting.store(false);
            if (g_state.elevatedChildMode) {
                if (g_state.lastSuccess) {
                    g_state.childExitCode = 0;
                } else {
                    g_state.childExitCode = 2;
                    if (!g_state.elevatedErrFile.empty()) {
                        std::ofstream ofs(g_state.elevatedErrFile, std::ios::binary | std::ios::trunc);
                        if (ofs) {
                            std::wstring errOut = g_state.lastErrorMsg.empty() ? T("err_perm") : g_state.lastErrorMsg;
                            ofs << pbox::str::WideToUtf8(errOut);
                        }
                    }
                }
                DestroyWindow(hwnd);
                return 0;
            }

            if (wp == 1) {
                ShowWindow(hwnd, SW_SHOW);
                SetForegroundWindow(hwnd);
            }
            SetControlsEnabled(true);
            if (g_state.lastSuccess) {
                SendMessageW(g_state.hProgress, PBM_SETPOS, 100, 0);
                SetWindowTextW(g_state.hStatus, T("done").c_str());
                std::wstring notice = pbox::str::FormatPlaceholders(T("success_msg"), { g_state.lastTargetDir });
                if (MessageBoxW(hwnd, notice.c_str(), T("done_title").c_str(), MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                    fs::path exe = fs::path(g_state.lastTargetDir) / pbox::str::ReplaceAll(g_state.manifest.exeRelPath, L"/", L"\\");
                    ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, g_state.lastTargetDir.c_str(), SW_SHOWNORMAL);
                }
                DestroyWindow(hwnd);
            } else if (g_state.lastPermError) {
                SetWindowTextW(g_state.hStatus, T("ready").c_str());
                std::wstring notice = pbox::str::FormatPlaceholders(T("err_perm"), { g_state.lastTargetDir });
                MessageBoxW(hwnd, notice.c_str(), T("err_title").c_str(), MB_OK | MB_ICONWARNING);
            } else {
                SetWindowTextW(g_state.hStatus, T("ready").c_str());
                std::wstring notice = pbox::str::FormatPlaceholders(T("err_fail"), { g_state.lastErrorMsg });
                MessageBoxW(hwnd, notice.c_str(), T("err_title").c_str(), MB_OK | MB_ICONERROR);
            }
            return 0;
        }

        case WM_CLOSE:
            if (g_state.extracting.load()) return 0;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (g_state.worker.joinable()) g_state.worker.join();
            if (g_state.hFont) DeleteObject(g_state.hFont);
            if (g_state.hTitleFont) DeleteObject(g_state.hTitleFont);
            if (g_state.hSmallFont) DeleteObject(g_state.hSmallFont);
            if (g_state.hHeaderIcon) DestroyIcon(g_state.hHeaderIcon);
            if (g_state.hBgBrush) DeleteObject(g_state.hBgBrush);
            PostQuitMessage(g_state.childExitCode);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    g_state.hInst = hInst;
    InitLocalizedText();

    wchar_t exePath[32768]{};
    DWORD len = GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(std::size(exePath)));
    g_state.selfExePath = fs::path(std::wstring(exePath, len)).lexically_normal();
    fs::path baseDir = g_state.selfExePath.parent_path();

    // 解析命令行：检查是否为自动 UAC 提权后的纯释放子进程模式
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        if (argc >= 5 && _wcsicmp(argv[1], L"--elevated-extract") == 0) {
            g_state.elevatedChildMode = true;
            g_state.archivePath = fs::path(argv[2]);
            g_state.lastTargetDir = argv[3];
            g_state.elevatedErrFile = fs::path(argv[4]);
        }
        LocalFree(argv);
    }

    if (!g_state.elevatedChildMode) {
        g_state.archivePath = baseDir / L"package.zip";
    }
    g_state.manifest = LoadManifest(baseDir / L"manifest.json");

    if (!fs::exists(g_state.archivePath)) {
        if (g_state.elevatedChildMode && !g_state.elevatedErrFile.empty()) {
            std::ofstream ofs(g_state.elevatedErrFile, std::ios::binary | std::ios::trunc);
            ofs << "package.zip was not found.";
            CoUninitialize();
            return 2;
        }
        MessageBoxW(nullptr, L"package.zip was not found alongside SetupWizard.", L"PenguinBox Setup Wizard", MB_OK | MB_ICONERROR);
        CoUninitialize();
        return 1;
    }

    g_state.hAppIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));
    HICON hSmallIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WizardWndProc;
    wc.hInstance = hInst;
    wc.hIcon = g_state.hAppIcon;
    wc.hIconSm = hSmallIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"PenguinBoxSetupWizardWnd";
    RegisterClassExW(&wc);

    HDC screenDc = GetDC(nullptr);
    UINT dpi = static_cast<UINT>(GetDeviceCaps(screenDc, LOGPIXELSX));
    ReleaseDC(nullptr, screenDc);
    if (dpi == 0) dpi = 96;

    int clientH = g_state.elevatedChildMode ? 186 : 364;
    RECT rc{ 0, 0, ScalePx(520, dpi), ScalePx(clientH, dpi) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, dpi);
    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + ((wa.right - wa.left) - winW) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - winH) / 2;

    std::wstring title = pbox::str::FormatPlaceholders(T("title"), { g_state.manifest.appName, g_state.manifest.appVersion });
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), style, x, y, winW, winH, nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG m{};
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (!IsDialogMessageW(hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }

    CoUninitialize();
    return static_cast<int>(m.wParam);
}
