# Why HyperClicker sends scan codes

Windows describes a key in two ways. A *virtual key* says what the key means (`VK_SPACE`). A *scan code* says which physical key on the keyboard was pressed (`0x39`). Ordinary apps read virtual keys. Many games read scan codes, through DirectInput or Raw Input, and ignore a simulated press that doesn't have one.

HyperClicker sends the scan code alone and lets Windows work out the virtual key, as it does for a real keyboard:

```cpp
INPUT in = {};
in.type       = INPUT_KEYBOARD;
in.ki.wVk     = 0;                     // must be 0 with KEYEVENTF_SCANCODE
in.ki.wScan   = scanCode;
in.ki.dwFlags = KEYEVENTF_SCANCODE;
if (extended) in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
if (!keyDown) in.ki.dwFlags |= KEYEVENTF_KEYUP;
SendInput(1, &in, sizeof(INPUT));
```

Two details matter.

**Left and right modifiers.** `MapVirtualKeyW` is called with `MAPVK_VK_TO_VSC_EX`. The older `MAPVK_VK_TO_VSC` can't tell Right Shift (`0x36`) from Left Shift (`0x2A`).

**Extended keys.** Some keys share a scan code and differ only by an `0xE0` prefix. Up Arrow and Numpad 8 are both `0x48`, for example. `KEYEVENTF_EXTENDEDKEY` adds the prefix. It is needed for the arrow keys, Insert, Delete, Home, End, Page Up, Page Down, Right Ctrl, Right Alt, the Windows and Menu keys, Num Lock, Print Screen and Numpad `/`.

## What this doesn't do

Windows sets the `LLKHF_INJECTED` flag on everything sent with `SendInput`, and any program with a low-level keyboard hook can read it. Scan codes help with compatibility. They don't disguise the input as a real keyboard, and HyperClicker doesn't try to.
