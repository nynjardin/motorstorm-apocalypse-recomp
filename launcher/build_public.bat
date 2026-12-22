@echo off
rem Build the launcher for a public release (GitHub): the same exe as build.bat, but with our own
rem icon, never the game's emblem (icons\game.ico is made from the player's ICON0.PNG and must not
rem be given to others). Its own target directory, so the player's build is left as it is.
rem Output: %CARGO_TARGET_DIR%\release\Launcher.exe, and MotorStorm-Apocalypse-Launcher.zip beside it: what a release holds
rem (the launcher and scripts\install_game.ps1, which its "Install the game" page runs).
setlocal
call "%~dp0..\port\paths.bat"
if not defined CARGO_TARGET_DIR set "CARGO_TARGET_DIR=%MS_LAUNCHER_TARGET%_public"
set "LAUNCHER_PUBLIC=1"
rem No path of this machine in the exe (Rust keeps the sources' paths for its panic messages).
set "RUSTFLAGS=--remap-path-prefix=%USERPROFILE%=~ --remap-path-prefix=%~dp0=launcher\"
cd /d "%~dp0src-tauri"
"%USERPROFILE%\.cargo\bin\cargo.exe" build --release %*
if errorlevel 1 exit /b 1
powershell -NoProfile -Command "Compress-Archive -Force -LiteralPath '%CARGO_TARGET_DIR%\release\Launcher.exe','%~dp0..\scripts\install_game.ps1' -DestinationPath '%CARGO_TARGET_DIR%\release\MotorStorm-Apocalypse-Launcher.zip'" || exit /b 1
echo done: %CARGO_TARGET_DIR%\release\MotorStorm-Apocalypse-Launcher.zip
