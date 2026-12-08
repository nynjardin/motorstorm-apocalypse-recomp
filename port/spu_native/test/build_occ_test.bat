@echo off
rem Kernel test of pvs_occ (port\spu_native\spu_native.h): the native occlusion stage against the lifted pvsjob function 0xA4C0,
rem bit for bit on random scenes, + a speed figure.
rem Usage: build_occ_test.bat [module spu_recomp.c] [trials]     (default module: the lifted pvsjob of the tree, patched or not)
rem Output goes to E:\ms_perf\scratch\spu_native_test (not on I:).
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin;%PATH%"
set "HERE=%~dp0"
set "OUT=E:\ms_perf\scratch\spu_native_test"
if not exist "%OUT%" mkdir "%OUT%"
set "MOD=%~1"
if "%MOD%"=="" set "MOD=%HERE%..\..\spu\jobmod_3a4efdc828fc_e3E50\spu_recomp.c"
"I:\Projets\Recomp\.venv\Scripts\python.exe" "%HERE%..\..\..\scripts\spu_fuse.py" "%MOD%" 0000A4C0 --out "%OUT%\fused_A4C0.inc" --lifted-out "%OUT%\lifted_A4C0.inc" || exit /b 1
clang -O2 -w -D_CRT_SECURE_NO_WARNINGS -mavx2 -mfma -DSPU_USE_DISPATCH_MT -DSPU_FLOAT_FAST=1 -DSPU_FLOAT_XCMP=1 -DSPU_LS_PROBES=1 -I"I:\Projets\Recomp\ps3recomp\runtime\spu" -I"%HERE%.." -I"%OUT%" "%HERE%test_pvs_occ.c" -o "%OUT%\test_pvs_occ.exe" || exit /b 1
"%OUT%\test_pvs_occ.exe" %2
