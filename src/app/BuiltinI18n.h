#pragma once

#include <map>
#include <string>
#include <vector>

namespace pbox {

/**
 * 软件本体内置的三套完整基础语言字典（UTF-8 存储，启动时按需自动写出至 data\i18n\）：
 * - 简体中文 (zh-CN)
 * - 繁体中文 (zh-TW)
 * - 英语 (en-US) —— 同时作为“跟随系统设置”无匹配翻译时的回退语言
 */
struct BuiltinLanguagePack {
    std::string code;
    std::string displayName;
    std::vector<std::string> culturePrefixes;
    std::map<std::string, std::string> strings;
};

/// 获取软件内置的全部三种基础语言包。
const std::vector<BuiltinLanguagePack>& GetBuiltinLanguagePacks();

} // namespace pbox
