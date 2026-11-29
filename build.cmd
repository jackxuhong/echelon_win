@echo off
rem Builds echelon_test.exe as 32-bit x86 with the static CRT, so it runs on the tablet with nothing to install.
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath`) do set VS=%%i
rem vcvarsall prints "'vswhere.exe' is not recognized" on Build Tools installs; it's harmless.
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1
cd /d "%~dp0"
cl /nologo /EHsc /O2 /MT /W4 echelon_test.cpp /link /SUBSYSTEM:CONSOLE,6.03
