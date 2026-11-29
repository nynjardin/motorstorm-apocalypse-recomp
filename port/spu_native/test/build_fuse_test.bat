@echo off
rem Test of scripts\spu_fuse.py on one region: the fused function against the lifted fragments, bit for bit, + a speed figure.
rem Usage: build_fuse_test.bat [module spu_recomp.c] [trials]     (default module: the lifted pvsjob of the tree)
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
clang -O2 -w -D_CRT_SECURE_NO_WARNINGS -mavx2 -mfma -DSPU_USE_DISPATCH_MT -DSPU_FLOAT_FAST=1 -DSPU_FLOAT_XCMP=1 -DSPU_LS_PROBES=1 -I"I:\Projets\Recomp\ps3recomp\runtime\spu" -I"%HERE%.." -I"%OUT%" "%HERE%test_fuse_A4C0.c" -o "%OUT%\test_fuse_A4C0.exe" || exit /b 1
"%OUT%\test_fuse_A4C0.exe" %2
