// VolAmp: mezclador de volumen por aplicacion que vive en la bandeja del sistema.
#include "audio.h"
#include "canvas.h"
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <vector>
#include <math.h>

// ---------------------------------------------------------------- constantes
static const wchar_t* CLASS_NAME = L"VolAmpWindow";
static const wchar_t* RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT WM_TRAY = WM_APP + 10, WM_SHOWUI = WM_APP + 11, WM_QUITAPP = WM_APP + 12;
constexpr UINT TIMER_FRAME = 1, TIMER_RELOAD = 2, TIMER_ENGINE = 3;
enum { CMD_OPEN = 1, CMD_PIN, CMD_AUTORUN, CMD_EXIT, CMD_CLASSIC, CMD_WIN11 };

// Medidas del skin clasico, en pixeles logicos
constexpr int W = 220, TITLE = 14, ROW = 25, MASTER_Y = 62, EQ_Y = 89, EQ_H = 76, MAX_ROWS = 8;
constexpr int BAND_X = 52, BAND_W = 122, BAND_Y = EQ_Y + 33, BAND_H = 13;
constexpr int SL_X = 32, EQ_X = 169, EQ_W = 17, THUMB = 13, MUTE_X = 190, MUTE_W = 17;
constexpr int BARS = 17;

constexpr Color FACE1 = 0x43435F, FACE2 = 0x27273B, LIGHT = 0x7C7CA0, DARK = 0x111119;
constexpr Color LCD = 0x050805, GREEN = 0x00E810, DIM = 0x0A3A10, GOLD = 0xD8C078, GREY = 0x8C8CA8;

// ---------------------------------------------------------------- estado
static HWND g_wnd;
static HINSTANCE g_inst;
static Mixer g_mix;
static Canvas g_cv;
static HICON g_icon;
static UINT g_taskbarCreated;
static int g_scale = 2, g_sel = 0, g_scroll = 0, g_drag = -1, g_frame = 0;
static bool g_eqOpen = false;
static std::wstring g_eqKey; // app que edita el panel
static int g_band = -1;      // banda que se esta arrastrando
static bool g_pinned = false, g_moved = false;
static bool g_moving = false, g_atBottom = false; // arrastrando ahora; soltada contra la barra de tareas
static POINT g_home{};                            // donde la dejo el usuario
static ULONGLONG g_hiddenAt = 0;
static float g_hist[BARS];
static bool g_win11 = false;                // skin elegido: Windows 11 o clasico
static int  g_dpi = 96;
static int  g_rows = MAX_ROWS;              // filas que entran en el monitor
static struct Track { int x, w, thumb; } g_track; // slider que se esta arrastrando

struct Preset { const wchar_t* name; int db[3]; };
static const Preset PRESETS[] = {
    { L"Normal", { 0, 0, 0 } },
    { L"Bajos", { 7, 0, 0 } }, { L"Bajos extra", { 11, -1, 1 } }, { L"Agudos", { 0, 0, 7 } }, { L"Noche", { -7, 2, -3 } },
    { L"Rock", { 5, -3, 5 } }, { L"Pop", { -1, 4, 2 } }, { L"Electrónica", { 7, -2, 4 } }, { L"Clásica", { 3, 0, 4 } },
    { L"Hip hop", { 8, 1, 2 } }, { L"Jazz", { 3, 2, 3 } }, { L"Voz", { -6, 5, 2 } },
};
static int presetOf(const Eq& e) { // -1 = ajuste propio
    for (int i = 0; i < _countof(PRESETS); i++) if (!memcmp(PRESETS[i].db, e.db, sizeof e.db)) return i;
    return -1;
}
static int eqChannel() { // canal que edita el panel, 0 si no hay
    if (g_eqOpen) for (int i = 1; i < g_mix.count(); i++) if (g_mix.at(i).key == g_eqKey) return i;
    return 0;
}
static int listY() { return g_eqOpen ? EQ_Y + EQ_H + 3 : EQ_Y + 2; }
static int visibleRows() { return min(g_rows, max(1, (int)g_mix.apps.size())); }
static int maxScroll() { return max(0, (int)g_mix.apps.size() - g_rows); }
static int S(int v);
static void freeFonts();
static int logicalWidth() { return g_win11 ? S(380) : W; }
static int rowHeight() { return g_win11 ? S(60) : ROW; }
static int chromeHeight() { return g_win11 ? S(126) + (g_eqOpen ? S(188) : 0) : listY() + 8; } // todo menos las filas
static int logicalHeight() { return chromeHeight() + visibleRows() * rowHeight(); }
static int rowY(int ch) { return ch == 0 ? MASTER_Y : listY() + 1 + (ch - 1 - g_scroll) * ROW; }

// Pico lineal -> 0..1 en decibeles (-48 dB = 0), que es como se percibe.
static float meterLevel(float p) {
    if (p <= 0.0001f) return 0;
    return max(0.f, min(1.f, (20 * log10f(p) + 48) / 48));
}
// Posicion del slider: en las apps el 100% queda al medio y la otra mitad es el boost
static bool canBoost(int ch) { return ch && g_mix.at(ch).key[0] != L'*'; }
static int slW(int ch) { return canBoost(ch) ? 132 : 150; } // las apps dejan lugar al boton EQ
static float toPos(int ch, float v) { return !canBoost(ch) ? v : v <= 1 ? v / 2 : .5f + (v - 1) / (MAX_VOLUME - 1) / 2; }
static float fromPos(int ch, float p) {
    p = max(0.f, min(1.f, p));
    if (!canBoost(ch)) return p;
    if (fabsf(p - .5f) < .025f) return 1; // iman en el 100%
    return p < .5f ? p * 2 : 1 + (p - .5f) * 2 * (MAX_VOLUME - 1);
}
static Color heat(float t) { // verde -> amarillo -> rojo
    return t < .5f ? mix(0x18B020, 0xE0D020, t * 2) : mix(0xE0D020, 0xF03018, t * 2 - 1);
}

// ---------------------------------------------------------------- dibujo
static const char* SPK[] = {"...#", "..##", "####", "####", "####", "..##", "...#"};
static const char* WAVES[] = {".#.", "#.#", ".##", ".##", ".##", "#.#", ".#."};
static const char* CROSS[] = {"...", "#.#", "#.#", ".#.", "#.#", "#.#", "..."};
static const char* PIN[] = {".###.", ".###.", "#####", "..#..", "..#.."};
static const char* CLOSE[] = {"#...#", ".#.#.", "..#..", ".#.#.", "#...#"};

static void button(int x, int y, int w, int h, bool down) {
    g_cv.gradient(x, y, w, h, down ? 0x1C1C2A : 0x5C5C7C, down ? 0x2A2A3E : 0x36364E);
    g_cv.bevel(x, y, w, h, down ? DARK : 0x9A9ABC, down ? LIGHT : DARK);
}

static void drawRow(int ch) {
    Channel& c = g_mix.at(ch);
    int y = rowY(ch), SL_W = slW(ch);
    bool sel = ch == g_sel;
    if (sel && ch) g_cv.fill(8, y, W - 16, ROW - 1, 0x10183C);
    if (!c.icon) g_cv.glyph(15, y + 9, SPK, 7, ch ? GREY : GOLD), g_cv.glyph(20, y + 9, WAVES, 7, ch ? GREY : GOLD);

    wchar_t pct[8]; swprintf_s(pct, L"%d%%", (int)(c.volume * 100 + .5f));
    int pw = (int)wcslen(pct) * 6 - 1;
    Color tc = c.muted ? 0x707070 : ch == 0 ? GOLD : sel ? 0xFFFFFF : GREEN;
    g_cv.text(SL_X, y + 3, toFont(ch ? c.name : L"MASTER"), tc, 0, SL_X + SL_W - pw - 5);
    g_cv.text(SL_X + SL_W - pw, y + 3, pct, tc);

    // Pista: se llena con el color segun el volumen, como el slider clasico
    float pos = toPos(ch, c.volume);
    int sy = y + 13, fillw = (int)((SL_W - 2) * pos);
    g_cv.fill(SL_X, sy, SL_W, 7, DARK);
    g_cv.bevel(SL_X, sy, SL_W, 7, 0x08080C, 0x50506C);
    Color fc = c.muted ? 0x404048 : heat(pos);
    for (int x = 0; x < fillw; x++) if (x % 3 != 2) g_cv.fill(SL_X + 1 + x, sy + 1, 1, 5, x % 3 ? mix(fc, 0, .3f) : fc);
    if (canBoost(ch)) g_cv.fill(SL_X + SL_W / 2 - 1, sy - 2, 2, 11, GREY); // marca del 100%
    int tx = SL_X + (int)((SL_W - THUMB) * pos + .5f);
    button(tx, sy - 1, THUMB, 9, g_drag == ch);
    for (int i = -2; i <= 2; i += 2) g_cv.fill(tx + THUMB / 2 + i, sy + 1, 1, 5, 0x20202E);

    // Nivel de sonido en vivo
    int lv = c.muted ? 0 : (int)(meterLevel(c.peak) * SL_W);
    for (int x = 0; x < SL_W; x += 2) g_cv.fill(SL_X + x, y + 22, 1, 2, x < lv ? heat(x / (float)SL_W) : 0x1C1C28);

    if (canBoost(ch)) {
        button(EQ_X, y + 6, EQ_W, 13, ch == eqChannel());
        g_cv.text(EQ_X + 3, y + 9, L"EQ", c.eq.active() ? GREEN : 0xD8D8E8);
    }
    button(MUTE_X, y + 6, MUTE_W, 13, c.muted);
    g_cv.glyph(MUTE_X + 4, y + 9, SPK, 7, c.muted ? 0xF04030 : 0xD8D8E8);
    g_cv.glyph(MUTE_X + 9, y + 9, c.muted ? CROSS : WAVES, 7, c.muted ? 0xF04030 : 0xD8D8E8);
}

static void drawEq() {
    int ch = eqChannel();
    if (!ch) return;
    const Eq& e = g_mix.at(ch).eq;
    g_cv.fill(6, EQ_Y, W - 12, EQ_H, 0x1E1E2E);
    g_cv.bevel(6, EQ_Y, W - 12, EQ_H, DARK, LIGHT);
    g_cv.text(11, EQ_Y + 4, L"EQ: " + toFont(g_mix.at(ch).name), GOLD, 0, 198);
    button(203, EQ_Y + 3, 9, 9, false); g_cv.glyph(205, EQ_Y + 5, CLOSE, 5, 0xE0E0F0);

    // Encendido, y preset con flechas
    button(11, EQ_Y + 15, 35, 13, e.on);
    g_cv.fill(15, EQ_Y + 20, 3, 3, e.on ? GREEN : 0x402020);
    g_cv.text(23, EQ_Y + 18, e.on ? L"ON" : L"OFF", e.on ? GREEN : 0xD8D8E8);
    button(52, EQ_Y + 15, 13, 13, false);  g_cv.text(56, EQ_Y + 18, L"<", 0xE0E0F0);
    button(196, EQ_Y + 15, 13, 13, false); g_cv.text(200, EQ_Y + 18, L">", 0xE0E0F0);
    g_cv.fill(68, EQ_Y + 15, 125, 13, LCD); g_cv.bevel(68, EQ_Y + 15, 125, 13, DARK, 0x50506C);
    int p = presetOf(e);
    std::wstring name = p < 0 ? L"PERSONALIZADO" : toFont(PRESETS[p].name);
    g_cv.text(68 + (125 - (int)name.size() * 6) / 2, EQ_Y + 18, name, e.on ? GREEN : 0x707070);

    static const wchar_t* NAMES[] = { L"GRAVES", L"MEDIOS", L"AGUDOS" };
    for (int b = 0; b < 3; b++) {
        int y = BAND_Y + b * BAND_H, mid = BAND_X + BAND_W / 2;
        int tx = BAND_X + (e.db[b] + Eq::MAX_DB) * (BAND_W - THUMB) / (2 * Eq::MAX_DB), tc = tx + THUMB / 2;
        g_cv.text(11, y + 2, NAMES[b], e.on ? GREEN : 0x707070);
        g_cv.fill(BAND_X, y + 2, BAND_W, 7, DARK); g_cv.bevel(BAND_X, y + 2, BAND_W, 7, 0x08080C, 0x50506C);
        Color col = e.on ? heat(abs(e.db[b]) / (float)Eq::MAX_DB) : 0x404048;
        for (int x = min(mid, tc); x < max(mid, tc); x++) if (x % 3 != 2) g_cv.fill(x, y + 3, 1, 5, col);
        g_cv.fill(mid - 1, y, 2, 11, GREY);
        button(tx, y + 1, THUMB, 9, g_band == b);
        for (int i = -2; i <= 2; i += 2) g_cv.fill(tx + THUMB / 2 + i, y + 3, 1, 5, 0x20202E);
        wchar_t t[8]; swprintf_s(t, e.db[b] ? L"%+d" : L"0", e.db[b]);
        g_cv.text(210 - (int)wcslen(t) * 6, y + 2, t, e.on ? GREEN : 0x707070);
    }
}

static void draw() {
    int H = g_cv.h;
    g_cv.gradient(0, 0, W, H, FACE1, FACE2);
    g_cv.bevel(0, 0, W, H, LIGHT, DARK);

    // Barra de titulo
    g_cv.gradient(2, 2, W - 4, TITLE - 3, 0x30304A, 0x1A1A2A);
    for (int y = 5; y <= 9; y += 2) { g_cv.fill(6, y, 74, 1, GOLD); g_cv.fill(126, y, 62, 1, GOLD); }
    g_cv.text(86, 4, L"VOLAMP", 0xFFFFFF);
    button(192, 3, 10, 9, g_pinned);  g_cv.glyph(194, 5, PIN, 5, g_pinned ? GREEN : 0xE0E0F0);
    button(205, 3, 10, 9, false);     g_cv.glyph(207, 5, CLOSE, 5, 0xE0E0F0);

    // Pantalla LCD
    g_cv.fill(6, 17, W - 12, 42, LCD);
    g_cv.bevel(6, 17, W - 12, 42, DARK, LIGHT);
    for (int y = 19; y < 57; y += 2) for (int x = 8 + (y / 2 & 1); x < W - 8; x += 4) g_cv.px(x, y, 0x0C1A10);
    Channel& s = g_mix.at(g_sel);
    int v = (int)(s.volume * 100 + .5f);
    Color on = s.muted ? 0x787878 : GREEN;
    g_cv.digit(14, 21, v >= 100 ? v / 100 : 10, on, 0x06200A);
    g_cv.digit(25, 21, v >= 10 ? v / 10 % 10 : 10, on, 0x06200A);
    g_cv.digit(36, 21, v % 10, on, 0x06200A);
    g_cv.text(48, 29, L"%", on);
    g_cv.text(49, 20, L"BOOST", g_sel && s.volume > 1 ? 0xF0A020 : DIM);

    for (int b = 0; b < BARS; b++) {
        int n = (int)(g_hist[b] * 19 + .5f);
        for (int k = 0; k < 19; k++) g_cv.fill(12 + b * 4, 56 - k, 3, 1, k < n ? heat(k / 19.f) : k ? LCD : DIM);
    }

    // Nombre en marquesina
    g_cv.fill(86, 20, 126, 11, 0x0A140C); g_cv.bevel(86, 20, 126, 11, DARK, 0x2A3A2C);
    std::wstring t = toFont(g_mix.hasDevice() ? s.name : L"Sin dispositivo de audio");
    if (t.size() > 20) {
        t += L"  ***  ";
        int len = (int)t.size() * 6, off = g_frame / 2 % len;
        g_cv.text(89 - off, 22, t, GREEN, 89, 210);
        g_cv.text(89 - off + len, 22, t, GREEN, 89, 210);
    } else g_cv.text(89, 22, t, GREEN);
    if (g_mix.engineFailed(s.key)) g_cv.text(89, 35, L"EFECTO NO DISPONIBLE", 0xF04030);
    else g_cv.text(89, 35, toFont(g_mix.deviceName).substr(0, 20), 0x209030);
    g_cv.text(89, 47, std::to_wstring(g_mix.apps.size()) + L" APPS", 0x209030);
    g_cv.text(139, 47, L"MUTE", s.muted ? 0xF04030 : DIM);
    g_cv.text(175, 47, L"AUDIO", g_mix.master.peak > .0005f ? GREEN : DIM);

    drawRow(0);
    drawEq();

    // Lista de aplicaciones
    int LIST_Y = listY();
    int rows = visibleRows(), n = (int)g_mix.apps.size();
    g_cv.fill(6, LIST_Y - 1, W - 12, rows * ROW + 3, 0x08080E);
    g_cv.bevel(6, LIST_Y - 1, W - 12, rows * ROW + 3, DARK, LIGHT);
    if (!n) g_cv.text(38, LIST_Y + 9, L"NINGUNA APP CON SONIDO", GREY);
    for (int i = 0; i < rows && i + g_scroll < n; i++) drawRow(1 + i + g_scroll);
    if (n > rows) {
        int h = rows * ROW, th = h * rows / n;
        g_cv.fill(209, LIST_Y + 1, 3, h, 0x1C1C28);
        g_cv.fill(209, LIST_Y + 1 + (h - th) * g_scroll / maxScroll(), 3, th, GOLD);
    }
    // Los iconos van al final: GDI dibuja sobre el mismo bitmap
    GdiFlush();
    for (int i = 0; i < rows && i + g_scroll < n; i++)
        if (HICON ic = g_mix.apps[i + g_scroll].icon)
            DrawIconEx(g_cv.dc, 12, rowY(1 + i + g_scroll) + 5, ic, 16, 16, 0, nullptr, DI_NORMAL);
}

// ---------------------------------------------------------------- ventana
static void layout() { // ajusta tamano y posicion al contenido
    g_sel = min(g_sel, g_mix.count() - 1);
    g_scroll = min(g_scroll, maxScroll());
    HMONITOR mon = MonitorFromWindow(g_moved ? g_wnd : FindWindowW(L"Shell_TrayWnd", nullptr), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof mi }; GetMonitorInfoW(mon, &mi);
    if (!g_moved) SetWindowPos(g_wnd, nullptr, mi.rcWork.left, mi.rcWork.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    int dpi = GetDpiForWindow(g_wnd);
    if (dpi != g_dpi) { g_dpi = dpi; freeFonts(); }
    g_scale = g_win11 ? 1 : max(1, g_dpi * 2 / 96); // Windows 11 dibuja en pixeles reales
    int room = mi.rcWork.bottom - mi.rcWork.top - 24; // primero se muestran menos filas, despues se achica
    while (g_scale > 1 && (room / g_scale - chromeHeight()) / rowHeight() < 3) g_scale--;
    g_rows = max(1, min(MAX_ROWS, (room / g_scale - chromeHeight()) / rowHeight()));
    g_scroll = min(g_scroll, maxScroll());
    if (int e = g_win11 ? eqChannel() : 0) g_scroll = max(min(g_scroll, e - 1), e - g_rows); // el panel va debajo de su fila
    int w = logicalWidth() * g_scale, h = logicalHeight() * g_scale;
    if (g_cv.h != logicalHeight() || g_cv.w != logicalWidth()) g_cv.create(logicalWidth(), logicalHeight());
    RECT r; GetWindowRect(g_wnd, &r);
    int x = mi.rcWork.right - w - 12, y = mi.rcWork.bottom - h - 12;
    if (g_moving) { x = r.left; y = r.top; }
    else if (g_moved) { // se parte siempre de donde la dejaron: si sube para que entre el ecualizador, al cerrarlo vuelve
        x = g_home.x;
        if (!g_atBottom) y = min(g_home.y, max(mi.rcWork.top, mi.rcWork.bottom - h));
    }
    SetWindowPos(g_wnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static bool dragging() { return g_drag >= 0 || g_band >= 0; }
static void endDrag() { // guarda lo que se estaba moviendo
    int d = g_drag, b = g_band; g_drag = g_band = -1;
    if (d >= 0) g_mix.save(d);
    if (b >= 0) if (int ch = eqChannel()) g_mix.setEq(ch, g_mix.at(ch).eq, true);
    if (GetCapture() == g_wnd) ReleaseCapture();
}

static void reload() {
    endDrag(); // los indices pueden cambiar
    std::wstring key = g_mix.at(min(g_sel, g_mix.count() - 1)).key;
    g_mix.load();
    g_sel = 0;
    for (int i = 1; i < g_mix.count(); i++) if (g_mix.at(i).key == key) g_sel = i;
    if (!eqChannel()) g_eqOpen = false; // se cerro la app que se estaba ecualizando
    layout();
}

// Mientras haya boost o ecualizador se controla dos veces por segundo; si no, no queda ningun timer
static void armEngineTimer() { if (g_mix.processing()) SetTimer(g_wnd, TIMER_ENGINE, 500, nullptr); }

static void applySkin();
static void startFrames() { SetTimer(g_wnd, TIMER_FRAME, g_win11 ? 330 : 33, nullptr); } // el skin de Windows 11 no anima

static void showUI() {
    if (!IsWindowVisible(g_wnd)) {
        applySkin();
        reload();
        ShowWindow(g_wnd, SW_SHOW);
        startFrames();
    }
    SetForegroundWindow(g_wnd);
}

static void hideUI() { // oculta solo se esperan eventos
    KillTimer(g_wnd, TIMER_FRAME); KillTimer(g_wnd, TIMER_RELOAD);
    ShowWindow(g_wnd, SW_HIDE);
    if (!g_pinned) g_moved = false; // la proxima vez abre en su lugar
    endDrag();
    armEngineTimer();
    g_mix.unload(); g_cv.destroy(); freeFonts();
    HeapCompact(GetProcessHeap(), 0); // devuelve a Windows lo que ocupaban las imagenes
    g_hiddenAt = GetTickCount64();
    if (!g_mix.processing()) SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

static int channelAt(int x, int y) {
    if (y >= MASTER_Y && y < MASTER_Y + ROW) return 0;
    if (y > listY() && x >= 6 && x < W - 6) {
        int i = (y - listY() - 1) / ROW;
        if (i < visibleRows() && i + g_scroll < (int)g_mix.apps.size()) return 1 + i + g_scroll;
    }
    return -1;
}
static void select(int ch) {
    g_sel = max(0, min(ch, g_mix.count() - 1));
    if (!g_win11 && g_eqOpen && canBoost(g_sel)) g_eqKey = g_mix.at(g_sel).key; // el panel sigue a la seleccion
    int i = g_sel - 1;
    if (i >= 0) g_scroll = max(min(g_scroll, i), i - g_rows + 1);
}
static void dragTo(int x) {
    g_mix.setVolume(g_drag, fromPos(g_drag, (x - g_track.x - g_track.thumb / 2) / (float)(g_track.w - g_track.thumb)));
    armEngineTimer();
}
static void startDrag(int ch, Track t, int x) { g_drag = ch; g_track = t; SetCapture(g_wnd); dragTo(x); }
static void nudge(int ch, int steps) {
    float v = floorf(g_mix.at(ch).volume * 100 + .5f);
    // De a 2% hasta 100 y de a 10% en la zona de boost, siempre frenando en 100
    float n = v > 100 || (v == 100 && steps > 0) ? max(100.f, v + steps * 5) : min(100.f, v + steps);
    g_mix.setVolume(ch, n / 100);
    g_mix.save(ch);
    armEngineTimer();
}
// ---------------------------------------------------------------- panel del ecualizador
static void openEq(int ch) { // el mismo boton lo abre y lo cierra
    bool close = !canBoost(ch) || eqChannel() == ch;
    g_eqOpen = !close;
    if (g_eqOpen) g_eqKey = g_mix.at(ch).key;
    layout();
}
static void changeEq(const Eq& e, bool commit) {
    if (int ch = eqChannel()) { g_mix.setEq(ch, e, commit); armEngineTimer(); }
}
static void usePreset(int p) {
    int ch = eqChannel();
    if (!ch) return;
    Eq e; e.on = true; memcpy(e.db, PRESETS[p].db, sizeof e.db);
    changeEq(e, true);
}
static void presetMenu(int x, int y) {
    HMENU m = CreatePopupMenu();
    int cur = presetOf(g_mix.at(eqChannel()).eq);
    for (int i = 0; i < _countof(PRESETS); i++) {
        if (i == 1 || i == 5 || i == 11) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING | (i == cur ? MF_CHECKED : 0), i + 1, PRESETS[i].name);
    }
    POINT p{ x * g_scale, y * g_scale }; ClientToScreen(g_wnd, &p);
    int c = TrackPopupMenu(m, TPM_RETURNCMD, p.x, p.y, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (c) usePreset(c - 1);
}
static void dragBand(int x) {
    int ch = eqChannel();
    if (!ch) return;
    Eq e = g_mix.at(ch).eq; e.on = true; // mover un control lo enciende
    float p = (x - g_track.x - g_track.thumb / 2) / (float)(g_track.w - g_track.thumb);
    e.db[g_band] = max(-Eq::MAX_DB, min(Eq::MAX_DB, (int)floorf(p * 2 * Eq::MAX_DB + .5f) - Eq::MAX_DB));
    changeEq(e, false);
}
static void startBand(int b, Track t, int x) { g_band = b; g_track = t; SetCapture(g_wnd); dragBand(x); }
static void nudgeBand(int b, int step) {
    int ch = eqChannel();
    if (!ch) return;
    Eq e = g_mix.at(ch).eq; e.on = true;
    e.db[b] = max(-Eq::MAX_DB, min(Eq::MAX_DB, e.db[b] + step));
    changeEq(e, true);
}
static int bandAt(int x, int y) {
    return x >= BAND_X - 2 && x < BAND_X + BAND_W + 2 && y >= BAND_Y && y < BAND_Y + 3 * BAND_H ? (y - BAND_Y) / BAND_H : -1;
}
static void clickEq(int x, int y) {
    int ch = eqChannel();
    if (!ch) return;
    Eq e = g_mix.at(ch).eq;
    if (y < EQ_Y + 13) { if (x >= 202) openEq(ch); }
    else if (y < EQ_Y + 29) {
        constexpr int N = _countof(PRESETS); int p = presetOf(e);
        if (x < 47) { e.on = !e.on; changeEq(e, true); }
        else if (x < 66) usePreset(p <= 0 ? N - 1 : p - 1);
        else if (x < 194) presetMenu(68, EQ_Y + 28);
        else usePreset((p + 1) % N);
    }
    else if (bandAt(x, y) >= 0) startBand(bandAt(x, y), { BAND_X, BAND_W, THUMB }, x);
}

static void toggleMute(int ch) { g_mix.setMute(ch, !g_mix.at(ch).muted); g_mix.save(ch); }

// ---------------------------------------------------------------- bandeja e inicio
static void addTray() {
    NOTIFYICONDATAW n{ sizeof n }; n.hWnd = g_wnd; n.uID = 1;
    n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    n.uCallbackMessage = WM_TRAY; n.hIcon = g_icon; wcscpy_s(n.szTip, L"VolAmp");
    Shell_NotifyIconW(NIM_ADD, &n);
    n.uVersion = NOTIFYICON_VERSION_4; Shell_NotifyIconW(NIM_SETVERSION, &n);
}
static bool autorun() { return !RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, L"VolAmp", RRF_RT_REG_SZ, nullptr, nullptr, nullptr); }
static void setAutorun(bool on) {
    if (!on) { RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"VolAmp"); return; }
    wchar_t p[1024]; GetModuleFileNameW(nullptr, p, _countof(p));
    std::wstring cmd = L"\"" + std::wstring(p) + L"\" --tray";
    RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"VolAmp", REG_SZ, cmd.c_str(), (DWORD)(cmd.size() + 1) * 2);
}
// ---------------------------------------------------------------- skins
static bool savedWin11() {
    wchar_t b[32]; DWORD n = sizeof b;
    return !RegGetValueW(HKEY_CURRENT_USER, L"Software\\VolAmp", L"Skin", RRF_RT_REG_SZ, nullptr, b, &n) && !wcscmp(b, L"win11");
}
static void loadTheme();
static void applySkin() {
    g_win11 = savedWin11();
    if (g_win11) loadTheme();
    g_mix.iconSize = g_win11 ? MulDiv(24, GetDpiForWindow(g_wnd), 96) : 16;
    DWORD corners = g_win11 ? 2 : 1; // DWMWCP_ROUND / DWMWCP_DONOTROUND; Windows 10 lo ignora
    DwmSetWindowAttribute(g_wnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corners, sizeof corners);
}
static void chooseSkin(bool win11) {
    const wchar_t* v = win11 ? L"win11" : L"clasico";
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\VolAmp", L"Skin", REG_SZ, v, (DWORD)(wcslen(v) + 1) * 2);
    if (IsWindowVisible(g_wnd)) { applySkin(); reload(); startFrames(); }
    showUI();
}

static void setPinned(bool p) {
    g_pinned = p;
    if (!p) { g_moved = false; if (IsWindowVisible(g_wnd)) layout(); }
}
static void dragWindow() {
    RECT a, b; GetWindowRect(g_wnd, &a);
    bool before = g_moved;
    ReleaseCapture(); g_moved = g_moving = true;
    SendMessageW(g_wnd, WM_NCLBUTTONDOWN, HTCAPTION, (LPARAM)GetMessagePos()); // Windows se encarga de arrastrar; vuelve al soltar
    g_moving = false;
    GetWindowRect(g_wnd, &b);
    if (a.left == b.left && a.top == b.top) g_moved = before; // fue solo un clic
    else {
        MONITORINFO mi{ sizeof mi }; GetMonitorInfoW(MonitorFromWindow(g_wnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        int snap = MulDiv(32, g_dpi, 96);
        g_home = { b.left, b.top };
        g_atBottom = b.bottom > mi.rcWork.bottom - snap;
        if (g_atBottom && b.right > mi.rcWork.right - snap && (mi.dwFlags & MONITORINFOF_PRIMARY)) g_moved = false; // de vuelta en su lugar
    }
    if (IsWindowVisible(g_wnd)) layout();
}

static void menu(int x, int y) {
    HMENU m = CreatePopupMenu(), sk = CreatePopupMenu();
    bool win11 = savedWin11();
    AppendMenuW(sk, MF_STRING, CMD_CLASSIC, L"Clásico");
    AppendMenuW(sk, MF_STRING, CMD_WIN11, L"Windows 11");
    CheckMenuRadioItem(sk, CMD_CLASSIC, CMD_WIN11, win11 ? CMD_WIN11 : CMD_CLASSIC, MF_BYCOMMAND);
    AppendMenuW(m, MF_STRING, CMD_OPEN, L"Abrir");
    AppendMenuW(m, MF_STRING | (g_pinned ? MF_CHECKED : 0), CMD_PIN, L"Mantener visible");
    AppendMenuW(m, MF_STRING | (autorun() ? MF_CHECKED : 0), CMD_AUTORUN, L"Iniciar con Windows");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sk, L"Skin");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CMD_EXIT, L"Salir");
    SetMenuDefaultItem(m, CMD_OPEN, FALSE);
    SetForegroundWindow(g_wnd);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (c == CMD_OPEN) showUI();
    if (c == CMD_PIN) { setPinned(!g_pinned); if (g_pinned) showUI(); }
    if (c == CMD_CLASSIC || c == CMD_WIN11) chooseSkin(c == CMD_WIN11);
    if (c == CMD_AUTORUN) setAutorun(!autorun());
    if (c == CMD_EXIT) DestroyWindow(g_wnd);
}

#include "win11_view.h"

static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_taskbarCreated && msg) { addTray(); return 0; } // se reinicio el Explorador
    int x = GET_X_LPARAM(lp) / g_scale, y = GET_Y_LPARAM(lp) / g_scale;
    bool visible = IsWindowVisible(h) != 0;
    switch (msg) {
    case WM_TRAY:
        if (LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT) {
            // El propio clic en la bandeja ya la oculto al sacarle el foco
            if (visible) hideUI(); else if (GetTickCount64() - g_hiddenAt > 300) showUI();
        } else if (LOWORD(lp) == WM_CONTEXTMENU) menu(GET_X_LPARAM(wp), GET_Y_LPARAM(wp));
        return 0;
    case WM_SHOWUI: showUI(); return 0;
    case WM_QUITAPP: DestroyWindow(h); return 0;
    case WM_ENDSESSION: if (wp) g_mix.shutdown(); return 0; // apagado: devuelve los volumenes
    case WM_AUDIO_NEWSESSION: {
        auto* s = (IAudioSessionControl*)lp;
        g_mix.applySaved(s); s->Release();
        armEngineTimer();
        if (visible) SetTimer(h, TIMER_RELOAD, 200, nullptr);
        return 0;
    }
    case WM_AUDIO_NEWDEVICE:
        g_mix.openDevice();
        armEngineTimer();
        if (visible) reload();
        return 0;
    case WM_TIMER:
        if (wp == TIMER_RELOAD) {
            if (dragging()) return 0; // reintenta al soltar el slider
            KillTimer(h, TIMER_RELOAD); reload(); return 0;
        }
        if (wp == TIMER_ENGINE) {
            if (!dragging()) g_mix.watchEngines();
            if (!g_mix.processing()) KillTimer(h, TIMER_ENGINE);
            return 0;
        }
        g_frame++;
        if (!g_win11) g_mix.pollPeaks();
        if (g_frame % 2 == 0) {
            memmove(g_hist, g_hist + 1, sizeof(float) * (BARS - 1));
            g_hist[BARS - 1] = meterLevel(g_mix.master.peak);
        }
        if ((g_win11 || g_frame % 10 == 0) && !dragging() && g_mix.poll()) reload();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        if (g_cv.dc) { if (g_win11) drawW11(); else draw(); g_cv.present(dc, g_scale); }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && visible && !g_pinned) hideUI();
        return 0;
    case WM_RBUTTONUP: { POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; ClientToScreen(h, &p); menu(p.x, p.y); return 0; }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        if (g_win11) { w11Click(x, y); InvalidateRect(h, nullptr, FALSE); return 0; }
        if (y < TITLE) {
            if (x >= 204) { hideUI(); return 0; }
            if (x >= 191) { setPinned(!g_pinned); return 0; }
            dragWindow();
            return 0;
        }
        if (g_eqOpen && y >= EQ_Y && y < EQ_Y + EQ_H) { clickEq(x, y); InvalidateRect(h, nullptr, FALSE); return 0; }
        int ch = channelAt(x, y);
        if (ch < 0) return 0;
        if (canBoost(ch) && x >= EQ_X && x < EQ_X + EQ_W) { openEq(ch); select(ch); return 0; } // antes de select: compara con el panel actual
        select(ch);
        if (x >= MUTE_X && x < MUTE_X + MUTE_W) toggleMute(ch);
        else if (x >= SL_X - 2 && x < SL_X + slW(ch) + 2 && y >= rowY(ch) + 11) startDrag(ch, { SL_X, slW(ch), THUMB }, x);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_drag >= 0) dragTo(x);
        if (g_band >= 0) dragBand(x);
        if (dragging()) InvalidateRect(h, nullptr, FALSE);
        else if (g_win11) w11Hover(x, y);
        return 0;
    case WM_MOUSELEAVE: g_hot = Hit(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONUP: case WM_CAPTURECHANGED: if (dragging()) { endDrag(); InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_MOUSEWHEEL: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; ScreenToClient(h, &p);
        p.x /= g_scale; p.y /= g_scale;
        if (g_win11) { w11Wheel(p.x, p.y, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1); InvalidateRect(h, nullptr, FALSE); return 0; }
        int band = eqChannel() ? bandAt(p.x, p.y) : -1;
        if (band >= 0) { nudgeBand(band, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1); return 0; }
        int ch = channelAt(p.x, p.y), dir = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1;
        if (ch < 0) return 0;
        // Con lista larga: sobre el icono o el nombre desplaza, sobre el slider cambia el volumen
        if (ch && maxScroll() && (p.x < SL_X || p.y < rowY(ch) + 11)) g_scroll = max(0, min(maxScroll(), g_scroll - dir));
        else { select(ch); nudge(ch, dir * 2); }
        return 0;
    }
    case WM_KEYDOWN:
        g_keys = true;
        InvalidateRect(h, nullptr, FALSE);
        switch (wp) {
        case VK_ESCAPE: hideUI(); break;
        case VK_UP: select(g_sel - 1); break;
        case VK_DOWN: select(g_sel + 1); break;
        case VK_LEFT: nudge(g_sel, -2); break;
        case VK_RIGHT: nudge(g_sel, 2); break;
        case 'M': toggleMute(g_sel); break;
        case 'E': openEq(g_sel); break;
        }
        return 0;
    case WM_SETTINGCHANGE: if (visible && g_win11) { loadTheme(); InvalidateRect(h, nullptr, FALSE); } return 0; // tema o acento
    case WM_DPICHANGED: if (visible) layout(); return 0;
    case WM_DISPLAYCHANGE: g_moved = false; if (visible) layout(); return 0;
    case WM_CLOSE: hideUI(); return 0;
    case WM_DESTROY: {
        NOTIFYICONDATAW n{ sizeof n }; n.hWnd = h; n.uID = 1; Shell_NotifyIconW(NIM_DELETE, &n);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int) {
    g_inst = inst;
    bool toTray = wcsstr(args, L"--tray") != nullptr, quit = wcsstr(args, L"--quit") != nullptr;
    CreateMutexW(nullptr, FALSE, L"VolAmpSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) { // ya esta abierta: se muestra esa
        HWND other = FindWindowW(CLASS_NAME, nullptr);
        if (other && quit) { // cierre ordenado: espera a que se devuelvan los volumenes
            DWORD pid; GetWindowThreadProcessId(other, &pid);
            HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
            PostMessageW(other, WM_QUITAPP, 0, 0);
            if (p) { WaitForSingleObject(p, 5000); CloseHandle(p); }
            return 0;
        }
        if (other && !toTray) {
            DWORD pid; GetWindowThreadProcessId(other, &pid); AllowSetForegroundWindow(pid);
            PostMessageW(other, WM_SHOWUI, 0, 0);
        }
        return 0;
    }
    if (quit) return 0;
    // Menus oscuros si Windows esta en modo oscuro. La funcion no tiene nombre publico, solo numero.
    if (HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        if (auto mode = (int(WINAPI*)(int))GetProcAddress(ux, MAKEINTRESOURCEA(135))) mode(1);
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
    g_icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    WNDCLASSEXW wc{ sizeof wc }; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.hIcon = wc.hIconSm = g_icon; wc.style = CS_DBLCLKS | CS_DROPSHADOW;
    RegisterClassExW(&wc);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, CLASS_NAME, L"VolAmp", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, inst, nullptr);
    if (!g_wnd || !g_mix.init(g_wnd)) return 1;
    addTray();
    armEngineTimer();
    if (toTray) hideUI(); else showUI();

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    g_mix.shutdown(); g_cv.destroy();
    CoUninitialize();
    return 0;
}
