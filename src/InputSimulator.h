// InputSimulator.h
//
// Sends keyboard / mouse input to the OS via SendInput.
//
// All keyboard input goes through the KEYEVENTF_SCANCODE path with
// wVk = 0. This is the closest software approximation to a physical
// keyboard that user-mode code can produce: most apps and games that
// distinguish "real" input from injected events at the message level
// will accept it.

#pragma once

#include <windows.h>

class InputSimulator {
public:
    // Send a keyboard event using SCAN CODES ONLY.
    //   scanCode  : hardware scan code (low byte of MapVirtualKey).
    //   extended  : true for arrow keys, R-Ctrl, R-Alt, NumLock, etc.
    //   keyDown   : true = press, false = release.
    static void sendKey(WORD scanCode, bool extended, bool keyDown);

    // Send a mouse-button event.
    //   button  : 0 = left, 1 = right, 2 = middle
    //   keyDown : true = press, false = release
    static void sendMouseButton(int button, bool keyDown);
};
