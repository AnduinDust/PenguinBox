#pragma once

#include "AppPaths.h"
#include "Models.h"
#include "nlohmann/json.hpp"

#include <filesystem>
#include <fstream>
#include <mutex>

namespace pbox {

/**
 * 配置文件读写与自动重建服务（对应 data\config.json）。
 * - 若不存在或文件损坏，自动备份损坏文件并重新生成干净默认配置；
 * - 写入采用“临时文件 -> MoveFileExW(MOVEFILE_REPLACE_EXISTING)”原子替换，避免意外断电损坏配置。
 */
class ConfigService {
public:
    AppConfig& Current() { return config_; }
    const AppConfig& Current() const { return config_; }

    /// 加载 data\config.json；缺失或损坏时自动重新生成并保存。
    AppConfig& LoadOrCreate() {
        std::lock_guard<std::mutex> lock(mtx_);
        namespace fs = std::filesystem;
        fs::path path = AppPaths::Instance().ConfigFilePath();
        std::error_code ec;

        if (!fs::exists(path, ec)) {
            config_ = CreateDefault();
            SaveUnlocked();
            return config_;
        }

        try {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) {
                config_ = CreateDefault();
                SaveUnlocked();
                return config_;
            }
            auto j = nlohmann::json::parse(ifs, nullptr, true, true);
            config_ = FromJson(j);
            config_.Sanitize();
            return config_;
        } catch (...) {
            // 损坏时备份并重建
            fs::path bak = path.wstring() + L".corrupted.bak";
            fs::copy_file(path, bak, fs::copy_options::overwrite_existing, ec);
            config_ = CreateDefault();
            SaveUnlocked();
            return config_;
        }
    }

    void Save() {
        std::lock_guard<std::mutex> lock(mtx_);
        config_.Sanitize();
        config_.configVersion = AppVersion::kCurrentW;
        SaveUnlocked();
    }

    /// 退出前若发现配置文件在运行期间被外部删除，自动重新生成。
    void EnsureExists() {
        std::lock_guard<std::mutex> lock(mtx_);
        std::error_code ec;
        if (!std::filesystem::exists(AppPaths::Instance().ConfigFilePath(), ec)) {
            SaveUnlocked();
        }
    }

private:
    static AppConfig CreateDefault() {
        AppConfig cfg{};
        cfg.Sanitize();
        return cfg;
    }

    static std::string ThemeToStr(AppThemeMode m) {
        switch (m) {
            case AppThemeMode::Light: return "Light";
            case AppThemeMode::Dark:  return "Dark";
            default:                  return "System";
        }
    }

    static AppThemeMode StrToTheme(const std::string& s) {
        std::wstring w = str::Utf8ToWide(s);
        if (str::EqualsIgnoreCase(w, L"Light")) return AppThemeMode::Light;
        if (str::EqualsIgnoreCase(w, L"Dark"))  return AppThemeMode::Dark;
        return AppThemeMode::System;
    }

    static nlohmann::json ToJson(const AppConfig& c) {
        nlohmann::json groups = nlohmann::json::array();
        for (const auto& g : c.groups) {
            nlohmann::json tools = nlohmann::json::array();
            for (const auto& t : g.tools) {
                tools.push_back({
                    {"Id", str::WideToUtf8(t.id)},
                    {"Name", str::WideToUtf8(t.name)},
                    {"Target", str::WideToUtf8(t.target)},
                    {"UseCustomIcon", t.useCustomIcon},
                    {"CustomIconPath", str::WideToUtf8(t.customIconPath)},
                    {"RunAsAdmin", t.runAsAdmin}
                });
            }
            groups.push_back({
                {"Id", str::WideToUtf8(g.id)},
                {"Name", str::WideToUtf8(g.name)},
                {"Tools", tools}
            });
        }

        return nlohmann::json{
            {"ConfigVersion", str::WideToUtf8(c.configVersion)},
            {"Theme", ThemeToStr(c.theme)},
            {"Language", str::WideToUtf8(c.language)},
            {"AutoScale", c.autoScale},
            {"CustomScale", c.customScale},
            {"MaxVisibleGroupsWithoutScroll", c.maxVisibleGroupsWithoutScroll},
            {"GridColumns", c.gridColumns},
            {"GridRows", c.gridRows},
            {"StartupGroup", str::WideToUtf8(c.startupGroup)},
            {"LastSelectedGroupId", str::WideToUtf8(c.lastSelectedGroupId)},
            {"ShowUiTooltips", c.showUiTooltips},
            {"EnableContextMenuOpenLocation", c.enableContextMenuOpenLocation},
            {"EnableContextMenuCopyPath", c.enableContextMenuCopyPath},
            {"InstallerDefaults", {
                {"DefaultExtractPath", str::WideToUtf8(c.installerDefaults.defaultExtractPath)},
                {"CreateDesktopShortcutByDefault", c.installerDefaults.createDesktopShortcutByDefault},
                {"CreateStartMenuShortcutByDefault", c.installerDefaults.createStartMenuShortcutByDefault}
            }},
            {"Groups", groups}
        };
    }

    static AppConfig FromJson(const nlohmann::json& j) {
        AppConfig c{};
        if (!j.is_object()) return c;

        if (j.contains("ConfigVersion") && j["ConfigVersion"].is_string())
            c.configVersion = str::Utf8ToWide(j["ConfigVersion"]);
        if (j.contains("Theme") && j["Theme"].is_string())
            c.theme = StrToTheme(j["Theme"]);
        if (j.contains("Language") && j["Language"].is_string())
            c.language = str::Utf8ToWide(j["Language"]);
        if (j.contains("AutoScale") && j["AutoScale"].is_boolean())
            c.autoScale = j["AutoScale"];
        if (j.contains("CustomScale") && j["CustomScale"].is_number())
            c.customScale = j["CustomScale"];
        if (j.contains("MaxVisibleGroupsWithoutScroll") && j["MaxVisibleGroupsWithoutScroll"].is_number_integer())
            c.maxVisibleGroupsWithoutScroll = j["MaxVisibleGroupsWithoutScroll"];
        if (j.contains("GridColumns") && j["GridColumns"].is_number_integer())
            c.gridColumns = j["GridColumns"];
        if (j.contains("GridRows") && j["GridRows"].is_number_integer())
            c.gridRows = j["GridRows"];
        if (j.contains("StartupGroup") && j["StartupGroup"].is_string())
            c.startupGroup = str::Utf8ToWide(j["StartupGroup"]);
        if (j.contains("LastSelectedGroupId") && j["LastSelectedGroupId"].is_string())
            c.lastSelectedGroupId = str::Utf8ToWide(j["LastSelectedGroupId"]);
        if (j.contains("ShowUiTooltips") && j["ShowUiTooltips"].is_boolean())
            c.showUiTooltips = j["ShowUiTooltips"];
        if (j.contains("EnableContextMenuOpenLocation") && j["EnableContextMenuOpenLocation"].is_boolean())
            c.enableContextMenuOpenLocation = j["EnableContextMenuOpenLocation"];
        if (j.contains("EnableContextMenuCopyPath") && j["EnableContextMenuCopyPath"].is_boolean())
            c.enableContextMenuCopyPath = j["EnableContextMenuCopyPath"];

        if (j.contains("InstallerDefaults") && j["InstallerDefaults"].is_object()) {
            const auto& d = j["InstallerDefaults"];
            if (d.contains("DefaultExtractPath") && d["DefaultExtractPath"].is_string())
                c.installerDefaults.defaultExtractPath = str::Utf8ToWide(d["DefaultExtractPath"]);
            if (d.contains("CreateDesktopShortcutByDefault") && d["CreateDesktopShortcutByDefault"].is_boolean())
                c.installerDefaults.createDesktopShortcutByDefault = d["CreateDesktopShortcutByDefault"];
            if (d.contains("CreateStartMenuShortcutByDefault") && d["CreateStartMenuShortcutByDefault"].is_boolean())
                c.installerDefaults.createStartMenuShortcutByDefault = d["CreateStartMenuShortcutByDefault"];
        }

        if (j.contains("Groups") && j["Groups"].is_array()) {
            for (const auto& gj : j["Groups"]) {
                if (!gj.is_object()) continue;
                ToolGroup g{};
                if (gj.contains("Id") && gj["Id"].is_string()) g.id = str::Utf8ToWide(gj["Id"]);
                if (gj.contains("Name") && gj["Name"].is_string()) g.name = str::Utf8ToWide(gj["Name"]);
                if (gj.contains("Tools") && gj["Tools"].is_array()) {
                    for (const auto& tj : gj["Tools"]) {
                        if (!tj.is_object()) continue;
                        ToolShortcut t{};
                        if (tj.contains("Id") && tj["Id"].is_string()) t.id = str::Utf8ToWide(tj["Id"]);
                        if (tj.contains("Name") && tj["Name"].is_string()) t.name = str::Utf8ToWide(tj["Name"]);
                        if (tj.contains("Target") && tj["Target"].is_string()) t.target = str::Utf8ToWide(tj["Target"]);
                        if (tj.contains("UseCustomIcon") && tj["UseCustomIcon"].is_boolean()) t.useCustomIcon = tj["UseCustomIcon"];
                        if (tj.contains("CustomIconPath") && tj["CustomIconPath"].is_string()) t.customIconPath = str::Utf8ToWide(tj["CustomIconPath"]);
                        if (tj.contains("RunAsAdmin") && tj["RunAsAdmin"].is_boolean()) t.runAsAdmin = tj["RunAsAdmin"];
                        g.tools.push_back(std::move(t));
                    }
                }
                c.groups.push_back(std::move(g));
            }
        }
        return c;
    }

    void SaveUnlocked() const {
        namespace fs = std::filesystem;
        fs::path target = AppPaths::Instance().ConfigFilePath();
        std::error_code ec;
        fs::create_directories(target.parent_path(), ec);

        fs::path tmp = target.wstring() + L".tmp";
        {
            std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
            if (!ofs) return;
            ofs << ToJson(config_).dump(2);
        }
        MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }

    std::mutex mtx_;
    AppConfig config_;
};

} // namespace pbox
