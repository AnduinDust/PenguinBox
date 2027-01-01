#pragma once

#include "common/StringUtil.h"
#include <filesystem>
#include <string>

namespace pbox {

/**
 * 程序路径集中管理类。
 * 所有运行时数据统一归集在软件本体同级目录下的 data\ 文件夹中：
 * - data\config.json  配置文件
 * - data\i18n\        国际化翻译文件目录
 * - data\icon\        自定义图标文件目录
 */
class AppPaths {
public:
    static const AppPaths& Instance() {
        static AppPaths inst;
        return inst;
    }

    const std::filesystem::path& ExecutablePath() const { return exePath_; }
    const std::filesystem::path& BaseDirectory() const { return baseDir_; }
    const std::wstring& BaseDirWithSep() const { return baseDirWithSep_; }
    std::wstring ExecutableRelativePath() const { return exeRelPath_; }

    std::filesystem::path DataDirectory() const { return baseDir_ / L"data"; }
    std::filesystem::path ConfigFilePath() const { return DataDirectory() / L"config.json"; }
    std::filesystem::path I18nDirectory() const { return DataDirectory() / L"i18n"; }
    std::filesystem::path CustomIconDirectory() const { return DataDirectory() / L"icon"; }

    /// 确保 data、data\i18n、data\icon 三个基础目录均已创建。
    void EnsureRuntimeDirectories() const {
        std::error_code ec;
        std::filesystem::create_directories(DataDirectory(), ec);
        std::filesystem::create_directories(I18nDirectory(), ec);
        std::filesystem::create_directories(CustomIconDirectory(), ec);
    }

private:
    AppPaths() {
        wchar_t buf[32768]{};
        DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
        exePath_ = std::filesystem::path(std::wstring(buf, len)).lexically_normal();
        baseDir_ = exePath_.parent_path();

        std::wstring baseStr = baseDir_.wstring();
        while (!baseStr.empty() && (baseStr.back() == L'\\' || baseStr.back() == L'/')) {
            baseStr.pop_back();
        }
        baseDir_ = baseStr;
        baseDirWithSep_ = baseStr + L"\\";
        exeRelPath_ = exePath_.filename().wstring();
    }

    std::filesystem::path exePath_;
    std::filesystem::path baseDir_;
    std::wstring baseDirWithSep_;
    std::wstring exeRelPath_;
};

} // namespace pbox
