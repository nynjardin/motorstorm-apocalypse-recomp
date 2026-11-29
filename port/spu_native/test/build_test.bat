@echo off
rem Kernel test of port\spu_native\spu_native.h: the native kernel against the lifted function, bit for bit, + a speed figure.
rem Usage: build_test.bat [module spu_recomp.c] [trials]
rem   module: the ORIGINAL lifted text (default: the backup made before scripts\patch_spu_native.py) or a patched one.
rem Output goes to E:\ms_perf\scratch\spu_native_test (not on I:).
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin;%PATH%"
set "HERE=%~dp0"
set "OUT=E:\ms_perf\scratch\spu_native_test"
if not exist "%OUT%" mkdir "%OUT%"
set "MOD=%~1"
if "%MOD%"=="" set "MOD=E:\ms_perf\backup_spu\jobmod_3a4efdc828fc_e3E50_spu_recomp.c.orig"
"I:\Projets\Recomp\.venv\Scripts\python.exe" "%HERE%extract_lifted.py" "%MOD%" 00007BD8 "%OUT%\lifted_pvs_cull.inc" lifted_pvs_cull || exit /b 1
clang -O2 -w -D_CRT_SECURE_NO_WARNINGS -mavx2 -mfma -DSPU_USE_DISPATCH_MT -DSPU_FLOAT_FAST=1 -DSPU_FLOAT_XCMP=1 -DSPU_LS_PROBES=1 -I"I:\Projets\Recomp\ps3recomp\runtime\spu" -I"%HERE%.." -I"%OUT%" "%HERE%test_pvs_cull.c" -o "%OUT%\test_pvs_cull.exe" || exit /b 1
"%OUT%\test_pvs_cull.exe" %2
