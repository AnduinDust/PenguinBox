#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwmapi.h>

#include "Models.h"

namespace pbox {

/// Direct2D 统一浅色/深色主题调色板（与原视觉规范保持一致的清爽蓝 + 纸箱暖琥珀配色）。
struct ThemePalette {
    bool isDark = false;

    D2D1_COLOR_F windowBg{};
    D2D1_COLOR_F titleBarBg{};
    D2D1_COLOR_F sidebarBg{};
    D2D1_COLOR_F surfaceBg{};
    D2D1_COLOR_F cardBg{};
    D2D1_COLOR_F cardHoverBg{};
    D2D1_COLOR_F cardPressedBg{};
    D2D1_COLOR_F inputBg{};
    D2D1_COLOR_F subtleBg{};

    D2D1_COLOR_F border{};
    D2D1_COLOR_F borderStrong{};

    D2D1_COLOR_F textPrimary{};
    D2D1_COLOR_F textSecondary{};
    D2D1_COLOR_F textMuted{};
    D2D1_COLOR_F wordmarkPenguin{};
    D2D1_COLOR_F wordmarkBox{};

    D2D1_COLOR_F accent{};
    D2D1_COLOR_F accentHover{};
    D2D1_COLOR_F accentSoftBg{};
    D2D1_COLOR_F accentText{};

    D2D1_COLOR_F editAccent{};
    D2D1_COLOR_F editSoftBg{};
    D2D1_COLOR_F editBorder{};
    D2D1_COLOR_F editBtnBg{};
    D2D1_COLOR_F editBtnHoverBg{};
    D2D1_COLOR_F editBtnBorder{};
    D2D1_COLOR_F editBtnText{};

    D2D1_COLOR_F danger{};
    D2D1_COLOR_F dangerHover{};
    D2D1_COLOR_F dangerSoftBg{};

    D2D1_COLOR_F success{};
    D2D1_COLOR_F modalScrim{};
    D2D1_COLOR_F scrollThumb{};
    D2D1_COLOR_F scrollThumbHover{};

    COLORREF inputBgRgb = RGB(255, 255, 255);
    COLORREF textPrimaryRgb = RGB(26, 35, 50);
};

inline D2D1_COLOR_F HexColor(uint32_t rgb, float a = 1.0f) {
    return D2D1::ColorF(
        ((rgb >> 16) & 0xFF) / 255.0f,
        ((rgb >> 8) & 0xFF) / 255.0f,
        (rgb & 0xFF) / 255.0f,
        a);
}

/// 查询 Windows 注册表判断当前系统应用是否处于深色模式（AppsUseLightTheme == 0）。
inline bool DetectWindowsDarkMode() {
    DWORD val = 1;
    DWORD sz = sizeof(val);
    if (RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme",
            RRF_RT_REG_DWORD,
            nullptr,
            &val,
            &sz) == ERROR_SUCCESS) {
        return val == 0;
    }
    return false;
}

inline bool ResolveEffectiveDark(AppThemeMode mode) {
    switch (mode) {
        case AppThemeMode::Dark:  return true;
        case AppThemeMode::Light: return false;
        default:                  return DetectWindowsDarkMode();
    }
}

inline ThemePalette MakeThemePalette(bool dark) {
    ThemePalette p{};
    p.isDark = dark;
    if (!dark) {
        // 20A-S1 品牌浅色系：柔雾冰蓝底 (#F4F7FB) + 企鹅深靛蓝字 (#1F2A44) + 复古铁皮银蓝 (#5A6E8C/#3D6699) + 暖金喙部点缀
        p.windowBg         = HexColor(0xF4F7FB);
        p.titleBarBg       = HexColor(0xFFFFFF);
        p.sidebarBg        = HexColor(0xEBF0F6);
        p.surfaceBg        = HexColor(0xFFFFFF);
        p.cardBg           = HexColor(0xFFFFFF);
        p.cardHoverBg      = HexColor(0xEFF5FC);
        p.cardPressedBg    = HexColor(0xE2ECF8);
        p.inputBg          = HexColor(0xFFFFFF);
        p.subtleBg         = HexColor(0xE5ECF5);
        p.border           = HexColor(0xD6E0EC);
        p.borderStrong     = HexColor(0xB4C3D6);
        p.textPrimary      = HexColor(0x1F2A44);
        p.textSecondary    = HexColor(0x52647F);
        p.textMuted        = HexColor(0x7D8FA8);
        p.wordmarkPenguin  = HexColor(0x1F2A44);
        p.wordmarkBox      = HexColor(0x5A6E8C);
        p.accent           = HexColor(0x3D6699);
        p.accentHover      = HexColor(0x2E527E);
        p.accentSoftBg     = HexColor(0xE0EAF6);
        p.accentText       = HexColor(0xFFFFFF);
        p.editAccent       = HexColor(0xB87514);
        p.editSoftBg       = HexColor(0xFEF5DF);
        p.editBorder       = HexColor(0xE5A938);
        p.editBtnBg        = HexColor(0xD18717);
        p.editBtnHoverBg   = HexColor(0xB37010);
        p.editBtnBorder    = HexColor(0xD18717);
        p.editBtnText      = HexColor(0xFFFFFF);
        p.danger           = HexColor(0xDC2626);
        p.dangerHover      = HexColor(0xB91C1C);
        p.dangerSoftBg     = HexColor(0xFEE2E2);
        p.success          = HexColor(0x16A34A);
        p.modalScrim       = HexColor(0x141C2E, 0.46f);
        p.scrollThumb      = HexColor(0xBCC9D9);
        p.scrollThumbHover = HexColor(0x96A9C0);
        p.inputBgRgb       = RGB(255, 255, 255);
        p.textPrimaryRgb   = RGB(31, 42, 68);
    } else {
        // 20A-S1 品牌深色系（OLED 友好）：柔雾深靛夜空 (#111622) + 冷银蓝次级文字 (#9CB1CB) + 柔和银蓝主色 (#638EC4) + 低眩光暖金喙部编辑态
        p.windowBg         = HexColor(0x111622);
        p.titleBarBg       = HexColor(0x171E2E);
        p.sidebarBg        = HexColor(0x141A28);
        p.surfaceBg        = HexColor(0x1B2335);
        p.cardBg           = HexColor(0x20293E);
        p.cardHoverBg      = HexColor(0x27324C);
        p.cardPressedBg    = HexColor(0x303E5E);
        p.inputBg          = HexColor(0x141A28);
        p.subtleBg         = HexColor(0x263148);
        p.border           = HexColor(0x2C3852);
        p.borderStrong     = HexColor(0x3E4F70);
        p.textPrimary      = HexColor(0xF4F7FC);
        p.textSecondary    = HexColor(0x9CB1CB);
        p.textMuted        = HexColor(0x6D819E);
        p.wordmarkPenguin  = HexColor(0xF4F7FC);
        p.wordmarkBox      = HexColor(0x9CB1CB);
        p.accent           = HexColor(0x638EC4);
        p.accentHover      = HexColor(0x7AA3D6);
        p.accentSoftBg     = HexColor(0x1E2E4A);
        p.accentText       = HexColor(0xFFFFFF);
        p.editAccent       = HexColor(0xE5B456);
        p.editSoftBg       = HexColor(0x2A2215);
        p.editBorder       = HexColor(0x7A5B24);
        p.editBtnBg        = HexColor(0x443317);
        p.editBtnHoverBg   = HexColor(0x59431F);
        p.editBtnBorder    = HexColor(0xA87D34);
        p.editBtnText      = HexColor(0xF5D693);
        p.danger           = HexColor(0xEF4444);
        p.dangerHover      = HexColor(0xF87171);
        p.dangerSoftBg     = HexColor(0x3F1D22);
        p.success          = HexColor(0x22C55E);
        p.modalScrim       = HexColor(0x090D17, 0.64f);
        p.scrollThumb      = HexColor(0x394866);
        p.scrollThumbHover = HexColor(0x52668C);
        p.inputBgRgb       = RGB(20, 26, 40);
        p.textPrimaryRgb   = RGB(244, 247, 252);
    }
    return p;
}

/// 同步设置 Windows DWM 窗口暗色边框与 Win11 原生微圆角效果（兼容 Win10 20H2 / Server 2022 / Win11）。
inline void ApplyWindowDwmAttributes(HWND hwnd, bool dark) {
    if (!hwnd) return;
    BOOL useDark = dark ? TRUE : FALSE;
    // Win10 2004+ / Server 2022 / Win11 使用属性 20，旧版回退属性 19
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &useDark, sizeof(useDark)))) {
        DwmSetWindowAttribute(hwnd, 19, &useDark, sizeof(useDark));
    }
    // Win11 原生窗口阴影与小圆角（Win10/Server2022 不支持时安全忽略）
    DWORD cornerPref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
}

} // namespace pbox
