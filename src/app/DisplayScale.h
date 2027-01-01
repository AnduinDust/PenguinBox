#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

namespace pbox {

/**
 * 显示器分辨率、系统 DPI 与固定 25:16 窗口缩放服务，以及现代 Win32 原生文件/文件夹选择器封装。
 *
 * 基准逻辑尺寸：1000 × 640（宽高比固定 25:16，不可拉伸变形）。
 * 自动缩放综合考虑当前显示器分辨率、可用工作区与系统 DPI 缩放比例，确保任意屏幕上清晰协调不越界。
 */
class DisplayScale {
public:
    static constexpr float kBaseWidth = 1000.0f;
    static constexpr float kBaseHeight = 640.0f;
    static constexpr double kMinScale = 0.50;
    static constexpr double kMaxScale = 2.50;

    struct MonitorMetrics {
        int pixelWidth = 1920;
        int pixelHeight = 1080;
        int workPxLeft = 0;
        int workPxTop = 0;
        int workPxWidth = 1920;
        int workPxHeight = 1040;
        UINT dpi = 96;
        double systemDpiScale = 1.0;
    };

    static MonitorMetrics GetMonitorMetrics(HWND hwnd) {
        MonitorMetrics m{};
        m.dpi = hwnd ? GetDpiForWindow(hwnd) : 0;
        if (m.dpi == 0) {
            HDC hdc = GetDC(nullptr);
            m.dpi = static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX));
            ReleaseDC(nullptr, hdc);
            if (m.dpi == 0) m.dpi = 96;
        }
        m.systemDpiScale = static_cast<double>(m.dpi) / 96.0;

        HMONITOR hMon = hwnd
            ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
            : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);

        MONITORINFO mi{ sizeof(mi) };
        if (hMon && GetMonitorInfoW(hMon, &mi)) {
            m.pixelWidth = std::max(1, static_cast<int>(mi.rcMonitor.right - mi.rcMonitor.left));
            m.pixelHeight = std::max(1, static_cast<int>(mi.rcMonitor.bottom - mi.rcMonitor.top));
            m.workPxLeft = mi.rcWork.left;
            m.workPxTop = mi.rcWork.top;
            m.workPxWidth = std::max(320, static_cast<int>(mi.rcWork.right - mi.rcWork.left));
            m.workPxHeight = std::max(240, static_cast<int>(mi.rcWork.bottom - mi.rcWork.top));
        }
        return m;
    }

    /// 根据当前显示器物理工作区与系统 DPI 计算自动逻辑缩放系数（相对 1000×640 DIP）。
    static double CalculateAutoLogicalScale(const MonitorMetrics& m) {
        double workDipW = m.workPxWidth / m.systemDpiScale;
        double workDipH = m.workPxHeight / m.systemDpiScale;

        double targetByH = (workDipH * 0.64) / kBaseHeight;
        double targetByW = (workDipW * 0.58) / kBaseWidth;
        double ideal = std::min(targetByH, targetByW);

        double maxFit = std::min((workDipW * 0.90) / kBaseWidth, (workDipH * 0.90) / kBaseHeight);
        double clamped = std::clamp(ideal, kMinScale, std::min(kMaxScale, maxFit));
        double stepped = std::round(clamped * 20.0) / 20.0;
        return std::clamp(stepped, kMinScale, std::min(kMaxScale, maxFit));
    }

    static double ResolveLogicalScale(HWND hwnd, bool autoScale, double customScale, MonitorMetrics& outMetrics) {
        outMetrics = GetMonitorMetrics(hwnd);
        if (autoScale) {
            return CalculateAutoLogicalScale(outMetrics);
        }
        return std::clamp(customScale, kMinScale, kMaxScale);
    }

    static std::wstring GetPrimaryMonitorSummary() {
        auto m = GetMonitorMetrics(nullptr);
        int pct = static_cast<int>(std::round(m.systemDpiScale * 100.0));
        return std::to_wstring(m.pixelWidth) + L" × " + std::to_wstring(m.pixelHeight) + L" (" + std::to_wstring(pct) + L"%)";
    }

    /// 获取当前 Windows 用户的“下载”文件夹真实路径。
    static std::wstring GetWindowsDownloadsFolder() {
        PWSTR raw = nullptr;
        std::wstring out;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &raw)) && raw) {
            out = raw;
            CoTaskMemFree(raw);
            return out;
        }
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &raw)) && raw) {
            out = std::wstring(raw) + L"\\Downloads";
            CoTaskMemFree(raw);
            return out;
        }
        return L"C:\\Users\\Public\\Downloads";
    }

    /// 现代原生单文件选择弹窗（IFileOpenDialog）。
    static std::wstring PickOpenFile(
        HWND owner,
        const std::wstring& title,
        const std::wstring& initialDir,
        const std::vector<COMDLG_FILTERSPEC>& filters) {
        using Microsoft::WRL::ComPtr;
        ComPtr<IFileOpenDialog> dlg;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
            return {};
        }
        dlg->SetTitle(title.c_str());
        if (!filters.empty()) {
            dlg->SetFileTypes(static_cast<UINT>(filters.size()), filters.data());
        }
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);

        if (!initialDir.empty() && std::filesystem::exists(initialDir)) {
            ComPtr<IShellItem> item;
            if (SUCCEEDED(SHCreateItemFromParsingName(initialDir.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
                dlg->SetFolder(item.Get());
            }
        }
        if (SUCCEEDED(dlg->Show(owner))) {
            ComPtr<IShellItem> res;
            if (SUCCEEDED(dlg->GetResult(&res))) {
                PWSTR psz = nullptr;
                if (SUCCEEDED(res->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                    std::wstring path = psz;
                    CoTaskMemFree(psz);
                    return path;
                }
            }
        }
        return {};
    }

    /// 现代原生文件夹选择弹窗（IFileOpenDialog + FOS_PICKFOLDERS）。
    static std::wstring PickFolder(HWND owner, const std::wstring& title, const std::wstring& initialDir) {
        using Microsoft::WRL::ComPtr;
        ComPtr<IFileOpenDialog> dlg;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
            return {};
        }
        dlg->SetTitle(title.c_str());
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);

        if (!initialDir.empty() && std::filesystem::exists(initialDir)) {
            ComPtr<IShellItem> item;
            if (SUCCEEDED(SHCreateItemFromParsingName(initialDir.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
                dlg->SetFolder(item.Get());
            }
        }
        if (SUCCEEDED(dlg->Show(owner))) {
            ComPtr<IShellItem> res;
            if (SUCCEEDED(dlg->GetResult(&res))) {
                PWSTR psz = nullptr;
                if (SUCCEEDED(res->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                    std::wstring path = psz;
                    CoTaskMemFree(psz);
                    return path;
                }
            }
        }
        return {};
    }

    /// 现代原生保存文件弹窗（IFileSaveDialog）。
    static std::wstring PickSaveExe(
        HWND owner,
        const std::wstring& title,
        const std::wstring& initialDir,
        const std::wstring& defaultFileName) {
        using Microsoft::WRL::ComPtr;
        ComPtr<IFileSaveDialog> dlg;
        if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
            return {};
        }
        dlg->SetTitle(title.c_str());
        COMDLG_FILTERSPEC spec[] = { { L"Executable (*.exe)", L"*.exe" } };
        dlg->SetFileTypes(1, spec);
        dlg->SetDefaultExtension(L"exe");
        dlg->SetFileName(defaultFileName.c_str());

        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);

        if (!initialDir.empty() && std::filesystem::exists(initialDir)) {
            ComPtr<IShellItem> item;
            if (SUCCEEDED(SHCreateItemFromParsingName(initialDir.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
                dlg->SetFolder(item.Get());
            }
        }
        if (SUCCEEDED(dlg->Show(owner))) {
            ComPtr<IShellItem> res;
            if (SUCCEEDED(dlg->GetResult(&res))) {
                PWSTR psz = nullptr;
                if (SUCCEEDED(res->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                    std::wstring path = psz;
                    CoTaskMemFree(psz);
                    return path;
                }
            }
        }
        return {};
    }
};

} // namespace pbox
