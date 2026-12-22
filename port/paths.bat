@echo off
rem Where everything is on this PC: called by build.bat, build_sdl2.bat, run.bat and run_lan.bat (never run by itself).
rem An environment variable already set wins, then local_paths.bat (yours, not in the repository: copy
rem local_paths.example.bat), then the defaults below, which follow the folders of the README.
if exist "%~dp0local_paths.bat" call "%~dp0local_paths.bat"
for %%I in ("%~dp0..\..") do set "MS_BASE=%%~fI"
if not defined PS3RECOMP_DIR set "PS3RECOMP_DIR=%MS_BASE%\ps3recomp"
if not defined PORT_PYTHON if exist "%MS_BASE%\.venv\Scripts\python.exe" set "PORT_PYTHON=%MS_BASE%\.venv\Scripts\python.exe"
rem (the python.exe of WindowsApps is often only a shortcut to the Store: taken last)
if not defined PORT_PYTHON for /f "delims=" %%I in ('where python 2^>nul ^| findstr /v /i WindowsApps') do if not defined PORT_PYTHON set "PORT_PYTHON=%%I"
if not defined PORT_PYTHON for /f "delims=" %%I in ('where python 2^>nul') do if not defined PORT_PYTHON set "PORT_PYTHON=%%I"
rem The game's folder (the one that holds PS3_GAME), the caches and the HDD the game writes, the firmware files, and the
rem update's ms3patchv0101..0106.psarc (where RPCS3 installs them).
if not defined PS3_VFS_ROOT set "PS3_VFS_ROOT=%MS_BASE%\game_disc"
if not defined PORT_DATA_ROOT set "PORT_DATA_ROOT=%~dp0data"
if not defined PS3_DEV_FLASH set "PS3_DEV_FLASH=%MS_BASE%\tools\rpcs3\dev_flash"
if not defined MS_UPDATE_DIR set "MS_UPDATE_DIR=%MS_BASE%\tools\rpcs3\dev_hdd0\game\BCES00484\USRDIR"
rem Optional: SDL 2 (build_sdl2.bat), FFmpeg's folder (include\ and bin\), a PGO profile.
if not defined PORT_SDL2_DIR set "PORT_SDL2_DIR=%MS_BASE%\sdl2_install"
if not defined PORT_FFMPEG_DIR set "PORT_FFMPEG_DIR=%MS_BASE%\ffmpeg"
if not defined PORT_BUILD_106 set "PORT_BUILD_106=%~dp0build106"
if not defined MS_LAUNCHER_TARGET set "MS_LAUNCHER_TARGET=%~dp0..\launcher\src-tauri\target"
exit /b 0
