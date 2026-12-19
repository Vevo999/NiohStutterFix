@echo off
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR echo Visual Studio C++ Build Tools not found & exit /b 1
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist ..\build mkdir ..\build
cl /nologo /O2 /MT /EHsc /std:c++20 /DNIOH1FIX_VERSION=\"1.9.0-nsf\" /Inioh1fix /W3 /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /LD NiohStutterFix.cpp nioh1fix\compatibility.cpp nioh1fix\dllmain.cpp nioh1fix\hooks.cpp nioh1fix\monitor.cpp nioh1fix\patches.cpp nioh1fix\platform.cpp nioh1fix\timing.cpp nioh1fix\action_input.cpp nioh1fix\projectiles.cpp nioh1fix\projectile_control.cpp nioh1fix\projectile_posture.cpp ^
   /Fo..\build\ /Fe..\build\dinput8.dll /link /MAP:..\build\dinput8.map /DEF:dinput8.def kernel32.lib user32.lib || exit /b 1
echo BUILD OK


