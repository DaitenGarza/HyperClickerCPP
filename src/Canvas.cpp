#include "Canvas.h"

namespace {

Gdiplus::Color toColor(COLORREF c) {
    return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c));
}

void addRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float radius) {
    const float d = std::min({ radius * 2.0f, w, h });
    if (d <= 0.0f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x,         y,         d, d, 180, 90);
    path.AddArc(x + w - d, y,         d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d,   0, 90);
    path.AddArc(x,         y + h - d, d, d,  90, 90);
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

void Canvas::fillRound(const RECT& r, float radius, COLORREF color) {
    Gdiplus::GraphicsPath path;
    addRoundRect(path, static_cast<float>(r.left), static_cast<float>(r.top),
                 static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top), radius);
    Gdiplus::SolidBrush brush(toColor(color));
    graphics_.FillPath(&brush, &path);
}

// The stroke is drawn inside `r`.
void Canvas::strokeRound(const RECT& r, float radius, float width, COLORREF color) {
    const float half = width / 2.0f;
    Gdiplus::GraphicsPath path;
    addRoundRect(path, r.left + half, r.top + half,
                 r.right - r.left - width, r.bottom - r.top - width, radius - half);
    Gdiplus::Pen pen(toColor(color), width);
    graphics_.DrawPath(&pen, &path);
}

void Canvas::fillTopCorner(const RECT& r, float radius, bool left, COLORREF color) {
    const float x1 = static_cast<float>(r.left),  y1 = static_cast<float>(r.top);
    const float x2 = static_cast<float>(r.right), y2 = static_cast<float>(r.bottom);
    const float d  = radius * 2.0f;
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

void Canvas::circle(float cx, float cy, float radius, COLORREF color) {
    Gdiplus::SolidBrush brush(toColor(color));
    graphics_.FillEllipse(&brush, cx - radius, cy - radius, radius * 2, radius * 2);
}

void Canvas::line(float x1, float y1, float x2, float y2, float width, COLORREF color) {
    Gdiplus::Pen pen(toColor(color), width);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    graphics_.DrawLine(&pen, x1, y1, x2, y2);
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
