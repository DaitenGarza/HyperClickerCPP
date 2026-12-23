#include "MacroEngine.h"

#include "HookManager.h"
#include "InputSimulator.h"
#include "KeyMap.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <random>
#include <utility>

namespace {

// Random factor in [1 - amount, 1 + amount].
double jitter(double amount) {
    thread_local std::mt19937 rng{ std::random_device{}() };
    std::uniform_real_distribution<double> dist(-amount, amount);
    return 1.0 + dist(rng);
}

std::string makeKbId(WORD vk)       { return "kb:"    + std::to_string(vk); }
std::string makeMouseId(int button) { return "mouse:" + std::to_string(button); }

void send(const KeyBind& bind, bool down) {
    if (bind.isMouse) InputSimulator::sendMouseButton(bind.mouseButton, down);
    else              InputSimulator::sendKey(bind.scanCode, bind.extended, down);
}

// Clicks on HyperClicker's own window are for its controls, never for
// repeating. Otherwise "turn off" would be clicked many times over.
bool cursorOverOwnWindow() {
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    HWND hwnd = WindowFromPoint(pt);
    if (!hwnd) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid == GetCurrentProcessId();
}

} // namespace

// One held bind and the thread repeating it.
struct MacroEngine::Firing {
    HANDLE            stopEvent = CreateEventW(nullptr, /*manualReset=*/TRUE, FALSE, nullptr);
    std::atomic<bool> finished{false};
    std::thread       thread;

    Firing() = default;
    Firing(const Firing&) = delete;
    Firing& operator=(const Firing&) = delete;
    ~Firing() {
        if (thread.joinable()) thread.join();
        CloseHandle(stopEvent);
    }

    // Waits for `seconds`, or until asked to stop. Returns true if stopped.
    //
    // The event wait covers the bulk of the time at ~1 ms granularity (main
    // calls timeBeginPeriod(1)); a short spin makes up the remainder.
    bool wait(double seconds) const {
        LARGE_INTEGER freq, now;
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&now);
        const LONGLONG end = now.QuadPart +
            static_cast<LONGLONG>(seconds * static_cast<double>(freq.QuadPart));

        constexpr double SPIN_SECONDS = 0.0015;
        const DWORD coarseMs = seconds > SPIN_SECONDS
            ? static_cast<DWORD>((seconds - SPIN_SECONDS) * 1000.0) : 0;
        if (WaitForSingleObject(stopEvent, coarseMs) == WAIT_OBJECT_0) return true;

        do { QueryPerformanceCounter(&now); } while (now.QuadPart < end);
        return WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0;
    }
};

KeyBind KeyBind::makeKeyboard(WORD vk) {
    KeyBind b;
    b.id          = makeKbId(vk);
    b.displayName = KeyMap::vkToDisplayName(vk);
    b.vk          = vk;
    b.scanCode    = KeyMap::vkToScanCode(vk);
    b.extended    = KeyMap::isVkExtended(vk);
    return b;
}

KeyBind KeyBind::makeMouse(int button) {
    KeyBind b;
    b.id          = makeMouseId(button);
    b.displayName = KeyMap::mouseButtonName(button);
    b.isMouse     = true;
    b.mouseButton = button;
    return b;
}

// Lifecycle

MacroEngine::MacroEngine() {
    HookManager::instance().setKeyCallback(
        [this](WORD vk, bool down, bool injected) { onKey(vk, down, injected); });
    HookManager::instance().setMouseCallback(
        [this](int button, bool down, bool injected) { onMouse(button, down, injected); });
}

MacroEngine::~MacroEngine() {
    stop();
}

bool MacroEngine::start() {
    return HookManager::instance().start();
}

void MacroEngine::stop() {
    std::vector<std::shared_ptr<Firing>> joining;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        active.store(false);
        while (!firing_.empty()) stopFiringLocked(firing_.begin()->first);
        joining.swap(stopping_);
        heldKeys_.clear();
        captureCallback_ = nullptr;
    }
    // Join while the hook thread is still pumping: each firing thread's last
    // SendInput has to pass through our own hook before it returns.
    joining.clear();
    HookManager::instance().stop();
}

// Timing

int MacroEngine::getCps() const {
    return 1000 / std::max(1, pressMs.load() + releaseMs.load());
}

void MacroEngine::setCps(int cps) {
    const int total = std::max(2, 1000 / std::clamp(cps, 1, 1000));
    pressMs.store(total / 2);
    releaseMs.store(total - total / 2);
}

// Binds and toggle key

void MacroEngine::setToggleVk(WORD vk) {
    std::lock_guard<std::mutex> lock(mutex_);
    toggleVk_ = vk;
    const std::string id = makeKbId(vk);
    if (auto it = findBindLocked(id); it != binds_.end()) binds_.erase(it);
    stopFiringLocked(id);
}

WORD MacroEngine::getToggleVk() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return toggleVk_;
}

bool MacroEngine::addBind(const KeyBind& bind) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!bind.isMouse && bind.vk == toggleVk_) return false;
    if (findBindLocked(bind.id) != binds_.end()) return false;
    binds_.push_back(bind);
    return true;
}

bool MacroEngine::removeBind(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = findBindLocked(id);
    if (it == binds_.end()) return false;
    binds_.erase(it);
    stopFiringLocked(id);
    return true;
}

std::vector<KeyBind> MacroEngine::getBinds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return binds_;
}

std::vector<KeyBind>::iterator MacroEngine::findBindLocked(const std::string& id) {
    return std::find_if(binds_.begin(), binds_.end(),
                        [&](const KeyBind& b) { return b.id == id; });
}

bool MacroEngine::isFiring(const std::string& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return firing_.count(id) != 0;
}

void MacroEngine::setToggleCallback(ToggleCallback cb) { toggleCallback_ = std::move(cb); }
void MacroEngine::setFiringCallback(FiringCallback cb) { firingCallback_ = std::move(cb); }

void MacroEngine::toggle() {
    bool now;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        now = !active.load();
        active.store(now);
        if (now) {
            // Start on keys that are already down, so the user doesn't have
            // to let go and press again.
            for (const auto& bind : binds_) {
                if (heldKeys_.count(bind.id)) startFiringLocked(bind);
            }
        } else {
            while (!firing_.empty()) stopFiringLocked(firing_.begin()->first);
        }
    }
    if (toggleCallback_) toggleCallback_(now);
}

// Capture

void MacroEngine::beginCapture(CaptureCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    captureCallback_ = std::move(cb);
}

void MacroEngine::cancelCapture() {
    std::lock_guard<std::mutex> lock(mutex_);
    captureCallback_ = nullptr;
}

WORD MacroEngine::captureNextKey(int timeoutMs) {
    auto promise = std::make_shared<std::promise<WORD>>();
    auto result  = promise->get_future();
    beginCapture([promise](WORD vk) { promise->set_value(vk); });

    result.wait_for(std::chrono::milliseconds(timeoutMs));
    cancelCapture();
    // Checked after cancelling, in case the key arrived right at the deadline.
    const bool ready = result.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    return ready ? result.get() : static_cast<WORD>(0);
}

// Hook callbacks. These run on the hook thread, and Windows delays all input
// system-wide until they return. They must never wait on a firing thread:
// that thread may be inside SendInput, which is itself waiting on this one.

void MacroEngine::onKey(WORD vk, bool down, bool injected) {
    if (injected) return;     // our own SendInput events come back through here

    const std::string id = makeKbId(vk);
    CaptureCallback capture;
    bool isToggle = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (down && captureCallback_) {
            capture = std::exchange(captureCallback_, nullptr);
            // Count the key as held, so its auto-repeat isn't mistaken for a
            // fresh press of the key that was just assigned.
            heldKeys_.insert(id);
        } else if (vk == toggleVk_) {
            if (!down) {
                heldKeys_.erase(id);
                return;
            }
            if (!heldKeys_.insert(id).second) return;   // auto-repeat
            isToggle = true;
        }
    }

    if (capture)       capture(vk);
    else if (isToggle) toggle();
    else               onHeldChanged(id, down);
}

void MacroEngine::onMouse(int button, bool down, bool injected) {
    if (injected) return;
    if (down && cursorOverOwnWindow()) return;
    onHeldChanged(makeMouseId(button), down);
}

void MacroEngine::onHeldChanged(const std::string& id, bool down) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (down) {
            if (!heldKeys_.insert(id).second) return;   // auto-repeat
            auto it = findBindLocked(id);
            if (it != binds_.end() && active.load()) {
                startFiringLocked(*it);
                changed = true;
            }
        } else {
            heldKeys_.erase(id);
            changed = stopFiringLocked(id);
        }
    }
    if (changed && firingCallback_) firingCallback_();
}

// Firing

void MacroEngine::startFiringLocked(const KeyBind& bind) {
    reapFinishedLocked();
    if (firing_.count(bind.id)) return;

    auto firing = std::make_shared<Firing>();
    // The raw pointer is safe: ~Firing joins the thread before the object goes.
    firing->thread = std::thread([this, bind, self = firing.get()] { fireLoop(bind, *self); });
    firing_[bind.id] = std::move(firing);
}

// Signals the thread and moves on. It is joined later, once it has finished.
bool MacroEngine::stopFiringLocked(const std::string& id) {
    auto it = firing_.find(id);
    if (it == firing_.end()) return false;
    SetEvent(it->second->stopEvent);
    stopping_.push_back(std::move(it->second));
    firing_.erase(it);
    return true;
}

void MacroEngine::reapFinishedLocked() {
    stopping_.erase(
        std::remove_if(stopping_.begin(), stopping_.end(),
                       [](const auto& f) { return f->finished.load(); }),
        stopping_.end());
}

void MacroEngine::fireLoop(const KeyBind& bind, Firing& self) {
    constexpr double JITTER = 0.05;   // ±5 %

    // Every press is paired with a release before the loop can exit, so a
    // key is never left stuck down.
    for (bool stopped = false; !stopped; ) {
        send(bind, true);
        stopped = self.wait(pressMs.load() / 1000.0 * jitter(JITTER));
        send(bind, false);
        if (!stopped) stopped = self.wait(releaseMs.load() / 1000.0 * jitter(JITTER));
    }
    self.finished.store(true);
}
