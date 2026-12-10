@rem Builds bspz.exe here (MSVC x64; lib/zstd's decoder into zstd.lib on the first build). /fp:precise: no fused multiply-adds.
@rem the newest Visual Studio with the C++ tools, as vswhere reports it
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo no Visual Studio with the C++ tools found by vswhere & exit /b 1)
@call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d %~dp0
set Z=%~dp0..\..\..\lib\zstd
if not exist zstd.lib (
cl /nologo /c /O2 /DZSTD_DISABLE_ASM=1 /DZSTD_LEGACY_SUPPORT=0 /DZSTD_MULTITHREAD=0 /I%Z% /I%Z%\common %Z%\common\debug.c %Z%\common\entropy_common.c %Z%\common\error_private.c %Z%\common\fse_decompress.c %Z%\common\xxhash.c %Z%\common\zstd_common.c %Z%\decompress\huf_decompress.c %Z%\decompress\zstd_ddict.c %Z%\decompress\zstd_decompress.c %Z%\decompress\zstd_decompress_block.c
lib /nologo /out:zstd.lib debug.obj entropy_common.obj error_private.obj fse_decompress.obj xxhash.obj zstd_common.obj huf_decompress.obj zstd_ddict.obj zstd_decompress.obj zstd_decompress_block.obj
del *.obj
)
cl /nologo /O2 /EHsc /std:c++17 /fp:precise /I%Z% bspz.cpp zstd.lib /Fe:bspz.exe
del bspz.obj
