@echo off
rem Copy this file to local_paths.bat and keep the lines you need: where things are on your PC. Every line is optional
rem (paths.bat has the defaults). Write plain paths: the Python scripts read this file too and skip a value with a variable.
rem The game's folder: the one that holds PS3_GAME.
if not defined PS3_VFS_ROOT set "PS3_VFS_ROOT=D:\Games\MotorStorm Apocalypse"
rem The folder of ms3patchv0101.psarc .. ms3patchv0106.psarc (the update, as RPCS3 installs it).
if not defined MS_UPDATE_DIR set "MS_UPDATE_DIR=D:\rpcs3\dev_hdd0\game\BCES00484\USRDIR"
rem The PS3 firmware as RPCS3 installs it.
if not defined PS3_DEV_FLASH set "PS3_DEV_FLASH=D:\rpcs3\dev_flash"
rem Optional: the toolkit, Python, SDL 2, FFmpeg (the folder with include\ and bin\), the build folder (several GB).
rem if not defined PS3RECOMP_DIR set "PS3RECOMP_DIR=D:\Recomp\ps3recomp"
rem if not defined PORT_PYTHON set "PORT_PYTHON=D:\Recomp\.venv\Scripts\python.exe"
rem if not defined PORT_SDL2_DIR set "PORT_SDL2_DIR=D:\Recomp\sdl2_install"
rem if not defined PORT_FFMPEG_DIR set "PORT_FFMPEG_DIR=D:\Recomp\ffmpeg"
rem if not defined PORT_BUILD_106 set "PORT_BUILD_106=D:\Recomp\build106"
rem if not defined PORT_DATA_ROOT set "PORT_DATA_ROOT=D:\Recomp\data"
rem AMD FidelityFX SDK 2.4.0, its signedbin folder (frame generation, FSR anti-aliasing; scripts\deploy_game.ps1).
rem if not defined PORT_FFX_BIN set "PORT_FFX_BIN=D:\Recomp\fsr-sdk-2.4.0\Kits\FidelityFX\signedbin"
rem Intel XeSS SDK 3.0.2, its bin folder (libxess_fg.dll, libxell.dll: the other frame generation).
rem if not defined PORT_XESS_BIN set "PORT_XESS_BIN=D:\Recomp\xess-sdk-3.0.2\bin"
