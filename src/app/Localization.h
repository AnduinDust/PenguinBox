#pragma once

#include "AppPaths.h"
#include "BuiltinI18n.h"
#include "Models.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace pbox {

/**
 * 国际化（i18n）翻译管理服务。
 * - 翻译文件统一存放在 data\i18n\ 下；
 * - 启动时自动检测并生成内置的 zh-CN.json、zh-TW.json、en-US.json；
 * - 自动扫描并发现用户自行放入 data\i18n\ 的自定义 .json 翻译文件；
 * - 选择“跟随系统设置”时匹配当前 Windows UI 语言，若目录内无对应语言文件则严格回退英语（en-US）。
 */
class LocalizationService {
public:
    static LocalizationService& Instance() {
        static LocalizationService inst;
        return inst;
    }

    /// 确保 data\i18n 目录与内置三语 JSON 存在（已存在文件不覆盖，保留用户编辑）。
    void EnsureBuiltinFiles() const {
        namespace fs = std::filesystem;
        fs::path dir = AppPaths::Instance().I18nDirectory();
        std::error_code ec;
        fs::create_directories(dir, ec);

        for (const auto& pack : GetBuiltinLanguagePacks()) {
            fs::path fp = dir / (str::Utf8ToWide(pack.code) + L".json");
            if (!fs::exists(fp, ec)) {
                nlohmann::json doc;
                doc["_meta"] = {
                    {"code", pack.code},
                    {"displayName", pack.displayName},
                    {"culturePrefixes", pack.culturePrefixes}
                };
                doc["strings"] = pack.strings;
                std::ofstream ofs(fp, std::ios::binary | std::ios::trunc);
                if (ofs) {
                    ofs << doc.dump(2);
                }
            }
        }
    }

    /// 扫描 data\i18n 下所有可用语言文件，返回“跟随系统设置” + 内置三语 + 自定义语言列表。
    std::vector<LanguageOption> DiscoverAvailableLanguages() const {
        EnsureBuiltinFiles();
        namespace fs = std::filesystem;

        std::vector<LanguageOption> out;
        out.push_back(LanguageOption{ L"system", Get("settings.language.system"), {}, L"" });

        std::vector<LanguageOption> files;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(AppPaths::Instance().I18nDirectory(), ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (!str::EqualsIgnoreCase(entry.path().extension().wstring(), L".json")) continue;

            std::wstring stem = entry.path().stem().wstring();
            if (stem.empty() || str::EqualsIgnoreCase(stem, L"system")) continue;

            LanguageOption opt{};
            opt.code = stem;
            opt.filePath = entry.path().wstring();
            opt.displayName = stem;

            try {
                std::ifstream ifs(entry.path(), std::ios::binary);
                if (ifs) {
                    auto j = nlohmann::json::parse(ifs, nullptr, true, true);
                    if (j.contains("_meta") && j["_meta"].is_object()) {
                        const auto& meta = j["_meta"];
                        std::wstring mCode = meta.contains("code") && meta["code"].is_string()
                            ? str::Utf8ToWide(meta["code"]) : stem;
                        if (meta.contains("displayName") && meta["displayName"].is_string()) {
                            opt.displayName = str::Utf8ToWide(meta["displayName"]) + L" (" + mCode + L")";
                        }
                        if (meta.contains("culturePrefixes") && meta["culturePrefixes"].is_array()) {
                            for (const auto& p : meta["culturePrefixes"]) {
                                if (p.is_string()) opt.culturePrefixes.push_back(str::Utf8ToWide(p));
                            }
                        }
                    }
                }
            } catch (...) {
                continue; // 跳过损坏的自定义 JSON 文件
            }

            if (opt.culturePrefixes.empty()) {
                opt.culturePrefixes.push_back(stem);
            }
            files.push_back(std::move(opt));
        }

        // 内置三语置前，其余用户自定义语言按名称排序
        auto rank = [](const std::wstring& code) -> int {
            if (str::EqualsIgnoreCase(code, L"zh-CN")) return 0;
            if (str::EqualsIgnoreCase(code, L"zh-TW")) return 1;
            if (str::EqualsIgnoreCase(code, L"en-US")) return 2;
            return 10;
        };
        std::sort(files.begin(), files.end(), [&](const LanguageOption& a, const LanguageOption& b) {
            int ra = rank(a.code), rb = rank(b.code);
            if (ra != rb) return ra < rb;
            return _wcsicmp(a.displayName.c_str(), b.displayName.c_str()) < 0;
        });

        out.insert(out.end(), files.begin(), files.end());
        return out;
    }

    /// 加载并应用指定语言配置（"system" 或具体代码）。
    void ApplyLanguage(const std::wstring& configuredCode) {
        EnsureBuiltinFiles();
        configured_ = str::Trim(configuredCode).empty() ? L"system" : str::Trim(configuredCode);

        auto all = DiscoverAvailableLanguages();
        std::vector<LanguageOption> fileOpts;
        for (const auto& o : all) {
            if (!o.filePath.empty()) fileOpts.push_back(o);
        }

        const LanguageOption* chosen = nullptr;
        if (str::EqualsIgnoreCase(configured_, L"system")) {
            chosen = MatchSystemLocale(fileOpts);
            if (!chosen) {
                // 严格按要求：系统语言在 data\i18n 中无匹配时回退至英语
                for (const auto& o : fileOpts) {
                    if (str::EqualsIgnoreCase(o.code, L"en-US")) { chosen = &o; break; }
                }
            }
        } else {
            for (const auto& o : fileOpts) {
                if (str::EqualsIgnoreCase(o.code, configured_)) { chosen = &o; break; }
            }
            if (!chosen) {
                for (const auto& o : fileOpts) {
                    if (str::EqualsIgnoreCase(o.code, L"en-US")) { chosen = &o; break; }
                }
            }
        }

        // 以内置英语及对应内置语言包为兜底，再叠加磁盘上的翻译文件（兼容升级新增词条并保留用户编辑）
        active_ = englishFallback_;
        activeCode_ = L"en-US";

        if (chosen) {
            for (const auto& pack : GetBuiltinLanguagePacks()) {
                if (str::EqualsIgnoreCase(str::Utf8ToWide(pack.code), chosen->code)) {
                    for (const auto& kv : pack.strings) {
                        active_[kv.first] = str::Utf8ToWide(kv.second);
                    }
                    break;
                }
            }
        }

        if (chosen && !chosen->filePath.empty()) {
            try {
                std::ifstream ifs(std::filesystem::path(chosen->filePath), std::ios::binary);
                if (ifs) {
                    auto j = nlohmann::json::parse(ifs, nullptr, true, true);
                    const nlohmann::json* src = nullptr;
                    if (j.contains("strings") && j["strings"].is_object()) {
                        src = &j["strings"];
                    } else if (j.is_object()) {
                        src = &j;
                    }
                    if (src) {
                        for (auto it = src->begin(); it != src->end(); ++it) {
                            if (it.key() == "_meta") continue;
                            if (it.value().is_string()) {
                                active_[it.key()] = str::Utf8ToWide(it.value().get<std::string>());
                            }
                        }
                        activeCode_ = chosen->code;
                    }
                }
            } catch (...) {}
        }
    }

    std::wstring Get(const std::string& key) const {
        auto it = active_.find(key);
        if (it != active_.end()) return it->second;
        auto fb = englishFallback_.find(key);
        if (fb != englishFallback_.end()) return fb->second;
        return str::Utf8ToWide(key);
    }

    std::wstring Format(const std::string& key, const std::vector<std::wstring>& args) const {
        return str::FormatPlaceholders(Get(key), args);
    }

    const std::wstring& ActiveCode() const { return activeCode_; }

private:
    LocalizationService() {
        for (const auto& pack : GetBuiltinLanguagePacks()) {
            if (pack.code == "en-US") {
                for (const auto& kv : pack.strings) {
                    englishFallback_[kv.first] = str::Utf8ToWide(kv.second);
                }
                break;
            }
        }
        active_ = englishFallback_;
    }

    static const LanguageOption* MatchSystemLocale(const std::vector<LanguageOption>& opts) {
        wchar_t localeBuf[LOCALE_NAME_MAX_LENGTH]{};
        if (GetUserDefaultLocaleName(localeBuf, LOCALE_NAME_MAX_LENGTH) == 0) {
            return nullptr;
        }
        std::wstring locale = localeBuf; // 如 zh-CN / zh-TW / en-US / ja-JP

        // 1. 精确匹配语言码或前缀表
        for (const auto& o : opts) {
            if (str::EqualsIgnoreCase(o.code, locale)) return &o;
            for (const auto& p : o.culturePrefixes) {
                if (str::EqualsIgnoreCase(p, locale)) return &o;
            }
        }

        // 2. 中文简繁回退
        if (str::StartsWithIgnoreCase(locale, L"zh-")) {
            bool isHant = str::ContainsIgnoreCase(locale, L"TW") ||
                          str::ContainsIgnoreCase(locale, L"HK") ||
                          str::ContainsIgnoreCase(locale, L"MO") ||
                          str::ContainsIgnoreCase(locale, L"Hant");
            std::wstring target = isHant ? L"zh-TW" : L"zh-CN";
            for (const auto& o : opts) {
                if (str::EqualsIgnoreCase(o.code, target)) return &o;
            }
            return nullptr;
        }

        // 3. 其他语种双字母前缀匹配（如 en-GB -> en-US 或 fr-CA -> fr-FR）
        size_t dash = locale.find(L'-');
        std::wstring langOnly = (dash != std::wstring::npos) ? locale.substr(0, dash) : locale;
        for (const auto& o : opts) {
            if (str::EqualsIgnoreCase(o.code, langOnly) ||
                str::StartsWithIgnoreCase(o.code, langOnly + L"-")) {
                return &o;
            }
            for (const auto& p : o.culturePrefixes) {
                if (str::EqualsIgnoreCase(p, langOnly) ||
                    str::StartsWithIgnoreCase(p, langOnly + L"-")) {
                    return &o;
                }
            }
        }
        return nullptr;
    }

    std::map<std::string, std::wstring> englishFallback_;
    std::map<std::string, std::wstring> active_;
    std::wstring configured_ = L"system";
    std::wstring activeCode_ = L"en-US";
};

} // namespace pbox
