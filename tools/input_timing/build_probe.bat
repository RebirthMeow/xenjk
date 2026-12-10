@echo off
rem Builds key_timing_probe.exe (x86) into the folder %1, with the bundled SDL 2.0.12 headers.
rem The probe loads SDL2.dll at run time from the path it is given.
@rem the newest Visual Studio with the C++ tools, as vswhere reports it
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo no Visual Studio with the C++ tools found by vswhere & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars32.bat" >nul
cl /nologo /O2 /W3 /I"%~dp0..\..\lib\SDL2\include" "%~dp0key_timing_probe.c" /Fe"%~1\key_timing_probe.exe" /Fo"%~1\\" winmm.lib user32.lib
cl /nologo /O2 /W3 "%~dp0poll_cost_probe.c" /Fe"%~1\poll_cost_probe.exe" /Fo"%~1\\" winmm.lib ws2_32.lib
