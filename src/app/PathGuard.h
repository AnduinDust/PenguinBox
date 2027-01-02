#pragma once

#include "AppPaths.h"
#include "Localization.h"
#include "Models.h"
#include "common/StringUtil.h"

#include <shellapi.h>
#include <shlobj.h>
#include <filesystem>
#include <string>

namespace pbox {

/**
 * 工具目标路径自动识别、同级/子目录安全边界校验与双击启动服务。
 *
 * 规则：
 * 1. 自动识别目标类型：文件（打开或运行）、文件夹（呼出资源管理器）、URL（系统默认浏览器打开）；
 * 2. 若为本地文件或文件夹，新建时支持输入绝对路径或相对路径，但严格限制位于软件同级或子目录以内；
 * 3. 存储到 data\config.json 时统一转为相对路径。
 */
class PathGuard {
public:
    struct ValidationResult {
        bool isValid = false;
        ToolTargetType targetType = ToolTargetType::Unknown;
        std::wstring normalizedStorageTarget;
        std::wstring resolvedFullPathOrUrl;
        std::string errorKey;
    };

    struct ResolvedTarget {
        ToolTargetType type = ToolTargetType::Unknown;
        std::wstring fullPathOrUrl;
        bool isWithinBoundary = false;
    };

    /// 判断输入是否为合法 URL（排除 Windows 盘符路径）。
    static bool IsUrl(const std::wstring& raw) {
        std::wstring t = str::Trim(raw);
        if (str::StartsWithIgnoreCase(t, L"http://") ||
            str::StartsWithIgnoreCase(t, L"https://") ||
            str::StartsWithIgnoreCase(t, L"ftp://")) {
            size_t schemeEnd = t.find(L"://");
            if (schemeEnd != std::wstring::npos && t.size() > schemeEnd + 3) {
                return t[schemeEnd + 3] != L' ' && t[schemeEnd + 3] != L'/';
            }
        }
        return false;
    }

    /// 检查已规范化的绝对路径是否严格位于软件本体同级目录或其任意子目录以内。
    static bool IsWithinAppDirectory(const std::filesystem::path& fullPath) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path norm = fs::weakly_canonical(fullPath, ec);
        if (ec) norm = fullPath.lexically_normal();

        std::wstring p = norm.wstring();
        while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();

        const auto& paths = AppPaths::Instance();
        if (str::EqualsIgnoreCase(p, paths.BaseDirectory().wstring())) {
            return true;
        }
        return str::StartsWithIgnoreCase(p, paths.BaseDirWithSep());
    }

    /// 校验用户输入的目标（支持绝对路径、相对路径或 URL），并标准化为统一存储格式。
    static ValidationResult ValidateAndNormalize(const std::wstring& rawInput, bool requireExistence = true) {
        ValidationResult res{};
        std::wstring t = str::Trim(rawInput);
        if (t.size() >= 2 && t.front() == L'"' && t.back() == L'"') {
            t = t.substr(1, t.size() - 2);
        }
        if (t.empty()) {
            res.errorKey = "dialog.tool.err_target_empty";
            return res;
        }

        // 1. URL 判定
        if (IsUrl(t)) {
            res.isValid = true;
            res.targetType = ToolTargetType::Url;
            res.normalizedStorageTarget = t;
            res.resolvedFullPathOrUrl = t;
            return res;
        }

        // 2. 本地路径规范化（相对路径按软件同级目录拼接）
        namespace fs = std::filesystem;
        const auto& paths = AppPaths::Instance();
        fs::path inputPath(t);
        fs::path full = inputPath.is_absolute()
            ? inputPath.lexically_normal()
            : (paths.BaseDirectory() / inputPath).lexically_normal();

        std::error_code ec;
        fs::path canon = fs::weakly_canonical(full, ec);
        if (!ec) full = canon;

        // 3. 严格边界校验：禁止指向软件同级目录之外的任何位置
        if (!IsWithinAppDirectory(full)) {
            res.resolvedFullPathOrUrl = full.wstring();
            res.errorKey = "dialog.tool.err_outside_dir";
            return res;
        }

        // 4. 统一计算相对路径用于存储
        fs::path rel = fs::relative(full, paths.BaseDirectory(), ec);
        std::wstring relStr = ec ? full.wstring() : rel.wstring();
        if (relStr.empty()) relStr = L".";

        res.normalizedStorageTarget = relStr;
        res.resolvedFullPathOrUrl = full.wstring();

        // 5. 自动判断文件夹或文件
        DWORD attrs = GetFileAttributesW(full.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
                res.isValid = true;
                res.targetType = ToolTargetType::Folder;
                return res;
            }
            res.isValid = true;
            res.targetType = ToolTargetType::File;
            return res;
        }

        if (requireExistence) {
            res.errorKey = "dialog.tool.err_target_not_found";
            return res;
        }

        res.isValid = true;
        return res;
    }

    /// 运行时实时解析配置中存储的目标路径与当前真实类型。
    static ResolvedTarget ResolveStoredTarget(const std::wstring& storedTarget) {
        ResolvedTarget out{};
        std::wstring t = str::Trim(storedTarget);
        if (t.empty()) return out;

        if (IsUrl(t)) {
            out.type = ToolTargetType::Url;
            out.fullPathOrUrl = t;
            out.isWithinBoundary = true;
            return out;
        }

        namespace fs = std::filesystem;
        const auto& paths = AppPaths::Instance();
        fs::path p(t);
        fs::path full = p.is_absolute() ? p.lexically_normal() : (paths.BaseDirectory() / p).lexically_normal();

        std::error_code ec;
        fs::path canon = fs::weakly_canonical(full, ec);
        if (!ec) full = canon;

        out.fullPathOrUrl = full.wstring();
        out.isWithinBoundary = IsWithinAppDirectory(full);
        if (!out.isWithinBoundary) return out;

        DWORD attrs = GetFileAttributesW(full.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            out.type = (attrs & FILE_ATTRIBUTE_DIRECTORY) ? ToolTargetType::Folder : ToolTargetType::File;
        }
        return out;
    }

    /// 双击工具时执行打开操作。返回 (成功标志, 错误提示文本)。
    static std::pair<bool, std::wstring> LaunchTool(const ToolShortcut& tool) {
        const auto& loc = LocalizationService::Instance();
        auto resolved = ResolveStoredTarget(tool.target);

        if (!resolved.isWithinBoundary) {
            return { false, loc.Get("dialog.tool.launch_outside") };
        }

        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.nShow = SW_SHOWNORMAL;

        std::wstring workDir;
        std::wstring launchFile;
        std::wstring launchArgs;

        switch (resolved.type) {
            case ToolTargetType::Url:
                sei.lpVerb = L"open";
                sei.lpFile = resolved.fullPathOrUrl.c_str();
                break;

            case ToolTargetType::Folder:
                sei.lpVerb = L"open";
                sei.lpFile = L"explorer.exe";
                launchArgs = L"\"" + resolved.fullPathOrUrl + L"\"";
                sei.lpParameters = launchArgs.c_str();
                break;

            case ToolTargetType::File: {
                std::filesystem::path fp(resolved.fullPathOrUrl);
                workDir = fp.parent_path().wstring();
                sei.lpDirectory = workDir.c_str();

                if (tool.runAsAdmin) {
                    // 勾选“以管理员身份打开”时触发 UAC 提权，并对 .ps1 / .vbs / .js / .wsf 等脚本自动通过对应宿主提权执行
                    std::wstring ext = str::ToLower(fp.extension().wstring());
                    sei.lpVerb = L"runas";
                    if (ext == L".ps1") {
                        launchFile = L"powershell.exe";
                        launchArgs = L"-NoProfile -ExecutionPolicy Bypass -File \"" + resolved.fullPathOrUrl + L"\"";
                        sei.lpFile = launchFile.c_str();
                        sei.lpParameters = launchArgs.c_str();
                    } else if (ext == L".vbs" || ext == L".vbe" || ext == L".js" || ext == L".jse" || ext == L".wsf") {
                        launchFile = L"wscript.exe";
                        launchArgs = L"\"" + resolved.fullPathOrUrl + L"\"";
                        sei.lpFile = launchFile.c_str();
                        sei.lpParameters = launchArgs.c_str();
                    } else {
                        sei.lpFile = resolved.fullPathOrUrl.c_str();
                    }
                } else {
                    sei.lpVerb = L"open";
                    sei.lpFile = resolved.fullPathOrUrl.c_str();
                }
                break;
            }

            default:
                return { false, loc.Format("dialog.tool.launch_missing", { resolved.fullPathOrUrl }) };
        }

        if (!ShellExecuteExW(&sei)) {
            DWORD err = GetLastError();
            // 用户在 UAC 弹窗中主动点击“否/取消”时不视为错误
            if (tool.runAsAdmin && err == ERROR_CANCELLED) {
                return { true, L"" };
            }
            return { false, loc.Format("dialog.tool.launch_error", { std::to_wstring(err) }) };
        }
        return { true, L"" };
    }

    /// 右键菜单：打开目标文件/文件夹所在位置并在资源管理器中选中它。返回 (成功标志, 错误提示文本)。
    static std::pair<bool, std::wstring> OpenFileLocation(const ToolShortcut& tool) {
        const auto& loc = LocalizationService::Instance();
        auto resolved = ResolveStoredTarget(tool.target);

        if (resolved.type == ToolTargetType::Url) {
            return { false, loc.Get("context.err_url_no_location") };
        }
        if (!resolved.isWithinBoundary) {
            return { false, loc.Get("dialog.tool.launch_outside") };
        }
        DWORD attrs = GetFileAttributesW(resolved.fullPathOrUrl.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            return { false, loc.Format("dialog.tool.launch_missing", { resolved.fullPathOrUrl }) };
        }

        // 优先使用 Shell 原生 SHOpenFolderAndSelectItems（天然支持逗号/空格/Unicode 且复用已有资源管理器窗口）
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(SHParseDisplayName(resolved.fullPathOrUrl.c_str(), nullptr, &pidl, 0, nullptr)) && pidl) {
            HRESULT hr = SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
            ILFree(pidl);
            if (SUCCEEDED(hr)) {
                return { true, L"" };
            }
        }

        // 兜底：调用 explorer.exe /select,"<path>"
        std::wstring args = L"/select,\"" + resolved.fullPathOrUrl + L"\"";
        HINSTANCE hi = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(hi) <= 32) {
            return { false, loc.Format("dialog.tool.launch_error", { std::to_wstring(GetLastError()) }) };
        }
        return { true, L"" };
    }

    /// 右键菜单：获取要复制到剪贴板的原始目标地址（纯文本，绝不包裹前后双引号）。
    static std::pair<bool, std::wstring> ResolveCopyablePath(const ToolShortcut& tool) {
        auto resolved = ResolveStoredTarget(tool.target);
        std::wstring out = str::Trim(resolved.fullPathOrUrl);
        // 严格保证不带双引号（区别于 Windows 资源管理器默认“复制文件地址”会套引号的行为）
        if (out.size() >= 2 && out.front() == L'"' && out.back() == L'"') {
            out = out.substr(1, out.size() - 2);
        }
        if (out.empty()) return { false, L"" };
        return { true, out };
    }
};

} // namespace pbox
