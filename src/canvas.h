// Lienzo de baja resolucion: todo se dibuja en "pixeles logicos" y se escala
// por un factor entero, que es lo que da el aspecto pixelado.
#pragma once
#include <windows.h>
#include <string>

typedef unsigned int Color; // 0xRRGGBB

class Canvas {
public:
    int w = 0, h = 0;
    HDC dc = nullptr;
    void create(int w, int h);
    void destroy();
    void px(int x, int y, Color c) { if ((unsigned)x < (unsigned)w && (unsigned)y < (unsigned)h) bits[y * w + x] = c; }
    void fill(int x, int y, int w, int h, Color c);
    void round(float x, float y, float w, float h, float r, Color c); // rectangulo redondeado con bordes suaves
    void round(int x, int y, int w, int h, float r, Color c) { round((float)x, (float)y, (float)w, (float)h, r, c); }
    void gradient(int x, int y, int w, int h, Color top, Color bottom);
    void bevel(int x, int y, int w, int h, Color light, Color dark);
    void text(int x, int y, const std::wstring& s, Color c, int clipL = 0, int clipR = 9999);
    void digit(int x, int y, int d, Color on, Color off);       // 7 segmentos, 8x13
    void glyph(int x, int y, const char* const* rows, int n, Color c);
    void present(HDC to, int scale);
private:
    HBITMAP bmp = nullptr; HGDIOBJ old = nullptr; Color* bits = nullptr;
};

Color mix(Color a, Color b, float t);
std::wstring toFont(const std::wstring& s); // mayusculas sin acentos
