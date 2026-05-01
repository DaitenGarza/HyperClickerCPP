#include "MacroEngine.h"

#include "HookManager.h"
#include "InputSimulator.h"
#include "KeyMap.h"

#include <chrono>
#include <random>
#include <utility>

// ─────────────────────────────────────────────────────────────────
//  Helpers
// ─────────────────────────────────────────────────────────────────
namespace {

// Sleep with sub-millisecond accuracy: one std::this_thread::sleep_for
// for the bulk of the duration, then a QueryPerformanceCounter spin for
// the last ~1.5 ms. timeBeginPeriod(1) (set in main) gets sleep_for to
// roughly 1 ms granularity, and the spin closes the rest.
void preciseSleep(double seconds) {
    if (seconds <= 0.0) return;

    LARGE_INTEGER freq, start;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    const LONGLONG endTick = start.QuadPart +
        static_cast<LONGLONG>(seconds * static_cast<double>(freq.QuadPart));

    constexpr double SPIN_BUDGET = 0.0015;   // 1.5 ms
    if (seconds > SPIN_BUDGET) {
        std::this_thread::sleep_for(std::chrono::nanoseconds(
            static_cast<long long>((seconds - SPIN_BUDGET) * 1.0e9)));
    }

    LARGE_INTEGER now;
    do {
        QueryPerformanceCounter(&now);
    } while (now.QuadPart < endTick);
}

// Random factor in [1 - amount, 1 + amount].
double jitter(double amount) {
    thread_local std::mt19937 rng{ std::random_device{}() };
    std::uniform_real_distribution<double> dist(-amount, amount);
    return 1.0 + dist(rng);
}

std::string makeKbId(WORD vk)        { return "kb:"    + std::to_string(vk);     }
std::string makeMouseId(int button)  { return "mouse:" + std::to_string(button); }

} // namespace

// ─────────────────────────────────────────────────────────────────
//  KeyBind factory
// ─────────────────────────────────────────────────────────────────
KeyBind KeyBind::makeKeyboard(WORD vk) {
    KeyBind b;
    b.id          = makeKbId(vk);
    b.displayName = KeyMap::vkToDisplayName(vk);
    b.isMouse     = false;
    b.vk          = vk;
    b.scanCode    = KeyMap::vkToScanCode(vk);
    b.extended    = KeyMap::isVkExtended(vk);
    return b;
}

KeyBind KeyBind::makeMouse(int button) {
    KeyBind b;
    b.id           = makeMouseId(button);
    b.displayName  = KeyMap::mouseButtonName(button);
    b.isMouse      = true;
    b.mouseButton  = button;
    return b;
}

// ─────────────────────────────────────────────────────────────────
//  Lifecycle
// ─────────────────────────────────────────────────────────────────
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
    stopAllFiring(/*keepHeldKeys=*/false);
    HookManager::instance().stop();
}

// ─────────────────────────────────────────────────────────────────
//  Timing
// ─────────────────────────────────────────────────────────────────
int MacroEngine::getCps() const {
    int total = pressMs.load() + releaseMs.load();
    if (total < 1) total = 1;
    return 1000 / total;
}

void MacroEngine::setCps(int cps) {
    if (cps < 1)    cps = 1;
    if (cps > 1000) cps = 1000;
    int total = 1000 / cps;
    if (total < 2) total = 2;        // guarantee 1 ms of press + 1 ms of release
    int half = total / 2;
    if (half < 1) half = 1;
    pressMs.store(half);
    releaseMs.store(total - half);
}

// ─────────────────────────────────────────────────────────────────
//  Configuration
// ─────────────────────────────────────────────────────────────────
void MacroEngine::setToggleVk(WORD vk) {
    std::lock_guard<std::mutex> lock(mutex_);
    toggleVk_ = vk;
    // Unbind anything that conflicts with the new toggle key.
    binds_.erase(makeKbId(vk));
}

WORD MacroEngine::getToggleVk() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return toggleVk_;
}

bool MacroEngine::addBind(const KeyBind& bind) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!bind.isMouse && bind.vk == toggleVk_) return false;
    if (binds_.count(bind.id) != 0) return false;
    binds_[bind.id] = bind;
    return true;
}

bool MacroEngine::removeBind(const std::string& id) {
    std::shared_ptr<std::atomic<bool>> stopFlag;
    std::thread thr;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (binds_.erase(id) == 0) return false;

        if (auto it = stopFlags_.find(id); it != stopFlags_.end()) {
            stopFlag = it->second;
            stopFlags_.erase(it);
        }
        if (auto it = threads_.find(id); it != threads_.end()) {
            thr = std::move(it->second);
            threads_.erase(it);
        }
        heldKeys_.erase(id);
    }

    if (stopFlag) stopFlag->store(true);
    if (thr.joinable()) thr.join();
    return true;
}

std::vector<KeyBind> MacroEngine::getBinds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<KeyBind> out;
    out.reserve(binds_.size());
    for (const auto& [_, b] : binds_) out.push_back(b);
    return out;
}

void MacroEngine::setToggleCallback(ToggleCallback cb) {
    toggleCallback_ = std::move(cb);
}

// ─────────────────────────────────────────────────────────────────
//  Toggle
// ─────────────────────────────────────────────────────────────────
void MacroEngine::toggle() {
    const bool now = !active.load();
    active.store(now);

    if (now) {
        // Activated: kick off firing for any monitored keys the user is
        // already holding (so they don't need to release & re-press).
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& id : heldKeys_) {
            auto it = binds_.find(id);
            if (it != binds_.end() && stopFlags_.count(id) == 0) {
                startFiringLocked(it->second);
            }
        }
    } else {
        stopAllFiring(/*keepHeldKeys=*/true);
    }

    if (toggleCallback_) toggleCallback_(now);
}

// ─────────────────────────────────────────────────────────────────
//  Capture
// ─────────────────────────────────────────────────────────────────
WORD MacroEngine::captureNextKey(int timeoutMs) {
    std::unique_lock<std::mutex> lock(captureMutex_);
    capturedVk_ = 0;
    captureMode_.store(true);

    captureCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
        [this] { return capturedVk_ != 0 || !captureMode_.load(); });

    captureMode_.store(false);
    return capturedVk_;
}

void MacroEngine::cancelCapture() {
    {
        std::lock_guard<std::mutex> lock(captureMutex_);
        captureMode_.store(false);
    }
    captureCv_.notify_all();
}

// ─────────────────────────────────────────────────────────────────
//  Hook callbacks (run on the hook thread — must be quick)
// ─────────────────────────────────────────────────────────────────
void MacroEngine::onKey(WORD vk, bool down, bool injected) {
    if (injected) return;     // skip our own SendInput events

    // Capture mode short-circuits everything else.
    if (down && captureMode_.load()) {
        {
            std::lock_guard<std::mutex> lock(captureMutex_);
            capturedVk_ = vk;
        }
        captureCv_.notify_all();
        return;
    }

    const std::string id = makeKbId(vk);

    // Snapshot toggle key under lock; everything else can be done outside.
    WORD currentToggle;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        currentToggle = toggleVk_;
    }

    if (vk == currentToggle) {
        bool shouldToggle = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (down) {
                if (heldKeys_.insert(id).second) {
                    shouldToggle = true;     // first press, not auto-repeat
                }
            } else {
                heldKeys_.erase(id);
            }
        }
        if (shouldToggle) toggle();
        return;
    }

    // Regular monitored key
    if (down) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!heldKeys_.insert(id).second) return;   // already held → auto-repeat
        auto it = binds_.find(id);
        if (it != binds_.end() && active.load() && stopFlags_.count(id) == 0) {
            startFiringLocked(it->second);
        }
    } else {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            heldKeys_.erase(id);
        }
        stopFiring(id);
    }
}

void MacroEngine::onMouse(int button, bool down, bool injected) {
    if (injected) return;

    const std::string id = makeMouseId(button);

    if (down) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!heldKeys_.insert(id).second) return;
        auto it = binds_.find(id);
        if (it != binds_.end() && active.load() && stopFlags_.count(id) == 0) {
            startFiringLocked(it->second);
        }
    } else {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            heldKeys_.erase(id);
        }
        stopFiring(id);
    }
}

// ─────────────────────────────────────────────────────────────────
//  Firing
// ─────────────────────────────────────────────────────────────────
void MacroEngine::startFiringLocked(const KeyBind& bind) {
    auto stopFlag = std::make_shared<std::atomic<bool>>(false);
    stopFlags_[bind.id] = stopFlag;

    KeyBind copy = bind;
    threads_[bind.id] = std::thread(
        [this, copy = std::move(copy), stopFlag] {
            fireLoop(copy, stopFlag);
        });
}

void MacroEngine::stopFiring(const std::string& id) {
    std::shared_ptr<std::atomic<bool>> stopFlag;
    std::thread thr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (auto it = stopFlags_.find(id); it != stopFlags_.end()) {
            stopFlag = it->second;
            stopFlags_.erase(it);
        }
        if (auto it = threads_.find(id); it != threads_.end()) {
            thr = std::move(it->second);
            threads_.erase(it);
        }
    }
    if (stopFlag) stopFlag->store(true);
    if (thr.joinable()) thr.join();   // bounded wait — fire loop exits in <one cycle>
}

void MacroEngine::stopAllFiring(bool keepHeldKeys) {
    std::vector<std::shared_ptr<std::atomic<bool>>> flags;
    std::vector<std::thread> joinThreads;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& [_, f] : stopFlags_) flags.push_back(f);
        for (auto& [_, t] : threads_)   joinThreads.push_back(std::move(t));
        stopFlags_.clear();
        threads_.clear();
        if (!keepHeldKeys) heldKeys_.clear();
    }
    for (auto& f : flags) f->store(true);
    for (auto& t : joinThreads) {
        if (t.joinable()) t.join();
    }
}

// ─────────────────────────────────────────────────────────────────
//  Per-key firing loop
// ─────────────────────────────────────────────────────────────────
void MacroEngine::fireLoop(KeyBind bind, std::shared_ptr<std::atomic<bool>> stopFlag) {
    constexpr double JITTER_AMOUNT = 0.05;   // ±5 %

    while (!stopFlag->load(std::memory_order_relaxed) &&
           active.load(std::memory_order_relaxed))
    {
        int p_ms = pressMs.load(std::memory_order_relaxed);
        int r_ms = releaseMs.load(std::memory_order_relaxed);
        if (p_ms < 1) p_ms = 1;
        if (r_ms < 1) r_ms = 1;

        // Apply jitter independently to press and release durations.
        // Drifting them slightly out of phase makes the timing pattern
        // look less mechanical to anything sampling our key state.
        const double press_s   = (p_ms / 1000.0) * jitter(JITTER_AMOUNT);
        const double release_s = (r_ms / 1000.0) * jitter(JITTER_AMOUNT);

        // Press
        if (bind.isMouse) InputSimulator::sendMouseButton(bind.mouseButton, true);
        else              InputSimulator::sendKey(bind.scanCode, bind.extended, true);

        preciseSleep(press_s);

        // Release
        if (bind.isMouse) InputSimulator::sendMouseButton(bind.mouseButton, false);
        else              InputSimulator::sendKey(bind.scanCode, bind.extended, false);

        preciseSleep(release_s);
    }

    // Safety net: never leave a key stuck.
    if (bind.isMouse) InputSimulator::sendMouseButton(bind.mouseButton, false);
    else              InputSimulator::sendKey(bind.scanCode, bind.extended, false);
}
