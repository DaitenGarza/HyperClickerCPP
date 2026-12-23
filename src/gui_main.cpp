// gui_main.cpp
//
// The HyperClicker window.
//
// Everything is drawn by hand on one window. layout() decides where things go
// and records the interactive ones as Controls; paint(), the mouse and the
// keyboard all work from that list.
//
// Engine callbacks arrive on the hook thread. They only post a message, and
// the UI thread reads the engine's state when it gets there.

#include "Canvas.h"
#include "ConfigManager.h"
#include "KeyMap.h"
#include "MacroEngine.h"
#include "Theme.h"
#include "resource.h"

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr UINT WM_APP_ENGINE_CHANGED = WM_APP + 1;
constexpr UINT WM_APP_KEY_CAPTURED   = WM_APP + 2;   // wParam: vk, lParam: capture number

constexpr UINT_PTR TIMER_ANIMATE = 1;
constexpr UINT_PTR TIMER_SAVE    = 2;

constexpr ULONGLONG SWITCH_MS     = 180;
constexpr UINT      SAVE_DELAY_MS = 400;

// Sizes are in 96-DPI pixels; App::px() scales them. Spacing steps by 4 or 8.
constexpr int WIDTH      = 440;
constexpr int MARGIN     = 24;
constexpr int CAP_HEIGHT = 36;
constexpr int CAP_GAP    = 8;
constexpr int MAX_CAP_ROWS = 6;

enum class Part {
    None, Switch, PressSlider, ReleaseSlider, Cap, CapRemove, Add,
    PickLeft, PickRight, PickMiddle, CancelCapture, ChangeToggle,
};

struct Target {
    Part        part = Part::None;
    std::string bindId;            // Cap and CapRemove only

    bool operator==(const Target& o) const { return part == o.part && bindId == o.bindId; }
    bool operator!=(const Target& o) const { return !(*this == o); }
};

struct Control {
    Target target;
    RECT   rect;
    bool   focusable = true;
};

enum class Capture { None, Bind, Toggle };

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::wstring formatMs(int ms) {
    return ms >= 1000 && ms % 1000 == 0 ? std::to_wstring(ms / 1000) + L" s"
                                        : std::to_wstring(ms) + L" ms";
}

// Whole numbers from 10 up; one decimal below that, where it matters.
std::wstring formatRate(double perSecond) {
    const long tenths = std::lround(perSecond * 10.0);
    if (tenths >= 100) return std::to_wstring(std::lround(perSecond));
    std::wstring out = std::to_wstring(tenths / 10);
    if (tenths % 10) out += L"." + std::to_wstring(tenths % 10);
    return out;
}

int  widthOf(const RECT& r)  { return r.right - r.left; }
int  heightOf(const RECT& r) { return r.bottom - r.top; }
bool contains(const RECT& r, POINT p) { return PtInRect(&r, p) != FALSE; }

RECT inset(const RECT& r, int by) {
    return { r.left + by, r.top + by, r.right - by, r.bottom - by };
}

// Slider position (0..1) <-> milliseconds. Logarithmic, because 5 ms against
// 10 ms matters far more than 400 against 405.
double msToPosition(int ms) {
    return std::log(static_cast<double>(ms)) / std::log(static_cast<double>(MacroEngine::MAX_MS));
}
int positionToMs(double pos) {
    const double ms = std::exp(std::clamp(pos, 0.0, 1.0) * std::log(static_cast<double>(MacroEngine::MAX_MS)));
    return std::clamp(static_cast<int>(std::lround(ms)), MacroEngine::MIN_MS, MacroEngine::MAX_MS);
}

class App {
public:
    bool init(HINSTANCE instance, int show);
    int  run();

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);

    int  px(int v) const { return MulDiv(v, dpi_, 96); }
    void createFonts();
    void destroyFonts();
    void applyTheme();

    void layout();
    int  layoutCaps(HDC dc, int top);
    int  layoutCapturePanel(int top, bool withMouseButtons);
    void layoutToggleRow(HDC dc, int top);
    void fitWindow();
    void scrollCapsTo(int offset);

    void paint(HDC dc);
    void paintBand(Canvas& c);
    void paintRate(Canvas& c, HDC dc);
    void paintTrace(Canvas& c);
    void paintSlider(Canvas& c, const Target& target, const std::wstring& label, int ms);
    void paintCaps(Canvas& c);
    void paintCap(Canvas& c, const KeyBind& bind);
    void paintCapturePanel(Canvas& c);
    void paintToggleRow(Canvas& c);
    void paintKeycap(Canvas& c, const RECT& r, bool live);
    void paintButton(Canvas& c, const Target& target, const std::wstring& label, bool enabled = true);
    void paintMouseGlyph(Canvas& c, int x, int cy, int button, COLORREF color);
    void paintFocus(Canvas& c, const Target& target, const RECT& r, float radius, COLORREF color);

    const Control* find(const Target& target) const;
    Target hitTest(POINT p) const;
    void setHot(const Target& target);
    void moveFocus(int step);
    void activate(const Target& target);
    bool onKeyDown(WPARAM vk, LPARAM lp);
    void dragSlider(int x);
    void nudgeSlider(int delta);

    void beginCapture(Capture mode);
    void endCapture();
    void onCaptured(WORD vk);
    void addBind(const KeyBind& bind);
    void removeBind(std::string id);
    bool hasBind(const std::string& id) const;

    void onEngineChanged();
    void tickAnimation();
    void scheduleSave();
    void save();
    void changed() { layout(); InvalidateRect(hwnd_, nullptr, FALSE); }
    void repaint() { InvalidateRect(hwnd_, nullptr, FALSE); }

    MacroEngine           engine_;
    std::filesystem::path configPath_;
    bool                  saveFailed_ = false;

    HWND  hwnd_ = nullptr;
    int   dpi_  = 96;
    Theme theme_{};
    HFONT body_ = nullptr, strong_ = nullptr, small_ = nullptr, title_ = nullptr, rate_ = nullptr;

    // Engine state as last seen by the UI thread.
    std::vector<KeyBind>     binds_;
    std::vector<std::string> firing_;
    bool                     on_ = false;

    // The switch, from 0 (off) to 1 (on).
    double    switchPos_   = 0.0;
    double    switchFrom_  = 0.0;
    ULONGLONG switchStart_ = 0;

    // Layout results.
    std::vector<Control> controls_;
    RECT band_{}, rateRow_{}, trace_{}, axis_{}, keysHeading_{}, capsView_{},
         panel_{}, toggleRow_{}, toggleCap_{}, notice_{};
    int  rule1_ = 0, rule2_ = 0, height_ = 0;
    int  capsScroll_ = 0, capsContent_ = 0;

    // Interaction.
    Target hot_, pressed_, focus_{ Part::Switch, {} };
    bool   showFocus_     = false;
    bool   trackingLeave_ = false;

    Capture      capture_       = Capture::None;
    int          captureNumber_ = 0;
    std::wstring captureError_;
    bool         ignoreKeysUntilUp_ = false;
};

// Setup

bool App::init(HINSTANCE instance, int show) {
    engine_.setToggleCallback([this](bool) { PostMessageW(hwnd_, WM_APP_ENGINE_CHANGED, 0, 0); });
    engine_.setFiringCallback([this] { PostMessageW(hwnd_, WM_APP_ENGINE_CHANGED, 0, 0); });

    // First run: bind Space so there is something to try.
    configPath_ = ConfigManager::defaultPath();
    if (!ConfigManager::load(configPath_, engine_)) {
        engine_.addBind(KeyBind::makeKeyboard(VK_SPACE));
    }
    binds_ = engine_.getBinds();

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = &App::wndProc;
    wc.hInstance     = instance;
    wc.hIcon         = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"HyperClickerWnd";
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(0, wc.lpszClassName, L"HyperClicker",
                            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                            CW_USEDEFAULT, CW_USEDEFAULT, WIDTH, WIDTH,
                            nullptr, nullptr, instance, this);
    if (!hwnd_) return false;

    dpi_ = static_cast<int>(GetDpiForWindow(hwnd_));
    createFonts();
    applyTheme();
    layout();

    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
    RECT wr;
    GetWindowRect(hwnd_, &wr);
    SetWindowPos(hwnd_, nullptr,
                 (mi.rcWork.left + mi.rcWork.right - widthOf(wr)) / 2,
                 std::max(mi.rcWork.top, (mi.rcWork.top + mi.rcWork.bottom - heightOf(wr)) / 2),
                 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    if (!engine_.start()) {
        MessageBoxW(hwnd_,
                    L"Windows refused the keyboard and mouse hooks HyperClicker relies on.\n\n"
                    L"Security software can block them. Running HyperClicker as administrator may help.",
                    L"HyperClicker can't start", MB_OK | MB_ICONERROR);
        return false;
    }

    ShowWindow(hwnd_, show);
    return true;
}

int App::run() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    engine_.stop();
    destroyFonts();
    return static_cast<int>(msg.wParam);
}

void App::createFonts() {
    auto make = [this](int size, const wchar_t* face) {
        LOGFONTW lf = {};
        lf.lfHeight  = -px(size);
        lf.lfWeight  = FW_NORMAL;
        lf.lfQuality = CLEARTYPE_QUALITY;
        lstrcpynW(lf.lfFaceName, face, LF_FACESIZE);
        return CreateFontIndirectW(&lf);
    };
    destroyFonts();
    body_   = make(14, L"Segoe UI");
    strong_ = make(14, L"Segoe UI Semibold");
    small_  = make(12, L"Segoe UI");
    title_  = make(28, L"Segoe UI Semibold");
    rate_   = make(40, L"Segoe UI Semibold");
}

void App::destroyFonts() {
    for (HFONT* font : { &body_, &strong_, &small_, &title_, &rate_ }) {
        if (*font) DeleteObject(*font);
        *font = nullptr;
    }
}

void App::applyTheme() {
    theme_ = Theme::current();
    const BOOL dark = theme_.dark;
    DwmSetWindowAttribute(hwnd_, /*DWMWA_USE_IMMERSIVE_DARK_MODE*/ 20, &dark, sizeof(dark));
    repaint();
}

// Layout

void App::layout() {
    HDC dc = GetDC(hwnd_);
    const int left = px(MARGIN), right = px(WIDTH - MARGIN);
    controls_.clear();

    band_ = { 0, 0, px(WIDTH), px(96) };
    const int mid = band_.bottom / 2;
    controls_.push_back({ { Part::Switch, {} }, { right - px(56), mid - px(16), right, mid + px(16) } });

    int y = band_.bottom + px(16);
    rateRow_ = { left, y, right, y + px(52) };
    y = rateRow_.bottom + px(8);
    trace_ = { left, y, right, y + px(40) };
    y = trace_.bottom + px(4);
    axis_ = { left, y, right, y + px(16) };
    y = axis_.bottom + px(12);

    const int trackLeft = left + px(76), trackRight = right - px(68);
    for (Part part : { Part::PressSlider, Part::ReleaseSlider }) {
        controls_.push_back({ { part, {} }, { trackLeft, y, trackRight, y + px(36) } });
        y += px(36);
    }

    rule1_ = y + px(16);
    y = rule1_ + px(16);

    keysHeading_ = { left, y, right, y + px(20) };
    y = keysHeading_.bottom + px(12);
    if (binds_.empty()) y += px(28);   // room for the hint
    y = layoutCaps(dc, y);
    if (capture_ == Capture::Bind) y = layoutCapturePanel(y + px(12), true);

    rule2_ = y + px(20);
    y = rule2_ + px(12);
    layoutToggleRow(dc, y);
    y = toggleRow_.bottom;
    if (capture_ == Capture::Toggle) y = layoutCapturePanel(y + px(12), false);

    notice_ = {};
    if (saveFailed_) {
        notice_ = { left, y + px(12), right, y + px(12 + 40) };
        y = notice_.bottom;
    }
    height_ = y + px(16);

    ReleaseDC(hwnd_, dc);
    if (!find(focus_)) focus_ = { Part::Switch, {} };
    fitWindow();
}

// Lays keycaps out left to right, wrapping, with "Add" last. Past a certain
// number of rows the area stops growing and scrolls. Returns its bottom edge.
int App::layoutCaps(HDC dc, int top) {
    const int left = px(MARGIN), right = px(WIDTH - MARGIN);
    const int capH = px(CAP_HEIGHT), gap = px(CAP_GAP), rowStep = capH + gap;
    int x = left, row = 0;

    auto place = [&](int width) {
        width = std::min(width, right - left);
        if (x > left && x + width > right) { x = left; ++row; }
        const RECT r = { x, top + row * rowStep, x + width, top + row * rowStep + capH };
        x += width + gap;
        return r;
    };

    std::vector<Control> caps;
    for (const auto& bind : binds_) {
        const int glyph = bind.isMouse ? px(20) : 0;
        const int label = measureText(dc, widen(bind.displayName), body_).cx;
        const RECT r = place(px(14) + glyph + label + px(32));
        // The remove button comes first so that it wins the hit test.
        caps.push_back({ { Part::CapRemove, bind.id }, { r.right - px(32), r.top, r.right, r.bottom }, false });
        caps.push_back({ { Part::Cap, bind.id }, r });
    }
    const int addWidth = px(34) + measureText(dc, L"Add", body_).cx + px(16);
    caps.push_back({ { Part::Add, {} }, place(addWidth) });

    // Show as many rows as the screen has room for.
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
    const int belowCaps = px(260);   // capture panel, toggle row, title bar
    const int fits      = (heightOf(mi.rcWork) - top - belowCaps) / rowStep;
    const int visible   = std::min(row + 1, std::clamp(fits, 1, MAX_CAP_ROWS));

    capsContent_ = (row + 1) * rowStep - gap;
    capsView_    = { left, top, right, top + visible * rowStep - gap };
    capsScroll_  = std::clamp(capsScroll_, 0, std::max(0, capsContent_ - heightOf(capsView_)));

    for (auto& control : caps) {
        OffsetRect(&control.rect, 0, -capsScroll_);
        controls_.push_back(std::move(control));
    }
    return capsView_.bottom;
}

int App::layoutCapturePanel(int top, bool withMouseButtons) {
    const int left = px(MARGIN), right = px(WIDTH - MARGIN), pad = px(16);
    panel_ = { left, top, right, top + px(withMouseButtons ? 124 : 76) };

    const int cancelWidth = px(104);
    controls_.push_back({ { Part::CancelCapture, {} },
        { right - pad - cancelWidth, top + pad, right - pad, top + pad + px(32) } });

    if (withMouseButtons) {
        const int gap = px(CAP_GAP), width = (right - left - 2 * pad - 2 * gap) / 3;
        int x = left + pad;
        for (int button = 0; button < 3; ++button) {
            const Part part = static_cast<Part>(static_cast<int>(Part::PickLeft) + button);
            const bool free = !hasBind(KeyBind::makeMouse(button).id);
            controls_.push_back({ { part, {} },
                { x, panel_.bottom - pad - px(CAP_HEIGHT), x + width, panel_.bottom - pad }, free });
            x += width + gap;
        }
    }
    return panel_.bottom;
}

void App::layoutToggleRow(HDC dc, int top) {
    const int right = px(WIDTH - MARGIN), capH = px(CAP_HEIGHT);
    toggleRow_ = { px(MARGIN), top, right, top + capH };

    const RECT change = { right - px(84), top, right, top + capH };
    controls_.push_back({ { Part::ChangeToggle, {} }, change });

    const int label = measureText(dc, widen(KeyMap::vkToDisplayName(engine_.getToggleVk())), body_).cx;
    toggleCap_ = { change.left - px(8) - label - px(28), top, change.left - px(8), top + capH };
}

// Sizes the window to its content, keeping it on screen.
void App::fitWindow() {
    RECT want = { 0, 0, px(WIDTH), height_ };
    AdjustWindowRectExForDpi(&want, GetWindowLongW(hwnd_, GWL_STYLE), FALSE, 0, dpi_);

    RECT now;
    GetWindowRect(hwnd_, &now);
    if (widthOf(now) == widthOf(want) && heightOf(now) == heightOf(want)) return;

    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
    int top = now.top;
    if (now.bottom <= mi.rcWork.bottom && top + heightOf(want) > mi.rcWork.bottom) {
        top = std::max(mi.rcWork.top, mi.rcWork.bottom - heightOf(want));
    }
    SetWindowPos(hwnd_, nullptr, now.left, top, widthOf(want), heightOf(want),
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

void App::scrollCapsTo(int offset) {
    offset = std::clamp(offset, 0, capsContent_ - heightOf(capsView_));
    if (offset == capsScroll_) return;
    capsScroll_ = offset;
    changed();
}

// Painting

void App::paint(HDC dc) {
    Canvas c(dc);
    c.fill({ 0, 0, px(WIDTH), height_ }, theme_.canvas);

    paintBand(c);
    paintRate(c, dc);
    paintTrace(c);
    paintSlider(c, { Part::PressSlider, {} },   L"Key down", engine_.pressMs.load());
    paintSlider(c, { Part::ReleaseSlider, {} }, L"Key up",   engine_.releaseMs.load());

    c.fill({ px(MARGIN), rule1_, px(WIDTH - MARGIN), rule1_ + px(1) }, theme_.line);
    paintCaps(c);

    c.fill({ px(MARGIN), rule2_, px(WIDTH - MARGIN), rule2_ + px(1) }, theme_.line);
    paintToggleRow(c);

    if (capture_ != Capture::None) paintCapturePanel(c);
    if (saveFailed_) {
        c.text(L"Couldn't save your settings. Move HyperClicker to a folder you can write to.",
               notice_, body_, theme_.alert, DT_WORDBREAK);
    }
}

void App::paintBand(Canvas& c) {
    const COLORREF ink = mix(theme_.ink, theme_.onLive, switchPos_);
    c.fill(band_, mix(theme_.surface, theme_.live, switchPos_));

    std::wstring detail;
    if (!on_) {
        detail = L"Press " + widen(KeyMap::vkToDisplayName(engine_.getToggleVk())) + L" to turn on";
    } else if (binds_.empty()) {
        detail = L"Add a key below to get started";
    } else if (firing_.empty()) {
        detail = L"Hold a key below to repeat it";
    } else {
        for (const auto& bind : binds_) {
            if (std::find(firing_.begin(), firing_.end(), bind.id) == firing_.end()) continue;
            detail += (detail.empty() ? L"Repeating " : L", ") + widen(bind.displayName);
        }
    }

    const int left = px(MARGIN), right = px(WIDTH - MARGIN - 56 - 16);
    c.text(on_ ? L"On" : L"Off", { left, px(16), right, px(16 + 38) }, title_, ink,
           DT_SINGLELINE | DT_VCENTER);
    c.text(detail, { left, px(56), right, px(56 + 20) }, body_,
           mix(theme_.muted, theme_.onLive, switchPos_), DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

    const Target target{ Part::Switch, {} };
    const RECT   r      = find(target)->rect;
    const float  radius = heightOf(r) / 2.0f;
    const COLORREF off  = hot_ == target ? theme_.ink : theme_.edge;
    c.fillRound(r, radius, mix(theme_.surface, theme_.onLive, switchPos_));
    c.strokeRound(r, radius, static_cast<float>(px(2)), mix(off, theme_.onLive, switchPos_));

    const float travel = widthOf(r) - 2 * radius;
    c.circle(static_cast<float>(r.left + radius + travel * switchPos_), r.top + radius,
             radius - px(pressed_ == target ? 8 : 7), mix(off, theme_.live, switchPos_));
    paintFocus(c, target, r, radius, ink);
}

void App::paintRate(Canvas& c, HDC dc) {
    const std::wstring number = formatRate(1000.0 / (engine_.pressMs.load() + engine_.releaseMs.load()));
    c.text(number, rateRow_, rate_, theme_.ink);

    RECT unit = rateRow_;
    unit.left += measureText(dc, number, rate_).cx + px(8);
    unit.top  += fontAscent(dc, rate_) - fontAscent(dc, body_);   // same baseline
    c.text(L"per second", unit, body_, theme_.muted);
}

// The chosen timing as a square wave, drawn to scale: up while the key is
// down, along the bottom in the gap between presses.
void App::paintTrace(Canvas& c) {
    const int press  = engine_.pressMs.load();
    const int period = press + engine_.releaseMs.load();

    constexpr int SPANS[] = { 10, 20, 50, 100, 200, 500, 1000, 2000, 5000 };
    const int* span = std::find_if(std::begin(SPANS), std::end(SPANS) - 1,
                                   [&](int s) { return s >= period * 4; });

    const int      stroke = px(2);
    const COLORREF line   = mix(theme_.muted, theme_.ink, switchPos_);
    const COLORREF fill   = mix(theme_.line, theme_.live, switchPos_);
    const int      base   = trace_.bottom - stroke;
    auto at = [&](int ms) {
        return trace_.left + MulDiv(widthOf(trace_) - stroke, std::min(ms, *span), *span);
    };

    for (int t = 0; t < *span; t += period) {
        const int up = at(t), down = at(t + press), next = at(t + period);
        c.fill({ up, trace_.top, down, base }, fill);
        c.fill({ up, trace_.top, down + stroke, trace_.top + stroke }, line);
        c.fill({ up, trace_.top, up + stroke, trace_.bottom }, line);
        if (t + press >= *span) break;   // runs off the right-hand edge
        c.fill({ down, trace_.top, down + stroke, trace_.bottom }, line);
        c.fill({ down, base, next + stroke, trace_.bottom }, line);
    }

    c.text(L"0", axis_, small_, theme_.muted);
    c.text(formatMs(*span), axis_, small_, theme_.muted, DT_RIGHT);
}

void App::paintSlider(Canvas& c, const Target& target, const std::wstring& label, int ms) {
    const RECT r = find(target)->rect;
    c.text(label, { px(MARGIN), r.top, r.left, r.bottom }, body_, theme_.ink, DT_SINGLELINE | DT_VCENTER);
    c.text(formatMs(ms), { r.right, r.top, px(WIDTH - MARGIN), r.bottom }, body_, theme_.ink,
           DT_SINGLELINE | DT_VCENTER | DT_RIGHT);

    const int   mid    = (r.top + r.bottom) / 2, half = px(2);
    const float radius = static_cast<float>(px(8));
    const float x      = static_cast<float>(r.left + radius + (widthOf(r) - 2 * radius) * msToPosition(ms));
    c.fillRound({ r.left, mid - half, r.right, mid + half }, static_cast<float>(half), theme_.edge);
    c.fillRound({ r.left, mid - half, static_cast<LONG>(x), mid + half }, static_cast<float>(half), theme_.ink);

    const bool grabbed = pressed_ == target;
    c.circle(x, static_cast<float>(mid), radius + px(3), theme_.canvas);
    c.circle(x, static_cast<float>(mid), radius + (grabbed || hot_ == target ? px(1) : 0), theme_.ink);

    const int ring = px(8);
    paintFocus(c, target, { static_cast<LONG>(x) - ring, mid - ring, static_cast<LONG>(x) + ring, mid + ring },
               radius, theme_.ink);
}

void App::paintCaps(Canvas& c) {
    c.text(L"Keys to repeat", keysHeading_, strong_, theme_.ink, DT_SINGLELINE | DT_VCENTER);
    if (binds_.empty()) {
        c.text(L"Nothing here yet. Add a key, then hold it to repeat it.",
               { px(MARGIN), keysHeading_.bottom + px(8), px(WIDTH - MARGIN), keysHeading_.bottom + px(28) },
               body_, theme_.muted, DT_SINGLELINE | DT_VCENTER);
    }

    // Leave room around the edge for focus rings.
    const int ring = px(4);
    c.beginClip({ capsView_.left - ring, capsView_.top - ring, capsView_.right + ring, capsView_.bottom + ring });
    for (const auto& bind : binds_) paintCap(c, bind);
    paintButton(c, { Part::Add, {} }, L"Add");
    c.endClip();

    if (capsContent_ > heightOf(capsView_)) {
        const int view = heightOf(capsView_), x = px(WIDTH - MARGIN / 2) - px(2);
        const int size = std::max(px(24), MulDiv(view, view, capsContent_));
        const int top  = capsView_.top + MulDiv(view - size, capsScroll_, capsContent_ - view);
        c.fillRound({ x, top, x + px(4), top + size }, static_cast<float>(px(2)), theme_.edge);
    }
}

void App::paintCap(Canvas& c, const KeyBind& bind) {
    const Target target{ Part::Cap, bind.id }, remove{ Part::CapRemove, bind.id };
    const RECT   r    = find(target)->rect;
    const bool   live = std::find(firing_.begin(), firing_.end(), bind.id) != firing_.end();
    paintKeycap(c, r, live);

    const COLORREF ink  = live ? theme_.onLive : theme_.ink;
    const int      drop = live ? px(1) : 0;
    const int      cy   = (r.top + r.bottom) / 2 - px(1) + drop;
    int x = r.left + px(14);
    if (bind.isMouse) {
        paintMouseGlyph(c, x, cy, bind.mouseButton, ink);
        x += px(20);
    }
    c.text(widen(bind.displayName), { x, r.top - px(2) + drop, r.right - px(32), r.bottom - px(2) + drop },
           body_, ink, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

    const bool     strong = hot_ == remove || (showFocus_ && focus_ == target);
    const COLORREF cross  = live ? theme_.onLive : strong ? theme_.ink : theme_.muted;
    const float    cx = r.right - px(17) + 0.5f, my = cy + 0.5f, arm = px(4) + (strong ? 0.5f : 0.0f);
    const float    width = (strong ? 2.0f : 1.5f) * dpi_ / 96.0f;
    c.line(cx - arm, my - arm, cx + arm, my + arm, width, cross);
    c.line(cx - arm, my + arm, cx + arm, my - arm, width, cross);
    paintFocus(c, target, r, static_cast<float>(px(6)), theme_.ink);
}

// A key with a thicker front edge; pressed down and lit while repeating.
void App::paintKeycap(Canvas& c, const RECT& r, bool live) {
    const float radius = static_cast<float>(px(6));
    const int   b = px(1);
    c.fillRound(r, radius, live ? theme_.ink : theme_.edge);
    c.fillRound({ r.left + b, r.top + b, r.right - b, r.bottom - (live ? b : px(3)) }, radius - b,
                live ? theme_.live : theme_.surface);
}

void App::paintButton(Canvas& c, const Target& target, const std::wstring& label, bool enabled) {
    const RECT  r      = find(target)->rect;
    const float radius = static_cast<float>(px(6));
    const bool  hot    = enabled && hot_ == target, down = enabled && pressed_ == target;

    c.fillRound(r, radius, mix(theme_.canvas, theme_.ink, down ? 0.16 : hot ? 0.08 : 0.0));
    c.strokeRound(r, radius, static_cast<float>(px(1)),
                  !enabled ? theme_.line : hot ? theme_.ink : theme_.edge);

    const COLORREF ink = enabled ? theme_.ink : mix(theme_.canvas, theme_.muted, 0.6);
    RECT text = r;
    UINT align = DT_CENTER;
    if (target.part == Part::Add) {
        const float cx = r.left + px(20) + 0.5f, cy = (r.top + r.bottom) / 2 + 0.5f, arm = static_cast<float>(px(5));
        const float width = 1.5f * dpi_ / 96.0f;
        c.line(cx - arm, cy, cx + arm, cy, width, ink);
        c.line(cx, cy - arm, cx, cy + arm, width, ink);
        text.left += px(34);
        align = DT_LEFT;
    } else if (target.part >= Part::PickLeft && target.part <= Part::PickMiddle) {
        const int button = static_cast<int>(target.part) - static_cast<int>(Part::PickLeft);
        paintMouseGlyph(c, r.left + px(11), (r.top + r.bottom) / 2, button, ink);
        text.left += px(31);
        align = DT_LEFT;
    }
    text.top    -= px(1);
    text.bottom -= px(1);
    c.text(label, text, body_, ink, DT_SINGLELINE | DT_VCENTER | align);
    paintFocus(c, target, r, radius, theme_.ink);
}

// A small mouse with the given button filled in.
void App::paintMouseGlyph(Canvas& c, int x, int cy, int button, COLORREF color) {
    const RECT  body  = { x, cy - px(8), x + px(12), cy + px(8) };
    const float width = 1.5f * dpi_ / 96.0f;
    if (button == 2) {
        c.line(x + px(6), static_cast<float>(cy - px(4)), x + px(6), static_cast<float>(cy - px(1)),
               width * 1.5f, color);
    } else {
        const int left = button == 0 ? body.left : x + px(6);
        c.fillTopCorner({ left, body.top, left + px(6), cy }, static_cast<float>(px(6)), button == 0, color);
    }
    c.strokeRound(body, static_cast<float>(px(6)), width, color);
}

void App::paintCapturePanel(Canvas& c) {
    c.fillRound(panel_, static_cast<float>(px(8)), theme_.surface);

    const bool bind = capture_ == Capture::Bind;
    const int  left = panel_.left + px(16), right = find({ Part::CancelCapture, {} })->rect.left - px(12);
    const int  top  = panel_.top + px(12);
    c.text(bind ? L"Press the key to repeat" : L"Press the new on/off key",
           { left, top, right, top + px(20) }, strong_, theme_.ink, DT_SINGLELINE | DT_VCENTER);

    std::wstring detail = !captureError_.empty() ? captureError_
                        : bind                   ? L"Or pick a mouse button."
                                                 : L"It will work in every window.";
    c.text(detail, { left, top + px(20), right, top + px(40) }, body_,
           captureError_.empty() ? theme_.muted : theme_.alert, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

    paintButton(c, { Part::CancelCapture, {} }, L"Cancel (Esc)");
    if (bind) {
        for (int button = 0; button < 3; ++button) {
            const Target target{ static_cast<Part>(static_cast<int>(Part::PickLeft) + button), {} };
            paintButton(c, target, widen(KeyMap::mouseButtonName(button)), find(target)->focusable);
        }
    }
}

void App::paintToggleRow(Canvas& c) {
    c.text(L"On/off key", toggleRow_, strong_, theme_.ink, DT_SINGLELINE | DT_VCENTER);
    paintKeycap(c, toggleCap_, false);
    RECT label = toggleCap_;
    OffsetRect(&label, 0, -px(2));
    c.text(widen(KeyMap::vkToDisplayName(engine_.getToggleVk())), label, body_, theme_.ink,
           DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    paintButton(c, { Part::ChangeToggle, {} }, L"Change");
}

void App::paintFocus(Canvas& c, const Target& target, const RECT& r, float radius, COLORREF color) {
    if (!showFocus_ || focus_ != target) return;
    c.strokeRound(inset(r, -px(4)), radius + px(4), static_cast<float>(px(2)), color);
}

// Interaction

const Control* App::find(const Target& target) const {
    for (const auto& control : controls_) {
        if (control.target == target) return &control;
    }
    return nullptr;
}

Target App::hitTest(POINT p) const {
    for (const auto& control : controls_) {
        const Part part  = control.target.part;
        const bool inCaps = part == Part::Cap || part == Part::CapRemove || part == Part::Add;
        if (inCaps && !contains(capsView_, p)) continue;
        if (!control.focusable && part != Part::CapRemove) continue;   // disabled
        if (contains(control.rect, p)) return control.target;
    }
    return {};
}

void App::setHot(const Target& target) {
    if (hot_ == target) return;
    hot_ = target;
    repaint();
}

void App::moveFocus(int step) {
    std::vector<Target> order;
    for (const auto& control : controls_) {
        if (control.focusable) order.push_back(control.target);
    }
    const auto it = std::find(order.begin(), order.end(), focus_);
    const int  n  = static_cast<int>(order.size());
    focus_ = order[(static_cast<int>(it - order.begin()) + step + n) % n];

    const Part part = focus_.part;
    if (part == Part::Cap || part == Part::Add) {
        const RECT r = find(focus_)->rect;
        if (r.top < capsView_.top)            scrollCapsTo(capsScroll_ - (capsView_.top - r.top));
        else if (r.bottom > capsView_.bottom) scrollCapsTo(capsScroll_ + (r.bottom - capsView_.bottom));
    }
    repaint();
}

void App::activate(const Target& target) {
    switch (target.part) {
        case Part::Switch:        engine_.toggle();                break;
        case Part::Add:           beginCapture(Capture::Bind);     break;
        case Part::ChangeToggle:  beginCapture(Capture::Toggle);   break;
        case Part::CancelCapture: endCapture();                    break;
        case Part::CapRemove:     removeBind(target.bindId);       break;
        case Part::PickLeft:
        case Part::PickRight:
        case Part::PickMiddle:
            addBind(KeyBind::makeMouse(static_cast<int>(target.part) - static_cast<int>(Part::PickLeft)));
            break;
        default: break;
    }
}

// Returns true if the key was used up here.
bool App::onKeyDown(WPARAM vk, LPARAM lp) {
    // While capturing, the hook delivers the key; see onCaptured().
    if (capture_ != Capture::None || ignoreKeysUntilUp_) return true;
    if (vk == engine_.getToggleVk()) return true;
    // Trying out a bind with this window focused must not press its buttons.
    if (on_ && hasBind("kb:" + std::to_string(vk))) return true;

    const bool repeat   = (lp & (1 << 30)) != 0;
    const bool onSlider = focus_.part == Part::PressSlider || focus_.part == Part::ReleaseSlider;
    switch (vk) {
        case VK_TAB:
            if (showFocus_) moveFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
            showFocus_ = true;
            repaint();
            return true;
        case VK_SPACE:
        case VK_RETURN:
            if (repeat) return true;
            // Show where the focus is before acting on it.
            if (showFocus_) activate(focus_);
            showFocus_ = true;
            repaint();
            return true;
        case VK_DELETE:
        case VK_BACK:
            if (focus_.part != Part::Cap || repeat) return false;
            removeBind(focus_.bindId);
            return true;
        case VK_LEFT:  case VK_DOWN: if (onSlider) nudgeSlider(-1);  return onSlider;
        case VK_RIGHT: case VK_UP:   if (onSlider) nudgeSlider(1);   return onSlider;
        case VK_NEXT:                if (onSlider) nudgeSlider(-10); return onSlider;
        case VK_PRIOR:               if (onSlider) nudgeSlider(10);  return onSlider;
    }
    return false;
}

void App::dragSlider(int x) {
    const RECT   r      = find(pressed_)->rect;
    const double radius = px(8);
    const int    ms     = positionToMs((x - r.left - radius) / (widthOf(r) - 2 * radius));
    (pressed_.part == Part::PressSlider ? engine_.pressMs : engine_.releaseMs).store(ms);
    scheduleSave();
    repaint();
}

void App::nudgeSlider(int delta) {
    auto& value = focus_.part == Part::PressSlider ? engine_.pressMs : engine_.releaseMs;
    value.store(std::clamp(value.load() + delta, MacroEngine::MIN_MS, MacroEngine::MAX_MS));
    scheduleSave();
    repaint();
}

// Capture and binds

void App::beginCapture(Capture mode) {
    if (capture_ != mode) captureError_.clear();
    capture_ = mode;
    const int number = ++captureNumber_;
    engine_.beginCapture([hwnd = hwnd_, number](WORD vk) {
        PostMessageW(hwnd, WM_APP_KEY_CAPTURED, vk, number);
    });
    changed();
}

void App::endCapture() {
    engine_.cancelCapture();
    ++captureNumber_;   // disregards a key already on its way
    capture_ = Capture::None;
    captureError_.clear();
    binds_ = engine_.getBinds();
    changed();
}

void App::onCaptured(WORD vk) {
    // The same press also reaches the window as an ordinary key message.
    ignoreKeysUntilUp_ = GetAsyncKeyState(vk) < 0;

    if (vk == VK_ESCAPE) {
        endCapture();
        return;
    }

    const std::wstring name  = widen(KeyMap::vkToDisplayName(vk));
    const bool         bound = hasBind("kb:" + std::to_string(vk));
    if (capture_ == Capture::Bind) {
        if (bound)                             captureError_ = name + L" is already in the list.";
        else if (vk == engine_.getToggleVk()) captureError_ = name + L" is the on/off key.";
        else {
            addBind(KeyBind::makeKeyboard(vk));
            return;
        }
    } else {
        if (bound) captureError_ = name + L" is in the list above.";
        else {
            engine_.setToggleVk(vk);
            scheduleSave();
            endCapture();
            return;
        }
    }
    beginCapture(capture_);   // that key was taken; wait for another
}

void App::addBind(const KeyBind& bind) {
    engine_.addBind(bind);
    scheduleSave();
    capsScroll_ = capsContent_;   // layout() clamps this, leaving the end in view
    endCapture();
}

// By value: callers pass focus_.bindId, which changes in here.
void App::removeBind(std::string id) {
    const auto it = std::find_if(binds_.begin(), binds_.end(), [&](const KeyBind& b) { return b.id == id; });
    if (it == binds_.end()) return;
    const auto next = std::next(it);
    if (focus_.bindId == id) {
        focus_ = next != binds_.end() ? Target{ Part::Cap, next->id } : Target{ Part::Add, {} };
    }
    engine_.removeBind(id);
    binds_ = engine_.getBinds();
    scheduleSave();
    onEngineChanged();
    changed();
}

bool App::hasBind(const std::string& id) const {
    return std::any_of(binds_.begin(), binds_.end(), [&](const KeyBind& b) { return b.id == id; });
}

// State

void App::onEngineChanged() {
    firing_.clear();
    for (const auto& bind : binds_) {
        if (engine_.isFiring(bind.id)) firing_.push_back(bind.id);
    }

    const bool on = engine_.active.load();
    if (on != on_) {
        on_ = on;
        if (animationsEnabled()) {
            switchFrom_  = switchPos_;
            switchStart_ = GetTickCount64();
            SetTimer(hwnd_, TIMER_ANIMATE, USER_TIMER_MINIMUM, nullptr);
        } else {
            switchPos_ = on_ ? 1.0 : 0.0;
        }
    }
    repaint();
}

void App::tickAnimation() {
    const double t = std::min(1.0, static_cast<double>(GetTickCount64() - switchStart_) / SWITCH_MS);
    const double eased = t < 1.0 ? 1.0 - std::pow(2.0, -10.0 * t) : 1.0;   // ease-out expo
    switchPos_ = switchFrom_ + ((on_ ? 1.0 : 0.0) - switchFrom_) * eased;
    if (t >= 1.0) KillTimer(hwnd_, TIMER_ANIMATE);
    repaint();
}

void App::scheduleSave() {
    SetTimer(hwnd_, TIMER_SAVE, SAVE_DELAY_MS, nullptr);
}

void App::save() {
    KillTimer(hwnd_, TIMER_SAVE);
    const bool failed = !ConfigManager::save(configPath_, engine_);
    if (failed != saveFailed_) {
        saveFailed_ = failed;
        changed();
    }
}

// Messages

LRESULT CALLBACK App::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    // Messages sent during CreateWindowEx arrive before there is a layout.
    if (!app || !app->hwnd_) return DefWindowProcW(hwnd, msg, wp, lp);
    return app->handle(msg, wp, lp);
}

LRESULT App::handle(UINT msg, WPARAM wp, LPARAM lp) {
    const POINT point = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };   // mouse messages only

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            RECT client;
            GetClientRect(hwnd_, &client);
            HDC     buffer = CreateCompatibleDC(dc);
            HBITMAP bitmap = CreateCompatibleBitmap(dc, client.right, client.bottom);
            HGDIOBJ old    = SelectObject(buffer, bitmap);
            paint(buffer);
            BitBlt(dc, 0, 0, client.right, client.bottom, buffer, 0, 0, SRCCOPY);
            SelectObject(buffer, old);
            DeleteObject(bitmap);
            DeleteDC(buffer);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_MOUSEMOVE:
            if (!trackingLeave_) {
                TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd_, 0 };
                trackingLeave_ = TrackMouseEvent(&track) != FALSE;
            }
            if (pressed_.part == Part::PressSlider || pressed_.part == Part::ReleaseSlider) {
                dragSlider(point.x);
            } else {
                setHot(hitTest(point));
            }
            return 0;

        case WM_MOUSELEAVE:
            trackingLeave_ = false;
            setHot({});
            return 0;

        case WM_LBUTTONDOWN:
            // Repeated clicks that started in another window and drifted here.
            if (engine_.isFiring("mouse:0")) return 0;
            pressed_   = hitTest(point);
            showFocus_ = false;
            SetCapture(hwnd_);
            if (const Control* control = find(pressed_); control && control->focusable) focus_ = pressed_;
            if (pressed_.part == Part::PressSlider || pressed_.part == Part::ReleaseSlider) dragSlider(point.x);
            repaint();
            return 0;

        case WM_LBUTTONUP: {
            const Target released = std::exchange(pressed_, {});
            ReleaseCapture();
            if (released.part != Part::None && hitTest(point) == released) activate(released);
            setHot(hitTest(point));
            repaint();
            return 0;
        }

        case WM_CAPTURECHANGED:
            pressed_ = {};
            repaint();
            return 0;

        case WM_MOUSEWHEEL:
            scrollCapsTo(capsScroll_ - MulDiv(GET_WHEEL_DELTA_WPARAM(wp), px(CAP_HEIGHT + CAP_GAP), WHEEL_DELTA));
            return 0;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (msg == WM_SYSKEYDOWN && wp == VK_F4) break;   // Alt+F4 always closes
            if (onKeyDown(wp, lp)) return 0;
            break;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            // Swallowed too, or letting go of a captured Alt would open the system menu.
            if (capture_ != Capture::None || ignoreKeysUntilUp_) {
                ignoreKeysUntilUp_ = false;
                return 0;
            }
            break;

        case WM_ACTIVATE:
            // Don't take a key typed into some other window.
            if (LOWORD(wp) == WA_INACTIVE) {
                ignoreKeysUntilUp_ = false;
                if (capture_ != Capture::None) endCapture();
            }
            break;

        case WM_APP_ENGINE_CHANGED:
            onEngineChanged();
            return 0;

        case WM_APP_KEY_CAPTURED:
            if (lp == captureNumber_) onCaptured(static_cast<WORD>(wp));
            return 0;

        case WM_TIMER:
            if (wp == TIMER_ANIMATE) tickAnimation();
            if (wp == TIMER_SAVE)    save();
            return 0;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            createFonts();
            const RECT& r = *reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r.left, r.top, widthOf(r), heightOf(r), SWP_NOZORDER | SWP_NOACTIVATE);
            changed();
            return 0;
        }

        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
        case WM_THEMECHANGED:
            applyTheme();
            break;

        case WM_DESTROY:
            ConfigManager::save(configPath_, engine_);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int show) {
    // 1 ms timer resolution; the firing loop depends on it.
    timeBeginPeriod(1);

    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplus = 0;
    Gdiplus::GdiplusStartup(&gdiplus, &gdiplusInput, nullptr);

    int result = 1;
    {
        App app;
        if (app.init(instance, show)) result = app.run();
    }

    Gdiplus::GdiplusShutdown(gdiplus);
    timeEndPeriod(1);
    return result;
}
