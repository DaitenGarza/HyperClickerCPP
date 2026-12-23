// main.cpp
//
// Console front end: a small line-based shell over MacroEngine, for scripted
// use or for anyone who would rather not have a window.

#include "ConfigManager.h"
#include "HookManager.h"
#include "InputSimulator.h"
#include "KeyMap.h"
#include "MacroEngine.h"
#include "version.h"

#include <windows.h>
#include <mmsystem.h>

#include <atomic>
#include <iostream>
#include <sstream>
#include <string>

// For consoleCtrlHandler, which Windows calls with no context of ours.
static MacroEngine* g_engine = nullptr;

static std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last  = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

static void printBanner() {
    std::cout
        << "HyperClicker " HC_VERSION "\n\n";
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
        << "  Status:     " << (engine.active.load() ? "on" : "off") << "\n"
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

// Without this, Ctrl+C or closing the console kills the process mid-press and
// leaves that key stuck down until the user taps it. Windows runs the handler
// on its own thread, so calling engine.stop() here is safe.
static BOOL WINAPI consoleCtrlHandler(DWORD ctrlType) {
    switch (ctrlType) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            if (g_engine) g_engine->stop();
            return TRUE;
        default:
            return FALSE;
    }
}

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

int main() {
    // 1 ms timer resolution instead of the default ~15 ms; the firing loop
    // depends on it.
    timeBeginPeriod(1);

    MacroEngine engine;
    g_engine = &engine;

    SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);

    engine.setToggleCallback([](bool active) {
        // Reprint the prompt so the user can carry on typing.
        std::cout << "\n[" << (active ? "on" : "off") << "]\n> "
                  << std::flush;
    });

    if (!engine.start()) {
        std::cerr << "Windows refused the keyboard and mouse hooks.\n"
                  << "Security software can block them. Running as administrator may help.\n";
        timeEndPeriod(1);
        return 1;
    }

    // First run: bind Space so there is something to try.
    const auto cfgPath = ConfigManager::defaultPath();
    if (!ConfigManager::load(cfgPath, engine)) {
        engine.addBind(KeyBind::makeKeyboard(VK_SPACE));
    }

    printBanner();
    printStatus(engine);
    std::cout << "\nBound keys:\n";
    printBinds(engine);
    std::cout << "\nPress " << KeyMap::vkToDisplayName(engine.getToggleVk())
              << " in any window to turn on, then hold a bound key to repeat it.\n"
              << "Type 'help' for the command list.\n\n";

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
                std::cout << "Saved to hyperclicker.cfg, next to the .exe.\n";
            } else {
                std::cout << "Couldn't write hyperclicker.cfg. Is the folder read-only?\n";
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

    ConfigManager::save(cfgPath, engine);
    engine.stop();
    g_engine = nullptr;
    SetConsoleCtrlHandler(consoleCtrlHandler, FALSE);
    timeEndPeriod(1);
    return 0;
}
