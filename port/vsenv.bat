@echo off
rem The Visual Studio x64 environment, any edition (Build Tools included), and its clang-cl; called by the build scripts.
set "VSDIR="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%I"
if not defined VSDIR echo Visual Studio with the C++ x64 tools was not found.& exit /b 1
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if exist "%VSDIR%\VC\Tools\Llvm\x64\bin\clang-cl.exe" set "PATH=%VSDIR%\VC\Tools\Llvm\x64\bin;%PATH%"
where clang-cl >nul 2>nul || (echo clang-cl was not found: add "C++ Clang tools for Windows" in the Visual Studio Installer, or LLVM to PATH.& exit /b 1)
exit /b 0
