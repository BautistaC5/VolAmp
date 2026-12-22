// Amplifica una aplicacion por encima del 100% sin drivers:
//  1. se baja la sesion original a DUCK (casi inaudible),
//  2. Windows captura solo el audio de ese proceso, en coma flotante,
//  3. se amplifica, pasa por un limitador y se reproduce desde este proceso.
#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <atomic>

constexpr int RATE = 48000;
constexpr float DUCK = 0.01f; // volumen de la sesion original mientras se amplifica

// Ecualizador de tres bandas. db va de -12 a +12.
struct Eq {
    static constexpr int MAX_DB = 12;
    int  db[3] = {};      // graves, medios, agudos
    bool on = false;
    bool active() const { return on && (db[0] || db[1] || db[2]); }
    DWORD pack() const { return (db[0] + 12) | (db[1] + 12) << 8 | (db[2] + 12) << 16 | (on ? 1u << 24 : 0); }
    static Eq unpack(DWORD v) {
        Eq e; e.on = (v >> 24 & 1) != 0;
        for (int i = 0; i < 3; i++) e.db[i] = max(-MAX_DB, min(MAX_DB, int(v >> i * 8 & 255) - 12));
        return e;
    }
};

class Equalizer {
public:
    void process(float* stereo, int frames, const Eq& target); // se acerca de a poco: sin chasquidos
private:
    void design(int band);
    float now[3] = {};                   // dB aplicados en este momento
    float k[3][5] = {}, z[3][2][2] = {}; // coeficientes y memoria por banda y canal
};

// Limitador con anticipacion: la salida nunca supera CEIL y no recorta la onda.
class Limiter {
public:
    static constexpr int N = 64;            // 1,3 ms
    static constexpr float CEIL = 0.97f;
    void process(float* stereo, int frames);
private:
    float delay[N][2] = {}, need[N] = {}, held[N] = {}, env = 1, sum = N;
    int pos = 0, quiet = 0; bool ready = false;
};

HRESULT openProcessCapture(DWORD pid, HANDLE evt, IAudioClient** client, IAudioCaptureClient** cap);

class Boost {
public:
    HRESULT start(DWORD pid, float gain, const Eq& eq = Eq());   // gain = volumen final, 1 = 100%
    void setGain(float g) { gain = g; }
    void setEq(const Eq& e) { eq = e.pack(); }
    void stop();
    ~Boost() { stop(); }
    std::atomic<bool> alive{ false };       // false si se perdio el dispositivo
    std::atomic<float> inPeak{ 0 }, outPeak{ 0 }; // el que los lee los pone en cero
    std::atomic<int> gaps{ 0 }, drops{ 0 }; // cortes y descartes, para diagnostico
private:
    static DWORD WINAPI entry(void* p) { ((Boost*)p)->run(); return 0; }
    void run();
    DWORD pid = 0; std::atomic<float> gain{ 1 }; std::atomic<DWORD> eq{ 0 }; std::atomic<bool> quit{ false };
    HANDLE thread = nullptr, ready = nullptr; HRESULT result = E_FAIL;
};
WAVEFORMATEX floatFormat();
