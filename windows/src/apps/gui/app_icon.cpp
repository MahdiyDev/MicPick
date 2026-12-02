#include "app_icon.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace micpick::gui {
namespace {

// Signed-distance style coverage tests in unit coordinates (0..1).
bool InDisc(double x, double y) {
    double dx = x - 0.5, dy = y - 0.5;
    return dx * dx + dy * dy <= 0.485 * 0.485;
}

bool InRoundRect(double x, double y, double l, double t, double r, double b, double rad) {
    if (x < l || x > r || y < t || y > b) return false;
    double cx = std::clamp(x, l + rad, r - rad);
    double cy = std::clamp(y, t + rad, b - rad);
    double dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= rad * rad;
}

bool InGlyph(double x, double y) {
    // Capsule
    if (InRoundRect(x, y, 0.385, 0.18, 0.615, 0.58, 0.115)) return true;
    // U-shaped holder: ring segment below the capsule centre line
    double dx = x - 0.5, dy = y - 0.47;
    double d = std::sqrt(dx * dx + dy * dy);
    if (dy >= 0 && d >= 0.185 && d <= 0.235) return true;
    // Stem and base
    if (InRoundRect(x, y, 0.475, 0.68, 0.525, 0.80, 0.0)) return true;
    if (InRoundRect(x, y, 0.36, 0.775, 0.64, 0.825, 0.025)) return true;
    return false;
}

}  // namespace

std::vector<uint32_t> RenderMicIconPixels(int size, COLORREF disc) {
    std::vector<uint32_t> px(size_t(size) * size);
    const int ss = 4;  // 4x4 supersampling
    const double br = GetRValue(disc), bg = GetGValue(disc), bb = GetBValue(disc);
    for (int py = 0; py < size; ++py) {
        for (int pxl = 0; pxl < size; ++pxl) {
            int discHits = 0, glyphHits = 0;
            for (int sy = 0; sy < ss; ++sy)
                for (int sx = 0; sx < ss; ++sx) {
                    double x = (pxl + (sx + 0.5) / ss) / size;
                    double y = (py + (sy + 0.5) / ss) / size;
                    if (InDisc(x, y)) {
                        ++discHits;
                        if (InGlyph(x, y)) ++glyphHits;
                    }
                }
            const double n = ss * ss;
            const double a = discHits / n;
            const double w = discHits ? double(glyphHits) / discHits : 0.0;  // white share inside disc
            auto mix = [&](double c) { return uint32_t(std::lround(c * (1 - w) + 255.0 * w)); };
            uint32_t A = uint32_t(std::lround(a * 255));
            px[size_t(py) * size + pxl] = (A << 24) | (mix(br) << 16) | (mix(bg) << 8) | mix(bb);
        }
    }
    return px;
}

HICON CreateMicIcon(int size, COLORREF disc) {
    auto pixels = RenderMicIconPixels(size, disc);
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;  // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(dc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color) return nullptr;
    std::memcpy(bits, pixels.data(), pixels.size() * 4);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{TRUE, 0, 0, mask, color};
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}

}  // namespace micpick::gui
