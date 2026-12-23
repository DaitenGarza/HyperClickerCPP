// Canvas.h
//
// Drawing helpers over one device context: GDI+ for antialiased shapes, GDI
// for text, which it renders with ClearType like the rest of Windows.

#pragma once

#include <windows.h>
#include <objidl.h>

#include <algorithm>
#include <string>

// gdiplus.h relies on the min/max macros that NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

class Canvas {
public:
    explicit Canvas(HDC dc);

    void fill(const RECT& r, COLORREF color);
    void fillRound(const RECT& r, double radius, COLORREF color);
    void strokeRound(const RECT& r, double radius, double width, COLORREF color);
    // Fills `r` with only its top-left (or top-right) corner rounded.
    void fillTopCorner(const RECT& r, double radius, bool left, COLORREF color);
    void circle(double cx, double cy, double radius, COLORREF color);
    void line(double x1, double y1, double x2, double y2, double width, COLORREF color);

    void text(const std::wstring& s, RECT r, HFONT font, COLORREF color, UINT flags = DT_LEFT);

    // Restricts drawing to `r` until endClip().
    void beginClip(const RECT& r);
    void endClip();

private:
    HDC               dc_;
    Gdiplus::Graphics graphics_;
};

SIZE measureText(HDC dc, const std::wstring& s, HFONT font);
int  fontAscent(HDC dc, HFONT font);
