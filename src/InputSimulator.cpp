#include "InputSimulator.h"

void InputSimulator::sendKey(WORD scanCode, bool extended, bool keyDown) {
    INPUT in = {};
    in.type        = INPUT_KEYBOARD;
    in.ki.wVk      = 0;                    // MUST be 0 with KEYEVENTF_SCANCODE
    in.ki.wScan    = scanCode;
    in.ki.dwFlags  = KEYEVENTF_SCANCODE;
    if (extended) in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    if (!keyDown) in.ki.dwFlags |= KEYEVENTF_KEYUP;
    in.ki.time         = 0;
    in.ki.dwExtraInfo  = 0;

    SendInput(1, &in, sizeof(INPUT));
}

void InputSimulator::sendMouseButton(int button, bool keyDown) {
    DWORD flag;
    switch (button) {
        case 0: flag = keyDown ? MOUSEEVENTF_LEFTDOWN   : MOUSEEVENTF_LEFTUP;   break;
        case 1: flag = keyDown ? MOUSEEVENTF_RIGHTDOWN  : MOUSEEVENTF_RIGHTUP;  break;
        case 2: flag = keyDown ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
        default: return;
    }

    INPUT in = {};
    in.type             = INPUT_MOUSE;
    in.mi.dwFlags       = flag;
    in.mi.time          = 0;
    in.mi.dwExtraInfo   = 0;

    SendInput(1, &in, sizeof(INPUT));
}
