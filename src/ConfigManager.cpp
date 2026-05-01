#include "ConfigManager.h"

#include "KeyMap.h"
#include "MacroEngine.h"

#include <windows.h>

#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>

namespace {

// Trim whitespace (including \r from CRLF files) from both ends.
std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last  = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

// Reconstruct a KeyBind from its string id ("kb:<vk>" or "mouse:<n>").
// Returns true on success.
bool bindFromId(const std::string& id, KeyBind& out) {
    if (id.rfind("kb:", 0) == 0) {
        try {
            int vk = std::stoi(id.substr(3));
            if (vk <= 0 || vk > 0xFF) return false;
            out = KeyBind::makeKeyboard(static_cast<WORD>(vk));
            return true;
        } catch (...) { return false; }
    }
    if (id.rfind("mouse:", 0) == 0) {
        try {
            int btn = std::stoi(id.substr(6));
            if (btn < 0 || btn > 2) return false;
            out = KeyBind::makeMouse(btn);
            return true;
        } catch (...) { return false; }
    }
    return false;
}

} // namespace

std::string ConfigManager::defaultPath() {
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string p(exePath);
    auto slash = p.find_last_of("\\/");
    std::string dir = (slash == std::string::npos) ? "." : p.substr(0, slash);
    return dir + "\\hyperclicker.cfg";
}

bool ConfigManager::save(const std::string& path, const MacroEngine& engine) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) return false;

    // Casting away const to call non-const accessors. The methods are
    // pure reads — they only acquire the engine's mutex briefly.
    auto& mut = const_cast<MacroEngine&>(engine);

    f << "# HyperClickerCPP config v1\n";
    f << "press_ms=" << mut.pressMs.load()   << "\n";
    f << "release_ms=" << mut.releaseMs.load() << "\n";
    f << "toggle_vk=" << static_cast<int>(mut.getToggleVk()) << "\n";

    for (const auto& b : mut.getBinds()) {
        f << "bind=" << b.id << "\n";
    }

    return f.good();
}

bool ConfigManager::load(const std::string& path, MacroEngine& engine) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return false;

    std::string line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;

        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;

        const std::string key = trim(line.substr(0, eq));
        const std::string val = trim(line.substr(eq + 1));
        if (key.empty() || val.empty()) continue;

        try {
            if (key == "press_ms") {
                int ms = std::stoi(val);
                if (ms >= 1 && ms <= 500) engine.pressMs.store(ms);
            }
            else if (key == "release_ms") {
                int ms = std::stoi(val);
                if (ms >= 1 && ms <= 500) engine.releaseMs.store(ms);
            }
            else if (key == "cps") {
                // Backwards-compat: older configs may use a CPS knob only.
                engine.setCps(std::stoi(val));
            }
            else if (key == "toggle_vk") {
                int vk = std::stoi(val);
                if (vk > 0 && vk <= 0xFF) {
                    engine.setToggleVk(static_cast<WORD>(vk));
                }
            }
            else if (key == "bind") {
                KeyBind b;
                if (bindFromId(val, b)) engine.addBind(b);
            }
            // Unknown keys: silently skip.
        } catch (...) {
            // std::stoi failure on a malformed line — ignore and move on.
        }
    }
    return true;
}
