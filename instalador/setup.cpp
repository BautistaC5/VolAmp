// Instalador y desinstalador de VolAmp (el mismo ejecutable cumple los dos papeles).
// Corre como el usuario para lo que es suyo (inicio con Windows, preferencias, abrir la app) y se relanza
// como administrador, con /files o /unfiles, solo para tocar Archivos de programa y HKLM.
// Opciones: /S sin ventanas, /uninstall desinstala.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <string>
#include "../src/version.h"
#define WIDE2(x) L##x
#define WIDE(x) WIDE2(x)
using std::wstring;

static const wchar_t* APP_WINDOW = L"VolAmpWindow";
static const UINT WM_QUITAPP = WM_APP + 12; // el mismo valor que en src/main.cpp
static const wchar_t* RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#ifdef PRUEBA // ensayo sin permisos de administrador, dentro de una carpeta aparte
#define MACHINE HKEY_CURRENT_USER
static const wchar_t* PREFS = L"Software\\VolAmpPrueba";
static const wchar_t* RUN_NAME = L"VolAmpPrueba";
static const wchar_t* UNINSTALL = L"Software\\VolAmpPruebaDesinstalar";
static const wchar_t* VERB = L"open";
static wstring testRoot() { wchar_t b[MAX_PATH]; GetEnvironmentVariableW(L"VOLAMP_PRUEBA", b, MAX_PATH); return b; }
static wstring installDir() { return testRoot() + L"\\Programa"; }
static wstring oldDir() { return testRoot() + L"\\Vieja"; }
static wstring shortcut() { return testRoot() + L"\\VolAmp.lnk"; }
static wstring trash() { return testRoot() + L"\\"; }
#else
#define MACHINE HKEY_LOCAL_MACHINE
static const wchar_t* PREFS = L"Software\\VolAmp";
static const wchar_t* RUN_NAME = L"VolAmp";
static const wchar_t* UNINSTALL = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VolAmp";
static const wchar_t* VERB = L"runas";
static wstring known(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr; wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) s = p;
    CoTaskMemFree(p);
    return s;
}
static wstring installDir() { return known(FOLDERID_ProgramFiles) + L"\\VolAmp"; }
static wstring oldDir() { return known(FOLDERID_LocalAppData) + L"\\Programs\\VolAmp"; } // versiones previas a la 1.0
static wstring shortcut() { return known(FOLDERID_CommonPrograms) + L"\\VolAmp.lnk"; }
static wstring trash() { wchar_t b[MAX_PATH]; GetWindowsDirectoryW(b, MAX_PATH); return wstring(b) + L"\\Temp\\"; }
#endif
static wstring appExe() { return installDir() + L"\\VolAmp.exe"; }
static wstring uninstaller() { return installDir() + L"\\Desinstalar.exe"; }
static wstring self() { wchar_t b[1024]; GetModuleFileNameW(nullptr, b, 1024); return b; }

static bool g_silent = false;
static int say(const wchar_t* title, const wstring& text, PCWSTR icon, const wchar_t* action = nullptr, bool* check = nullptr) {
    if (g_silent) return IDOK;
    TASKDIALOGCONFIG c{ sizeof c };
    TASKDIALOG_BUTTON b{ IDOK, action };
    c.hInstance = GetModuleHandleW(nullptr);
    c.pszWindowTitle = L"VolAmp " WIDE(VERSION_STR);
    c.pszMainInstruction = title; c.pszContent = text.c_str();
    if (icon) c.pszMainIcon = icon; else c.pszMainIcon = MAKEINTRESOURCEW(1);
    if (action) { c.pButtons = &b; c.cButtons = 1; c.dwCommonButtons = TDCBF_CANCEL_BUTTON; }
    if (check) { c.pszVerificationText = L"Iniciar VolAmp con Windows"; if (*check) c.dwFlags |= TDF_VERIFICATION_FLAG_CHECKED; }
    int r = IDCANCEL; BOOL on = FALSE;
    TaskDialogIndirect(&c, &r, nullptr, &on);
    if (check) *check = on != FALSE;
    return r;
}

static bool exists(const wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static bool regHas(HKEY root, const wchar_t* key, const wchar_t* name) { return !RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, nullptr, nullptr); }
static bool regText(HKEY root, const wchar_t* key, const wchar_t* name, const wstring& v) {
    return !RegSetKeyValueW(root, key, name, REG_SZ, v.c_str(), (DWORD)(v.size() + 1) * 2);
}
static void regNumber(const wchar_t* name, DWORD v) { RegSetKeyValueW(MACHINE, UNINSTALL, name, REG_DWORD, &v, sizeof v); }

// ---------------------------------------------------------------- parte de administrador
static bool writeApp(const wstring& path) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(1), RT_RCDATA);
    if (!r) return false;
    DWORD size = SizeofResource(nullptr, r), done = 0;
    wstring tmp = path + L".nuevo"; // se reemplaza recien cuando esta completo
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool ok = WriteFile(f, LockResource(LoadResource(nullptr, r)), size, &done, nullptr) && done == size;
    CloseHandle(f);
    if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}
static bool writeShortcut() {
    IShellLinkW* l = nullptr; IPersistFile* f = nullptr; bool ok = false;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&l)))) return false;
    l->SetPath(appExe().c_str()); l->SetWorkingDirectory(installDir().c_str()); l->SetDescription(L"Mezclador de volumen por aplicación");
    if (SUCCEEDED(l->QueryInterface(IID_PPV_ARGS(&f)))) { ok = SUCCEEDED(f->Save(shortcut().c_str(), TRUE)); f->Release(); }
    l->Release();
    return ok;
}
static int installFiles() {
    CreateDirectoryW(installDir().c_str(), nullptr);
    if (!writeApp(appExe())) return 2;
    if (_wcsicmp(self().c_str(), uninstaller().c_str()) && !CopyFileW(self().c_str(), uninstaller().c_str(), FALSE)) return 2;
    writeShortcut(); // sin acceso directo la app igual funciona
    WIN32_FILE_ATTRIBUTE_DATA a{}, b{};
    GetFileAttributesExW(appExe().c_str(), GetFileExInfoStandard, &a); GetFileAttributesExW(uninstaller().c_str(), GetFileExInfoStandard, &b);
    regText(MACHINE, UNINSTALL, L"DisplayName", L"VolAmp");
    regText(MACHINE, UNINSTALL, L"DisplayVersion", WIDE(VERSION_STR));
    regText(MACHINE, UNINSTALL, L"Publisher", L"BautistaC5");
    regText(MACHINE, UNINSTALL, L"URLInfoAbout", L"https://github.com/BautistaC5/VolAmp");
    regText(MACHINE, UNINSTALL, L"DisplayIcon", appExe());
    regText(MACHINE, UNINSTALL, L"InstallLocation", installDir());
    regText(MACHINE, UNINSTALL, L"QuietUninstallString", L"\"" + uninstaller() + L"\" /uninstall /S");
    regNumber(L"EstimatedSize", (a.nFileSizeLow + b.nFileSizeLow) / 1024);
    regNumber(L"NoModify", 1); regNumber(L"NoRepair", 1);
    return regText(MACHINE, UNINSTALL, L"UninstallString", L"\"" + uninstaller() + L"\" /uninstall") ? 0 : 2;
}
static int uninstallFiles() {
    if (exists(appExe()) && !DeleteFileW(appExe().c_str())) return 2; // sigue abierta en otra sesion
    DeleteFileW(shortcut().c_str());
    // Un .exe en uso no se puede borrar pero si mover: sale de la carpeta y Windows lo borra al reiniciar
    if (exists(uninstaller())) {
        wstring t = trash() + L"VolAmp-" + std::to_wstring(GetTickCount64()) + L".tmp";
        bool moved = MoveFileExW(uninstaller().c_str(), t.c_str(), 0) != 0;
        MoveFileExW((moved ? t : uninstaller()).c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    RemoveDirectoryW(installDir().c_str()); // solo si quedo vacia
    RegDeleteTreeW(MACHINE, UNINSTALL);
    return 0;
}

// ---------------------------------------------------------------- parte del usuario
static bool closeApp(bool& wasOpen) { // cierre ordenado: la app devuelve los volumenes antes de salir
    HWND w = FindWindowW(APP_WINDOW, nullptr);
    wasOpen = w != nullptr;
    if (!w) return true;
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    PostMessageW(w, WM_QUITAPP, 0, 0);
    bool ok = p ? WaitForSingleObject(p, 8000) == WAIT_OBJECT_0 : (Sleep(2000), !FindWindowW(APP_WINDOW, nullptr));
    if (p) CloseHandle(p);
    return ok;
}
static int elevated(const wchar_t* args) { // codigo de salida, o -1 si no se dio permiso
    wstring me = self();
    SHELLEXECUTEINFOW s{ sizeof s };
    s.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC; s.lpVerb = VERB; s.lpFile = me.c_str(); s.lpParameters = args; s.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&s) || !s.hProcess) return -1;
    DWORD code = 2;
    WaitForSingleObject(s.hProcess, INFINITE); GetExitCodeProcess(s.hProcess, &code); CloseHandle(s.hProcess);
    return (int)code;
}
static void launch(const wstring& exe, bool tray) {
    if (IsUserAnAdmin()) { ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"\"" + exe + L"\"").c_str(), nullptr, SW_SHOWNORMAL); return; } // que no herede el permiso
    ShellExecuteW(nullptr, L"open", exe.c_str(), tray ? L"--tray" : nullptr, nullptr, SW_SHOWNORMAL);
}
static int install() {
    bool update = exists(appExe()) || exists(oldDir() + L"\\VolAmp.exe");
    bool autorun = !update || regHas(HKEY_CURRENT_USER, RUN, RUN_NAME); // al actualizar se respeta lo elegido
    if (say(update ? L"Actualizar VolAmp" : L"Instalar VolAmp", L"Se instala en " + installDir() + L".\nWindows va a pedir permiso de administrador.",
            nullptr, update ? L"Actualizar" : L"Instalar", &autorun) != IDOK) return 1;
    bool open; wstring before = exists(appExe()) ? appExe() : oldDir() + L"\\VolAmp.exe";
    if (!closeApp(open)) { say(L"VolAmp sigue abierto", L"Cerralo desde su icono (clic derecho > Salir) y volvé a probar.", TD_WARNING_ICON); return 2; }
    int r = elevated(L"/files");
    if (r) {
        if (open && exists(before)) launch(before, true);
        if (r > 0) say(L"No se pudo instalar", L"No se pudieron copiar los archivos en " + installDir() + L".", TD_ERROR_ICON);
        return r < 0 ? 1 : r;
    }
    if (autorun) regText(HKEY_CURRENT_USER, RUN, RUN_NAME, L"\"" + appExe() + L"\" --tray");
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, RUN_NAME);
    DeleteFileW((oldDir() + L"\\VolAmp.exe").c_str()); RemoveDirectoryW(oldDir().c_str());
    launch(appExe(), g_silent);
    return 0;
}
static int uninstall() {
    if (say(L"Desinstalar VolAmp", L"Se borran la aplicación y sus preferencias.", nullptr, L"Desinstalar") != IDOK) return 1;
    bool open;
    if (!closeApp(open)) { say(L"VolAmp sigue abierto", L"Cerralo desde su icono (clic derecho > Salir) y volvé a probar.", TD_WARNING_ICON); return 2; }
    int r = elevated(L"/unfiles");
    if (r) {
        if (open) launch(appExe(), true);
        if (r > 0) say(L"No se pudo desinstalar", L"VolAmp está en uso, quizás en la sesión de otro usuario.", TD_ERROR_ICON);
        return r < 0 ? 1 : r;
    }
    RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, RUN_NAME);
    RegDeleteTreeW(HKEY_CURRENT_USER, PREFS);
    say(L"VolAmp se desinstaló", L"", nullptr);
    return 0;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32); // no cargar DLL de la carpeta de descargas
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH); SetCurrentDirectoryW(sys); // no retener la carpeta
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
    bool un = false, files = false, unfiles = false;
    int n; LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; i < n; i++) {
        if (!_wcsicmp(a[i], L"/S")) g_silent = true;
        else if (!_wcsicmp(a[i], L"/uninstall")) un = true;
        else if (!_wcsicmp(a[i], L"/files")) files = true;
        else if (!_wcsicmp(a[i], L"/unfiles")) unfiles = true;
    }
    return files ? installFiles() : unfiles ? uninstallFiles() : un ? uninstall() : install();
}
