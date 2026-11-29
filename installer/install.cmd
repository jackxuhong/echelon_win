@echo off
rem Installs or upgrades Echelon Console for this Windows user; no admin needed.
rem Profiles, workouts (Data) and GPX routes (Routes) in the install folder are kept on upgrade.
setlocal
set "SRC=%~dp0"
set "DEST=%LOCALAPPDATA%\Programs\Echelon Console"
set "MENU=%APPDATA%\Microsoft\Windows\Start Menu\Programs\Echelon Console"
set "DESK=%USERPROFILE%\Desktop"
set "V="
for /f %%v in ('type "%SRC%VERSION"') do set "V=%%v"

tasklist /fi "imagename eq echelon_console.exe" | find /i "echelon_console.exe" >nul
if errorlevel 1 goto notRunning
echo Echelon Console is running. Tap Exit in it, then run install.cmd again.
goto end
:notRunning

if not exist "%DEST%\Routes" mkdir "%DEST%\Routes"
for %%f in (echelon_console.exe console-setup.cmd uninstall.cmd VERSION) do (
    copy /y "%SRC%%%f" "%DEST%\" >nul || goto failed
)
if not exist "%MENU%" mkdir "%MENU%"
powershell -NoProfile -Command "$w = New-Object -ComObject WScript.Shell; function L($p, $t) { $s = $w.CreateShortcut($p); $s.TargetPath = $t; $s.WorkingDirectory = $env:DEST; $s.Save() }; $exe = $env:DEST + '\echelon_console.exe'; L ($env:MENU + '\Echelon Console.lnk') $exe; L ($env:DESK + '\Echelon Console.lnk') $exe; L ($env:MENU + '\Echelon Routes folder.lnk') ($env:DEST + '\Routes'); L ($env:MENU + '\Uninstall Echelon Console.lnk') ($env:DEST + '\uninstall.cmd')"
if errorlevel 1 goto failed

echo Installed Echelon Console %V% in:
echo   %DEST%
echo with shortcuts on the desktop and in the Start menu, including "Echelon Routes folder" for GPX files.
echo.
echo If you used Echelon Console before from another folder, move its Data and Routes folders into the folder above.
echo.
choice /c yn /m "Start Echelon Console by itself when you sign in (console mode)"
if errorlevel 2 goto end
call "%DEST%\console-setup.cmd"
goto end

:failed
echo Install failed: couldn't copy files or make shortcuts in %DEST%.
:end
pause
