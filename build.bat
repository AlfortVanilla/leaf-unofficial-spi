@echo off
rem Build 32-bit (.spi) and 64-bit (.sph) plug-ins with Visual Studio C++ tools
setlocal
cd /d "%~dp0"
if not defined VSDIR (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    for /f "usebackq tokens=*" %%i in (`call "%%VSWHERE%%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
)
if not defined VSDIR (echo Visual Studio not found. Set VSDIR to its install folder. & exit /b 1)
set CFLAGS=/nologo /O2 /W4 /MT /utf-8 /D_CRT_SECURE_NO_WARNINGS
call :build x86 spi || exit /b 1
call :build x64 sph || exit /b 1
echo done
exit /b 0

:build
setlocal
call "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" %1 >nul 2>nul || exit /b 1
if not exist build\%1 mkdir build\%1
for %%p in (axleafu ifleafu) do (
    cl %CFLAGS% /LD src\%%p.c /Fobuild\%1\%%p.obj /Febuild\%1\%%p.%2 /link /DEF:src\%%p.def /NOIMPLIB /NOEXP user32.lib || exit /b 1
)
endlocal & exit /b 0
