#pragma once

#include "AppPaths.h"
#include "DisplayScale.h"
#include "Models.h"
#include "common/AppVersion.h"
#include "common/StringUtil.h"
#include "common/ZipHelper.h"
#include "nlohmann/json.hpp"

#include <shlobj.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace pbox {

/**
 * 便携式自解压释放程序打包构建服务（原生 C++20 实现）。
 *
 * 打包流程：
 * 1. 使用 miniz 将软件本体所在整个父文件夹全部文件流式压缩为标准 ZIP64（package.zip），
 *    同时实时监控单文件 4 GB 上限（4,294,967,296 字节），达到或超过 4 GB 立即中止报错；
 * 2. 写出配置清单 manifest.json 与内嵌的纯原生 C++ 释放向导 setup.exe；
 * 3. 调用 Windows 系统自带微软官方打包器 iexpress.exe /N /Q build.sed 输出单个自解压 .exe；
 * 4. 使用标准 Win32 BeginUpdateResourceW / UpdateResourceW / EndUpdateResourceW 将自解压 .exe 的
 *    默认 wextract 图标替换为 PenguinBox 自身的 6 层 20A-S1 品牌图标；
 * 5. 复核最终单个 .exe 体积严格小于 4 GB，复制至用户目标路径（支持任意中文路径）并清理临时目录。
 */
class PortablePackager {
public:
    /// 单个自解压 EXE 硬上限：严格小于 4 GB（4,294,967,296 字节）。
    static constexpr uint64_t kMaxSingleExeBytes = 4ULL * 1024ULL * 1024ULL * 1024ULL;

    struct BuildOptions {
        std::wstring outputExePath;
        std::wstring defaultExtractPath = L"C:\\Program Files\\PenguinBox";
        bool createDesktopShortcutByDefault = true;
        bool createStartMenuShortcutByDefault = true;
    };

    struct BuildResult {
        bool success = false;
        std::wstring outputPath;
        uint64_t finalSizeBytes = 0;
        bool exceededFourGb = false;
        bool wizardMissing = false;
        bool cancelled = false;
        std::wstring errorMessage;
    };

    static std::wstring GetDefaultOutputExePath() {
        std::filesystem::path dl(DisplayScale::GetWindowsDownloadsFolder());
        std::wstring fname = std::wstring(AppVersion::kAppNameW) + L"_v" + AppVersion::kCurrentW + L"_PortableSetup.exe";
        return (dl / fname).wstring();
    }

    /// 使用标准 Win32 资源更新 API，将主程序的 6 层品牌图标写入生成的自解压 EXE，替换 wextract 默认图标。
    static bool ApplyAppIconToExe(HINSTANCE hSrcMod, int groupIconId, const std::filesystem::path& targetExe) {
        if (!hSrcMod || groupIconId <= 0) return false;

        #pragma pack(push, 2)
        struct GrpIconDir {
            WORD idReserved;
            WORD idType;
            WORD idCount;
        };
        struct GrpIconDirEntry {
            BYTE  bWidth;
            BYTE  bHeight;
            BYTE  bColorCount;
            BYTE  bReserved;
            WORD  wPlanes;
            WORD  wBitCount;
            DWORD dwBytesInRes;
            WORD  nID;
        };
        #pragma pack(pop)

        // 1. 从当前主程序读取 RT_GROUP_ICON 及其全部 RT_ICON 图层数据
        HRSRC hGrp = FindResourceW(hSrcMod, MAKEINTRESOURCEW(groupIconId), RT_GROUP_ICON);
        if (!hGrp) return false;
        HGLOBAL hGrpMem = LoadResource(hSrcMod, hGrp);
        const auto* grpBytes = hGrpMem ? static_cast<const uint8_t*>(LockResource(hGrpMem)) : nullptr;
        DWORD grpSize = SizeofResource(hSrcMod, hGrp);
        if (!grpBytes || grpSize < sizeof(GrpIconDir)) return false;

        const auto* dir = reinterpret_cast<const GrpIconDir*>(grpBytes);
        if (dir->idCount == 0 || grpSize < sizeof(GrpIconDir) + dir->idCount * sizeof(GrpIconDirEntry)) {
            return false;
        }

        std::vector<uint8_t> newGroupBuf(sizeof(GrpIconDir) + dir->idCount * sizeof(GrpIconDirEntry));
        auto* newDir = reinterpret_cast<GrpIconDir*>(newGroupBuf.data());
        *newDir = *dir;
        const auto* srcEntries = reinterpret_cast<const GrpIconDirEntry*>(grpBytes + sizeof(GrpIconDir));
        auto* dstEntries = reinterpret_cast<GrpIconDirEntry*>(newGroupBuf.data() + sizeof(GrpIconDir));

        struct IconLayer {
            WORD newId = 0;
            const void* data = nullptr;
            DWORD size = 0;
        };
        std::vector<IconLayer> layers;
        layers.reserve(dir->idCount);

        for (WORD i = 0; i < dir->idCount; ++i) {
            HRSRC hIc = FindResourceW(hSrcMod, MAKEINTRESOURCEW(srcEntries[i].nID), RT_ICON);
            if (!hIc) return false;
            HGLOBAL hIcMem = LoadResource(hSrcMod, hIc);
            const void* icPtr = hIcMem ? LockResource(hIcMem) : nullptr;
            DWORD icSz = SizeofResource(hSrcMod, hIc);
            if (!icPtr || icSz == 0) return false;

            dstEntries[i] = srcEntries[i];
            dstEntries[i].nID = static_cast<WORD>(i + 1);
            layers.push_back(IconLayer{ static_cast<WORD>(i + 1), icPtr, icSz });
        }

        // 2. 枚举目标 EXE（wextract.exe 生成）中原有的 RT_GROUP_ICON 和 RT_ICON，便于彻底清理默认旧图标
        struct ExistingRes {
            LPCWSTR type = nullptr;
            bool isIntName = true;
            WORD intId = 0;
            std::wstring strName;
            WORD langId = 0;
        };
        struct EnumCtx {
            LPCWSTR currentType = nullptr;
            std::vector<ExistingRes> items;
        } enumCtx;

        HMODULE hTgt = LoadLibraryExW(targetExe.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
        if (hTgt) {
            auto langCb = [](HMODULE, LPCWSTR lpType, LPCWSTR lpName, WORD wLang, LONG_PTR lParam) -> BOOL {
                auto* ctx = reinterpret_cast<EnumCtx*>(lParam);
                ExistingRes er{};
                er.type = lpType;
                er.langId = wLang;
                if (IS_INTRESOURCE(lpName)) {
                    er.isIntName = true;
                    er.intId = static_cast<WORD>(reinterpret_cast<ULONG_PTR>(lpName));
                } else {
                    er.isIntName = false;
                    er.strName = lpName;
                }
                ctx->items.push_back(std::move(er));
                return TRUE;
            };
            auto nameCb = [](HMODULE hMod, LPCWSTR lpType, LPWSTR lpName, LONG_PTR lParam) -> BOOL {
                auto* ctx = reinterpret_cast<EnumCtx*>(lParam);
                EnumResourceLanguagesW(hMod, lpType, lpName,
                    [](HMODULE hm, LPCWSTR lt, LPCWSTR ln, WORD wl, LONG_PTR lp) -> BOOL {
                        auto* c = reinterpret_cast<EnumCtx*>(lp);
                        ExistingRes er{};
                        er.type = lt;
                        er.langId = wl;
                        if (IS_INTRESOURCE(ln)) {
                            er.isIntName = true;
                            er.intId = static_cast<WORD>(reinterpret_cast<ULONG_PTR>(ln));
                        } else {
                            er.isIntName = false;
                            er.strName = ln;
                        }
                        c->items.push_back(std::move(er));
                        return TRUE;
                    }, reinterpret_cast<LONG_PTR>(ctx));
                return TRUE;
            };
            (void)langCb;
            EnumResourceNamesW(hTgt, RT_GROUP_ICON, nameCb, reinterpret_cast<LONG_PTR>(&enumCtx));
            EnumResourceNamesW(hTgt, RT_ICON, nameCb, reinterpret_cast<LONG_PTR>(&enumCtx));
            FreeLibrary(hTgt);
        }

        // 3. 原子更新目标 EXE 图标资源（保留 CABINET 等全部 IExpress 数据不变）
        HANDLE hUpd = BeginUpdateResourceW(targetExe.c_str(), FALSE);
        if (!hUpd) return false;

        for (const auto& er : enumCtx.items) {
            LPCWSTR nm = er.isIntName ? MAKEINTRESOURCEW(er.intId) : er.strName.c_str();
            UpdateResourceW(hUpd, er.type, nm, er.langId, nullptr, 0);
        }

        WORD neutralLang = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
        bool ok = true;
        for (const auto& layer : layers) {
            if (!UpdateResourceW(hUpd, RT_ICON, MAKEINTRESOURCEW(layer.newId), neutralLang,
                                 const_cast<void*>(layer.data), layer.size)) {
                ok = false;
                break;
            }
        }
        if (ok) {
            ok = (UpdateResourceW(hUpd, RT_GROUP_ICON, MAKEINTRESOURCEW(1), neutralLang,
                                  newGroupBuf.data(), static_cast<DWORD>(newGroupBuf.size())) != FALSE);
        }

        if (!EndUpdateResourceW(hUpd, ok ? FALSE : TRUE)) {
            return false;
        }
        return ok;
    }

    static BuildResult BuildSync(
        HINSTANCE hInst,
        int wizardResourceId,
        int appIconResourceId,
        const BuildOptions& opts,
        const std::function<void(const zip::ZipProgress&)>& onProgress,
        const std::atomic<bool>* cancelFlag) {

        BuildResult res{};
        namespace fs = std::filesystem;
        std::error_code ec;

        fs::path outputFull = fs::path(opts.outputExePath).lexically_normal();
        res.outputPath = outputFull.wstring();

        // 1. 定位系统自带 iexpress.exe
        wchar_t sysDir[MAX_PATH]{};
        GetSystemDirectoryW(sysDir, MAX_PATH);
        fs::path iexpressExe = fs::path(sysDir) / L"iexpress.exe";
        if (!fs::exists(iexpressExe, ec)) {
            res.errorMessage = L"Windows built-in iexpress.exe not found: " + iexpressExe.wstring();
            return res;
        }

        // 2. 读取内嵌的原生 C++ 解压向导资源（IDR_SETUP_WIZARD_EXE）
        HRSRC hRes = FindResourceW(hInst, MAKEINTRESOURCEW(wizardResourceId), RT_RCDATA);
        if (!hRes) {
            res.wizardMissing = true;
            return res;
        }
        HGLOBAL hMem = LoadResource(hInst, hRes);
        const void* wizardData = hMem ? LockResource(hMem) : nullptr;
        DWORD wizardSize = SizeofResource(hInst, hRes);
        if (!wizardData || wizardSize == 0) {
            res.wizardMissing = true;
            return res;
        }

        // 3. 创建隔离的临时打包工作区（src/ 与 out/ 分离；确保工作路径对 IExpress CP_ACP 100% 兼容）
        auto isPureAscii = [](const std::wstring& s) {
            for (wchar_t c : s) { if (c > 127) return false; }
            return true;
        };
        wchar_t tempDirBuf[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempDirBuf);
        fs::path tempBase(tempDirBuf);
        if (!isPureAscii(tempBase.wstring())) {
            wchar_t shortBuf[1024]{};
            DWORD n = GetShortPathNameW(tempBase.c_str(), shortBuf, 1024);
            if (n > 0 && n < 1024 && isPureAscii(shortBuf)) {
                tempBase = shortBuf;
            } else if (fs::exists(L"C:\\Users\\Public", ec)) {
                tempBase = L"C:\\Users\\Public";
            }
        }

        fs::path workRoot = tempBase / (L"pbox_sfx_" + str::GenerateGuidHex().substr(0, 8));
        fs::path srcDir = workRoot / L"src";
        fs::path outDir = workRoot / L"out";
        fs::create_directories(srcDir, ec);
        fs::create_directories(outDir, ec);

        // RAII 作用域守卫，无论成功、取消或异常都自动清理临时文件夹
        struct TempGuard {
            fs::path dir;
            ~TempGuard() { std::error_code e; fs::remove_all(dir, e); }
        } cleanupGuard{ workRoot };

        if (outputFull.has_parent_path()) {
            fs::create_directories(outputFull.parent_path(), ec);
        }

        // 4. 写出 8.3 兼容短名 setup.exe 与 manifest.json
        {
            std::ofstream ofs(srcDir / L"setup.exe", std::ios::binary | std::ios::trunc);
            if (!ofs) { res.errorMessage = L"Failed to write temporary setup.exe."; return res; }
            ofs.write(static_cast<const char*>(wizardData), wizardSize);
        }
        {
            nlohmann::json manifest = {
                {"AppName", AppVersion::kAppNameUtf8},
                {"AppVersion", AppVersion::kCurrentUtf8},
                {"ExecutableRelativePath", str::WideToUtf8(str::ReplaceAll(AppPaths::Instance().ExecutableRelativePath(), L"\\", L"/"))},
                {"DefaultExtractPath", str::WideToUtf8(str::Trim(opts.defaultExtractPath))},
                {"CreateDesktopShortcutByDefault", opts.createDesktopShortcutByDefault},
                {"CreateStartMenuShortcutByDefault", opts.createStartMenuShortcutByDefault}
            };
            std::ofstream ofs(srcDir / L"manifest.json", std::ios::binary | std::ios::trunc);
            if (!ofs) { res.errorMessage = L"Failed to write temporary manifest.json."; return res; }
            ofs << manifest.dump(2);
        }

        // 5. 打包压缩当前软件本体所在的整个父文件夹至 package.zip（实时拦截 >= 4 GB）
        fs::path zipPath = srcDir / L"package.zip";
        uint64_t zipLimit = kMaxSingleExeBytes - wizardSize - (512ULL * 1024ULL);

        fs::path canonOut = fs::weakly_canonical(outputFull, ec);
        if (ec) { canonOut = outputFull; ec.clear(); }

        auto zipRes = zip::CreateZipFromDirectory(
            AppPaths::Instance().BaseDirectory(),
            zipPath,
            zipLimit,
            [&](const fs::path& candidate) {
                return str::EqualsIgnoreCase(candidate.wstring(), canonOut.wstring()) ||
                       str::EndsWithIgnoreCase(candidate.wstring(), L".tmp");
            },
            onProgress,
            cancelFlag);

        if (zipRes.cancelled) { res.cancelled = true; return res; }
        if (zipRes.exceededLimit) { res.exceededFourGb = true; return res; }
        if (!zipRes.success) { res.errorMessage = zipRes.errorMessage; return res; }

        // 6. 生成标准 IExpress .SED 脚本（使用系统 CP_ACP 编码 + 8.3 短路径，彻底规避中文用户名编码问题）
        auto toSafeAnsi = [&](const std::wstring& p) -> std::string {
            std::wstring chosen = p;
            if (!isPureAscii(p)) {
                wchar_t shortBuf[1024]{};
                DWORD n = GetShortPathNameW(p.c_str(), shortBuf, 1024);
                if (n > 0 && n < 1024) chosen = shortBuf;
            }
            int len = WideCharToMultiByte(CP_ACP, 0, chosen.c_str(), static_cast<int>(chosen.size()), nullptr, 0, nullptr, nullptr);
            if (len <= 0) return str::WideToUtf8(chosen);
            std::string ansi(static_cast<size_t>(len), '\0');
            WideCharToMultiByte(CP_ACP, 0, chosen.c_str(), static_cast<int>(chosen.size()), ansi.data(), len, nullptr, nullptr);
            return ansi;
        };

        std::string sedSrc = toSafeAnsi(srcDir.wstring());
        if (!sedSrc.empty() && sedSrc.back() != '\\') sedSrc.push_back('\\');
        fs::path tempExe = outDir / L"PenguinBoxSetup.exe";
        std::string sedTarget = toSafeAnsi(outDir.wstring()) + "\\PenguinBoxSetup.exe";

        std::string sed;
        sed += "[Version]\r\nClass=IEXPRESS\r\nSEDVersion=3\r\n";
        sed += "[Options]\r\nPackagePurpose=InstallApp\r\nShowInstallProgramWindow=0\r\n";
        sed += "HideExtractAnimation=0\r\nUseLongFileName=1\r\nInsideCompressed=0\r\n";
        sed += "CAB_FixedSize=0\r\nCAB_ResvCodeSigning=0\r\nRebootMode=N\r\n";
        sed += "InstallPrompt=%InstallPrompt%\r\nDisplayLicense=%DisplayLicense%\r\nFinishMessage=%FinishMessage%\r\n";
        sed += "TargetName=%TargetName%\r\nFriendlyName=%FriendlyName%\r\nAppLaunched=%AppLaunched%\r\n";
        sed += "PostInstallCmd=%PostInstallCmd%\r\nAdminQuietInstCmd=%AdminQuietInstCmd%\r\nUserQuietInstCmd=%UserQuietInstCmd%\r\n";
        sed += "SourceFiles=SourceFiles\r\n";
        sed += "[Strings]\r\nInstallPrompt=\r\nDisplayLicense=\r\nFinishMessage=\r\n";
        sed += "TargetName=" + sedTarget + "\r\n";
        sed += std::string("FriendlyName=") + AppVersion::kAppNameUtf8 + " v" + AppVersion::kCurrentUtf8 + "\r\n";
        sed += "AppLaunched=setup.exe\r\nPostInstallCmd=<None>\r\nAdminQuietInstCmd=\r\nUserQuietInstCmd=\r\n";
        sed += "FILE0=\"setup.exe\"\r\nFILE1=\"manifest.json\"\r\nFILE2=\"package.zip\"\r\n";
        sed += "[SourceFiles]\r\nSourceFiles0=" + sedSrc + "\r\n";
        sed += "[SourceFiles0]\r\n%FILE0%=\r\n%FILE1%=\r\n%FILE2%=\r\n";

        {
            std::ofstream ofs(outDir / L"build.sed", std::ios::binary | std::ios::trunc);
            ofs << sed;
        }

        if (onProgress) {
            onProgress(zip::ZipProgress{ 1, 1, L"iexpress.exe -> EXE", zipRes.finalBytes });
        }

        // 7. 静默调用 iexpress.exe /N /Q build.sed（不带引号相对文件名，100% 稳定兼容）
        STARTUPINFOW si{ sizeof(si) };
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::wstring cmdLine = L"\"" + iexpressExe.wstring() + L"\" /N /Q build.sed";

        if (!CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, outDir.c_str(), &si, &pi)) {
            res.errorMessage = L"Failed to launch iexpress.exe (Win32 error " + std::to_wstring(GetLastError()) + L").";
            return res;
        }

        while (WaitForSingleObject(pi.hProcess, 120) == WAIT_TIMEOUT) {
            if (cancelFlag && cancelFlag->load()) {
                TerminateProcess(pi.hProcess, 1);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                res.cancelled = true;
                return res;
            }
        }

        DWORD exitCode = 1;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);

        if (exitCode != 0 || !fs::exists(tempExe, ec)) {
            if (zipRes.finalBytes >= kMaxSingleExeBytes) {
                res.exceededFourGb = true;
                return res;
            }
            res.errorMessage = L"iexpress.exe failed with exit code " + std::to_wstring(exitCode) +
                               L". (Note: Windows IExpress CAB format has an internal ~2 GB ceiling.)";
            return res;
        }

        // 8. 注入 PenguinBox 20A-S1 品牌图标，替换 wextract 默认图标
        if (appIconResourceId > 0) {
            ApplyAppIconToExe(hInst, appIconResourceId, tempExe);
        }

        // 9. 最终单文件体积复核：严格小于 4 GB
        uint64_t finalSz = fs::file_size(tempExe, ec);
        if (finalSz >= kMaxSingleExeBytes) {
            res.exceededFourGb = true;
            res.finalSizeBytes = finalSz;
            return res;
        }

        // 10. 复制到用户指定的最终目标路径（兼容跨磁盘和任意中文/Unicode 路径），并通知资源管理器刷新图标缓存
        if (!CopyFileW(tempExe.c_str(), outputFull.c_str(), FALSE)) {
            res.errorMessage = L"Failed to write final output executable (Win32 error " + std::to_wstring(GetLastError()) + L").";
            return res;
        }
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSH, outputFull.c_str(), nullptr);

        res.success = true;
        res.finalSizeBytes = finalSz;
        return res;
    }
};

} // namespace pbox
