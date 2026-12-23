// MacroEngine.h
//
// Repeats a key or mouse button for as long as the user physically holds it.
//
// Input arrives from HookManager on the hook thread; each held bind gets its
// own firing thread, which sends events through InputSimulator. Every public
// method is safe to call from any thread.

#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

struct KeyBind {
    std::string id;            // "kb:<vk>" or "mouse:<n>"
    std::string displayName;   // "Left Shift", "Left click"

    bool  isMouse     = false;
    int   mouseButton = 0;     // isMouse only: 0 left, 1 right, 2 middle

    WORD  vk          = 0;     // keyboard only
    WORD  scanCode    = 0;     // keyboard only
    bool  extended    = false; // keyboard only

    static KeyBind makeKeyboard(WORD vk);
    static KeyBind makeMouse(int button);
};

class MacroEngine {
public:
    using ToggleCallback  = std::function<void(bool active)>;
    using FiringCallback  = std::function<void()>;
    using CaptureCallback = std::function<void(WORD vk)>;

    static constexpr int MIN_MS = 1;
    static constexpr int MAX_MS = 500;

    MacroEngine();
    ~MacroEngine();

    bool start();          // installs hooks; false if Windows refused them
    void stop();           // releases all keys, joins threads, removes hooks

    std::atomic<bool> active{false};

    // How long each press is held, and the gap before the next one.
    std::atomic<int>  pressMs{5};
    std::atomic<int>  releaseMs{5};

    int  getCps() const;                 // derived: 1000 / (press + release)
    void setCps(int cps);                // splits evenly into press + release

    // Changing the toggle key removes any bind on that key.
    void setToggleVk(WORD vk);
    WORD getToggleVk() const;

    // addBind returns false if the bind exists or is the toggle key.
    bool addBind(const KeyBind& bind);
    bool removeBind(const std::string& id);
    std::vector<KeyBind> getBinds() const;       // in the order they were added

    bool isFiring(const std::string& id) const;

    void toggle();

    // Hands the next physical key press to `cb` instead of acting on it.
    // `cb` runs once, on the hook thread, so it must return quickly.
    void beginCapture(CaptureCallback cb);
    void cancelCapture();

    // Blocking form of the above. Returns 0 on timeout.
    WORD captureNextKey(int timeoutMs);

    // Callbacks may run on the hook thread. Set them before start().
    void setToggleCallback(ToggleCallback cb);
    void setFiringCallback(FiringCallback cb);

private:
    struct Firing;

    void onKey(WORD vk, bool down, bool injected);
    void onMouse(int button, bool down, bool injected);
    void onHeldChanged(const std::string& id, bool down);

    // Callers hold mutex_.
    std::vector<KeyBind>::iterator findBindLocked(const std::string& id);
    void startFiringLocked(const KeyBind& bind);
    bool stopFiringLocked(const std::string& id);
    void reapFinishedLocked();

    void fireLoop(const KeyBind& bind, Firing& self);

    mutable std::mutex                             mutex_;
    WORD                                           toggleVk_{VK_F6};
    std::vector<KeyBind>                           binds_;
    std::map<std::string, std::shared_ptr<Firing>> firing_;
    std::vector<std::shared_ptr<Firing>>           stopping_;
    std::set<std::string>                          heldKeys_;
    CaptureCallback                                captureCallback_;

    ToggleCallback toggleCallback_;
    FiringCallback firingCallback_;
};
