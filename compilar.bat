@echo off
setlocal
rem Necesita Visual Studio 2019 o posterior con "Desarrollo para el escritorio con C++"
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS set "VS=%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul || exit /b 1
cd /d "%~dp0src"
if not exist ..\obj mkdir ..\obj
rc /nologo /fo ..\obj\app.res app.rc || exit /b 1
cl /nologo /utf-8 /std:c++17 /W3 /O1 /GL /MT /EHsc /DUNICODE /D_UNICODE /Fo..\obj\ main.cpp audio.cpp boost.cpp canvas.cpp ..\obj\app.res /Fe..\VolAmp.exe /link /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /MANIFEST:NO user32.lib gdi32.lib dwmapi.lib shell32.lib ole32.lib advapi32.lib version.lib mmdevapi.lib avrt.lib runtimeobject.lib || exit /b 1
cd ..\instalador
rc /nologo /fo ..\obj\setup.res setup.rc || exit /b 1
cl /nologo /utf-8 /std:c++17 /W3 /O1 /GL /MT /EHsc /DUNICODE /D_UNICODE %SETUP_FLAGS% /Fo..\obj\ setup.cpp ..\obj\setup.res /Fe..\VolAmp-Setup.exe /link /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /MANIFEST:NO /DEPENDENTLOADFLAG:0x800 user32.lib shell32.lib ole32.lib advapi32.lib comctl32.lib || exit /b 1
echo Listo: VolAmp.exe y VolAmp-Setup.exe
