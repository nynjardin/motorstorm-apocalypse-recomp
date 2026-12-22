@echo off
rem Build MotorStorm: Apocalypse (BCES00484) port with clang-cl + Ninja.
rem Usage: build.bat [configure]   -- "configure" forces a fresh CMake configure.
setlocal
call "%~dp0paths.bat"
call "%~dp0vsenv.bat" || exit /b 1
set "ROOT=%~dp0"
set "BUILD=%ROOT%build"
rem Another build tree / another lift (an A/B exe that leaves port\build alone), both optional:
rem   PORT_BUILD_DIR=E:\ms_perf\lr\build   PORT_RECOMP_DIR=E:/ms_perf/lr/recomp_lr   (forward slashes)
if defined PORT_BUILD_DIR set "BUILD=%PORT_BUILD_DIR%"
for %%I in ("%ROOT%..") do set "REPO=%%~fI"
set "REPO=%REPO:\=/%"
set "RECOMP=%REPO%/work/BCES00484/recomp"
if defined PORT_RECOMP_DIR set "RECOMP=%PORT_RECOMP_DIR%"
rem PORT_V106=1: the 1.06 update EBOOT (docs/PROGRESS.md "Port de l'EBOOT 1.06"): own build tree on E:, own lift,
rem same sources (addresses in title_addrs.h), with the disc PGO profile (see below).
rem THE DEFAULT since 2026-12-06 (the 1.06 is the version kept and deployed): PORT_DISC=1 builds the disc build (port\build).
if not defined PORT_DISC set "PORT_V106=1"
if defined PORT_DISC set "PORT_V106="
set "V106OPT="
if defined PORT_V106 (
  if not defined PORT_BUILD_DIR set "BUILD=%PORT_BUILD_106%"
  if not defined PORT_RECOMP_DIR set "RECOMP=%REPO%/work/BCES00484_106/recomp"
  rem The disc profile is used (PORT_PGO=0 = off): the runtime / SPU / backend code is shared, the lifted game code of
  rem the profile does not match and is compiled without it. 2026-11-28 uncapped, bridge, 2 pairs: presentation 43 -> 45.7,
  rem driving 32.1 / 33.6 -> 33.6 / 34.0 FPS. Tree: E:\ms_perf\build106_pgo (the old no-PGO tree E:\ms_perf\build106 is kept).
  set "V106OPT=-DPORT_V106=ON"
)

rem Profile-guided optimisation: when a merged profile exists (made by build_pgo.bat gen + a race +
rem build_pgo.bat merge, see docs/perf.md), the build uses it: +1 FPS in the race (2026-11-23).
rem A profile older than the sources is fine (changed functions are just compiled without it).
rem PORT_PGO=0 = plain build. Changing this needs "build.bat configure" (everything recompiles).
set "PGOF="
rem Which profile: PORT_PGO_PROFILE=<path with backslashes> forces one; otherwise the disc profile, the 1.06 included.
rem (The profile made on the 1.06 build itself, E:\ms_perf\pgo106, is abandoned: picking it by default made a 1.06
rem "configure" switch profiles and recompile everything, 20 min lost on 2026-11-30. Ask for it with PORT_PGO_PROFILE.)
set "PGOPROF=%~dp0ms.profdata"
if defined PORT_PGO_PROFILE set "PGOPROF=%PORT_PGO_PROFILE%"
set "PGOPROFF=%PGOPROF:\=/%"
rem The profile's date goes into the flags (PORT_PGO_STAMP): Ninja does not track the profile
rem file, so without it a new profile + "build.bat configure" recompiled nothing.
set "PGOSTAMP="
for %%F in ("%PGOPROF%") do set "PGOSTAMP=%%~tF"
set "PGOSTAMP=%PGOSTAMP: =_%"
set "PGOSTAMP=%PGOSTAMP:/=_%"
set "PGOSTAMP=%PGOSTAMP::=_%"
if not "%PORT_PGO%"=="0" if exist "%PGOPROF%" set "PGOF=-fprofile-instr-use=%PGOPROFF% -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date /DPORT_PGO_STAMP=%PGOSTAMP%"

rem PORT_SPU_FLOAT_FAST=<0|1|2> (environment): native SPU floats in the lifted SPU sources (see
rem CMakeLists.txt). Unset = keep what the build directory has; changing it needs "configure".
set "FFOPT="
if defined PORT_SPU_FLOAT_FAST set "FFOPT=-DPORT_SPU_FLOAT_FAST=%PORT_SPU_FLOAT_FAST%"
rem PORT_SPU_FLOAT_XCMP=<0|1|2> (environment): SPU float compares, 0 = host only (see
rem CMakeLists.txt; default 1). Unset at "configure" = 1.
if defined PORT_SPU_FLOAT_XCMP set "FFOPT=%FFOPT% -DPORT_SPU_FLOAT_XCMP=%PORT_SPU_FLOAT_XCMP%"
if defined PORT_SPU_LS_PROBES set "FFOPT=%FFOPT% -DPORT_SPU_LS_PROBES=%PORT_SPU_LS_PROBES%"
rem PORT_SPU_FLOAT_EXACT=<a,b,...> (environment): lifted SPU sources kept on the exact float
rem emulation (path fragments, see CMakeLists.txt). Unset at "configure" = none.
set "FXOPT=-DPORT_SPU_FLOAT_EXACT="
if defined PORT_SPU_FLOAT_EXACT set "FXOPT=-DPORT_SPU_FLOAT_EXACT=%PORT_SPU_FLOAT_EXACT%"

rem SDL2, static (toolkit patch #158: controllers that are not XInput). Made by port\build_sdl2.bat;
rem PORT_SDL2_DIR=<install dir, forward slashes> for another one. Missing: XInput controllers only.
set "SDL2DIR=%PORT_SDL2_DIR:\=/%"
rem FFmpeg's headers (movies; its DLLs are loaded at run time): without them the exe has no movie decoder.
set "FFMPEGOPT=-DPS3RECOMP_FFMPEG_RUNTIME=OFF"
if exist "%PORT_FFMPEG_DIR%\include\libavcodec\avcodec.h" set "FFMPEGOPT=-DPS3RECOMP_FFMPEG_RUNTIME=ON -DPS3RECOMP_FFMPEG_INCLUDE_DIR=%PORT_FFMPEG_DIR:\=/%/include"

rem PORT_NO_WARNINGS=1: a quiet build (scripts\install_game.ps1; the lifted code gives over a million warnings).
set "WARNF="
if "%PORT_NO_WARNINGS%"=="1" set "WARNF=/w"

if "%1"=="configure" if exist "%BUILD%\CMakeCache.txt" del "%BUILD%\CMakeCache.txt"
if not exist "%BUILD%\CMakeCache.txt" (
  cmake -S "%ROOT%." -B "%BUILD%" -G Ninja ^
    -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl ^
    -DCMAKE_BUILD_TYPE=Release ^
    "-DCMAKE_C_FLAGS=/DWIN32 /D_WINDOWS %WARNF% %PGOF%" "-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /EHsc %WARNF% %PGOF%" ^
    "-DPS3RECOMP_DIR=%PS3RECOMP_DIR:\=/%" "-DCMAKE_PREFIX_PATH=%SDL2DIR%" ^
    %FFMPEGOPT% ^
    "-DRECOMP_DIR=%RECOMP%" ^
    "-DPython3_EXECUTABLE=%PORT_PYTHON:\=/%" ^
    -DPORT_ENABLE_SPU=ON -DPORT_SPU_INPUTS= %V106OPT% %FFOPT% "%FXOPT%" "-DPORT_SPU_FLOAT_EXACT_DEFS=%PORT_SPU_FLOAT_EXACT_DEFS%" || exit /b 1
rem SPU: lifted images live in port\spu\ (built by tools\build_spu_workloads.py --images
rem work\BCES00484\spu_images, which includes the raw WWS job PM wrapped as pm_wwsjob.elf).
)
rem Lifted TUs are huge: cap parallelism to keep memory in check (PORT_JOBS=<n>: fewer on a PC with little memory).
if not defined PORT_JOBS set "PORT_JOBS=10"
cmake --build "%BUILD%" -j %PORT_JOBS%
