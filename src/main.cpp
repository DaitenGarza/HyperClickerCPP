// main.cpp
//
// Console entry point for HyperClickerCPP.
//
//   * Boots the hook + macro engine.
//   * Pre-binds SPACE so the test "hold SPACE → rapid SPACE" works
//     immediately without any setup.
//   * Provides a tiny line-based command shell (help, status, list,
//     on/off, cps, add, addmouse, remove, toggle, quit).
//   * Installs a Windows console-control handler so that Ctrl+C, the
//     window's X button, and shutdown all release stuck keys before
//     the process exits.

#include "ConfigManager.h"
#include "HookManager.h"
#include "InputSimulator.h"
#include "KeyMap.h"
#include "MacroEngine.h"

#include <windows.h>
#include <mmsystem.h>

#include <atomic>
#include <iostream>
#include <sstream>
#include <string>

// ─── Forwarded global so the console handler can shut the engine down
//     without going through main()'s scope.
static MacroEngine* g_engine = nullptr;

// ─── Helpers ─────────────────────────────────────────────────────

static std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last  = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

static void printBanner() {
    std::cout
        << "==============================================================\n"
        << "  HyperClickerCPP v1.0  -  Low-level rapid-fire input macro\n"
        << "==============================================================\n\n";
}

static void printHelp() {
    std::cout
        << "Commands:\n"
        << "  help                    Show this help\n"
        << "  status                  Show current state\n"
        << "  list                    List bound keys\n"
        << "  on  /  off              Manually enable / disable\n"
        << "  cps <1-1000>            Set clicks per second (splits press/release)\n"
        << "  press <1-500>           Set how long each press is held (ms)\n"
        << "  release <1-500>         Set the gap between releases (ms)\n"
        << "  add                     Add a keyboard bind (then press a key)\n"
        << "  addmouse <l|r|m>        Add Left/Right/Middle mouse bind\n"
        << "  remove <id>             Remove a bind  (e.g. remove kb:32)\n"
        << "  toggle                  Change toggle hotkey (then press a key)\n"
        << "  save                    Save settings to hyperclicker.cfg\n"
        << "  quit  /  exit           Exit (saves + releases all keys cleanly)\n"
        << "\n"
        << "Hotkeys are global: they work even when the console is unfocused.\n\n";
}

static void printStatus(MacroEngine& engine) {
    std::cout
        << "  Status:     " << (engine.active.load() ? "ACTIVE" : "inactive") << "\n"
        << "  Press:      " << engine.pressMs.load()   << " ms\n"
        << "  Release:    " << engine.releaseMs.load() << " ms\n"
        << "  ~CPS:       " << engine.getCps()                                 << "\n"
        << "  Toggle key: " << KeyMap::vkToDisplayName(engine.getToggleVk())   << "\n"
        << "  Binds:      " << engine.getBinds().size()                        << "\n";
}

static void printBinds(MacroEngine& engine) {
    const auto binds = engine.getBinds();
    if (binds.empty()) {
        std::cout << "  (no keys bound)\n";
        return;
    }
    for (const auto& b : binds) {
        std::cout << "  " << b.id << "  -  " << b.displayName << "\n";
    }
}

// ─── Console control handler ─────────────────────────────────────
//
// Without this, hitting Ctrl+C or closing the console window kills the
// process with all firing threads still alive — leaving the most-recently
// pressed key stuck "down" until the user releases it physically. The
// handler runs in a separate thread provided by the OS, so it's safe to
// call engine.stop() from here.
static BOOL WINAPI consoleCtrlHandler(DWORD ctrlType) {
    switch (ctrlType) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            if (g_engine) g_engine->stop();
            // Returning TRUE tells Windows we handled it, but for
            // CTRL_CLOSE/LOGOFF/SHUTDOWN the OS terminates us anyway after
            // a short timeout. That's fine — stop() above has already
            // released the keys.
            return TRUE;
        default:
            return FALSE;
    }
}

// ─── Command handlers ────────────────────────────────────────────

static bool handleAdd(MacroEngine& engine) {
    std::cout << "Press the key to bind (5 s timeout)..." << std::flush;
    const WORD vk = engine.captureNextKey(5000);
    std::cout << "\n";
    if (vk == 0) { std::cout << "Cancelled.\n"; return true; }

    if (vk == engine.getToggleVk()) {
        std::cout << "Cannot bind the toggle hotkey ("
                  << KeyMap::vkToDisplayName(vk) << ").\n";
        return true;
    }

    auto bind = KeyBind::makeKeyboard(vk);
    if (engine.addBind(bind)) {
        std::cout << "Bound: " << bind.id << "  (" << bind.displayName << ")\n";
    } else {
        std::cout << "That key is already bound.\n";
    }
    return true;
}

static bool handleAddMouse(MacroEngine& engine, std::istringstream& iss) {
    std::string which;
    iss >> which;
    int btn = -1;
    if      (which == "l" || which == "left")   btn = 0;
    else if (which == "r" || which == "right")  btn = 1;
    else if (which == "m" || which == "middle") btn = 2;
    else {
        std::cout << "Usage: addmouse <l|r|m>\n";
        return true;
    }
    auto bind = KeyBind::makeMouse(btn);
    if (engine.addBind(bind)) {
        std::cout << "Bound: " << bind.id << "  (" << bind.displayName << ")\n";
    } else {
        std::cout << "That mouse button is already bound.\n";
    }
    return true;
}

static bool handleRemove(MacroEngine& engine, std::istringstream& iss) {
    std::string id;
    iss >> id;
    if (id.empty()) { std::cout << "Usage: remove <id>\n"; return true; }
    if (engine.removeBind(id)) std::cout << "Removed " << id << ".\n";
    else                       std::cout << "No bind with id '" << id << "'.\n";
    return true;
}

static bool handleToggleHotkey(MacroEngine& engine) {
    std::cout << "Press new toggle key (5 s timeout)..." << std::flush;
    const WORD vk = engine.captureNextKey(5000);
    std::cout << "\n";
    if (vk == 0) { std::cout << "Cancelled.\n"; return true; }
    engine.setToggleVk(vk);
    std::cout << "Toggle hotkey is now: " << KeyMap::vkToDisplayName(vk) << "\n";
    return true;
}

// ─── Entry point ─────────────────────────────────────────────────

int main() {
    // 1 ms timer resolution → preciseSleep() in MacroEngine becomes ~1 ms
    //                         instead of the default ~15 ms.
    timeBeginPeriod(1);

    MacroEngine engine;
    g_engine = &engine;

    SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);

    engine.setToggleCallback([](bool active) {
        // Hook thread → main thread console.  std::cout is thread-safe
        // for simple output but we add a newline + reprint the prompt
        // so the user's typing isn't visually clobbered.
        std::cout << "\n[" << (active ? "ACTIVATED" : "DEACTIVATED") << "]\n> "
                  << std::flush;
    });

    if (!engine.start()) {
        std::cerr << "FATAL: Failed to install Windows hooks.\n"
                  << "       (Try running this program as Administrator.)\n";
        timeEndPeriod(1);
        return 1;
    }

    // Load previous settings if they exist; otherwise pre-bind SPACE so
    // the basic test from the spec works out of the box.
    const std::string cfgPath = ConfigManager::defaultPath();
    const bool loaded = ConfigManager::load(cfgPath, engine);
    if (!loaded || engine.getBinds().empty()) {
        engine.addBind(KeyBind::makeKeyboard(VK_SPACE));
    }

    printBanner();
    printStatus(engine);
    std::cout << "\nBound keys:\n";
    printBinds(engine);
    std::cout << "\n"
              << "Press F6 to toggle macro on/off (works in any window).\n"
              << "Hold SPACE while active to rapid-fire SPACE input.\n"
              << "Type 'help' for the full command list.\n\n";

    std::string line;
    while (true) {
        std::cout << "> " << std::flush;
        if (!std::getline(std::cin, line)) break;     // EOF (Ctrl+Z, Enter)

        line = trim(line);
        if (line.empty()) continue;

        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;

        if (cmd == "quit" || cmd == "exit") break;
        if (cmd == "help")    { printHelp();           continue; }
        if (cmd == "status")  { printStatus(engine);   continue; }
        if (cmd == "list")    { printBinds(engine);    continue; }
        if (cmd == "on")  { if (!engine.active.load()) engine.toggle(); continue; }
        if (cmd == "off") { if ( engine.active.load()) engine.toggle(); continue; }

        if (cmd == "cps") {
            int n;
            if (!(iss >> n) || n < 1 || n > 1000) {
                std::cout << "Usage: cps <1-1000>\n";
            } else {
                engine.setCps(n);
                std::cout << "CPS ~ " << engine.getCps()
                          << "  (press " << engine.pressMs.load()
                          << " ms / release " << engine.releaseMs.load() << " ms)\n";
            }
            continue;
        }

        if (cmd == "press") {
            int n;
            if (!(iss >> n) || n < 1 || n > 500) {
                std::cout << "Usage: press <1-500>\n";
            } else {
                engine.pressMs.store(n);
                std::cout << "Press = " << n << " ms  (~CPS " << engine.getCps() << ")\n";
            }
            continue;
        }

        if (cmd == "release") {
            int n;
            if (!(iss >> n) || n < 1 || n > 500) {
                std::cout << "Usage: release <1-500>\n";
            } else {
                engine.releaseMs.store(n);
                std::cout << "Release = " << n << " ms  (~CPS " << engine.getCps() << ")\n";
            }
            continue;
        }

        if (cmd == "save") {
            if (ConfigManager::save(cfgPath, engine)) {
                std::cout << "Saved to " << cfgPath << "\n";
            } else {
                std::cout << "Failed to write " << cfgPath << "\n";
            }
            continue;
        }

        if (cmd == "add")      { handleAdd(engine);            continue; }
        if (cmd == "addmouse") { handleAddMouse(engine, iss);  continue; }
        if (cmd == "remove" ||
            cmd == "rm")       { handleRemove(engine, iss);    continue; }
        if (cmd == "toggle")   { handleToggleHotkey(engine);   continue; }

        std::cout << "Unknown command: '" << cmd << "'.  Type 'help'.\n";
    }

    // Graceful path: save, stop (releases held keys, joins firing
    // threads), then tear down the hooks.
    ConfigManager::save(cfgPath, engine);
    engine.stop();
    g_engine = nullptr;
    SetConsoleCtrlHandler(consoleCtrlHandler, FALSE);
    timeEndPeriod(1);
    return 0;
}
