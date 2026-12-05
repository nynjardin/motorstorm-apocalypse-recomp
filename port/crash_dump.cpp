/* Diagnostic minidumps written by the process itself (2026-12-06, launch-crash hunt P2).
 *
 * Windows keeps no dump of this exe without admin rights (no LocalDumps key), and the launch
 * crash kills the process during the pipeline warm-up with heap corruption, an execute at 0x8,
 * an AV inside D3DSCache.dll or a fast-fail. PORT_CRASH_DUMP=<dir> turns this on:
 *  - a watchdog thread writes <dir>\hang_<pid>.dmp when the launch warm-up stays in its pipeline
 *    phase (g_rsx_prewarm_phase 3) longer than PORT_WARM_DUMP_S seconds (default 3; it takes
 *    0.17 s with a warm cache, the crashed runs sat there 20-45 s first);
 *  - a last vectored handler writes <dir>\crash_<pid>.dmp for heap corruption (c0000374), a
 *    host access violation outside the guest arena (the guest one is committed by
 *    vm_commit_veh first and never gets here), an illegal instruction, a stack overflow;
 *  - SIGABRT (abort, fast-fail code 7) writes <dir>\abort_<pid>.dmp.
 * The dump is written by the watchdog thread while the faulting thread waits (MiniDumpWriteDump
 * is not meant to run on the faulting thread), at most one dump of each kind per process.
 * Off by default: nothing is installed without the variable. */
#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" volatile LONG g_rsx_prewarm_phase;
extern "C" uint8_t* vm_base;

static char s_dir[MAX_PATH];
static HANDLE s_req, s_done;
static volatile LONG s_busy;
static EXCEPTION_POINTERS* s_ep;
static DWORD s_tid;
static const char* s_kind;
static volatile LONG s_wrote_hang, s_wrote_crash, s_wrote_abort;
static void (*s_prev_abort)(int);

static void cd_write(const char* kind, EXCEPTION_POINTERS* ep, DWORD tid)
{
    char path[MAX_PATH];
    _snprintf(path, sizeof path, "%s\\%s_%lu.dmp", s_dir, kind, (unsigned long)GetCurrentProcessId());
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { fprintf(stderr, "[crashdump] cannot create %s%c", path, 10); return; }
    MINIDUMP_EXCEPTION_INFORMATION mei; mei.ThreadId = tid; mei.ExceptionPointers = ep; mei.ClientPointers = FALSE;
    const MINIDUMP_TYPE t = (MINIDUMP_TYPE)(MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules | MiniDumpWithHandleData |
                                           MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithProcessThreadData |
                                           MiniDumpWithFullMemoryInfo);
    const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, t, ep ? &mei : NULL, NULL, NULL);
    CloseHandle(f);
    fprintf(stderr, "[crashdump] %s dump %s: %s (error %lu)%c", kind, ok ? "written" : "FAILED", path,
            ok ? 0ul : (unsigned long)GetLastError(), 10);
    fflush(stderr);
}

/* Ask the watchdog thread for a dump of this thread's exception and wait for it. */
static void cd_request(const char* kind, EXCEPTION_POINTERS* ep)
{
    if (InterlockedExchange(&s_busy, 1)) return;
    s_kind = kind; s_ep = ep; s_tid = GetCurrentThreadId();
    SetEvent(s_req);
    WaitForSingleObject(s_done, 60000);
}

static DWORD WINAPI cd_thread(void*)
{
    const char* e = getenv("PORT_WARM_DUMP_S");
    const double lim = e ? atof(e) : 3.0;
    ULONGLONG since = 0;
    for (;;) {
        if (WaitForSingleObject(s_req, 100) == WAIT_OBJECT_0) {
            cd_write(s_kind, s_ep, s_tid);
            SetEvent(s_done);
            continue;   /* s_busy stays set: one exception dump per process */
        }
        if (lim > 0 && !s_wrote_hang) {
            if (g_rsx_prewarm_phase == 3) {
                const ULONGLONG now = GetTickCount64();
                if (!since) since = now;
                else if ((double)(now - since) > lim * 1000.0) {
                    s_wrote_hang = 1;
                    fprintf(stderr, "[crashdump] pipeline warm-up still running after %.1f s%c", lim, 10);
                    cd_write("hang", NULL, 0);
                }
            } else since = 0;
        }
    }
}

static LONG WINAPI cd_veh(EXCEPTION_POINTERS* ep)
{
    const DWORD c = ep->ExceptionRecord->ExceptionCode;
    int want = c == 0xC0000374u || c == EXCEPTION_ILLEGAL_INSTRUCTION || c == EXCEPTION_STACK_OVERFLOW ||
               c == EXCEPTION_PRIV_INSTRUCTION;
    if (c == EXCEPTION_ACCESS_VIOLATION) {
        const ULONG_PTR a = ep->ExceptionRecord->ExceptionInformation[1];
        const uintptr_t b = (uintptr_t)vm_base;
        want = !(b && a >= b && a < b + 0x100000000ull);
    }
    if (want && !InterlockedExchange(&s_wrote_crash, 1)) {
        fprintf(stderr, "[crashdump] exception %08lX at %p (address %p) thread %lu%c", (unsigned long)c,
                ep->ExceptionRecord->ExceptionAddress,
                c == EXCEPTION_ACCESS_VIOLATION ? (void*)ep->ExceptionRecord->ExceptionInformation[1] : NULL,
                (unsigned long)GetCurrentThreadId(), 10);
        fflush(stderr);
        cd_request("crash", ep);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void cd_abort(int sig)
{
    if (!InterlockedExchange(&s_wrote_abort, 1)) {
        fprintf(stderr, "[crashdump] abort() on thread %lu%c", (unsigned long)GetCurrentThreadId(), 10);
        fflush(stderr);
        /* No exception record for abort: the dump carries every thread's stack. */
        cd_request("abort", NULL);
    }
    if (s_prev_abort && s_prev_abort != SIG_DFL && s_prev_abort != SIG_IGN) s_prev_abort(sig);
}

void port_crash_dump_init(void)
{
    const char* d = getenv("PORT_CRASH_DUMP");
    if (!d || !d[0] || (d[0] == '0' && !d[1])) return;
    strncpy(s_dir, d, sizeof s_dir - 1);
    CreateDirectoryA(s_dir, NULL);
    s_req = CreateEventA(NULL, FALSE, FALSE, NULL);
    s_done = CreateEventA(NULL, FALSE, FALSE, NULL);
    HANDLE th = CreateThread(NULL, 0, cd_thread, NULL, 0, NULL);
    if (!th) return;
    CloseHandle(th);
    AddVectoredExceptionHandler(0, cd_veh);
    void (*prev)(int) = signal(SIGABRT, cd_abort);
    s_prev_abort = prev == SIG_ERR ? NULL : prev;
    fprintf(stderr, "[crashdump] dumps to %s (warm-up hang after %s s)%c", s_dir,
            getenv("PORT_WARM_DUMP_S") ? getenv("PORT_WARM_DUMP_S") : "3", 10);
}
#else
void port_crash_dump_init(void) {}
#endif
