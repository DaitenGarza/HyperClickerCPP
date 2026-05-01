// MacroEngine.h
//
// Wires HookManager and InputSimulator together:
//   * Listens for the user's real key/mouse input via the hook.
//   * For each bound key, spawns a dedicated firing thread when the user
//     starts holding it, and tears that thread down when they release.
//   * A toggle hotkey (default F6) flips the active state on/off.
//   * Settings live behind atomics or a single mutex; everything is safe
//     to call from any thread.

#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

struct KeyBind {
    std::string id;            // canonical id: "kb:<vk>" or "mouse:<n>"
    std::string displayName;   // e.g. "Left Shift", "Left Click"

    bool  isMouse    = false;
    int   mouseButton = 0;     // valid if isMouse: 0/1/2

    WORD  vk          = 0;     // valid if !isMouse
    WORD  scanCode    = 0;     // valid if !isMouse
    bool  extended    = false; // valid if !isMouse

    static KeyBind makeKeyboard(WORD vk);
    static KeyBind makeMouse(int button);
};

class MacroEngine {
public:
    using ToggleCallback = std::function<void(bool active)>;

    MacroEngine();
    ~MacroEngine();

    bool start();          // installs hooks; false if hook setup failed
    void stop();           // releases all keys, joins threads, removes hooks

    // Live state
    std::atomic<bool> active{false};

    // Timing — press and release durations are the actual primary controls.
    // CPS is the derived "convenience" view (1000 / (press_ms + release_ms)).
    std::atomic<int>  pressMs{5};        // 1..500
    std::atomic<int>  releaseMs{5};      // 1..500

    int  getCps() const;                 // computed from pressMs + releaseMs
    void setCps(int cps);                // splits evenly into press + release

    // Toggle hotkey
    void setToggleVk(WORD vk);
    WORD getToggleVk() const;

    // Bind management. addBind returns false if the id already exists or
    // matches the toggle hotkey.
    bool addBind(const KeyBind& bind);
    bool removeBind(const std::string& id);
    std::vector<KeyBind> getBinds() const;

    // Programmatic toggle (also called by the hook when the toggle key fires).
    void toggle();

    // Block until the next physical keyboard press, or timeout.
    // Returns the captured VK, or 0 on timeout / cancel.
    WORD captureNextKey(int timeoutMs = 10000);
    void cancelCapture();

    void setToggleCallback(ToggleCallback cb);

private:
    void onKey(WORD vk, bool down, bool injected);
    void onMouse(int button, bool down, bool injected);

    // Caller holds mutex_:
    void startFiringLocked(const KeyBind& bind);
    // Caller does NOT hold mutex_:
    void stopFiring(const std::string& id);
    void stopAllFiring(bool keepHeldKeys);

    void fireLoop(KeyBind bind, std::shared_ptr<std::atomic<bool>> stopFlag);

    mutable std::mutex mutex_;
    WORD                                                   toggleVk_{VK_F6};
    std::map<std::string, KeyBind>                         binds_;
    std::map<std::string, std::shared_ptr<std::atomic<bool>>> stopFlags_;
    std::map<std::string, std::thread>                     threads_;
    std::set<std::string>                                  heldKeys_;

    // Capture-mode state (separate locks so a long capture wait can never
    // block the hook callback path).
    std::atomic<bool>       captureMode_{false};
    std::mutex              captureMutex_;
    std::condition_variable captureCv_;
    WORD                    capturedVk_{0};

    ToggleCallback toggleCallback_;
};
