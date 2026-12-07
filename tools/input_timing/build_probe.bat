@echo off
rem Builds key_timing_probe.exe (x86) into the folder %1, with the bundled SDL 2.0.12 headers.
rem The probe loads SDL2.dll at run time from the path it is given.
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" >nul
cl /nologo /O2 /W3 /I"%~dp0..\..\lib\SDL2\include" "%~dp0key_timing_probe.c" /Fe"%~1\key_timing_probe.exe" /Fo"%~1\\" winmm.lib user32.lib
cl /nologo /O2 /W3 "%~dp0poll_cost_probe.c" /Fe"%~1\poll_cost_probe.exe" /Fo"%~1\\" winmm.lib ws2_32.lib
