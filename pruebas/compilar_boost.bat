@echo off
setlocal
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS set "VS=%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul || exit /b 1
cd /d "%~dp0"
if not exist ..\obj mkdir ..\obj
cl /nologo /utf-8 /std:c++17 /W3 /O2 /MT /EHsc /DUNICODE /D_UNICODE /Fo..\obj\ boost_test.cpp ..\src\boost.cpp /Fe..\obj\boost_test.exe /link ole32.lib mmdevapi.lib avrt.lib runtimeobject.lib user32.lib
