@echo off
rem Build SDL2 as a STATIC library for the port (toolkit patch #158: controllers that are not XInput --
rem DualShock 4, DualSense, Switch Pro, generic DirectInput pads -- read through SDL's game-controller layer).
rem Same compiler as the port (clang-cl, Release, /MD), so the exe needs no SDL2.dll beside it.
rem Usage: build_sdl2.bat [<SDL2 source dir>] [<install dir>]
rem   defaults: E:\ms_perf\ext\sdl2_dl\SDL2-2.32.10 (the release tarball of libsdl-org/SDL, release-2.32.10)
rem             E:\ms_perf\ext\sdl2_install
rem Then build.bat configure: port\CMakeLists.txt finds it there (or through PORT_SDL2_DIR=<install dir>).
rem Without it the port still builds, XInput controllers only.
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin;%PATH%"
set "SRC=E:\ms_perf\ext\sdl2_dl\SDL2-2.32.10"
if not "%~1"=="" set "SRC=%~1"
set "DST=E:\ms_perf\ext\sdl2_install"
if not "%~2"=="" set "DST=%~2"
set "BLD=%DST%_build"
rem SDL_LIBC=ON: the C runtime of the exe (SDL's own replacements are for builds without one).
rem No audio / render / tests: the port only opens SDL's joystick + game-controller subsystems.
cmake -S "%SRC%" -B "%BLD%" -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl ^
  -DCMAKE_INSTALL_PREFIX="%DST%" ^
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_LIBC=ON ^
  -DSDL_AUDIO=OFF -DSDL_RENDER=OFF || exit /b 1
cmake --build "%BLD%" -j 10 || exit /b 1
cmake --install "%BLD%" || exit /b 1
echo SDL2 static installed in %DST%
