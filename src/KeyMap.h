// KeyMap.h
//
// Translates Windows virtual-key codes to / from hardware scan codes
// and human-readable display names.
//
// Why scan codes? See docs/SCANCODES.md.

#pragma once

#include <windows.h>
#include <string>

namespace KeyMap {

// Convert a virtual key code to its hardware scan code.
//
// Wraps MapVirtualKeyW with MAPVK_VK_TO_VSC_EX so left/right modifiers
// resolve to their distinct hardware scan codes (e.g. Right-Shift = 0x36
// instead of generic Shift = 0x2A).
WORD vkToScanCode(WORD vk);

// Returns true if `vk` is part of the "extended" keyboard set, i.e. it
// requires the KEYEVENTF_EXTENDEDKEY flag when sent via SendInput.
//
// Includes: arrow keys, navigation block (Insert/Delete/Home/End/PgUp/PgDn),
//           Right-Ctrl, Right-Alt, Win keys, Apps key, Numpad-/, NumLock,
//           ScrollLock, PrintScreen.
bool isVkExtended(WORD vk);

// Convert a virtual key code to a human-readable label
// (e.g. 0xA0 -> "Left Shift", 0x41 -> "A", 0x75 -> "F6").
std::string vkToDisplayName(WORD vk);

// Convert a mouse button index (0=left, 1=right, 2=middle) to a label.
std::string mouseButtonName(int button);

} // namespace KeyMap
