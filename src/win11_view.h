// Skin "Windows 11": panel estandar del sistema. Se incluye desde main.cpp.
// Dibuja en pixeles reales (no pixelado) y sigue el tema claro/oscuro y el color de acento.
#pragma once

static int S(int v) { return MulDiv(v, g_dpi, 96); } // medidas en unidades de 96 ppp

static struct Theme { bool dark; Color bg, card, stroke, text, text2, accent, onAccent, track, thumb, hover, off, caution, critical; } T;
static HFONT g_font[4]; // texto, titulo, secundario, iconos
enum { F_TEXT, F_TITLE, F_SMALL, F_ICON };

enum { H_NONE, H_HEADER, H_PIN, H_MENU, H_ROW, H_SLIDER, H_EQ, H_MUTE, H_PANEL, H_EQON, H_PRESET, H_BAND };
struct Hit { int part = H_NONE, ch = 0; RECT r{}; };
static std::vector<Hit> g_hits;  // zonas del ultimo dibujo; gana la ultima agregada
static Hit g_hot;
static bool g_keys = false;      // se uso el teclado: mostrar el foco

static void loadTheme() {
    DWORD light = 1, n = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &n);
    T = light ? Theme{ false, 0xF3F3F3, 0xFBFBFB, 0xE0E0E0, 0x1B1B1B, 0x5F5F5F, 0x005FB8, 0xFFFFFF, 0x8A8A8A, 0xFFFFFF, 0xE9E9E9, 0xBFBFBF, 0x9D5D00, 0xC42B1C }
              : Theme{ true,  0x2C2C2C, 0x353535, 0x454545, 0xFFFFFF, 0xC5C5C5, 0x60CDFF, 0x000000, 0x9A9A9A, 0x454545, 0x3A3A3A, 0x6A6A6A, 0xFCE100, 0xFF99A4 };
    // Paleta de acento: 8 tonos RGBA de claro a oscuro. Windows usa el 2 en oscuro y el 5 en claro.
    BYTE p[32]; n = sizeof p;
    if (!RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent", L"AccentPalette", RRF_RT_REG_BINARY, nullptr, p, &n) && n == 32) {
        const BYTE* c = p + (light ? 16 : 4);
        T.accent = c[0] << 16 | c[1] << 8 | c[2];
    }
}
static void freeFonts() { for (auto& f : g_font) if (f) { DeleteObject(f); f = nullptr; } }
static void makeFonts() {
    freeFonts();
    auto mk = [](int px, int weight, const wchar_t* face) {
        return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face); };
    g_font[F_TEXT] = mk(14, 400, L"Segoe UI Variable Text"); g_font[F_TITLE] = mk(14, 600, L"Segoe UI Variable Text Semibold");
    g_font[F_SMALL] = mk(12, 400, L"Segoe UI Variable Small"); g_font[F_ICON] = mk(16, 400, L"Segoe Fluent Icons");
    HGDIOBJ old = SelectObject(g_cv.dc, g_font[F_ICON]); wchar_t name[64] = L"";
    GetTextFaceW(g_cv.dc, 64, name); SelectObject(g_cv.dc, old);
    if (wcscmp(name, L"Segoe Fluent Icons")) { DeleteObject(g_font[F_ICON]); g_font[F_ICON] = mk(16, 400, L"Segoe MDL2 Assets"); } // Windows 10
}

static void label(int font, int x, int y, int w, int h, const std::wstring& s, Color c, UINT align = DT_LEFT) {
    RECT r{ x, y, x + w, y + h };
    HGDIOBJ old = SelectObject(g_cv.dc, g_font[font]);
    SetBkMode(g_cv.dc, TRANSPARENT); SetTextColor(g_cv.dc, RGB(c >> 16 & 255, c >> 8 & 255, c & 255));
    DrawTextW(g_cv.dc, s.c_str(), -1, &r, align | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | (font == F_ICON ? DT_NOCLIP : DT_END_ELLIPSIS));
    SelectObject(g_cv.dc, old);
}
static void hit(int part, int ch, int x, int y, int w, int h) { Hit k; k.part = part; k.ch = ch; k.r = { x, y, x + w, y + h }; g_hits.push_back(k); }
static bool hot(int part, int ch) { return g_hot.part == part && g_hot.ch == ch; }
static void outlined(int x, int y, int w, int h, int r, Color line, Color fill) {
    int b = max(1, S(1));
    g_cv.round(x, y, w, h, (float)r, line); g_cv.round(x + b, y + b, w - 2 * b, h - 2 * b, (float)(r - b), fill);
}
static void iconButton(int part, int ch, int x, int y, const wchar_t* icon, Color c, bool active, const Color& under) {
    int b = S(32);
    if (hot(part, ch) || active) g_cv.round(x, y, b, b, (float)S(4), mix(under, T.text, active ? .12f : .07f));
    label(F_ICON, x, y, b, b, icon, c, DT_CENTER);
    hit(part, ch, x, y, b, b);
}

// Slider estandar: pista de 4 y circulo de 20 con punto de acento que crece al pasar por encima.
// from = punto desde donde se llena. Pasado "limit" la pista usa el color de advertencia (boost).
static void slider(int part, int ch, int x, int cy, int w, float pos, float from, float limit, bool on, Color under) {
    int th = S(20), h = max(2, S(4)), tx = x + (int)((w - th) * pos + .5f), mid = tx + th / 2;
    auto at = [&](float p) { return x + th / 2 + (int)((w - th) * p + .5f); };
    bool press = part == H_SLIDER ? g_drag == ch : g_band == ch, over = hot(part, ch);
    g_cv.round(x, cy - h / 2, w, h, h / 2.f, mix(under, T.track, .75f));
    Color fill = on ? T.accent : T.off;
    if (from > 0 || limit < 1) g_cv.round(at(.5f) - S(1) / 2, cy - S(8), max(1, S(1)), S(16), 0, mix(under, T.track, .8f)); // marca del medio
    int a = from > 0 ? min(at(from), mid) : x, b = from > 0 ? max(at(from), mid) : mid;
    g_cv.round(a, cy - h / 2, b - a, h, h / 2.f, fill);
    if (pos > limit) g_cv.round(at(limit), cy - h / 2, mid - at(limit), h, 0, on ? T.caution : T.off);
    outlined(tx, cy - th / 2, th, th, th / 2, T.dark ? 0x3A3A3A : 0xCCCCCC, T.thumb);
    int d = S(press ? 10 : over ? 14 : 12);
    g_cv.round(tx + (th - d) / 2.f, cy - d / 2.f, (float)d, (float)d, d * .5f, on && pos > limit ? T.caution : fill);
    hit(part, ch, x, cy - S(14), w, S(28));
}

static const wchar_t* volumeIcon(const Channel& c) {
    return c.muted ? L"\uE74F" : c.volume <= .001f ? L"\uE992" : c.volume < .34f ? L"\uE993" : c.volume < .67f ? L"\uE994" : L"\uE995";
}

constexpr int W11_W = 380, W11_HEAD = 48, W11_ROW = 60, W11_LIST = 118, W11_EQ = 188;

static int w11RowY(int ch) {
    if (!ch) return S(W11_HEAD);
    int eq = eqChannel();
    return S(W11_LIST) + (ch - 1 - g_scroll) * S(W11_ROW) + (eq && ch > eq ? S(W11_EQ) : 0);
}

static void drawW11Row(int ch) {
    Channel& c = g_mix.at(ch);
    int y = w11RowY(ch), right = g_cv.w - S(12), rowW = g_cv.w - S(16);
    Color under = T.bg;
    hit(H_ROW, ch, S(8), y, rowW, S(W11_ROW) - S(2));
    if (g_keys && ch == g_sel) outlined(S(8), y, rowW, S(W11_ROW) - S(2), S(6), T.text, T.bg);
    int x = S(56), w = right - S(80) - x;
    wchar_t pct[8]; swprintf_s(pct, L"%d%%", (int)(c.volume * 100 + .5f));
    bool failed = g_mix.engineFailed(c.key);
    std::wstring name = ch ? c.name : g_mix.hasDevice() ? g_mix.deviceName : L"Sin dispositivo de audio";
    label(F_TEXT, x, y + S(5), w - S(48), S(22), name, c.muted ? T.text2 : T.text);
    label(F_SMALL, x + w - S(48), y + S(5), S(48), S(22), pct, c.volume > 1 && !c.muted ? T.caution : T.text2, DT_RIGHT);
    if (!c.icon) label(F_ICON, S(16), y + S(13), S(32), S(32), ch ? L"\uE7F4" : L"\uE7F5", T.text, DT_CENTER);
    slider(H_SLIDER, ch, x, y + S(40), w, toPos(ch, c.volume), 0, canBoost(ch) ? .5f : 1, !c.muted, under);
    if (canBoost(ch)) iconButton(H_EQ, ch, right - S(68), y + S(13), L"\uE9E9", failed ? T.critical : c.eq.active() ? T.accent : T.text, ch == eqChannel(), under);
    iconButton(H_MUTE, ch, right - S(34), y + S(13), volumeIcon(c), c.muted ? T.critical : T.text, false, under);
}

static void drawW11Eq(int ch) {
    const Eq& e = g_mix.at(ch).eq;
    int x = S(12), y = w11RowY(ch) + S(W11_ROW), w = g_cv.w - S(24), in = x + S(16), end = x + w - S(16);
    outlined(x, y, w, S(W11_EQ) - S(8), S(6), T.stroke, T.card);
    hit(H_PANEL, ch, x, y, w, S(W11_EQ) - S(8));
    bool failed = g_mix.engineFailed(g_mix.at(ch).key);
    label(F_TITLE, in, y + S(10), w - S(90), S(24), failed ? L"Efecto no disponible" : L"Ecualizador", failed ? T.critical : T.text);
    // Interruptor
    int sx = end - S(40), sy = y + S(12); bool over = hot(H_EQON, ch);
    if (e.on) g_cv.round(sx, sy, S(40), S(20), (float)S(10), T.accent); else outlined(sx, sy, S(40), S(20), S(10), T.track, T.card);
    float d = (float)S(over ? 14 : 12);
    g_cv.round(sx + S(e.on ? 30 : 10) - d / 2, sy + S(10) - d / 2, d, d, d / 2, e.on ? T.onAccent : T.text2);
    label(F_SMALL, sx - S(90), y + S(10), S(80), S(24), e.on ? L"Activado" : L"Desactivado", T.text2, DT_RIGHT);
    hit(H_EQON, ch, sx, y + S(8), S(40), S(28));
    // Lista de presets
    int p = presetOf(e), cx = end - S(170), cy = y + S(42);
    label(F_TEXT, in, cy, S(100), S(32), L"Preset", T.text);
    outlined(cx, cy, S(170), S(32), S(4), T.stroke, mix(T.card, T.text, hot(H_PRESET, ch) ? .1f : .05f));
    label(F_TEXT, cx + S(12), cy, S(124), S(32), p < 0 ? L"Personalizado" : PRESETS[p].name, T.text);
    SelectObject(g_cv.dc, g_font[F_ICON]); label(F_ICON, cx + S(138), cy, S(32), S(32), L"\uE70D", T.text2, DT_CENTER);
    hit(H_PRESET, ch, cx, cy, S(170), S(32));
    static const wchar_t* N[] = { L"Graves", L"Medios", L"Agudos" };
    for (int b = 0; b < 3; b++) {
        int c = y + S(96) + b * S(32);
        wchar_t t[12]; swprintf_s(t, e.db[b] ? L"%+d dB" : L"0 dB", e.db[b]);
        label(F_TEXT, in, c - S(14), S(60), S(28), N[b], T.text);
        slider(H_BAND, b, in + S(64), c, end - S(52) - in - S(64), (e.db[b] + Eq::MAX_DB) / (2.f * Eq::MAX_DB), .5f, 1, e.on, T.card);
        label(F_SMALL, end - S(48), c - S(14), S(48), S(28), t, T.text2, DT_RIGHT);
    }
}

static void drawW11() {
    if (!g_font[0]) makeFonts();
    g_hits.clear();
    g_cv.fill(0, 0, g_cv.w, g_cv.h, T.bg);
    hit(H_HEADER, 0, 0, 0, g_cv.w, S(W11_HEAD));
    label(F_TITLE, S(20), S(8), S(200), S(32), L"Mezclador de volumen", T.text);
    iconButton(H_PIN, 0, g_cv.w - S(80), S(8), g_pinned ? L"\uE77A" : L"\uE718", g_pinned ? T.accent : T.text, false, T.bg);
    iconButton(H_MENU, 0, g_cv.w - S(46), S(8), L"\uE712", T.text, false, T.bg);
    drawW11Row(0);
    g_cv.fill(0, S(W11_LIST) - S(6), g_cv.w, max(1, S(1)), T.stroke);
    int rows = visibleRows(), n = (int)g_mix.apps.size(), eq = eqChannel();
    if (!n) label(F_TEXT, 0, S(W11_LIST), g_cv.w, S(W11_ROW), L"No hay aplicaciones con sonido", T.text2, DT_CENTER);
    for (int i = 0; i < rows && i + g_scroll < n; i++) { drawW11Row(1 + i + g_scroll); if (eq == 1 + i + g_scroll) drawW11Eq(eq); }
    if (maxScroll()) {
        int h = g_cv.h - S(W11_LIST) - S(12), th = h * rows / n;
        g_cv.round(g_cv.w - S(5), S(W11_LIST) + (h - th) * g_scroll / maxScroll(), max(2, S(2)), th, 1.f * S(1), T.track);
    }
    GdiFlush();
    int ic = S(24);
    for (int i = 0; i < rows && i + g_scroll < n; i++)
        if (HICON k = g_mix.apps[i + g_scroll].icon) DrawIconEx(g_cv.dc, S(20), w11RowY(1 + i + g_scroll) + S(17), k, ic, ic, 0, nullptr, DI_NORMAL);
}

// ---------------------------------------------------------------- mouse
static Hit w11At(int x, int y) {
    POINT p{ x, y };
    for (size_t i = g_hits.size(); i--;) if (PtInRect(&g_hits[i].r, p)) return g_hits[i];
    return Hit();
}
static void w11Click(int x, int y) {
    Hit k = w11At(x, y); int w = k.r.right - k.r.left;
    g_keys = false;
    switch (k.part) {
    case H_HEADER: dragWindow(); break;
    case H_PIN: setPinned(!g_pinned); break;
    case H_MENU: { POINT p{ k.r.left, k.r.bottom }; ClientToScreen(g_wnd, &p); menu(p.x, p.y); break; }
    case H_ROW: select(k.ch); break;
    case H_SLIDER: select(k.ch); startDrag(k.ch, { k.r.left, w, S(20) }, x); break;
    case H_MUTE: select(k.ch); toggleMute(k.ch); break;
    case H_EQ: select(k.ch); openEq(k.ch); break;
    case H_EQON: { Eq e = g_mix.at(k.ch).eq; e.on = !e.on; changeEq(e, true); break; }
    case H_PRESET: presetMenu(k.r.left, k.r.bottom + S(2)); break;
    case H_BAND: startBand(k.ch, { k.r.left, w, S(20) }, x); break;
    }
}
static void w11Wheel(int x, int y, int dir) {
    Hit k = w11At(x, y);
    if (k.part == H_BAND) { nudgeBand(k.ch, dir); return; }
    if (k.part == H_SLIDER || k.part == H_MUTE || (k.part == H_ROW && (!k.ch || !maxScroll()))) { nudge(k.ch, dir * 2); return; }
    if (!maxScroll() || y < S(W11_LIST)) return;
    g_scroll = max(0, min(maxScroll(), g_scroll - dir));
    int eq = eqChannel(); // el panel va debajo de su fila: si la fila sale de vista, se cierra
    if (eq && (eq - 1 < g_scroll || eq - 1 >= g_scroll + visibleRows())) g_eqOpen = false;
    layout();
}
static void w11Hover(int x, int y) {
    Hit k = w11At(x, y);
    if (k.part == g_hot.part && k.ch == g_hot.ch) return;
    g_hot = k;
    TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, g_wnd, 0 }; TrackMouseEvent(&t);
    InvalidateRect(g_wnd, nullptr, FALSE);
}
