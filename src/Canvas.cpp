#include "Canvas.h"

namespace {

Gdiplus::Color toColor(COLORREF c) {
    return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c));
}

// Coordinates come in as double, so that callers can mix in whole pixels
// without casting. GDI+ itself works in float.
Gdiplus::REAL real(double v) { return static_cast<Gdiplus::REAL>(v); }

Gdiplus::RectF toRectF(const RECT& r) {
    return { real(r.left), real(r.top), real(r.right - r.left), real(r.bottom - r.top) };
}

void addRoundRect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, double radius) {
    const Gdiplus::REAL d = std::min({ real(radius * 2), r.Width, r.Height });
    if (d <= 0) {
        path.AddRectangle(r);
        return;
    }
    const Gdiplus::REAL right = r.X + r.Width - d, bottom = r.Y + r.Height - d;
    path.AddArc(r.X,   r.Y,    d, d, 180, 90);
    path.AddArc(right, r.Y,    d, d, 270, 90);
    path.AddArc(right, bottom, d, d,   0, 90);
    path.AddArc(r.X,   bottom, d, d,  90, 90);
    path.CloseFigure();
}

} // namespace

Canvas::Canvas(HDC dc) : dc_(dc), graphics_(dc) {
    graphics_.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    // Puts whole-number coordinates on pixel edges, so straight sides stay sharp.
    graphics_.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    SetBkMode(dc_, TRANSPARENT);
}

void Canvas::fill(const RECT& r, COLORREF color) {
    Gdiplus::SolidBrush brush(toColor(color));
    graphics_.FillRectangle(&brush, static_cast<INT>(r.left), static_cast<INT>(r.top),
                            static_cast<INT>(r.right - r.left), static_cast<INT>(r.bottom - r.top));
}

void Canvas::fillRound(const RECT& r, double radius, COLORREF color) {
    Gdiplus::GraphicsPath path;
    addRoundRect(path, toRectF(r), radius);
    Gdiplus::SolidBrush brush(toColor(color));
    graphics_.FillPath(&brush, &path);
}

// The stroke is drawn inside `r`.
void Canvas::strokeRound(const RECT& r, double radius, double width, COLORREF color) {
    Gdiplus::RectF centre = toRectF(r);
    centre.Inflate(real(-width / 2), real(-width / 2));
    Gdiplus::GraphicsPath path;
    addRoundRect(path, centre, radius - width / 2);
    Gdiplus::Pen pen(toColor(color), real(width));
    graphics_.DrawPath(&pen, &path);
}

void Canvas::fillTopCorner(const RECT& r, double radius, bool left, COLORREF color) {
    const Gdiplus::REAL x1 = real(r.left),  y1 = real(r.top);
    const Gdiplus::REAL x2 = real(r.right), y2 = real(r.bottom);
    const Gdiplus::REAL d  = real(radius * 2);
    Gdiplus::GraphicsPath path;
    if (left) {
        path.AddArc(x1, y1, d, d, 180, 90);
        path.AddLine(x2, y1, x2, y2);
        path.AddLine(x2, y2, x1, y2);
    } else {
        path.AddArc(x2 - d, y1, d, d, 270, 90);
        path.AddLine(x2, y2, x1, y2);
        path.AddLine(x1, y2, x1, y1);
    }
    path.CloseFigure();
    Gdiplus::SolidBrush brush(toColor(color));
    graphics_.FillPath(&brush, &path);
}

void Canvas::circle(double cx, double cy, double radius, COLORREF color) {
    Gdiplus::SolidBrush brush(toColor(color));
    graphics_.FillEllipse(&brush, real(cx - radius), real(cy - radius), real(radius * 2), real(radius * 2));
}

void Canvas::line(double x1, double y1, double x2, double y2, double width, COLORREF color) {
    Gdiplus::Pen pen(toColor(color), real(width));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    graphics_.DrawLine(&pen, real(x1), real(y1), real(x2), real(y2));
}

void Canvas::text(const std::wstring& s, RECT r, HFONT font, COLORREF color, UINT flags) {
    graphics_.Flush(Gdiplus::FlushIntentionSync);
    HGDIOBJ old = SelectObject(dc_, font);
    SetTextColor(dc_, color);
    DrawTextW(dc_, s.c_str(), static_cast<int>(s.size()), &r, flags | DT_NOPREFIX);
    SelectObject(dc_, old);
}

void Canvas::beginClip(const RECT& r) {
    graphics_.SetClip(Gdiplus::Rect(r.left, r.top, r.right - r.left, r.bottom - r.top));
    SaveDC(dc_);
    IntersectClipRect(dc_, r.left, r.top, r.right, r.bottom);
}

void Canvas::endClip() {
    graphics_.Flush(Gdiplus::FlushIntentionSync);
    graphics_.ResetClip();
    RestoreDC(dc_, -1);
}

SIZE measureText(HDC dc, const std::wstring& s, HFONT font) {
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size = {};
    GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &size);
    SelectObject(dc, old);
    return size;
}

int fontAscent(HDC dc, HFONT font) {
    HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    return tm.tmAscent;
}
