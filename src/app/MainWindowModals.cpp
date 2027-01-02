/**
 * MainWindowModals.cpp - PenguinBox 窗内模态弹窗渲染与交互实现。
 *
 * 包含全部 5 类模态弹窗：
 * 1. Confirm / Notice：通用确认与结果提示弹窗（支持删除分组二次确认、打开导出目录等扩展按钮）；
 * 2. Settings：软件设置弹窗（纯 Direct2D 完美圆角下拉菜单、主题/语言/自动或自定义缩放滑块、动态容量、清理冗余图标、便携打包、必需的卸载说明原文）；
 * 3. GroupEdit：新建/重命名分组弹窗（嵌入原生 Win32 EDIT 以完美支持中文输入法）；
 * 4. ToolEdit：添加/编辑工具快捷方式弹窗（多行名称实时计数、自动识别文件/文件夹/URL、相对路径预览、图标实时预览与导入）；
 * 5. SfxBuilder：便携式自解压释放程序打包向导（后台线程压缩打包 + 实时进度条 + 4 GB 上限拦截）。
 *
 * 严格保证：任一弹窗显示期间，覆盖全窗体的半透明遮罩锁定一切背景操作，仅允许拖动遮罩移动窗体。
 */

#include "MainWindow.h"
#include "resource.h"
#include "common/AppVersion.h"
#include "common/StringUtil.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace pbox {

namespace {

constexpr int kEditId1 = 2001;
constexpr int kEditId2 = 2002;
constexpr int kEditId3 = 2003;

inline D2D1_RECT_F RectF(float x, float y, float w, float h) {
    return D2D1::RectF(x, y, x + w, y + h);
}

inline D2D1_RECT_F InsetRectF(const D2D1_RECT_F& r, float dx, float dy) {
    return D2D1::RectF(r.left + dx, r.top + dy, r.right - dx, r.bottom - dy);
}

// 各弹窗输入文本框统一的逻辑坐标，保证 Direct2D 外框与原生 Win32 EDIT 100% 像素对齐
constexpr D2D1_RECT_F kGroupNameBox      = { 294.0f, 286.0f, 706.0f, 320.0f };
constexpr D2D1_RECT_F kToolNameBox       = { 210.0f, 120.0f, 790.0f, 186.0f };
constexpr D2D1_RECT_F kToolTargetBox     = { 210.0f, 222.0f, 606.0f, 254.0f };
constexpr D2D1_RECT_F kSfxSourceBox      = { 210.0f, 152.0f, 790.0f, 182.0f };
constexpr D2D1_RECT_F kSfxOutputBox      = { 210.0f, 214.0f, 698.0f, 246.0f };
constexpr D2D1_RECT_F kSfxExtractBox     = { 210.0f, 278.0f, 698.0f, 310.0f };

void DrawRadioOption(
    D2DCanvas& canvas,
    const ThemePalette& pal,
    const D2D1_RECT_F& rowRc,
    bool checked,
    const std::wstring& label,
    bool hovered) {

    auto* rt = canvas.Target();
    if (hovered) {
        canvas.FillRoundRect(rowRc, 6.0f, pal.subtleBg);
    }
    float cy = (rowRc.top + rowRc.bottom) * 0.5f;
    D2D1_POINT_2F c = D2D1::Point2F(rowRc.left + 12.0f, cy);
    rt->DrawEllipse(D2D1::Ellipse(c, 7.0f, 7.0f), canvas.Brush(checked ? pal.accent : pal.borderStrong), 1.6f);
    if (checked) {
        rt->FillEllipse(D2D1::Ellipse(c, 3.8f, 3.8f), canvas.Brush(pal.accent));
    }
    canvas.DrawTextSimple(label, D2D1::RectF(rowRc.left + 26.0f, rowRc.top, rowRc.right - 4.0f, rowRc.bottom),
        12.2f, pal.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
}

void DrawCheckboxOption(
    D2DCanvas& canvas,
    const ThemePalette& pal,
    const D2D1_RECT_F& rowRc,
    bool checked,
    const std::wstring& label,
    bool hovered,
    bool disabled = false) {

    if (hovered && !disabled) {
        canvas.FillRoundRect(rowRc, 6.0f, pal.subtleBg);
    }
    float cy = (rowRc.top + rowRc.bottom) * 0.5f;
    D2D1_RECT_F box = RectF(rowRc.left + 5.0f, cy - 8.0f, 16.0f, 16.0f);
    D2D1_COLOR_F fill = checked ? pal.accent : pal.inputBg;
    D2D1_COLOR_F bd   = checked ? pal.accent : pal.borderStrong;
    if (disabled) { fill.a *= 0.5f; bd.a *= 0.5f; }
    canvas.FillAndStrokeRoundRect(box, 4.0f, fill, bd, 1.4f);

    if (checked) {
        auto* rt = canvas.Target();
        auto* wb = canvas.Brush(HexColor(0xFFFFFF, disabled ? 0.65f : 1.0f));
        rt->DrawLine(D2D1::Point2F(box.left + 3.5f, box.top + 8.5f), D2D1::Point2F(box.left + 6.8f, box.top + 11.8f), wb, 1.8f);
        rt->DrawLine(D2D1::Point2F(box.left + 6.8f, box.top + 11.8f), D2D1::Point2F(box.left + 12.6f, box.top + 4.8f), wb, 1.8f);
    }

    D2D1_COLOR_F tc = pal.textPrimary;
    if (disabled) tc.a *= 0.55f;
    canvas.DrawTextSimple(label, D2D1::RectF(rowRc.left + 28.0f, rowRc.top, rowRc.right - 4.0f, rowRc.bottom),
        12.2f, tc, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
}

void DrawStepperRow(
    D2DCanvas& canvas,
    const ThemePalette& pal,
    const std::wstring& label,
    int value,
    float x,
    float y,
    float w,
    bool decHover,
    bool incHover,
    bool decDisabled,
    bool incDisabled,
    D2D1_RECT_F& outDecRc,
    D2D1_RECT_F& outIncRc) {

    canvas.DrawTextSimple(label, RectF(x, y, w - 122.0f, 30.0f),
        12.2f, pal.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);

    outDecRc = RectF(x + w - 112.0f, y + 1.0f, 30.0f, 28.0f);
    D2D1_RECT_F valRc = RectF(x + w - 78.0f, y + 1.0f, 44.0f, 28.0f);
    outIncRc = RectF(x + w - 30.0f, y + 1.0f, 30.0f, 28.0f);

    D2D1_COLOR_F decBg = decHover && !decDisabled ? pal.subtleBg : pal.cardBg;
    D2D1_COLOR_F incBg = incHover && !incDisabled ? pal.subtleBg : pal.cardBg;
    D2D1_COLOR_F decTx = pal.textPrimary; if (decDisabled) decTx.a *= 0.35f;
    D2D1_COLOR_F incTx = pal.textPrimary; if (incDisabled) incTx.a *= 0.35f;

    canvas.FillAndStrokeRoundRect(outDecRc, 6.0f, decBg, pal.borderStrong, 1.0f);
    canvas.DrawTextSimple(L"−", outDecRc, 14.0f, decTx, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    canvas.FillAndStrokeRoundRect(valRc, 6.0f, pal.inputBg, pal.border, 1.0f);
    canvas.DrawTextSimple(std::to_wstring(value), valRc, 12.5f, pal.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    canvas.FillAndStrokeRoundRect(outIncRc, 6.0f, incBg, pal.borderStrong, 1.0f);
    canvas.DrawTextSimple(L"+", outIncRc, 14.0f, incTx, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

} // namespace

// ==================== 模态栈管理 ====================

void MainWindow::PushModal(ModalState modal) {
    if (!modals_.empty()) {
        ReadModalEditValuesIntoTop();
    }
    ctxMenu_.open = false;
    hoverTooltip_.clear();
    DestroyModalEditControls();
    modals_.push_back(std::move(modal));
    SyncModalEditControls();
    Invalidate();
}

void MainWindow::PopTopModal() {
    if (modals_.empty()) return;
    hoverTooltip_.clear();
    DestroyModalEditControls();
    modals_.pop_back();
    SyncModalEditControls();
    Invalidate();
}

void MainWindow::ShowNotice(
    const std::wstring& title,
    const std::wstring& msg,
    DialogTone tone,
    const std::wstring& extraText,
    std::function<void()> onExtra) {

    ModalState m{};
    m.kind = ModalKind::Confirm;
    m.tone = tone;
    m.title = title;
    m.message = msg;
    m.showCancel = false;
    m.confirmText = LocalizationService::Instance().Get("common.ok");
    m.extraText = extraText;
    m.onExtra = std::move(onExtra);
    PushModal(std::move(m));
}

void MainWindow::ShowConfirm(
    const std::wstring& title,
    const std::wstring& msg,
    DialogTone tone,
    const std::wstring& confirmText,
    std::function<void()> onConfirm) {

    ModalState m{};
    m.kind = ModalKind::Confirm;
    m.tone = tone;
    m.title = title;
    m.message = msg;
    m.showCancel = true;
    m.confirmText = confirmText;
    m.cancelText = LocalizationService::Instance().Get("common.cancel");
    m.onConfirm = std::move(onConfirm);
    PushModal(std::move(m));
}

void MainWindow::OpenSettingsModal() {
    ModalState m{};
    m.kind = ModalKind::Settings;
    m.scrollY = 0.0f;
    m.openDropdown = 0;
    m.languages = LocalizationService::Instance().DiscoverAvailableLanguages();
    m.pendingAutoScale = config_.Current().autoScale;
    m.pendingCustomScale = config_.Current().customScale;
    PushModal(std::move(m));
}

void MainWindow::OpenGroupEditModal(bool isEdit, const std::wstring& groupId) {
    ModalState m{};
    m.kind = ModalKind::GroupEdit;
    m.isEdit = isEdit;
    m.editingGroupId = groupId;
    if (isEdit) {
        for (const auto& g : config_.Current().groups) {
            if (g.id == groupId) {
                m.initialText = g.name;
                break;
            }
        }
    }
    PushModal(std::move(m));
}

void MainWindow::OpenToolEditModal(const std::wstring& toolId) {
    ModalState m{};
    m.kind = ModalKind::ToolEdit;
    m.editingToolId = toolId;
    m.isEdit = !toolId.empty();
    if (m.isEdit) {
        if (const auto* g = FindSelectedGroup()) {
            for (const auto& t : g->tools) {
                if (t.id == toolId) {
                    m.toolName = t.name;
                    m.toolTarget = t.target;
                    m.toolRunAsAdmin = t.runAsAdmin;
                    m.useCustomIcon = t.useCustomIcon;
                    m.pendingIconPath = t.customIconPath;
                    m.pendingIconNeedsImport = false;
                    break;
                }
            }
        }
    }
    PushModal(std::move(m));
}

void MainWindow::OpenSfxBuilderModal() {
    ModalState m{};
    m.kind = ModalKind::SfxBuilder;
    m.sfxOutputPath  = PortablePackager::GetDefaultOutputExePath();
    m.sfxExtractPath = config_.Current().installerDefaults.defaultExtractPath;
    m.sfxDesktop     = config_.Current().installerDefaults.createDesktopShortcutByDefault;
    m.sfxStartMenu   = config_.Current().installerDefaults.createStartMenuShortcutByDefault;
    PushModal(std::move(m));
}

// ==================== Win32 原生 EDIT 子控件同步 ====================

HWND MainWindow::CreateStyledEdit(int ctrlId, const std::wstring& text, bool multiline, bool readOnly) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_LEFT;
    if (multiline) {
        // 不加 WS_VSCROLL 以避免深色模式下出现刺眼的白色经典 Win32 滚动条，仍支持 ES_AUTOVSCROLL 上下滚动
        style |= ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL;
    } else {
        style |= ES_AUTOHSCROLL;
    }
    if (readOnly) {
        style |= ES_READONLY;
    }

    // Win32 多行 EDIT 需要 \r\n 才能正确显示多行
    std::wstring displayText = multiline ? str::ReplaceAll(str::ReplaceAll(text, L"\r\n", L"\n"), L"\n", L"\r\n") : text;

    HWND hEdit = CreateWindowExW(
        0, L"EDIT", displayText.c_str(), style,
        0, 0, 100, 24,
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ctrlId)), hInst_, nullptr);

    if (hEdit && hEditFont_) {
        SendMessageW(hEdit, WM_SETFONT, reinterpret_cast<WPARAM>(hEditFont_), TRUE);
    }
    return hEdit;
}

void MainWindow::PositionLogicalEdit(HWND hEdit, const D2D1_RECT_F& logicalRc) {
    if (!hEdit || !IsWindow(hEdit)) return;
    int x = static_cast<int>(std::round(logicalRc.left * totalScale_));
    int y = static_cast<int>(std::round(logicalRc.top * totalScale_));
    int w = std::max(10, static_cast<int>(std::round((logicalRc.right - logicalRc.left) * totalScale_)));
    int h = std::max(12, static_cast<int>(std::round((logicalRc.bottom - logicalRc.top) * totalScale_)));
    MoveWindow(hEdit, x, y, w, h, TRUE);
}

std::wstring MainWindow::GetEditText(HWND hEdit) {
    if (!hEdit || !IsWindow(hEdit)) return {};
    int len = GetWindowTextLengthW(hEdit);
    if (len <= 0) return {};
    std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(hEdit, buf.data(), len + 1);
    buf.resize(static_cast<size_t>(len));
    // 统一将 Win32 \r\n 规范为 \n
    return str::ReplaceAll(buf, L"\r\n", L"\n");
}

void MainWindow::DestroyModalEditControls() {
    suppressEditNotify_ = true;
    for (HWND* hp : { &hEdit1_, &hEdit2_, &hEdit3_ }) {
        if (*hp && IsWindow(*hp)) {
            DestroyWindow(*hp);
        }
        *hp = nullptr;
    }
    suppressEditNotify_ = false;
}

void MainWindow::ReadModalEditValuesIntoTop() {
    if (modals_.empty()) return;
    auto& top = modals_.back();
    if (top.kind == ModalKind::GroupEdit && hEdit1_) {
        top.initialText = GetEditText(hEdit1_);
    } else if (top.kind == ModalKind::ToolEdit) {
        if (hEdit1_) top.toolName = GetEditText(hEdit1_);
        if (hEdit2_) top.toolTarget = GetEditText(hEdit2_);
    } else if (top.kind == ModalKind::SfxBuilder) {
        if (hEdit1_) top.sfxOutputPath = GetEditText(hEdit1_);
        if (hEdit2_) top.sfxExtractPath = GetEditText(hEdit2_);
    }
}

void MainWindow::SyncModalEditControls() {
    if (modals_.empty()) {
        DestroyModalEditControls();
        return;
    }
    const auto& top = modals_.back();
    suppressEditNotify_ = true;

    if (top.kind == ModalKind::GroupEdit) {
        if (!hEdit1_) {
            hEdit1_ = CreateStyledEdit(kEditId1, top.initialText, false, false);
            if (hEdit1_) {
                SetFocus(hEdit1_);
                SendMessageW(hEdit1_, EM_SETSEL, 0, -1);
            }
        }
        PositionLogicalEdit(hEdit1_, InsetRectF(kGroupNameBox, 8.0f, 6.0f));
    } else if (top.kind == ModalKind::ToolEdit) {
        if (!hEdit1_) {
            hEdit1_ = CreateStyledEdit(kEditId1, top.toolName, true, false);
            if (hEdit1_) SetFocus(hEdit1_);
        }
        if (!hEdit2_) {
            hEdit2_ = CreateStyledEdit(kEditId2, top.toolTarget, false, false);
        }
        PositionLogicalEdit(hEdit1_, InsetRectF(kToolNameBox, 8.0f, 6.0f));
        PositionLogicalEdit(hEdit2_, InsetRectF(kToolTargetBox, 8.0f, 6.0f));
    } else if (top.kind == ModalKind::SfxBuilder) {
        if (!hEdit3_) {
            hEdit3_ = CreateStyledEdit(kEditId3, AppPaths::Instance().BaseDirectory().wstring(), false, true);
        }
        if (!hEdit1_) {
            hEdit1_ = CreateStyledEdit(kEditId1, top.sfxOutputPath, false, false);
        }
        if (!hEdit2_) {
            hEdit2_ = CreateStyledEdit(kEditId2, top.sfxExtractPath, false, false);
        }
        PositionLogicalEdit(hEdit3_, InsetRectF(kSfxSourceBox, 8.0f, 5.0f));
        PositionLogicalEdit(hEdit1_, InsetRectF(kSfxOutputBox, 8.0f, 6.0f));
        PositionLogicalEdit(hEdit2_, InsetRectF(kSfxExtractBox, 8.0f, 6.0f));
        EnableWindow(hEdit1_, top.sfxBuilding ? FALSE : TRUE);
        EnableWindow(hEdit2_, top.sfxBuilding ? FALSE : TRUE);
    } else {
        DestroyModalEditControls();
    }

    suppressEditNotify_ = false;
}

void MainWindow::HandleModalEditChanged(int ctrlId) {
    if (modals_.empty()) return;
    auto& top = modals_.back();
    if (top.kind == ModalKind::GroupEdit && ctrlId == kEditId1) {
        top.initialText = GetEditText(hEdit1_);
        top.errorText.clear();
        Invalidate();
    } else if (top.kind == ModalKind::ToolEdit) {
        if (ctrlId == kEditId1) top.toolName = GetEditText(hEdit1_);
        if (ctrlId == kEditId2) top.toolTarget = GetEditText(hEdit2_);
        top.errorText.clear();
        Invalidate();
    } else if (top.kind == ModalKind::SfxBuilder) {
        if (ctrlId == kEditId1) top.sfxOutputPath = GetEditText(hEdit1_);
        if (ctrlId == kEditId2) top.sfxExtractPath = GetEditText(hEdit2_);
        top.errorText.clear();
        Invalidate();
    }
}

// ==================== 模态弹窗渲染总入口 ====================

void MainWindow::RenderModals() {
    auto* rt = canvas_.Target();
    D2D1_RECT_F fullWin = RectF(0.0f, 0.0f, DisplayScale::kBaseWidth, DisplayScale::kBaseHeight);

    // 关键：每层弹窗压栈前绘制全窗体遮罩并注册 ModalScrim，
    // 使得背景所有按钮（含标题栏最小化/关闭/设置/编辑模式）100% 锁定不可操作，仅允许拖动遮罩移动窗体！
    for (size_t i = 0; i < modals_.size(); ++i) {
        bool isTop = (i + 1 == modals_.size());
        rt->FillRectangle(fullWin, canvas_.Brush(pal_.modalScrim));
        if (isTop) {
            RegisterHit(fullWin, HitKind::ModalScrim);
        }

        auto& m = modals_[i];
        switch (m.kind) {
            case ModalKind::Confirm:    RenderConfirmModal(m);    break;
            case ModalKind::Settings:   RenderSettingsModal(m);   break;
            case ModalKind::GroupEdit:  RenderGroupEditModal(m);  break;
            case ModalKind::ToolEdit:   RenderToolEditModal(m);   break;
            case ModalKind::SfxBuilder: RenderSfxBuilderModal(m); break;
        }
    }
}

// ==================== 1. Confirm / Notice 弹窗 ====================

void MainWindow::RenderConfirmModal(ModalState& m) {
    bool isTop = (&m == &modals_.back());
    float cardW = 446.0f;
    float msgH  = std::clamp(canvas_.MeasureWrappedHeight(m.message, cardW - 56.0f, 12.6f), 26.0f, 240.0f);
    float cardH = 136.0f + msgH;
    float x = (DisplayScale::kBaseWidth - cardW) * 0.5f;
    float y = (DisplayScale::kBaseHeight - cardH) * 0.5f;

    D2D1_RECT_F card = RectF(x, y, cardW, cardH);
    canvas_.DrawDropShadow(card, 14.0f, 0.30f);
    canvas_.FillAndStrokeRoundRect(card, 14.0f, pal_.surfaceBg, pal_.borderStrong, 1.0f);
    if (isTop) RegisterHit(card, HitKind::ModalCard);

    // 语义色徽标
    D2D1_COLOR_F badgeBg = pal_.accentSoftBg;
    D2D1_COLOR_F badgeFg = pal_.accent;
    std::wstring glyph = L"i";
    if (m.tone == DialogTone::Success) {
        badgeBg = pal_.isDark ? HexColor(0x143824) : HexColor(0xDCFCE7);
        badgeFg = pal_.success;
        glyph = L"✓";
    } else if (m.tone == DialogTone::Warning) {
        badgeBg = pal_.editSoftBg;
        badgeFg = pal_.editAccent;
        glyph = L"!";
    } else if (m.tone == DialogTone::Danger) {
        badgeBg = pal_.dangerSoftBg;
        badgeFg = pal_.danger;
        glyph = L"✕";
    }

    D2D1_RECT_F badgeRc = RectF(x + 24.0f, y + 22.0f, 28.0f, 28.0f);
    canvas_.FillRoundRect(badgeRc, 14.0f, badgeBg);
    canvas_.DrawTextSimple(glyph, badgeRc, 14.0f, badgeFg, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    canvas_.DrawTextSimple(m.title, RectF(x + 62.0f, y + 22.0f, cardW - 86.0f, 28.0f),
        15.0f, pal_.textPrimary, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);

    canvas_.DrawTextSimple(m.message, RectF(x + 28.0f, y + 64.0f, cardW - 56.0f, msgH + 8.0f),
        12.6f, pal_.textSecondary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);

    // 底部操作按钮区
    float btnY = card.bottom - 52.0f;
    float rightEdge = card.right - 24.0f;

    D2D1_RECT_F okRc = RectF(rightEdge - 92.0f, btnY, 92.0f, 32.0f);
    if (isTop) RegisterHit(okRc, HitKind::ConfirmOk);
    int okVar = (m.tone == DialogTone::Danger) ? 4 : 1;
    DrawButton(okRc, m.confirmText.empty() ? LocalizationService::Instance().Get("common.ok") : m.confirmText,
               okVar, isTop && hoverKind_ == HitKind::ConfirmOk);
    rightEdge = okRc.left - 10.0f;

    if (m.showCancel) {
        D2D1_RECT_F cancelRc = RectF(rightEdge - 84.0f, btnY, 84.0f, 32.0f);
        if (isTop) RegisterHit(cancelRc, HitKind::ConfirmCancel);
        DrawButton(cancelRc, m.cancelText.empty() ? LocalizationService::Instance().Get("common.cancel") : m.cancelText,
                   0, isTop && hoverKind_ == HitKind::ConfirmCancel);
        rightEdge = cancelRc.left - 10.0f;
    }

    if (!m.extraText.empty()) {
        D2D1_RECT_F extraRc = RectF(x + 24.0f, btnY, 132.0f, 32.0f);
        if (isTop) RegisterHit(extraRc, HitKind::ConfirmExtra);
        DrawButton(extraRc, m.extraText, 0, isTop && hoverKind_ == HitKind::ConfirmExtra, false, 12.0f);
    }
}

// ==================== 2. Settings 弹窗（含纯 Direct2D 完美圆角下拉菜单） ====================

void MainWindow::RenderSettingsModal(ModalState& m) {
    auto* rt = canvas_.Target();
    const auto& loc = LocalizationService::Instance();
    const auto& cfg = config_.Current();
    bool isTop = (&m == &modals_.back());

    D2D1_RECT_F card = RectF(180.0f, 48.0f, 640.0f, 544.0f);
    canvas_.DrawDropShadow(card, 14.0f, 0.30f);
    canvas_.FillAndStrokeRoundRect(card, 14.0f, pal_.surfaceBg, pal_.borderStrong, 1.0f);
    if (isTop) RegisterHit(card, HitKind::ModalCard);

    // 顶部标题栏
    canvas_.DrawTextSimple(loc.Get("settings.title"), RectF(204.0f, 58.0f, 300.0f, 32.0f),
        16.0f, pal_.textPrimary, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    D2D1_RECT_F closeX = RectF(774.0f, 60.0f, 30.0f, 28.0f);
    if (isTop) RegisterHit(closeX, HitKind::ModalCloseX);
    if (isTop && hoverKind_ == HitKind::ModalCloseX) canvas_.FillRoundRect(closeX, 6.0f, pal_.subtleBg);
    canvas_.DrawTextSimple(L"✕", closeX, 13.0f, pal_.textSecondary, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    rt->DrawLine(D2D1::Point2F(180.0f, 100.0f), D2D1::Point2F(820.0f, 100.0f), canvas_.Brush(pal_.border), 1.0f);

    // 底部按钮栏
    float footTop = 536.0f;
    rt->DrawLine(D2D1::Point2F(180.0f, footTop), D2D1::Point2F(820.0f, footTop), canvas_.Brush(pal_.border), 1.0f);
    D2D1_RECT_F closeBtn = RectF(704.0f, 548.0f, 92.0f, 32.0f);
    if (isTop) RegisterHit(closeBtn, HitKind::SettingsClose);
    DrawButton(closeBtn, loc.Get("common.close"), 1, isTop && hoverKind_ == HitKind::SettingsClose);

    // 可滚动主体区 [180..820, 100..536]
    float bodyTop = 100.0f;
    float bodyBottom = footTop;
    float bodyH = bodyBottom - bodyTop;
    float contentL = 204.0f;
    float contentW = 588.0f;

    float maxScroll = std::max(0.0f, m.contentHeight - bodyH);
    m.scrollY = std::clamp(m.scrollY, 0.0f, maxScroll);

    D2D1_RECT_F themeDropAnchor{};
    D2D1_RECT_F langDropAnchor{};
    D2D1_RECT_F startupDropAnchor{};

    rt->PushAxisAlignedClip(D2D1::RectF(181.0f, bodyTop + 1.0f, 819.0f, bodyBottom - 1.0f), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    float y = bodyTop + 16.0f - m.scrollY;
    float startY = y;

    auto clipHit = [&](const D2D1_RECT_F& r, HitKind k, int idx = -1, const std::wstring& tag = L"") {
        if (!isTop) return;
        D2D1_RECT_F c{ r.left, std::max(r.top, bodyTop), r.right, std::min(r.bottom, bodyBottom) };
        if (c.bottom > c.top && c.right > c.left) {
            RegisterHit(c, k, idx, tag);
        }
    };

    // ----- 区块 1：外观与语言 -----
    canvas_.DrawTextSimple(loc.Get("settings.section.appearance"), RectF(contentL, y, contentW, 22.0f),
        13.5f, pal_.accent, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 30.0f;

    // 主题模式下拉触发器
    canvas_.DrawTextSimple(loc.Get("settings.theme_label"), RectF(contentL, y, 220.0f, 32.0f),
        12.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    themeDropAnchor = RectF(contentL + 230.0f, y, 358.0f, 32.0f);
    clipHit(themeDropAnchor, HitKind::SettingsThemeDropdown);
    {
        std::wstring themeText = loc.Get(
            cfg.theme == AppThemeMode::Light ? "settings.theme.light" :
            (cfg.theme == AppThemeMode::Dark ? "settings.theme.dark" : "settings.theme.system"));
        bool active = (m.openDropdown == 1) || (isTop && hoverKind_ == HitKind::SettingsThemeDropdown);
        canvas_.FillAndStrokeRoundRect(themeDropAnchor, 7.0f, pal_.inputBg, active ? pal_.accent : pal_.borderStrong, active ? 1.4f : 1.0f);
        canvas_.DrawTextSimple(themeText, RectF(themeDropAnchor.left + 12.0f, y, 316.0f, 32.0f),
            12.2f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        canvas_.DrawTextSimple(m.openDropdown == 1 ? L"▴" : L"▾", RectF(themeDropAnchor.right - 26.0f, y, 20.0f, 32.0f),
            12.0f, pal_.textSecondary, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    y += 42.0f;

    // 界面语言下拉触发器 + 刷新按钮
    canvas_.DrawTextSimple(loc.Get("settings.language_label"), RectF(contentL, y, 220.0f, 32.0f),
        12.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    langDropAnchor = RectF(contentL + 230.0f, y, 276.0f, 32.0f);
    clipHit(langDropAnchor, HitKind::SettingsLangDropdown);
    {
        std::wstring langLabel = loc.Get("settings.language.system");
        for (const auto& lo : m.languages) {
            if (str::EqualsIgnoreCase(lo.code, cfg.language)) {
                langLabel = lo.displayName;
                break;
            }
        }
        bool active = (m.openDropdown == 2) || (isTop && hoverKind_ == HitKind::SettingsLangDropdown);
        canvas_.FillAndStrokeRoundRect(langDropAnchor, 7.0f, pal_.inputBg, active ? pal_.accent : pal_.borderStrong, active ? 1.4f : 1.0f);
        canvas_.DrawTextSimple(langLabel, RectF(langDropAnchor.left + 12.0f, y, 236.0f, 32.0f),
            12.2f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        canvas_.DrawTextSimple(m.openDropdown == 2 ? L"▴" : L"▾", RectF(langDropAnchor.right - 26.0f, y, 20.0f, 32.0f),
            12.0f, pal_.textSecondary, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    D2D1_RECT_F langRefBtn = RectF(langDropAnchor.right + 8.0f, y, 74.0f, 32.0f);
    clipHit(langRefBtn, HitKind::SettingsLangRefresh);
    DrawButton(langRefBtn, loc.Get("common.refresh"), 0, isTop && hoverKind_ == HitKind::SettingsLangRefresh, false, 11.8f);
    y += 36.0f;

    canvas_.DrawTextSimple(loc.Get("settings.language_hint"), RectF(contentL, y, contentW, 20.0f),
        11.0f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
    y += 28.0f;

    // 窗口缩放比例（自动 / 自定义：精确步进器 + 预设比例 + 点击“应用”生效，彻底避免实时缩放导致控件移位跑偏）
    canvas_.DrawTextSimple(loc.Get("settings.scale_label"), RectF(contentL, y, contentW, 22.0f),
        12.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 26.0f;

    D2D1_RECT_F autoRadio = RectF(contentL, y, contentW, 26.0f);
    clipHit(autoRadio, HitKind::SettingsScaleAuto);
    DrawRadioOption(canvas_, pal_, autoRadio, m.pendingAutoScale, loc.Get("settings.scale.auto"),
                    isTop && hoverKind_ == HitKind::SettingsScaleAuto);
    y += 28.0f;

    D2D1_RECT_F customRadio = RectF(contentL, y, 240.0f, 26.0f);
    clipHit(customRadio, HitKind::SettingsScaleCustom);
    DrawRadioOption(canvas_, pal_, customRadio, !m.pendingAutoScale, loc.Get("settings.scale.custom"),
                    isTop && hoverKind_ == HitKind::SettingsScaleCustom);
    y += 30.0f;

    // 自定义缩放精确步进器 (− / 100% / +) + 快捷预设胶囊 + 显式“应用”按钮（调整期间窗体保持静止，绝不漂移）
    int pendingPct = static_cast<int>(std::round(m.pendingCustomScale * 100.0));
    bool decDis = (pendingPct <= static_cast<int>(DisplayScale::kMinScale * 100.0));
    bool incDis = (pendingPct >= static_cast<int>(DisplayScale::kMaxScale * 100.0));

    float sx = contentL + 24.0f;
    D2D1_RECT_F sDecRc = RectF(sx, y, 28.0f, 28.0f);
    D2D1_RECT_F sValRc = RectF(sx + 32.0f, y, 54.0f, 28.0f);
    D2D1_RECT_F sIncRc = RectF(sx + 90.0f, y, 28.0f, 28.0f);
    clipHit(sDecRc, HitKind::SettingsScaleDec);
    clipHit(sIncRc, HitKind::SettingsScaleInc);

    bool sDecHov = isTop && hoverKind_ == HitKind::SettingsScaleDec && !decDis;
    bool sIncHov = isTop && hoverKind_ == HitKind::SettingsScaleInc && !incDis;
    D2D1_COLOR_F sDecTx = pal_.textPrimary; if (decDis) sDecTx.a *= 0.35f;
    D2D1_COLOR_F sIncTx = pal_.textPrimary; if (incDis) sIncTx.a *= 0.35f;

    canvas_.FillAndStrokeRoundRect(sDecRc, 6.0f, sDecHov ? pal_.subtleBg : pal_.cardBg, pal_.borderStrong, 1.0f);
    canvas_.DrawTextSimple(L"−", sDecRc, 14.0f, sDecTx, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    canvas_.FillAndStrokeRoundRect(sValRc, 6.0f, pal_.inputBg, m.pendingAutoScale ? pal_.border : pal_.accent, 1.0f);
    canvas_.DrawTextSimple(std::to_wstring(pendingPct) + L"%", sValRc, 12.2f,
        m.pendingAutoScale ? pal_.textMuted : pal_.accent, DWRITE_FONT_WEIGHT_BOLD,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    canvas_.FillAndStrokeRoundRect(sIncRc, 6.0f, sIncHov ? pal_.subtleBg : pal_.cardBg, pal_.borderStrong, 1.0f);
    canvas_.DrawTextSimple(L"+", sIncRc, 14.0f, sIncTx, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 快捷预设胶囊 75% / 100% / 125% / 150% / 175% / 200%
    const int presets[] = { 75, 100, 125, 150, 175, 200 };
    float px = sIncRc.right + 12.0f;
    for (int pVal : presets) {
        D2D1_RECT_F pRc = RectF(px, y + 1.0f, 46.0f, 26.0f);
        clipHit(pRc, HitKind::SettingsScalePreset, pVal);
        bool pSel = (!m.pendingAutoScale && pendingPct == pVal);
        bool pHov = (isTop && hoverKind_ == HitKind::SettingsScalePreset && hoverIndex_ == pVal);
        canvas_.FillAndStrokeRoundRect(pRc, 6.0f, pSel ? pal_.accentSoftBg : (pHov ? pal_.subtleBg : pal_.cardBg),
                                       pSel ? pal_.accent : pal_.border, 1.0f);
        canvas_.DrawTextSimple(std::to_wstring(pVal) + L"%", pRc, 10.8f, pSel ? pal_.accent : pal_.textSecondary,
            pSel ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        px += 50.0f;
    }

    // 显式“应用”按钮：当待应用的自定义缩放与当前生效值不同时高亮提示，点击一次平滑缩放
    bool scaleDirty = !m.pendingAutoScale &&
                      (cfg.autoScale || std::abs(cfg.customScale - m.pendingCustomScale) > 0.001);
    D2D1_RECT_F applyRc = RectF(contentL + contentW - 86.0f, y, 86.0f, 28.0f);
    if (scaleDirty) clipHit(applyRc, HitKind::SettingsScaleApply);
    DrawButton(applyRc, loc.Get("settings.scale.apply"), scaleDirty ? 1 : 0,
               isTop && scaleDirty && hoverKind_ == HitKind::SettingsScaleApply, !scaleDirty, 11.8f);
    y += 32.0f;

    if (scaleDirty) {
        double targetTotal = m.pendingCustomScale * systemDpiScale_;
        int targetTotalPct = static_cast<int>(std::round(targetTotal * 100.0));
        int targetPxW = static_cast<int>(std::round(DisplayScale::kBaseWidth * targetTotal));
        int targetPxH = static_cast<int>(std::round(DisplayScale::kBaseHeight * targetTotal));
        std::wstring prevInfo = loc.Format("settings.scale.pending_info", {
            std::to_wstring(targetTotalPct), std::to_wstring(targetPxW), std::to_wstring(targetPxH) });
        canvas_.DrawTextSimple(prevInfo, RectF(contentL + 24.0f, y, contentW - 24.0f, 20.0f),
            11.2f, pal_.accent, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        int effPct = static_cast<int>(std::round(totalScale_ * 100.0));
        int winPxW = static_cast<int>(std::round(DisplayScale::kBaseWidth * totalScale_));
        int winPxH = static_cast<int>(std::round(DisplayScale::kBaseHeight * totalScale_));
        std::wstring scaleInfo = loc.Format("settings.scale.current_info", {
            std::to_wstring(effPct), std::to_wstring(winPxW), std::to_wstring(winPxH) });
        canvas_.DrawTextSimple(scaleInfo, RectF(contentL + 24.0f, y, contentW - 24.0f, 20.0f),
            11.2f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    y += 30.0f;

    // 用户界面悬停提示开关（默认隐藏，类似 MSI Afterburner 的可自控提示气泡）
    D2D1_RECT_F tipChkRc = RectF(contentL, y, contentW, 26.0f);
    clipHit(tipChkRc, HitKind::SettingsShowUiTooltips);
    DrawCheckboxOption(canvas_, pal_, tipChkRc, cfg.showUiTooltips, loc.Get("settings.ui_tooltips"),
                       isTop && hoverKind_ == HitKind::SettingsShowUiTooltips);
    y += 26.0f;
    canvas_.DrawTextSimple(loc.Get("settings.ui_tooltips_desc"), RectF(contentL + 28.0f, y, contentW - 28.0f, 18.0f),
        11.0f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
    y += 24.0f;

    // 工具右键菜单开关（打开文件所在的位置 & 复制文件地址不带引号，两项均默认开启）
    D2D1_RECT_F ctxOpenRc = RectF(contentL, y, contentW, 26.0f);
    clipHit(ctxOpenRc, HitKind::SettingsCtxOpenLocation);
    DrawCheckboxOption(canvas_, pal_, ctxOpenRc, cfg.enableContextMenuOpenLocation, loc.Get("settings.ctx_open_location"),
                       isTop && hoverKind_ == HitKind::SettingsCtxOpenLocation);
    y += 28.0f;

    D2D1_RECT_F ctxCopyRc = RectF(contentL, y, contentW, 26.0f);
    clipHit(ctxCopyRc, HitKind::SettingsCtxCopyPath);
    DrawCheckboxOption(canvas_, pal_, ctxCopyRc, cfg.enableContextMenuCopyPath, loc.Get("settings.ctx_copy_path"),
                       isTop && hoverKind_ == HitKind::SettingsCtxCopyPath);
    y += 26.0f;
    canvas_.DrawTextSimple(loc.Get("settings.ctx_menu_desc"), RectF(contentL + 28.0f, y, contentW - 28.0f, 18.0f),
        11.0f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
    y += 26.0f;

    rt->DrawLine(D2D1::Point2F(contentL, y), D2D1::Point2F(contentL + contentW, y), canvas_.Brush(pal_.border), 1.0f);
    y += 16.0f;

    // ----- 区块 2：布局与滚动设置 -----
    canvas_.DrawTextSimple(loc.Get("settings.section.layout"), RectF(contentL, y, contentW, 22.0f),
        13.5f, pal_.accent, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 28.0f;

    // 启动时默认选中分组（可选固定分组或恢复上次最后打开的分组）
    canvas_.DrawTextSimple(loc.Get("settings.layout.startup_group"), RectF(contentL, y, 220.0f, 32.0f),
        12.2f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    startupDropAnchor = RectF(contentL + 230.0f, y, 358.0f, 32.0f);
    clipHit(startupDropAnchor, HitKind::SettingsStartupGroupDropdown);
    {
        std::wstring startupLabel = loc.Get("sidebar.hardware_info");
        if (cfg.startupGroup == kStartupGroupLastOpened) {
            startupLabel = loc.Get("settings.layout.startup_group_last");
        } else if (cfg.startupGroup != kHardwareGroupId) {
            for (const auto& g : cfg.groups) {
                if (g.id == cfg.startupGroup) {
                    startupLabel = g.name;
                    break;
                }
            }
        }
        bool active = (m.openDropdown == 3) || (isTop && hoverKind_ == HitKind::SettingsStartupGroupDropdown);
        canvas_.FillAndStrokeRoundRect(startupDropAnchor, 7.0f, pal_.inputBg, active ? pal_.accent : pal_.borderStrong, active ? 1.4f : 1.0f);
        canvas_.DrawTextSimple(startupLabel, RectF(startupDropAnchor.left + 12.0f, y, 316.0f, 32.0f),
            12.2f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        canvas_.DrawTextSimple(m.openDropdown == 3 ? L"▴" : L"▾", RectF(startupDropAnchor.right - 26.0f, y, 20.0f, 32.0f),
            12.0f, pal_.textSecondary, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    y += 42.0f;

    D2D1_RECT_F d1{}, i1{}, d2{}, i2{}, d3{}, i3{};
    DrawStepperRow(canvas_, pal_, loc.Get("settings.layout.max_groups"), cfg.maxVisibleGroupsWithoutScroll,
        contentL, y, contentW,
        isTop && hoverKind_ == HitKind::SettingsDecMaxGroups, isTop && hoverKind_ == HitKind::SettingsIncMaxGroups,
        cfg.maxVisibleGroupsWithoutScroll <= 3, cfg.maxVisibleGroupsWithoutScroll >= 20, d1, i1);
    clipHit(d1, HitKind::SettingsDecMaxGroups);
    clipHit(i1, HitKind::SettingsIncMaxGroups);
    y += 36.0f;

    DrawStepperRow(canvas_, pal_, loc.Get("settings.layout.grid_cols"), cfg.gridColumns,
        contentL, y, contentW,
        isTop && hoverKind_ == HitKind::SettingsDecGridCols, isTop && hoverKind_ == HitKind::SettingsIncGridCols,
        cfg.gridColumns <= 2, cfg.gridColumns >= 10, d2, i2);
    clipHit(d2, HitKind::SettingsDecGridCols);
    clipHit(i2, HitKind::SettingsIncGridCols);
    y += 36.0f;

    DrawStepperRow(canvas_, pal_, loc.Get("settings.layout.grid_rows"), cfg.gridRows,
        contentL, y, contentW,
        isTop && hoverKind_ == HitKind::SettingsDecGridRows, isTop && hoverKind_ == HitKind::SettingsIncGridRows,
        cfg.gridRows <= 1, cfg.gridRows >= 8, d3, i3);
    clipHit(d3, HitKind::SettingsDecGridRows);
    clipHit(i3, HitKind::SettingsIncGridRows);
    y += 34.0f;

    canvas_.DrawTextSimple(loc.Get("settings.layout.hint"), RectF(contentL, y, contentW, 30.0f),
        11.0f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
    y += 34.0f;

    rt->DrawLine(D2D1::Point2F(contentL, y), D2D1::Point2F(contentL + contentW, y), canvas_.Brush(pal_.border), 1.0f);
    y += 16.0f;

    // ----- 区块 3：图标维护与便携封装 -----
    canvas_.DrawTextSimple(loc.Get("settings.section.maintenance"), RectF(contentL, y, contentW, 22.0f),
        13.5f, pal_.accent, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 28.0f;

    // 清理未使用的自定义图标
    D2D1_RECT_F cleanRow = RectF(contentL, y, contentW, 54.0f);
    canvas_.FillAndStrokeRoundRect(cleanRow, 8.0f, pal_.cardBg, pal_.border, 1.0f);
    canvas_.DrawTextSimple(loc.Get("settings.clean_icons"), RectF(contentL + 12.0f, y + 7.0f, 384.0f, 20.0f),
        12.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    canvas_.DrawTextSimple(loc.Get("settings.clean_icons_desc"), RectF(contentL + 12.0f, y + 28.0f, 384.0f, 18.0f),
        10.8f, pal_.textSecondary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
    D2D1_RECT_F cleanBtn = RectF(contentL + contentW - 182.0f, y + 11.0f, 170.0f, 32.0f);
    clipHit(cleanBtn, HitKind::SettingsCleanIcons);
    DrawButton(cleanBtn, loc.Get("settings.clean_icons"), 0, isTop && hoverKind_ == HitKind::SettingsCleanIcons, false, 11.4f);
    y += 64.0f;

    // 制作便携式自解压释放程序
    D2D1_RECT_F sfxRow = RectF(contentL, y, contentW, 54.0f);
    canvas_.FillAndStrokeRoundRect(sfxRow, 8.0f, pal_.cardBg, pal_.border, 1.0f);
    canvas_.DrawTextSimple(loc.Get("settings.build_sfx"), RectF(contentL + 12.0f, y + 7.0f, 384.0f, 20.0f),
        12.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    canvas_.DrawTextSimple(loc.Get("settings.build_sfx_desc"), RectF(contentL + 12.0f, y + 28.0f, 384.0f, 18.0f),
        10.8f, pal_.textSecondary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
    D2D1_RECT_F sfxBtn = RectF(contentL + contentW - 182.0f, y + 11.0f, 170.0f, 32.0f);
    clipHit(sfxBtn, HitKind::SettingsBuildSfx);
    DrawButton(sfxBtn, loc.Get("settings.build_sfx"), 1, isTop && hoverKind_ == HitKind::SettingsBuildSfx, false, 11.4f);
    y += 66.0f;

    rt->DrawLine(D2D1::Point2F(contentL, y), D2D1::Point2F(contentL + contentW, y), canvas_.Brush(pal_.border), 1.0f);
    y += 16.0f;

    // ----- 区块 4：关于与便携声明（完整包含用户要求的卸载清理原文） -----
    canvas_.DrawTextSimple(loc.Get("settings.section.about"), RectF(contentL, y, contentW, 22.0f),
        13.5f, pal_.accent, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 26.0f;

    std::wstring verText = loc.Get("settings.version_label") + AppVersion::kAppNameW + L" v" + AppVersion::kCurrentW;
    canvas_.DrawTextSimple(verText, RectF(contentL, y, contentW, 22.0f),
        12.2f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 28.0f;

    std::wstring noticeText = loc.Get("settings.uninstall_notice");
    float noticeH = canvas_.MeasureWrappedHeight(noticeText, contentW - 28.0f, 12.0f) + 22.0f;
    D2D1_RECT_F noticeBox = RectF(contentL, y, contentW, noticeH);
    canvas_.FillAndStrokeRoundRect(noticeBox, 8.0f, pal_.subtleBg, pal_.border, 1.0f);
    canvas_.DrawTextSimple(noticeText, RectF(contentL + 14.0f, y + 11.0f, contentW - 28.0f, noticeH - 18.0f),
        12.0f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
    y += noticeH + 20.0f;

    m.contentHeight = (y - startY) + 16.0f;

    rt->PopAxisAlignedClip();

    // 滚动条
    if (m.contentHeight > bodyH + 1.0f) {
        canvas_.DrawScrollbar(D2D1::RectF(805.0f, bodyTop + 6.0f, 813.0f, bodyBottom - 6.0f),
                              m.contentHeight, bodyH, m.scrollY, pal_, false);
    }

    // ==================== 纯 Direct2D 圆角浮动下拉菜单（在裁剪层之外置顶绘制，四角丝滑无锯齿无溢出） ====================
    if (isTop && (m.openDropdown == 1 || m.openDropdown == 2 || m.openDropdown == 3)) {
        struct DropItem { std::wstring label; std::wstring tag; bool selected; };
        std::vector<DropItem> items;
        D2D1_RECT_F anchor{};

        if (m.openDropdown == 1) {
            anchor = themeDropAnchor;
            items.push_back({ loc.Get("settings.theme.system"), L"system", cfg.theme == AppThemeMode::System });
            items.push_back({ loc.Get("settings.theme.light"),  L"light",  cfg.theme == AppThemeMode::Light });
            items.push_back({ loc.Get("settings.theme.dark"),   L"dark",   cfg.theme == AppThemeMode::Dark });
        } else if (m.openDropdown == 2) {
            anchor = langDropAnchor;
            for (const auto& lo : m.languages) {
                items.push_back({ lo.displayName, lo.code, str::EqualsIgnoreCase(lo.code, cfg.language) });
            }
        } else {
            anchor = startupDropAnchor;
            items.push_back({ loc.Get("settings.layout.startup_group_last"), kStartupGroupLastOpened, cfg.startupGroup == kStartupGroupLastOpened });
            items.push_back({ loc.Get("sidebar.hardware_info"),              kHardwareGroupId,        cfg.startupGroup == kHardwareGroupId });
            for (const auto& g : cfg.groups) {
                items.push_back({ g.name, g.id, cfg.startupGroup == g.id });
            }
        }

        const float pad = 4.0f;
        const float itemH = 30.0f;
        int totalCount = static_cast<int>(items.size());
        int visibleCount = std::min(totalCount, 7);
        int maxDropScroll = std::max(0, totalCount - visibleCount);
        m.dropdownScroll = std::clamp(m.dropdownScroll, 0, maxDropScroll);

        float menuH = pad * 2.0f + visibleCount * itemH;
        float menuW = anchor.right - anchor.left;
        float menuX = anchor.left;
        float menuY = anchor.bottom + 4.0f;
        if (menuY + menuH > card.bottom - 12.0f) {
            menuY = std::max(card.top + 12.0f, anchor.top - 4.0f - menuH);
        }

        D2D1_RECT_F menuRc = RectF(menuX, menuY, menuW, menuH);
        canvas_.DrawDropShadow(menuRc, 9.0f, 0.28f);
        canvas_.FillAndStrokeRoundRect(menuRc, 9.0f, pal_.surfaceBg, pal_.borderStrong, 1.0f);

        bool hasDropScroll = (maxDropScroll > 0);
        float itemW = menuW - pad * 2.0f - (hasDropScroll ? 8.0f : 0.0f);
        for (int i = 0; i < visibleCount; ++i) {
            const auto& item = items[m.dropdownScroll + i];
            D2D1_RECT_F iRc = RectF(menuX + pad, menuY + pad + i * itemH, itemW, itemH);
            RegisterHit(iRc, HitKind::SettingsDropdownItem, m.openDropdown, item.tag);
            bool hov = (hoverKind_ == HitKind::SettingsDropdownItem && hoverIndex_ == m.openDropdown && hoverTag_ == item.tag);
            if (item.selected) {
                canvas_.FillRoundRect(iRc, 5.0f, pal_.accentSoftBg);
            } else if (hov) {
                canvas_.FillRoundRect(iRc, 5.0f, pal_.subtleBg);
            }
            canvas_.DrawTextSimple(item.label, RectF(iRc.left + 10.0f, iRc.top, itemW - 20.0f, itemH),
                12.2f, item.selected ? pal_.accent : pal_.textPrimary,
                item.selected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        }

        if (hasDropScroll) {
            canvas_.DrawScrollbar(
                D2D1::RectF(menuRc.right - 9.0f, menuRc.top + pad, menuRc.right - 3.0f, menuRc.bottom - pad),
                static_cast<float>(totalCount) * itemH,
                static_cast<float>(visibleCount) * itemH,
                static_cast<float>(m.dropdownScroll) * itemH,
                pal_, false);
        }
    }
}

// ==================== 3. GroupEdit 弹窗 ====================

void MainWindow::RenderGroupEditModal(ModalState& m) {
    const auto& loc = LocalizationService::Instance();
    bool isTop = (&m == &modals_.back());

    D2D1_RECT_F card = RectF(270.0f, 200.0f, 460.0f, 224.0f);
    canvas_.DrawDropShadow(card, 12.0f, 0.30f);
    canvas_.FillAndStrokeRoundRect(card, 12.0f, pal_.surfaceBg, pal_.borderStrong, 1.0f);
    if (isTop) RegisterHit(card, HitKind::ModalCard);

    canvas_.DrawTextSimple(loc.Get(m.isEdit ? "dialog.group.edit_title" : "dialog.group.add_title"),
        RectF(294.0f, 214.0f, 380.0f, 28.0f), 15.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_BOLD);

    canvas_.DrawTextSimple(loc.Get("dialog.group.name_label"),
        RectF(294.0f, 258.0f, 412.0f, 22.0f), 12.2f, pal_.textSecondary);

    // 与 Win32 EDIT (hEdit1_) 对齐的圆角输入框边框
    canvas_.FillAndStrokeRoundRect(kGroupNameBox, 7.0f, pal_.inputBg,
        m.errorText.empty() ? pal_.borderStrong : pal_.danger, 1.2f);

    if (!m.errorText.empty()) {
        canvas_.DrawTextSimple(m.errorText, RectF(294.0f, 326.0f, 412.0f, 26.0f),
            11.5f, pal_.danger, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    D2D1_RECT_F cancelRc = RectF(522.0f, 372.0f, 86.0f, 32.0f);
    D2D1_RECT_F saveRc   = RectF(618.0f, 372.0f, 88.0f, 32.0f);
    if (isTop) {
        RegisterHit(cancelRc, HitKind::GroupCancel);
        RegisterHit(saveRc,   HitKind::GroupSave);
    }
    DrawButton(cancelRc, loc.Get("common.cancel"), 0, isTop && hoverKind_ == HitKind::GroupCancel);
    DrawButton(saveRc,   loc.Get("common.save"),   1, isTop && hoverKind_ == HitKind::GroupSave);
}

// ==================== 4. ToolEdit 弹窗 ====================

void MainWindow::RenderToolEditModal(ModalState& m) {
    auto* rt = canvas_.Target();
    const auto& loc = LocalizationService::Instance();
    bool isTop = (&m == &modals_.back());

    D2D1_RECT_F card = RectF(185.0f, 38.0f, 630.0f, 564.0f);
    canvas_.DrawDropShadow(card, 14.0f, 0.30f);
    canvas_.FillAndStrokeRoundRect(card, 14.0f, pal_.surfaceBg, pal_.borderStrong, 1.0f);
    if (isTop) RegisterHit(card, HitKind::ModalCard);

    canvas_.DrawTextSimple(loc.Get(m.isEdit ? "dialog.tool.edit_title" : "dialog.tool.add_title"),
        RectF(210.0f, 52.0f, 420.0f, 28.0f), 15.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_BOLD);

    // 1. 工具名称（多行，最多 3 行，实时行数提示）
    auto nameLines = str::SplitLines(m.toolName);
    int lineCount = std::max(1, static_cast<int>(nameLines.size()));
    canvas_.DrawTextSimple(loc.Get("dialog.tool.name_label"), RectF(210.0f, 94.0f, 420.0f, 22.0f), 12.0f, pal_.textSecondary);
    canvas_.DrawTextSimple(loc.Format("dialog.tool.line_count", { std::to_wstring(lineCount) }),
        RectF(630.0f, 94.0f, 160.0f, 22.0f), 11.5f, lineCount > 3 ? pal_.danger : pal_.textMuted,
        lineCount > 3 ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
    canvas_.FillAndStrokeRoundRect(kToolNameBox, 8.0f, pal_.inputBg, pal_.borderStrong, 1.2f);

    // 2. 工具目标路径/URL + 选择文件 / 选择文件夹按钮
    canvas_.DrawTextSimple(loc.Get("dialog.tool.target_label"), RectF(210.0f, 196.0f, 580.0f, 22.0f), 12.0f, pal_.textSecondary);
    canvas_.FillAndStrokeRoundRect(kToolTargetBox, 8.0f, pal_.inputBg, pal_.borderStrong, 1.2f);

    D2D1_RECT_F pickFileRc   = RectF(614.0f, 222.0f, 84.0f, 32.0f);
    D2D1_RECT_F pickFolderRc = RectF(704.0f, 222.0f, 86.0f, 32.0f);
    if (isTop) {
        RegisterHit(pickFileRc,   HitKind::ToolPickFile);
        RegisterHit(pickFolderRc, HitKind::ToolPickFolder);
    }
    DrawButton(pickFileRc,   loc.Get("dialog.tool.pick_file"),   0, isTop && hoverKind_ == HitKind::ToolPickFile,   false, 11.5f);
    DrawButton(pickFolderRc, loc.Get("dialog.tool.pick_folder"), 0, isTop && hoverKind_ == HitKind::ToolPickFolder, false, 11.5f);

    // 实时自动识别类型与实际存储相对路径预览
    auto valRes = PathGuard::ValidateAndNormalize(m.toolTarget, true);
    std::wstring typeLabel;
    D2D1_COLOR_F typeCol = pal_.textSecondary;
    if (valRes.isValid) {
        if (valRes.targetType == ToolTargetType::File)        { typeLabel = loc.Get("target.type.file");   typeCol = pal_.success; }
        else if (valRes.targetType == ToolTargetType::Folder) { typeLabel = loc.Get("target.type.folder"); typeCol = pal_.success; }
        else if (valRes.targetType == ToolTargetType::Url)    { typeLabel = loc.Get("target.type.url");    typeCol = pal_.accent; }
    } else {
        typeLabel = loc.Get("target.type.unknown");
        typeCol = str::Trim(m.toolTarget).empty() ? pal_.textMuted : pal_.danger;
    }

    D2D1_RECT_F infoBox = RectF(210.0f, 264.0f, 580.0f, 52.0f);
    canvas_.FillAndStrokeRoundRect(infoBox, 8.0f, pal_.subtleBg, pal_.border, 1.0f);
    canvas_.DrawTextSimple(loc.Get("dialog.tool.detected_type") + typeLabel,
        RectF(220.0f, 269.0f, 560.0f, 20.0f), 11.4f, typeCol, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
    std::wstring storedPreview = valRes.normalizedStorageTarget.empty() ? L"—" : valRes.normalizedStorageTarget;
    canvas_.DrawTextSimple(loc.Get("dialog.tool.stored_path_preview") + storedPreview,
        RectF(220.0f, 291.0f, 560.0f, 20.0f), 11.2f, pal_.textSecondary, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);

    // 2.5 以管理员身份打开选项（当目标明确为文件夹或网址时自动置灰不可选）
    bool adminDisabled = valRes.isValid && valRes.targetType != ToolTargetType::File;
    D2D1_RECT_F chkAdminRc = RectF(210.0f, 324.0f, 580.0f, 28.0f);
    if (isTop && !adminDisabled) {
        RegisterHit(chkAdminRc, HitKind::ToolChkRunAsAdmin);
    }
    DrawCheckboxOption(canvas_, pal_, chkAdminRc, m.toolRunAsAdmin && !adminDisabled,
                       loc.Get("dialog.tool.run_as_admin"),
                       isTop && !adminDisabled && hoverKind_ == HitKind::ToolChkRunAsAdmin, adminDisabled);

    // 3. 图标设置（目标图标 vs 自定义图标 + 实时预览）
    canvas_.DrawTextSimple(loc.Get("dialog.tool.icon_section"), RectF(210.0f, 360.0f, 240.0f, 22.0f),
        12.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD);

    D2D1_RECT_F prevFrame = RectF(210.0f, 388.0f, 84.0f, 84.0f);
    canvas_.FillAndStrokeRoundRect(prevFrame, 11.0f, pal_.cardBg, pal_.border, 1.0f);
    ResolvedIcon prevIcon = icons_.ResolvePreviewIcon(rt, m.useCustomIcon, m.pendingIconPath,
        valRes.isValid ? valRes.normalizedStorageTarget : m.toolTarget);
    D2D1_RECT_F prevIconRc = InsetRectF(prevFrame, 16.0f, 16.0f);
    canvas_.DrawResolvedIcon(prevIcon, prevIconRc);
    if (m.toolRunAsAdmin && !adminDisabled) {
        canvas_.DrawAdminShieldBadge(prevIconRc, pal_);
    }

    D2D1_RECT_F rTarget = RectF(310.0f, 390.0f, 260.0f, 26.0f);
    D2D1_RECT_F rCustom = RectF(310.0f, 420.0f, 260.0f, 26.0f);
    D2D1_RECT_F pickIconBtn = RectF(580.0f, 418.0f, 210.0f, 30.0f);
    if (isTop) {
        RegisterHit(rTarget, HitKind::ToolIconTarget);
        RegisterHit(rCustom, HitKind::ToolIconCustom);
        RegisterHit(pickIconBtn, HitKind::ToolPickCustomIcon);
    }
    DrawRadioOption(canvas_, pal_, rTarget, !m.useCustomIcon, loc.Get("dialog.tool.use_target_icon"),
                    isTop && hoverKind_ == HitKind::ToolIconTarget);
    DrawRadioOption(canvas_, pal_, rCustom, m.useCustomIcon, loc.Get("dialog.tool.use_custom_icon"),
                    isTop && hoverKind_ == HitKind::ToolIconCustom);
    DrawButton(pickIconBtn, loc.Get("dialog.tool.pick_icon"), 0,
               isTop && hoverKind_ == HitKind::ToolPickCustomIcon, !m.useCustomIcon, 11.3f);

    if (m.useCustomIcon && !m.pendingIconPath.empty()) {
        canvas_.DrawTextSimple(m.pendingIconPath, RectF(314.0f, 454.0f, 476.0f, 20.0f),
            11.0f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
    }

    // 校验错误提示
    if (!m.errorText.empty()) {
        canvas_.DrawTextSimple(m.errorText, RectF(210.0f, 482.0f, 580.0f, 52.0f),
            11.4f, pal_.danger, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
    }

    // 底部按钮
    D2D1_RECT_F cancelRc = RectF(604.0f, 550.0f, 88.0f, 32.0f);
    D2D1_RECT_F saveRc   = RectF(702.0f, 550.0f, 88.0f, 32.0f);
    if (isTop) {
        RegisterHit(cancelRc, HitKind::ToolCancel);
        RegisterHit(saveRc,   HitKind::ToolSave);
    }
    DrawButton(cancelRc, loc.Get("common.cancel"), 0, isTop && hoverKind_ == HitKind::ToolCancel);
    DrawButton(saveRc,   loc.Get("common.save"),   1, isTop && hoverKind_ == HitKind::ToolSave);
}

// ==================== 5. SfxBuilder 便携式自解压释放程序打包弹窗 ====================

void MainWindow::RenderSfxBuilderModal(ModalState& m) {
    const auto& loc = LocalizationService::Instance();
    bool isTop = (&m == &modals_.back());

    D2D1_RECT_F card = RectF(185.0f, 70.0f, 630.0f, 500.0f);
    canvas_.DrawDropShadow(card, 12.0f, 0.30f);
    canvas_.FillAndStrokeRoundRect(card, 12.0f, pal_.surfaceBg, pal_.borderStrong, 1.0f);
    if (isTop) RegisterHit(card, HitKind::ModalCard);

    canvas_.DrawTextSimple(loc.Get("sfx.title"), RectF(210.0f, 84.0f, 480.0f, 28.0f),
        15.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_BOLD);

    // 1. 源目录（只读）
    canvas_.DrawTextSimple(loc.Get("sfx.source_dir_label"), RectF(210.0f, 126.0f, 580.0f, 20.0f), 11.8f, pal_.textSecondary);
    canvas_.FillAndStrokeRoundRect(kSfxSourceBox, 7.0f, pal_.inputBg, pal_.border, 1.0f);

    // 2. 输出 EXE 路径 + 浏览
    canvas_.DrawTextSimple(loc.Get("sfx.output_path_label"), RectF(210.0f, 190.0f, 580.0f, 20.0f), 11.8f, pal_.textSecondary);
    canvas_.FillAndStrokeRoundRect(kSfxOutputBox, 7.0f, pal_.inputBg, pal_.borderStrong, 1.2f);
    D2D1_RECT_F outBrowseRc = RectF(706.0f, 214.0f, 84.0f, 32.0f);
    if (isTop && !m.sfxBuilding) RegisterHit(outBrowseRc, HitKind::SfxBrowseOutput);
    DrawButton(outBrowseRc, loc.Get("common.browse"), 0, isTop && !m.sfxBuilding && hoverKind_ == HitKind::SfxBrowseOutput, m.sfxBuilding, 11.5f);

    // 3. 释放程序默认释放路径 + 浏览
    canvas_.DrawTextSimple(loc.Get("sfx.default_extract_label"), RectF(210.0f, 254.0f, 580.0f, 20.0f), 11.8f, pal_.textSecondary);
    canvas_.FillAndStrokeRoundRect(kSfxExtractBox, 7.0f, pal_.inputBg, pal_.borderStrong, 1.2f);
    D2D1_RECT_F extBrowseRc = RectF(706.0f, 278.0f, 84.0f, 32.0f);
    if (isTop && !m.sfxBuilding) RegisterHit(extBrowseRc, HitKind::SfxBrowseExtract);
    DrawButton(extBrowseRc, loc.Get("common.browse"), 0, isTop && !m.sfxBuilding && hoverKind_ == HitKind::SfxBrowseExtract, m.sfxBuilding, 11.5f);

    // 4. 默认勾选桌面/开始菜单快捷方式
    D2D1_RECT_F chkDesk  = RectF(210.0f, 324.0f, 580.0f, 26.0f);
    D2D1_RECT_F chkStart = RectF(210.0f, 354.0f, 580.0f, 26.0f);
    if (isTop && !m.sfxBuilding) {
        RegisterHit(chkDesk,  HitKind::SfxChkDesktop);
        RegisterHit(chkStart, HitKind::SfxChkStartMenu);
    }
    DrawCheckboxOption(canvas_, pal_, chkDesk,  m.sfxDesktop,   loc.Get("sfx.default_desktop_cb"),
                       isTop && hoverKind_ == HitKind::SfxChkDesktop, m.sfxBuilding);
    DrawCheckboxOption(canvas_, pal_, chkStart, m.sfxStartMenu, loc.Get("sfx.default_startmenu_cb"),
                       isTop && hoverKind_ == HitKind::SfxChkStartMenu, m.sfxBuilding);

    // 5. 4 GB 上限提示卡片
    D2D1_RECT_F warnBox = RectF(210.0f, 390.0f, 580.0f, 36.0f);
    canvas_.FillAndStrokeRoundRect(warnBox, 7.0f, pal_.editSoftBg, pal_.editBorder, 1.0f);
    canvas_.DrawTextSimple(loc.Get("sfx.size_limit_hint"), RectF(222.0f, 392.0f, 556.0f, 32.0f),
        11.2f, pal_.editAccent, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);

    // 6. 实时进度条或错误提示
    if (m.sfxBuilding) {
        float pct = (m.sfxTotal > 0) ? std::clamp(static_cast<float>(m.sfxProcessed) / static_cast<float>(m.sfxTotal), 0.0f, 1.0f) : 0.15f;
        std::wstring progText = loc.Format("sfx.progress_detail", {
            std::to_wstring(m.sfxProcessed), std::to_wstring(m.sfxTotal), str::FormatBytes(m.sfxBytes) });
        canvas_.DrawTextSimple(loc.Get("sfx.building") + L"  " + progText, RectF(210.0f, 438.0f, 580.0f, 20.0f),
            11.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);

        D2D1_RECT_F barBg = RectF(210.0f, 464.0f, 580.0f, 10.0f);
        canvas_.FillRoundRect(barBg, 5.0f, pal_.subtleBg);
        canvas_.FillRoundRect(RectF(210.0f, 464.0f, std::max(14.0f, 580.0f * pct), 10.0f), 5.0f, pal_.accent);

        if (!m.sfxCurrentFile.empty()) {
            canvas_.DrawTextSimple(m.sfxCurrentFile, RectF(210.0f, 478.0f, 580.0f, 18.0f),
                10.8f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        }
    } else if (!m.errorText.empty()) {
        canvas_.DrawTextSimple(m.errorText, RectF(210.0f, 440.0f, 580.0f, 48.0f),
            11.5f, pal_.danger, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
    }

    // 底部操作按钮
    D2D1_RECT_F cancelRc = RectF(586.0f, 518.0f, 92.0f, 32.0f);
    D2D1_RECT_F buildRc  = RectF(688.0f, 518.0f, 102.0f, 32.0f);
    if (isTop) {
        RegisterHit(cancelRc, HitKind::SfxCancel);
        if (!m.sfxBuilding) RegisterHit(buildRc, HitKind::SfxBuild);
    }
    DrawButton(cancelRc, loc.Get("common.cancel"), 0, isTop && hoverKind_ == HitKind::SfxCancel);
    DrawButton(buildRc,  loc.Get("sfx.start_build"), 1, isTop && !m.sfxBuilding && hoverKind_ == HitKind::SfxBuild, m.sfxBuilding);
}

// ==================== 模态交互处理 ====================

bool MainWindow::HandleModalClick(const HitRegion& hit, float lx, float ly) {
    if (modals_.empty()) return false;
    auto& m = modals_.back();
    const auto& loc = LocalizationService::Instance();
    auto& cfg = config_.Current();

    // 若设置页下拉菜单正处于打开状态，优先处理选项点击或收起菜单
    if (m.kind == ModalKind::Settings && m.openDropdown != 0) {
        if (hit.kind == HitKind::SettingsDropdownItem) {
            if (hit.index == 1) {
                if (hit.tag == L"light")      cfg.theme = AppThemeMode::Light;
                else if (hit.tag == L"dark")  cfg.theme = AppThemeMode::Dark;
                else                          cfg.theme = AppThemeMode::System;
                config_.Save();
                m.openDropdown = 0;
                ApplyThemeFromConfig();
                return true;
            }
            if (hit.index == 2) {
                cfg.language = hit.tag;
                config_.Save();
                LocalizationService::Instance().ApplyLanguage(cfg.language);
                m.languages = LocalizationService::Instance().DiscoverAvailableLanguages();
                m.openDropdown = 0;
                Invalidate();
                return true;
            }
            if (hit.index == 3) {
                cfg.startupGroup = hit.tag;
                config_.Save();
                m.openDropdown = 0;
                Invalidate();
                return true;
            }
        }
        int prevOpen = m.openDropdown;
        m.openDropdown = 0;
        m.dropdownScroll = 0;
        if (hit.kind == HitKind::SettingsThemeDropdown && prevOpen != 1) m.openDropdown = 1;
        else if (hit.kind == HitKind::SettingsLangDropdown && prevOpen != 2) m.openDropdown = 2;
        else if (hit.kind == HitKind::SettingsStartupGroupDropdown && prevOpen != 3) m.openDropdown = 3;
        Invalidate();
        return true;
    }

    switch (hit.kind) {
        case HitKind::ModalCloseX:
        case HitKind::SettingsClose:
        case HitKind::ConfirmCancel:
        case HitKind::GroupCancel:
        case HitKind::ToolCancel:
            PopTopModal();
            return true;

        case HitKind::ConfirmOk: {
            auto cb = m.onConfirm;
            PopTopModal();
            if (cb) cb();
            return true;
        }

        case HitKind::ConfirmExtra: {
            auto cb = m.onExtra;
            if (cb) cb();
            return true;
        }

        // ----- Settings 交互 -----
        case HitKind::SettingsThemeDropdown:
            m.openDropdown = (m.openDropdown == 1) ? 0 : 1;
            m.dropdownScroll = 0;
            Invalidate();
            return true;

        case HitKind::SettingsLangDropdown:
            m.languages = LocalizationService::Instance().DiscoverAvailableLanguages();
            m.openDropdown = (m.openDropdown == 2) ? 0 : 2;
            m.dropdownScroll = 0;
            Invalidate();
            return true;

        case HitKind::SettingsStartupGroupDropdown:
            m.openDropdown = (m.openDropdown == 3) ? 0 : 3;
            m.dropdownScroll = 0;
            Invalidate();
            return true;

        case HitKind::SettingsLangRefresh:
            LocalizationService::Instance().EnsureBuiltinFiles();
            m.languages = LocalizationService::Instance().DiscoverAvailableLanguages();
            LocalizationService::Instance().ApplyLanguage(cfg.language);
            Invalidate();
            return true;

        case HitKind::SettingsScaleAuto:
            m.pendingAutoScale = true;
            cfg.autoScale = true;
            config_.Save();
            ApplyWindowScale(false);
            return true;

        case HitKind::SettingsScaleCustom:
            m.pendingAutoScale = false;
            Invalidate();
            return true;

        case HitKind::SettingsScaleDec: {
            m.pendingAutoScale = false;
            double next = std::round((m.pendingCustomScale - 0.05) * 20.0) / 20.0;
            m.pendingCustomScale = std::clamp(next, DisplayScale::kMinScale, DisplayScale::kMaxScale);
            Invalidate();
            return true;
        }

        case HitKind::SettingsScaleInc: {
            m.pendingAutoScale = false;
            double next = std::round((m.pendingCustomScale + 0.05) * 20.0) / 20.0;
            m.pendingCustomScale = std::clamp(next, DisplayScale::kMinScale, DisplayScale::kMaxScale);
            Invalidate();
            return true;
        }

        case HitKind::SettingsScalePreset:
            m.pendingAutoScale = false;
            m.pendingCustomScale = std::clamp(hit.index / 100.0, DisplayScale::kMinScale, DisplayScale::kMaxScale);
            Invalidate();
            return true;

        case HitKind::SettingsScaleApply:
            cfg.autoScale = false;
            cfg.customScale = std::clamp(m.pendingCustomScale, DisplayScale::kMinScale, DisplayScale::kMaxScale);
            config_.Save();
            ApplyWindowScale(false);
            return true;

        case HitKind::SettingsShowUiTooltips:
            cfg.showUiTooltips = !cfg.showUiTooltips;
            config_.Save();
            // 立即刷新悬停气泡：勾选瞬间即可预览提示效果，取消勾选立刻隐藏
            hoverTooltip_ = cfg.showUiTooltips ? loc.Get("settings.ui_tooltips_sample") : L"";
            Invalidate();
            return true;

        case HitKind::SettingsCtxOpenLocation:
            cfg.enableContextMenuOpenLocation = !cfg.enableContextMenuOpenLocation;
            config_.Save();
            Invalidate();
            return true;

        case HitKind::SettingsCtxCopyPath:
            cfg.enableContextMenuCopyPath = !cfg.enableContextMenuCopyPath;
            config_.Save();
            Invalidate();
            return true;

        case HitKind::SettingsDecMaxGroups:
            cfg.maxVisibleGroupsWithoutScroll = std::clamp(cfg.maxVisibleGroupsWithoutScroll - 1, 3, 20);
            config_.Save();
            Invalidate();
            return true;

        case HitKind::SettingsIncMaxGroups:
            cfg.maxVisibleGroupsWithoutScroll = std::clamp(cfg.maxVisibleGroupsWithoutScroll + 1, 3, 20);
            config_.Save();
            Invalidate();
            return true;

        case HitKind::SettingsDecGridCols:
            cfg.gridColumns = std::clamp(cfg.gridColumns - 1, 2, 10);
            config_.Save();
            Invalidate();
            return true;

        case HitKind::SettingsIncGridCols:
            cfg.gridColumns = std::clamp(cfg.gridColumns + 1, 2, 10);
            config_.Save();
            Invalidate();
            return true;

        case HitKind::SettingsDecGridRows:
            cfg.gridRows = std::clamp(cfg.gridRows - 1, 1, 8);
            config_.Save();
            Invalidate();
            return true;

        case HitKind::SettingsIncGridRows:
            cfg.gridRows = std::clamp(cfg.gridRows + 1, 1, 8);
            config_.Save();
            Invalidate();
            return true;

        case HitKind::SettingsCleanIcons:
            ExecuteCleanUnusedIcons();
            return true;

        case HitKind::SettingsBuildSfx:
            OpenSfxBuilderModal();
            return true;

        // ----- GroupEdit 交互 -----
        case HitKind::GroupSave: {
            ReadModalEditValuesIntoTop();
            std::wstring name = str::Trim(m.initialText);
            // 分组名至多单行，移除意外粘贴的换行符
            name = str::ReplaceAll(name, L"\n", L" ");
            if (name.empty()) {
                m.errorText = loc.Get("dialog.group.name_required");
                Invalidate();
                return true;
            }
            if (m.isEdit) {
                for (auto& g : cfg.groups) {
                    if (g.id == m.editingGroupId) {
                        g.name = name;
                        break;
                    }
                }
            } else {
                ToolGroup ng{};
                ng.id = str::GenerateGuidHex();
                ng.name = name;
                selectedGroupId_ = ng.id;
                cfg.lastSelectedGroupId = ng.id;
                cfg.groups.push_back(std::move(ng));
            }
            config_.Save();
            PopTopModal();
            return true;
        }

        // ----- ToolEdit 交互 -----
        case HitKind::ToolPickFile: {
            std::vector<COMDLG_FILTERSPEC> filters = { { L"All Files (*.*)", L"*.*" } };
            std::wstring chosen = DisplayScale::PickOpenFile(hwnd_, loc.Get("dialog.tool.pick_file"),
                AppPaths::Instance().BaseDirectory().wstring(), filters);
            if (!chosen.empty()) {
                m.toolTarget = chosen;
                auto vr = PathGuard::ValidateAndNormalize(chosen, true);
                if (vr.isValid) {
                    m.toolTarget = vr.normalizedStorageTarget;
                    if (str::Trim(m.toolName).empty()) {
                        m.toolName = std::filesystem::path(chosen).stem().wstring();
                        if (hEdit1_) {
                            suppressEditNotify_ = true;
                            SetWindowTextW(hEdit1_, m.toolName.c_str());
                            suppressEditNotify_ = false;
                        }
                    }
                }
                if (hEdit2_) {
                    suppressEditNotify_ = true;
                    SetWindowTextW(hEdit2_, m.toolTarget.c_str());
                    suppressEditNotify_ = false;
                }
                m.errorText.clear();
                Invalidate();
            }
            return true;
        }

        case HitKind::ToolPickFolder: {
            std::wstring chosen = DisplayScale::PickFolder(hwnd_, loc.Get("dialog.tool.pick_folder"),
                AppPaths::Instance().BaseDirectory().wstring());
            if (!chosen.empty()) {
                m.toolTarget = chosen;
                auto vr = PathGuard::ValidateAndNormalize(chosen, true);
                if (vr.isValid) {
                    m.toolTarget = vr.normalizedStorageTarget;
                    if (str::Trim(m.toolName).empty()) {
                        m.toolName = std::filesystem::path(chosen).filename().wstring();
                        if (hEdit1_) {
                            suppressEditNotify_ = true;
                            SetWindowTextW(hEdit1_, m.toolName.c_str());
                            suppressEditNotify_ = false;
                        }
                    }
                }
                if (hEdit2_) {
                    suppressEditNotify_ = true;
                    SetWindowTextW(hEdit2_, m.toolTarget.c_str());
                    suppressEditNotify_ = false;
                }
                m.errorText.clear();
                Invalidate();
            }
            return true;
        }

        case HitKind::ToolChkRunAsAdmin:
            m.toolRunAsAdmin = !m.toolRunAsAdmin;
            Invalidate();
            return true;

        case HitKind::ToolIconTarget:
            m.useCustomIcon = false;
            m.errorText.clear();
            Invalidate();
            return true;

        case HitKind::ToolIconCustom:
            m.useCustomIcon = true;
            m.errorText.clear();
            Invalidate();
            return true;

        case HitKind::ToolPickCustomIcon: {
            if (!m.useCustomIcon) return true;
            std::vector<COMDLG_FILTERSPEC> filters = {
                { L"Supported Icons (*.png;*.jpg;*.jpeg;*.webp;*.ico)", L"*.png;*.jpg;*.jpeg;*.webp;*.ico" }
            };
            std::wstring chosen = DisplayScale::PickOpenFile(hwnd_, loc.Get("dialog.tool.pick_icon"),
                AppPaths::Instance().CustomIconDirectory().wstring(), filters);
            if (!chosen.empty()) {
                m.pendingIconPath = chosen;
                m.pendingIconNeedsImport = true;
                m.errorText.clear();
                icons_.ClearD2DCache();
                Invalidate();
            }
            return true;
        }

        case HitKind::ToolSave: {
            ReadModalEditValuesIntoTop();
            std::wstring name = str::Trim(m.toolName);
            if (name.empty()) {
                m.errorText = loc.Get("dialog.tool.err_name_empty");
                Invalidate();
                return true;
            }

            auto vr = PathGuard::ValidateAndNormalize(m.toolTarget, true);
            if (!vr.isValid) {
                if (vr.errorKey == "dialog.tool.err_outside_dir") {
                    m.errorText = loc.Format(vr.errorKey, { AppPaths::Instance().BaseDirectory().wstring() });
                } else {
                    m.errorText = loc.Get(vr.errorKey);
                }
                Invalidate();
                return true;
            }

            std::wstring finalIconPath;
            if (m.useCustomIcon) {
                if (str::Trim(m.pendingIconPath).empty()) {
                    m.errorText = loc.Get("dialog.tool.err_custom_icon_empty");
                    Invalidate();
                    return true;
                }
                if (m.pendingIconNeedsImport) {
                    std::wstring impErr;
                    auto [ok, relIcon] = icons_.ImportCustomIconToDataDir(m.pendingIconPath, impErr);
                    if (!ok) {
                        m.errorText = loc.Format("dialog.tool.err_icon_copy", { impErr });
                        Invalidate();
                        return true;
                    }
                    finalIconPath = relIcon;
                } else {
                    finalIconPath = m.pendingIconPath;
                }
            }

            if (auto* g = FindSelectedGroup()) {
                bool saveAdmin = (vr.targetType == ToolTargetType::File) ? m.toolRunAsAdmin : false;
                if (m.isEdit) {
                    for (auto& t : g->tools) {
                        if (t.id == m.editingToolId) {
                            t.name = name;
                            t.target = vr.normalizedStorageTarget;
                            t.useCustomIcon = m.useCustomIcon;
                            t.customIconPath = finalIconPath;
                            t.runAsAdmin = saveAdmin;
                            break;
                        }
                    }
                } else {
                    ToolShortcut nt{};
                    nt.id = str::GenerateGuidHex();
                    nt.name = name;
                    nt.target = vr.normalizedStorageTarget;
                    nt.useCustomIcon = m.useCustomIcon;
                    nt.customIconPath = finalIconPath;
                    nt.runAsAdmin = saveAdmin;
                    g->tools.push_back(std::move(nt));
                }
                config_.Save();
                icons_.ClearD2DCache();
            }
            PopTopModal();
            return true;
        }

        // ----- SfxBuilder 交互 -----
        case HitKind::SfxBrowseOutput: {
            std::wstring initDir = DisplayScale::GetWindowsDownloadsFolder();
            std::filesystem::path cur(m.sfxOutputPath);
            if (cur.has_parent_path() && std::filesystem::exists(cur.parent_path())) {
                initDir = cur.parent_path().wstring();
            }
            std::wstring defName = cur.has_filename() ? cur.filename().wstring()
                : (std::wstring(AppVersion::kAppNameW) + L"_v" + AppVersion::kCurrentW + L"_PortableSetup.exe");
            std::wstring chosen = DisplayScale::PickSaveExe(hwnd_, loc.Get("sfx.title"), initDir, defName);
            if (!chosen.empty()) {
                m.sfxOutputPath = chosen;
                if (hEdit1_) {
                    suppressEditNotify_ = true;
                    SetWindowTextW(hEdit1_, chosen.c_str());
                    suppressEditNotify_ = false;
                }
                m.errorText.clear();
                Invalidate();
            }
            return true;
        }

        case HitKind::SfxBrowseExtract: {
            std::wstring chosen = DisplayScale::PickFolder(hwnd_, loc.Get("sfx.default_extract_label"), m.sfxExtractPath);
            if (!chosen.empty()) {
                m.sfxExtractPath = chosen;
                if (hEdit2_) {
                    suppressEditNotify_ = true;
                    SetWindowTextW(hEdit2_, chosen.c_str());
                    suppressEditNotify_ = false;
                }
                m.errorText.clear();
                Invalidate();
            }
            return true;
        }

        case HitKind::SfxChkDesktop:
            m.sfxDesktop = !m.sfxDesktop;
            Invalidate();
            return true;

        case HitKind::SfxChkStartMenu:
            m.sfxStartMenu = !m.sfxStartMenu;
            Invalidate();
            return true;

        case HitKind::SfxCancel:
            if (m.sfxBuilding) {
                sfxCancel_.store(true);
            } else {
                PopTopModal();
            }
            return true;

        case HitKind::SfxBuild:
            StartSfxBuild(m);
            return true;

        default:
            return false;
    }
}

void MainWindow::StartSfxBuild(ModalState& m) {
    if (m.sfxBuilding) return;
    ReadModalEditValuesIntoTop();

    const auto& loc = LocalizationService::Instance();
    std::wstring outPath = str::Trim(m.sfxOutputPath);
    std::wstring extPath = str::Trim(m.sfxExtractPath);

    if (outPath.empty()) {
        m.errorText = loc.Get("sfx.err_output_empty");
        Invalidate();
        return;
    }
    if (!str::EndsWithIgnoreCase(outPath, L".exe")) {
        outPath += L".exe";
        m.sfxOutputPath = outPath;
    }
    if (extPath.empty()) {
        m.errorText = loc.Get("sfx.err_extract_empty");
        Invalidate();
        return;
    }

    // 同步保存默认释放参数到 data\config.json，确保打包进去的配置也记住最新设定
    auto& defaults = config_.Current().installerDefaults;
    defaults.defaultExtractPath = extPath;
    defaults.createDesktopShortcutByDefault = m.sfxDesktop;
    defaults.createStartMenuShortcutByDefault = m.sfxStartMenu;
    config_.Save();

    if (sfxWorker_.joinable()) sfxWorker_.join();
    sfxCancel_.store(false);

    m.errorText.clear();
    m.sfxBuilding = true;
    m.sfxProcessed = 0;
    m.sfxTotal = 0;
    m.sfxBytes = 0;
    m.sfxCurrentFile.clear();
    SyncModalEditControls();
    Invalidate();

    PortablePackager::BuildOptions opts{};
    opts.outputExePath = outPath;
    opts.defaultExtractPath = extPath;
    opts.createDesktopShortcutByDefault = m.sfxDesktop;
    opts.createStartMenuShortcutByDefault = m.sfxStartMenu;

    HWND targetHwnd = hwnd_;
    HINSTANCE hInst = hInst_;
    sfxWorker_ = std::thread([this, targetHwnd, hInst, opts]() {
        auto result = PortablePackager::BuildSync(
            hInst,
            IDR_SETUP_WIZARD_EXE,
            IDI_APP_ICON,
            opts,
            [this, targetHwnd](const zip::ZipProgress& prog) {
                {
                    std::lock_guard<std::mutex> lock(sfxMtx_);
                    sfxLatestProg_ = prog;
                }
                if (targetHwnd && IsWindow(targetHwnd)) {
                    PostMessageW(targetHwnd, WM_APP_SFX_PROGRESS, 0, 0);
                }
            },
            &sfxCancel_);

        {
            std::lock_guard<std::mutex> lock(sfxMtx_);
            sfxPendingResult_ = std::make_unique<PortablePackager::BuildResult>(std::move(result));
        }
        if (targetHwnd && IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_APP_SFX_DONE, 0, 0);
        }
    });
}

} // namespace pbox
