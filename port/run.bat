@echo off
rem Run the MotorStorm: Apocalypse port. Game data is read in place from the dump.
setlocal
rem PS3_VFS_ROOT set before the call = another game folder (a test copy: scripts\vfs_link_copy.ps1).
rem Folders of this PC: paths.bat, local_paths.bat.
call "%~dp0paths.bat"
set "ELF=%~dp0..\game\BCES00484\EBOOT.elf"
rem PORT_V106=1: the 1.06 update EBOOT (built by port\build.bat; docs\PROGRESS.md "Port de l'EBOOT 1.06").
rem THE DEFAULT since 2026-12-06 (exe E:\ms_perf\build106_pgo, log port\run106.log): PORT_DISC=1 runs the disc build.
if not defined PORT_DISC set "PORT_V106=1"
if defined PORT_DISC set "PORT_V106="
if defined PORT_V106 set "ELF=%~dp0..\game\BCES00484_106\EBOOT.elf"
rem 1.06: BootCheck must report the PATCH attribute or the game never mounts ms3patchv01xx (toolkit patch #75).
if defined PORT_V106 if not defined PS3_GAME_ATTRIBUTES set "PS3_GAME_ATTRIBUTES=1"
rem 1.06 has PlayStation Move / Eye code: with the toolkit's virtual camera attached it loops on cellCameraOpenEx and the boot stalls.
if defined PORT_V106 if not defined PS3_CAMERA set "PS3_CAMERA=0"
rem Firmware files the title reads (Multistream's flashMP3.pic): the user's RPCS3 install.
rem (PS3_DEV_FLASH, set by paths.bat)
rem Multistream loads codec code (flashMP3.pic...) into SPU local store at run time and calls it:
rem no lift can exist for it, so the SPU interpreter runs it (otherwise the mixer task dies).
if not defined SPU_INTERP_UNLIFTED set "SPU_INTERP_UNLIFTED=1"
rem Lifted WWS job modules (x25 in race vs the interpreter). PORT_JOBMODS=0 = all interpreted.
if not defined PORT_JOBMODS set "PORT_JOBMODS=1"
rem The title's main WWS job manager (Wws_Job/EvoDefault) is created with maxContention 1: one
rem SPU ran all its jobs, the race's critical path. Two SPUs: race 8.6 -> 9.4 FPS standing
rem (2026-11-21). Four SPUs: 17 -> 21-22 FPS driving, frame 59 -> 44 ms (2026-11-22 evening, the
rem 12 ms job batch wait at 006BCB6C ran on exactly 2 lanes). EvoDefault:5,EvoHigh:2 is no
rem faster (the instance has 5 SPUs). SPURS_MAXCONT=none = the title's values; EvoDefault:2 =
rem the previous default, to try first if jobs misbehave (wrong physics/animation, freeze).
rem EvoHigh (maxContention 1) chained 4-12 small jobs on one lane while the main thread waited
rem (~5 ms a frame): 2 lanes. No gain while the RSX thread was the limit; with toolkit patch #31
rem driving 22.3 / 22.0 -> 25.6 / 22.7 FPS (2026-11-22 night). EvoDefault:4 = before.
rem 2026-12-07: EvoDefault:5. Since the render side no longer bounds the frame (toolkit patches #129-#131) the job
rem chain does: the fifth lane starts the last big renderablejob 1.5-2 ms earlier, frame -1 ms over ten runs at
rem 5120x1440 quality max (+0.7 to +1 FPS). EvoDefault:4,EvoHigh:2 = the default of before.
rem 2026-12-08: a sixth lane (SPURS_NSPUS=6: the title asks for 5 SPUs, a PS3 has 6; EvoDefault:6). In the heaviest
rem shot of Interstate (15 000 draws, 5120x1440 quality max) the longest renderablejob (17 ms) waited 4 ms for a free
rem lane behind light jobs: last job end 40.3 -> 38.8 ms, frame -1.2 ms; Haight driving 26 -> 28-29 FPS with the rest
rem of that night's changes. SPURS_NSPUS=5 + SPURS_MAXCONT=EvoDefault:5,EvoHigh:2 = the default of before, and
rem still the default on a machine with fewer than 12 logical processors (measured on 16: on fewer the game's
rem own threads would share cores).
rem 2026-12-08 afternoon: EvoHigh:6 with the six lanes. The small jobs that come before the culling (EvoHigh, stage
rem after stage until +10 ms of the frame) ran on 2 lanes; with PORT_FIFO_WAIT=3 the frame of that shot goes
rem 39.3 -> 38.1 ms (three pairs: -1, -1, +0.9 ms). EvoDefault:6,EvoHigh:2 = before.
set "PORT_BIGCPU=0"
if %NUMBER_OF_PROCESSORS% GEQ 12 set "PORT_BIGCPU=1"
if not defined SPURS_NSPUS if "%PORT_BIGCPU%"=="1" set "SPURS_NSPUS=6"
if not defined SPURS_MAXCONT if "%PORT_BIGCPU%"=="1" set "SPURS_MAXCONT=EvoDefault:6,EvoHigh:6"
if not defined SPURS_MAXCONT set "SPURS_MAXCONT=EvoDefault:5,EvoHigh:2"
rem A render job whose element list has this many entries or more is submitted as two jobs, one per half of the list
rem (port\job_order.cpp, hook on func_00680DD8). The two longest renderablejob of the main view (14-17 ms each, alone
rem on their lanes at the end of the frame) become four of 7-9 ms: last job end 37.9 -> 33.6 / 34.4 ms, frame
rem 38.1 -> 35.5 / 36.0 ms in the heavy shot of Interstate (27.4-28 FPS against 25.2-25.6). 0 = off (before 2026-12-08).
rem PORT_RJ_SPLIT=200:3 = three jobs (no better: the FIFO drain then bounds the frame).
if not defined PORT_RJ_SPLIT set "PORT_RJ_SPLIT=200"
rem Checksums of the textures a frame binds again, on 3 helper threads (toolkit patch #110, same sums): render
rem thread's recording 31 -> 26 ms in that shot. It did not show while the job chain bounded the frame; with the sixth
rem lane it does (frame 39.6 -> 38.7 ms). 0 = on the render thread, as before 2026-12-08 (and on a small machine).
if not defined TEX_CSUM_THREADS if "%PORT_BIGCPU%"=="1" set "TEX_CSUM_THREADS=3"
rem The source bytes of the cached geometry verified by 3 helper threads from the flip on (toolkit patch #142): the FIFO
rem thread's pass over a frame of 15 000 draws 33.2 -> 29.4 ms (it hashed 28 MB a frame, now 0.1-0.4). 0 = on the FIFO
rem thread, as before 2026-12-09 (and on a small machine).
if not defined GEO_PRE_THREADS if "%PORT_BIGCPU%"=="1" set "GEO_PRE_THREADS=3"
rem Memo of the dxtblendjob SPU job (1.06; port\dxtblend_memo.cpp, scripts\patch_dxtblend_skip.py): a job whose
rem inputs (two DXT blocks + the blend factor) and output block are what they were at its last run is not run
rem again (34 jobs a frame on Therapie shopping, 28.7 -> 0.9 ms of lane time, frame -2.5 to -3 ms, 27 -> 30 FPS at
rem 5120x1440 quality max; a real run is forced every 120 skips). 0 = every job runs, as before 2026-12-07.
if not defined PORT_DXT_MEMO set "PORT_DXT_MEMO=1"
rem Stall recorder (port\stall_watch.cpp): when the game shows no new frame for this many ms, the log gets "[stall]" lines:
rem who had the processors (the game or another program), page faults, and what each thread of the game was doing
rem (scripts\stall_resolve.py names the stacks). Costs nothing while frames come. 0 = off.
if not defined PORT_STALL_WATCH set "PORT_STALL_WATCH=600"
rem Process priority above normal: the recorder caught the stall of the night of 2026-12-08 (a frame of 1.1 s): Windows
rem Defender on 9 processors + a browser on 3, the game left with 1.4. Test with 12 busy processes for 20 s during the
rem Therapie presentation (5120x1440 quality max, 30 FPS cap): normal 6-9 FPS, above 20-23, high 22-24 (the rest is the
rem load sitting on the sibling hyperthreads). PORT_PRIORITY=normal = as before, high = the class above.
if not defined PORT_PRIORITY set "PORT_PRIORITY=above"
rem Every MFC channel access looks its engine up under a lock + list walk unless this cache is on
rem (toolkit default off). Race 2026-11-21: 16.7 / 11.3 / 12.6 FPS, the best run of the day.
if not defined SPU_MFC_LOOKUP_CACHE set "SPU_MFC_LOOKUP_CACHE=1"
rem Frame clock pause: 0 = the fixed Sleep(4) between FIFO drains (measured no slower than 1 =
rem wake as soon as the FIFO has work, which looked a little worse in the race presentation).
rem 3 (default since 2026-12-08) = wake at the flip request and look at the FIFO every ms: the drain of the heaviest
rem frames ends 1.5 ms sooner (37.3 -> 35.7-36.8 ms). 0 = before.
if not defined PORT_FIFO_WAIT set "PORT_FIFO_WAIT=3"
rem render_frame on a worker thread (toolkit patch #17). No gain when it was written (2026-11-21),
rem but since the game side got faster the main thread waits ~9 ms a frame for the RSX to consume
rem the previous frame (func_0085D1A0 polls the gcm "ref" register): race 2026-11-22
rem 17.2 / 11.6 / 13.3 -> 19.5 / 13.5 / 14.5 FPS. RSX_ASYNC=0 = render on the FIFO thread.
if not defined RSX_ASYNC set "RSX_ASYNC=1"
rem sys_timer_usleep under 1 ms spins on PAUSE instead of SwitchToThread system calls (the main
rem thread and JobBatchHandler poll thousands of times a second): +2-5 %. 0 = the old loop.
if not defined PS3_USLEEP_SPIN set "PS3_USLEEP_SPIN=8"
rem Open-reservation counts (upstream 585c8efa): a reservation break skips its scan of every
rem guest context when nobody else holds a reservation on the line. Needs the lwarx/ldarx notes
rem in the lifted code (scripts\resv_open_patch.py, or a lift with --resv-open-count).
rem Race 2026-11-22: drive 16.5 -> 17.5 FPS (3 pairs). 0 = scan every time.
if not defined PS3RECOMP_PPU_RESV_OPEN_COUNT set "PS3RECOMP_PPU_RESV_OPEN_COUNT=1"
rem Per-worker SPURS wake (upstream fcfc3054): a dispatch wakes only the policy-module worker it
rem filled, not every worker of the instance. Race 2026-11-22 (3 pairs): standing 15.1 -> 16.2 FPS,
rem driving unchanged. 0 = one shared condition variable. New freeze: try 0 here too.
if not defined PS3RECOMP_SPURS_WORKER_WAKE set "PS3RECOMP_SPURS_WORKER_WAKE=1"
rem SPU code runs under MXCSR round-toward-zero + flush-to-zero + denormals-are-zero, the SPU's own
rem float behaviour: the port's lifted SPU sources are built with native single-precision floats
rem (PORT_SPU_FLOAT_FAST=1, toolkit patch #40) and expect it. 2026-11-23: race driving 22 -> 25-26
rem FPS, standing +1, and the Multistream music stopped stuttering. 0 = default MXCSR (the native
rem ops then round to nearest and keep denormals: works, a little further from the SPU).
if not defined SPU_FLOAT_RZ set "SPU_FLOAT_RZ=1"
rem Persistent cache of converted indexed geometry (toolkit patch #43): nearly every indexed batch
rem of a race frame is byte for byte one the backend already converted, and converting them again
rem was half of the RSX FIFO thread, which bounded the frame. Content is hashed at every use.
rem 2026-11-23: standing 23 -> 26.6 and 21.3 -> 25.6 FPS, driving +1 to +3.5. 0 = convert every
rem batch every frame; try 0 first if geometry is missing or wrong. GEO_STATS=<frames> = counters.
if not defined GEO_CACHE set "GEO_CACHE=1"
rem The title limits itself to 30 FPS through the RSX: each frame queues SEMAPHORE_ACQUIRE(label
rem 72 == 1) in front of its flip, and its vblank handler writes the 1 two vblanks after the
rem previous flip. The toolkit skips ACQUIRE by default (0): nothing held the title back, and it
rem ran 30 % too fast whenever the machine could do 40 FPS (2026-11-23). 1 = the walker waits,
rem as the RSX does. _MS = how long before an acquire nobody answers is given up (a "[SEMA] ...
rem gave up" line in run.log, 4 FPS instead of a hang). Goes with the vblank clock of main.cpp
rem (PORT_VBLANK_THREAD, PORT_VBLANK_HZ=59.94) and the MLAA labels cleared in hle_overrides.cpp:
rem docs\hle.md "Frame pacing".
rem Above 30 FPS at normal game speed: PORT_SIM_RT=1 puts the title's simulation clock in its
rem real-time mode (each frame advances by the wall time, not by a fixed 1/30 s) and the flip
rem interval at PORT_SIM_INTERVAL vblanks (1 = up to 60 FPS, 2 = 30 at most but no slow-down
rem under 30). 0 = the game as shipped. 2026-11-24, bridge: 41 FPS standing, 46 driving, race
rem clock x0.999 of the wall clock. docs\hle.md "Above 30 FPS at normal speed".
if not defined PORT_SIM_RT set "PORT_SIM_RT=0"
rem Movies (docs\hle.md "Movies"): the real AVI files play (PORT_PLAY_VIDEOS=1) when FFmpeg is found
rem (avcodec-62.dll, avutil-60.dll, swresample-6.dll beside the exe); without it, or with 0, every movie is
rem a short copy of the logo clip. On since 2026-11-27: the stall of the first movie (toolkit patch #73,
rem sys_lwcond_wait woke without a signal) and the crackling sound (#74: AC-3 given in the channels the
rem title asks for, one audio block every 5.33 ms) are fixed. START skips a movie.
rem VDEC_SEQDONE_ASYNC_MS=30: SEQDONE after cellVdecEndSeq comes from a helper thread, as on the console;
rem synchronous, the first movie's teardown raced the second one (memory corrupted at "GameIntro").
rem Keep run.bat, run_lan.bat and portable.cpp's list the same.
if not defined PORT_PLAY_VIDEOS set "PORT_PLAY_VIDEOS=1"
if not defined VDEC_SEQDONE_ASYNC_MS set "VDEC_SEQDONE_ASYNC_MS=30"
if not defined GCM_SEMA_ACQUIRE set "GCM_SEMA_ACQUIRE=1"
if not defined GCM_SEMA_ACQUIRE_MS set "GCM_SEMA_ACQUIRE_MS=250"
rem D3D12 per-frame vertex buffer: a race frame needs ~2.2M (default 393216: its main pass and
rem post-processing were dropped). Costs n * 512 bytes of upload heap (~1.5 GB here).
if not defined RSX_MAX_VERTICES set "RSX_MAX_VERTICES=3145728"
rem Compiled guest shaders (D3DCompile bytecode), reused across runs: the race start compiles ~1100.
if not defined RSX_SHADER_CACHE set "RSX_SHADER_CACHE=%PORT_DATA_ROOT%\shader_cache"
rem The toolkit replaces a VS projection whose c[0].x is outside (0,8) by a fixed perspective
rem (a vkcube workaround): this title's shadow-map matrices have c00 < 0, so every shadow caster
rem got depth ~1/99 and the sun cast no shadows. Off for this title.
if not defined VP_NOFIXPROJ set "VP_NOFIXPROJ=1"
rem Render resolution (toolkit patch #63, docs\lanceur.md): set PORT_RES=1920x1080 (or 2560x1440,
rem 3840x2160) before calling this file; main.cpp turns it into RSX_OUT / RSX_RT_SCALE and the
rem lists of fragment programs that need care under a scale (RSX_WPOS_HOST, RSX_FP_GUEST_GRID).
rem Not set here: 1280x720, the title's own display mode, stays the default.
rem The title's HDD (game data + ~700 cache files, 100+ MB): on F:, next to the dumps, not on I:.
if not defined PS3_HDD0_ROOT set "PS3_HDD0_ROOT=%PORT_DATA_ROOT%\dev_hdd0"
if not defined PS3_HDD1_ROOT set "PS3_HDD1_ROOT=%PORT_DATA_ROOT%\dev_hdd1"
rem Save data and trophies: the toolkit's default is .\gamedata relative to the CURRENT directory,
rem so a launch from another directory started on a blank save (first-boot screen/pad setup) and
rem left a stray gamedata\ there. Pinned next to this script, wherever the launch comes from.
if not defined PS3_GAMEDATA_ROOT set "PS3_GAMEDATA_ROOT=%~dp0gamedata"
if not exist "%PS3_HDD0_ROOT%" mkdir "%PS3_HDD0_ROOT%"
if not exist "%PS3_HDD1_ROOT%" mkdir "%PS3_HDD1_ROOT%"
rem The 1.06 patch archives (ms3patchv0101-0106) live in BLES00000\USRDIR only while the 1.06 build runs: the disc
rem EBOOT opens ms3patchv0101/0102 from there too and then loads for ever (found 2026-11-28, Festival loading).
set "P106=%PS3_HDD0_ROOT%\game\BLES00000\_patches106"
set "PUSR=%PS3_HDD0_ROOT%\game\BLES00000\USRDIR"
if defined PORT_V106 if exist "%P106%\ms3patchv01*.psarc" move /Y "%P106%\ms3patchv01*.psarc" "%PUSR%\" >nul
rem First run on a PC: the update's six archives (610 MB) are copied from where RPCS3 installed them.
if defined PORT_V106 if not exist "%PUSR%\ms3patchv0106.psarc" if exist "%MS_UPDATE_DIR%\ms3patchv0106.psarc" robocopy "%MS_UPDATE_DIR%" "%PUSR%" ms3patchv010*.psarc /NFL /NDL /NJH /NJS >nul
if defined PORT_V106 if not exist "%PUSR%\ms3patchv0106.psarc" echo [run] the update's ms3patchv0101..0106.psarc are missing: set MS_UPDATE_DIR in port\local_paths.bat
if not defined PORT_V106 if exist "%PUSR%\ms3patchv01*.psarc" move /Y "%PUSR%\ms3patchv01*.psarc" "%P106%\" >nul
rem Files of ms3.psarc replaced at read time (menus: docs\reseau.md), the disc is not touched:
rem the patch list made by scripts\psarc_patch.py, when it exists. PORT_PSARC_PATCHES=0 = off.
if not defined PORT_PSARC_PATCHES if exist "%~dp0psarc_patches.bin" set "PORT_PSARC_PATCHES=%~dp0psarc_patches.bin"
if defined PORT_V106 if "%PORT_PSARC_PATCHES%"=="%~dp0psarc_patches.bin" set "PORT_PSARC_PATCHES=%~dp0psarc_patches_106.bin"
rem PORT_QUALITY=max or min (1.06): the same list plus a distance-quality profile (port\psarc_quality_*.json,
rem scripts\psarc_patch.py; the launcher's "distance quality"). Same rule in port\portable.cpp.
if defined PORT_V106 if defined PORT_QUALITY if "%PORT_PSARC_PATCHES%"=="%~dp0psarc_patches_106.bin" if exist "%~dp0psarc_patches_106_q%PORT_QUALITY%.bin" set "PORT_PSARC_PATCHES=%~dp0psarc_patches_106_q%PORT_QUALITY%.bin"
rem PORT_PAD_GLYPHS=auto (unset) / ps / xbox: button pictograms; Xbox ones from the table of scripts\make_pad_glyphs.py,
rem auto = PlayStation ones when a Sony pad is plugged in (port\pad_glyphs.cpp).
if not defined PORT_PAD_GLYPHS_FILE if exist "%~dp0pad_glyphs_xbox.bin" set "PORT_PAD_GLYPHS_FILE=%~dp0pad_glyphs_xbox.bin"
rem PORT_EXE = another build of the port (an A/B exe, the PGO builds on E:: port\build_pgo.bat).
if not defined PORT_EXE set "PORT_EXE=%~dp0build\MotorStormApocalypse.exe"
if defined PORT_V106 if "%PORT_EXE%"=="%~dp0build\MotorStormApocalypse.exe" set "PORT_EXE=%PORT_BUILD_106%\MotorStormApocalypse.exe"
rem PORT_RUN_LOG = another log file (a second instance on the same machine: run_lan.bat).
if not defined PORT_RUN_LOG set "PORT_RUN_LOG=%~dp0run.log"
if defined PORT_V106 if "%PORT_RUN_LOG%"=="%~dp0run.log" set "PORT_RUN_LOG=%~dp0run106.log"
rem A crash writes its own minidump here (port\crash_dump.cpp, docs\debugging.md); PORT_CRASH_DUMP=0 = none.
if not defined PORT_CRASH_DUMP set "PORT_CRASH_DUMP=%PORT_DATA_ROOT%\crash"
"%PORT_EXE%" "%ELF%" "%PS3_VFS_ROOT%" %* > "%PORT_RUN_LOG%" 2>&1
echo exit code %ERRORLEVEL% (log: %PORT_RUN_LOG%)
