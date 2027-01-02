/**
 * PenguinBox v1.5.0 - 纯原生 C++20 Win32 + Direct2D/DirectWrite 轻量便携工具箱（x64 静态单文件）。
 *
 * 零运行库依赖：静态链接 MSVC CRT（/MT），不依赖 .NET、VC++ Redist、WebView2，
 * 在刚装好的 Windows 10 20H2、Windows Server 2022（桌面体验版）、Windows 11 以及 WinPE 均可直接运行。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>

#include "AppPaths.h"
#include "ConfigService.h"
#include "Localization.h"
#include "MainWindow.h"
#include "SingleInstance.h"

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    // 1. 单实例保护：至多仅允许运行一个窗口，二次启动时唤醒已有窗体置顶并立刻退出
    pbox::SingleInstanceGuard singleInstance;
    if (!singleInstance.TryAcquirePrimary()) {
        return 0;
    }

    // 2. 初始化 COM 与 Windows Common Controls v6
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    int exitCode = 0;
    {
        // 3. 确保 data、data\i18n、data\icon 运行目录存在
        pbox::AppPaths::Instance().EnsureRuntimeDirectories();

        // 4. 加载 data\config.json（若缺失或损坏则自动重新生成）
        pbox::ConfigService configService;
        auto& cfg = configService.LoadOrCreate();

        // 5. 加载国际化语言（自动检查并生成 data\i18n 下简中/繁中/英语翻译文件）
        pbox::LocalizationService::Instance().ApplyLanguage(cfg.language);

        // 6. 创建并显示主窗体（作用域结束前保证所有 Direct2D / WIC COM 对象先于 CoUninitialize 释放）
        pbox::MainWindow mainWin(hInst, configService);
        if (!mainWin.CreateAndShow(nCmdShow)) {
            exitCode = 1;
        } else {
            // 7. 启动后台唤醒监听线程，接收重复启动信号
            singleInstance.StartListening(mainWin.Handle());

            // 8. 标准 Win32 消息循环（增强子 EDIT 控件的 Ctrl+A 全选与 ESC 关闭弹窗体验）
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0)) {
                if (msg.message == WM_KEYDOWN) {
                    if (msg.wParam == VK_ESCAPE && msg.hwnd != mainWin.Handle() && IsChild(mainWin.Handle(), msg.hwnd)) {
                        SendMessageW(mainWin.Handle(), WM_KEYDOWN, VK_ESCAPE, msg.lParam);
                        continue;
                    }
                    if ((msg.wParam == 'A' || msg.wParam == 'a') && (GetKeyState(VK_CONTROL) < 0) &&
                        IsChild(mainWin.Handle(), msg.hwnd)) {
                        wchar_t cls[32]{};
                        if (GetClassNameW(msg.hwnd, cls, 32) > 0 && _wcsicmp(cls, L"Edit") == 0) {
                            SendMessageW(msg.hwnd, EM_SETSEL, 0, -1);
                            continue;
                        }
                    }
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            // 9. 退出前保障配置文件完好，并关闭唤醒监听线程
            configService.EnsureExists();
            singleInstance.Shutdown();
            exitCode = static_cast<int>(msg.wParam);
        }
    }

    CoUninitialize();
    return exitCode;
}
