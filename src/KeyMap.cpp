#include "KeyMap.h"

#include <unordered_map>
#include <unordered_set>
#include <cstdio>

namespace KeyMap {

WORD vkToScanCode(WORD vk) {
    // MAPVK_VK_TO_VSC_EX (4) preserves the distinction between
    // left/right modifiers. MAPVK_VK_TO_VSC (0) collapses them.
    UINT scan = MapVirtualKeyW(vk, /*MAPVK_VK_TO_VSC_EX*/ 4);
    if (scan == 0) {
        // Some VKs (e.g. browser keys) have no MAPVK_VSC_EX mapping.
        // Fall back to the simple version.
        scan = MapVirtualKeyW(vk, /*MAPVK_VK_TO_VSC*/ 0);
    }
    // The high byte of MAPVK_VK_TO_VSC_EX contains the 0xE0/0xE1 prefix
    // for extended keys; the low byte is the scan code itself.
    return static_cast<WORD>(scan & 0xFF);
}

bool isVkExtended(WORD vk) {
    // UINT keys: VK_* macros are bare hex literals (so int-typed in C++).
    // Using UINT instead of WORD avoids implicit-narrowing warnings at /W4.
    static const std::unordered_set<UINT> extended = {
        VK_RCONTROL, VK_RMENU,
        VK_PRIOR,    VK_NEXT,    VK_END,    VK_HOME,
        VK_LEFT,     VK_UP,      VK_RIGHT,  VK_DOWN,
        VK_INSERT,   VK_DELETE,
        VK_LWIN,     VK_RWIN,    VK_APPS,
        VK_DIVIDE,   VK_NUMLOCK,
        VK_SNAPSHOT,
    };
    return extended.find(vk) != extended.end();
}

std::string vkToDisplayName(WORD vk) {
    static const std::unordered_map<UINT, std::string> names = {
        // Mouse VKs (only used as identifiers, never sent through keyboard SendInput)
        { VK_LBUTTON, "Mouse 1" }, { VK_RBUTTON, "Mouse 2" }, { VK_MBUTTON, "Mouse 3" },
        // Common keys
        { VK_BACK, "Backspace" }, { VK_TAB, "Tab" }, { VK_RETURN, "Enter" },
        { VK_PAUSE, "Pause" }, { VK_CAPITAL, "Caps Lock" }, { VK_ESCAPE, "Escape" },
        { VK_SPACE, "Space" },
        // Modifiers
        { VK_SHIFT, "Shift" }, { VK_CONTROL, "Ctrl" }, { VK_MENU, "Alt" },
        { VK_LSHIFT, "Left Shift" },   { VK_RSHIFT, "Right Shift" },
        { VK_LCONTROL, "Left Ctrl" },  { VK_RCONTROL, "Right Ctrl" },
        { VK_LMENU, "Left Alt" },      { VK_RMENU, "Right Alt" },
        { VK_LWIN, "Left Win" },       { VK_RWIN, "Right Win" }, { VK_APPS, "Menu" },
        // Navigation
        { VK_PRIOR, "Page Up" },   { VK_NEXT,  "Page Down" },
        { VK_END,   "End" },       { VK_HOME,  "Home" },
        { VK_LEFT,  "Left Arrow"}, { VK_UP,    "Up Arrow" },
        { VK_RIGHT, "Right Arrow"},{ VK_DOWN,  "Down Arrow" },
        { VK_INSERT,"Insert" },    { VK_DELETE,"Delete" },
        // Locks
        { VK_NUMLOCK, "Num Lock" }, { VK_SCROLL, "Scroll Lock" },
        { VK_SNAPSHOT, "Print Screen" },
        // F-keys
        { VK_F1,"F1" }, { VK_F2,"F2" }, { VK_F3,"F3" }, { VK_F4,"F4" },
        { VK_F5,"F5" }, { VK_F6,"F6" }, { VK_F7,"F7" }, { VK_F8,"F8" },
        { VK_F9,"F9" }, { VK_F10,"F10" }, { VK_F11,"F11" }, { VK_F12,"F12" },
        // OEM
        { VK_OEM_1, ";" }, { VK_OEM_PLUS, "=" }, { VK_OEM_COMMA, "," },
        { VK_OEM_MINUS, "-" }, { VK_OEM_PERIOD, "." }, { VK_OEM_2, "/" },
        { VK_OEM_3, "`" }, { VK_OEM_4, "[" }, { VK_OEM_5, "\\" },
        { VK_OEM_6, "]" }, { VK_OEM_7, "'" },
    };

    auto it = names.find(vk);
    if (it != names.end()) return it->second;

    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        return "Numpad " + std::to_string(vk - VK_NUMPAD0);
    }
    if (vk == VK_MULTIPLY) return "Numpad *";
    if (vk == VK_ADD)      return "Numpad +";
    if (vk == VK_SUBTRACT) return "Numpad -";
    if (vk == VK_DECIMAL)  return "Numpad .";
    if (vk == VK_DIVIDE)   return "Numpad /";

    char buf[16];
    std::snprintf(buf, sizeof(buf), "Key 0x%02X", vk);
    return buf;
}

std::string mouseButtonName(int button) {
    switch (button) {
        case 0: return "Left Click";
        case 1: return "Right Click";
        case 2: return "Middle Click";
        default: return "Mouse " + std::to_string(button);
    }
}

} // namespace KeyMap
