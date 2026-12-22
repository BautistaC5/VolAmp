#include "canvas.h"
#include <math.h>

// Fuente 5x7, ASCII 0x20..0x5F, una columna por byte (bit 0 = arriba).
static const unsigned char FONT[64][5] = {
{0,0,0,0,0},{0,0,0x5F,0,0},{0,7,0,7,0},{0x14,0x7F,0x14,0x7F,0x14},{0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,8,0x64,0x62},
{0x36,0x49,0x56,0x20,0x50},{0,5,3,0,0},{0,0x1C,0x22,0x41,0},{0,0x41,0x22,0x1C,0},{0x2A,0x1C,0x7F,0x1C,0x2A},
{8,8,0x3E,8,8},{0,0x50,0x30,0,0},{8,8,8,8,8},{0,0x60,0x60,0,0},{0x20,0x10,8,4,2},
{0x3E,0x51,0x49,0x45,0x3E},{0,0x42,0x7F,0x40,0},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},
{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{1,0x71,9,5,3},{0x36,0x49,0x49,0x49,0x36},{6,0x49,0x49,0x29,0x1E},
{0,0x36,0x36,0,0},{0,0x56,0x36,0,0},{8,0x14,0x22,0x41,0},{0x14,0x14,0x14,0x14,0x14},{0,0x41,0x22,0x14,8},{2,1,0x51,9,6},
{0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},
{0x7F,0x49,0x49,0x49,0x41},{0x7F,9,9,9,1},{0x3E,0x41,0x49,0x49,0x7A},{0x7F,8,8,8,0x7F},{0,0x41,0x7F,0x41,0},{0x20,0x40,0x41,0x3F,1},
{0x7F,8,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},{0x7F,2,0xC,2,0x7F},{0x7F,4,8,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
{0x7F,9,9,9,6},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,9,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{1,1,0x7F,1,1},
{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,8,0x14,0x63},{7,8,0x70,8,7},
{0x61,0x51,0x49,0x45,0x43},{0,0x7F,0x41,0x41,0},{2,4,8,0x10,0x20},{0,0x41,0x41,0x7F,0},{4,2,1,2,4},{0x40,0x40,0x40,0x40,0x40}};

Color mix(Color a, Color b, float t) {
    Color r = 0;
    for (int s = 0; s < 24; s += 8) {
        int x = (a >> s) & 255, y = (b >> s) & 255;
        r |= (Color)(x + (y - x) * t) << s;
    }
    return r;
}

std::wstring toFont(const std::wstring& s) {
    wchar_t buf[512];
    int n = s.empty() ? 0 : FoldStringW(MAP_COMPOSITE, s.c_str(), (int)min(s.size(), (size_t)200), buf, _countof(buf));
    CharUpperBuffW(buf, n);
    std::wstring r;
    for (int i = 0; i < n; i++) {
        wchar_t c = buf[i];
        if (c >= 0x300 && c < 0x370) continue;       // tilde separada de su letra
        r += (c >= 0x20 && c < 0x60) ? c : (c == 0xAE || c == 0x2122) ? L' ' : L'?';
    }
    return r;
}

void Canvas::create(int W, int H) {
    destroy();
    w = W; h = H;
    BITMAPINFO bi{}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB };
    dc = CreateCompatibleDC(nullptr);
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
    old = SelectObject(dc, bmp);
}
void Canvas::destroy() {
    if (!dc) return;
    SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc);
    dc = nullptr; bits = nullptr; w = h = 0;
}
void Canvas::fill(int x, int y, int W, int H, Color c) {
    for (int j = y; j < y + H; j++) for (int i = x; i < x + W; i++) px(i, j, c);
}
void Canvas::round(float x, float y, float W, float H, float r, Color c) {
    if (W <= 0 || H <= 0) return;
    GdiFlush(); // mezcla con lo que ya dibujo GDI
    r = min(r, min(W, H) / 2);
    float cx = x + W / 2, cy = y + H / 2;
    for (int j = max(0, (int)y - 1); j < min(h, (int)(y + H) + 2); j++) for (int i = max(0, (int)x - 1); i < min(w, (int)(x + W) + 2); i++) {
        float qx = fabsf(i + .5f - cx) - W / 2 + r, qy = fabsf(j + .5f - cy) - H / 2 + r, ox = max(qx, 0.f), oy = max(qy, 0.f);
        float a = .5f - (sqrtf(ox * ox + oy * oy) + min(max(qx, qy), 0.f) - r); // distancia al borde = cobertura del pixel
        if (a > 0) { Color& p = bits[j * w + i]; p = a >= 1 ? c : mix(p & 0xFFFFFF, c, a); }
    }
}
void Canvas::gradient(int x, int y, int W, int H, Color a, Color b) {
    for (int j = 0; j < H; j++) fill(x, y + j, W, 1, mix(a, b, H > 1 ? j / float(H - 1) : 0));
}
void Canvas::bevel(int x, int y, int W, int H, Color light, Color dark) {
    fill(x, y, W, 1, light); fill(x, y, 1, H, light);
    fill(x, y + H - 1, W, 1, dark); fill(x + W - 1, y, 1, H, dark);
}
void Canvas::text(int x, int y, const std::wstring& s, Color c, int l, int r) {
    for (wchar_t ch : s) {
        if (ch >= 0x20 && ch < 0x60)
            for (int i = 0; i < 5; i++) if (x + i >= l && x + i < r)
                for (int j = 0; j < 7; j++) if (FONT[ch - 0x20][i] >> j & 1) px(x + i, y + j, c);
        x += 6;
    }
}
void Canvas::digit(int x, int y, int d, Color on, Color off) {
    static const unsigned char SEG[] = {0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F,0x00};
    int s = SEG[d];
    auto col = [&](int b) { return s >> b & 1 ? on : off; };
    fill(x + 1, y, 6, 2, col(0));     fill(x + 6, y + 1, 2, 5, col(1));
    fill(x + 6, y + 7, 2, 5, col(2)); fill(x + 1, y + 11, 6, 2, col(3));
    fill(x, y + 7, 2, 5, col(4));     fill(x, y + 1, 2, 5, col(5));
    fill(x + 1, y + 5, 6, 2, col(6));
}
void Canvas::glyph(int x, int y, const char* const* rows, int n, Color c) {
    for (int j = 0; j < n; j++) for (int i = 0; rows[j][i]; i++) if (rows[j][i] == '#') px(x + i, y + j, c);
}
void Canvas::present(HDC to, int scale) {
    GdiFlush();
    SetStretchBltMode(to, COLORONCOLOR);
    StretchBlt(to, 0, 0, w * scale, h * scale, dc, 0, 0, w, h, SRCCOPY);
}
