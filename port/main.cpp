/*
 * ps3recomp game project -- entry point template.
 *
 * This is the runner. It boots a lifted title through the toolkit's PPU
 * scaffold: allocate the flat guest VM, load the PPU ELF named on the command
 * line, register the lifted function table and the HLE NID handlers, start a
 * frame clock, and dispatch the entry OPD.
 *
 * The scaffold does the work; nothing below reimplements it. ppu_load_elf,
 * ppu_recomp_register, ppu_hle_init, ppu_sysprx_register, ppu_fs_register,
 * lv2_init_syscalls and ppu_run all come from the toolkit, compiled into this
 * project from PS3RECOMP_DIR (see CMakeLists.txt). What is left here is the
 * part a port owns: which backend to present through, how the frame clock is
 * paced, and whatever diagnostics the title turns out to need.
 *
 * runtime/ppu/tests/boot_main.cpp in the toolkit is the same boot in its
 * fully-instrumented form -- crash filter, hang watchdog, guest-PC sampling
 * profiler. Read it when a boot goes wrong; copy from it what the title
 * needs. It is deliberately not what a fresh project starts with.
 *
 * The one part that IS duplicated from it is the frame clock below, because a
 * port is expected to change its pacing and a shared one would be the wrong
 * shape for that. It was copied faithfully, comments and all. If a pacing bug
 * is fixed in one of the two, look at the other.
 *
 * This builds on Windows, macOS and Linux. CI builds and runs it against the
 * boot smoke title on the last two, and compile-checks it against clang-cl on
 * the first (tools/check_ppu_scaffold.py).
 */

/* The lifter's generated header, which declares ppu_context and the function
 * table. It comes first: everything below is written against that struct. */
#include "ppu_recomp.h"

/* The Win32 names -- Sleep, GetTickCount64, CreateThread, InterlockedIncrement,
 * VirtualAlloc, the scalar typedefs -- from one place. On Windows this is a
 * passthrough to <windows.h>; off Windows the toolkit's shim supplies the same
 * names over pthreads and mmap, so the call sites below are written once. */
#include "win32_compat.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#ifndef _WIN32
#include <sys/mman.h>   /* mmap: the guest arena, see alloc_guest_vm */
#endif

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>   /* the main thread's run loop, see run_guest */
#include <pthread.h>
#endif

#ifdef _WIN32
/* timeBeginPeriod: <windows.h> arrives with WIN32_LEAN_AND_MEAN set, which
 * excludes the multimedia timer API, so it is asked for by name -- and after
 * windows.h, since timeapi.h uses UINT. No shim exists off Windows because
 * there is nothing to shim: the 15.6 ms default timer granularity this works
 * around is a Windows problem. */
#include <timeapi.h>
#include "prewarm_labels.h"   /* UTF-8 texts of the loading screen */
#include "title_addrs.h"      /* T_SIM_*: the simulation clock's addresses in the disc or the 1.06 EBOOT */
#endif

/* ---------------------------------------------------------------------------
 * What the scaffold gives this file
 * -----------------------------------------------------------------------*/
extern "C" {
uint32_t ppu_load_elf(const char* path);      /* ELF -> guest RAM, returns entry OPD */
void     ppu_recomp_register(void);           /* generated: lifted table -> address map */
void     ppu_hle_init(void);                  /* firmware import NID -> HLE handler */
void     ppu_sysprx_register(void);           /* boot-critical CRT (sys_initialize_tls, ...) */
void     ppu_fs_register(void);               /* cellFs over the real game directory */
}
extern "C" const char* g_hle_inflight[];   /* ppu_hle.cpp (PORT_WATCH) */
extern "C" const char* g_last_hle_name;
extern "C" void ppu_report_guest_lrs(void);
extern "C" void port_hwwatch_start(void);   /* port_hwwatch.cpp */
extern "C" void port_stall_watch_start(void);   /* stall_watch.cpp */
extern "C" void port_listdump(void);
extern "C" {
void     lv2_init_syscalls(void);             /* the lv2 syscall table */
int      ppu_run(uint32_t entry_opd, uint32_t stack_top);

/* This project's own: load whatever real system PRX modules the title needs
 * into guest RAM and register their exports. stubs.cpp has the empty version
 * a game with no lifted PRX wants. */
void     ps3_load_prx_modules(void);

extern const char* ppu_vfs_root;              /* host dir the PS3 mount points map into */
void     ps3_host_quit(const char* why);      /* cellSysutil.c: REQUEST_EXITGAME, then exit 0 */

/* sys_ppu_thread.c: the main thread's stack, as sys_ppu_thread_get_stack_information
 * reports it. Left at 0 it names VM_STACK_BASE, the first created thread's stack. */
extern uint32_t g_ppu_main_stack_addr;
extern uint32_t g_ppu_main_stack_size;

/* The status the guest handed to sys_process_exit. A title that exits that way
 * never returns through ppu_run, so this is only read on the path where the
 * entry function unwound instead. */
extern int     g_sys_process_exit_called;
extern int32_t g_sys_process_exit_code;

/* Host-provided symbols the runtime and the HLE libraries link against. */
uint8_t* vm_base = nullptr;
extern uint32_t ppu_vm_size;                  /* ppu_loader.cpp: the OOB guard */

/* Guest-callback dispatch. g_ps3_guest_caller is the hook the HLE runtime
 * calls back into recompiled code through -- cellSysutil events and the GCM
 * vblank/flip handlers. ppu_guest_call does the OPD -> dispatch. */
typedef void (*ps3_guest_caller_fn)(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                    uint64_t, uint64_t, uint64_t, uint64_t);
extern ps3_guest_caller_fn g_ps3_guest_caller;
uint64_t ppu_guest_call(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t);

/* The GCM half of the frame clock. */
void     cellGcmTickVBlank(void);
void     cellGcmTickFlip(void);
int      cellGcm_take_flip_pending(void);
void     cellGcm_rsx_process_fifo(void);      /* drain get -> put */
unsigned cellGcm_flip_request_count(void);
}

/* ---------------------------------------------------------------------------
 * RSX present backend
 * -----------------------------------------------------------------------*/
/* D3D12 on Windows, Metal on Apple, and the null backend's headless software
 * path anywhere else -- the same selection runtime/host/host_posix.c and the
 * toolkit's boot harness make. All three expose the same three entry points,
 * so the frame clock below is backend-agnostic. */
#if defined(_WIN32)
extern "C" int  rsx_d3d12_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" int (*g_rsx_prewarm_prepare)(void (*progress)(long done, long total));   /* toolkit patch #87 */
extern "C" int port_game_shaders_prepare(void (*progress)(long done, long total));    /* rpk_shaders.cpp */
extern "C" void rsx_d3d12_backend_present(void);
extern "C" int  rsx_d3d12_backend_pump_messages(void);
#  define rsx_backend_init    rsx_d3d12_backend_init
#  define rsx_backend_present rsx_d3d12_backend_present
#  define rsx_backend_pump    rsx_d3d12_backend_pump_messages
#  define RSX_BACKEND_NAME    "D3D12"
#elif defined(__APPLE__)
extern "C" int  rsx_metal_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_metal_backend_present(void);
extern "C" int  rsx_metal_backend_pump_messages(void);
#  define rsx_backend_init    rsx_metal_backend_init
#  define rsx_backend_present rsx_metal_backend_present
#  define rsx_backend_pump    rsx_metal_backend_pump_messages
#  define RSX_BACKEND_NAME    "Metal"
#elif defined(PS3RECOMP_RSX_VULKAN)
extern "C" int  rsx_vulkan_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_vulkan_backend_present(void);
extern "C" int  rsx_vulkan_backend_pump_messages(void);
#  define rsx_backend_init    rsx_vulkan_backend_init
#  define rsx_backend_present rsx_vulkan_backend_present
#  define rsx_backend_pump    rsx_vulkan_backend_pump_messages
#  define RSX_BACKEND_NAME    "Vulkan"
#else
extern "C" int  rsx_null_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_null_backend_present(void);
extern "C" int  rsx_null_backend_pump_messages(void);
#  define rsx_backend_init    rsx_null_backend_init
#  define rsx_backend_present rsx_null_backend_present
#  define rsx_backend_pump    rsx_null_backend_pump_messages
#  define RSX_BACKEND_NAME    "null (headless software)"
#endif

/* ---------------------------------------------------------------------------
 * Configuration
 * -----------------------------------------------------------------------*/
/* The flat VM must span every region the PS3 memory map uses, not just the
 * game image: sys_ppu_thread_create puts thread stacks at 0xD0000000, so a
 * smaller arena makes every spawned thread's stack access out of bounds. */
#define VM_SIZE       0x100010000ull   /* the full 32-bit guest space + a 64K guard */
#define STACK_TOP     0x0FF00000u      /* main-thread stack, below the 0x10000000 segment */
#define STACK_SIZE    0x00100000u      /* what the main thread is told it has */
#define WINDOW_WIDTH  1280
#define WINDOW_HEIGHT 720

/* ---------------------------------------------------------------------------
 * Frame clock
 * -----------------------------------------------------------------------*/
/* On real hardware the RSX raises a vblank interrupt about 60 times a second
 * and that is what drives the game's frame loop. With no RSX it is synthesized
 * here: a host thread calls cellGcmTickVBlank/TickFlip, which invoke the
 * handlers the guest registered, and drains the GCM FIFO. Without this the
 * title initialises, registers its handlers and then waits forever.
 *
 * The ticks are driven off real elapsed time rather than off how long present()
 * took. A hidden or occluded window makes present block hard, and pacing the
 * ticks behind it paces the whole game behind it. */
static volatile LONG g_frames_presented = 0;

/* Frames handed to the backend at a guest FLIP boundary -- one per frame the
 * guest actually finished. The presents made before the guest's first flip, so
 * a fresh window is not left blank through a long boot, carry no guest frame
 * and are deliberately not counted. */
extern "C" unsigned ppu_boot_frames_presented(void)
{
    return (unsigned)g_frames_presented;
}

/* PORT_MAX_FPS=<n> (default 60, 0 = no limit): guest frames are presented at most n times a
 * second, as the console's 60 Hz display did. Without it the menus ran at 100-170 FPS (the
 * display's refresh rate): their logic counts frames, so they scrolled several entries per
 * press and scripted input (PAD_FILE) landed at random. The wait is before the present, on the
 * frame clock: the guest's next flip waits behind it, which is what paces the title.
 * Above 60 (the launcher's 144 and "unlimited", 2026-12-11) the limit applies to the race only:
 * PORT_MENU_FPS (default 60, 0 = no limit) holds everything else -- menus, the pause menu, the
 * race presentation -- because a menu repeats a held direction every ~5 frames (at 240 FPS a
 * tap moved several entries and START at the title was missed). "In the race" = the title's race
 * clock (T_RACE_CLOCK, a float of seconds) moved during the last 0.25 s: it is 0 in the menus
 * and stands still while the race is paused. */
static int race_clock_running(void)
{
    static uint32_t last_bits;
    static LARGE_INTEGER freq, moved;
    if (!vm_base) return 0;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    uint32_t v; memcpy(&v, vm_base + T_RACE_CLOCK, 4);
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (v != last_bits) { last_bits = v; if (v) moved = t; }
    return moved.QuadPart && (double)(t.QuadPart - moved.QuadPart) < 0.25 * (double)freq.QuadPart;
}

static void frame_limit(void)
{
    static double period = -1.0, menu_period = 0.0;
    static LARGE_INTEGER freq, last;
    if (period < 0.0) {
        const char* e = getenv("PORT_MAX_FPS");
        const int n = e ? atoi(e) : 60;
        period = n > 0 ? 1.0 / n : 0.0;
        e = getenv("PORT_MENU_FPS");
        int m = e ? atoi(e) : 60;
        if (m < 0) m = 0;
        menu_period = m > 0 ? 1.0 / m : 0.0;
        /* Outside the race never faster than in it: PORT_MAX_FPS=30 holds the menus at 30 too. */
        if (period > 0.0 && (menu_period <= 0.0 || menu_period < period)) menu_period = period;
        QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last);
        fprintf(stderr, "[port] PORT_MAX_FPS=%d, outside the race %d (PORT_MENU_FPS)%c", n,
                menu_period > 0.0 ? (int)(1.0 / menu_period + 0.5) : 0, 10);
    }
    const double limit = (period == menu_period || race_clock_running()) ? period : menu_period;
    if (limit <= 0.0) { QueryPerformanceCounter(&last); return; }
    for (;;) {
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        const double left = limit - (double)(t.QuadPart - last.QuadPart) / (double)freq.QuadPart;
        if (left <= 0.0) break;
        if (left > 0.002) Sleep((DWORD)(left * 1000.0) - 1); else SwitchToThread();
    }
    QueryPerformanceCounter(&last);
}

/* GCM_SEMA_ACQUIRE=0 (the launcher's 144 / unlimited, 2026-12-11) turns the title's own 30 FPS limiter off. The
 * title's movie player is paced by the same acquire: without it the Evolution logo movie ran at 2-3 pictures a second
 * (2026-12-13, user: "la vidéo d'intro est très lente"). So since then the limiter is off in the race only (race
 * clock moving, as PORT_MENU_FPS above) and on everywhere else: movies, menus, pause, race presentation. The
 * toolkit reads the variable at every acquire (patch #157); it is switched here with _putenv_s.
 * PORT_SEMA_RACE_ONLY=0: off everywhere as before. */
static void sema_race_only(void)
{
    static int mode = -1, cur = -1, n = 0;
    if (mode < 0) {
        const char* e = getenv("GCM_SEMA_ACQUIRE");
        const char* r = getenv("PORT_SEMA_RACE_ONLY");
        mode = (e && atoi(e) == 0 && !(r && r[0] == '0')) ? 1 : 0;
        if (mode) fprintf(stderr, "[port] GCM_SEMA_ACQUIRE=0 in the race only (PORT_SEMA_RACE_ONLY)%c", 10);
    }
    if (!mode) return;
    const int want = race_clock_running() ? 0 : 1;
    if (want == cur) return;
    cur = want;
    _putenv_s("GCM_SEMA_ACQUIRE", want ? "1" : "0");
    if (n < 20) { n++; fprintf(stderr, "[port] the title's 30 FPS limiter %s (frame %ld)%c", want ? "on" : "off (race)",
                               (long)g_frames_presented, 10); }
}

static void present_guest_frame(void)
{
    sema_race_only();
    frame_limit();
    rsx_backend_present();
    /* This thread increments and guest threads read, so interlocked rather
     * than a volatile ++, which on arm64 is neither atomic nor a fence. */
    InterlockedIncrement(&g_frames_presented);
}

/* The pause between two passes of the frame clock. It was a fixed Sleep(4): commands the
 * guest had just queued waited up to 4-5 ms for the next drain, and so did every RSX label
 * (render-pass fence) and the flip the title's main thread polls for -- several times a frame
 * in MotorStorm Apocalypse's race. Now the pause ends as soon as the FIFO has work
 * (put != get in the control register), and lasts 4 ms at most as before.
 * PORT_FIFO_WAIT=0: the fixed Sleep(4); 1 (default): poll put every 1 ms sleep;
 * 2: poll while yielding (no sleep: lowest latency, one busy host thread);
 * 3 (2026-12-07, toolkit patch #129): as 1, and a flip request ends the pause at once (the
 *    toolkit's flip event): the finished frame is handed to the render thread when the title
 *    asks for the flip, not at the end of a 4 ms sleep (5120x1440 quality max: the render loop
 *    bounds the frame, the handoff started 4-4.5 ms after the request).
 * A drain that could not advance (walker parked on a semaphore, flip pending) must not turn
 * this into a spin: after a pass that left get where it was, the pause is a plain sleep. */
extern "C" uint32_t cellGcm_control_guest_addr(void);
extern "C" int      cellGcm_sema_wait_state(void);   /* toolkit patch #44 */
extern "C" void*    cellGcm_flip_wake_event(void);   /* toolkit patch #129 */
static unsigned s_fifo_last_flip = 0;                /* flip requests the frame clock has presented */
static inline uint32_t fifo_ctl(uint32_t off)
{
    extern uint8_t* vm_base;
    uint32_t v; memcpy(&v, vm_base + cellGcm_control_guest_addr() + off, 4);
    return __builtin_bswap32(v);
}
static void fifo_wait(void)
{
    static int mode = -1;
    static uint32_t last_get = 0xFFFFFFFFu, last_put = 0xFFFFFFFFu;
    if (mode < 0) { const char* e = getenv("PORT_FIFO_WAIT"); mode = e ? atoi(e) : 1;
                    fprintf(stderr, "[port] PORT_FIFO_WAIT=%d%c", mode, 10); }
    extern uint8_t* vm_base;
    /* The walker is parked on a SEMAPHORE_ACQUIRE (GCM_SEMA_ACQUIRE=1). In a race that is the
     * title's own frame pacing: it queues ACQUIRE(label 72 == 1) in front of every flip and its
     * vblank handler writes the 1 two vblanks after the previous flip. The flip must follow the
     * label closely, so look every millisecond instead of sleeping the whole pause. */
    if (vm_base && cellGcm_sema_wait_state() == 1) {
        for (int i = 0; i < 4 && cellGcm_sema_wait_state() == 1; i++) Sleep(1);
        return;
    }
    /* mode 3: a flip the frame clock has not presented yet = present it now */
    static HANDLE flip_ev = NULL;
    if (mode >= 3) {
        if (!flip_ev) flip_ev = (HANDLE)cellGcm_flip_wake_event();
        if (cellGcm_flip_request_count() != s_fifo_last_flip) return;
    }
    if (mode <= 0 || !vm_base) { Sleep(4); return; }
    const uint32_t get = fifo_ctl(4), put = fifo_ctl(0);
    /* same get and put as before the last pass: it made no progress, nothing new was queued */
    const int stuck = (get != put && get == last_get && put == last_put);
    last_get = get; last_put = put;
    if (get != put && !stuck) return;            /* work queued: drain now */
    if (stuck) { if (mode >= 3 && flip_ev) WaitForSingleObject(flip_ev, 1); else Sleep(1); return; }
    LARGE_INTEGER f, t0, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    for (;;) {
        if (mode >= 3 && flip_ev) { if (WaitForSingleObject(flip_ev, 1) == WAIT_OBJECT_0) return; }
        else if (mode == 2) SwitchToThread(); else Sleep(1);
        if (fifo_ctl(0) != fifo_ctl(4)) return;
        QueryPerformanceCounter(&t);
        if ((t.QuadPart - t0.QuadPart) * 1000 >= f.QuadPart * 4) return;
    }
}

#ifdef _WIN32
/* PORT_PIN=<n> (experiment, default 0): give the critical threads a physical core of their own
 * through Windows CPU sets. 1 = the guest main thread owns core 0 (both logical processors),
 * every other thread of the process runs on the remaining cores; 2 = and the FIFO thread owns
 * core 1. With 5 SPU lanes, the render thread and Multistream busy, the main thread otherwise
 * shares its core with an SMT sibling much of the frame. */
static int port_pin_mode(void)
{
    static int m = -1;
    if (m < 0) { const char* e = getenv("PORT_PIN"); m = e ? atoi(e) : 0; }
    return m;
}
/* which: 0 = process default (every core from `first_free` up), 1 = this thread on core `core`. */
static void port_pin_apply(int which, unsigned core, unsigned first_free)
{
    ULONG len = 0;
    GetSystemCpuSetInformation(NULL, 0, &len, GetCurrentProcess(), 0);
    if (!len) return;
    std::vector<unsigned char> buf(len);
    if (!GetSystemCpuSetInformation((PSYSTEM_CPU_SET_INFORMATION)buf.data(), len, &len, GetCurrentProcess(), 0)) return;
    std::vector<unsigned char> cores;          /* distinct CoreIndex values, in order */
    std::vector<ULONG> ids;
    for (ULONG off = 0; off < len; ) {
        auto* i = (PSYSTEM_CPU_SET_INFORMATION)(buf.data() + off);
        if (i->Type == CpuSetInformation) {
            unsigned ci = 0;
            for (; ci < cores.size(); ci++) if (cores[ci] == i->CpuSet.CoreIndex) break;
            if (ci == cores.size()) cores.push_back(i->CpuSet.CoreIndex);
            if (which == 0 ? ci >= first_free : ci == core) ids.push_back(i->CpuSet.Id);
        }
        off += i->Size;
    }
    if (ids.empty() || cores.size() <= first_free) return;
    BOOL ok = which == 0 ? SetProcessDefaultCpuSets(GetCurrentProcess(), ids.data(), (ULONG)ids.size())
                         : SetThreadSelectedCpuSets(GetCurrentThread(), ids.data(), (ULONG)ids.size());
    fprintf(stderr, "[port] PORT_PIN: %s -> %u logical processors (%s)\n",
            which == 0 ? "process default" : core == 0 ? "main thread, core 0" : "FIFO thread, core 1",
            (unsigned)ids.size(), ok ? "ok" : "FAILED");
}
#endif

/* The vblank clock, on a thread of its own (PORT_VBLANK_THREAD, default 1; 0 = the 16 ms ticks
 * of the frame clock below, as before 2026-11-23).
 * This title paces itself on vblanks: its handler counts them and lets the RSX flip two vblanks
 * after the previous flip (30 FPS), so the game runs exactly as fast as this clock says. The
 * frame clock's ticks were 16 ms apart on GetTickCount64 (62.5 Hz: 4 % fast) and came late and
 * in bursts whenever a FIFO pass was long. Here: 59.94 Hz (PORT_VBLANK_HZ) on the performance
 * counter, one tick per period; a tick this thread missed by more than a period is dropped, not
 * made up in a burst. */
/* The title's simulation clock in real time (PORT_SIM_RT=1; default 0 = the game as shipped).
 * As shipped every frame advances the simulation by a fixed 1/30 s and the RSX flips every second
 * vblank: above 30 FPS the title holds itself back, under 30 FPS the game slows down. The clock
 * source the title constructs (func_005EE2A4, at +0x40 of the object whose vtable is 0x01188348;
 * a static pointer to that object is at 0x014E3D10) has a real-time mode of its own: +0x1C = 1
 * makes each frame add the wall time since the previous one (times the slow-motion scale, +0x14),
 * and +0x18 is the flip interval in vblanks, which the present copies into the display object
 * every frame. The title's setup (func_002D6F30) writes flag 0 / interval 2 and may write them
 * again (race load, menus), so this runs on every vblank and puts real time and
 * PORT_SIM_INTERVAL (default 1: up to 60 FPS; 2: 30 FPS at most, real time under 30) back.
 * Two constants go with it, rewritten once after checking the shipped value:
 *  - the frame dt clamp of func_001DA398, 0.04 s (float 0x001DA384, double 0x001DA388): with it a
 *    frame longer than 40 ms slows the game; raised to PORT_SIM_DT_MAX_MS (default 66.7 = 1/15 s);
 *  - func_00EC8A98 snaps a dt of 0.031..0.035 s to exactly 1/30 (low bound: double 0x00EC8A80),
 *    a 5 % error per frame around 30 FPS for a real-time clock: bound raised to 1e30 (never).
 * Layout and addresses: notes of millennium-h4x0r's port ("Simulation pacing"), checked against
 * our EBOOT; live experiment: scripts/sim_clock.py. docs/hle.md "Frame pacing".
 * The 1.06 EBOOT moved all of it (port/title_addrs.h T_SIM_*): until 2026-12-06 this used the disc's
 * addresses there and did nothing (no "sim clock" line in the log), the launcher's 60 FPS option and
 * the LAN races' real-time clock included. In 1.06 the owner comes from the setup's entry hook. */
void port_pad_glyphs_tick(void);  /* pad_glyphs.cpp: button names in the title's sentences */
void port_net_tick(void);      /* net_hooks.cpp: LAN mode state kept on every vblank */

static volatile uint32_t g_sim_owner;   /* the clock's owner, as the title's clock setup last saw it */
#ifdef PORT_V106
/* func_002B5EB8(owner): the title's clock setup (disc func_002D6F30; port/func_hooks_106.txt). The
 * function runs as shipped; the next vblank puts real time back (port_sim_clock_tick). */
int port_hook_002B5EB8(ppu_context* c)
{
    g_sim_owner = (uint32_t)c->gpr[3];
    return 0;
}
#endif

static void port_sim_clock_tick(void)
{
    port_net_tick();
    port_pad_glyphs_tick();
    static int rt = -1, interval = 1, fixes = 0, consts = 0, consts_waits = 0;
    static double dt_max_ms = 66.7;
    if (rt < 0) {
        const char* e = getenv("PORT_SIM_RT");
        rt = (e && e[0] == '1') ? 1 : 0;
        e = getenv("PORT_SIM_INTERVAL");
        interval = e ? atoi(e) : 1;
        if (interval < 1 || interval > 4) interval = 1;
        /* Interval 1 (the launcher's "up to 60 frames"): the shipped 40 ms clamp. A hitch then slows the
         * game for that frame instead of stepping the physics 66.7 ms at once (the user crashed on a
         * straight during hitches, 2026-12-06). Interval 2 (LAN races): 66.7, the game stays on real
         * time under 25 FPS, which keeps the players' clocks together. */
        if (interval == 1) dt_max_ms = 40.0;
        e = getenv("PORT_SIM_DT_MAX_MS");
        if (e) { const double v = atof(e); if (v >= 20.0 && v <= 200.0) dt_max_ms = v; }
        if (rt) fprintf(stderr, "[port] PORT_SIM_RT=1: real-time simulation clock, flip interval %d, dt clamp %.1f ms%c",
                        interval, dt_max_ms, 10);
    }
    extern uint8_t* vm_base;
    if (!rt || !vm_base) return;
    auto rd32 = [](uint32_t ea) { uint32_t v; memcpy(&v, vm_base + ea, 4); return __builtin_bswap32(v); };
    auto wr32 = [](uint32_t ea, uint32_t v) { v = __builtin_bswap32(v); memcpy(vm_base + ea, &v, 4); };
    if (!consts && rd32(T_SIM_DT_CLAMP) == 0x3D23D70Au) {       /* the image is loaded */
        consts = 1;
        const float fc = (float)(dt_max_ms / 1000.0);
        const double dc = (double)fc, never = 1e30;
        uint32_t fw; uint64_t dw, nw;
        memcpy(&fw, &fc, 4); memcpy(&dw, &dc, 8); memcpy(&nw, &never, 8);
        if (rd32(T_SIM_DT_CLAMP + 4u) == 0x3FA47AE1u && rd32(T_SIM_DT_CLAMP + 8u) == 0x40000000u) {
            wr32(T_SIM_DT_CLAMP, fw);
            wr32(T_SIM_DT_CLAMP + 4u, (uint32_t)(dw >> 32)); wr32(T_SIM_DT_CLAMP + 8u, (uint32_t)dw);
            fprintf(stderr, "[port] sim clock: frame dt clamp 40 -> %.1f ms%c", dt_max_ms, 10);
        } else fprintf(stderr, "[port] sim clock: dt clamp constants not as expected, left alone%c", 10);
        static const uint32_t snaps[2] = { T_SIM_SNAP_1, T_SIM_SNAP_2 };
        for (uint32_t s : snaps) {
            if (!s) continue;
            if (rd32(s) == 0x3F9FBE76u && rd32(s + 4u) == 0xC8B43958u) {
                wr32(s, (uint32_t)(nw >> 32)); wr32(s + 4u, (uint32_t)nw);
                fprintf(stderr, "[port] sim clock: 1/30 s snap of the frame dt turned off (0x%08X)%c", s, 10);
            } else fprintf(stderr, "[port] sim clock: snap constant 0x%08X not as expected, left alone%c", s, 10);
        }
    } else if (!consts && consts_waits++ == 600)                 /* 10 s of vblanks: say it once */
        fprintf(stderr, "[port] sim clock: dt clamp constant not found at 0x%08X (wrong EBOOT?)%c", T_SIM_DT_CLAMP, 10);
    uint32_t owner = g_sim_owner;
    if (!owner && T_SIM_OWNER_PTR) owner = rd32(T_SIM_OWNER_PTR);
    if (owner < 0x10000000u || owner >= 0x40000000u || (owner & 3u)) return;
    if (rd32(owner) != T_SIM_OWNER_VTABLE) return;
    const uint32_t clk = owner + 0x40u, hz = rd32(clk + 0x10u);
    if (hz != 60u && hz != 50u && hz != 30u) return;            /* not constructed yet */
    const uint32_t flag = rd32(clk + 0x1Cu), iv = rd32(clk + 0x18u);
    if (flag == 1u && iv <= (uint32_t)interval) return;
    if (flag != 1u) wr32(clk + 0x1Cu, 1u);
    if (iv > (uint32_t)interval) wr32(clk + 0x18u, (uint32_t)interval);
    if (fixes++ < 16)
        fprintf(stderr, "[port] sim clock 0x%08X made real-time (flag %u -> 1, interval %u -> %u, %u Hz)%c",
                clk, flag, iv, iv > (uint32_t)interval ? (uint32_t)interval : iv, hz, 10);
}

static int vblank_thread_on(void)
{
    static int v = -1;
    if (v < 0) { const char* e = getenv("PORT_VBLANK_THREAD"); v = !(e && e[0] == '0'); }
    return v;
}
static DWORD WINAPI vblank_clock(LPVOID)
{
    const char* e = getenv("PORT_VBLANK_HZ");
    double hz = e ? atof(e) : 59.94;
    if (!(hz >= 1.0 && hz <= 1000.0)) hz = 59.94;
    LARGE_INTEGER f, t;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t);
    const double period = (double)f.QuadPart / hz;            /* counter units per vblank */
    double next = (double)t.QuadPart + period;
    /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION (Windows 10 1803+): ~0.5 ms without spinning. */
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, 0x00000002, TIMER_ALL_ACCESS);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    fprintf(stderr, "[port] vblank clock: %.3f Hz, %s timer%c", hz, timer ? "high-resolution" : "Sleep", 10);
    for (;;) {
        for (;;) {
            QueryPerformanceCounter(&t);
            const double left = (next - (double)t.QuadPart) / (double)f.QuadPart;   /* seconds */
            if (left <= 0.0) break;
            if (timer) {
                LARGE_INTEGER due; due.QuadPart = -(LONGLONG)(left * 1e7);           /* 100 ns units */
                if (due.QuadPart < 0 && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE))
                    WaitForSingleObject(timer, 100);
            } else if (left > 0.002) Sleep((DWORD)(left * 1000.0) - 1);
            else SwitchToThread();
        }
        cellGcmTickVBlank();
        port_sim_clock_tick();
        next += period;
        QueryPerformanceCounter(&t);
        if ((double)t.QuadPart - next > period) next = (double)t.QuadPart + period;
    }
    return 0;
}

#ifdef _WIN32
/* ---------------------------------------------------------------------------
 * The game window: a window, or borderless full screen (PORT_WINDOW at launch; the PC GRAPHICS screen of
 * the game's Options menu switches it while the game runs: port/game_options.cpp)
 * -----------------------------------------------------------------------*/
static HWND s_backdrop;                         /* full screen on a monitor of another shape: black bands */
static volatile LONG s_window_request = -1;     /* asked from a guest thread: 0 window, 1 full screen */

/* Called from any thread; the window thread (frame_clock's loop) applies it. */
void port_request_window(int fullscreen) { InterlockedExchange(&s_window_request, fullscreen ? 1 : 0); }

/* PORT_SHARPEN as RCAS stops below the strongest (toolkit patch #111): the words of the game's PC GRAPHICS
 * screen (port/game_options.cpp) or a number; "auto" and unknown words = nullptr (the backend's default). */
const char* port_sharpen_stops(const char* v)
{
    if (!v || !*v || !_stricmp(v, "auto")) return nullptr;
    if (!_stricmp(v, "off")) return "99";
    if (!_stricmp(v, "low")) return "1";
    if (!_stricmp(v, "medium")) return "0.5";
    if (!_stricmp(v, "high")) return "0.2";
    return (v[0] >= '0' && v[0] <= '9') || v[0] == '.' ? v : nullptr;
}

/* The size of the picture: the swap chain's. */
static void picture_size(int* w, int* h)
{
    *w = WINDOW_WIDTH; *h = WINDOW_HEIGHT;
    if (const char* ro = getenv("RSX_OUT"); ro && (sscanf(ro, "%dx%d", w, h) != 2 || *w <= 0 || *h <= 0)) {
        *w = WINDOW_WIDTH; *h = WINDOW_HEIGHT;
    }
}

/* Borderless full screen: the picture keeps the shape of the swap chain (16:9), centred, as large as the
 * monitor allows, on a black window that covers the rest (a 32:9 or 21:9 monitor: black bands left and
 * right). stretch: the whole monitor, distorted when the monitor is not 16:9 (what "fullscreen" did before
 * 2026-11-25). The shape is the swap chain's, not the window's: a picture larger than the work area had its
 * window shrunk, and a window manager may have resized it (a 5120x1440 picture came out 16:9, squeezed, on
 * 2026-12-01). */
static void window_full_screen(HWND hwnd, bool stretch)
{
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoA(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    const LONG mw = mi.rcMonitor.right - mi.rcMonitor.left, mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    int cw = 0, ch = 0;
    picture_size(&cw, &ch);
    LONG pw_ = mw, ph_ = mh;
    if (!stretch) {
        if ((long long)mw * ch > (long long)mh * cw) pw_ = (LONG)((long long)mh * cw / ch);
        else ph_ = (LONG)((long long)mw * ch / cw);
    }
    if (s_backdrop) { SetWindowLongPtrA(hwnd, GWLP_HWNDPARENT, 0); DestroyWindow(s_backdrop); s_backdrop = NULL; }
    if (pw_ != mw || ph_ != mh) {
        static bool registered;
        if (!registered) {
            WNDCLASSA wc = {};
            wc.lpfnWndProc = DefWindowProcA;
            wc.hInstance = GetModuleHandleA(NULL);
            wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
            wc.lpszClassName = "port_backdrop";
            RegisterClassA(&wc);
            registered = true;
        }
        /* Served by the backend's message loop (same thread, PeekMessage on every window). */
        s_backdrop = CreateWindowExA(WS_EX_NOACTIVATE, "port_backdrop", "", WS_POPUP | WS_VISIBLE,
                                     mi.rcMonitor.left, mi.rcMonitor.top, mw, mh, NULL, NULL, GetModuleHandleA(NULL), NULL);
        /* Owned windows stay above their owner: the game can never slip behind its bands. */
        if (s_backdrop) SetWindowLongPtrA(hwnd, GWLP_HWNDPARENT, (LONG_PTR)s_backdrop);
    }
    SetWindowLongPtrA(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left + (mw - pw_) / 2, mi.rcMonitor.top + (mh - ph_) / 2,
                 pw_, ph_, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    fprintf(stderr, "[port] window: borderless full screen, picture %ldx%ld on a %ldx%ld monitor%s\n",
            pw_, ph_, mw, mh, s_backdrop ? " (black bands)" : "");
}

/* A window the size of the picture. On a monitor too small for it (a Full HD picture, the player's default,
 * on a Full HD screen: the title bar and the taskbar take their share) the window is made as large as the
 * work area allows, in the picture's shape, and centred: DXGI shrinks the picture into it. A window that
 * fits is left where it is, unless it comes back from full screen (then centred). Sets the client size to
 * hold (*keep_cw, *keep_ch). */
static void window_framed(HWND hwnd, bool from_full, LONG* keep_cw, LONG* keep_ch)
{
    if (from_full) {
        if (s_backdrop) { SetWindowLongPtrA(hwnd, GWLP_HWNDPARENT, 0); DestroyWindow(s_backdrop); s_backdrop = NULL; }
        SetWindowLongPtrA(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    MONITORINFO mi = { sizeof mi };
    RECT cr = { 0, 0, 0, 0 }, fr = { 0, 0, 0, 0 };
    int pw_ = 0, ph_ = 0;
    picture_size(&pw_, &ph_);
    if (pw_ < 320 || ph_ < 180 || !GetMonitorInfoA(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi) ||
        !GetClientRect(hwnd, &cr) || !AdjustWindowRect(&fr, WS_OVERLAPPEDWINDOW, FALSE))
        return;
    const LONG aw = mi.rcWork.right - mi.rcWork.left, ah = mi.rcWork.bottom - mi.rcWork.top;
    const LONG fw = fr.right - fr.left, fh = fr.bottom - fr.top;   /* the frame */
    LONG cw = pw_, ch = ph_;
    const bool too_big = cw + fw > aw || ch + fh > ah;
    if (too_big) {
        cw = aw - fw; ch = ah - fh;
        if ((long long)cw * ph_ > (long long)ch * pw_) cw = (LONG)((long long)ch * pw_ / ph_);
        else ch = (LONG)((long long)cw * ph_ / pw_);
    }
    if (cw < 320 || ch < 180) return;
    *keep_cw = cw; *keep_ch = ch;
    if (too_big || from_full)
        SetWindowPos(hwnd, NULL, mi.rcWork.left + (aw - cw - fw) / 2, mi.rcWork.top + (ah - ch - fh) / 2,
                     cw + fw, ch + fh, SWP_NOZORDER | (from_full ? SWP_SHOWWINDOW : 0));
    if (too_big || from_full || cr.right != cw || cr.bottom != ch)
        fprintf(stderr, "[port] window: a %dx%d picture on a %ldx%ld work area, client was %ldx%ld, wanted %ldx%ld%s\n",
                pw_, ph_, aw, ah, cr.right, cr.bottom, cw, ch, from_full ? " (back from full screen)" : "");
    if (from_full) SetForegroundWindow(hwnd);
}
#endif

static DWORD WINAPI frame_clock(LPVOID)
{
#ifdef _WIN32
    if (port_pin_mode() >= 2) port_pin_apply(1, 1, 2);
#endif
    const char* title = getenv("PS3_TITLE");
    if (!title || !*title) title = "ps3recomp";

#ifdef _WIN32
    /* Every shader the game is known to use is compiled before its first frame, behind a screen
     * (the title's PIC1.PNG, a bar, a count): toolkit patch #87, RSX_PREWARM=0 = off. The list is
     * <shader cache>\variants.bin (what earlier sessions compiled; RSX_PREWARM_LIST = another file).
     * What the list misses is compiled by worker threads while the game runs (patch #86,
     * RSX_PSO_ASYNC=0 = on the render thread as before): an object appears a moment late instead of
     * the picture stopping. */
    if (!getenv("RSX_PREWARM")) _putenv_s("RSX_PREWARM", "1");
    /* The list of every shader program of the game, read from its .rpk packs at the first launch
     * (port/rpk_shaders.cpp, <shader cache>\game_shaders.bin; PORT_GAME_SHADERS=0 = not built). */
    g_rsx_prewarm_prepare = port_game_shaders_prepare;
    /* One text per fragment program (toolkit patch #88): texture gamma and sRGB output are per-draw flags
     * instead of compiled variants, so that the programs read from the game's own .rpk files are the
     * ones the race asks for. The title binds its shadow map on unit 13 with one comparison: the
     * launch also compiles that form of every program that samples unit 13. */
    if (!getenv("RSX_FP_DYN")) _putenv_s("RSX_FP_DYN", "1");
    if (!getenv("RSX_PREWARM_SHADOW")) _putenv_s("RSX_PREWARM_SHADOW", "13:01060100");
    if (!getenv("RSX_PSO_ASYNC")) _putenv_s("RSX_PSO_ASYNC", "4");
    if (!getenv("RSX_PREWARM_LABELS"))                 /* the screen's texts in the title's language */
        if (const char* lb = port_prewarm_labels()) _putenv_s("RSX_PREWARM_LABELS", lb);
    /* Fragment programs that need their own treatment under a resolution scale, named by CODE hash
     * (toolkit patch #115; an address is accepted too): the 1.06 build loads the same program at
     * addresses that depend on the load order. Sun shadows 0x411344FB (0x002A4441 / 0x004916C1),
     * 0x1CE73384 (0x002A3D41), 0x40BB949E (0x00491001; any WPOS program that samples a shadow map is
     * host anyway, #114). Particle upsample 0xF7EF99AF (0x003A8C41) and its 1.06 recompile 0x24836345
     * (0x00588041): without it the half-size particle buffer (smoke, flares, splashes, grass) came out
     * in vertical slices at 5120x1440, 2026-12-06. Logged with RSX_FP_CODE_LOG=1. */
    if (!getenv("RSX_WPOS_HOST")) _putenv_s("RSX_WPOS_HOST", "411344FB,1CE73384,40BB949E");
    if (!getenv("RSX_FP_GUEST_GRID")) _putenv_s("RSX_FP_GUEST_GRID", "F7EF99AF,24836345");
    /* The glow blur (7 taps spaced for the guest's texels on the 160x90 glow buffers, toolkit #119): its
     * copies came apart under the scale, flares and their reflections streaked into separate vertical
     * bars at 5120x1440 (user, alcatraz, 2026-12-06). */
    if (!getenv("RSX_FP_GUEST_BOX")) _putenv_s("RSX_FP_GUEST_BOX", "77BF9F0B,00586881");
    /* The broken parts of the damaged towers (toolkit #125): drawn before the facade, 0 to 3 depth units
     * in front of it at a distance, and covered by it wherever the two tie, so their holes came and went
     * while the camera moved (user, Therapie, 5120x1440, 2026-12-06). Their colour-pass program (code
     * 3AB63105, alpha-tested) gets 4 units of bias toward the camera. Only the colour pass: under depth
     * LEQUAL a bias toward the camera only lets more pixels pass, a later pass of the same mesh with an
     * unbiased program can not lose any. RSX_FP_ZBIAS=0 turns it off. */
    if (!getenv("RSX_FP_ZBIAS")) _putenv_s("RSX_FP_ZBIAS", "3AB63105:-4");
    /* PORT_RES=<W>x<H>: the size the picture is RENDERED at (true Full HD and above, toolkit patch
     * #63; docs/lanceur.md). The title composes its frame in 1280x1080 targets whatever the display
     * mode (720 rows shown: the display copy squeezes them), so the backend is asked for a swap
     * chain of W x H (RSX_OUT) and for offscreen targets W/1280 by H/1080 times their size
     * (RSX_RT_SCALE): 1920x1080 = x1.5 by x1, 2560x1440 = x2 by x1.33, 3840x2160 = x3 by x2. The
     * picture is 16:9: the largest 16:9 size inside what is asked. Unset or 1280x720 = as before. */
    /* Picture options (docs/ecran-large.md "Options d'image"; toolkit patches #98, #99):
     *   PORT_ANISO=<2..16>   anisotropic filtering of the mipmapped textures (RSX_ANISO);
     *   PORT_AA=fxaa|smaa|fsr anti-aliasing of the scene, not of the interface (RSX_AA; smaa = SMAA 1x,
     *                        toolkit patch #149, RSX_SMAA=low|medium|high|ultra its preset; fsr = AMD FSR
     *                        temporal, patch #155);
     *   PORT_SSAA=<0.5..3>   supersampling: the scene is computed that many times larger on each axis
     *                        than PORT_RES and reduced with a filter (the interface is not concerned);
     *                        under 1 it is a render scale: the scene is computed smaller and enlarged
     *                        again by FSR 1.0 (toolkit patch #111), set on by itself;
     *   PORT_UPSCALE=fsr     FSR 1.0 EASU for every enlargement of the scene (RSX_UPSCALE), also the
     *                        title's own dynamic resolution;
     *   PORT_SHARPEN=<stops> FSR 1.0 RCAS sharpening (RSX_SHARPEN; 0 = strongest, 1 = half, 2 = a
     *                        quarter; with FSR the default is 0.25), or the words of the game's PC
     *                        GRAPHICS screen: auto (that default), off, low, medium, high. */
    if (const char* e = getenv("PORT_UPSCALE"); e && *e && !getenv("RSX_UPSCALE")) _putenv_s("RSX_UPSCALE", e);
    if (const char* s = port_sharpen_stops(getenv("PORT_SHARPEN")); s && !getenv("RSX_SHARPEN")) {
        char v[32];
        snprintf(v, sizeof v, "%s", s);     /* s may point into the environment block _putenv_s rewrites */
        _putenv_s("RSX_SHARPEN", v);
    }
    if (const char* e = getenv("PORT_ANISO"); e && *e && !getenv("RSX_ANISO")) _putenv_s("RSX_ANISO", e);
    if (const char* e = getenv("PORT_AA"); e && *e && !getenv("RSX_AA")) _putenv_s("RSX_AA", e);
    /* PORT_AA=fsr: FSR temporal anti-aliasing (toolkit patch #155; also chosen live from PC GRAPHICS). The
     * vehicles (stencil 0 in the scene) move with the camera more than with the world: no motion for them, as
     * for the frame generation. Needs amd_fidelityfx_loader_dx12.dll and amd_fidelityfx_upscaler_dx12.dll in
     * recomp\ or beside the exe, else the copy stays as without anti-aliasing. The title's particle buffer
     * (smoke, dust, flames, embers: 640x540 at 0x03330000 in 1.06, laid over the scene with premultiplied
     * alpha) gives FSR its reactive mask, without which the history erases embers and flames. */
    if (!getenv("RSX_TAA_STENCIL")) _putenv_s("RSX_TAA_STENCIL", "ff:0");
    if (!getenv("RSX_TAA_REACTIVE")) _putenv_s("RSX_TAA_REACTIVE", "03330000");
    /* and its velocity buffer (0x01C90000: 0.2 x the motion in clip units, y up, the vehicles' own included;
     * toolkit #154) gives the vehicles their motion relative to the camera instead of none */
    if (!getenv("RSX_TAA_VEL")) _putenv_s("RSX_TAA_VEL", "01C90000:-2.5,2.5");
    /* PORT_MOTION_BLUR=off|0: no motion blur (toolkit patch #154 restored the title's own; on by default, as on
     * the console). Also changed while the game runs, from the PC GRAPHICS screen (game_options.cpp). */
    if (const char* e = getenv("PORT_MOTION_BLUR"); e && (!strcmp(e, "0") || !_stricmp(e, "off")) && !getenv("RSX_MOTION_BLUR"))
        _putenv_s("RSX_MOTION_BLUR", "0");
    /* PORT_HDR=on|<nits>: a real HDR picture (toolkit patch #166) on a screen that Windows shows in HDR; else
     * nothing changes. The title computes more light than its 8-bit scene can hold: these buffers of the 1.06 build
     * (scene, blurred scene, finished picture, its half-size copy) keep it. <nits> = the brightness of the title's
     * white and of the interface (on = 200); what is brighter goes up to what the screen announces (RSX_HDR_PEAK). */
    if (const char* e = getenv("PORT_HDR"); e && *e && strcmp(e, "0") && _stricmp(e, "off") && !getenv("RSX_HDR")) {
        const int nits = atoi(e);
        _putenv_s("RSX_HDR", "1");
        if (nits >= 80 && nits <= 1000 && !getenv("RSX_HDR_PAPER")) {
            char v[16];
            snprintf(v, sizeof v, "%d", nits);
            _putenv_s("RSX_HDR_PAPER", v);
        }
    }
    if (!getenv("RSX_HDR_RTS")) _putenv_s("RSX_HDR_RTS", "011F0000,01740000,02C80000,031D0000");
    /* PORT_FRAMEGEN=on|1: AMD FSR frame generation (toolkit patch #127): one frame made between two of the
     * title's, from depth and camera motion; the vehicles (stencil 0 in the scene) get no motion. Read at the
     * start only (the swap chain is AMD's). Needs amd_fidelityfx_loader_dx12.dll and
     * amd_fidelityfx_framegeneration_dx12.dll in recomp\ or beside the exe, else it stays off.
     * PORT_FRAMEGEN=xess: Intel's XeSS Frame Generation instead, from the same inputs (toolkit patch #167): any
     * card with Shader Model 6.4 (GeForce GTX 10, Radeon RX 5000 and later). Needs libxess_fg.dll and libxell.dll
     * in the same places. */
    if (const char* e = getenv("PORT_FRAMEGEN"); e && (!strcmp(e, "1") || !_stricmp(e, "on") || !_stricmp(e, "fsr") || !_stricmp(e, "xess")) && !getenv("RSX_FRAMEGEN")) {
        _putenv_s("RSX_FRAMEGEN", !_stricmp(e, "xess") ? "xess" : "1");
        if (!getenv("RSX_FRAMEGEN_STENCIL")) _putenv_s("RSX_FRAMEGEN_STENCIL", "ff:0");
    }
    /* The finer sun-shadow atlas (toolkit patch #128: x2 at 1080p, x4 at 5120x1440, ~1 FPS) belongs to
     * "Everything at maximum" (PORT_QUALITY=max, user's choice 2026-12-07); otherwise the title's own atlas. */
    if (!getenv("RSX_SHADOW_SCALE")) {
        const char* q = getenv("PORT_QUALITY");
        if (!(q && !strcmp(q, "max"))) _putenv_s("RSX_SHADOW_SCALE", "1");
    }
    /* Grass tufts, smoke, dust and splashes at the full resolution (toolkit patch #151: the title draws them
     * into a half-size buffer, the console too) also belong to "Everything at maximum" (user, 2026-12-11:
     * "parfait les herbes comme ça"). RSX_HALF_FULL=0 turns it off. */
    if (!getenv("RSX_HALF_FULL")) {
        const char* q = getenv("PORT_QUALITY");
        if (q && !strcmp(q, "max")) _putenv_s("RSX_HALF_FULL", "1");
    }
    /* PORT_FPS_COUNTER=tl|tr: the frames per second on the picture, top left / top right (the
     * launcher's Display page; toolkit patch #104, RSX_FPS_OVERLAY). Unset = none. */
    if (const char* e = getenv("PORT_FPS_COUNTER"); e && *e && !getenv("RSX_FPS_OVERLAY")) _putenv_s("RSX_FPS_OVERLAY", e);
    double ssaa = 1.0;
    if (const char* e = getenv("PORT_SSAA"); e && *e) {
        ssaa = atof(e);
        if (!(ssaa >= 0.5 && ssaa <= 3.0)) {
            fprintf(stderr, "[port] PORT_SSAA=%s ignored (expected 0.5 to 3)\n", e);
            ssaa = 1.0;
        }
        if (ssaa < 0.999 && !getenv("RSX_UPSCALE")) _putenv_s("RSX_UPSCALE", "fsr");
    }
    const char* pr = getenv("PORT_RES");
    if (!(pr && *pr) && ssaa != 1.0) pr = "1280x720";
    if (pr && *pr) {
        int w = 0, h = 0;
        if (sscanf(pr, "%dx%d", &w, &h) == 2 && w >= 640 && h >= 360 && w <= 15360 && h <= 8640) {
            /* Wider than 16:9 (21:9, 32:9; 1.06 build): the whole size is kept. The 3D scene fills it with
             * the same vertical field and more on the sides (PORT_ASPECT, port\aspect.cpp), the HUD, the
             * menus and the movies stay 16:9 in the middle (toolkit patch #97). docs\ecran-large.md.
             * Narrower (16:10, 4:3): the largest 16:9 size inside, as before. */
#ifdef PORT_V106
            const bool wide = w * 9 > h * 16 + h / 8;
#else
            const bool wide = false;
#endif
            if (wide) {
                char ar[32];
                snprintf(ar, sizeof ar, "%d:%d", w & ~1, h & ~1);
                if (!getenv("PORT_ASPECT")) _putenv_s("PORT_ASPECT", ar);
            } else if (w * 9 > h * 16) w = h * 16 / 9; else h = w * 9 / 16;
            w &= ~1; h &= ~1;
            char buf[64];
            if (!getenv("RSX_OUT")) { snprintf(buf, sizeof buf, "%dx%d", w, h); _putenv_s("RSX_OUT", buf); }
            if (!getenv("RSX_RT_SCALE")) {
                double sx = w / 1280.0, sy = h / 1080.0;
                if (ssaa < 1.0) {               /* render scale: of the picture's own size, not under 0.5 */
                    sx *= ssaa; sy *= ssaa;
                    if (sx < 0.5) sx = 0.5;
                    if (sy < 0.5) sy = 0.5;
                } else {
                    if (sx < 1.0) sx = 1.0;
                    if (sy < 1.0) sy = 1.0;
                    sx *= ssaa; sy *= ssaa;     /* supersampling: larger targets, same swap chain */
                }
                if (sx > 8.0) sx = 8.0;         /* the backend's limit */
                if (sy > 8.0) sy = 8.0;
                snprintf(buf, sizeof buf, "%.9gx%.9g", sx, sy);
                _putenv_s("RSX_RT_SCALE", buf);
            }
            /* RSX_WPOS_HOST (programs that turn WPOS into a per-pixel pattern: the sun shadows' 2x2
             * rotation of their PCF taps; "[RS] fp=... reads WPOS" in the log lists the candidates) and
             * RSX_FP_GUEST_GRID (programs written for the guest's pixel grid: the particle upsample)
             * are set above, by code hash, whatever the resolution. */
            fprintf(stderr, "[port] PORT_RES=%s: swap chain %s, offscreen targets x%s (render scale x%.3g%s)\n", pr,
                    getenv("RSX_OUT"), getenv("RSX_RT_SCALE"), ssaa,
                    ssaa < 1.0 ? ", AMD FSR 1.0" : ssaa > 1.0 ? ", supersampling" : "");
        } else fprintf(stderr, "[port] PORT_RES=%s ignored (expected <width>x<height>)\n", pr);
    }
#endif
    int rsx_ok = (rsx_backend_init(WINDOW_WIDTH, WINDOW_HEIGHT, title) == 0);
    fprintf(stderr, "[rsx] %s backend init %s\n", RSX_BACKEND_NAME,
            rsx_ok ? "OK -- window open" : "FAILED");
#ifdef _WIN32
    /* PORT_WINDOW=<w>x<h> (client size) or PORT_WINDOW=fullscreen (borderless, the whole monitor):
     * the size of the WINDOW only. The swap chain keeps its size (1280x720, or PORT_RES above)
     * and DXGI stretches it to the window (the backend has no WM_SIZE / ResizeBuffers): a bigger
     * picture, not a sharper one. The sharper one is PORT_RES; without PORT_WINDOW the window
     * opens at the size of the swap chain. */
    struct Ctx { HWND hwnd; } found = { NULL };
    /* The client size the window is meant to have, held for the first seconds of the main loop: a
     * window manager (PersistentWindows, FancyZones on the user's PC) puts a new window back to the
     * size it remembers, a 1920x1080 picture then sits in a 1280x720 window. Its position is left
     * to it. */
    LONG keep_cw = 0, keep_ch = 0;
    if (rsx_ok)
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            DWORD pid = 0; char cls[64] = "";
            GetWindowThreadProcessId(h, &pid);
            if (pid == GetCurrentProcessId() && GetClassNameA(h, cls, sizeof cls) && !strcmp(cls, "ps3recomp_d3d12")) {
                ((Ctx*)p)->hwnd = h; return FALSE;
            }
            return TRUE;
        }, (LPARAM)&found);
    /* The exe's icon (resource 1, port\app.rc, made from the player's PS3_GAME\ICON0.PNG by
     * scripts\make_game_icon.ps1; absent from the repository) on the window and the taskbar: the
     * backend's window class has none. An exe built without app.rc keeps Windows' default. */
    if (found.hwnd) {
        const HINSTANCE self = GetModuleHandleA(NULL);
        HICON icon_big = (HICON)LoadImageA(self, MAKEINTRESOURCEA(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                           GetSystemMetrics(SM_CYICON), 0);
        HICON icon_small = (HICON)LoadImageA(self, MAKEINTRESOURCEA(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), 0);
        if (icon_big) SendMessageA(found.hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon_big);
        if (icon_small) SendMessageA(found.hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon_small);
    }
    /* PORT_WINDOW=window (what the game's PC GRAPHICS screen writes) = unset. */
    bool full_now = false;                      /* borderless full screen at this moment */
    if (const char* pw = getenv("PORT_WINDOW"); rsx_ok && pw && *pw && _stricmp(pw, "window")) {
        int w = 0, h = 0;
        const bool stretch = !_stricmp(pw, "stretch");
        if (found.hwnd && (stretch || !_stricmp(pw, "fullscreen"))) {
            window_full_screen(found.hwnd, stretch);
            full_now = true;
        } else if (found.hwnd && sscanf(pw, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 180) {
            RECT wr = { 0, 0, w, h };
            AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
            const BOOL ok = SetWindowPos(found.hwnd, NULL, 0, 0, wr.right - wr.left, wr.bottom - wr.top, SWP_NOMOVE | SWP_NOZORDER);
            RECT cr = { 0, 0, 0, 0 };
            GetClientRect(found.hwnd, &cr);
            fprintf(stderr, "[port] window: %dx%d asked (the picture is the swap chain's, stretched): "
                            "SetWindowPos %d (error %lu), client now %ldx%ld, hwnd %p\n",
                    w, h, (int)ok, ok ? 0ul : GetLastError(), cr.right, cr.bottom, (void*)found.hwnd);
            keep_cw = w; keep_ch = h;
        }
    } else if (found.hwnd) {
        /* No PORT_WINDOW: a window the size of the picture (or the largest the work area allows). */
        window_framed(found.hwnd, false, &keep_cw, &keep_ch);
    }
    int       keep_left = 3;                    /* how many times the size is put back */
    ULONGLONG keep_until = GetTickCount64() + 15000, keep_last = 0;
#endif

    unsigned& last_flip = s_fifo_last_flip;     /* fifo_wait (mode 3) compares it with the request count */
    ULONGLONG next_tick = GetTickCount64();

    for (;;) {
        fifo_wait();
        ULONGLONG now = GetTickCount64();
#ifdef _WIN32
        /* Window or full screen, asked by the game's PC GRAPHICS screen (port/game_options.cpp). */
        if (const LONG want = InterlockedExchange(&s_window_request, -1); want >= 0 && found.hwnd && (want == 1) != full_now) {
            keep_left = 0;                      /* no more putting a launch size back */
            if (want == 1) window_full_screen(found.hwnd, false);
            else window_framed(found.hwnd, true, &keep_cw, &keep_ch);
            full_now = want == 1;
        }
        if (keep_cw && keep_left > 0 && now < keep_until && now - keep_last >= 250) {
            keep_last = now;
            RECT cr = { 0, 0, 0, 0 }, wr = { 0, 0, 0, 0 };
            /* Not while the user holds the mouse button (dragging a border) nor on a minimized window. */
            if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000) && !IsIconic(found.hwnd) && GetClientRect(found.hwnd, &cr) &&
                GetWindowRect(found.hwnd, &wr) && (cr.right != keep_cw || cr.bottom != keep_ch)) {
                SetWindowPos(found.hwnd, NULL, 0, 0, (wr.right - wr.left) - cr.right + keep_cw,
                             (wr.bottom - wr.top) - cr.bottom + keep_ch, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                keep_left--;
                fprintf(stderr, "[port] window: client found at %ldx%ld, put back to %ldx%ld\n", cr.right, cr.bottom, keep_cw, keep_ch);
            }
        }
#endif

        int fired = 0;
        while ((long long)(now - next_tick) >= 0 && fired < 240) {
            if (!vblank_thread_on()) { cellGcmTickVBlank(); port_sim_clock_tick(); }
            cellGcmTickFlip();
            /* Present a pending flip BEFORE draining any further. The flip
             * fires at a get==put frame boundary on the guest thread, so the
             * batch held right now is exactly the completed frame; presenting
             * after the drain races the guest's next-frame writes and shows a
             * mixed one. */
            if (rsx_ok && cellGcm_take_flip_pending()) {
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
            }
            /* Drain the FIFO every tick. This is what writes the RSX sync-fence
             * labels the game's per-frame logic blocks on, so it has to keep
             * advancing at 60 Hz even while present() throttles. */
            if (rsx_ok) cellGcm_rsx_process_fifo();
            next_tick += 16;             /* ~60 Hz */
            fired++;
        }
        if (fired >= 240) next_tick = now;   /* fell too far behind -- resync */

        /* Drain at the outer cadence too, not only on the 16 ms tick: titles
         * fence every render pass on a label the drain writes, and one wave of
         * those at 16 ms apiece paces the guest into single-figure frame rates.
         * The real RSX writes them in microseconds. */
        if (rsx_ok) {
            if (cellGcm_take_flip_pending()) {
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
            }
            cellGcm_rsx_process_fifo();

            if (rsx_backend_pump() != 0) {
                rsx_ok = 0;              /* window closed */
                /* ...so quit, as the console's Quit Game does, instead of
                 * leaving the game running with no window. */
                ps3_host_quit("window closed");
                continue;
            }
            /* Present on a guest flip. A present on a fixed clock can catch the
             * drain mid-frame and flash a partial one. Before the first flip
             * present freely, so the window is not blank during boot. */
            unsigned fc = cellGcm_flip_request_count();
            if (fc != last_flip) {
                present_guest_frame();
                last_flip = fc;
            } else if (fc == 0) {
                rsx_backend_present();
            }
        }
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * VFS root
 * -----------------------------------------------------------------------*/
/* Derive the directory holding PS3_GAME from the EBOOT path
 * <root>/PS3_GAME/USRDIR/EBOOT.elf -> <root>. $PS3_VFS_ROOT overrides. */
static char s_vfs_root[1024];

static void derive_vfs_root(const char* eboot)
{
    const char* env = getenv("PS3_VFS_ROOT");
    if (env && *env) { ppu_vfs_root = env; return; }

    strncpy(s_vfs_root, eboot, sizeof s_vfs_root - 1);
    for (char* p = s_vfs_root; *p; p++) if (*p == '\\') *p = '/';
    /* strip EBOOT.elf, USRDIR and PS3_GAME */
    for (int i = 0; i < 3; i++) { char* s = strrchr(s_vfs_root, '/'); if (s) *s = 0; }
    if (!s_vfs_root[0]) strcpy(s_vfs_root, ".");
    ppu_vfs_root = s_vfs_root;
}

/* ---------------------------------------------------------------------------
 * Guest VM
 * -----------------------------------------------------------------------*/
#ifdef _WIN32
/* Demand-paging for the flat VM: reserve the whole 4 GB guest space, which
 * costs no commit, and commit each 64 KB page on first access. Every 32-bit
 * guest offset is then valid, so a garbage guest pointer reads zero instead of
 * killing the process. Faults outside the arena fall through untouched. */
static LONG WINAPI vm_commit_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        ULONG_PTR fault = ep->ExceptionRecord->ExceptionInformation[1];
        uintptr_t base  = (uintptr_t)vm_base;
        if (vm_base && fault >= base && fault < base + VM_SIZE) {
            void* page = (void*)(fault & ~(uintptr_t)0xFFFF);
            if (VirtualAlloc(page, 0x10000, MEM_COMMIT, PAGE_READWRITE))
                return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static bool alloc_guest_vm(void)
{
#ifdef _WIN32
    AddVectoredExceptionHandler(1, vm_commit_veh);
    vm_base = (uint8_t*)VirtualAlloc(NULL, VM_SIZE, MEM_RESERVE, PAGE_READWRITE);
    ppu_vm_size = 0;              /* the whole space is backed; no OOB guard needed */
#else
    /* No vectored exception handlers off Windows, so the arena is mapped up
     * front and lazily backed by the OS: only pages the title touches cost
     * anything. It spans the whole 32-bit space plus the guard, as on Windows.
     * It used to stop below 0xE0000000, but the raw SPU windows (local store
     * and problem-state registers, runtime/spu/spu_raw.c) live from there up.
     * Every load and store a title made into one was reported as an
     * out-of-bounds access and dropped, so a raw SPU was never loaded or
     * started, and sys_raw_spu_create, which clears the registers through
     * vm_base directly, wrote past the end of the mapping. With the whole
     * space backed, ppu_vm_size 0 also gives the loader's bounds check the
     * one-compare fast path Windows already has.
     *
     * mmap, not calloc: vm_commit() hands vm_base + addr to mprotect, which
     * takes page-aligned addresses only. glibc serves an allocation this big
     * from its own mmap chunk and returns a pointer 16 bytes past the page
     * start, so every commit failed with EINVAL and sys_memory_allocate
     * answered ENOMEM to every call. mmap's base is page-aligned and zeroed. */
    void* p = mmap(NULL, VM_SIZE, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    vm_base = (p == MAP_FAILED) ? nullptr : (uint8_t*)p;
    ppu_vm_size = 0;              /* the whole space is backed; no OOB guard needed */
#endif
    return vm_base != nullptr;
}

/* ---------------------------------------------------------------------------
 * Main
 * -----------------------------------------------------------------------*/
static void harness_guest_caller(uint32_t opd, uint64_t a0, uint64_t a1,
                                 uint64_t a2, uint64_t a3, uint64_t a4,
                                 uint64_t a5, uint64_t a6, uint64_t a7)
{
    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);
}

/* ---------------------------------------------------------------------------
 * Running the guest
 * -----------------------------------------------------------------------*/
#if defined(__APPLE__)
/* AppKit only runs on the process's main thread. The Metal backend creates
 * its window and pumps its events with dispatch_sync onto the main queue
 * when it is called from any other thread, as it is from the frame clock.
 * With the guest on the main thread nothing ever serviced that queue: the
 * frame clock blocked in its first rsx_backend_init, no vblank or flip was
 * ever delivered and the FIFO never drained. A title that waits for a flip
 * hangs there. So the guest runs on a thread of its own, with the same
 * 256 MB host stack every guest thread gets (sys_ppu_thread.c), and the
 * main thread turns the run loop until ppu_run returns. Headless runs never
 * touch the main queue, which is why CI does not see the difference. */
struct guest_run { uint32_t entry, stack_top; int rc; volatile int done; };

static void* guest_thread(void* arg)
{
    guest_run* g = (guest_run*)arg;
    g->rc = ppu_run(g->entry, g->stack_top);
    __atomic_store_n(&g->done, 1, __ATOMIC_RELEASE);
    CFRunLoopStop(CFRunLoopGetMain());
    return nullptr;
}

static int run_guest(uint32_t entry, uint32_t stack_top)
{
    static guest_run g;
    g.entry = entry; g.stack_top = stack_top; g.rc = 0; g.done = 0;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256u * 1024u * 1024u);
    pthread_t th;
    int err = pthread_create(&th, &attr, guest_thread, &g);
    pthread_attr_destroy(&attr);
    if (err != 0) {
        fprintf(stderr, "[boot] could not start the guest thread (%d)\n", err);
        return -1;
    }
    /* Short slices: CFRunLoopStop only ends a run that is already going. */
    while (!__atomic_load_n(&g.done, __ATOMIC_ACQUIRE))
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
    pthread_join(th, nullptr);
    return g.rc;
}
#else
static int run_guest(uint32_t entry, uint32_t stack_top) { return ppu_run(entry, stack_top); }
#endif

const char* port_portable_elf(void);    /* portable.cpp: the exe at the root of the game folder */

#ifdef _WIN32
#include "wheel.h"
extern "C" void cellPad_host_list(void);   /* toolkit patch #158 */
extern "C" void port_wheel_list(void);      /* wheel_sdl.cpp */
extern "C" int port_wheel_watch(void);
#endif

int main(int argc, char** argv)
{
#ifdef _WIN32
    /* The launcher's controller list: the pads plugged in, as the game would read them, then exit (nothing of
     * the game is started; portable.cpp leaves a run with an argument alone). Lines "pad<TAB>x|s<TAB>slot<TAB>name",
     * then the steering wheels (wheel_sdl.cpp). --wheel-watch: what they say, live, for the launcher's wheel page. */
    if (argc >= 2 && strcmp(argv[1], "--list-pads") == 0) {
        wheel_sdl_setup();                 /* PORT_WHEEL: the wheel taken by the game is no pad */
        cellPad_host_list();
        port_wheel_list();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "--wheel-watch") == 0) return port_wheel_watch();
#endif
    const char* elf_path = argc >= 2 ? argv[1] : port_portable_elf();
    if (!elf_path) {
        printf("usage: %s <PPU ELF>   (or no argument, the exe at the root of the game folder)\n", argv[0]);
        return 2;
    }

#ifdef _WIN32
#pragma comment(lib, "winmm.lib")
    /* 1 ms timer resolution. The default granularity is about 15.6 ms, which
     * inflates every shorter wait the title makes and throttles the whole
     * thing. POSIX timers are already fine-grained. */
    timeBeginPeriod(1);
    if (port_pin_mode() >= 1) {
        port_pin_apply(0, 0, port_pin_mode() >= 2 ? 2u : 1u);
        port_pin_apply(1, 0, port_pin_mode() >= 2 ? 2u : 1u);
    }
    /* No sleep and no display power-off while the game runs (a pad does not count as
     * user activity for Windows, and a scripted measurement run has no input at all).
     * Ends with the process. PORT_KEEP_AWAKE=0 = leave the power plan alone. */
    { const char* e = getenv("PORT_KEEP_AWAKE");
      if (!(e && e[0] == '0'))
          SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED); }
    setvbuf(stdout, NULL, _IONBF, 0);   /* unbuffered: do not lose prints on a kill */
#endif

    printf("=== ps3recomp game runner ===\n");

    { extern void port_crash_dump_init(void); port_crash_dump_init(); }   /* PORT_CRASH_DUMP, crash_dump.cpp */

    if (!alloc_guest_vm()) {
        fprintf(stderr, "ERROR: could not allocate the guest address space\n");
        return 1;
    }

    uint32_t entry = ppu_load_elf(elf_path);
    if (!entry) {
        fprintf(stderr, "ERROR: could not load %s\n", elf_path);
        return 1;
    }

    derive_vfs_root(elf_path);
    printf("[boot] VFS root: %s\n", ppu_vfs_root);

    ppu_recomp_register();   /* lifted function table -> address map */
    ps3_load_prx_modules();  /* this game's lifted system PRX, if it has any */
    ppu_hle_init();          /* firmware import NID -> HLE handlers */
    ppu_sysprx_register();   /* boot-critical CRT */
    ppu_fs_register();       /* cellFs over the game directory */
    lv2_init_syscalls();     /* the lv2 syscall table */
    { extern void ps3_sampler_start(void); ps3_sampler_start(); }   /* PS3_SAMPLE=<ms> profiler */
    port_hwwatch_start();    /* PORT_HWWATCH=<ea,...>: hardware write watchpoints (port_hwwatch.cpp) */
    port_stall_watch_start();   /* PORT_STALL_WATCH=<ms>: what stops the frames (stall_watch.cpp) */
    /* PORT_PRIORITY=normal|above|high: the priority class of the process. The stall recorder caught what stops a race for a
     * second (2026-12-08): Windows Defender (MsMpEng.exe) took 9 processors and a browser 3 for a moment, the machine was
     * 98 % busy and the game, at the same priority as them, got 1.4 -- its main thread "ready", 1017 context switches in
     * 448 ms: every polling wait of the game hands its processor to the others. Above normal, the game's threads are
     * served before any normal-priority program. Unset = the class the process was started with. */
    if (const char* pr = getenv("PORT_PRIORITY"); pr && *pr) {
        const DWORD cls = !_stricmp(pr, "high") ? HIGH_PRIORITY_CLASS : !_stricmp(pr, "above") ? ABOVE_NORMAL_PRIORITY_CLASS
                        : !_stricmp(pr, "normal") ? NORMAL_PRIORITY_CLASS : 0;
        if (cls && SetPriorityClass(GetCurrentProcess(), cls)) fprintf(stderr, "[port] process priority: %s%c", pr, 10);
    }
    /* PORT_WATCH=<s>: every <s> seconds, which HLE each guest thread is inside and every guest
     * thread's lr (ppu_report_guest_lrs) -- names a hang that no blocking probe sees. */
    if (const char* w = getenv("PORT_WATCH"); w && atoi(w) > 0) {
        CreateThread(NULL, 0, [](LPVOID p) -> DWORD {
            for (unsigned n = 1;; n++) {
                Sleep((DWORD)(uintptr_t)p * 1000u);
                fprintf(stderr, "[WATCH] #%u last HLE=%s\n", n, g_last_hle_name ? g_last_hle_name : "");
                for (unsigned t = 0; t < 64u; t++)
                    if (g_hle_inflight[t]) fprintf(stderr, "[WATCH]   guest-tid %u in %s\n", t, g_hle_inflight[t]);
                ppu_report_guest_lrs();
                port_listdump();     /* PORT_LISTDUMP=<ea> */
                fflush(stderr);
            }
        }, (LPVOID)(uintptr_t)atoi(w), 0, NULL);
    }

    /* Install the guest-callback hook, then start the frame clock. It no-ops
     * until the title registers its vblank and flip handlers during init. */
    g_ps3_guest_caller = harness_guest_caller;
    CreateThread(NULL, 4u * 1024 * 1024, frame_clock, NULL, 0, NULL);
    if (vblank_thread_on()) CreateThread(NULL, 0, vblank_clock, NULL, 0, NULL);

    printf("\n[boot] dispatching entry OPD 0x%08X (stack top 0x%08X)\n\n",
           entry, STACK_TOP);

    /* A title that reads its own stack bounds (to find data its parent left
     * below the top, say) gets the stack it really runs on. */
    g_ppu_main_stack_addr = STACK_TOP - STACK_SIZE;
    g_ppu_main_stack_size = STACK_SIZE;

    int rc = run_guest(entry, STACK_TOP);
    printf("\n[boot] ppu_run returned %d (entry function unwound)\n", rc);

    /* A title that called sys_process_exit never reaches this line: that path
     * ends in the host exit(). Getting here means the entry function returned
     * instead, so hand back the status the guest published if it published
     * one. Returning a hardcoded 0 would report success for a run that never
     * got anywhere. */
    return g_sys_process_exit_called ? (int)g_sys_process_exit_code : 0;
}
