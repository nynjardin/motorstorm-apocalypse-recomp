@echo off
rem Kernel test of pvs_fr / pvs_sv / pvs_sw (port\spu_native\spu_native.h): the native sphere stages against the lifted pvsjob
rem functions 0x9070, 0x91C0 and 0x94D0 with the lifted plane test and partition they call, bit for bit on random scenes,
rem + a speed figure.
rem Usage: build_stage_test.bat [module spu_recomp.c] [trials]     (default module: the lifted pvsjob of the tree, patched or not)
rem Output goes to E:\ms_perf\scratch\spu_native_test (not on I:). Run it with its full path.
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin;%PATH%"
set "HERE=%~dp0"
set "OUT=E:\ms_perf\scratch\spu_native_test"
if not exist "%OUT%" mkdir "%OUT%"
set "MOD=%~1"
if "%MOD%"=="" set "MOD=%HERE%..\..\spu\jobmod_3a4efdc828fc_e3E50\spu_recomp.c"
"I:\Projets\Recomp\.venv\Scripts\python.exe" "%HERE%extract_region.py" "%MOD%" "%OUT%\lifted_stage.inc" 00009070 000091C0 000094D0 || exit /b 1
clang -O2 -w -D_CRT_SECURE_NO_WARNINGS -mavx2 -mfma -DSPU_USE_DISPATCH_MT -DSPU_FLOAT_FAST=1 -DSPU_FLOAT_XCMP=1 -DSPU_LS_PROBES=1 -I"I:\Projets\Recomp\ps3recomp\runtime\spu" -I"%HERE%.." -I"%OUT%" "%HERE%test_pvs_stage.c" -o "%OUT%\test_pvs_stage.exe" || exit /b 1
"%OUT%\test_pvs_stage.exe" %2
