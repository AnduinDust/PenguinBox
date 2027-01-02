/**
 * MainWindow.cpp - PenguinBox 主窗体核心实现（纯原生 Win32 + Direct2D/DirectWrite）。
 *
 * 负责：
 * - 固定 25:16 比例窗体创建与自动/自定义 DPI 缩放（仅包含最小化与关闭按钮，禁止最大化与拉伸）；
 * - 顶部自定义标题栏（512px 高清企鹅 Logo、编辑模式、设置、最小化、关闭）；
 * - 左侧分组栏（置顶不可删除的“硬件信息”分组 + 用户分组、动态容量缩放、超长变 #####、编辑模式拖拽排序）；
 * - 右侧内容区（异步本机物理硬件信息卡片双列瀑布流 + 工具快捷方式动态网格、双击打开、拖拽排序）；
 * - 主窗体消息分发、单实例唤醒置顶、系统主题实时同步与剪贴板/提示条。
 */

#include "MainWindow.h"
#include "resource.h"
#include "common/AppVersion.h"
#include "common/StringUtil.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <sstream>

namespace pbox {

namespace {

constexpr const wchar_t* kMainWndClass = L"PenguinBox_MainWindow_v1";
constexpr float kTitleBarH = 50.0f;
constexpr float kSidebarW  = 226.0f;
constexpr float kFooterH   = 38.0f;

inline bool PtInRectF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

inline D2D1_RECT_F RectF(float x, float y, float w, float h) {
    return D2D1::RectF(x, y, x + w, y + h);
}

} // namespace

MainWindow::MainWindow(HINSTANCE hInst, ConfigService& configService)
    : hInst_(hInst), config_(configService) {
    pal_ = MakeThemePalette(ResolveEffectiveDark(config_.Current().theme));
}

MainWindow::~MainWindow() {
    sfxCancel_.store(true);
    if (sfxWorker_.joinable()) sfxWorker_.join();
    if (hwWorker_.joinable()) hwWorker_.join();
    DestroyModalEditControls();
    if (hEditFont_) { DeleteObject(hEditFont_); hEditFont_ = nullptr; }
    if (hEditBgBrush_) { DeleteObject(hEditBgBrush_); hEditBgBrush_ = nullptr; }
    icons_.ClearD2DCache();
    canvas_.DiscardDeviceResources();
}

bool MainWindow::CreateAndShow(int nCmdShow) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style         = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &MainWindow::StaticWndProc;
    wc.hInstance     = hInst_;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon         = static_cast<HICON>(LoadImageW(hInst_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));
    wc.hIconSm       = static_cast<HICON>(LoadImageW(hInst_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    wc.hbrBackground = nullptr; // 由 Direct2D 完全接管绘制，避免闪烁
    wc.lpszClassName = kMainWndClass;
    RegisterClassExW(&wc);

    // 根据主显示器工作区和系统 DPI 计算初始精确物理尺寸（固定 25:16 比例）
    DisplayScale::MonitorMetrics metrics{};
    logicalScale_   = DisplayScale::ResolveLogicalScale(nullptr, config_.Current().autoScale, config_.Current().customScale, metrics);
    systemDpiScale_ = metrics.systemDpiScale;
    currentDpi_     = metrics.dpi;
    totalScale_     = logicalScale_ * systemDpiScale_;

    int pxW = std::max(320, static_cast<int>(std::round(DisplayScale::kBaseWidth * totalScale_)));
    int pxH = std::max(205, static_cast<int>(std::round(DisplayScale::kBaseHeight * totalScale_)));
    int posX = metrics.workPxLeft + (metrics.workPxWidth - pxW) / 2;
    int posY = metrics.workPxTop + (metrics.workPxHeight - pxH) / 2;

    // 关键样式：WS_POPUP + WS_MINIMIZEBOX + WS_SYSMENU + WS_CLIPCHILDREN
    // 严格不包含 WS_MAXIMIZEBOX 和 WS_THICKFRAME，杜绝最大化与任意拖拽拉伸变形
    DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
    hwnd_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        kMainWndClass,
        AppVersion::kAppNameW,
        style,
        posX, posY, pxW, pxH,
        nullptr, nullptr, hInst_, this);

    if (!hwnd_) return false;

    ApplyThemeFromConfig();
    ApplyWindowScale(true);

    // 根据设置（指定默认分组或恢复上次最后打开的分组）确定启动初始选中分组
    selectedGroupId_ = ResolveStartupGroupId();
    config_.Current().lastSelectedGroupId = selectedGroupId_;

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);

    // 后台异步预采集本机物理硬件快照，切换至“硬件信息”分组时可瞬间展示
    StartHardwareScanAsync();
    return true;
}

LRESULT CALLBACK MainWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->WndProc(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void MainWindow::ApplyWindowScale(bool centerInMonitor) {
    if (!hwnd_) return;
    DisplayScale::MonitorMetrics m{};
    logicalScale_   = DisplayScale::ResolveLogicalScale(hwnd_, config_.Current().autoScale, config_.Current().customScale, m);
    systemDpiScale_ = m.systemDpiScale;
    currentDpi_     = m.dpi;
    totalScale_     = logicalScale_ * systemDpiScale_;

    int pxW = std::max(320, static_cast<int>(std::round(DisplayScale::kBaseWidth * totalScale_)));
    int pxH = std::max(205, static_cast<int>(std::round(DisplayScale::kBaseHeight * totalScale_)));

    RECT rc{};
    GetWindowRect(hwnd_, &rc);
    int x = rc.left;
    int y = rc.top;
    if (centerInMonitor) {
        x = m.workPxLeft + (m.workPxWidth - pxW) / 2;
        y = m.workPxTop + (m.workPxHeight - pxH) / 2;
    } else {
        // 缩放后保持窗口中心基本稳定，并限制标题栏不跑出屏幕可视区
        int cx = (rc.left + rc.right) / 2;
        int cy = (rc.top + rc.bottom) / 2;
        x = cx - pxW / 2;
        y = cy - pxH / 2;
        x = std::clamp(x, m.workPxLeft - pxW + 120, m.workPxLeft + m.workPxWidth - 120);
        y = std::clamp(y, m.workPxTop, m.workPxTop + m.workPxHeight - 60);
    }

    SetWindowPos(hwnd_, nullptr, x, y, pxW, pxH, SWP_NOZORDER | SWP_NOACTIVATE);
    canvas_.Resize(static_cast<UINT>(pxW), static_cast<UINT>(pxH));
    RefreshEditControlTheme();
    SyncModalEditControls();
    Invalidate();
}

void MainWindow::ApplyThemeFromConfig() {
    bool dark = ResolveEffectiveDark(config_.Current().theme);
    pal_ = MakeThemePalette(dark);
    ApplyWindowDwmAttributes(hwnd_, dark);
    RefreshEditControlTheme();
    Invalidate();
}

void MainWindow::RefreshEditControlTheme() {
    if (hEditBgBrush_) {
        DeleteObject(hEditBgBrush_);
        hEditBgBrush_ = nullptr;
    }
    hEditBgBrush_ = CreateSolidBrush(pal_.inputBgRgb);

    if (hEditFont_) {
        DeleteObject(hEditFont_);
        hEditFont_ = nullptr;
    }
    int fontPx = -std::max(11, static_cast<int>(std::round(13.0 * totalScale_)));
    hEditFont_ = CreateFontW(
        fontPx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");

    for (HWND h : { hEdit1_, hEdit2_, hEdit3_ }) {
        if (h && IsWindow(h)) {
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(hEditFont_), TRUE);
            InvalidateRect(h, nullptr, TRUE);
        }
    }
}

void MainWindow::Invalidate() {
    if (hwnd_ && IsWindow(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::RegisterHit(const D2D1_RECT_F& rc, HitKind kind, int index, const std::wstring& tag) {
    hits_.push_back(HitRegion{ rc, kind, index, tag });
}

const HitRegion* MainWindow::HitTest(float lx, float ly) const {
    // 逆序命中：后绘制的上层元素（弹窗、悬浮下拉菜单、小操作按钮）优先命中
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (PtInRectF(it->rect, lx, ly)) {
            return &(*it);
        }
    }
    return nullptr;
}

D2D1_POINT_2F MainWindow::ClientToLogical(int px, int py) const {
    double s = std::max(0.1, totalScale_);
    return D2D1::Point2F(static_cast<float>(px / s), static_cast<float>(py / s));
}

LRESULT MainWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            Render();
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_SIZE: {
            if (wp != SIZE_MINIMIZED) {
                UINT w = LOWORD(lp);
                UINT h = HIWORD(lp);
                if (w > 0 && h > 0) {
                    canvas_.Resize(w, h);
                    Invalidate();
                }
            }
            return 0;
        }

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            int pxW = std::max(320, static_cast<int>(std::round(DisplayScale::kBaseWidth * totalScale_)));
            int pxH = std::max(205, static_cast<int>(std::round(DisplayScale::kBaseHeight * totalScale_)));
            mmi->ptMinTrackSize.x = pxW;
            mmi->ptMinTrackSize.y = pxH;
            mmi->ptMaxTrackSize.x = pxW;
            mmi->ptMaxTrackSize.y = pxH;
            return 0;
        }

        case WM_SYSCOMMAND: {
            UINT cmd = static_cast<UINT>(wp & 0xFFF0);
            // 严禁最大化与拉伸窗口，保障固定 25:16 比例与无最大化按钮约束
            if (cmd == SC_MAXIMIZE || cmd == SC_SIZE) {
                return 0;
            }
            // 有窗内模态弹窗打开时屏蔽系统关闭与最小化快捷键，仅允许拖动窗体
            if (!modals_.empty() && (cmd == SC_CLOSE || cmd == SC_MINIMIZE)) {
                return 0;
            }
            break;
        }

        case WM_DPICHANGED: {
            ApplyWindowScale(false);
            return 0;
        }

        case WM_EXITSIZEMOVE: {
            // 拖动到不同分辨率/DPI 的显示器时，若启用了自动缩放则平滑适配
            if (config_.Current().autoScale) {
                auto m = DisplayScale::GetMonitorMetrics(hwnd_);
                double newLog = DisplayScale::CalculateAutoLogicalScale(m);
                if (std::abs(newLog - logicalScale_) > 0.005 || m.dpi != currentDpi_) {
                    ApplyWindowScale(false);
                }
            }
            return 0;
        }

        case WM_SETTINGCHANGE: {
            // 系统浅色/深色主题切换时实时响应
            if (lp && _wcsicmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
                if (config_.Current().theme == AppThemeMode::System) {
                    ApplyThemeFromConfig();
                }
            }
            return 0;
        }

        case WM_APP_ACTIVATE_EXISTING: {
            // 单实例保护：重复启动时唤醒已有窗口置顶
            SingleInstanceGuard::BringWindowToFront(hwnd_);
            return 0;
        }

        case WM_APP_HARDWARE_READY: {
            std::unique_ptr<HardwareSnapshot> snap;
            {
                std::lock_guard<std::mutex> lock(hwMtx_);
                snap = std::move(hwPending_);
            }
            if (snap) {
                hwSnapshot_ = std::move(*snap);
                hwLoadedOnce_ = true;
            }
            hwLoading_ = false;
            Invalidate();
            return 0;
        }

        case WM_APP_SFX_PROGRESS: {
            zip::ZipProgress prog{};
            {
                std::lock_guard<std::mutex> lock(sfxMtx_);
                prog = sfxLatestProg_;
            }
            for (auto& m : modals_) {
                if (m.kind == ModalKind::SfxBuilder && m.sfxBuilding) {
                    m.sfxProcessed = prog.processedFiles;
                    m.sfxTotal = prog.totalFiles;
                    m.sfxBytes = prog.currentBytes;
                    m.sfxCurrentFile = prog.currentFile;
                }
            }
            Invalidate();
            return 0;
        }

        case WM_APP_SFX_DONE: {
            std::unique_ptr<PortablePackager::BuildResult> res;
            {
                std::lock_guard<std::mutex> lock(sfxMtx_);
                res = std::move(sfxPendingResult_);
            }
            if (sfxWorker_.joinable()) sfxWorker_.join();

            for (auto& m : modals_) {
                if (m.kind == ModalKind::SfxBuilder) {
                    m.sfxBuilding = false;
                }
            }
            SyncModalEditControls();

            if (res) {
                const auto& loc = LocalizationService::Instance();
                if (res->cancelled) {
                    ShowNotice(loc.Get("common.warning"), loc.Get("sfx.cancelled"), DialogTone::Warning);
                } else if (res->exceededFourGb) {
                    ShowNotice(loc.Get("common.error"), loc.Get("sfx.err_exceeds_4gb"), DialogTone::Danger);
                } else if (res->wizardMissing) {
                    ShowNotice(loc.Get("common.error"), loc.Get("sfx.err_stub_missing"), DialogTone::Danger);
                } else if (!res->success) {
                    ShowNotice(loc.Get("common.error"), loc.Format("sfx.err_general", { res->errorMessage }), DialogTone::Danger);
                } else {
                    std::wstring outPath = res->outputPath;
                    std::wstring msgText = loc.Format("sfx.success", { outPath, str::FormatBytes(res->finalSizeBytes) });
                    ShowNotice(
                        loc.Get("common.success"),
                        msgText,
                        DialogTone::Success,
                        loc.Get("sfx.open_output_folder"),
                        [outPath]() {
                            std::wstring args = L"/select,\"" + outPath + L"\"";
                            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
                        });
                }
            }
            Invalidate();
            return 0;
        }

        case WM_TIMER: {
            if (wp == kTimerCopiedHint) {
                KillTimer(hwnd_, kTimerCopiedHint);
                hwCopiedHint_ = false;
                Invalidate();
            } else if (wp == kTimerToast) {
                KillTimer(hwnd_, kTimerToast);
                toastText_.clear();
                Invalidate();
            }
            return 0;
        }

        case WM_ACTIVATE: {
            if (LOWORD(wp) == WA_INACTIVE && ctxMenu_.open) {
                ctxMenu_.open = false;
                Invalidate();
            }
            break;
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, pal_.textPrimaryRgb);
            SetBkColor(hdc, pal_.inputBgRgb);
            return reinterpret_cast<LRESULT>(hEditBgBrush_);
        }

        case WM_COMMAND: {
            int ctrlId = LOWORD(wp);
            int code   = HIWORD(wp);
            if (code == EN_CHANGE && !suppressEditNotify_) {
                HandleModalEditChanged(ctrlId);
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!mouseTracking_) {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd_, 0 };
                TrackMouseEvent(&tme);
                mouseTracking_ = true;
            }
            mousePos_ = ClientToLogical(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));

            // 1. 编辑模式分组/工具拖拽排序
            if (modals_.empty() && dragCandidate_) {
                float dx = mousePos_.x - dragStart_.x;
                float dy = mousePos_.y - dragStart_.y;
                if (!isDragging_ && (dx * dx + dy * dy) >= 36.0f) {
                    isDragging_ = true;
                }
                if (isDragging_) {
                    dragDropTargetId_.clear();
                    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
                        if (!PtInRectF(it->rect, mousePos_.x, mousePos_.y)) continue;
                        if (dragIsGroup_ && it->kind == HitKind::GroupCard && it->tag != kHardwareGroupId) {
                            dragDropTargetId_ = it->tag;
                            break;
                        }
                        if (!dragIsGroup_ && it->kind == HitKind::ToolTile) {
                            dragDropTargetId_ = it->tag;
                            break;
                        }
                    }
                    Invalidate();
                    return 0;
                }
            }

            // 3. 常规悬停状态与提示文本更新
            const HitRegion* hit = HitTest(mousePos_.x, mousePos_.y);
            HitKind newKind = hit ? hit->kind : HitKind::None;
            int newIdx = hit ? hit->index : -1;
            std::wstring newTag = hit ? hit->tag : L"";

            std::wstring newTip = ResolveHoverTooltip(hit);

            if (newKind != hoverKind_ || newIdx != hoverIndex_ || newTag != hoverTag_ || newTip != hoverTooltip_) {
                hoverKind_ = newKind;
                hoverIndex_ = newIdx;
                hoverTag_ = newTag;
                hoverTooltip_ = newTip;
                Invalidate();
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            mouseTracking_ = false;
            mousePos_ = { -100.0f, -100.0f };
            hoverKind_ = HitKind::None;
            hoverIndex_ = -1;
            hoverTag_.clear();
            hoverTooltip_.clear();
            Invalidate();
            return 0;
        }

        case WM_LBUTTONDOWN: {
            SetFocus(hwnd_);
            mousePos_ = ClientToLogical(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            const HitRegion* hit = HitTest(mousePos_.x, mousePos_.y);

            // 若右键菜单正在展开：点击菜单项则执行操作，点击菜单外部则收起菜单（不穿透误触发背景按钮）
            if (ctxMenu_.open) {
                if (hit && hit->kind == HitKind::ContextMenuOpenLocation) {
                    std::wstring tid = ctxMenu_.toolId;
                    bool canOpen = ctxMenu_.canOpenLocation;
                    ctxMenu_.open = false;
                    Invalidate();
                    if (canOpen) {
                        if (const auto* t = FindToolInSelectedGroup(tid)) {
                            OpenToolLocation(*t);
                        }
                    }
                    return 0;
                }
                if (hit && hit->kind == HitKind::ContextMenuCopyPath) {
                    std::wstring tid = ctxMenu_.toolId;
                    ctxMenu_.open = false;
                    Invalidate();
                    if (const auto* t = FindToolInSelectedGroup(tid)) {
                        CopyToolPath(*t);
                    }
                    return 0;
                }
                if (hit && hit->kind == HitKind::ContextMenuPanel) {
                    return 0;
                }
                ctxMenu_.open = false;
                Invalidate();
                return 0;
            }

            if (!hit) return 0;

            // 当存在窗内模态弹窗时：背景所有区域（含标题栏按钮）完全锁定不可操作，仅允许拖动窗体！
            if (!modals_.empty()) {
                if (hit->kind == HitKind::ModalScrim) {
                    ReleaseCapture();
                    SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                    return 0;
                }
                HandleModalClick(*hit, mousePos_.x, mousePos_.y);
                return 0;
            }

            switch (hit->kind) {
                case HitKind::TitleDrag:
                    ReleaseCapture();
                    SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                    break;

                case HitKind::BtnMinimize:
                    ShowWindow(hwnd_, SW_MINIMIZE);
                    break;

                case HitKind::BtnClose:
                    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                    break;

                case HitKind::BtnEditMode:
                    editMode_ = !editMode_;
                    dragCandidate_ = false;
                    isDragging_ = false;
                    Invalidate();
                    break;

                case HitKind::BtnSettings:
                    OpenSettingsModal();
                    break;

                case HitKind::BtnAddGroup:
                    OpenGroupEditModal(false, L"");
                    break;

                case HitKind::BtnRenameGroup:
                    OpenGroupEditModal(true, hit->tag);
                    break;

                case HitKind::BtnDeleteGroup: {
                    const auto& groups = config_.Current().groups;
                    for (const auto& g : groups) {
                        if (g.id == hit->tag) {
                            const auto& loc = LocalizationService::Instance();
                            std::wstring gid = g.id;
                            std::wstring msgText = loc.Format("dialog.group.delete_message",
                                { g.name, std::to_wstring(g.tools.size()) });
                            // 删除整个分组时必须要求用户额外确认，防止误删
                            ShowConfirm(
                                loc.Get("dialog.group.delete_title"),
                                msgText,
                                DialogTone::Danger,
                                loc.Get("common.delete"),
                                [this, gid]() {
                                    auto& gs = config_.Current().groups;
                                    gs.erase(std::remove_if(gs.begin(), gs.end(),
                                        [&](const ToolGroup& item) { return item.id == gid; }), gs.end());
                                    if (selectedGroupId_ == gid) {
                                        selectedGroupId_ = kHardwareGroupId;
                                    }
                                    if (config_.Current().startupGroup == gid) {
                                        config_.Current().startupGroup = kHardwareGroupId;
                                    }
                                    if (config_.Current().lastSelectedGroupId == gid) {
                                        config_.Current().lastSelectedGroupId = selectedGroupId_;
                                    }
                                    config_.Save();
                                    Invalidate();
                                });
                            break;
                        }
                    }
                    break;
                }

                case HitKind::GroupCard: {
                    if (selectedGroupId_ != hit->tag) {
                        selectedGroupId_ = hit->tag;
                        selectedToolId_.clear();
                        toolsScrollY_ = 0.0f;
                        config_.Current().lastSelectedGroupId = selectedGroupId_;
                        config_.Save();
                    }
                    // 编辑模式下，用户自定义分组支持按住拖拽排序（“硬件信息”固定置顶不可拖）
                    if (editMode_ && hit->tag != kHardwareGroupId) {
                        dragCandidate_ = true;
                        isDragging_ = false;
                        dragIsGroup_ = true;
                        dragStart_ = mousePos_;
                        dragSourceId_ = hit->tag;
                        dragDropTargetId_.clear();
                        if (hit->index >= 0 && hit->index < static_cast<int>(config_.Current().groups.size())) {
                            dragLabel_ = config_.Current().groups[hit->index].name;
                        }
                        SetCapture(hwnd_);
                    }
                    Invalidate();
                    break;
                }

                case HitKind::BtnHwRefresh:
                    if (!hwLoading_) StartHardwareScanAsync();
                    break;

                case HitKind::BtnHwCopy:
                    CopyHardwareSummary();
                    break;

                case HitKind::BtnAddTool:
                    if (FindSelectedGroup()) OpenToolEditModal(L"");
                    break;

                case HitKind::BtnEditTool:
                    if (FindSelectedGroup()) OpenToolEditModal(hit->tag);
                    break;

                case HitKind::BtnDeleteTool: {
                    if (auto* g = FindSelectedGroup()) {
                        for (const auto& t : g->tools) {
                            if (t.id == hit->tag) {
                                const auto& loc = LocalizationService::Instance();
                                std::wstring gid = g->id;
                                std::wstring tid = t.id;
                                std::wstring tName = str::ReplaceAll(t.name, L"\n", L" ");
                                ShowConfirm(
                                    loc.Get("dialog.tool.delete_title"),
                                    loc.Format("dialog.tool.delete_message", { tName }),
                                    DialogTone::Danger,
                                    loc.Get("common.delete"),
                                    [this, gid, tid]() {
                                        for (auto& grp : config_.Current().groups) {
                                            if (grp.id == gid) {
                                                grp.tools.erase(std::remove_if(grp.tools.begin(), grp.tools.end(),
                                                    [&](const ToolShortcut& item) { return item.id == tid; }), grp.tools.end());
                                                break;
                                            }
                                        }
                                        if (selectedToolId_ == tid) selectedToolId_.clear();
                                        config_.Save();
                                        Invalidate();
                                    });
                                break;
                            }
                        }
                    }
                    break;
                }

                case HitKind::ToolTile: {
                    selectedToolId_ = hit->tag;
                    if (editMode_) {
                        dragCandidate_ = true;
                        isDragging_ = false;
                        dragIsGroup_ = false;
                        dragStart_ = mousePos_;
                        dragSourceId_ = hit->tag;
                        dragDropTargetId_.clear();
                        if (const auto* g = FindSelectedGroup()) {
                            if (hit->index >= 0 && hit->index < static_cast<int>(g->tools.size())) {
                                dragLabel_ = str::ReplaceAll(g->tools[hit->index].name, L"\n", L" ");
                            }
                        }
                        SetCapture(hwnd_);
                    }
                    Invalidate();
                    break;
                }

                default:
                    break;
            }
            return 0;
        }

        case WM_RBUTTONDOWN: {
            SetFocus(hwnd_);
            if (!modals_.empty() || isDragging_) return 0;
            mousePos_ = ClientToLogical(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            bool needRedraw = ctxMenu_.open;
            ctxMenu_.open = false;
            // 右键按下工具瓷砖时顺带选中该工具
            for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
                if (it->kind == HitKind::ContextMenuPanel ||
                    it->kind == HitKind::ContextMenuOpenLocation ||
                    it->kind == HitKind::ContextMenuCopyPath) {
                    continue;
                }
                if (mousePos_.x >= it->rect.left && mousePos_.x <= it->rect.right &&
                    mousePos_.y >= it->rect.top && mousePos_.y <= it->rect.bottom) {
                    if (it->kind == HitKind::ToolTile) {
                        selectedToolId_ = it->tag;
                        needRedraw = true;
                    }
                    break;
                }
            }
            if (needRedraw) Invalidate();
            return 0;
        }

        case WM_RBUTTONUP: {
            if (!modals_.empty() || isDragging_) return 0;
            mousePos_ = ClientToLogical(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            const auto& cfg = config_.Current();
            bool showOpen = cfg.enableContextMenuOpenLocation;
            bool showCopy = cfg.enableContextMenuCopyPath;
            if (!showOpen && !showCopy) {
                if (ctxMenu_.open) {
                    ctxMenu_.open = false;
                    Invalidate();
                }
                return 0;
            }

            const HitRegion* tileHit = nullptr;
            for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
                if (it->kind == HitKind::ContextMenuPanel ||
                    it->kind == HitKind::ContextMenuOpenLocation ||
                    it->kind == HitKind::ContextMenuCopyPath) {
                    continue;
                }
                if (mousePos_.x >= it->rect.left && mousePos_.x <= it->rect.right &&
                    mousePos_.y >= it->rect.top && mousePos_.y <= it->rect.bottom) {
                    if (it->kind == HitKind::ToolTile) {
                        tileHit = &(*it);
                    }
                    break;
                }
            }

            if (tileHit) {
                if (const auto* t = FindToolInSelectedGroup(tileHit->tag)) {
                    selectedToolId_ = t->id;
                    ctxMenu_.open = true;
                    ctxMenu_.anchor = mousePos_;
                    ctxMenu_.toolId = t->id;
                    ctxMenu_.showOpenLocation = showOpen;
                    ctxMenu_.canOpenLocation = showOpen && !PathGuard::IsUrl(t->target);
                    ctxMenu_.showCopyPath = showCopy;
                    hoverTooltip_.clear();
                    Invalidate();
                    return 0;
                }
            }

            if (ctxMenu_.open) {
                ctxMenu_.open = false;
                Invalidate();
            }
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            // 有模态弹窗时，将 500ms 内的快速连点按普通单击处理，避免步进器/复选框/按钮吞掉第二次点击
            if (!modals_.empty()) {
                return WndProc(WM_LBUTTONDOWN, wp, lp);
            }
            if (ctxMenu_.open) {
                return WndProc(WM_LBUTTONDOWN, wp, lp);
            }
            mousePos_ = ClientToLogical(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            const HitRegion* hit = HitTest(mousePos_.x, mousePos_.y);
            if (!hit) return 0;

            // 标题栏严禁双击最大化
            if (hit->kind == HitKind::TitleDrag) {
                return 0;
            }
            // 普通模式下双击工具快捷方式左键即打开目标（文件/文件夹/URL）
            if (!editMode_ && hit->kind == HitKind::ToolTile) {
                if (const auto* g = FindSelectedGroup()) {
                    if (hit->index >= 0 && hit->index < static_cast<int>(g->tools.size())) {
                        LaunchTool(g->tools[hit->index]);
                    }
                }
                return 0;
            }
            // 其余全部普通控件（编辑模式/退出编辑、设置、最小化、分组切换等）直接转发为单击，彻底消除 500ms 连点无响应问题
            return WndProc(WM_LBUTTONDOWN, wp, lp);
        }

        case WM_LBUTTONUP: {
            if (dragCandidate_) {
                if (isDragging_ && !dragDropTargetId_.empty() && dragDropTargetId_ != dragSourceId_) {
                    if (dragIsGroup_) {
                        ReorderGroup(dragSourceId_, dragDropTargetId_);
                    } else if (auto* g = FindSelectedGroup()) {
                        ReorderTool(*g, dragSourceId_, dragDropTargetId_);
                    }
                }
                dragCandidate_ = false;
                isDragging_ = false;
                dragSourceId_.clear();
                dragDropTargetId_.clear();
                ReleaseCapture();
                Invalidate();
            }
            return 0;
        }

        case WM_CAPTURECHANGED: {
            // 防止拖拽途中切换窗口导致鼠标捕获丢失、拖拽幽灵浮标卡死
            if (dragCandidate_ || isDragging_) {
                dragCandidate_ = false;
                isDragging_ = false;
                dragSourceId_.clear();
                dragDropTargetId_.clear();
                Invalidate();
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            if (ctxMenu_.open) {
                ctxMenu_.open = false;
                Invalidate();
            }
            float delta = -(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / 120.0f) * 44.0f;

            if (!modals_.empty()) {
                auto& top = modals_.back();
                if (top.kind == ModalKind::Settings) {
                    if (top.openDropdown == 0) {
                        float maxScroll = std::max(0.0f, top.contentHeight - 436.0f);
                        top.scrollY = std::clamp(top.scrollY + delta, 0.0f, maxScroll);
                    } else {
                        int step = (GET_WHEEL_DELTA_WPARAM(wp) > 0) ? -1 : 1;
                        top.dropdownScroll = std::max(0, top.dropdownScroll + step);
                    }
                    Invalidate();
                }
                return 0;
            }

            if (mousePos_.x >= 0.0f && mousePos_.x < kSidebarW) {
                float viewH = (DisplayScale::kBaseHeight - kFooterH - 6.0f) - (editMode_ ? 112.0f : (kTitleBarH + 10.0f));
                float maxScroll = std::max(0.0f, groupContentH_ - viewH);
                groupScrollY_ = std::clamp(groupScrollY_ + delta, 0.0f, maxScroll);
                Invalidate();
            } else if (mousePos_.x >= kSidebarW) {
                if (selectedGroupId_ == kHardwareGroupId) {
                    float maxScroll = std::max(0.0f, hwContentH_ - 506.0f);
                    hwScrollY_ = std::clamp(hwScrollY_ + delta, 0.0f, maxScroll);
                } else {
                    float viewH = 626.0f - (editMode_ ? 108.0f : 96.0f);
                    float maxScroll = std::max(0.0f, toolsContentH_ - viewH);
                    toolsScrollY_ = std::clamp(toolsScrollY_ + delta, 0.0f, maxScroll);
                }
                Invalidate();
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (wp == VK_ESCAPE && ctxMenu_.open) {
                ctxMenu_.open = false;
                Invalidate();
                return 0;
            }
            if (wp == VK_ESCAPE && !modals_.empty()) {
                auto& top = modals_.back();
                if (top.kind == ModalKind::Settings && top.openDropdown != 0) {
                    top.openDropdown = 0;
                    Invalidate();
                    return 0;
                }
                if (top.kind == ModalKind::SfxBuilder && top.sfxBuilding) {
                    return 0; // 打包进行中禁止按 ESC 强行跳过取消流程
                }
                PopTopModal();
                return 0;
            }
            break;
        }

        case WM_DESTROY:
            sfxCancel_.store(true);
            if (sfxWorker_.joinable()) sfxWorker_.join();
            if (hwWorker_.joinable()) hwWorker_.join();
            icons_.ClearD2DCache();
            canvas_.DiscardDeviceResources();
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd_, msg, wp, lp);
}

// ==================== 渲染主入口 ====================

void MainWindow::Render() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    UINT pxW = static_cast<UINT>(std::max(1L, rc.right - rc.left));
    UINT pxH = static_cast<UINT>(std::max(1L, rc.bottom - rc.top));

    if (!canvas_.EnsureRenderTarget(hwnd_, pxW, pxH)) return;
    auto* rt = canvas_.Target();

    hits_.clear();

    rt->BeginDraw();
    float s = static_cast<float>(totalScale_);
    rt->SetTransform(D2D1::Matrix3x2F::Scale(s, s));
    rt->Clear(pal_.windowBg);

    // 1. 顶部标题栏 + 左侧分组栏 + 右侧主工作区
    RenderTitleBar();
    RenderSidebar();
    if (selectedGroupId_ == kHardwareGroupId) {
        RenderHardwareView();
    } else {
        RenderToolsWorkspace();
    }

    // 2. 编辑模式拖拽幽灵浮标、工具右键菜单与轻提示 Toast
    if (modals_.empty()) {
        if (isDragging_) {
            RenderDragGhost();
        } else if (ctxMenu_.open) {
            RenderContextMenu();
        }
        if (!toastText_.empty()) {
            RenderToast();
        }
    }

    // 3. 窗内模态弹窗栈（存在弹窗时覆盖整个窗体以彻底锁定背景交互，仅保留拖动窗体能力）
    if (!modals_.empty()) {
        RenderModals();
    }

    // 4. 用户界面悬停提示气泡（由设置中的“显示用户界面提示”开关控制，默认隐藏）
    if (config_.Current().showUiTooltips && !isDragging_ && !hoverTooltip_.empty()) {
        RenderTooltip();
    }

    // 5. 整窗最外层 1px 精致描边（确保浅/深色下在 Win10 / Server 2022 也有清晰轮廓）
    rt->DrawRectangle(D2D1::RectF(0.5f, 0.5f, DisplayScale::kBaseWidth - 0.5f, DisplayScale::kBaseHeight - 0.5f),
                      canvas_.Brush(pal_.borderStrong), 1.0f);

    HRESULT hr = rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        icons_.ClearD2DCache();
        canvas_.DiscardDeviceResources();
        Invalidate();
    }
}

void MainWindow::RenderTitleBar() {
    auto* rt = canvas_.Target();
    const auto& loc = LocalizationService::Instance();

    D2D1_RECT_F barRc = RectF(0.0f, 0.0f, DisplayScale::kBaseWidth, kTitleBarH);
    rt->FillRectangle(barRc, canvas_.Brush(pal_.titleBarBg));
    rt->DrawLine(D2D1::Point2F(0.0f, kTitleBarH - 0.5f),
                 D2D1::Point2F(DisplayScale::kBaseWidth, kTitleBarH - 0.5f),
                 canvas_.Brush(pal_.border), 1.0f);

    RegisterHit(barRc, HitKind::TitleDrag);

    // 纯原生 Direct2D 矢量绘制 20A-S1 银蓝铁皮桶企鹅主标（全缩放比例丝滑无锯齿）
    D2D1_RECT_F logoRc = RectF(14.0f, 8.0f, 34.0f, 34.0f);
    canvas_.DrawBrandLogoVector(logoRc, 1.0f);

    // 原生 DirectWrite 微圆角双色字标（Calibri Bold 矢量化无模糊）+ 细腻分隔线 + 副标题
    float wmW = canvas_.DrawBrandWordmark(RectF(55.0f, 8.0f, 160.0f, 34.0f), pal_);
    float divX = 55.0f + (wmW > 10.0f ? wmW : 108.0f) + 12.0f;
    rt->DrawLine(D2D1::Point2F(divX, 17.5f), D2D1::Point2F(divX, 32.5f), canvas_.Brush(pal_.borderStrong), 1.0f);
    canvas_.DrawTextSimple(loc.Get("app.subtitle"), RectF(divX + 10.0f, 10.0f, 240.0f, 30.0f),
        11.4f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 右侧按钮组：编辑模式 | 设置 | 分隔线 | 最小化 | 关闭（无最大化按钮！）
    bool noModal = modals_.empty();

    D2D1_RECT_F editBtn = RectF(694.0f, 10.0f, 108.0f, 30.0f);
    RegisterHit(editBtn, HitKind::BtnEditMode);
    bool editHover = noModal && hoverKind_ == HitKind::BtnEditMode;
    DrawButton(editBtn, editMode_ ? loc.Get("topbar.exit_edit_mode") : loc.Get("topbar.edit_mode"),
               editMode_ ? 3 : 0, editHover, false, 12.0f);

    D2D1_RECT_F settingsBtn = RectF(810.0f, 10.0f, 82.0f, 30.0f);
    RegisterHit(settingsBtn, HitKind::BtnSettings);
    bool setHover = noModal && hoverKind_ == HitKind::BtnSettings;
    DrawButton(settingsBtn, loc.Get("topbar.settings"), 0, setHover, false, 12.0f);

    // 竖向分隔线
    rt->DrawLine(D2D1::Point2F(904.0f, 14.0f), D2D1::Point2F(904.0f, 36.0f), canvas_.Brush(pal_.border), 1.0f);

    // 最小化按钮
    D2D1_RECT_F minBtn = RectF(914.0f, 10.0f, 36.0f, 30.0f);
    RegisterHit(minBtn, HitKind::BtnMinimize);
    bool minHover = noModal && hoverKind_ == HitKind::BtnMinimize;
    if (minHover) canvas_.FillRoundRect(minBtn, 8.0f, pal_.subtleBg);
    rt->DrawLine(D2D1::Point2F(minBtn.left + 12.0f, 25.0f),
                 D2D1::Point2F(minBtn.right - 12.0f, 25.0f),
                 canvas_.Brush(pal_.textPrimary), 1.5f);

    // 关闭按钮
    D2D1_RECT_F closeBtn = RectF(954.0f, 10.0f, 36.0f, 30.0f);
    RegisterHit(closeBtn, HitKind::BtnClose);
    bool closeHover = noModal && hoverKind_ == HitKind::BtnClose;
    if (closeHover) canvas_.FillRoundRect(closeBtn, 8.0f, pal_.danger);
    auto* xBrush = canvas_.Brush(closeHover ? HexColor(0xFFFFFF) : pal_.textPrimary);
    float cx = (closeBtn.left + closeBtn.right) * 0.5f;
    float cy = (closeBtn.top + closeBtn.bottom) * 0.5f;
    rt->DrawLine(D2D1::Point2F(cx - 5.0f, cy - 5.0f), D2D1::Point2F(cx + 5.0f, cy + 5.0f), xBrush, 1.5f);
    rt->DrawLine(D2D1::Point2F(cx + 5.0f, cy - 5.0f), D2D1::Point2F(cx - 5.0f, cy + 5.0f), xBrush, 1.5f);
}

void MainWindow::RenderSidebar() {
    auto* rt = canvas_.Target();
    const auto& loc = LocalizationService::Instance();
    const auto& cfg = config_.Current();

    D2D1_RECT_F sideRc = RectF(0.0f, kTitleBarH, kSidebarW, DisplayScale::kBaseHeight - kTitleBarH);
    rt->FillRectangle(sideRc, canvas_.Brush(pal_.sidebarBg));
    rt->DrawLine(D2D1::Point2F(kSidebarW - 0.5f, kTitleBarH),
                 D2D1::Point2F(kSidebarW - 0.5f, DisplayScale::kBaseHeight),
                 canvas_.Brush(pal_.border), 1.0f);

    float listTop = kTitleBarH + 10.0f;
    if (editMode_) {
        D2D1_RECT_F addBtn = RectF(12.0f, kTitleBarH + 10.0f, kSidebarW - 24.0f, 30.0f);
        RegisterHit(addBtn, HitKind::BtnAddGroup);
        bool addHover = modals_.empty() && hoverKind_ == HitKind::BtnAddGroup;
        DrawButton(addBtn, loc.Get("sidebar.add_group"), 3, addHover, false, 12.0f);

        canvas_.DrawTextSimple(loc.Get("sidebar.drag_hint"), RectF(10.0f, kTitleBarH + 43.0f, kSidebarW - 20.0f, 16.0f),
            10.2f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        listTop = 112.0f;
    }

    float listBottom = DisplayScale::kBaseHeight - kFooterH - 6.0f;
    float viewH = std::max(80.0f, listBottom - listTop);

    // 严格按照用户设置的“左侧无滚动条最多分组数”动态计算每项分组卡片高度
    int totalItems = 1 + static_cast<int>(cfg.groups.size());
    int maxNoScroll = std::clamp(cfg.maxVisibleGroupsWithoutScroll, 3, 20);
    float gap = (maxNoScroll >= 14) ? 4.0f : 6.0f;
    float itemH = std::max(20.0f, (viewH - gap * (maxNoScroll - 1)) / static_cast<float>(maxNoScroll));

    groupContentH_ = totalItems * itemH + std::max(0, totalItems - 1) * gap;
    bool needsScroll = (totalItems > maxNoScroll) && (groupContentH_ > viewH + 0.5f);
    groupScrollY_ = std::clamp(groupScrollY_, 0.0f, std::max(0.0f, groupContentH_ - viewH));

    float cardLeft  = 10.0f;
    float cardRight = needsScroll ? (kSidebarW - 16.0f) : (kSidebarW - 10.0f);
    float fontSize  = std::clamp(itemH * 0.34f, 10.5f, 13.5f);
    float radius    = std::clamp(itemH * 0.20f, 5.0f, 9.0f);

    D2D1_RECT_F clipRc = D2D1::RectF(0.0f, listTop, kSidebarW - 1.0f, listBottom);
    rt->PushAxisAlignedClip(clipRc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    for (int idx = 0; idx < totalItems; ++idx) {
        float y = listTop + idx * (itemH + gap) - groupScrollY_;
        if (y + itemH < listTop - 2.0f || y > listBottom + 2.0f) continue;

        bool isHw = (idx == 0);
        std::wstring gid = isHw ? kHardwareGroupId : cfg.groups[idx - 1].id;
        std::wstring gName = isHw ? loc.Get("sidebar.hardware_info") : cfg.groups[idx - 1].name;
        bool selected = (selectedGroupId_ == gid);
        bool hovered  = modals_.empty() && hoverKind_ == HitKind::GroupCard && hoverTag_ == gid;
        bool dropTgt  = isDragging_ && dragIsGroup_ && dragDropTargetId_ == gid && dragSourceId_ != gid;

        D2D1_RECT_F cardRc = D2D1::RectF(cardLeft, y, cardRight, y + itemH);
        // 仅将可见部分注册为命中区，避免滚动裁切外的卡片误触
        D2D1_RECT_F hitRc{ cardRc.left, std::max(cardRc.top, listTop), cardRc.right, std::min(cardRc.bottom, listBottom) };
        if (hitRc.bottom > hitRc.top) {
            RegisterHit(hitRc, HitKind::GroupCard, idx - 1, gid);
        }

        D2D1_COLOR_F bg = selected ? pal_.accentSoftBg : (hovered ? pal_.cardHoverBg : pal_.cardBg);
        D2D1_COLOR_F bd = dropTgt ? pal_.editAccent : (selected ? pal_.accent : pal_.border);
        float bw = (dropTgt || selected) ? 1.5f : 1.0f;
        canvas_.FillAndStrokeRoundRect(cardRc, radius, bg, bd, bw);

        if (selected) {
            float barH = std::max(10.0f, itemH * 0.52f);
            D2D1_RECT_F barRc = RectF(cardRc.left + 3.0f, y + (itemH - barH) * 0.5f, 3.2f, barH);
            canvas_.FillRoundRect(barRc, 1.6f, pal_.accent);
        }

        // 计算文本区域（编辑模式下为用户分组预留左侧拖拽手柄与右侧改名/删除微按钮）
        float textLeft = cardRc.left + 10.0f;
        float textRight = cardRc.right - 10.0f;

        if (!isHw && editMode_) {
            float microSz = std::clamp(itemH - 6.0f, 15.0f, 22.0f);
            float my = y + (itemH - microSz) * 0.5f;

            // 左侧拖拽握点提示
            canvas_.DrawTextSimple(L"⋮⋮", RectF(cardRc.left + 6.0f, y, 14.0f, itemH),
                11.0f, pal_.textMuted, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            D2D1_RECT_F delRc = RectF(cardRc.right - 5.0f - microSz, my, microSz, microSz);
            D2D1_RECT_F renRc = RectF(delRc.left - 4.0f - microSz, my, microSz, microSz);

            if (hitRc.bottom > hitRc.top) {
                RegisterHit(renRc, HitKind::BtnRenameGroup, idx - 1, gid);
                RegisterHit(delRc, HitKind::BtnDeleteGroup, idx - 1, gid);
            }
            DrawMicroButton(renRc, L"✎", false, modals_.empty() && hoverKind_ == HitKind::BtnRenameGroup && hoverTag_ == gid);
            DrawMicroButton(delRc, L"✕", true,  modals_.empty() && hoverKind_ == HitKind::BtnDeleteGroup && hoverTag_ == gid);

            textLeft = cardRc.left + 21.0f;
            textRight = renRc.left - 4.0f;
        }

        // 严格要求：分组名称至多一行，水平垂直居中，放不下则整个名称显示 #####
        D2D1_RECT_F textRc = D2D1::RectF(textLeft, y + 2.0f, std::max(textLeft + 4.0f, textRight), y + itemH - 2.0f);
        canvas_.DrawOverflowHashText(
            gName, textRc, 1, fontSize,
            selected ? pal_.accent : pal_.textPrimary,
            selected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL);
    }

    rt->PopAxisAlignedClip();

    if (needsScroll) {
        D2D1_RECT_F trackRc = D2D1::RectF(kSidebarW - 11.0f, listTop, kSidebarW - 4.0f, listBottom);
        canvas_.DrawScrollbar(trackRc, groupContentH_, viewH, groupScrollY_, pal_, false);
    }

    // 底部版本号页脚（动态读取 AppVersion 规范版本号，柔雾胶囊徽标呼应圆润品牌视觉）
    float footY = DisplayScale::kBaseHeight - kFooterH;
    rt->DrawLine(D2D1::Point2F(0.0f, footY + 0.5f),
                 D2D1::Point2F(kSidebarW - 1.0f, footY + 0.5f),
                 canvas_.Brush(pal_.border), 1.0f);
    std::wstring verLabel = std::wstring(AppVersion::kAppNameW) + L" v" + AppVersion::kCurrentW;
    D2D1_RECT_F pillRc = RectF((kSidebarW - 134.0f) * 0.5f, footY + 8.0f, 134.0f, 22.0f);
    canvas_.FillRoundRect(pillRc, 11.0f, pal_.subtleBg);
    canvas_.DrawTextSimple(verLabel, pillRc,
        11.0f, pal_.textSecondary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void MainWindow::RenderHardwareView() {
    auto* rt = canvas_.Target();
    const auto& loc = LocalizationService::Instance();

    // 顶部硬件信息标题与操作按钮栏
    canvas_.DrawTextSimple(loc.Get("hw.title"), RectF(244.0f, 60.0f, 340.0f, 26.0f),
        17.5f, pal_.textPrimary, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    std::wstring subLine = loc.Get("hw.subtitle");
    if (hwLoadedOnce_ && !hwSnapshot_.collectedTimeStr.empty()) {
        subLine += L"  ·  " + loc.Format("hw.last_updated", { hwSnapshot_.collectedTimeStr });
    }
    canvas_.DrawTextSimple(subLine, RectF(244.0f, 88.0f, 520.0f, 18.0f),
        11.2f, pal_.textSecondary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);

    D2D1_RECT_F copyBtn = RectF(786.0f, 66.0f, 104.0f, 30.0f);
    RegisterHit(copyBtn, HitKind::BtnHwCopy);
    DrawButton(copyBtn, hwCopiedHint_ ? loc.Get("common.copied") : loc.Get("common.copy"),
               hwCopiedHint_ ? 2 : 0, modals_.empty() && hoverKind_ == HitKind::BtnHwCopy, !hwLoadedOnce_, 11.8f);

    D2D1_RECT_F refBtn = RectF(898.0f, 66.0f, 84.0f, 30.0f);
    RegisterHit(refBtn, HitKind::BtnHwRefresh);
    DrawButton(refBtn, loc.Get("common.refresh"), 1, modals_.empty() && hoverKind_ == HitKind::BtnHwRefresh, hwLoading_, 11.8f);

    float viewTop = 116.0f;
    float viewBottom = DisplayScale::kBaseHeight - 14.0f;
    float viewH = viewBottom - viewTop;
    float viewLeft = 244.0f;
    float viewRight = 980.0f;
    float viewW = viewRight - viewLeft;

    if (hwLoading_ && !hwLoadedOnce_) {
        D2D1_RECT_F box = RectF(viewLeft + (viewW - 340.0f) * 0.5f, viewTop + (viewH - 76.0f) * 0.5f, 340.0f, 76.0f);
        canvas_.FillAndStrokeRoundRect(box, 12.0f, pal_.cardBg, pal_.border, 1.0f);
        canvas_.DrawTextSimple(loc.Get("hw.loading"), box, 13.0f, pal_.textSecondary,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        hwContentH_ = viewH;
        return;
    }

    // 双列自适应瀑布流卡片排版，紧凑直观展示本机全部物理硬件
    float colGap = 14.0f;
    float cardW  = (viewW - colGap) * 0.5f;
    float colY[2] = { 0.0f, 0.0f };

    struct CardLayout {
        int catIndex;
        int col;
        float top;
        float height;
    };
    std::vector<CardLayout> layouts;
    layouts.reserve(hwSnapshot_.categories.size());

    float labelColW = 104.0f;
    float valColW   = std::max(80.0f, cardW - 28.0f - labelColW - 8.0f);

    for (size_t i = 0; i < hwSnapshot_.categories.size(); ++i) {
        const auto& cat = hwSnapshot_.categories[i];
        float h = 44.0f; // 卡片标题栏
        for (size_t ei = 0; ei < cat.entries.size(); ++ei) {
            const auto& e = cat.entries[ei];
            if (ei > 0) h += 10.0f;
            if (!e.header.empty()) {
                h += canvas_.MeasureWrappedHeight(e.header, cardW - 28.0f, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 5.0f;
            }
            for (const auto& p : e.properties) {
                float vh = canvas_.MeasureWrappedHeight(p.value, valColW, 11.2f, DWRITE_FONT_WEIGHT_NORMAL);
                h += std::max(17.5f, vh + 3.0f);
            }
        }
        h += 12.0f; // 底部留白

        int col = (colY[0] <= colY[1]) ? 0 : 1;
        layouts.push_back(CardLayout{ static_cast<int>(i), col, colY[col], h });
        colY[col] += h + 12.0f;
    }

    hwContentH_ = std::max(colY[0], colY[1]);
    hwScrollY_  = std::clamp(hwScrollY_, 0.0f, std::max(0.0f, hwContentH_ - viewH));

    D2D1_RECT_F clipRc = D2D1::RectF(viewLeft - 2.0f, viewTop, viewRight + 2.0f, viewBottom);
    rt->PushAxisAlignedClip(clipRc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    for (const auto& lay : layouts) {
        float cy = viewTop + lay.top - hwScrollY_;
        if (cy + lay.height < viewTop - 4.0f || cy > viewBottom + 4.0f) continue;

        float cx = viewLeft + lay.col * (cardW + colGap);
        D2D1_RECT_F cardRc = RectF(cx, cy, cardW, lay.height);
        canvas_.FillAndStrokeRoundRect(cardRc, 11.0f, pal_.cardBg, pal_.border, 1.0f);

        const auto& cat = hwSnapshot_.categories[lay.catIndex];
        canvas_.DrawHardwareCategoryIcon(cat.iconKind, RectF(cx + 12.0f, cy + 10.0f, 24.0f, 24.0f), pal_);
        canvas_.DrawTextSimple(loc.Get(cat.titleKey), RectF(cx + 44.0f, cy + 10.0f, cardW - 56.0f, 24.0f),
            13.2f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        rt->DrawLine(D2D1::Point2F(cx + 12.0f, cy + 40.0f),
                     D2D1::Point2F(cx + cardW - 12.0f, cy + 40.0f),
                     canvas_.Brush(pal_.border), 1.0f);

        float curY = cy + 46.0f;
        for (size_t ei = 0; ei < cat.entries.size(); ++ei) {
            const auto& e = cat.entries[ei];
            if (ei > 0) {
                rt->DrawLine(D2D1::Point2F(cx + 14.0f, curY + 2.0f),
                             D2D1::Point2F(cx + cardW - 14.0f, curY + 2.0f),
                             canvas_.Brush(pal_.subtleBg), 1.0f);
                curY += 10.0f;
            }
            if (!e.header.empty()) {
                float hh = canvas_.MeasureWrappedHeight(e.header, cardW - 28.0f, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
                canvas_.DrawTextSimple(e.header, RectF(cx + 14.0f, curY, cardW - 28.0f, hh + 2.0f),
                    12.0f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
                curY += hh + 5.0f;
            }
            for (const auto& p : e.properties) {
                float vh = canvas_.MeasureWrappedHeight(p.value, valColW, 11.2f, DWRITE_FONT_WEIGHT_NORMAL);
                float rowH = std::max(17.5f, vh + 3.0f);
                canvas_.DrawTextSimple(loc.Get(p.labelKey), RectF(cx + 14.0f, curY, labelColW, rowH),
                    11.0f, pal_.textSecondary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, false, true);
                canvas_.DrawTextSimple(p.value, RectF(cx + 14.0f + labelColW + 8.0f, curY, valColW, rowH),
                    11.2f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
                curY += rowH;
            }
        }
    }

    rt->PopAxisAlignedClip();

    if (hwContentH_ > viewH + 1.0f) {
        canvas_.DrawScrollbar(D2D1::RectF(985.0f, viewTop, 993.0f, viewBottom), hwContentH_, viewH, hwScrollY_, pal_, false);
    }
}

void MainWindow::RenderToolsWorkspace() {
    auto* rt = canvas_.Target();
    const auto& loc = LocalizationService::Instance();
    const auto& cfg = config_.Current();
    const ToolGroup* group = FindSelectedGroup();
    if (!group) {
        selectedGroupId_ = kHardwareGroupId;
        RenderHardwareView();
        return;
    }

    float gridTop = 96.0f;
    if (editMode_) {
        D2D1_RECT_F banner = RectF(242.0f, 58.0f, 742.0f, 38.0f);
        canvas_.FillAndStrokeRoundRect(banner, 8.0f, pal_.editSoftBg, pal_.editBorder, 1.0f);
        canvas_.DrawTextSimple(loc.Get("workspace.edit_banner"), RectF(254.0f, 58.0f, 594.0f, 38.0f),
            11.8f, pal_.editAccent, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);

        D2D1_RECT_F addToolBtn = RectF(862.0f, 63.0f, 112.0f, 28.0f);
        RegisterHit(addToolBtn, HitKind::BtnAddTool);
        DrawButton(addToolBtn, loc.Get("workspace.add_tool"), 3, modals_.empty() && hoverKind_ == HitKind::BtnAddTool, false, 11.8f);
        gridTop = 108.0f;
    } else {
        canvas_.DrawTextSimple(group->name, RectF(244.0f, 60.0f, 500.0f, 28.0f),
            16.0f, pal_.textPrimary, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        canvas_.DrawTextSimple(loc.Get("workspace.double_click_hint"), RectF(754.0f, 60.0f, 230.0f, 28.0f),
            11.2f, pal_.textMuted, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        gridTop = 96.0f;
    }

    float gridBottom = DisplayScale::kBaseHeight - 14.0f;
    float viewH = std::max(120.0f, gridBottom - gridTop);

    // 空分组引导画面
    if (group->tools.empty()) {
        toolsContentH_ = viewH;
        D2D1_RECT_F emptyCard = RectF(428.0f, gridTop + (viewH - 188.0f) * 0.5f, 372.0f, 188.0f);
        canvas_.FillAndStrokeRoundRect(emptyCard, 12.0f, pal_.cardBg, pal_.border, 1.0f);

        D2D1_RECT_F lr = RectF(emptyCard.left + 154.0f, emptyCard.top + 22.0f, 64.0f, 64.0f);
        canvas_.DrawBrandLogoVector(lr, 0.90f);
        canvas_.DrawTextSimple(loc.Get("workspace.empty_group"), RectF(emptyCard.left + 16.0f, emptyCard.top + 96.0f, 340.0f, 24.0f),
            13.8f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        canvas_.DrawTextSimple(loc.Get(editMode_ ? "workspace.empty_group_edit_hint" : "workspace.empty_group_hint"),
            RectF(emptyCard.left + 20.0f, emptyCard.top + 124.0f, 332.0f, 44.0f),
            11.5f, pal_.textSecondary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
        return;
    }

    // 严格按照用户配置的“几乘几个快捷方式而不使用滚动条”动态计算每块工具瓷砖长宽
    int cols = std::clamp(cfg.gridColumns, 2, 10);
    int rows = std::clamp(cfg.gridRows, 1, 8);
    int totalTools = static_cast<int>(group->tools.size());
    int totalRows  = (totalTools + cols - 1) / cols;
    bool needsScroll = (totalTools > cols * rows);

    float gridLeft  = 244.0f;
    float gridRight = needsScroll ? 978.0f : 986.0f;
    float gridW     = gridRight - gridLeft;
    float gap       = (cols >= 7 || rows >= 6) ? 8.0f : 12.0f;

    float tileW = (gridW - gap * (cols - 1)) / static_cast<float>(cols);
    float tileH = (viewH - gap * (rows - 1)) / static_cast<float>(rows);

    toolsContentH_ = totalRows * tileH + std::max(0, totalRows - 1) * gap;
    toolsScrollY_  = std::clamp(toolsScrollY_, 0.0f, std::max(0.0f, toolsContentH_ - viewH));

    D2D1_RECT_F clipRc = D2D1::RectF(gridLeft - 2.0f, gridTop - 2.0f, gridRight + 2.0f, gridBottom + 2.0f);
    rt->PushAxisAlignedClip(clipRc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    float radius   = std::clamp(std::min(tileW, tileH) * 0.10f, 6.0f, 12.0f);
    float pad      = std::clamp(std::min(tileW, tileH) * 0.07f, 4.0f, 10.0f);
    float iconSz   = std::clamp(std::min(tileW - pad * 2.0f, tileH * 0.42f), 18.0f, 50.0f);
    float fontSize = std::clamp(std::min(tileH * 0.115f, tileW * 0.105f), 9.5f, 13.0f);

    for (int i = 0; i < totalTools; ++i) {
        int r = i / cols;
        int c = i % cols;
        float tx = gridLeft + c * (tileW + gap);
        float ty = gridTop + r * (tileH + gap) - toolsScrollY_;
        if (ty + tileH < gridTop - 2.0f || ty > gridBottom + 2.0f) continue;

        const auto& tool = group->tools[i];
        bool selected = (selectedToolId_ == tool.id);
        bool hovered  = modals_.empty() && hoverKind_ == HitKind::ToolTile && hoverTag_ == tool.id;
        bool dropTgt  = isDragging_ && !dragIsGroup_ && dragDropTargetId_ == tool.id && dragSourceId_ != tool.id;

        D2D1_RECT_F tileRc = RectF(tx, ty, tileW, tileH);
        D2D1_RECT_F hitRc{ tileRc.left, std::max(tileRc.top, gridTop), tileRc.right, std::min(tileRc.bottom, gridBottom) };
        if (hitRc.bottom > hitRc.top) {
            RegisterHit(hitRc, HitKind::ToolTile, i, tool.id);
        }

        D2D1_COLOR_F bg = hovered ? pal_.cardHoverBg : pal_.cardBg;
        D2D1_COLOR_F bd = dropTgt ? pal_.editAccent : (selected ? pal_.accent : (hovered ? pal_.borderStrong : pal_.border));
        float bw = (dropTgt || selected) ? 1.6f : 1.0f;
        canvas_.FillAndStrokeRoundRect(tileRc, radius, bg, bd, bw);

        // 图标居中排布在瓷砖上半区（若勾选以管理员身份打开，右下角叠加精致 UAC 盾牌角标）
        float iconTop = ty + std::max(pad, (tileH * 0.50f - iconSz) * 0.55f);
        D2D1_RECT_F iconRc = RectF(tx + (tileW - iconSz) * 0.5f, iconTop, iconSz, iconSz);
        ResolvedIcon icon = icons_.ResolveToolIcon(rt, tool);
        canvas_.DrawResolvedIcon(icon, iconRc);
        if (tool.runAsAdmin) {
            canvas_.DrawAdminShieldBadge(iconRc, pal_);
        }

        // 工具名称：严格按回车分行，至多 3 行，水平垂直双居中，超限整个名称变为 #####
        float textTop = iconRc.bottom + std::clamp(pad * 0.5f, 2.0f, 6.0f);
        D2D1_RECT_F textRc = D2D1::RectF(tx + pad, textTop, tx + tileW - pad, ty + tileH - pad * 0.7f);
        canvas_.DrawOverflowHashText(tool.name, textRc, 3, fontSize, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL);

        // 编辑模式下右上角悬浮编辑/删除小按钮
        if (editMode_) {
            float msz = std::clamp(std::min(tileW, tileH) * 0.22f, 16.0f, 22.0f);
            D2D1_RECT_F delRc = RectF(tileRc.right - 4.0f - msz, tileRc.top + 4.0f, msz, msz);
            D2D1_RECT_F edRc  = RectF(delRc.left - 3.0f - msz, tileRc.top + 4.0f, msz, msz);
            if (hitRc.bottom > hitRc.top) {
                RegisterHit(edRc,  HitKind::BtnEditTool,   i, tool.id);
                RegisterHit(delRc, HitKind::BtnDeleteTool, i, tool.id);
            }
            DrawMicroButton(edRc,  L"✎", false, modals_.empty() && hoverKind_ == HitKind::BtnEditTool && hoverTag_ == tool.id);
            DrawMicroButton(delRc, L"✕", true,  modals_.empty() && hoverKind_ == HitKind::BtnDeleteTool && hoverTag_ == tool.id);
        }
    }

    rt->PopAxisAlignedClip();

    if (needsScroll) {
        canvas_.DrawScrollbar(D2D1::RectF(984.0f, gridTop, 992.0f, gridBottom), toolsContentH_, viewH, toolsScrollY_, pal_, false);
    }
}

void MainWindow::RenderContextMenu() {
    if (!ctxMenu_.open) return;
    if (!ctxMenu_.showOpenLocation && !ctxMenu_.showCopyPath) return;

    auto* rt = canvas_.Target();
    const auto& loc = LocalizationService::Instance();

    std::wstring openLabel = loc.Get("context.open_location");
    std::wstring copyLabel = loc.Get("context.copy_path");

    auto estTextW = [](const std::wstring& s) {
        float w = 0.0f;
        for (wchar_t ch : s) w += (ch > 127) ? 12.6f : 7.0f;
        return w;
    };

    float maxLabelW = 0.0f;
    int itemCount = 0;
    if (ctxMenu_.showOpenLocation) {
        maxLabelW = std::max(maxLabelW, estTextW(openLabel));
        ++itemCount;
    }
    if (ctxMenu_.showCopyPath) {
        maxLabelW = std::max(maxLabelW, estTextW(copyLabel));
        ++itemCount;
    }

    const float pad = 5.0f;
    const float itemH = 32.0f;
    const float menuW = std::clamp(maxLabelW + 52.0f, 178.0f, 280.0f);
    const float menuH = pad * 2.0f + itemCount * itemH;

    float x = ctxMenu_.anchor.x;
    float y = ctxMenu_.anchor.y;
    if (x + menuW > DisplayScale::kBaseWidth - 8.0f) x = std::max(8.0f, x - menuW);
    if (y + menuH > DisplayScale::kBaseHeight - 8.0f) y = std::max(kTitleBarH + 4.0f, y - menuH);

    D2D1_RECT_F menuRc = RectF(x, y, menuW, menuH);
    canvas_.DrawDropShadow(menuRc, 8.0f, 0.28f);
    canvas_.FillAndStrokeRoundRect(menuRc, 8.0f, pal_.surfaceBg, pal_.borderStrong, 1.0f);
    RegisterHit(menuRc, HitKind::ContextMenuPanel);

    float curY = y + pad;

    if (ctxMenu_.showOpenLocation) {
        D2D1_RECT_F rowRc = RectF(x + pad, curY, menuW - pad * 2.0f, itemH);
        bool enabled = ctxMenu_.canOpenLocation;
        bool hovered = enabled && (hoverKind_ == HitKind::ContextMenuOpenLocation);
        if (enabled) RegisterHit(rowRc, HitKind::ContextMenuOpenLocation);
        if (hovered) canvas_.FillRoundRect(rowRc, 6.0f, pal_.accentSoftBg);

        // 迷你文件夹矢量图标
        D2D1_COLOR_F icCol = enabled ? pal_.accent : pal_.textMuted;
        if (!enabled) icCol.a *= 0.65f;
        float ix = rowRc.left + 10.0f;
        float iy = curY + 9.0f;
        auto* icBr = canvas_.Brush(icCol);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(RectF(ix, iy + 3.0f, 13.0f, 10.0f), 1.8f, 1.8f), icBr, 1.3f);
        rt->DrawLine(D2D1::Point2F(ix + 1.0f, iy + 3.0f), D2D1::Point2F(ix + 2.5f, iy + 1.0f), icBr, 1.3f);
        rt->DrawLine(D2D1::Point2F(ix + 2.5f, iy + 1.0f), D2D1::Point2F(ix + 6.0f, iy + 1.0f), icBr, 1.3f);
        rt->DrawLine(D2D1::Point2F(ix + 6.0f, iy + 1.0f), D2D1::Point2F(ix + 7.5f, iy + 3.0f), icBr, 1.3f);

        D2D1_COLOR_F txCol = enabled ? (hovered ? pal_.accent : pal_.textPrimary) : pal_.textMuted;
        if (!enabled) txCol.a *= 0.65f;
        canvas_.DrawTextSimple(openLabel, RectF(rowRc.left + 31.0f, curY, rowRc.right - rowRc.left - 38.0f, itemH),
            12.0f, txCol, hovered ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        curY += itemH;
    }

    if (ctxMenu_.showCopyPath) {
        D2D1_RECT_F rowRc = RectF(x + pad, curY, menuW - pad * 2.0f, itemH);
        bool hovered = (hoverKind_ == HitKind::ContextMenuCopyPath);
        RegisterHit(rowRc, HitKind::ContextMenuCopyPath);
        if (hovered) canvas_.FillRoundRect(rowRc, 6.0f, pal_.accentSoftBg);

        // 迷你复制双页矢量图标
        float ix = rowRc.left + 10.0f;
        float iy = curY + 8.5f;
        auto* icBr = canvas_.Brush(pal_.accent);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(RectF(ix + 3.5f, iy + 3.0f, 9.5f, 11.0f), 1.6f, 1.6f), icBr, 1.3f);
        rt->DrawLine(D2D1::Point2F(ix + 1.0f, iy + 10.5f), D2D1::Point2F(ix + 1.0f, iy + 1.5f), icBr, 1.3f);
        rt->DrawLine(D2D1::Point2F(ix + 1.0f, iy + 1.5f), D2D1::Point2F(ix + 9.0f, iy + 1.5f), icBr, 1.3f);

        D2D1_COLOR_F txCol = hovered ? pal_.accent : pal_.textPrimary;
        canvas_.DrawTextSimple(copyLabel, RectF(rowRc.left + 31.0f, curY, rowRc.right - rowRc.left - 38.0f, itemH),
            12.0f, txCol, hovered ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
    }
}

void MainWindow::RenderToast() {
    if (toastText_.empty()) return;
    std::wstring label = L"✓  " + toastText_;
    float estW = 28.0f;
    for (wchar_t ch : label) estW += (ch > 127) ? 12.2f : 6.8f;
    float w = std::clamp(estW, 140.0f, 360.0f);
    float h = 32.0f;
    float x = kSidebarW + (DisplayScale::kBaseWidth - kSidebarW - w) * 0.5f;
    float y = DisplayScale::kBaseHeight - h - 18.0f;

    D2D1_RECT_F rc = RectF(x, y, w, h);
    canvas_.DrawDropShadow(rc, 16.0f, 0.24f);
    canvas_.FillAndStrokeRoundRect(rc, 16.0f, pal_.surfaceBg, pal_.success, 1.2f);
    canvas_.DrawTextSimple(label, rc, 12.0f, pal_.textPrimary, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
}

void MainWindow::RenderDragGhost() {
    std::wstring text = dragLabel_.empty() ? L"..." : dragLabel_;
    float w = std::clamp(static_cast<float>(text.size()) * 11.0f + 32.0f, 96.0f, 220.0f);
    float h = 30.0f;
    float x = std::clamp(mousePos_.x + 12.0f, 4.0f, DisplayScale::kBaseWidth - w - 4.0f);
    float y = std::clamp(mousePos_.y - 14.0f, 4.0f, DisplayScale::kBaseHeight - h - 4.0f);

    D2D1_RECT_F rc = RectF(x, y, w, h);
    canvas_.DrawDropShadow(rc, 8.0f, 0.25f);
    canvas_.FillAndStrokeRoundRect(rc, 8.0f, pal_.editSoftBg, pal_.editAccent, 1.5f);
    canvas_.DrawTextSimple(L"⋮⋮ " + text, RectF(x + 8.0f, y, w - 16.0f, h),
        11.8f, pal_.editAccent, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
}

void MainWindow::RenderTooltip() {
    if (!config_.Current().showUiTooltips || hoverTooltip_.empty()) return;
    if (ctxMenu_.open) return;
    if (!modals_.empty() && modals_.back().openDropdown != 0) return;
    float maxW = 360.0f;
    // 估算中英文混合宽度（汉字宽度约 11.8px），避免中文短提示过早换行
    float estW = 24.0f;
    for (wchar_t ch : hoverTooltip_) estW += (ch > 127) ? 11.8f : 6.6f;
    float boxW = std::min(maxW, std::max(84.0f, estW));
    float textH = canvas_.MeasureWrappedHeight(hoverTooltip_, boxW - 18.0f, 11.0f);
    float boxH = std::min(76.0f, textH + 10.0f);

    float x = mousePos_.x + 14.0f;
    float y = mousePos_.y + 18.0f;
    if (x + boxW > DisplayScale::kBaseWidth - 8.0f) x = DisplayScale::kBaseWidth - boxW - 8.0f;
    if (y + boxH > DisplayScale::kBaseHeight - 8.0f) y = mousePos_.y - boxH - 10.0f;

    D2D1_RECT_F rc = RectF(std::max(6.0f, x), std::max(6.0f, y), boxW, boxH);
    canvas_.DrawDropShadow(rc, 6.0f, 0.20f);
    canvas_.FillAndStrokeRoundRect(rc, 6.0f, pal_.surfaceBg, pal_.borderStrong, 1.0f);
    canvas_.DrawTextSimple(hoverTooltip_, RectF(rc.left + 9.0f, rc.top + 4.0f, boxW - 18.0f, boxH - 8.0f),
        11.0f, pal_.textPrimary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
}

std::wstring MainWindow::ResolveHoverTooltip(const HitRegion* hit) const {
    if (!config_.Current().showUiTooltips || isDragging_ || ctxMenu_.open || !hit) return {};
    // 存在已展开的下拉菜单时暂不显示提示气泡，避免遮挡选项
    if (!modals_.empty() && modals_.back().openDropdown != 0) return {};

    const auto& loc = LocalizationService::Instance();
    switch (hit->kind) {
        case HitKind::GroupCard:
            if (hit->tag == kHardwareGroupId) return loc.Get("sidebar.hardware_info");
            if (hit->index >= 0 && hit->index < static_cast<int>(config_.Current().groups.size())) {
                return config_.Current().groups[hit->index].name;
            }
            break;
        case HitKind::ToolTile:
            if (const auto* g = FindSelectedGroup()) {
                if (hit->index >= 0 && hit->index < static_cast<int>(g->tools.size())) {
                    const auto& t = g->tools[hit->index];
                    std::wstring oneLine = str::ReplaceAll(t.name, L"\n", L" ");
                    std::wstring tip = oneLine + L"  ·  " + t.target;
                    if (t.runAsAdmin) tip += L"  [" + loc.Get("tooltip.run_as_admin") + L"]";
                    return tip;
                }
            }
            break;
        case HitKind::BtnEditMode:
            return loc.Get(editMode_ ? "topbar.exit_edit_mode" : "topbar.edit_mode");
        case HitKind::BtnSettings:      return loc.Get("topbar.settings");
        case HitKind::BtnMinimize:      return loc.Get("topbar.minimize");
        case HitKind::BtnClose:         return loc.Get("topbar.close");
        case HitKind::BtnAddGroup:      return loc.Get("sidebar.add_group");
        case HitKind::BtnRenameGroup:   return loc.Get("dialog.group.edit_title");
        case HitKind::BtnDeleteGroup:   return loc.Get("dialog.group.delete_title");
        case HitKind::BtnAddTool:       return loc.Get("workspace.add_tool");
        case HitKind::BtnEditTool:      return loc.Get("dialog.tool.edit_title");
        case HitKind::BtnDeleteTool:    return loc.Get("dialog.tool.delete_title");
        case HitKind::BtnHwRefresh:     return loc.Get("common.refresh");
        case HitKind::BtnHwCopy:        return loc.Get("common.copy");
        case HitKind::SettingsShowUiTooltips:
            return loc.Get("settings.ui_tooltips_sample");
        case HitKind::SettingsCtxOpenLocation:
        case HitKind::SettingsCtxCopyPath:
            return loc.Get("settings.ctx_menu_desc");
        case HitKind::SettingsCleanIcons:
            return loc.Get("settings.clean_icons_desc");
        case HitKind::SettingsBuildSfx:
            return loc.Get("settings.build_sfx_desc");
        case HitKind::SettingsLangRefresh:
            return loc.Get("settings.language_hint");
        case HitKind::ToolChkRunAsAdmin:
            return loc.Get("dialog.tool.run_as_admin");
        default:
            break;
    }
    return {};
}

// ==================== 业务操作实现 ====================

void MainWindow::StartHardwareScanAsync() {
    if (hwLoading_) return;
    if (hwWorker_.joinable()) hwWorker_.join();
    hwLoading_ = true;
    Invalidate();

    HWND targetHwnd = hwnd_;
    hwWorker_ = std::thread([this, targetHwnd]() {
        auto snap = std::make_unique<HardwareSnapshot>(HardwareInfoService::CollectSync());
        {
            std::lock_guard<std::mutex> lock(hwMtx_);
            hwPending_ = std::move(snap);
        }
        if (targetHwnd && IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_APP_HARDWARE_READY, 0, 0);
        }
    });
}

bool MainWindow::CopyTextToClipboard(const std::wstring& text) {
    if (text.empty() || !OpenClipboard(hwnd_)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (hMem) {
        void* ptr = GlobalLock(hMem);
        if (ptr) {
            memcpy(ptr, text.c_str(), bytes);
            GlobalUnlock(hMem);
            ok = (SetClipboardData(CF_UNICODETEXT, hMem) != nullptr);
            if (!ok) GlobalFree(hMem);
        } else {
            GlobalFree(hMem);
        }
    }
    CloseClipboard();
    return ok;
}

void MainWindow::ShowToast(const std::wstring& text) {
    toastText_ = text;
    SetTimer(hwnd_, kTimerToast, 1800, nullptr);
    Invalidate();
}

const ToolShortcut* MainWindow::FindToolInSelectedGroup(const std::wstring& toolId) const {
    if (const auto* g = FindSelectedGroup()) {
        for (const auto& t : g->tools) {
            if (t.id == toolId) return &t;
        }
    }
    return nullptr;
}

void MainWindow::CopyHardwareSummary() {
    if (!hwLoadedOnce_) return;
    std::wstring text = HardwareInfoService::FormatAsPlainText(hwSnapshot_);
    if (CopyTextToClipboard(text)) {
        hwCopiedHint_ = true;
        SetTimer(hwnd_, kTimerCopiedHint, 2000, nullptr);
        Invalidate();
    }
}

void MainWindow::ExecuteCleanUnusedIcons() {
    const auto& loc = LocalizationService::Instance();
    auto [deletedCount, freedBytes] = icons_.CleanUnusedCustomIcons(config_.Current());
    icons_.ClearD2DCache();

    if (deletedCount > 0) {
        ShowNotice(
            loc.Get("common.success"),
            loc.Format("settings.clean_icons_done", { std::to_wstring(deletedCount), str::FormatBytes(freedBytes) }),
            DialogTone::Success);
    } else {
        ShowNotice(loc.Get("common.warning"), loc.Get("settings.clean_icons_none"), DialogTone::Info);
    }
}

ToolGroup* MainWindow::FindSelectedGroup() {
    for (auto& g : config_.Current().groups) {
        if (g.id == selectedGroupId_) return &g;
    }
    return nullptr;
}

const ToolGroup* MainWindow::FindSelectedGroup() const {
    for (const auto& g : config_.Current().groups) {
        if (g.id == selectedGroupId_) return &g;
    }
    return nullptr;
}

std::wstring MainWindow::ResolveStartupGroupId() const {
    const auto& cfg = config_.Current();
    auto exists = [&](const std::wstring& id) {
        if (id == kHardwareGroupId) return true;
        for (const auto& g : cfg.groups) {
            if (g.id == id) return true;
        }
        return false;
    };

    if (cfg.startupGroup == kStartupGroupLastOpened) {
        return exists(cfg.lastSelectedGroupId) ? cfg.lastSelectedGroupId : kHardwareGroupId;
    }
    return exists(cfg.startupGroup) ? cfg.startupGroup : kHardwareGroupId;
}

void MainWindow::ReorderGroup(const std::wstring& srcId, const std::wstring& dstId) {
    auto& gs = config_.Current().groups;
    int sIdx = -1, dIdx = -1;
    for (int i = 0; i < static_cast<int>(gs.size()); ++i) {
        if (gs[i].id == srcId) sIdx = i;
        if (gs[i].id == dstId) dIdx = i;
    }
    if (sIdx < 0 || dIdx < 0 || sIdx == dIdx) return;
    ToolGroup moved = std::move(gs[sIdx]);
    gs.erase(gs.begin() + sIdx);
    gs.insert(gs.begin() + dIdx, std::move(moved));
    config_.Save();
}

void MainWindow::ReorderTool(ToolGroup& group, const std::wstring& srcId, const std::wstring& dstId) {
    auto& ts = group.tools;
    int sIdx = -1, dIdx = -1;
    for (int i = 0; i < static_cast<int>(ts.size()); ++i) {
        if (ts[i].id == srcId) sIdx = i;
        if (ts[i].id == dstId) dIdx = i;
    }
    if (sIdx < 0 || dIdx < 0 || sIdx == dIdx) return;
    ToolShortcut moved = std::move(ts[sIdx]);
    ts.erase(ts.begin() + sIdx);
    ts.insert(ts.begin() + dIdx, std::move(moved));
    config_.Save();
}

void MainWindow::LaunchTool(const ToolShortcut& tool) {
    auto [ok, err] = PathGuard::LaunchTool(tool);
    if (!ok) {
        ShowNotice(LocalizationService::Instance().Get("dialog.tool.launch_failed_title"), err, DialogTone::Warning);
    }
}

void MainWindow::OpenToolLocation(const ToolShortcut& tool) {
    auto [ok, err] = PathGuard::OpenFileLocation(tool);
    if (!ok) {
        ShowNotice(LocalizationService::Instance().Get("dialog.tool.launch_failed_title"), err, DialogTone::Warning);
    }
}

void MainWindow::CopyToolPath(const ToolShortcut& tool) {
    auto [ok, rawPath] = PathGuard::ResolveCopyablePath(tool);
    if (ok && CopyTextToClipboard(rawPath)) {
        ShowToast(LocalizationService::Instance().Get("context.copied_toast"));
    }
}

// ==================== 共用按钮绘制 ====================

void MainWindow::DrawButton(const D2D1_RECT_F& rc, const std::wstring& label, int variant, bool hovered, bool disabled, float fontSize) {
    // variant: 0=默认白/灰描边按钮, 1=主蓝按钮, 2=绿色成功按钮, 3=琥珀编辑模式按钮, 4=红色危险按钮
    D2D1_COLOR_F fill = pal_.cardBg;
    D2D1_COLOR_F stroke = pal_.borderStrong;
    D2D1_COLOR_F text = pal_.textPrimary;

    if (variant == 1) {
        fill = hovered ? pal_.accentHover : pal_.accent;
        stroke = fill;
        text = pal_.accentText;
    } else if (variant == 2) {
        fill = pal_.success;
        stroke = fill;
        text = HexColor(0xFFFFFF);
    } else if (variant == 3) {
        fill = hovered ? pal_.editBtnHoverBg : pal_.editBtnBg;
        stroke = pal_.editBtnBorder;
        text = pal_.editBtnText;
    } else if (variant == 4) {
        fill = hovered ? pal_.dangerHover : pal_.danger;
        stroke = fill;
        text = HexColor(0xFFFFFF);
    } else {
        fill = hovered ? pal_.subtleBg : pal_.cardBg;
    }

    if (disabled) {
        fill.a *= 0.45f;
        stroke.a *= 0.45f;
        text.a *= 0.55f;
    }

    canvas_.FillAndStrokeRoundRect(rc, 8.0f, fill, stroke, 1.0f);
    canvas_.DrawTextSimple(label, rc, fontSize, text,
        (variant == 0) ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
}

void MainWindow::DrawMicroButton(const D2D1_RECT_F& rc, const std::wstring& glyph, bool danger, bool hovered) {
    D2D1_COLOR_F fill = danger
        ? (hovered ? pal_.danger : pal_.dangerSoftBg)
        : (hovered ? pal_.accent : pal_.subtleBg);
    D2D1_COLOR_F text = hovered ? HexColor(0xFFFFFF) : (danger ? pal_.danger : pal_.textSecondary);
    canvas_.FillRoundRect(rc, 5.0f, fill);
    canvas_.DrawTextSimple(glyph, rc, std::clamp((rc.bottom - rc.top) * 0.56f, 9.0f, 11.5f), text,
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

} // namespace pbox
