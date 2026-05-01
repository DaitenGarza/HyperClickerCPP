#include "HookManager.h"

#include <chrono>

HookManager& HookManager::instance() {
    static HookManager inst;
    return inst;
}

HookManager::~HookManager() {
    stop();
}

bool HookManager::start() {
    if (running_.exchange(true)) return true;     // already started

    installed_.store(false);
    threadId_.store(0);
    thread_ = std::thread(&HookManager::runHookThread, this);

    // Wait for hooks to install (or fail) — bounded to 2 s so we never hang.
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!installed_.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return installed_.load();
}

void HookManager::stop() {
    if (!running_.exchange(false)) return;

    DWORD tid = threadId_.load();
    if (tid != 0) {
        // Wake the GetMessage loop so it can exit and unhook cleanly.
        PostThreadMessageW(tid, WM_QUIT, 0, 0);
    }
    if (thread_.joinable()) thread_.join();
    threadId_.store(0);
    installed_.store(false);
}

void HookManager::setKeyCallback(KeyCallback cb)     { keyCallback_   = std::move(cb); }
void HookManager::setMouseCallback(MouseCallback cb) { mouseCallback_ = std::move(cb); }

void HookManager::runHookThread() {
    threadId_.store(GetCurrentThreadId());

    HMODULE module = GetModuleHandleW(nullptr);
    HHOOK kb = SetWindowsHookExW(WH_KEYBOARD_LL, &HookManager::kbProc,    module, 0);
    HHOOK ms = SetWindowsHookExW(WH_MOUSE_LL,    &HookManager::mouseProc, module, 0);

    kbHook_.store(kb);
    mouseHook_.store(ms);

    if (!kb || !ms) {
        if (kb) UnhookWindowsHookEx(kb);
        if (ms) UnhookWindowsHookEx(ms);
        kbHook_.store(nullptr);
        mouseHook_.store(nullptr);
        installed_.store(false);
        // Leave running_ as true; stop() will flip it back.
        return;
    }

    installed_.store(true);

    // Standard message loop. Low-level hooks fire as a side effect of
    // dispatching messages to this thread, so a running loop is required.
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    UnhookWindowsHookEx(kb);
    UnhookWindowsHookEx(ms);
    kbHook_.store(nullptr);
    mouseHook_.store(nullptr);
}

LRESULT CALLBACK HookManager::kbProc(int nCode, WPARAM wParam, LPARAM lParam) {
    auto& mgr = instance();
    // MSDN: nCode < 0 means "do not process, just chain". Use >= 0 to be
    // forward-compatible with any future hook codes Windows might add.
    if (nCode >= 0) {
        const auto* data = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);

        const bool injected = (data->flags & LLKHF_INJECTED) != 0;
        const bool isDown   = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        const bool isUp     = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);

        if ((isDown || isUp) && mgr.keyCallback_) {
            try {
                mgr.keyCallback_(static_cast<WORD>(data->vkCode), isDown, injected);
            } catch (...) {
                // Hook callbacks must never throw.
            }
        }
    }
    // Always pass the event on. Suppressing input from a low-level hook can
    // cause Windows to silently uninstall the hook if the callback is slow.
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

LRESULT CALLBACK HookManager::mouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    auto& mgr = instance();
    if (nCode >= 0) {
        const auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);

        const bool injected = (data->flags & LLMHF_INJECTED) != 0;

        int  button = -1;
        bool isDown = false;
        switch (wParam) {
            case WM_LBUTTONDOWN: button = 0; isDown = true;  break;
            case WM_LBUTTONUP:   button = 0; isDown = false; break;
            case WM_RBUTTONDOWN: button = 1; isDown = true;  break;
            case WM_RBUTTONUP:   button = 1; isDown = false; break;
            case WM_MBUTTONDOWN: button = 2; isDown = true;  break;
            case WM_MBUTTONUP:   button = 2; isDown = false; break;
            default: break;
        }

        if (button >= 0 && mgr.mouseCallback_) {
            try {
                mgr.mouseCallback_(button, isDown, injected);
            } catch (...) {}
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
