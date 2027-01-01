#include "D2DHelpers.h"
#include "common/StringUtil.h"

#include <algorithm>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace pbox {

bool D2DCanvas::InitFactories() {
    if (!d2dFactory_) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) {
            return false;
        }
    }
    if (!dwrite_) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf())))) {
            return false;
        }
    }
    if (!dashedStroke_) {
        float dashes[] = { 2.5f, 2.0f };
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f);
        d2dFactory_->CreateStrokeStyle(sp, dashes, 2, &dashedStroke_);
    }
    if (!roundCapStroke_) {
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        d2dFactory_->CreateStrokeStyle(sp, nullptr, 0, &roundCapStroke_);
    }
    EnsureBrandLogoGeometries();
    return true;
}

void D2DCanvas::EnsureBrandLogoGeometries() {
    if (!d2dFactory_ || logoPenguinGeom_) return;

    // 1. 企鹅头部轮廓
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoPenguinGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoPenguinGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(25.5f, 88.0f), D2D1_FIGURE_BEGIN_FILLED);
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(25.5f, 47.0f), D2D1::Point2F(40.5f, 29.5f), D2D1::Point2F(64.0f, 29.5f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(87.5f, 29.5f), D2D1::Point2F(102.5f, 47.0f), D2D1::Point2F(102.5f, 88.0f)));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
        }
    }
    // 2. 白色心形面颊
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoFaceGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoFaceGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(64.0f, 58.0f), D2D1_FIGURE_BEGIN_FILLED);
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(58.0f, 50.2f), D2D1::Point2F(48.8f, 49.0f), D2D1::Point2F(42.5f, 54.0f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(37.0f, 58.6f), D2D1::Point2F(36.5f, 67.5f), D2D1::Point2F(36.5f, 88.0f)));
            s->AddLine(D2D1::Point2F(91.5f, 88.0f));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(91.5f, 67.5f), D2D1::Point2F(91.0f, 58.6f), D2D1::Point2F(85.5f, 54.0f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(79.2f, 49.0f), D2D1::Point2F(70.0f, 50.2f), D2D1::Point2F(64.0f, 58.0f)));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
        }
    }
    // 3. 暖金圆润企鹅喙
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoBeakGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoBeakGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(55.0f, 68.8f), D2D1_FIGURE_BEGIN_FILLED);
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(55.0f, 65.2f), D2D1::Point2F(58.8f, 63.6f), D2D1::Point2F(64.0f, 63.6f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(69.2f, 63.6f), D2D1::Point2F(73.0f, 65.2f), D2D1::Point2F(73.0f, 68.8f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(73.0f, 72.8f), D2D1::Point2F(68.8f, 76.0f), D2D1::Point2F(64.0f, 76.0f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(59.2f, 76.0f), D2D1::Point2F(55.0f, 72.8f), D2D1::Point2F(55.0f, 68.8f)));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
        }
    }
    // 4. 铁皮桶身轮廓
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoBodyGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoBodyGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(22.0f, 76.0f), D2D1_FIGURE_BEGIN_FILLED);
            s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(64.0f, 84.0f), D2D1::Point2F(106.0f, 76.0f)));
            s->AddLine(D2D1::Point2F(100.0f, 108.0f));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(98.5f, 116.0f), D2D1::Point2F(92.0f, 121.0f), D2D1::Point2F(82.0f, 121.0f)));
            s->AddLine(D2D1::Point2F(46.0f, 121.0f));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(36.0f, 121.0f), D2D1::Point2F(29.5f, 116.0f), D2D1::Point2F(28.0f, 108.0f)));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
        }
    }
    // 5. 桶口下方投影弧线
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoShadowArcGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoShadowArcGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(20.0f, 78.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(64.0f, 86.5f), D2D1::Point2F(108.0f, 78.5f)));
            s->EndFigure(D2D1_FIGURE_END_OPEN);
            s->Close();
        }
    }
    // 6. 桶口卷边高光弧线
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoCanRimGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoCanRimGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(20.5f, 76.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(64.0f, 84.0f), D2D1::Point2F(107.5f, 76.0f)));
            s->EndFigure(D2D1_FIGURE_END_OPEN);
            s->Close();
        }
    }
    // 7. 桶盖提手
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoHandleGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoHandleGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(51.0f, 23.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            s->AddLine(D2D1::Point2F(51.0f, 18.5f));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(51.0f, 15.2f), D2D1::Point2F(53.8f, 13.0f), D2D1::Point2F(57.5f, 13.0f)));
            s->AddLine(D2D1::Point2F(66.5f, 13.0f));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(70.2f, 13.0f), D2D1::Point2F(73.0f, 15.2f), D2D1::Point2F(73.0f, 18.5f)));
            s->AddLine(D2D1::Point2F(73.0f, 23.0f));
            s->EndFigure(D2D1_FIGURE_END_OPEN);
            s->Close();
        }
    }
    // 8. 桶盖顶台
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoStepGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoStepGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(39.5f, 26.5f), D2D1_FIGURE_BEGIN_FILLED);
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(39.5f, 22.0f), D2D1::Point2F(47.0f, 19.5f), D2D1::Point2F(62.0f, 19.5f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(77.0f, 19.5f), D2D1::Point2F(84.5f, 22.0f), D2D1::Point2F(84.5f, 26.5f)));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
        }
    }
    // 9. 桶盖主体穹顶
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoLidGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoLidGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(24.0f, 37.5f), D2D1_FIGURE_BEGIN_FILLED);
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(24.0f, 27.5f), D2D1::Point2F(37.0f, 22.8f), D2D1::Point2F(62.0f, 22.8f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(87.0f, 22.8f), D2D1::Point2F(100.0f, 27.5f), D2D1::Point2F(100.0f, 37.5f)));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
        }
    }
    // 10. 桶盖前缘高光弧线
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&logoLidRimGeom_))) {
        ComPtr<ID2D1GeometrySink> s;
        if (SUCCEEDED(logoLidRimGeom_->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(16.5f, 37.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(62.0f, 41.2f), D2D1::Point2F(107.5f, 37.5f)));
            s->EndFigure(D2D1_FIGURE_END_OPEN);
            s->Close();
        }
    }
}

bool D2DCanvas::EnsureRenderTarget(HWND hwnd, UINT pixelW, UINT pixelH) {
    if (!InitFactories()) return false;
    if (rt_) return true;

    // 显式指定 96x96 DPI，使逻辑坐标系固定为 [0..1000]x[0..640]，再配合 Matrix3x2F::Scale(totalScale) 实现任意缩放高清渲染
    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        hwnd, D2D1::SizeU(std::max(1U, pixelW), std::max(1U, pixelH)), D2D1_PRESENT_OPTIONS_NONE);

    if (FAILED(d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, &rt_))) {
        return false;
    }

    rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &sharedBrush_);
    // 获取 Direct2D 1.1 DeviceContext 以启用高质量三次样条（HIGH_QUALITY_CUBIC）位图抗锯齿缩放
    rt_.As(&dc_);
    return true;
}

void D2DCanvas::Resize(UINT pixelW, UINT pixelH) {
    if (rt_) {
        rt_->Resize(D2D1::SizeU(std::max(1U, pixelW), std::max(1U, pixelH)));
    }
}

void D2DCanvas::DiscardDeviceResources() {
    sharedBrush_.Reset();
    dc_.Reset();
    rt_.Reset();
}

ID2D1SolidColorBrush* D2DCanvas::Brush(const D2D1_COLOR_F& color) {
    if (!sharedBrush_ && rt_) {
        rt_->CreateSolidColorBrush(color, &sharedBrush_);
    }
    if (sharedBrush_) sharedBrush_->SetColor(color);
    return sharedBrush_.Get();
}

IDWriteTextFormat* D2DCanvas::GetTextFormat(
    float fontSize,
    DWRITE_FONT_WEIGHT weight,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign,
    bool wrap) {

    FormatKey key{ static_cast<int>(std::round(fontSize * 10.0f)), static_cast<int>(weight),
                   static_cast<int>(hAlign), static_cast<int>(vAlign), wrap };
    auto it = formatCache_.find(key);
    if (it != formatCache_.end()) return it->second.Get();

    ComPtr<IDWriteTextFormat> fmt;
    if (SUCCEEDED(dwrite_->CreateTextFormat(
            L"Microsoft YaHei UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            fontSize, L"", &fmt))) {
        fmt->SetTextAlignment(hAlign);
        fmt->SetParagraphAlignment(vAlign);
        fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        formatCache_[key] = fmt;
        return fmt.Get();
    }
    return nullptr;
}

void D2DCanvas::FillRoundRect(const D2D1_RECT_F& rc, float radius, const D2D1_COLOR_F& fill) {
    if (!rt_) return;
    rt_->FillRoundedRectangle(D2D1::RoundedRect(rc, radius, radius), Brush(fill));
}

void D2DCanvas::DrawRoundRect(const D2D1_RECT_F& rc, float radius, const D2D1_COLOR_F& stroke, float strokeW) {
    if (!rt_) return;
    D2D1_RECT_F inset{ rc.left + 0.5f, rc.top + 0.5f, rc.right - 0.5f, rc.bottom - 0.5f };
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(inset, radius, radius), Brush(stroke), strokeW);
}

void D2DCanvas::FillAndStrokeRoundRect(const D2D1_RECT_F& rc, float radius, const D2D1_COLOR_F& fill, const D2D1_COLOR_F& stroke, float strokeW) {
    FillRoundRect(rc, radius, fill);
    DrawRoundRect(rc, radius, stroke, strokeW);
}

void D2DCanvas::DrawDropShadow(const D2D1_RECT_F& rc, float radius, float alpha) {
    if (!rt_) return;
    for (int i = 3; i >= 1; --i) {
        float spread = i * 3.0f;
        float yOff = i * 2.2f;
        D2D1_RECT_F sRc{ rc.left - spread * 0.6f, rc.top + yOff - spread * 0.2f,
                         rc.right + spread * 0.6f, rc.bottom + yOff + spread * 0.7f };
        FillRoundRect(sRc, radius + spread * 0.5f, D2D1::ColorF(0.0f, 0.0f, 0.0f, alpha * (0.28f / i)));
    }
}

void D2DCanvas::DrawTextSimple(
    const std::wstring& text,
    const D2D1_RECT_F& rc,
    float fontSize,
    const D2D1_COLOR_F& color,
    DWRITE_FONT_WEIGHT weight,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign,
    bool wrap,
    bool ellipsis) {

    if (!rt_ || text.empty()) return;
    auto* fmt = GetTextFormat(fontSize, weight, hAlign, vAlign, wrap);
    if (!fmt) return;

    float w = std::max(1.0f, rc.right - rc.left);
    float h = std::max(1.0f, rc.bottom - rc.top);

    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), fmt, w, h, &layout))) {
        return;
    }

    if (ellipsis && !wrap) {
        DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        ComPtr<IDWriteInlineObject> sign;
        dwrite_->CreateEllipsisTrimmingSign(fmt, &sign);
        layout->SetTrimming(&trim, sign.Get());
    }

    rt_->PushAxisAlignedClip(rc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt_->DrawTextLayout(D2D1::Point2F(rc.left, rc.top), layout.Get(), Brush(color));
    rt_->PopAxisAlignedClip();
}

float D2DCanvas::MeasureWrappedHeight(const std::wstring& text, float maxWidth, float fontSize, DWRITE_FONT_WEIGHT weight) {
    if (!dwrite_ || text.empty()) return fontSize * 1.35f;
    auto* fmt = GetTextFormat(fontSize, weight, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
    if (!fmt) return fontSize * 1.35f;

    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), fmt, std::max(10.0f, maxWidth), 10000.0f, &layout))) {
        return fontSize * 1.35f;
    }
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return std::max(fontSize * 1.35f, m.height);
}

void D2DCanvas::DrawOverflowHashText(
    const std::wstring& rawText,
    const D2D1_RECT_F& rc,
    int maxLines,
    float fontSize,
    const D2D1_COLOR_F& color,
    DWRITE_FONT_WEIGHT weight) {

    if (!rt_ || rawText.empty()) return;
    float availW = (rc.right - rc.left) - 2.0f;
    float availH = (rc.bottom - rc.top);
    if (availW <= 2.0f || availH <= 2.0f) return;

    auto* fmt = GetTextFormat(fontSize, weight, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    if (!fmt) return;

    auto lines = str::SplitLines(rawText);
    bool overflow = false;
    float lineStep = std::round(fontSize * 1.34f);

    if (static_cast<int>(lines.size()) > std::max(1, maxLines)) {
        overflow = true;
    } else if (lines.size() * lineStep > availH + 1.5f) {
        overflow = true;
    } else {
        for (const auto& line : lines) {
            if (line.empty()) continue;
            ComPtr<IDWriteTextLayout> layout;
            if (SUCCEEDED(dwrite_->CreateTextLayout(line.c_str(), static_cast<UINT32>(line.size()), fmt, 10000.0f, lineStep, &layout))) {
                DWRITE_TEXT_METRICS m{};
                layout->GetMetrics(&m);
                if (m.widthIncludingTrailingWhitespace > availW) {
                    overflow = true;
                    break;
                }
            }
        }
    }

    rt_->PushAxisAlignedClip(rc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (!overflow) {
        float totalH = static_cast<float>(lines.size()) * lineStep;
        float startY = rc.top + (availH - totalH) * 0.5f;
        for (size_t i = 0; i < lines.size(); ++i) {
            D2D1_RECT_F lineRc{ rc.left, startY + i * lineStep, rc.right, startY + (i + 1) * lineStep };
            if (!lines[i].empty()) {
                rt_->DrawText(lines[i].c_str(), static_cast<UINT32>(lines[i].size()), fmt, lineRc, Brush(color));
            }
        }
    } else {
        // 溢出时整个名称替换为 "#####"（极窄极端情况自适应减少 # 数量以防截断）
        std::wstring hashes = L"#####";
        for (size_t len = 5; len >= 1; --len) {
            std::wstring cand = hashes.substr(0, len);
            ComPtr<IDWriteTextLayout> layout;
            if (SUCCEEDED(dwrite_->CreateTextLayout(cand.c_str(), static_cast<UINT32>(cand.size()), fmt, 10000.0f, availH, &layout))) {
                DWRITE_TEXT_METRICS m{};
                layout->GetMetrics(&m);
                if (m.widthIncludingTrailingWhitespace <= availW || len == 1) {
                    hashes = cand;
                    break;
                }
            }
        }
        rt_->DrawText(hashes.c_str(), static_cast<UINT32>(hashes.size()), fmt, rc, Brush(color));
    }

    rt_->PopAxisAlignedClip();
}

float D2DCanvas::DrawBrandWordmark(const D2D1_RECT_F& rc, const ThemePalette& pal) {
    if (!rt_ || !dwrite_) return 0.0f;

    if (!wordmarkFormat_) {
        // Calibri Bold 兼具细腻微圆角收尾与利落现代专业气质，且为 Windows 全版本内置字体，DirectWrite 原生矢量化渲染零模糊
        if (FAILED(dwrite_->CreateTextFormat(
                L"Calibri", nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, 22.5f, L"", &wordmarkFormat_))) {
            wordmarkFormat_ = GetTextFormat(19.5f, DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        } else {
            wordmarkFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            wordmarkFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            wordmarkFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }
    if (!wordmarkFormat_) return 0.0f;

    const std::wstring word = L"PenguinBox";
    ComPtr<IDWriteTextLayout> layout;
    float h = std::max(10.0f, rc.bottom - rc.top);
    if (FAILED(dwrite_->CreateTextLayout(word.c_str(), static_cast<UINT32>(word.size()),
            wordmarkFormat_.Get(), 300.0f, h, &layout))) {
        return 0.0f;
    }

    ComPtr<ID2D1SolidColorBrush> brPenguin;
    ComPtr<ID2D1SolidColorBrush> brBox;
    rt_->CreateSolidColorBrush(pal.wordmarkPenguin, &brPenguin);
    rt_->CreateSolidColorBrush(pal.wordmarkBox, &brBox);
    if (!brPenguin || !brBox) return 0.0f;

    // 精确为 "Box"（索引 7..9）着色，保证 "Penguin" 与 "Box" 保持原生一体字偶距与像素级锐利边缘
    layout->SetDrawingEffect(brBox.Get(), DWRITE_TEXT_RANGE{ 7, 3 });
    rt_->DrawTextLayout(D2D1::Point2F(rc.left, rc.top), layout.Get(), brPenguin.Get());

    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

void D2DCanvas::DrawAdminShieldBadge(const D2D1_RECT_F& iconRc, const ThemePalette& pal) {
    if (!rt_ || !d2dFactory_) return;
    float iconS = std::min(iconRc.right - iconRc.left, iconRc.bottom - iconRc.top);
    float s = std::clamp(iconS * 0.34f, 11.0f, 15.5f);
    float bx = iconRc.right - s + 1.5f;
    float by = iconRc.bottom - s + 1.5f;

    // 构造经典四象限圆润盾牌路径（外描边使用卡片底色形成干净视觉隔离）
    ComPtr<ID2D1PathGeometry> shield;
    if (FAILED(d2dFactory_->CreatePathGeometry(&shield))) return;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(shield->Open(&sink))) return;

    float cx = bx + s * 0.50f;
    sink->BeginFigure(D2D1::Point2F(cx, by + s * 0.04f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(bx + s * 0.94f, by + s * 0.22f));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(bx + s * 0.94f, by + s * 0.62f),
        D2D1::Point2F(bx + s * 0.74f, by + s * 0.86f),
        D2D1::Point2F(cx, by + s * 0.96f)));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(bx + s * 0.26f, by + s * 0.86f),
        D2D1::Point2F(bx + s * 0.06f, by + s * 0.62f),
        D2D1::Point2F(bx + s * 0.06f, by + s * 0.22f)));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();

    // 底层描边护晕 + 主钢蓝盾底
    rt_->DrawGeometry(shield.Get(), Brush(pal.cardBg), 2.4f);
    rt_->FillGeometry(shield.Get(), Brush(HexColor(0x3D6699)));

    // 右上与左下象限填充品牌暖金色（呼应 UAC 盾牌识别度与企鹅暖金喙部）
    ComPtr<ID2D1Layer> layer;
    if (SUCCEEDED(rt_->CreateLayer(nullptr, &layer))) {
        rt_->PushLayer(D2D1::LayerParameters(
            D2D1::RectF(bx, by, bx + s, by + s), shield.Get()), layer.Get());
        auto* goldB = Brush(HexColor(0xF0A828));
        rt_->FillRectangle(D2D1::RectF(cx, by, bx + s, by + s * 0.52f), goldB);
        rt_->FillRectangle(D2D1::RectF(bx, by + s * 0.52f, cx, by + s), goldB);
        rt_->PopLayer();
    }
    rt_->DrawGeometry(shield.Get(), Brush(HexColor(0xFFFFFF, 0.88f)), 0.9f);
}

void D2DCanvas::DrawBitmapHQ(ID2D1Bitmap* bmp, const D2D1_RECT_F& rc, float opacity) {
    if (!rt_ || !bmp) return;
    if (dc_) {
        dc_->DrawBitmap(bmp, &rc, opacity, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, nullptr, nullptr);
    } else {
        rt_->DrawBitmap(bmp, rc, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
}

void D2DCanvas::DrawResolvedIcon(const ResolvedIcon& icon, const D2D1_RECT_F& rc) {
    if (!rt_) return;
    switch (icon.kind) {
        case ResolvedIconKind::Bitmap:
            if (icon.bitmap) {
                DrawBitmapHQ(icon.bitmap, rc, 1.0f);
                return;
            }
            DrawMissingTargetVector(rc);
            break;
        case ResolvedIconKind::UrlGlobe:
            DrawUrlGlobeVector(rc);
            break;
        case ResolvedIconKind::BrokenCustom:
            DrawBrokenIconVector(rc);
            break;
        default:
            DrawMissingTargetVector(rc);
            break;
    }
}

void D2DCanvas::DrawBrandLogoVector(const D2D1_RECT_F& rc, float opacity) {
    if (!rt_ || !logoPenguinGeom_) return;
    float w = rc.right - rc.left;
    float h = rc.bottom - rc.top;
    if (w <= 1.0f || h <= 1.0f) return;

    float s = std::min(w, h) / 128.0f;
    float ox = rc.left + (w - 128.0f * s) * 0.5f;
    float oy = rc.top + (h - 128.0f * s) * 0.5f;

    D2D1::Matrix3x2F prevTx{};
    rt_->GetTransform(&prevTx);
    D2D1::Matrix3x2F localTx = D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(ox, oy);
    D2D1::Matrix3x2F baseTx = localTx * prevTx;
    rt_->SetTransform(baseTx);

    ComPtr<ID2D1Layer> opacityLayer;
    bool pushedOpacity = false;
    if (opacity < 0.999f && SUCCEEDED(rt_->CreateLayer(nullptr, &opacityLayer))) {
        rt_->PushLayer(D2D1::LayerParameters(
            D2D1::RectF(0.0f, 0.0f, 128.0f, 128.0f), nullptr,
            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity),
            opacityLayer.Get());
        pushedOpacity = true;
    }

    auto makeGrad = [&](D2D1_POINT_2F p0, D2D1_POINT_2F p1, const D2D1_GRADIENT_STOP* stops, UINT count) {
        ComPtr<ID2D1GradientStopCollection> col;
        ComPtr<ID2D1LinearGradientBrush> br;
        if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, count, &col)) && col) {
            rt_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), col.Get(), &br);
        }
        return br;
    };

    const D2D1_MATRIX_3X2_F rotLid = D2D1::Matrix3x2F::Rotation(-13.0f, D2D1::Point2F(62.0f, 37.5f));

    // 1. 桶口内壁暗底 + 桶盖内侧投影
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(64.0f, 76.0f), 43.0f, 10.0f), Brush(HexColor(0x465872)));
    rt_->SetTransform(rotLid * baseTx);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(62.0f, 39.5f), 44.5f, 6.8f), Brush(HexColor(0x41526B)));
    rt_->SetTransform(baseTx);

    // 2. 桶内小企鹅（头部渐变 + 白色心形脸 + 双眼 + 暖金喙）
    rt_->PushAxisAlignedClip(D2D1::RectF(0.0f, 0.0f, 128.0f, 88.0f), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    {
        const D2D1_GRADIENT_STOP pengStops[] = {
            { 0.0f, HexColor(0x32436E) },
            { 1.0f, HexColor(0x243154) }
        };
        if (auto br = makeGrad(D2D1::Point2F(64.0f, 29.5f), D2D1::Point2F(64.0f, 88.0f), pengStops, 2)) {
            rt_->FillGeometry(logoPenguinGeom_.Get(), br.Get());
        }
        rt_->FillGeometry(logoFaceGeom_.Get(), Brush(HexColor(0xFFFFFF)));
        auto* eyeBr = Brush(HexColor(0x212C4B));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(50.0f, 65.0f), 4.4f, 4.4f), eyeBr);
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(78.0f, 65.0f), 4.4f, 4.4f), eyeBr);

        const D2D1_GRADIENT_STOP beakStops[] = {
            { 0.0f, HexColor(0xFCC540) },
            { 1.0f, HexColor(0xF0A222) }
        };
        if (auto br = makeGrad(D2D1::Point2F(64.0f, 63.6f), D2D1::Point2F(64.0f, 76.0f), beakStops, 2)) {
            rt_->FillGeometry(logoBeakGeom_.Get(), br.Get());
        }
    }
    rt_->PopAxisAlignedClip();

    // 3. 银蓝金属铁皮桶身 + 桶口投影弧线
    {
        const D2D1_GRADIENT_STOP bodyStops[] = {
            { 0.0f,  HexColor(0x879CB7) },
            { 0.35f, HexColor(0x91A6C0) },
            { 1.0f,  HexColor(0x7084A0) }
        };
        if (auto br = makeGrad(D2D1::Point2F(22.0f, 98.5f), D2D1::Point2F(106.0f, 98.5f), bodyStops, 3)) {
            rt_->FillGeometry(logoBodyGeom_.Get(), br.Get());
        }
        ComPtr<ID2D1Layer> bodyClipLayer;
        if (SUCCEEDED(rt_->CreateLayer(nullptr, &bodyClipLayer))) {
            rt_->PushLayer(D2D1::LayerParameters(
                D2D1::RectF(0.0f, 0.0f, 128.0f, 128.0f), logoBodyGeom_.Get()),
                bodyClipLayer.Get());
            rt_->DrawGeometry(logoShadowArcGeom_.Get(), Brush(HexColor(0x4D607B, 0.25f)), 4.5f);
            rt_->PopLayer();
        }
    }

    // 4. 三道立体竖向压筋（中垂直、左右微倾 ±6°）
    {
        auto* slotBr = Brush(HexColor(0x5A6D89));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(60.75f, 88.5f, 67.25f, 111.5f), 3.25f, 3.25f), slotBr);

        rt_->SetTransform(D2D1::Matrix3x2F::Rotation(-6.0f, D2D1::Point2F(43.75f, 98.5f)) * baseTx);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(40.5f, 87.0f, 47.0f, 110.0f), 3.25f, 3.25f), slotBr);

        rt_->SetTransform(D2D1::Matrix3x2F::Rotation(6.0f, D2D1::Point2F(84.25f, 98.5f)) * baseTx);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(81.0f, 87.0f, 87.5f, 110.0f), 3.25f, 3.25f), slotBr);
        rt_->SetTransform(baseTx);
    }

    // 5. 桶口圆润卷边
    const D2D1_GRADIENT_STOP rimStops[] = {
        { 0.0f, HexColor(0xA4B8D0) },
        { 0.5f, HexColor(0x9EB2CA) },
        { 1.0f, HexColor(0x8498B3) }
    };
    if (auto br = makeGrad(D2D1::Point2F(20.5f, 78.0f), D2D1::Point2F(107.5f, 78.0f), rimStops, 3)) {
        rt_->DrawGeometry(logoCanRimGeom_.Get(), br.Get(), 6.2f, roundCapStroke_.Get());
    }

    // 6. 倾斜 -13° 掀开的桶盖（提手 + 顶台 + 盖身 + 前缘高光）
    rt_->SetTransform(rotLid * baseTx);
    {
        rt_->DrawGeometry(logoHandleGeom_.Get(), Brush(HexColor(0x60738F)), 5.0f, roundCapStroke_.Get());

        const D2D1_GRADIENT_STOP stepStops[] = {
            { 0.0f, HexColor(0xA0B5CE) },
            { 0.5f, HexColor(0x94A8C2) },
            { 1.0f, HexColor(0x7D91AD) }
        };
        if (auto br = makeGrad(D2D1::Point2F(39.5f, 19.5f), D2D1::Point2F(84.5f, 20.9f), stepStops, 3)) {
            rt_->FillGeometry(logoStepGeom_.Get(), br.Get());
        }

        const D2D1_GRADIENT_STOP lidStops[] = {
            { 0.0f, HexColor(0x96ABC4) },
            { 0.5f, HexColor(0x8A9FB9) },
            { 1.0f, HexColor(0x7488A4) }
        };
        if (auto br = makeGrad(D2D1::Point2F(24.0f, 22.8f), D2D1::Point2F(100.0f, 25.74f), lidStops, 3)) {
            rt_->FillGeometry(logoLidGeom_.Get(), br.Get());
        }

        if (auto br = makeGrad(D2D1::Point2F(16.5f, 38.5f), D2D1::Point2F(107.5f, 38.5f), rimStops, 3)) {
            rt_->DrawGeometry(logoLidRimGeom_.Get(), br.Get(), 5.6f, roundCapStroke_.Get());
        }
    }

    if (pushedOpacity) {
        rt_->SetTransform(baseTx);
        rt_->PopLayer();
    }
    rt_->SetTransform(prevTx);
}

void D2DCanvas::DrawBrokenIconVector(const D2D1_RECT_F& rc) {
    float w = rc.right - rc.left;
    float h = rc.bottom - rc.top;
    float s = std::min(w, h);
    float x = rc.left + (w - s) * 0.5f;
    float y = rc.top + (h - s) * 0.5f;

    // 淡红圆角虚线破损相框
    D2D1_RECT_F frame{ x + s * 0.08f, y + s * 0.12f, x + s * 0.90f, y + s * 0.86f };
    FillRoundRect(frame, s * 0.12f, HexColor(0xFEF2F2));
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(frame, s * 0.12f, s * 0.12f), Brush(HexColor(0xDC2626)), std::max(1.4f, s * 0.045f), dashedStroke_.Get());

    // 锯齿裂缝折线
    auto* redBrush = Brush(HexColor(0xEF4444));
    float lw = std::max(1.4f, s * 0.045f);
    rt_->DrawLine(D2D1::Point2F(x + s * 0.49f, y + s * 0.16f), D2D1::Point2F(x + s * 0.41f, y + s * 0.36f), redBrush, lw);
    rt_->DrawLine(D2D1::Point2F(x + s * 0.41f, y + s * 0.36f), D2D1::Point2F(x + s * 0.56f, y + s * 0.52f), redBrush, lw);
    rt_->DrawLine(D2D1::Point2F(x + s * 0.56f, y + s * 0.52f), D2D1::Point2F(x + s * 0.44f, y + s * 0.70f), redBrush, lw);
    rt_->DrawLine(D2D1::Point2F(x + s * 0.44f, y + s * 0.70f), D2D1::Point2F(x + s * 0.51f, y + s * 0.83f), redBrush, lw);

    // 右下角红色 X 徽章
    D2D1_POINT_2F bc = D2D1::Point2F(x + s * 0.78f, y + s * 0.76f);
    float br = s * 0.18f;
    rt_->FillEllipse(D2D1::Ellipse(bc, br, br), Brush(HexColor(0xDC2626)));
    rt_->DrawEllipse(D2D1::Ellipse(bc, br, br), Brush(HexColor(0xFFFFFF)), std::max(1.2f, s * 0.035f));
    float cr = br * 0.45f;
    auto* whiteB = Brush(HexColor(0xFFFFFF));
    rt_->DrawLine(D2D1::Point2F(bc.x - cr, bc.y - cr), D2D1::Point2F(bc.x + cr, bc.y + cr), whiteB, std::max(1.3f, s * 0.04f));
    rt_->DrawLine(D2D1::Point2F(bc.x + cr, bc.y - cr), D2D1::Point2F(bc.x - cr, bc.y + cr), whiteB, std::max(1.3f, s * 0.04f));
}

void D2DCanvas::DrawUrlGlobeVector(const D2D1_RECT_F& rc) {
    float w = rc.right - rc.left;
    float h = rc.bottom - rc.top;
    float r = std::min(w, h) * 0.40f;
    D2D1_POINT_2F c = D2D1::Point2F((rc.left + rc.right) * 0.5f, (rc.top + rc.bottom) * 0.5f);

    rt_->FillEllipse(D2D1::Ellipse(c, r, r), Brush(HexColor(0x2563EB)));
    auto* lineB = Brush(HexColor(0xFFFFFF, 0.88f));
    float lw = std::max(1.2f, r * 0.10f);
    rt_->DrawEllipse(D2D1::Ellipse(c, r * 0.48f, r * 0.96f), lineB, lw);
    rt_->DrawLine(D2D1::Point2F(c.x - r * 0.94f, c.y), D2D1::Point2F(c.x + r * 0.94f, c.y), lineB, lw);
    rt_->DrawLine(D2D1::Point2F(c.x - r * 0.80f, c.y - r * 0.42f), D2D1::Point2F(c.x + r * 0.80f, c.y - r * 0.42f), lineB, lw * 0.85f);
    rt_->DrawLine(D2D1::Point2F(c.x - r * 0.80f, c.y + r * 0.42f), D2D1::Point2F(c.x + r * 0.80f, c.y + r * 0.42f), lineB, lw * 0.85f);
}

void D2DCanvas::DrawMissingTargetVector(const D2D1_RECT_F& rc) {
    float w = rc.right - rc.left;
    float h = rc.bottom - rc.top;
    float s = std::min(w, h);
    float x = rc.left + (w - s) * 0.5f;
    float y = rc.top + (h - s) * 0.5f;

    D2D1_RECT_F doc{ x + s * 0.18f, y + s * 0.10f, x + s * 0.82f, y + s * 0.90f };
    FillAndStrokeRoundRect(doc, s * 0.10f, HexColor(0xE2E8F0), HexColor(0x64748B), std::max(1.4f, s * 0.045f));
    DrawTextSimple(L"?", doc, s * 0.46f, HexColor(0x64748B), DWRITE_FONT_WEIGHT_BOLD,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void D2DCanvas::DrawHardwareCategoryIcon(const std::string& kind, const D2D1_RECT_F& rc, const ThemePalette& pal) {
    FillRoundRect(rc, 7.0f, pal.accentSoftBg);
    std::wstring glyph = L"◈";
    if (kind == "os")      glyph = L"⊞";
    else if (kind == "cpu") glyph = L"▣";
    else if (kind == "mb")  glyph = L"▦";
    else if (kind == "ram") glyph = L"▤";
    else if (kind == "gpu") glyph = L"◫";
    else if (kind == "disk") glyph = L"⛁";
    else if (kind == "monitor") glyph = L"▭";
    else if (kind == "net") glyph = L"⇄";
    else if (kind == "audio") glyph = L"♪";
    else if (kind == "battery") glyph = L"⚡";
    DrawTextSimple(glyph, rc, 13.5f, pal.accent, DWRITE_FONT_WEIGHT_BOLD,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void D2DCanvas::DrawScrollbar(
    const D2D1_RECT_F& trackRc,
    float contentHeight,
    float viewHeight,
    float scrollOffset,
    const ThemePalette& pal,
    bool hovered) {

    if (contentHeight <= viewHeight + 1.0f) return;
    float trackH = trackRc.bottom - trackRc.top;
    if (trackH <= 10.0f) return;

    float ratio = viewHeight / contentHeight;
    float thumbH = std::max(28.0f, trackH * ratio);
    float maxScroll = contentHeight - viewHeight;
    float pct = std::clamp(scrollOffset / std::max(1.0f, maxScroll), 0.0f, 1.0f);
    float thumbY = trackRc.top + pct * (trackH - thumbH);

    D2D1_RECT_F thumb{ trackRc.left + 1.0f, thumbY, trackRc.right - 1.0f, thumbY + thumbH };
    FillRoundRect(thumb, 3.0f, hovered ? pal.scrollThumbHover : pal.scrollThumb);
}

} // namespace pbox
