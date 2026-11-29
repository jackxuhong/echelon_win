@echo off
rem Removes Echelon Console's program, shortcuts and console mode. Profiles, workouts (Data) and routes (Routes) are kept.
setlocal
set "DEST=%~dp0"

tasklist /fi "imagename eq echelon_console.exe" | find /i "echelon_console.exe" >nul
if errorlevel 1 goto notRunning
echo Echelon Console is running. Tap Exit in it, then run uninstall again.
pause
exit /b 1
:notRunning

call "%DEST%console-setup.cmd" remove >nul
rmdir /s /q "%APPDATA%\Microsoft\Windows\Start Menu\Programs\Echelon Console" 2>nul
del "%USERPROFILE%\Desktop\Echelon Console.lnk" 2>nul
del "%DEST%echelon_console.exe" "%DEST%console-setup.cmd" "%DEST%VERSION" 2>nul
echo Echelon Console is removed. Your profiles, workouts and routes are still in:
echo   %DEST%
echo Delete that folder to remove them too.
pause
rem Delete this script last; (goto) ends the script first so cmd doesn't look for the next line.
(goto) 2>nul & del "%~f0"
