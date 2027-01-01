#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <map>
#include <string>

#include "IconService.h"
#include "Theme.h"

namespace pbox {

/**
 * Direct2D + DirectWrite 高精度矢量绘制辅助器。
 * 统一封装圆角卡片、阴影、按钮、单选/复选框、滚动条、内置矢量图标（损坏图标/网页地球/硬件分类图标）
 * 以及严格实现“分组单行 / 工具三行回车，溢出变 ##### 并垂直水平居中”的文字绘制器。
 */
class D2DCanvas {
public:
    bool InitFactories();
    bool EnsureRenderTarget(HWND hwnd, UINT pixelW, UINT pixelH);
    void Resize(UINT pixelW, UINT pixelH);
    void DiscardDeviceResources();

    ID2D1HwndRenderTarget* Target() const { return rt_.Get(); }
    IDWriteFactory* DWrite() const { return dwrite_.Get(); }

    /// 获取或创建缓存的 DirectWrite 字体格式（自动按字号与字重缓存，避免每帧重复创建）。
    IDWriteTextFormat* GetTextFormat(float fontSize, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        bool wrap = false);

    ID2D1SolidColorBrush* Brush(const D2D1_COLOR_F& color);

    void FillRoundRect(const D2D1_RECT_F& rc, float radius, const D2D1_COLOR_F& fill);
    void DrawRoundRect(const D2D1_RECT_F& rc, float radius, const D2D1_COLOR_F& stroke, float strokeW = 1.0f);
    void FillAndStrokeRoundRect(const D2D1_RECT_F& rc, float radius, const D2D1_COLOR_F& fill, const D2D1_COLOR_F& stroke, float strokeW = 1.0f);
    void DrawDropShadow(const D2D1_RECT_F& rc, float radius, float alpha = 0.22f);

    /// 常规文本绘制（可选自动折行、尾部省略号）。
    void DrawTextSimple(
        const std::wstring& text,
        const D2D1_RECT_F& rc,
        float fontSize,
        const D2D1_COLOR_F& color,
        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        bool wrap = false,
        bool ellipsis = false);

    /// 精确测量折行文本在给定宽度下的渲染高度（用于硬件信息卡片与弹窗动态排布）。
    float MeasureWrappedHeight(const std::wstring& text, float maxWidth, float fontSize, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL);

    /**
     * 严格实现 PenguinBox 文本溢出规则（水平与垂直双居中）：
     * - maxLines == 1（分组名称）：单行不折行；超宽/超高/含换行则整个名称显示 "#####"；
     * - maxLines == 3（工具名称）：仅按回车 \n 分行，至多 3 行；超 3 行或任一行超宽或总高超高则整个名称显示 "#####"。
     */
    void DrawOverflowHashText(
        const std::wstring& rawText,
        const D2D1_RECT_F& rc,
        int maxLines,
        float fontSize,
        const D2D1_COLOR_F& color,
        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL);

    /// 使用 Direct2D 1.1 高质量三次样条抗锯齿绘制位图（自动回退至线性插值）。
    void DrawBitmapHQ(ID2D1Bitmap* bmp, const D2D1_RECT_F& rc, float opacity = 1.0f);

    /// 绘制工具图标（自动分发位图、矢量地球 URL、矢量损坏图标或缺失占位图）。
    void DrawResolvedIcon(const ResolvedIcon& icon, const D2D1_RECT_F& rc);

    /// 使用纯原生 Direct2D 矢量几何与渐变绘制 20A-S1 银蓝铁皮桶小企鹅主标（任意缩放比例下 100% 矢量抗锯齿无锯齿）。
    void DrawBrandLogoVector(const D2D1_RECT_F& rc, float opacity = 1.0f);

    /// 在工具图标右下角绘制精致的 UAC 管理员盾牌小角标（品牌钢蓝 + 暖金双色，矢量无锯齿）。
    void DrawAdminShieldBadge(const D2D1_RECT_F& iconRc, const ThemePalette& pal);

    /// 使用原生 DirectWrite 绘制无模糊、微圆角双色品牌字标（Penguin + Box），返回实际绘制宽度。
    float DrawBrandWordmark(const D2D1_RECT_F& rc, const ThemePalette& pal);

    /// 绘制“损坏的图标”矢量警示图（裂开的红色虚线相框 + 右下角红叉角标）。
    void DrawBrokenIconVector(const D2D1_RECT_F& rc);

    /// 绘制 URL 网址蓝色地球矢量图。
    void DrawUrlGlobeVector(const D2D1_RECT_F& rc);

    /// 绘制本地目标缺失时的问号文件矢量图。
    void DrawMissingTargetVector(const D2D1_RECT_F& rc);

    /// 绘制硬件信息页分类小图标（纯矢量几何绘制，不依赖任何特定图标字体，WinPE 下也完美显示）。
    void DrawHardwareCategoryIcon(const std::string& kind, const D2D1_RECT_F& rc, const ThemePalette& pal);

    /// 绘制精致细长垂直滚动条。
    void DrawScrollbar(const D2D1_RECT_F& trackRc, float contentHeight, float viewHeight, float scrollOffset, const ThemePalette& pal, bool hovered);

private:
    void EnsureBrandLogoGeometries();

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> dc_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> sharedBrush_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> dashedStroke_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundCapStroke_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> wordmarkFormat_;

    // 预构建的 20A-S1 品牌主标矢量几何（设备无关资源，零每帧重建开销，任意缩放清晰无锯齿）
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoPenguinGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoFaceGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoBeakGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoBodyGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoShadowArcGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoCanRimGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoHandleGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoStepGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoLidGeom_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> logoLidRimGeom_;

    struct FormatKey {
        int sizeTenths;
        int weight;
        int hAlign;
        int vAlign;
        bool wrap;
        bool operator<(const FormatKey& o) const {
            if (sizeTenths != o.sizeTenths) return sizeTenths < o.sizeTenths;
            if (weight != o.weight) return weight < o.weight;
            if (hAlign != o.hAlign) return hAlign < o.hAlign;
            if (vAlign != o.vAlign) return vAlign < o.vAlign;
            return wrap < o.wrap;
        }
    };
    std::map<FormatKey, Microsoft::WRL::ComPtr<IDWriteTextFormat>> formatCache_;
};

} // namespace pbox
