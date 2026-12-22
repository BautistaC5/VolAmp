#include "audio.h"
#include <functiondiscoverykeys_devpkey.h>
#include <tlhelp32.h>
#include <algorithm>
#include <map>
#include <math.h>

static const wchar_t* REG_APPS = L"Software\\VolAmp\\Apps";
static const wchar_t* REG_EQ = L"Software\\VolAmp\\Eq";
static const wchar_t* KEY_SYSTEM = L"*system";

// Los callbacks llegan en hilos de COM: solo avisan a la ventana.
// Es un objeto estatico, por eso el conteo de referencias no hace nada.
class Callbacks : public IAudioSessionNotification, public IMMNotificationClient {
public:
    HWND hwnd = nullptr;
    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IAudioSessionNotification))
            *out = static_cast<IAudioSessionNotification*>(this);
        else if (id == __uuidof(IMMNotificationClient))
            *out = static_cast<IMMNotificationClient*>(this);
        else { *out = nullptr; return E_NOINTERFACE; }
        return S_OK;
    }
    STDMETHODIMP OnSessionCreated(IAudioSessionControl* s) override {
        s->AddRef();
        if (!PostMessageW(hwnd, WM_AUDIO_NEWSESSION, 0, (LPARAM)s)) s->Release();
        return S_OK;
    }
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eMultimedia) PostMessageW(hwnd, WM_AUDIO_NEWDEVICE, 0, 0);
        return S_OK;
    }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return S_OK; }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};
static Callbacks g_cb;

// ---------------------------------------------------------------- procesos

static std::wstring fileName(const std::wstring& path) {
    size_t p = path.find_last_of(L'\\');
    return p == std::wstring::npos ? path : path.substr(p + 1);
}

static std::wstring processPath(DWORD pid) {
    std::wstring r;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return r;
    wchar_t buf[1024]; DWORD n = _countof(buf);
    if (QueryFullProcessImageNameW(h, 0, buf, &n)) r.assign(buf, n);
    CloseHandle(h);
    return r;
}

static DWORD parentOf(DWORD pid) {
    DWORD parent = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e{ sizeof e };
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
        if (e.th32ProcessID == pid) { parent = e.th32ParentProcessID; break; }
    CloseHandle(snap);
    return parent;
}

// Apps como Teams o WhatsApp suenan a traves de msedgewebview2.exe:
// se sube por los procesos padre hasta encontrar la app real.
static std::wstring ownerPath(DWORD pid) {
    std::wstring first = processPath(pid), path = first;
    for (int i = 0; i < 4 && _wcsicmp(fileName(path).c_str(), L"msedgewebview2.exe") == 0; i++) {
        pid = parentOf(pid);
        path = pid ? processPath(pid) : L"";
    }
    return path.empty() ? first : path;
}

static std::wstring keyFor(IAudioSessionControl* s, std::wstring* pathOut) {
    ComPtr<IAudioSessionControl2> c2;
    if (FAILED(s->QueryInterface(IID_PPV_ARGS(&c2)))) return L"";
    if (c2->IsSystemSoundsSession() == S_OK) return KEY_SYSTEM;
    DWORD pid = 0;
    c2->GetProcessId(&pid);
    if (!pid || pid == GetCurrentProcessId()) return L""; // la propia salida del boost no se lista
    std::wstring path = ownerPath(pid);
    if (path.empty()) return L"";
    if (pathOut) *pathOut = path;
    std::wstring key = fileName(path);
    CharLowerBuffW(&key[0], (DWORD)key.size());
    return key;
}

static std::wstring describe(const std::wstring& path) {
    DWORD dummy, size = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (size) {
        std::vector<BYTE> data(size);
        struct { WORD lang, cp; } *tr; UINT len;
        if (GetFileVersionInfoW(path.c_str(), 0, size, data.data()) &&
            VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &len) && len >= 4) {
            wchar_t q[64]; wchar_t* text;
            swprintf_s(q, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->lang, tr->cp);
            if (VerQueryValueW(data.data(), q, (void**)&text, &len) && len > 1 && text[0] > L' ') return text;
        }
    }
    std::wstring n = fileName(path);
    size_t dot = n.find_last_of(L'.');
    return dot == std::wstring::npos ? n : n.substr(0, dot);
}

// ---------------------------------------------------------------- volumenes guardados

static bool readSaved(const std::wstring& key, float& vol, bool& mute) {
    DWORD v, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, REG_APPS, key.c_str(), RRF_RT_REG_DWORD, nullptr, &v, &n)) return false;
    vol = min(DWORD(MAX_VOLUME * 100), v & 0xFFFF) / 100.f;
    mute = (v >> 16) != 0;
    return true;
}

static Eq readEq(const std::wstring& key) {
    DWORD v, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, REG_EQ, key.c_str(), RRF_RT_REG_DWORD, nullptr, &v, &n)) return Eq();
    return Eq::unpack(v);
}

void Mixer::save(int i) {
    if (i == 0) return; // Windows ya recuerda el volumen general
    Channel& c = at(i);
    // Recien al soltar el slider se apaga el motor, para no reiniciarlo mientras se arrastra
    if (c.volume <= 1 && !c.eq.active() && processed(c.key)) endEngine(c.key, c.volume);
    DWORD v = (DWORD)(c.volume * 100 + .5f) | (c.muted ? 0x10000 : 0);
    RegSetKeyValueW(HKEY_CURRENT_USER, REG_APPS, c.key.c_str(), REG_DWORD, &v, sizeof v);
}

void Mixer::applySaved(IAudioSessionControl* s) {
    std::wstring key = keyFor(s, nullptr);
    float v; bool m;
    if (!active.empty()) resync = true; // puede ser parte de una app amplificada
    if (key.empty() || !readSaved(key, v, m)) return;
    Eq eq = readEq(key);
    ProcessedApp* b = processed(key);
    if (b) { v = b->volume; eq = b->eq; }
    bool engine = b || v > 1 || eq.active();
    ComPtr<ISimpleAudioVolume> vol;
    if (FAILED(s->QueryInterface(IID_PPV_ARGS(&vol)))) return;
    vol->SetMute(m, nullptr);
    vol->SetMasterVolume(engine ? DUCK : v, nullptr);
    if (engine && !syncEngine(key, v, eq)) vol->SetMasterVolume(min(1.f, v), nullptr);
}

// ---------------------------------------------------------------- dispositivo y sesiones

bool Mixer::init(HWND notify) {
    hwnd = g_cb.hwnd = notify;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))))
        return false;
    devices->RegisterEndpointNotificationCallback(&g_cb);
    openDevice();
    return true;
}

void Mixer::shutdown() {
    unload();
    closeDevice(); // devuelve al 100% las apps amplificadas
    if (devices) devices->UnregisterEndpointNotificationCallback(&g_cb);
    devices.Reset();
}

void Mixer::closeDevice() {
    while (!active.empty()) endEngine(std::wstring(active.back()->key));
    failed.clear();
    if (manager) manager->UnregisterSessionNotification(&g_cb);
    manager.Reset(); endpoint.Reset(); endpointMeter.Reset();
}

template <class F> static void eachSession(IAudioSessionManager2* m, F f) {
    ComPtr<IAudioSessionEnumerator> list; int n = 0;
    if (!m || FAILED(m->GetSessionEnumerator(&list)) || FAILED(list->GetCount(&n))) return;
    for (int i = 0; i < n; i++) {
        ComPtr<IAudioSessionControl> s; AudioSessionState st;
        if (SUCCEEDED(list->GetSession(i, &s)) && SUCCEEDED(s->GetState(&st)) && st != AudioSessionStateExpired)
            f(s);
    }
}

// ---------------------------------------------------------------- boost y ecualizador

ProcessedApp* Mixer::processed(const std::wstring& key) {
    for (auto& b : active) if (b->key == key) return b.get();
    return nullptr;
}
bool Mixer::engineFailed(const std::wstring& key) const {
    return std::find(failed.begin(), failed.end(), key) != failed.end();
}

void Mixer::endEngine(const std::wstring& key, float sessionVolume) {
    for (auto it = active.begin(); it != active.end(); ++it) if ((*it)->key == key) {
        if (sessionVolume < 0) sessionVolume = min(1.f, (*it)->volume);
        (*it)->engines.clear(); // primero se corta la copia, despues vuelve el original
        for (auto& s : (*it)->sessions) s.vol->SetMasterVolume(sessionVolume, nullptr);
        active.erase(it);
        return;
    }
}

// Deja la app pasando por el motor con sus sesiones y procesos actuales. Se puede llamar varias veces.
bool Mixer::syncEngine(const std::wstring& key, float v, const Eq& eq) {
    std::map<DWORD, DWORD> parent;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e{ sizeof e };
        for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) parent[e.th32ProcessID] = e.th32ParentProcessID;
        CloseHandle(snap);
    }
    auto descends = [&](DWORD pid, DWORD from) {
        for (int i = 0; i < 16 && pid; i++) {
            auto p = parent.find(pid);
            if (p == parent.end()) return false;
            if ((pid = p->second) == from) return true;
        }
        return false;
    };

    ProcessedApp* b = processed(key);
    if (!b) { active.push_back(std::make_unique<ProcessedApp>()); b = active.back().get(); b->key = key; }
    b->volume = v; b->eq = eq;
    b->sessions.clear();
    std::vector<DWORD> mine, others;
    eachSession(manager.Get(), [&](ComPtr<IAudioSessionControl>& s) {
        ComPtr<IAudioSessionControl2> c2; DWORD pid = 0;
        if (FAILED(s.As(&c2)) || (c2->GetProcessId(&pid), !pid) || pid == GetCurrentProcessId()) return;
        if (keyFor(s.Get(), nullptr) != key) { others.push_back(pid); return; }
        AppSession a; a.ctl = s;
        if (FAILED(s.As(&a.vol))) return;
        s.As(&a.meter);
        a.vol->SetMasterVolume(DUCK, nullptr);
        b->sessions.push_back(std::move(a));
        if (std::find(mine.begin(), mine.end(), pid) == mine.end()) mine.push_back(pid);
    });
    // Windows captura un proceso junto con sus hijos: alcanza con el de mas arriba
    std::vector<DWORD> roots;
    for (DWORD p : mine)
        if (std::none_of(mine.begin(), mine.end(), [&](DWORD q) { return q != p && descends(p, q); })) roots.push_back(p);

    bool ok = key != KEY_SYSTEM;
    // Si de este proceso cuelga otra app con sonido (un launcher y su juego) no se pueden separar
    for (DWORD o : others) for (DWORD r : roots) if (descends(o, r)) ok = false;

    auto& en = b->engines;
    en.erase(std::remove_if(en.begin(), en.end(), [&](ProcessedApp::Engine& e) {
        return !e.boost->alive || std::find(roots.begin(), roots.end(), e.pid) == roots.end(); }), en.end());
    for (DWORD r : roots) {
        if (!ok) break;
        auto it = std::find_if(en.begin(), en.end(), [&](ProcessedApp::Engine& e) { return e.pid == r; });
        if (it != en.end()) { it->boost->setGain(v); it->boost->setEq(eq); continue; }
        auto e = std::make_unique<Boost>();
        ok = SUCCEEDED(e->start(r, v, eq));
        if (ok) en.push_back({ r, std::move(e) });
    }
    failed.erase(std::remove(failed.begin(), failed.end(), key), failed.end());
    if (!ok) { endEngine(key); failed.push_back(key); }
    return ok;
}

void Mixer::watchEngines() {
    bool again = resync; resync = false;
    std::vector<std::wstring> keys;
    for (auto& b : active) keys.push_back(b->key);
    for (auto& key : keys) {
        ProcessedApp* b = processed(key);
        if (!b) continue;
        bool sync = again; float outside = -1, meter = 0, heard = 0; BOOL mute = FALSE;
        for (auto& s : b->sessions) {
            AudioSessionState st; float v = DUCK, p = 0;
            if (FAILED(s.ctl->GetState(&st)) || st == AudioSessionStateExpired) { sync = true; continue; }
            if (SUCCEEDED(s.vol->GetMasterVolume(&v)) && fabsf(v - DUCK) > .002f) outside = v;
            s.vol->GetMute(&mute);
            if (s.meter && SUCCEEDED(s.meter->GetPeakValue(&p))) meter = max(meter, p);
        }
        // max() es un macro que evalua dos veces: el exchange va en su propia linea
        for (auto& e : b->engines) { float in = e.boost->inPeak.exchange(0); heard = max(heard, in); if (!e.boost->alive) sync = true; }
        if (outside >= 0) { // lo cambiaron desde Windows o desde la propia app: se respeta
            if (b->eq.active() && ++b->outside < 10) { // el ecualizador sigue, con ese volumen
                b->volume = outside;
                for (auto& s : b->sessions) s.vol->SetMasterVolume(DUCK, nullptr);
                for (auto& e : b->engines) e.boost->setGain(outside);
            } else {
                if (b->eq.active()) failed.push_back(key); // la app insiste con su volumen: no se pelea
                endEngine(key, outside);
            }
            DWORD v = DWORD(outside * 100 + .5f) | (mute ? 0x10000 : 0);
            RegSetKeyValueW(HKEY_CURRENT_USER, REG_APPS, key.c_str(), REG_DWORD, &v, sizeof v);
            continue;
        }
        b->outside = 0;
        // Suena pero la captura llega vacia (contenido protegido): vuelve al volumen normal
        b->silent = !mute && meter > .0005f && heard == 0 ? b->silent + 1 : 0;
        if (b->silent >= 4) { endEngine(key); failed.push_back(key); continue; }
        if (sync) {
            auto old = b->sessions;
            if (!syncEngine(key, b->volume, b->eq)) continue;
            b = processed(key);
            if (b->sessions.empty()) { // la app se cerro
                for (auto& s : old) s.vol->SetMasterVolume(min(1.f, b->volume), nullptr);
                endEngine(key);
            }
        }
    }
}

void Mixer::openDevice() {
    unload();
    closeDevice();
    deviceName.clear();
    ComPtr<IMMDevice> dev;
    if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev))) return;
    dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)endpoint.GetAddressOf());
    dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, (void**)endpointMeter.GetAddressOf());
    dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)manager.GetAddressOf());
    ComPtr<IPropertyStore> props;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props))) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) deviceName = v.pwszVal;
        PropVariantClear(&v);
    }
    if (manager) manager->RegisterSessionNotification(&g_cb);
    applySavedAll(); // enumerar ademas es necesario para que Windows empiece a notificar
}

void Mixer::applySavedAll() {
    eachSession(manager.Get(), [&](ComPtr<IAudioSessionControl>& s) { applySaved(s.Get()); });
}

void Mixer::unload() {
    for (auto& c : apps) if (c.icon) DestroyIcon(c.icon);
    std::vector<Channel>().swap(apps);
}

void Mixer::load() {
    failed.clear(); // al reabrir se puede volver a intentar
    unload();
    master.key = L"*master"; master.name = L"Volumen general";
    eachSession(manager.Get(), [&](ComPtr<IAudioSessionControl>& s) {
        std::wstring path, key = keyFor(s.Get(), &path);
        if (key.empty()) return;
        AppSession a; a.ctl = s;
        if (FAILED(s.As(&a.vol))) return;
        s.As(&a.meter);
        auto it = std::find_if(apps.begin(), apps.end(), [&](Channel& c) { return c.key == key; });
        if (it == apps.end()) {
            Channel c; c.key = key; c.eq = readEq(key);
            if (key == KEY_SYSTEM) c.name = L"Sonidos del sistema";
            else {
                c.name = describe(path);
                PrivateExtractIconsW(path.c_str(), 0, iconSize, iconSize, &c.icon, nullptr, 1, 0);
            }
            apps.push_back(std::move(c));
            it = apps.end() - 1;
        }
        it->sessions.push_back(std::move(a));
    });
    std::sort(apps.begin(), apps.end(), [](const Channel& a, const Channel& b) {
        bool sa = a.key == KEY_SYSTEM, sb = b.key == KEY_SYSTEM;
        return sa != sb ? sb : _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    poll();
}

bool Mixer::poll() {
    bool ended = false; BOOL m = FALSE;
    if (endpoint) {
        endpoint->GetMasterVolumeLevelScalar(&master.volume);
        endpoint->GetMute(&m); master.muted = m != 0;
    }
    for (auto& c : apps) {
        // Con varias sesiones manda la primera; al tocar el slider se igualan todas.
        c.sessions[0].vol->GetMasterVolume(&c.volume);
        c.sessions[0].vol->GetMute(&m); c.muted = m != 0;
        if (ProcessedApp* b = processed(c.key)) c.volume = b->volume;
        for (auto& s : c.sessions) {
            AudioSessionState st;
            if (FAILED(s.ctl->GetState(&st)) || st == AudioSessionStateExpired) ended = true;
        }
    }
    return ended;
}

void Mixer::pollPeaks() {
    master.peak = 0;
    if (endpointMeter) endpointMeter->GetPeakValue(&master.peak);
    for (auto& c : apps) {
        c.peak = 0;
        for (auto& s : c.sessions) {
            float p = 0;
            if (s.meter && SUCCEEDED(s.meter->GetPeakValue(&p))) c.peak = max(c.peak, p);
        }
        if (ProcessedApp* b = processed(c.key)) {
            c.peak = 0;
            for (auto& e : b->engines) { float out = e.boost->outPeak.exchange(0); c.peak = max(c.peak, out); }
        }
    }
}

void Mixer::setVolume(int i, float v) {
    Channel& c = at(i);
    v = max(0.f, min(i && c.key != KEY_SYSTEM ? MAX_VOLUME : 1.f, v));
    c.volume = v;
    if (i == 0) { if (endpoint) endpoint->SetMasterVolumeLevelScalar(v, nullptr); return; }
    if (ProcessedApp* b = processed(c.key)) {
        b->volume = v;
        for (auto& e : b->engines) e.boost->setGain(v);
        return;
    }
    if (v > 1) {
        if (engineFailed(c.key) || !syncEngine(c.key, v, c.eq)) c.volume = v = 1;
        else return;
    }
    for (auto& s : c.sessions) s.vol->SetMasterVolume(v, nullptr);
}

void Mixer::setEq(int i, const Eq& eq, bool commit) {
    Channel& c = at(i); c.eq = eq;
    ProcessedApp* b = processed(c.key);
    if (b) {
        b->eq = eq;
        for (auto& e : b->engines) e.boost->setEq(eq);
    } else if (eq.active() && !engineFailed(c.key)) syncEngine(c.key, c.volume, eq);
    if (!commit) return;
    DWORD v = eq.pack();
    RegSetKeyValueW(HKEY_CURRENT_USER, REG_EQ, c.key.c_str(), REG_DWORD, &v, sizeof v);
    save(i); // guarda el volumen real (la sesion esta al 1%) y apaga el motor si ya no hace falta
}

void Mixer::setMute(int i, bool m) {
    Channel& c = at(i); c.muted = m;
    if (i == 0) { if (endpoint) endpoint->SetMute(m, nullptr); return; }
    for (auto& s : c.sessions) s.vol->SetMute(m, nullptr);
}
