// Prueba del boost con un tono propio y muy bajo. No toca el volumen de otras apps.
#include "../src/boost.h"
#include <audiopolicy.h>
#include <stdio.h>
#include <math.h>
#include <vector>
#include <string>
using Microsoft::WRL::ComPtr;
static const double PI2 = 6.283185307179586;

static ComPtr<IMMDevice> device() {
    ComPtr<IMMDeviceEnumerator> e; ComPtr<IMMDevice> d;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e));
    e->GetDefaultAudioEndpoint(eRender, eMultimedia, &d); return d;
}
static int player(bool click) { // proceso hijo: la "app" a amplificar
    ComPtr<IAudioClient> c; ComPtr<IAudioRenderClient> r; UINT32 size, pad; WAVEFORMATEX f = floatFormat();
    device()->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)c.GetAddressOf());
    if (FAILED(c->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 1000000, 0, &f, nullptr))) return 1;
    c->GetBufferSize(&size); c->GetService(IID_PPV_ARGS(&r)); c->Start();
    for (long long t = 0; t < RATE * 40LL;) {
        c->GetCurrentPadding(&pad); UINT32 n = size - pad; float* o;
        if (n && SUCCEEDED(r->GetBuffer(n, (BYTE**)&o))) {
            for (UINT32 i = 0; i < n; i++, t++) {
                double s = click ? (t % (RATE / 2) < 96 ? sin(PI2 * 2000 * t / RATE) : 0) : sin(PI2 * 440 * t / RATE);
                o[i * 2] = o[i * 2 + 1] = float(0.01 * s);
            }
            r->ReleaseBuffer(n, 0);
        }
        Sleep(20);
    }
    return 0;
}
static PROCESS_INFORMATION spawn(const wchar_t* arg) {
    wchar_t exe[1024]; GetModuleFileNameW(nullptr, exe, 1024);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" " + arg;
    STARTUPINFOW si{ sizeof si }; PROCESS_INFORMATION pi{};
    CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    Sleep(700); return pi;
}
static ComPtr<ISimpleAudioVolume> session(DWORD pid) {
    ComPtr<IAudioSessionManager2> m; ComPtr<IAudioSessionEnumerator> l; int n = 0;
    device()->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)m.GetAddressOf());
    m->GetSessionEnumerator(&l); l->GetCount(&n);
    for (int i = 0; i < n; i++) {
        ComPtr<IAudioSessionControl> s; ComPtr<IAudioSessionControl2> s2; ComPtr<ISimpleAudioVolume> v; DWORD p = 0;
        l->GetSession(i, &s); s.As(&s2); s2->GetProcessId(&p);
        if (p == pid) { s.As(&v); return v; }
    }
    return nullptr;
}
struct Rec { ComPtr<IAudioClient> c; ComPtr<IAudioCaptureClient> cap; HANDLE e = CreateEventW(0, 0, 0, 0);
    std::vector<float> x; std::vector<double> t; int silent = 0;
    HRESULT open(DWORD pid) { return openProcessCapture(pid, e, &c, &cap); }
    void pull() { UINT32 n; while (SUCCEEDED(cap->GetNextPacketSize(&n)) && n) { BYTE* d; DWORD f; UINT64 q;
        if (FAILED(cap->GetBuffer(&d, &n, &f, nullptr, &q))) return;
        for (UINT32 i = 0; i < n; i++) { x.push_back(f & AUDCLNT_BUFFERFLAGS_SILENT ? 0 : ((float*)d)[i * 2]); t.push_back(q / 1e4 + i * 1000. / RATE); }
        cap->ReleaseBuffer(n); } }
    void run(int ms) { x.clear(); t.clear(); for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end;) { WaitForSingleObject(e, 20); pull(); } }
};
// Ajusta un seno de 440 Hz: devuelve amplitud y residuo (distorsion + ruido) en dB
static void fit(const std::vector<float>& x, double& amp, double& res) {
    int n = (int)x.size() / 1200 * 1200; double a = 0, b = 0, e = 0; // 1200 muestras = 11 ciclos exactos
    for (int i = 0; i < n; i++) { a += x[i] * sin(PI2 * 440 * i / RATE); b += x[i] * cos(PI2 * 440 * i / RATE); }
    if (!n) { amp = res = 0; return; }
    a *= 2. / n; b *= 2. / n; amp = sqrt(a * a + b * b);
    for (int i = 0; i < n; i++) { double d = x[i] - a * sin(PI2 * 440 * i / RATE) - b * cos(PI2 * 440 * i / RATE); e += d * d; }
    res = 20 * log10(sqrt(e / n) / (amp / sqrt(2.) + 1e-12) + 1e-12);
}
static std::vector<double> onsets(const Rec& r, float th) { std::vector<double> v; double last = -1e9;
    for (size_t i = 0; i < r.x.size(); i++) if (fabsf(r.x[i]) > th) { if (r.t[i] - last > 100) v.push_back(r.t[i]); last = r.t[i]; } return v; }
static double cpu() { FILETIME a, b, k, u; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u); return ((((ULONGLONG)k.dwHighDateTime << 32) + k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) + u.dwLowDateTime)) / 1e4; }

int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::wstring mode = argc > 1 ? argv[1] : L"";
    if (mode == L"sine" || mode == L"click") return player(mode == L"click");
    double amp, res; PROCESS_INFORMATION p; ComPtr<ISimpleAudioVolume> v; HRESULT hr;
    if (mode == L"arranques") { // enciende el motor muchas veces: ninguno debe quedar entrecortado
        auto t = spawn(L"sine"); auto s = session(t.dwProcessId); s->SetMasterVolume(DUCK, nullptr); int bad = 0;
        for (int i = 0; i < 24; i++) {
            Boost b; b.start(t.dwProcessId, 1); Sleep(300 + i * 7 % 23); int g0 = b.gaps, d0 = b.drops;
            Rec m; m.open(GetCurrentProcessId()); m.run(100); m.run(700); fit(m.x, amp, res); m.c->Stop();
            if (res > -50 || b.gaps != g0 || b.drops != d0) { bad++; printf("#%d residuo %.1f cortes=%d descartes=%d\n", i, res, b.gaps - g0, b.drops - d0); }
        }
        printf("arranques con fallas: %d de 24\n", bad);
        s->SetMasterVolume(1, nullptr); TerminateProcess(t.hProcess, 0); return 0;
    }
    if (mode == L"eq") { // sin sonido: ganancia en dB de cada ajuste a varias frecuencias
        printf("%-14s", "ajuste"); double fs[] = { 40, 100, 440, 1200, 3000, 8000, 15000 }; for (double f : fs) printf("%8.0f", f); puts(" Hz");
        int sets[][3] = { {0,0,0}, {12,0,0}, {0,12,0}, {0,0,12}, {-12,0,0}, {0,-12,0}, {0,0,-12}, {12,12,12} };
        for (auto& s : sets) { printf("%+3d %+3d %+3d   ", s[0], s[1], s[2]);
            for (double f : fs) { Equalizer q; Eq e; e.on = true; memcpy(e.db, s, sizeof s); std::vector<float> b(RATE * 2); double a = 0, c = 0; int n0 = RATE / 2;
                for (int i = 0; i < RATE; i++) b[i*2] = b[i*2+1] = float(.1 * sin(PI2 * f * i / RATE));
                q.process(b.data(), RATE, e);
                for (int i = n0; i < RATE; i++) { a += b[i*2] * sin(PI2 * f * i / RATE); c += b[i*2] * cos(PI2 * f * i / RATE); }
                printf("%8.2f", 20 * log10(sqrt(a * a + c * c) * 2 / n0 / .1)); }
            puts(""); }
        return 0;
    }
    if (mode == L"medir") { // medir <pid>: amplitud del tono que emite ese proceso
        Rec m; if (FAILED(m.open(_wtoi(argv[2])))) return 1;
        m.run(150); m.run(700); fit(m.x, amp, res); printf("%.8f %.1f\n", amp, res); return 0;
    }
    if (mode == L"volumen") { // volumen <pid> [nuevo]
        auto s = session(_wtoi(argv[2])); float x = -1; if (!s) { puts("-1"); return 1; }
        if (argc > 3) s->SetMasterVolume((float)_wtof(argv[3]), nullptr);
        s->GetMasterVolume(&x); printf("%.3f\n", x); return 0;
    }
    if (mode == L"latencia") goto latency;

    puts("== Limitador (sin sonido): seno 0.5 x 6 con saltos de nivel");
    { Limiter l; std::vector<float> b(RATE * 2 * 2); float pk = 0; bool same = true;
      for (int i = 0; i < RATE * 2; i++) b[i*2] = b[i*2+1] = float(((i / 12000) % 2 ? 3.0 : .3) * sin(PI2 * 440 * i / RATE));
      std::vector<float> in = b; l.process(b.data(), RATE * 2);
      for (float s : b) pk = max(pk, fabsf(s));
      for (int i = Limiter::N; i < 11900; i++) same &= b[i*2] == in[(i - Limiter::N + 1) * 2];
      std::vector<float> loud; for (int i = 15000; i < 23400; i++) loud.push_back(b[i*2]);
      fit(loud, amp, res); printf("pico=%.4f  senal baja intacta=%d  tramo limitado: amp=%.3f residuo=%.1f dB\n", pk, same, amp, res); }

    puts("== Captura segun el volumen de la sesion (tono de 0.01)");
    p = spawn(L"sine"); v = session(p.dwProcessId);
    { Rec r;
    hr = r.open(p.dwProcessId); printf("captura hr=%08lx sesion=%d\n", hr, v != nullptr);
    if (FAILED(hr) || !v) { TerminateProcess(p.hProcess, 0); return 1; }
    for (float x : { 1.f, .1f, .01f, .001f }) { v->SetMasterVolume(x, nullptr); r.run(150); r.run(600); fit(r.x, amp, res); printf("vol %.3f -> amp %.8f residuo %.1f dB\n", x, amp, res); }
    v->SetMute(TRUE, nullptr); r.run(150); r.run(400); fit(r.x, amp, res); printf("mute -> amp %.8f\n", amp); v->SetMute(FALSE, nullptr);
    r.c->Stop(); }

    puts("== Boost real (sesion original al 1%)");
    v->SetMasterVolume(.01f, nullptr);
    { Boost b; Rec me; hr = b.start(p.dwProcessId, 1); printf("start hr=%08lx\n", hr); me.open(GetCurrentProcessId());
      for (int g : { 1, 2, 4, 6 }) { b.setGain((float)g); me.run(300); int g0 = b.gaps, d0 = b.drops; me.run(2000); fit(me.x, amp, res);
        printf("%d%% -> amp %.5f (esperado %.5f) residuo %.1f dB cortes=%d descartes=%d\n", g * 100, amp, g * .01, res, b.gaps - g0, b.drops - d0); }
      me.c->Stop(); double c = cpu(); int g0 = b.gaps, d0 = b.drops; Sleep(10000); printf("10 s solo boost: cpu %.2f%% de un nucleo, cortes=%d descartes=%d\n", (cpu() - c) / 100, b.gaps - g0, b.drops - d0); }
    v->SetMasterVolume(1, nullptr); TerminateProcess(p.hProcess, 0);
    return 0;

latency:
    puts("== Latencia agregada");
    p = spawn(L"click"); v = session(p.dwProcessId); v->SetMasterVolume(.01f, nullptr);
    { Boost b; Rec src, me; b.start(p.dwProcessId, 1); src.open(p.dwProcessId); me.open(GetCurrentProcessId());
      for (ULONGLONG end = GetTickCount64() + 5000; GetTickCount64() < end;) { Sleep(5); src.pull(); me.pull(); }
      auto a = onsets(src, .00002f), o = onsets(me, .002f);
      for (double t : a) for (double u : o) if (u >= t - 5 && u - t < 250) { printf("%.1f ms  ", u - t); break; }
      printf("\ncortes=%d descartes=%d\n", b.gaps.load(), b.drops.load()); }
    v->SetMasterVolume(1, nullptr); TerminateProcess(p.hProcess, 0);
    return 0;
}
