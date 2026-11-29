@echo off
rem Builds 32-bit x86 exes with the static CRT (nothing to install on the tablet) into build\, then runs the self-checks.
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath`) do set VS=%%i
rem vcvarsall prints "'vswhere.exe' is not recognized" on Build Tools installs; it's harmless.
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
set CL=/nologo /utf-8 /std:c++17 /EHsc /O2 /MT /W4 /D_WIN32_WINNT=0x0603 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /Fobuild\
cl src\selftest.cpp src\store.cpp src\route.cpp /Fe:build\selftest.exe || exit /b 1
build\selftest.exe || exit /b 1
cl src\main.cpp src\bike.cpp src\store.cpp src\route.cpp /Fe:build\echelon_console.exe /link /SUBSYSTEM:WINDOWS,6.03 || exit /b 1
rem echelon_test uses the Windows min/max macros
cl /UNOMINMAX echelon_test.cpp /Fe:build\echelon_test.exe /link /SUBSYSTEM:CONSOLE,6.03 || exit /b 1
