/* Minidumps written by the process itself (2026-12-06, launch-crash hunt P2, toolkit #113).
 *
 * Windows keeps no dump of this exe without admin rights (no LocalDumps key). PORT_CRASH_DUMP=<dir> turns this on
 * (port\run.bat and the player's folder, port\portable.cpp, set it by default):
 *  - <dir>\crash_<pid>.dmp for an exception nobody handles (the top-level filter: an exception a driver or the
 *    runtime catches itself never gets there; the guest arena's own faults are committed by vm_commit_veh first),
 *    and for heap corruption (c0000374, caught by a last vectored handler: it is never handled);
 *  - <dir>\abort_<pid>.dmp on abort() (fast-fail code 7);
 *  - <dir>\hang_<pid>.dmp when the launch warm-up stays in its pipeline phase (g_rsx_prewarm_phase 3) longer than
 *    PORT_WARM_DUMP_S seconds (default 0 = never: a cold shader cache legitimately takes minutes there).
 * A __fastfail (c0000409) bypasses every handler. The dump is written by a watchdog thread while the faulting thread
 * waits (MiniDumpWriteDump is not meant to run on the faulting thread), at most one dump of each kind per process.
 * On heap corruption the writer can stall on the heap lock the faulting thread holds: it waits 60 s at most, and
 * scripts/ext_dump.py takes one from outside meanwhile. A "[crashdump]" line in the log for each dump. */
#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" volatile LONG g_rsx_prewarm_phase;

static char s_dir[MAX_PATH];
static HANDLE s_req, s_done;
static volatile LONG s_busy;
static EXCEPTION_POINTERS* s_ep;
static DWORD s_tid;
static const char* s_kind;
static volatile LONG s_wrote_hang, s_wrote_crash, s_wrote_abort;
static void (*s_prev_abort)(int);
static LPTOP_LEVEL_EXCEPTION_FILTER s_prev_filter;

static void cd_write(const char* kind, EXCEPTION_POINTERS* ep, DWORD tid)
{
    char path[MAX_PATH];
    _snprintf(path, sizeof path, "%s\\%s_%lu.dmp", s_dir, kind, (unsigned long)GetCurrentProcessId());
    CreateDirectoryA(s_dir, NULL);
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { fprintf(stderr, "[crashdump] cannot create %s%c", path, 10); return; }
    MINIDUMP_EXCEPTION_INFORMATION mei; mei.ThreadId = tid; mei.ExceptionPointers = ep; mei.ClientPointers = FALSE;
    const MINIDUMP_TYPE t = (MINIDUMP_TYPE)(MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules | MiniDumpWithHandleData |
                                           MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithProcessThreadData |
                                           MiniDumpWithFullMemoryInfo);
    const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, t, ep ? &mei : NULL, NULL, NULL);
    const DWORD err = ok ? 0 : GetLastError();
    CloseHandle(f);
    fprintf(stderr, "[crashdump] %s dump %s: %s (error %lu)%c", kind, ok ? "written" : "FAILED", path, (unsigned long)err, 10);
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
    const double lim = e ? atof(e) : 0.0;
    ULONGLONG since = 0;
    for (;;) {
        if (WaitForSingleObject(s_req, lim > 0 && !s_wrote_hang ? 100 : INFINITE) == WAIT_OBJECT_0) {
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

static void cd_exception(const char* how, EXCEPTION_POINTERS* ep)
{
    if (InterlockedExchange(&s_wrote_crash, 1)) return;
    const EXCEPTION_RECORD* r = ep->ExceptionRecord;
    fprintf(stderr, "[crashdump] %s exception %08lX at %p (address %p) thread %lu%c", how, (unsigned long)r->ExceptionCode,
            r->ExceptionAddress, r->NumberParameters >= 2 ? (void*)r->ExceptionInformation[1] : NULL,
            (unsigned long)GetCurrentThreadId(), 10);
    fflush(stderr);
    cd_request("crash", ep);
}

static LONG WINAPI cd_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode == 0xC0000374u) cd_exception("heap corruption", ep);
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG WINAPI cd_unhandled(EXCEPTION_POINTERS* ep)
{
    cd_exception("unhandled", ep);
    return s_prev_filter ? s_prev_filter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

static void cd_abort(int sig)
{
    if (!InterlockedExchange(&s_wrote_abort, 1)) {
        fprintf(stderr, "[crashdump] abort() on thread %lu%c", (unsigned long)GetCurrentThreadId(), 10);
        fflush(stderr);
        cd_request("abort", NULL);   /* no exception record: the dump carries every thread's stack */
    }
    if (s_prev_abort && s_prev_abort != SIG_DFL && s_prev_abort != SIG_IGN) s_prev_abort(sig);
}

/* PORT_CRASH_TEST=<s>: a thread writes to address 0 after s seconds (checks the whole chain on a real crash). */
static DWORD WINAPI cd_test_thread(void* p)
{
    Sleep((DWORD)(uintptr_t)p);
    fprintf(stderr, "[crashdump] PORT_CRASH_TEST: crashing now%c", 10);
    fflush(stderr);
    *(volatile int*)(uintptr_t)0 = 1;
    return 0;
}

void port_crash_dump_init(void)
{
    if (const char* t = getenv("PORT_CRASH_TEST")) {
        HANDLE h = CreateThread(NULL, 0, cd_test_thread, (void*)(uintptr_t)(atof(t) * 1000.0), 0, NULL);
        if (h) CloseHandle(h);
    }
    const char* d = getenv("PORT_CRASH_DUMP");
    if (!d || !d[0] || (d[0] == '0' && !d[1])) return;
    strncpy(s_dir, d, sizeof s_dir - 1);
    s_req = CreateEventA(NULL, FALSE, FALSE, NULL);
    s_done = CreateEventA(NULL, FALSE, FALSE, NULL);
    HANDLE th = CreateThread(NULL, 0, cd_thread, NULL, 0, NULL);
    if (!th) return;
    CloseHandle(th);
    AddVectoredExceptionHandler(0, cd_veh);
    s_prev_filter = SetUnhandledExceptionFilter(cd_unhandled);   /* ps3_stdio's filter, installed later, chains to it */
    void (*prev)(int) = signal(SIGABRT, cd_abort);
    s_prev_abort = prev == SIG_ERR ? NULL : prev;
    const char* w = getenv("PORT_WARM_DUMP_S");
    fprintf(stderr, "[crashdump] dumps to %s (crash, abort%s%s%s)%c", s_dir, w && atof(w) > 0 ? ", warm-up hang after " : "",
            w && atof(w) > 0 ? w : "", w && atof(w) > 0 ? " s" : "", 10);
}
#else
void port_crash_dump_init(void) {}
#endif
