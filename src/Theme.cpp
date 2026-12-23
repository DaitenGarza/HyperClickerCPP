#include "Theme.h"

#include <cmath>

namespace {

constexpr COLORREF rgb(unsigned hex) {
    return RGB((hex >> 16) & 0xFF, (hex >> 8) & 0xFF, hex & 0xFF);
}

constexpr Theme DARK = {
    true,          rgb(0x17181A), rgb(0x232528), rgb(0x33363A), rgb(0x74787F),
    rgb(0xF1F1EE), rgb(0xA9ACB1), rgb(0xFFD02B), rgb(0x17181A), rgb(0xFF9B8A),
};

constexpr Theme LIGHT = {
    false,         rgb(0xF4F4F1), rgb(0xFFFFFF), rgb(0xDCDCD6), rgb(0x85898F),
    rgb(0x17181A), rgb(0x5A5E64), rgb(0xFFD02B), rgb(0x17181A), rgb(0xB3261E),
};

bool highContrast() {
    HIGHCONTRASTW hc = {};
    hc.cbSize = sizeof(hc);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)
        && (hc.dwFlags & HCF_HIGHCONTRASTON);
}

bool prefersDark() {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}

} // namespace

Theme Theme::current() {
    if (highContrast()) {
        const COLORREF window = GetSysColor(COLOR_WINDOW);
        const COLORREF text   = GetSysColor(COLOR_WINDOWTEXT);
        const bool dark = GetRValue(window) + GetGValue(window) + GetBValue(window) < 384;
        return { dark, window, window, text, text, text, text,
                 GetSysColor(COLOR_HIGHLIGHT), GetSysColor(COLOR_HIGHLIGHTTEXT), text };
    }
    return prefersDark() ? DARK : LIGHT;
}

COLORREF mix(COLORREF a, COLORREF b, double t) {
    auto channel = [t](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * t)); };
    return RGB(channel(GetRValue(a), GetRValue(b)),
               channel(GetGValue(a), GetGValue(b)),
               channel(GetBValue(a), GetBValue(b)));
}

bool animationsEnabled() {
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on != FALSE;
}
