#include "boost.h"
#include <wrl/implements.h>
#include <avrt.h>
#include <math.h>
#include <vector>
#include <xmmintrin.h>
using namespace Microsoft::WRL;

// Definiciones de audioclientactivationparams.h, que falta en el SDK 19041.
struct LoopbackParams { DWORD type, pid, mode; }; // type 1 = process loopback; mode 0 = incluir hijos

WAVEFORMATEX floatFormat() { return { WAVE_FORMAT_IEEE_FLOAT, 2, RATE, RATE * 8, 8, 32, 0 }; }

struct Activated : RuntimeClass<RuntimeClassFlags<ClassicCom>, FtmBase, IActivateAudioInterfaceCompletionHandler> {
    HANDLE done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~Activated() { CloseHandle(done); }
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override { SetEvent(done); return S_OK; }
};

HRESULT openProcessCapture(DWORD pid, HANDLE evt, IAudioClient** client, IAudioCaptureClient** cap) {
    LoopbackParams lp{ 1, pid, 0 };
    PROPVARIANT v{}; v.vt = VT_BLOB; v.blob.cbSize = sizeof lp; v.blob.pBlobData = (BYTE*)&lp;
    auto h = Make<Activated>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    HRESULT hr = ActivateAudioInterfaceAsync(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &v, h.Get(), &op), ar = E_FAIL;
    if (FAILED(hr)) return hr;
    if (WaitForSingleObject(h->done, 3000)) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    ComPtr<IUnknown> u;
    if (FAILED(hr = op->GetActivateResult(&ar, &u))) return hr;
    if (FAILED(ar)) return ar;
    ComPtr<IAudioClient> c;
    if (FAILED(hr = u.As(&c))) return hr;
    WAVEFORMATEX f = floatFormat();
    if (FAILED(hr = c->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 200000, 0, &f, nullptr))) return hr;
    if (FAILED(hr = c->SetEventHandle(evt))) return hr;
    if (FAILED(hr = c->GetService(IID_PPV_ARGS(cap)))) return hr;
    *client = c.Detach();
    return (*client)->Start();
}

// Formulas clasicas de Bristow-Johnson: dos filtros "shelf" en las puntas y una campana ancha al medio
void Equalizer::design(int b) {
    static const float FREQ[3] = { 150, 1200, 5000 };
    float A = powf(10, now[b] / 40), w = 6.2831853f * FREQ[b] / RATE, c = cosf(w), s = sinf(w);
    float b0, b1, b2, a0, a1, a2;
    if (b == 1) {
        float al = s / (2 * 0.6f);
        b0 = 1 + al * A; b1 = -2 * c; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * c; a2 = 1 - al / A;
    } else {
        float q = 2 * sqrtf(A) * s / 2 * 1.41421356f, d = b == 0 ? 1.f : -1.f; // d espeja graves en agudos
        b0 = A * ((A + 1) - d * (A - 1) * c + q); b1 = d * 2 * A * ((A - 1) - d * (A + 1) * c); b2 = A * ((A + 1) - d * (A - 1) * c - q);
        a0 = (A + 1) + d * (A - 1) * c + q;       a1 = -d * 2 * ((A - 1) + d * (A + 1) * c);    a2 = (A + 1) + d * (A - 1) * c - q;
    }
    float r[5] = { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    memcpy(k[b], r, sizeof r);
}

void Equalizer::process(float* s, int frames, const Eq& target) {
    for (int from = 0; from < frames; from += 64) {
        int n = min(64, frames - from);
        for (int b = 0; b < 3; b++) {
            float want = target.on ? (float)target.db[b] : 0;
            if (now[b] != want) {
                now[b] = want > now[b] ? min(want, now[b] + .25f) : max(want, now[b] - .25f);
                design(b);
                if (now[b] == 0) memset(z[b], 0, sizeof z[b]);
            }
            if (now[b] == 0) continue; // banda plana: el audio pasa intacto
            const float* c = k[b];
            for (int ch = 0; ch < 2; ch++) {
                float z0 = z[b][ch][0], z1 = z[b][ch][1];
                for (int i = 0; i < n; i++) {
                    float& x = s[(from + i) * 2 + ch]; float y = c[0] * x + z0;
                    z0 = c[1] * x - c[3] * y + z1; z1 = c[2] * x - c[4] * y; x = y;
                }
                z[b][ch][0] = z0; z[b][ch][1] = z1;
            }
        }
    }
}

void Limiter::process(float* s, int frames) {
    if (!ready) { for (int i = 0; i < N; i++) need[i] = held[i] = 1; ready = true; }
    for (int i = 0; i < frames; i++, s += 2) {
        float p = max(fabsf(s[0]), fabsf(s[1]));
        need[pos] = p > CEIL ? CEIL / p : 1;
        quiet = p > CEIL ? N : max(0, quiet - 1);
        float m = 1;
        if (quiet) for (float n : need) m = min(m, n);
        env = min(m, env + (1 - env) * 0.0003f);  // recupera en ~70 ms
        if (env > 0.99999f) env = 1;
        sum += env - held[pos]; held[pos] = env;
        if (pos == 0) { sum = 0; for (float x : held) sum += x; } // evita acumular error
        int out = (pos + 1) % N;
        delay[pos][0] = s[0]; delay[pos][1] = s[1];
        float g = sum / N;
        s[0] = max(-CEIL, min(CEIL, delay[out][0] * g)); // el tope solo cubre redondeo
        s[1] = max(-CEIL, min(CEIL, delay[out][1] * g));
        pos = out;
    }
}

HRESULT Boost::start(DWORD p, float g, const Eq& e) {
    stop();
    eq = e.pack();
    pid = p; gain = g; quit = false; gaps = drops = 0;
    ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread = CreateThread(nullptr, 0, entry, this, 0, nullptr);
    WaitForSingleObject(ready, INFINITE);
    CloseHandle(ready); ready = nullptr;
    HRESULT hr = result;
    if (FAILED(hr)) stop();
    return hr;
}
void Boost::stop() {
    if (!thread) return;
    quit = true; WaitForSingleObject(thread, INFINITE); CloseHandle(thread); thread = nullptr;
}

void Boost::run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HANDLE evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    {
        ComPtr<IMMDeviceEnumerator> en; ComPtr<IMMDevice> dev; ComPtr<IAudioClient> in, out;
        ComPtr<IAudioCaptureClient> cap; ComPtr<IAudioRenderClient> ren; UINT32 size = 0;
        WAVEFORMATEX f = floatFormat();
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
        if (SUCCEEDED(hr)) hr = en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev);
        if (SUCCEEDED(hr)) hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)out.GetAddressOf());
        if (SUCCEEDED(hr)) hr = out->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 1000000, 0, &f, nullptr);
        if (SUCCEEDED(hr)) hr = out->GetBufferSize(&size);
        if (SUCCEEDED(hr)) hr = out->GetService(IID_PPV_ARGS(&ren));
        if (SUCCEEDED(hr)) hr = openProcessCapture(pid, evt, &in, &cap);
        if (SUCCEEDED(hr)) hr = out->Start();
        result = hr; SetEvent(ready);
        if (SUCCEEDED(hr)) {
            DWORD task = 0; HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
            // El audio llega en paquetes de 10 ms: MAXPAD tiene que superar colchon + paquete con
            // margen. Si es menor, descartar un paquete provoca un corte, y el corte otro descarte.
            constexpr UINT32 CUSHION = RATE / 100, MAXPAD = CUSHION * 3;
            _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON); // evita numeros minusculos lentos en los filtros
            Limiter lim; Equalizer equalizer; std::vector<float> buf; float g = 0; bool started = false; int hold = 0;
            alive = true;
            while (!quit) {
                WaitForSingleObject(evt, 100);
                UINT32 n = 0;
                while (SUCCEEDED(cap->GetNextPacketSize(&n)) && n) {
                    BYTE* d; DWORD fl;
                    if (FAILED(cap->GetBuffer(&d, &n, &fl, nullptr, nullptr))) break;
                    if (fl & AUDCLNT_BUFFERFLAGS_SILENT) buf.assign(n * 2, 0.f);
                    else buf.assign((float*)d, (float*)d + n * 2);
                    cap->ReleaseBuffer(n);
                    // La fuente esta al 1%: si llega algo mucho mas fuerte, entro audio sin bajar
                    // (otra app hija, volumen cambiado desde Windows). Amplificarlo seria un golpe
                    // de volumen, asi que se silencia esta copia; el original ya se escucha solo.
                    float pk = 0, opk = 0;
                    for (float s : buf) pk = max(pk, fabsf(s));
                    if (pk > DUCK * 4) { hold = 30; g = 0; }
                    float target = hold ? 0 : gain / DUCK;
                    if (hold) hold--;
                    if (pk > inPeak) inPeak = pk;
                    for (UINT32 i = 0; i < n; i++) { g += (target - g) * 0.002f; buf[i * 2] *= g; buf[i * 2 + 1] *= g; }
                    equalizer.process(buf.data(), n, Eq::unpack(eq));
                    lim.process(buf.data(), n);
                    for (float s : buf) opk = max(opk, fabsf(s));
                    if (opk > outPeak) outPeak = opk;
                    UINT32 pad = 0; BYTE* o;
                    if (FAILED(out->GetCurrentPadding(&pad))) { quit = true; break; } // se fue el dispositivo
                    if (pad == 0) { // arranque o corte: se repone el colchon
                        if (started) gaps++;
                        started = true;
                        if (SUCCEEDED(ren->GetBuffer(CUSHION, &o))) ren->ReleaseBuffer(CUSHION, AUDCLNT_BUFFERFLAGS_SILENT);
                    }
                    if (pad > MAXPAD || pad + CUSHION + n > size) { drops++; continue; }
                    if (SUCCEEDED(ren->GetBuffer(n, &o))) { memcpy(o, buf.data(), n * 8); ren->ReleaseBuffer(n, 0); }
                }
            }
            alive = false;
            in->Stop(); out->Stop();
            if (mm) AvRevertMmThreadCharacteristics(mm);
        }
    }
    CloseHandle(evt);
    CoUninitialize();
}
