#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "ConfigService.h"
#include "D2DHelpers.h"
#include "DisplayScale.h"
#include "HardwareInfo.h"
#include "IconService.h"
#include "Localization.h"
#include "Models.h"
#include "PathGuard.h"
#include "PortablePackager.h"
#include "SingleInstance.h"
#include "Theme.h"

namespace pbox {

constexpr UINT WM_APP_HARDWARE_READY  = WM_APP + 2;
constexpr UINT WM_APP_SFX_PROGRESS    = WM_APP + 3;
constexpr UINT WM_APP_SFX_DONE        = WM_APP + 4;
constexpr UINT_PTR kTimerCopiedHint   = 101;
constexpr UINT_PTR kTimerHoverTooltip = 102;
constexpr UINT_PTR kTimerToast        = 103;

/// 交互命中区域标识（每帧渲染时自动生成，保证绘制坐标与点击热区 100% 严格一致）。
enum class HitKind {
    None = 0,
    TitleDrag,
    BtnEditMode,
    BtnSettings,
    BtnMinimize,
    BtnClose,
    BtnAddGroup,
    GroupCard,
    BtnRenameGroup,
    BtnDeleteGroup,
    BtnHwRefresh,
    BtnHwCopy,
    BtnAddTool,
    ToolTile,
    BtnEditTool,
    BtnDeleteTool,

    // 工具右键菜单
    ContextMenuPanel,
    ContextMenuOpenLocation,
    ContextMenuCopyPath,

    // 模态弹窗通用与各弹窗内部交互元素
    ModalScrim,
    ModalCard,
    ModalCloseX,

    // Confirm / Notice 弹窗
    ConfirmOk,
    ConfirmCancel,
    ConfirmExtra,

    // Settings 弹窗
    SettingsThemeDropdown,
    SettingsLangDropdown,
    SettingsDropdownItem,
    SettingsLangRefresh,
    SettingsScaleAuto,
    SettingsScaleCustom,
    SettingsScaleDec,
    SettingsScaleInc,
    SettingsScalePreset,
    SettingsScaleApply,
    SettingsShowUiTooltips,
    SettingsCtxOpenLocation,
    SettingsCtxCopyPath,
    SettingsStartupGroupDropdown,
    SettingsDecMaxGroups,
    SettingsIncMaxGroups,
    SettingsDecGridCols,
    SettingsIncGridCols,
    SettingsDecGridRows,
    SettingsIncGridRows,
    SettingsCleanIcons,
    SettingsBuildSfx,
    SettingsClose,

    // GroupEdit 弹窗
    GroupSave,
    GroupCancel,

    // ToolEdit 弹窗
    ToolPickFile,
    ToolPickFolder,
    ToolChkRunAsAdmin,
    ToolIconTarget,
    ToolIconCustom,
    ToolPickCustomIcon,
    ToolSave,
    ToolCancel,

    // SfxBuilder 弹窗
    SfxBrowseOutput,
    SfxBrowseExtract,
    SfxChkDesktop,
    SfxChkStartMenu,
    SfxBuild,
    SfxCancel
};

struct HitRegion {
    D2D1_RECT_F rect{};
    HitKind kind = HitKind::None;
    int index = -1;
    std::wstring tag;
};

enum class ModalKind {
    Confirm,
    Settings,
    GroupEdit,
    ToolEdit,
    SfxBuilder
};

enum class DialogTone {
    Info,
    Success,
    Warning,
    Danger
};

/// 单个模态弹窗状态数据（支持多层模态嵌套堆叠，例如设置页 -> 打包向导 -> 成功提示框）。
struct ModalState {
    ModalKind kind = ModalKind::Confirm;

    // Confirm / Notice 字段
    DialogTone tone = DialogTone::Info;
    std::wstring title;
    std::wstring message;
    bool showCancel = false;
    std::wstring confirmText;
    std::wstring cancelText;
    std::wstring extraText;
    std::function<void()> onConfirm;
    std::function<void()> onExtra;

    // Settings 字段
    float scrollY = 0.0f;
    float contentHeight = 760.0f;
    int openDropdown = 0; // 0=无, 1=主题下拉, 2=语言下拉, 3=启动默认分组下拉
    int dropdownScroll = 0;
    std::vector<LanguageOption> languages;
    bool pendingAutoScale = true;
    double pendingCustomScale = 1.0;

    // GroupEdit 字段
    bool isEdit = false;
    std::wstring editingGroupId;
    std::wstring initialText;
    std::wstring errorText;

    // ToolEdit 字段
    std::wstring editingToolId;
    std::wstring toolName;
    std::wstring toolTarget;
    bool toolRunAsAdmin = false;
    bool useCustomIcon = false;
    std::wstring pendingIconPath;
    bool pendingIconNeedsImport = false;

    // SfxBuilder 字段
    std::wstring sfxOutputPath;
    std::wstring sfxExtractPath;
    bool sfxDesktop = true;
    bool sfxStartMenu = true;
    bool sfxBuilding = false;
    int sfxProcessed = 0;
    int sfxTotal = 0;
    uint64_t sfxBytes = 0;
    std::wstring sfxCurrentFile;
};

/**
 * PenguinBox 主窗体（纯原生 Win32 + Direct2D + DirectWrite，无任何托管运行时依赖）。
 *
 * 架构分工：
 * - MainWindow.cpp：窗口生命周期、固定 25:16 比例缩放、消息分发、左侧分组栏、右侧硬件信息/工具网格与拖拽排序；
 * - MainWindowModals.cpp：全部窗内模态弹窗（设置、分组编辑、工具编辑、便携打包向导、通用确认/提示框）渲染与交互。
 */
class MainWindow {
public:
    MainWindow(HINSTANCE hInst, ConfigService& configService);
    ~MainWindow();

    bool CreateAndShow(int nCmdShow);
    HWND Handle() const { return hwnd_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);

    // 缩放、布局与重绘
    void ApplyWindowScale(bool centerInMonitor);
    void ApplyThemeFromConfig();
    void RefreshEditControlTheme();
    void Invalidate();
    void Render();
    void RegisterHit(const D2D1_RECT_F& rc, HitKind kind, int index = -1, const std::wstring& tag = L"");
    const HitRegion* HitTest(float lx, float ly) const;
    D2D1_POINT_2F ClientToLogical(int px, int py) const;

    // 主界面各区域渲染（MainWindow.cpp）
    void RenderTitleBar();
    void RenderSidebar();
    void RenderHardwareView();
    void RenderToolsWorkspace();
    void RenderContextMenu();
    void RenderToast();
    void RenderDragGhost();
    void RenderTooltip();

    // 模态弹窗渲染与交互（MainWindowModals.cpp）
    void RenderModals();
    void RenderConfirmModal(ModalState& m);
    void RenderSettingsModal(ModalState& m);
    void RenderGroupEditModal(ModalState& m);
    void RenderToolEditModal(ModalState& m);
    void RenderSfxBuilderModal(ModalState& m);
    void SyncModalEditControls();
    void DestroyModalEditControls();
    void ReadModalEditValuesIntoTop();
    bool HandleModalClick(const HitRegion& hit, float lx, float ly);
    void HandleModalEditChanged(int ctrlId);
    void StartSfxBuild(ModalState& m);

    // 弹窗栈管理
    void PushModal(ModalState modal);
    void PopTopModal();
    void ShowNotice(const std::wstring& title, const std::wstring& msg, DialogTone tone = DialogTone::Info,
                    const std::wstring& extraText = L"", std::function<void()> onExtra = nullptr);
    void ShowConfirm(const std::wstring& title, const std::wstring& msg, DialogTone tone,
                     const std::wstring& confirmText, std::function<void()> onConfirm);
    void OpenSettingsModal();
    void OpenGroupEditModal(bool isEdit, const std::wstring& groupId);
    void OpenToolEditModal(const std::wstring& toolId);
    void OpenSfxBuilderModal();

    // 业务操作
    void StartHardwareScanAsync();
    void CopyHardwareSummary();
    void ExecuteCleanUnusedIcons();
    ToolGroup* FindSelectedGroup();
    const ToolGroup* FindSelectedGroup() const;
    std::wstring ResolveStartupGroupId() const;
    std::wstring ResolveHoverTooltip(const HitRegion* hit) const;
    void ReorderGroup(const std::wstring& srcId, const std::wstring& dstId);
    void ReorderTool(ToolGroup& group, const std::wstring& srcId, const std::wstring& dstId);
    void LaunchTool(const ToolShortcut& tool);
    void OpenToolLocation(const ToolShortcut& tool);
    void CopyToolPath(const ToolShortcut& tool);
    bool CopyTextToClipboard(const std::wstring& text);
    void ShowToast(const std::wstring& text);
    const ToolShortcut* FindToolInSelectedGroup(const std::wstring& toolId) const;

    // Win32 原生 EDIT 子控件辅助（确保中文输入法与剪贴板体验完美）
    HWND CreateStyledEdit(int ctrlId, const std::wstring& text, bool multiline, bool readOnly);
    void PositionLogicalEdit(HWND hEdit, const D2D1_RECT_F& logicalRc);
    static std::wstring GetEditText(HWND hEdit);

    // 绘制共用按钮/控件小组件
    void DrawButton(const D2D1_RECT_F& rc, const std::wstring& label, int variant, bool hovered, bool disabled = false, float fontSize = 12.5f);
    void DrawMicroButton(const D2D1_RECT_F& rc, const std::wstring& glyph, bool danger, bool hovered);

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    ConfigService& config_;
    IconService icons_;
    D2DCanvas canvas_;
    ThemePalette pal_;

    // 缩放与 DPI
    double logicalScale_ = 1.0;
    double systemDpiScale_ = 1.0;
    double totalScale_ = 1.0; // pixel = logical * totalScale_
    UINT currentDpi_ = 96;

    // 界面核心状态
    std::wstring selectedGroupId_ = kHardwareGroupId;
    std::wstring selectedToolId_;
    bool editMode_ = false;

    // 滚动状态
    float groupScrollY_ = 0.0f;
    float groupContentH_ = 0.0f;
    float hwScrollY_ = 0.0f;
    float hwContentH_ = 0.0f;
    float toolsScrollY_ = 0.0f;
    float toolsContentH_ = 0.0f;

    // 硬件异步扫描状态
    bool hwLoading_ = false;
    bool hwLoadedOnce_ = false;
    bool hwCopiedHint_ = false;
    HardwareSnapshot hwSnapshot_;
    std::thread hwWorker_;
    std::mutex hwMtx_;
    std::unique_ptr<HardwareSnapshot> hwPending_;

    // 便携自解压异步打包状态
    std::thread sfxWorker_;
    std::atomic<bool> sfxCancel_{ false };
    std::mutex sfxMtx_;
    zip::ZipProgress sfxLatestProg_{};
    std::unique_ptr<PortablePackager::BuildResult> sfxPendingResult_;

    // 鼠标悬停与拖拽排序状态
    std::vector<HitRegion> hits_;
    D2D1_POINT_2F mousePos_{ -100.0f, -100.0f };
    HitKind hoverKind_ = HitKind::None;
    int hoverIndex_ = -1;
    std::wstring hoverTag_;
    std::wstring hoverTooltip_;
    bool mouseTracking_ = false;

    bool dragCandidate_ = false;
    bool isDragging_ = false;
    bool dragIsGroup_ = false;
    D2D1_POINT_2F dragStart_{};
    std::wstring dragSourceId_;
    std::wstring dragLabel_;
    std::wstring dragDropTargetId_;

    // 工具右键悬浮菜单与轻提示 Toast 状态
    struct ContextMenuState {
        bool open = false;
        D2D1_POINT_2F anchor{};
        std::wstring toolId;
        bool showOpenLocation = false;
        bool canOpenLocation = false;
        bool showCopyPath = false;
    };
    ContextMenuState ctxMenu_;
    std::wstring toastText_;

    // 窗内模态弹窗栈及原生 EDIT 控件管理
    std::vector<ModalState> modals_;
    HFONT hEditFont_ = nullptr;
    HBRUSH hEditBgBrush_ = nullptr;
    HWND hEdit1_ = nullptr; // GroupName / ToolName / SfxOutputPath
    HWND hEdit2_ = nullptr; // ToolTarget / SfxExtractPath
    HWND hEdit3_ = nullptr; // SfxSourceDir (read-only)
    bool suppressEditNotify_ = false;
};

} // namespace pbox
