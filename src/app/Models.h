#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "common/AppVersion.h"
#include "common/StringUtil.h"

namespace pbox {

/// 特殊分组标识：固定置顶且不可删除的“硬件信息”分组。
inline constexpr const wchar_t* kHardwareGroupId = L"__HARDWARE_INFO__";

/// 启动分组策略标识：自动恢复上次退出/切换时最后打开的分组。
inline constexpr const wchar_t* kStartupGroupLastOpened = L"__LAST_OPENED__";

/// 外观主题模式枚举。
enum class AppThemeMode {
    System = 0, // 跟随 Windows 系统应用主题
    Light  = 1, // 浅色模式
    Dark   = 2  // 深色模式
};

/// 工具目标类型（自动识别）。
enum class ToolTargetType {
    Unknown = 0,
    File    = 1, // 本地文件：双击打开或运行
    Folder  = 2, // 本地文件夹：双击呼出文件资源管理器
    Url     = 3  // 网址 URL：双击使用系统默认浏览器打开
};

/// 便携式自解压释放程序打包时的默认参数。
struct PortableInstallerDefaults {
    std::wstring defaultExtractPath = L"C:\\Program Files\\PenguinBox";
    bool createDesktopShortcutByDefault = true;
    bool createStartMenuShortcutByDefault = true;
};

/// 单个工具快捷方式数据模型。
struct ToolShortcut {
    std::wstring id;
    std::wstring name;           // 工具名称（最多 3 行，回车 \n 分行；超限显示 #####）
    std::wstring target;         // 统一存储相对路径（仅限软件同级或子目录）或 URL
    bool useCustomIcon = false;  // false: 自动目标图标；true: 使用 data\icon 内自定义图标
    std::wstring customIconPath; // 自定义图标相对路径（如 data\icon\xxx.png）
    bool runAsAdmin = false;     // 是否始终以管理员身份打开本地可执行程序或脚本等文件
};

/// 用户自定义分组数据模型。
struct ToolGroup {
    std::wstring id;
    std::wstring name;           // 分组名称（单行显示；超限显示 #####）
    std::vector<ToolShortcut> tools;
};

/// 应用程序主配置模型（持久化于 data\config.json）。
struct AppConfig {
    std::wstring configVersion = AppVersion::kCurrentW;
    AppThemeMode theme = AppThemeMode::System;
    std::wstring language = L"system"; // "system" 或 data\i18n 下 .json 文件名（不含后缀）
    bool autoScale = true;             // 自动根据显示器分辨率和系统 DPI 缩放
    double customScale = 1.0;          // 自定义缩放比例（0.50 ~ 2.50）
    int maxVisibleGroupsWithoutScroll = 8; // 左侧无滚动条最多分组数（含固定“硬件信息”分组）
    int gridColumns = 4;               // 右侧网格每行列数
    int gridRows = 3;                  // 右侧无滚动条最多行数
    std::wstring startupGroup = kHardwareGroupId;        // 启动时默认选中的分组（"__LAST_OPENED__" / "__HARDWARE_INFO__" / 用户分组 ID）
    std::wstring lastSelectedGroupId = kHardwareGroupId; // 上次最后打开的分组 ID
    bool showUiTooltips = false;                         // 是否显示用户界面悬停提示气泡（默认隐藏）
    bool enableContextMenuOpenLocation = true;           // 工具右键菜单：打开文件所在的位置（默认开启）
    bool enableContextMenuCopyPath = true;               // 工具右键菜单：复制文件地址（不带引号，默认开启）
    PortableInstallerDefaults installerDefaults;
    std::vector<ToolGroup> groups;

    /// 将所有数值型与引用型配置项钳制在安全合理范围内，避免手工误改配置导致异常。
    void Sanitize() {
        if (str::Trim(language).empty()) language = L"system";
        customScale = std::clamp(customScale, 0.50, 2.50);
        maxVisibleGroupsWithoutScroll = std::clamp(maxVisibleGroupsWithoutScroll, 3, 20);
        gridColumns = std::clamp(gridColumns, 2, 10);
        gridRows = std::clamp(gridRows, 1, 8);
        if (str::Trim(installerDefaults.defaultExtractPath).empty()) {
            installerDefaults.defaultExtractPath = L"C:\\Program Files\\PenguinBox";
        }
        for (auto& g : groups) {
            if (g.id.empty()) g.id = str::GenerateGuidHex();
            for (auto& t : g.tools) {
                if (t.id.empty()) t.id = str::GenerateGuidHex();
            }
        }
        auto groupExists = [&](const std::wstring& id) {
            if (id == kHardwareGroupId) return true;
            for (const auto& g : groups) {
                if (g.id == id) return true;
            }
            return false;
        };
        if (startupGroup != kStartupGroupLastOpened && !groupExists(startupGroup)) {
            startupGroup = kHardwareGroupId;
        }
        if (!groupExists(lastSelectedGroupId)) {
            lastSelectedGroupId = kHardwareGroupId;
        }
    }
};

/// data\i18n 目录下扫描到的可用语言条目。
struct LanguageOption {
    std::wstring code;            // 如 "system"、"zh-CN"、"zh-TW"、"en-US" 或自定义文件名
    std::wstring displayName;     // 下拉菜单展示名称
    std::vector<std::wstring> culturePrefixes;
    std::wstring filePath;        // 对应 JSON 完整路径（"system" 时为空）
};

/// 硬件属性明细项。
struct HardwareProperty {
    std::string labelKey; // i18n 词条键名
    std::wstring value;   // 格式化属性值
};

/// 单个物理硬件设备条目。
struct HardwareEntry {
    std::wstring header;
    std::vector<HardwareProperty> properties;
};

/// 硬件信息分类卡片。
struct HardwareCategory {
    std::string titleKey;
    std::string iconKind; // "os" / "cpu" / "mb" / "ram" / "gpu" / "disk" / "monitor" / "net" / "audio" / "battery"
    std::vector<HardwareEntry> entries;
};

/// 完整本机物理硬件快照。
struct HardwareSnapshot {
    std::wstring collectedTimeStr;
    std::vector<HardwareCategory> categories;
};

} // namespace pbox
