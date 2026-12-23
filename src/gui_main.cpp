// gui_main.cpp
//
// Native Win32 GUI for HyperClickerCPP. Single file, no external UI
// libraries, statically linked CRT.
//
//   * Uses the same MacroEngine + ConfigManager as the console build.
//   * Custom-painted dark theme (Catppuccin Mocha).
//   * Two sliders for press/release ms; CPS shown as a derived value.
//   * Modal "press any key" dialog for adding binds and changing the
//     toggle hotkey.
//   * Engine state changes (toggle on/off) are marshalled to the UI
//     thread via PostMessage so the hook thread never touches the GUI.

#include <windows.h>
#include <windowsx.h>      // GET_X_LPARAM / GET_Y_LPARAM
#include <commctrl.h>
#include <dwmapi.h>
#include <mmsystem.h>

#include "ConfigManager.h"
#include "KeyMap.h"
#include "MacroEngine.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "winmm.lib")
// Ask Windows for visual-style v6 common controls. Without this, sliders
// and buttons get the Win 95 look even on Windows 11.
#pragma comment(linker, "\"/manifestdependency:type='win32' "                  \
                          "name='Microsoft.Windows.Common-Controls' "          \
                          "version='6.0.0.0' processorArchitecture='*' "       \
                          "publicKeyToken='6595b64144ccf1df' language='*'\"")

// ─── Colors (Catppuccin Mocha) ────────────────────────────────────
static constexpr COLORREF COL_BG       = RGB(0x1E, 0x1E, 0x2E);
static constexpr COLORREF COL_CARD     = RGB(0x31, 0x32, 0x44);
static constexpr COLORREF COL_BTN      = RGB(0x45, 0x47, 0x5A);
static constexpr COLORREF COL_BTN_HV   = RGB(0x58, 0x5B, 0x70);
static constexpr COLORREF COL_BTN_PR   = RGB(0x35, 0x37, 0x4A);
static constexpr COLORREF COL_FG       = RGB(0xCD, 0xD6, 0xF4);
static constexpr COLORREF COL_FG_DIM   = RGB(0x6C, 0x70, 0x86);
static constexpr COLORREF COL_ACCENT   = RGB(0x89, 0xB4, 0xFA);
static constexpr COLORREF COL_GREEN    = RGB(0xA6, 0xE3, 0xA1);
static constexpr COLORREF COL_GREEN_BG = RGB(0x2D, 0x5A, 0x27);
static constexpr COLORREF COL_RED      = RGB(0xF3, 0x8B, 0xA8);
static constexpr COLORREF COL_RED_BG   = RGB(0x5A, 0x27, 0x27);
static constexpr COLORREF COL_YELLOW   = RGB(0xF9, 0xE2, 0xAF);

// ─── Custom window messages (UI thread only) ──────────────────────
static constexpr UINT WM_APP_TOGGLE_STATE = WM_APP + 1;   // wParam: 1=on, 0=off

// ─── Window IDs / IDs for custom widgets ──────────────────────────
enum {
    ID_FIRST = 1000,
    ID_BTN_CHANGE_HK,
    ID_SLIDER_PRESS,
    ID_SLIDER_RELEASE,
    ID_BTN_ADD_KEY,
    ID_BTN_ADD_MOUSE,
    ID_BTN_ACTIVATE,
    ID_KEY_ROW_BASE = 2000,    // key-row remove buttons numbered from here
};

// ─── Globals ──────────────────────────────────────────────────────
static MacroEngine* g_engine     = nullptr;
static HWND         g_hwnd       = nullptr;
static HFONT        g_font       = nullptr;
static HFONT        g_fontBold   = nullptr;
static HFONT        g_fontTitle  = nullptr;
static HFONT        g_fontSmall  = nullptr;
static std::filesystem::path g_cfgPath;

// Captured at window creation; used for layout.
static int g_dpi = 96;
static int dp(int v) { return MulDiv(v, g_dpi, 96); }

// Layout state — recomputed whenever the bind list changes.
struct KeyRowLayout {
    std::string id;
    std::string display;
    bool        isMouse;
    RECT        rowRect;       // background card
    RECT        removeRect;    // remove button
    bool        removeHover  = false;
    bool        removePressed= false;
};
static std::vector<KeyRowLayout> g_keyRows;

// State for the four custom buttons.
struct ButtonState { RECT rect{}; bool hover=false; bool pressed=false; };
static ButtonState g_btnChangeHK;
static ButtonState g_btnAddKey;
static ButtonState g_btnAddMouse;
static ButtonState g_btnActivate;

// Slider state.
struct SliderState {
    RECT rect{};
    int  value = 5;
    int  minV  = 1;
    int  maxV  = 100;
    bool dragging = false;
};
static SliderState g_sliderPress;
static SliderState g_sliderRelease;

// "Press a key" dialog state.
struct CaptureRequest {
    bool  active = false;
    bool  forToggleKey = false;       // false → adding a bind
    HWND  dlg = nullptr;
};
static CaptureRequest g_capture;
static std::thread    g_captureThread;

// ═════════════════════════════════════════════════════════════════
//  Helpers
// ═════════════════════════════════════════════════════════════════

static std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring out(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n);
    return out;
}

static void fillRect(HDC hdc, RECT r, COLORREF c) {
    HBRUSH br = CreateSolidBrush(c);
    FillRect(hdc, &r, br);
    DeleteObject(br);
}

// Rounded rect helper. Roundness is in unscaled px.
static void fillRoundRect(HDC hdc, RECT r, int radius, COLORREF c) {
    HBRUSH br = CreateSolidBrush(c);
    HPEN pen  = CreatePen(PS_NULL, 0, 0);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void drawText(HDC hdc, const std::wstring& s, RECT r, HFONT font,
                     COLORREF color, UINT flags = DT_SINGLELINE | DT_VCENTER) {
    HGDIOBJ old = SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, color);
    DrawTextW(hdc, s.c_str(), (int)s.size(), &r, flags);
    SelectObject(hdc, old);
}

static bool ptInRect(POINT p, const RECT& r) {
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

// ═════════════════════════════════════════════════════════════════
//  Layout
// ═════════════════════════════════════════════════════════════════

// All numbers are in unscaled (96-DPI) pixels — dp() scales at use.
constexpr int WIN_W   = 460;
constexpr int WIN_H   = 700;
constexpr int PAD     = 18;

static void recalcKeyRowLayout() {
    g_keyRows.clear();
    if (!g_engine) return;

    auto binds = g_engine->getBinds();
    int y = 0; // filled in below; rows are positioned in WM_PAINT layout pass
    (void)y;

    for (const auto& b : binds) {
        KeyRowLayout row;
        row.id      = b.id;
        row.display = b.displayName;
        row.isMouse = b.isMouse;
        g_keyRows.push_back(std::move(row));
    }
}

// Compute the row card + remove-button rectangles for the current frame.
// Called from WM_PAINT after we know the area available for the list.
static void layoutKeyRows(int x, int y, int width) {
    const int rowH    = dp(34);
    const int rowGap  = dp(4);
    const int btnSize = dp(24);
    const int btnPad  = dp(6);

    for (auto& row : g_keyRows) {
        row.rowRect    = { x, y, x + width, y + rowH };
        row.removeRect = {
            row.rowRect.right - btnSize - btnPad,
            row.rowRect.top + (rowH - btnSize) / 2,
            row.rowRect.right - btnPad,
            row.rowRect.top + (rowH + btnSize) / 2,
        };
        y += rowH + rowGap;
    }
}

static int  keyRowsTotalHeight() {
    if (g_keyRows.empty()) return dp(40);
    const int rowH   = dp(34);
    const int rowGap = dp(4);
    return (int)g_keyRows.size() * rowH + ((int)g_keyRows.size() - 1) * rowGap;
}

// ═════════════════════════════════════════════════════════════════
//  Slider helpers
// ═════════════════════════════════════════════════════════════════

static int sliderValueAt(const SliderState& s, int x) {
    int w = s.rect.right - s.rect.left;
    if (w <= 0) return s.value;
    int rel = x - s.rect.left;
    if (rel < 0) rel = 0;
    if (rel > w) rel = w;
    return s.minV + (rel * (s.maxV - s.minV) + w / 2) / w;
}

static void drawSlider(HDC hdc, const SliderState& s, COLORREF accent) {
    const int trackH = dp(6);
    RECT track = {
        s.rect.left,
        s.rect.top + (s.rect.bottom - s.rect.top - trackH) / 2,
        s.rect.right,
        s.rect.top + (s.rect.bottom - s.rect.top + trackH) / 2,
    };
    fillRoundRect(hdc, track, dp(3), COL_BTN);

    // Filled portion
    int w = s.rect.right - s.rect.left;
    int filled = (s.value - s.minV) * w / (s.maxV - s.minV);
    RECT fillRect = track;
    fillRect.right = fillRect.left + filled;
    if (fillRect.right > fillRect.left) {
        fillRoundRect(hdc, fillRect, dp(3), accent);
    }

    // Thumb
    int thumbR = dp(8);
    int thumbX = s.rect.left + filled;
    int thumbY = (s.rect.top + s.rect.bottom) / 2;
    RECT thumb = { thumbX - thumbR, thumbY - thumbR,
                   thumbX + thumbR, thumbY + thumbR };
    fillRoundRect(hdc, thumb, thumbR, accent);
}

// ═════════════════════════════════════════════════════════════════
//  Drawing the whole window
// ═════════════════════════════════════════════════════════════════

static std::wstring statusText() {
    if (!g_engine) return L"";
    bool active = g_engine->active.load();
    WORD vk = g_engine->getToggleVk();
    auto hk = toWide(KeyMap::vkToDisplayName(vk));
    return (active ? L"Press " : L"Press ") + hk +
           (active ? L" to deactivate" : L" to activate");
}

static void paintWindow(HWND hwnd, HDC hdc) {
    RECT cr;
    GetClientRect(hwnd, &cr);
    fillRect(hdc, cr, COL_BG);

    int y = dp(PAD);

    // ── Title row ─────────────────────────────────────────────
    {
        RECT title = { dp(PAD), y, cr.right - dp(PAD), y + dp(40) };
        drawText(hdc, L"HYPERCLICKER", title, g_fontTitle, COL_FG);

        // Status pill on the right
        bool on = g_engine->active.load();
        std::wstring badge = on ? L"  ON  " : L"  OFF  ";
        SIZE sz = {};
        HGDIOBJ old = SelectObject(hdc, g_fontBold);
        GetTextExtentPoint32W(hdc, badge.c_str(), (int)badge.size(), &sz);
        SelectObject(hdc, old);
        int padX = dp(10), padY = dp(4);
        RECT pill = {
            title.right - sz.cx - padX * 2,
            title.top + (dp(40) - sz.cy - padY * 2) / 2,
            title.right,
            title.top + (dp(40) + sz.cy + padY * 2) / 2,
        };
        fillRoundRect(hdc, pill, dp(8), on ? COL_GREEN : COL_BTN);
        drawText(hdc, badge, pill, g_fontBold,
                 on ? COL_BG : COL_FG_DIM,
                 DT_SINGLELINE | DT_VCENTER | DT_CENTER);

        y += dp(40) + dp(12);
    }

    // ── Status card ───────────────────────────────────────────
    {
        RECT card = { dp(PAD), y, cr.right - dp(PAD), y + dp(110) };
        fillRoundRect(hdc, card, dp(8), COL_CARD);

        bool on = g_engine->active.load();

        // Big dot
        const int dotSize = dp(40);
        RECT dot = {
            (cr.right - dotSize) / 2,
            card.top + dp(14),
            (cr.right + dotSize) / 2,
            card.top + dp(14) + dotSize,
        };
        SelectObject(hdc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(hdc, on ? COL_GREEN : COL_FG_DIM);
        SelectObject(hdc, GetStockObject(NULL_PEN));
        Ellipse(hdc, dot.left, dot.top, dot.right, dot.bottom);

        RECT txt = card;
        txt.top = card.top + dp(64);
        drawText(hdc, statusText(), txt, g_font,
                 on ? COL_GREEN : COL_FG_DIM,
                 DT_SINGLELINE | DT_VCENTER | DT_CENTER);

        y = card.bottom + dp(10);
    }

    // ── Toggle hotkey card ────────────────────────────────────
    {
        RECT card = { dp(PAD), y, cr.right - dp(PAD), y + dp(74) };
        fillRoundRect(hdc, card, dp(8), COL_CARD);

        RECT lab = { card.left + dp(14), card.top + dp(8),
                     card.right, card.top + dp(28) };
        drawText(hdc, L"Toggle Hotkey", lab, g_fontBold, COL_FG);

        // Hotkey "chip"
        std::wstring hkText = toWide(KeyMap::vkToDisplayName(g_engine->getToggleVk()));
        SIZE sz = {};
        HGDIOBJ old = SelectObject(hdc, g_font);
        GetTextExtentPoint32W(hdc, hkText.c_str(), (int)hkText.size(), &sz);
        SelectObject(hdc, old);
        const int chipPadX = dp(14), chipPadY = dp(4);
        RECT chip = {
            card.left + dp(14),
            card.top + dp(36),
            card.left + dp(14) + sz.cx + chipPadX * 2,
            card.top + dp(36) + sz.cy + chipPadY * 2,
        };
        fillRoundRect(hdc, chip, dp(6), COL_BTN);
        drawText(hdc, hkText, chip, g_font, COL_ACCENT,
                 DT_SINGLELINE | DT_VCENTER | DT_CENTER);

        // Change button
        const int btnW = dp(80), btnH = dp(28);
        g_btnChangeHK.rect = {
            card.right - dp(14) - btnW,
            chip.top,
            card.right - dp(14),
            chip.top + btnH,
        };
        COLORREF bg = g_btnChangeHK.pressed ? COL_BTN_PR :
                      g_btnChangeHK.hover   ? COL_BTN_HV : COL_BTN;
        fillRoundRect(hdc, g_btnChangeHK.rect, dp(6), bg);
        drawText(hdc, L"Change", g_btnChangeHK.rect, g_font, COL_FG,
                 DT_SINGLELINE | DT_VCENTER | DT_CENTER);

        y = card.bottom + dp(10);
    }

    // ── Speed card (two sliders + derived CPS) ────────────────
    {
        RECT card = { dp(PAD), y, cr.right - dp(PAD), y + dp(150) };
        fillRoundRect(hdc, card, dp(8), COL_CARD);

        RECT lab = { card.left + dp(14), card.top + dp(8),
                     card.right, card.top + dp(28) };
        drawText(hdc, L"Click Speed", lab, g_fontBold, COL_FG);

        // CPS readout (right-aligned in header)
        std::wstring cps = L"~" + std::to_wstring(g_engine->getCps()) + L" CPS";
        drawText(hdc, cps, lab, g_font, COL_ACCENT,
                 DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_RIGHT);

        // Press slider
        {
            RECT sublab = { card.left + dp(14), card.top + dp(34),
                            card.right, card.top + dp(52) };
            std::wstring s = L"Press: " + std::to_wstring(g_engine->pressMs.load()) + L" ms";
            drawText(hdc, s, sublab, g_font, COL_FG_DIM);

            g_sliderPress.rect = { card.left + dp(14), card.top + dp(56),
                                   card.right - dp(14), card.top + dp(74) };
            g_sliderPress.value = g_engine->pressMs.load();
            drawSlider(hdc, g_sliderPress, COL_ACCENT);
        }

        // Release slider
        {
            RECT sublab = { card.left + dp(14), card.top + dp(82),
                            card.right, card.top + dp(100) };
            std::wstring s = L"Release: " + std::to_wstring(g_engine->releaseMs.load()) + L" ms";
            drawText(hdc, s, sublab, g_font, COL_FG_DIM);

            g_sliderRelease.rect = { card.left + dp(14), card.top + dp(104),
                                     card.right - dp(14), card.top + dp(122) };
            g_sliderRelease.value = g_engine->releaseMs.load();
            drawSlider(hdc, g_sliderRelease, COL_YELLOW);
        }

        y = card.bottom + dp(10);
    }

    // ── Bound keys section ────────────────────────────────────
    {
        RECT lab = { dp(PAD), y, cr.right - dp(PAD), y + dp(20) };
        drawText(hdc, L"Rapid-Fire Keys", lab, g_fontBold, COL_FG);
        y += dp(24);

        if (g_keyRows.empty()) {
            RECT card = { dp(PAD), y, cr.right - dp(PAD), y + dp(40) };
            fillRoundRect(hdc, card, dp(6), COL_CARD);
            drawText(hdc, L"(none — click + Add Key below)",
                     card, g_font, COL_FG_DIM,
                     DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            y = card.bottom;
        } else {
            layoutKeyRows(dp(PAD), y, cr.right - dp(PAD * 2));
            for (const auto& row : g_keyRows) {
                fillRoundRect(hdc, row.rowRect, dp(6), COL_CARD);

                // Type chip ("KB" / "MS")
                std::wstring chip = row.isMouse ? L"MS" : L"KB";
                COLORREF chipFg   = row.isMouse ? COL_YELLOW : COL_ACCENT;
                RECT chipRect = {
                    row.rowRect.left + dp(8),
                    row.rowRect.top  + dp(7),
                    row.rowRect.left + dp(40),
                    row.rowRect.top  + dp(27),
                };
                fillRoundRect(hdc, chipRect, dp(4), COL_BTN);
                drawText(hdc, chip, chipRect, g_fontSmall, chipFg,
                         DT_SINGLELINE | DT_VCENTER | DT_CENTER);

                // Display name
                RECT name = {
                    chipRect.right + dp(8),
                    row.rowRect.top,
                    row.rowRect.right - dp(36),
                    row.rowRect.bottom,
                };
                drawText(hdc, toWide(row.display), name, g_font, COL_FG);

                // Remove button
                COLORREF bg = row.removePressed ? COL_RED_BG :
                              row.removeHover   ? COL_RED    : COL_CARD;
                COLORREF fg = row.removeHover   ? COL_BG     : COL_RED;
                fillRoundRect(hdc, row.removeRect, dp(4), bg);
                drawText(hdc, L"X", row.removeRect, g_fontBold, fg,
                         DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            }
            y += keyRowsTotalHeight();
        }
        y += dp(10);
    }

    // ── Add Key / Add Mouse buttons ──────────────────────────
    {
        const int btnH = dp(34);
        int half = (cr.right - dp(PAD * 2) - dp(8)) / 2;
        g_btnAddKey.rect   = { dp(PAD),                         y, dp(PAD) + half,                y + btnH };
        g_btnAddMouse.rect = { cr.right - dp(PAD) - half,       y, cr.right - dp(PAD),            y + btnH };

        for (auto* b : { &g_btnAddKey, &g_btnAddMouse }) {
            COLORREF bg = b->pressed ? COL_BTN_PR :
                          b->hover   ? COL_BTN_HV : COL_BTN;
            fillRoundRect(hdc, b->rect, dp(6), bg);
        }
        drawText(hdc, L"+ Add Key",   g_btnAddKey.rect,   g_font, COL_FG,
                 DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        drawText(hdc, L"+ Add Mouse", g_btnAddMouse.rect, g_font, COL_FG,
                 DT_SINGLELINE | DT_VCENTER | DT_CENTER);

        y += btnH + dp(14);
    }

    // ── Big activate button ──────────────────────────────────
    {
        bool on = g_engine->active.load();
        const int btnH = dp(50);
        g_btnActivate.rect = { dp(PAD), y, cr.right - dp(PAD), y + btnH };
        COLORREF baseBg = on ? COL_RED_BG : COL_GREEN_BG;
        COLORREF baseFg = on ? COL_RED    : COL_GREEN;
        COLORREF bg = baseBg;
        if (g_btnActivate.pressed) {
            bg = RGB(GetRValue(baseBg)*4/5, GetGValue(baseBg)*4/5, GetBValue(baseBg)*4/5);
        } else if (g_btnActivate.hover) {
            bg = RGB(GetRValue(baseBg) + (255-GetRValue(baseBg))/8,
                     GetGValue(baseBg) + (255-GetGValue(baseBg))/8,
                     GetBValue(baseBg) + (255-GetBValue(baseBg))/8);
        }
        fillRoundRect(hdc, g_btnActivate.rect, dp(8), bg);
        drawText(hdc, on ? L"DEACTIVATE" : L"ACTIVATE",
                 g_btnActivate.rect, g_fontTitle, baseFg,
                 DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
}

// ═════════════════════════════════════════════════════════════════
//  Capture dialog ("Press a key…")
// ═════════════════════════════════════════════════════════════════

static LRESULT CALLBACK CaptureDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr; GetClientRect(hwnd, &cr);
            fillRect(hdc, cr, COL_BG);
            std::wstring t = g_capture.forToggleKey
                             ? L"Press the new toggle key…"
                             : L"Press any key to bind…";
            drawText(hdc, t, cr, g_fontTitle, COL_FG,
                     DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            g_engine->cancelCapture();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_capture.dlg = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void registerCaptureClass(HINSTANCE hi) {
    static bool done = false;
    if (done) return; done = true;

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc   = CaptureDlgProc;
    wc.hInstance     = hi;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;   // we paint everything ourselves
    wc.lpszClassName = L"HyperClickerCaptureDlg";
    RegisterClassExW(&wc);
}

static void openCaptureDialog(bool forToggleKey) {
    if (g_capture.active) return;
    g_capture.active       = true;
    g_capture.forToggleKey = forToggleKey;

    HINSTANCE hi = GetModuleHandleW(nullptr);
    registerCaptureClass(hi);

    int w = dp(360), h = dp(140);
    RECT pr; GetWindowRect(g_hwnd, &pr);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top  + ((pr.bottom - pr.top) - h) / 2;

    g_capture.dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        L"HyperClickerCaptureDlg",
        forToggleKey ? L"Change Toggle Key" : L"Add Key",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h,
        g_hwnd, nullptr, hi, nullptr);

    // Dark titlebar (best-effort).
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_capture.dlg, /*DWMWA_USE_IMMERSIVE_DARK_MODE*/ 20,
                          &dark, sizeof(dark));

    EnableWindow(g_hwnd, FALSE);
    ShowWindow(g_capture.dlg, SW_SHOW);

    // Worker thread blocks on engine.captureNextKey() and re-enables the
    // main window when done. Using a thread keeps the UI responsive (the
    // dialog can still be closed via X while waiting).
    if (g_captureThread.joinable()) g_captureThread.join();
    g_captureThread = std::thread([forToggleKey] {
        WORD vk = g_engine->captureNextKey(10000);
        // Marshal back to UI thread
        PostMessageW(g_hwnd, WM_APP + 99, vk, forToggleKey ? 1 : 0);
    });
}

static void onCaptureComplete(WORD vk, bool forToggleKey) {
    g_capture.active = false;
    if (g_capture.dlg) {
        DestroyWindow(g_capture.dlg);
        g_capture.dlg = nullptr;
    }
    EnableWindow(g_hwnd, TRUE);
    SetForegroundWindow(g_hwnd);

    if (vk == 0) return;   // cancelled / timeout

    if (forToggleKey) {
        g_engine->setToggleVk(vk);
    } else {
        if (vk == g_engine->getToggleVk()) {
            MessageBoxW(g_hwnd, L"Cannot bind the toggle hotkey.",
                        L"HyperClicker", MB_OK | MB_ICONWARNING);
            return;
        }
        if (!g_engine->addBind(KeyBind::makeKeyboard(vk))) {
            MessageBoxW(g_hwnd, L"That key is already bound.",
                        L"HyperClicker", MB_OK | MB_ICONINFORMATION);
            return;
        }
        recalcKeyRowLayout();
    }

    InvalidateRect(g_hwnd, nullptr, TRUE);
    ConfigManager::save(g_cfgPath, *g_engine);
}

// ═════════════════════════════════════════════════════════════════
//  Mouse-pick popup menu (left / right / middle)
// ═════════════════════════════════════════════════════════════════
static void openMousePicker(POINT screenPt) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Left Click");
    AppendMenuW(m, MF_STRING, 2, L"Right Click");
    AppendMenuW(m, MF_STRING, 3, L"Middle Click");

    int cmd = TrackPopupMenu(
        m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN,
        screenPt.x, screenPt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd < 1 || cmd > 3) return;

    int btn = cmd - 1;
    if (!g_engine->addBind(KeyBind::makeMouse(btn))) {
        MessageBoxW(g_hwnd, L"That mouse button is already bound.",
                    L"HyperClicker", MB_OK | MB_ICONINFORMATION);
        return;
    }
    recalcKeyRowLayout();
    InvalidateRect(g_hwnd, nullptr, TRUE);
    ConfigManager::save(g_cfgPath, *g_engine);
}

// ═════════════════════════════════════════════════════════════════
//  Hit testing
// ═════════════════════════════════════════════════════════════════
static int hitTestKeyRow(POINT p, bool& removeHit) {
    removeHit = false;
    for (size_t i = 0; i < g_keyRows.size(); ++i) {
        if (ptInRect(p, g_keyRows[i].removeRect)) { removeHit = true; return (int)i; }
        if (ptInRect(p, g_keyRows[i].rowRect))    { return (int)i; }
    }
    return -1;
}

// ═════════════════════════════════════════════════════════════════
//  WndProc
// ═════════════════════════════════════════════════════════════════

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static bool draggingPress = false;
    static bool draggingRelease = false;

    auto invalidate = [&] { InvalidateRect(hwnd, nullptr, FALSE); };

    switch (msg) {
        case WM_CREATE: {
            // Dark titlebar — Windows 10 1903+
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, /*DWMWA_USE_IMMERSIVE_DARK_MODE*/ 20,
                                  &dark, sizeof(dark));
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;   // we paint the entire client area in WM_PAINT

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            // Draw to a memory DC to avoid flicker.
            HDC mem = CreateCompatibleDC(hdc);
            RECT cr; GetClientRect(hwnd, &cr);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, cr.right, cr.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            paintWindow(hwnd, mem);
            BitBlt(hdc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            bool dirty = false;

            // Slider drag
            if (draggingPress) {
                int v = sliderValueAt(g_sliderPress, p.x);
                g_engine->pressMs.store(v);
                dirty = true;
            }
            if (draggingRelease) {
                int v = sliderValueAt(g_sliderRelease, p.x);
                g_engine->releaseMs.store(v);
                dirty = true;
            }

            // Button hover
            for (auto* b : { &g_btnChangeHK, &g_btnAddKey, &g_btnAddMouse, &g_btnActivate }) {
                bool h = ptInRect(p, b->rect);
                if (h != b->hover) { b->hover = h; dirty = true; }
            }
            for (auto& row : g_keyRows) {
                bool h = ptInRect(p, row.removeRect);
                if (h != row.removeHover) { row.removeHover = h; dirty = true; }
            }
            if (dirty) invalidate();

            // Track-leave so hover clears when mouse exits.
            TRACKMOUSEEVENT tm = { sizeof(tm), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tm);
            return 0;
        }

        case WM_MOUSELEAVE: {
            for (auto* b : { &g_btnChangeHK, &g_btnAddKey, &g_btnAddMouse, &g_btnActivate }) {
                b->hover = false;
            }
            for (auto& row : g_keyRows) row.removeHover = false;
            invalidate();
            return 0;
        }

        case WM_LBUTTONDOWN: {
            POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            SetCapture(hwnd);

            if (ptInRect(p, g_sliderPress.rect)) {
                draggingPress = true;
                int v = sliderValueAt(g_sliderPress, p.x);
                g_engine->pressMs.store(v);
                invalidate();
                return 0;
            }
            if (ptInRect(p, g_sliderRelease.rect)) {
                draggingRelease = true;
                int v = sliderValueAt(g_sliderRelease, p.x);
                g_engine->releaseMs.store(v);
                invalidate();
                return 0;
            }

            for (auto* b : { &g_btnChangeHK, &g_btnAddKey, &g_btnAddMouse, &g_btnActivate }) {
                if (ptInRect(p, b->rect)) { b->pressed = true; invalidate(); return 0; }
            }

            bool removeHit;
            int row = hitTestKeyRow(p, removeHit);
            if (row >= 0 && removeHit) {
                g_keyRows[row].removePressed = true;
                invalidate();
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ReleaseCapture();

            bool changedTiming = draggingPress || draggingRelease;
            draggingPress = draggingRelease = false;

            // Button click handling — fires only if release is over the
            // same button that was pressed.
            auto handleBtn = [&](ButtonState& b, std::function<void()> action) {
                bool wasPressed = b.pressed;
                b.pressed = false;
                if (wasPressed && ptInRect(p, b.rect)) action();
            };
            handleBtn(g_btnChangeHK, [] { openCaptureDialog(/*forToggleKey=*/true); });
            handleBtn(g_btnAddKey,   [] { openCaptureDialog(/*forToggleKey=*/false); });
            handleBtn(g_btnAddMouse, [&] {
                POINT s = { g_btnAddMouse.rect.left, g_btnAddMouse.rect.bottom };
                ClientToScreen(hwnd, &s);
                openMousePicker(s);
            });
            handleBtn(g_btnActivate, [] { g_engine->toggle(); });

            // Remove-key buttons
            for (size_t i = 0; i < g_keyRows.size(); ++i) {
                auto& row = g_keyRows[i];
                bool was = row.removePressed;
                row.removePressed = false;
                if (was && ptInRect(p, row.removeRect)) {
                    g_engine->removeBind(row.id);
                    recalcKeyRowLayout();
                    ConfigManager::save(g_cfgPath, *g_engine);
                    break;   // iterator invalidated
                }
            }

            if (changedTiming) ConfigManager::save(g_cfgPath, *g_engine);
            invalidate();
            return 0;
        }

        case WM_APP_TOGGLE_STATE:
            // Engine fired the toggle from the hook thread. Just repaint.
            invalidate();
            return 0;

        case WM_APP + 99:    // capture worker finished
            onCaptureComplete(static_cast<WORD>(wp), lp != 0);
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ═════════════════════════════════════════════════════════════════
//  WinMain
// ═════════════════════════════════════════════════════════════════

static HFONT makeFont(int pt, int weight) {
    LOGFONTW lf = {};
    lf.lfHeight = -MulDiv(pt, g_dpi, 72);
    lf.lfWeight = weight;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Segoe UI");
    return CreateFontIndirectW(&lf);
}

int APIENTRY wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR, int nShow) {
    timeBeginPeriod(1);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    MacroEngine engine;
    g_engine = &engine;
    g_cfgPath = ConfigManager::defaultPath();

    if (!engine.start()) {
        MessageBoxW(nullptr,
            L"Failed to install Windows hooks.\n"
            L"Try running as Administrator.",
            L"HyperClicker — Fatal", MB_OK | MB_ICONERROR);
        return 1;
    }

    if (!ConfigManager::load(g_cfgPath, engine) || engine.getBinds().empty()) {
        engine.addBind(KeyBind::makeKeyboard(VK_SPACE));
    }

    // Engine notifies the UI thread on toggle changes.
    engine.setToggleCallback([](bool /*active*/) {
        if (g_hwnd) PostMessageW(g_hwnd, WM_APP_TOGGLE_STATE, 0, 0);
    });

    // ── Register & create the main window ─────────────────────
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hi;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"HyperClickerWnd";
    RegisterClassExW(&wc);

    HDC sc = GetDC(nullptr);
    g_dpi = GetDeviceCaps(sc, LOGPIXELSX);
    ReleaseDC(nullptr, sc);

    g_font      = makeFont(11, FW_NORMAL);
    g_fontBold  = makeFont(11, FW_BOLD);
    g_fontTitle = makeFont(18, FW_BOLD);
    g_fontSmall = makeFont(8,  FW_BOLD);

    DWORD style   = WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    RECT  ad      = { 0, 0, dp(WIN_W), dp(WIN_H) };
    AdjustWindowRect(&ad, style, FALSE);
    int   ww      = ad.right - ad.left;
    int   wh      = ad.bottom - ad.top;
    int   sx      = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2;
    int   sy      = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;

    g_hwnd = CreateWindowExW(0, L"HyperClickerWnd", L"HyperClicker",
                             style, sx, sy, ww, wh,
                             nullptr, nullptr, hi, nullptr);
    if (!g_hwnd) return 1;

    recalcKeyRowLayout();
    ShowWindow(g_hwnd, nShow);
    UpdateWindow(g_hwnd);

    // ── Message pump ──────────────────────────────────────────
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_captureThread.joinable()) g_captureThread.join();

    ConfigManager::save(g_cfgPath, engine);
    engine.stop();

    if (g_font)      DeleteObject(g_font);
    if (g_fontBold)  DeleteObject(g_fontBold);
    if (g_fontTitle) DeleteObject(g_fontTitle);
    if (g_fontSmall) DeleteObject(g_fontSmall);

    timeEndPeriod(1);
    return (int)msg.wParam;
}
