# VolAmp

Per-app volume mixer for the Windows tray, with **volume boost up to 600%** and a **3-band equalizer for each app**. Native C++, no drivers, about 6 MB of private memory.

[Español](#español) · [**Download**](https://github.com/BautistaC5/VolAmp/releases/latest)

| Windows 11 skin | Classic skin |
|---|---|
| ![Windows 11 skin](docs/windows11.png) | ![Classic skin](docs/clasico.png) |

## Install

Get one of these from the [latest release](https://github.com/BautistaC5/VolAmp/releases/latest):

- **`VolAmp-Setup.exe`** installs to `C:\Program Files\VolAmp`, adds a Start menu entry and an uninstaller.
- **`VolAmp-portable.zip`** contains a single `.exe` that runs from anywhere.

The files are not code-signed, so SmartScreen may warn you the first time. You can compare them with `SHA256SUMS.txt`, or build them yourself.

Requires 64-bit Windows. Developed and tested on Windows 11; Windows 10 is untested (boost and EQ need version 2004 or later). The interface is in Spanish.

## Use

- **Click the tray icon** to open or close it. **Right-click** for skin, start with Windows, keep visible and exit.
- **Slider or mouse wheel** changes the volume; the speaker button mutes.
- **Boost**: for apps, the middle mark is 100%. Everything to its right amplifies, up to 600%.
- **EQ**: bass, mids and treble for each app, with presets.
- **Keyboard**: ↑ ↓ select, ← → volume, `M` mute, `E` equalizer, `Esc` close.
- Volume and EQ are remembered for each app.

## Good to know

- Boost and EQ add roughly 70 ms of latency to the app they are applied to. Other apps are not affected.
- **Don't kill VolAmp from Task Manager while boost or EQ is active**: that app stays at 1% volume until you open VolAmp again. Exit from its menu instead.
- High boost can be loud. A limiter prevents clipping, but it does not protect your ears.
- VolAmp makes no network connections. Preferences live in `HKCU\Software\VolAmp`.

## Build

Run `compilar.bat` with Visual Studio 2019 or later and the *Desktop development with C++* workload. It produces `VolAmp.exe` and `VolAmp-Setup.exe`, with no other dependencies.

| Path | Contents |
|---|---|
| `src/audio.cpp` | Core Audio sessions, volume, saved settings |
| `src/boost.cpp` | Capture, gain, equalizer, limiter |
| `src/main.cpp`, `src/canvas.cpp` | Window, tray, classic skin |
| `src/win11_view.h` | Windows 11 skin |
| `instalador/` | Installer and uninstaller |
| `pruebas/` | Gain, distortion and latency measurements for the audio engine |

---

## Español

Mezclador de volumen por aplicación para la bandeja de Windows, con **boost de hasta 600%** y **ecualizador de 3 bandas por app**. C++ nativo, sin drivers, unos 6 MB de memoria privada.

### Instalar

En la [última versión](https://github.com/BautistaC5/VolAmp/releases/latest):

- **`VolAmp-Setup.exe`** lo instala en `C:\Program Files\VolAmp`, con acceso en el menú Inicio y desinstalador.
- **`VolAmp-portable.zip`** trae un único `.exe` que funciona desde cualquier carpeta.

Los archivos no están firmados, así que SmartScreen puede avisar la primera vez. Podés compararlos con `SHA256SUMS.txt` o compilarlos vos.

Requiere Windows de 64 bits. Está desarrollado y probado en Windows 11; en Windows 10 no se probó (boost y EQ necesitan la versión 2004 o posterior).

### Usar

- **Clic en el icono**: abre o cierra. **Clic derecho**: skin, iniciar con Windows, mantener visible y salir.
- **Slider o rueda**: volumen. **Parlante**: mute.
- **Boost**: en las apps, el 100% es la marca del medio; a la derecha amplifica hasta 600%.
- **EQ**: graves, medios y agudos por app, con presets.
- **Teclado**: ↑ ↓ elige, ← → volumen, `M` mute, `E` ecualizador, `Esc` cierra.
- El volumen y el EQ se recuerdan por app.

### A tener en cuenta

- Boost y EQ agregan unos 70 ms de latencia a la app en la que se usan. Las demás no cambian.
- **No cierres VolAmp desde el Administrador de tareas con boost o EQ activos**: esa app queda al 1% hasta que vuelvas a abrir VolAmp. Salí desde su menú.
- Un boost alto puede sonar muy fuerte. El limitador evita la saturación, pero no te cuida los oídos.
- VolAmp no se conecta a internet. Las preferencias están en `HKCU\Software\VolAmp`.

### Compilar

Ejecutá `compilar.bat` con Visual Studio 2019 o posterior y "Desarrollo para el escritorio con C++". Genera `VolAmp.exe` y `VolAmp-Setup.exe`, sin otras dependencias.

## License

[MIT](LICENSE)
