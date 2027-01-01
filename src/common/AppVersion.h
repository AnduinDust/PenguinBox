#pragma once

#include <string>

namespace pbox {

/**
 * 软件版本号常量定义。
 *
 * 【版本号命名规则】：
 * - 第一位（主版本号 Major）：自 0 开始。当功能模块有较大变动（如增加大模块或整体架构变化）时 +1，且二、三位归零。
 * - 第二位（次版本号 Minor）：仅初始时自 1 开始。当功能有一定增加或变化时 +1，且第三位归零。
 * - 第三位（修订版本号 Patch）：自 0 开始。一般为 Bug 修复或改动极小时 +1。
 * - 软件初始版本号固定为：0.1.0。
 */
struct AppVersion {
    static constexpr int kMajor = 1;
    static constexpr int kMinor = 4;
    static constexpr int kPatch = 0;

    static constexpr const wchar_t* kAppNameW = L"PenguinBox";
    static constexpr const char* kAppNameUtf8 = "PenguinBox";

    static constexpr const wchar_t* kCurrentW = L"1.4.0";
    static constexpr const char* kCurrentUtf8 = "1.4.0";

    static constexpr const wchar_t* kDisplayW = L"v1.4.0";
    static constexpr const char* kDisplayUtf8 = "v1.4.0";
};

} // namespace pbox
