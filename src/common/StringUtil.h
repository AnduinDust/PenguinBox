#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace pbox {

/**
 * UTF-8 与 UTF-16（Windows 宽字符）双向转换与字符串处理工具集。
 * 所有磁盘 JSON 文件统一采用无 BOM 的 UTF-8 编码，所有 Win32 API 统一采用 Unicode 宽字符版本（*W）。
 */
namespace str {

/// 将 UTF-8 字符串安全转换为 Windows UTF-16 宽字符串。
inline std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
    return out;
}

/// 将 Windows UTF-16 宽字符串安全转换为 UTF-8 字符串。
inline std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), len, nullptr, nullptr);
    return out;
}

/// 去除宽字符串首尾空白字符（空格、制表符、回车、换行）。
inline std::wstring Trim(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) --end;
    return s.substr(start, end - start);
}

/// 去除 UTF-8 字符串首尾空白字符。
inline std::string TrimUtf8(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && static_cast<unsigned char>(s[start]) <= 0x20) ++start;
    size_t end = s.size();
    while (end > start && static_cast<unsigned char>(s[end - 1]) <= 0x20) --end;
    return s.substr(start, end - start);
}

/// 将宽字符串转换为小写（基于 Windows 区域无关映射，适用于路径与标识符比较）。
inline std::wstring ToLower(std::wstring s) {
    for (auto& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return s;
}

/// 忽略大小写判断两段宽字符串是否相等。
inline bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

/// 忽略大小写判断宽字符串是否以指定前缀开头。
inline bool StartsWithIgnoreCase(const std::wstring& text, const std::wstring& prefix) {
    if (prefix.size() > text.size()) return false;
    return _wcsnicmp(text.c_str(), prefix.c_str(), prefix.size()) == 0;
}

/// 忽略大小写判断宽字符串是否以指定后缀结尾。
inline bool EndsWithIgnoreCase(const std::wstring& text, const std::wstring& suffix) {
    if (suffix.size() > text.size()) return false;
    return _wcsicmp(text.c_str() + (text.size() - suffix.size()), suffix.c_str()) == 0;
}

/// 忽略大小写判断宽字符串是否包含子串。
inline bool ContainsIgnoreCase(const std::wstring& text, const std::wstring& sub) {
    if (sub.empty()) return true;
    std::wstring tl = ToLower(text);
    std::wstring sl = ToLower(sub);
    return tl.find(sl) != std::wstring::npos;
}

/// 替换全部匹配子串。
inline std::wstring ReplaceAll(std::wstring text, const std::wstring& from, const std::wstring& to) {
    if (from.empty()) return text;
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::wstring::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

/// 标准化换行符（将 \r\n 和 \r 统一转为 \n）。
inline std::wstring NormalizeNewlines(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\r') {
            out.push_back(L'\n');
            if (i + 1 < text.size() && text[i + 1] == L'\n') ++i;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

/// 将 \n 转换为 Win32 EDIT 控件所需的 \r\n。
inline std::wstring ToCrLf(const std::wstring& text) {
    std::wstring norm = NormalizeNewlines(text);
    return ReplaceAll(norm, L"\n", L"\r\n");
}

/// 按换行符拆分宽字符串（保留空行，用于精确计算工具名称行数）。
inline std::vector<std::wstring> SplitLines(const std::wstring& text) {
    std::wstring norm = NormalizeNewlines(text);
    std::vector<std::wstring> lines;
    size_t start = 0;
    while (true) {
        size_t pos = norm.find(L'\n', start);
        if (pos == std::wstring::npos) {
            lines.push_back(norm.substr(start));
            break;
        }
        lines.push_back(norm.substr(start, pos - start));
        start = pos + 1;
    }
    return lines;
}

/// 支持 {0}, {1}, {2}... 占位符替换的国际化格式化函数。
inline std::wstring FormatPlaceholders(const std::wstring& tmpl, const std::vector<std::wstring>& args) {
    std::wstring out = tmpl;
    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring token = L"{" + std::to_wstring(i) + L"}";
        out = ReplaceAll(out, token, args[i]);
    }
    return out;
}

/// 将字节大小格式化为易读单位（B / KB / MB / GB / TB）。
inline std::wstring FormatBytes(uint64_t bytes) {
    static constexpr const wchar_t* kUnits[] = { L"B", L"KB", L"MB", L"GB", L"TB" };
    double val = static_cast<double>(bytes);
    int idx = 0;
    while (val >= 1024.0 && idx < 4) {
        val /= 1024.0;
        ++idx;
    }
    std::wostringstream oss;
    if (idx == 0) {
        oss << bytes << L" B";
    } else {
        oss << std::fixed << std::setprecision(2) << val << L" " << kUnits[idx];
    }
    return oss.str();
}

/// 生成小写随机 32 位十六进制唯一 ID（用于分组与工具快捷方式 ID）。
inline std::wstring GenerateGuidHex() {
    GUID g{};
    CoCreateGuid(&g);
    wchar_t buf[40]{};
    swprintf_s(buf, L"%08x%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x",
        g.Data1, g.Data2, g.Data3,
        g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
        g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

} // namespace str
} // namespace pbox
