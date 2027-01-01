#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <thread>

namespace pbox {

/// 当用户重复启动 PenguinBox 时向已有主窗体投递的自定义唤醒消息。
constexpr UINT WM_APP_ACTIVATE_EXISTING = WM_APP + 1;

/**
 * 单实例运行保护服务（纯 Win32 Mutex + Event）。
 * 同一用户会话中至多仅允许运行一个 PenguinBox 窗体；
 * 当检测到二次启动时，通知已有实例将其还原并置于系统顶层，当前重复进程随即安静退出。
 */
class SingleInstanceGuard {
public:
    static constexpr const wchar_t* kMutexName = L"Local\\PenguinBox_SingleInstance_Mutex_v1";
    static constexpr const wchar_t* kEventName = L"Local\\PenguinBox_ActivateEvent_v1";

    SingleInstanceGuard() = default;
    ~SingleInstanceGuard() { Shutdown(); }

    SingleInstanceGuard(const SingleInstanceGuard&) = delete;
    SingleInstanceGuard& operator=(const SingleInstanceGuard&) = delete;

    /// 尝试抢占主实例互斥体。返回 true 表示首个实例；false 表示已有实例（已发送置顶唤醒信号）。
    bool TryAcquirePrimary() {
        hMutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
        if (!hMutex_) return true;

        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            HANDLE hEv = OpenEventW(EVENT_MODIFY_STATE, FALSE, kEventName);
            if (hEv) {
                SetEvent(hEv);
                CloseHandle(hEv);
            }
            CloseHandle(hMutex_);
            hMutex_ = nullptr;
            return false;
        }

        hActivateEvent_ = CreateEventW(nullptr, FALSE, FALSE, kEventName);
        hStopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        return true;
    }

    /// 绑定主窗体句柄并启动零轮询后台唤醒监听线程。
    void StartListening(HWND mainHwnd) {
        mainHwnd_ = mainHwnd;
        if (!hActivateEvent_ || !hStopEvent_) return;

        listener_ = std::thread([this]() {
            HANDLE handles[2] = { hActivateEvent_, hStopEvent_ };
            while (true) {
                DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                if (wait == WAIT_OBJECT_0) {
                    if (mainHwnd_ && IsWindow(mainHwnd_)) {
                        PostMessageW(mainHwnd_, WM_APP_ACTIVATE_EXISTING, 0, 0);
                    }
                } else {
                    break;
                }
            }
        });
    }

    /// 可靠地将已有主窗体从最小化恢复并置顶激活以提醒用户。
    static void BringWindowToFront(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        if (IsIconic(hwnd)) {
            ShowWindow(hwnd, SW_RESTORE);
        } else {
            ShowWindow(hwnd, SW_SHOW);
        }
        // 短暂置顶再取消置顶，可靠突破 Windows 前台焦点锁限制
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd);
        BringWindowToTop(hwnd);
    }

    void Shutdown() {
        if (hStopEvent_) SetEvent(hStopEvent_);
        if (listener_.joinable()) listener_.join();
        if (hStopEvent_) { CloseHandle(hStopEvent_); hStopEvent_ = nullptr; }
        if (hActivateEvent_) { CloseHandle(hActivateEvent_); hActivateEvent_ = nullptr; }
        if (hMutex_) {
            ReleaseMutex(hMutex_);
            CloseHandle(hMutex_);
            hMutex_ = nullptr;
        }
    }

private:
    HANDLE hMutex_ = nullptr;
    HANDLE hActivateEvent_ = nullptr;
    HANDLE hStopEvent_ = nullptr;
    HWND mainHwnd_ = nullptr;
    std::thread listener_;
};

} // namespace pbox
