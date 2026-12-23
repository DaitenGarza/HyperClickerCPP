// Theme.h
//
// Colours for the window, chosen from the Windows light/dark setting, or from
// the system colours when a high-contrast theme is on.

#pragma once

#include <windows.h>

struct Theme {
    bool     dark;
    COLORREF canvas;    // window background
    COLORREF surface;   // raised areas: status band, keycaps, buttons
    COLORREF line;      // dividers
    COLORREF edge;      // outlines of controls
    COLORREF ink;       // text
    COLORREF muted;     // secondary text
    COLORREF live;      // "on". Only ever a fill, with onLive on top of it
    COLORREF onLive;
    COLORREF alert;     // error text

    static Theme current();
};

// `t` = 0 gives a, 1 gives b.
COLORREF mix(COLORREF a, COLORREF b, double t);

// False when the user has turned off animations in Windows.
bool animationsEnabled();
