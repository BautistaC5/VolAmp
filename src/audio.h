// Control de volumen por aplicacion sobre Windows Core Audio.
#pragma once
#include "boost.h"
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <wrl/client.h>
#include <memory>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

// Mensajes que los callbacks de audio (otro hilo) le mandan a la ventana.
constexpr UINT WM_AUDIO_NEWSESSION = WM_APP + 1; // lParam = IAudioSessionControl* con AddRef
constexpr UINT WM_AUDIO_NEWDEVICE  = WM_APP + 2;

struct AppSession {
    ComPtr<IAudioSessionControl>   ctl;
    ComPtr<ISimpleAudioVolume>     vol;
    ComPtr<IAudioMeterInformation> meter;
};

// Una fila del mezclador. Agrupa todas las sesiones del mismo ejecutable.
struct Channel {
    std::wstring key;   // nombre del exe en minusculas: estable aunque cambie la carpeta al actualizar
    std::wstring name;
    HICON icon = nullptr;
    std::vector<AppSession> sessions;
    float volume = 1.f;
    bool  muted = false;
    Eq    eq;
    float peak = 0.f;   // ultimo pico, 0..1
};

constexpr float MAX_VOLUME = 6.f; // 600%

// Aplicacion con boost o ecualizador. Vive aparte de los canales porque sigue
// funcionando con la ventana cerrada.
struct ProcessedApp {
    struct Engine { DWORD pid; std::unique_ptr<Boost> boost; };
    std::wstring key;
    float volume = 1;
    Eq eq;
    int outside = 0;                  // controles seguidos con el volumen cambiado por otro
    std::vector<AppSession> sessions; // todas bajadas a DUCK
    std::vector<Engine> engines;      // una por proceso
    float peak = 0;
    int silent = 0;                   // controles seguidos con sonido pero sin captura
};

class Mixer {
public:
    bool init(HWND notify);
    void shutdown();

    void openDevice();              // toma el dispositivo predeterminado actual
    void load();                    // arma la lista de canales (ventana visible)
    void unload();                  // la libera (ventana oculta)
    bool poll();                    // relee volumenes; true si alguna sesion termino
    void pollPeaks();
    void applySaved(IAudioSessionControl* s); // restaura el volumen guardado
    void applySavedAll();

    // Canal 0 = master; 1..n = aplicaciones.
    int   count() const { return (int)apps.size() + 1; }
    Channel& at(int i) { return i == 0 ? master : apps[i - 1]; }
    void  setVolume(int i, float v);
    void  setMute(int i, bool m);
    void  save(int i);
    void  setEq(int i, const Eq& eq, bool commit); // commit = guardar (al soltar)
    ProcessedApp* processed(const std::wstring& key);
    bool  engineFailed(const std::wstring& key) const;
    bool  processing() const { return !active.empty(); }
    void  watchEngines();            // control periodico, solo mientras hay motores

    int iconSize = 16;
    Channel master;
    std::vector<Channel> apps;
    std::wstring deviceName;
    bool hasDevice() const { return endpoint != nullptr; }

private:
    void closeDevice();
    bool syncEngine(const std::wstring& key, float v, const Eq& eq);
    void endEngine(const std::wstring& key, float sessionVolume = -1); // -1 = su volumen, hasta 100%
    std::vector<std::unique_ptr<ProcessedApp>> active;
    std::vector<std::wstring> failed;
    bool resync = false;
    HWND hwnd = nullptr;
    ComPtr<IMMDeviceEnumerator>    devices;
    ComPtr<IAudioSessionManager2>  manager;
    ComPtr<IAudioEndpointVolume>   endpoint;
    ComPtr<IAudioMeterInformation> endpointMeter;
};
