/* MotorStorm port -- stall recorder (PORT_STALL_WATCH=<ms>, 0 = off).
 *
 * A race sometimes stops for about a second and goes on (the player: "50+ FPS, then 1, then back"; seen twice in 26 minutes
 * of scripted driving on 2026-12-08: one frame of 1045 ms, render 11 ms, no shader, no file read). RSX_HITCH names what the
 * render side did in a long frame, which is nothing here, and the event is too rare for a frame trace or a profile. So the
 * record is made DURING the stall, by a thread that watches the guest's flip requests:
 *   - no new flip request for 150 ms: a first snapshot of every process and of this process's threads (CPU times);
 *   - still none after <ms>: a second snapshot, and the report "[stall] ..." in the log:
 *       who had the processors between the two (the whole machine, this process, the other processes that used some),
 *       this process's page faults and file reads,
 *       each thread of this process that has a name or used CPU: its share of a core, what the kernel says it is doing
 *       (running, waiting and why), and its call stack as RVAs inside the exe (scripts\stall_resolve.py names them with the
 *       linker map; a guest thread's stack is the chain of lifted functions, so it names the game code that waits),
 *       then the guest threads' lr and the HLE call each one is inside (the same lines as PORT_WATCH);
 *   - still none 500 ms later: the same once more (is it the same place?);
 *   - the next flip request: "[stall] frame after N ms".
 * Nothing is done while frames come (one counter read every 25 ms). A thread is suspended only for the time of its own stack
 * walk, during a stall, and nothing is printed or allocated while one is suspended. The first 8 stalls of a run get the full
 * report, the next ones the first line only. Loading screens have frames of 250-580 ms: 600 ms is the threshold of
 * port\run.bat. Not armed before the first flip request (the launch-time shader compile shows no frame for a minute). */
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" unsigned cellGcm_flip_request_count(void);
extern "C" void ppu_report_guest_lrs(void);
extern "C" const char* g_hle_inflight[];

namespace {
/* NtQuerySystemInformation(SystemProcessInformation): every process with its threads, in one call. */
struct SysThread {
    LARGE_INTEGER KernelTime, UserTime, CreateTime;
    ULONG WaitTime; PVOID StartAddress; HANDLE UniqueProcess, UniqueThread;
    LONG Priority, BasePriority; ULONG ContextSwitches, ThreadState, WaitReason;
};
struct UStr { USHORT Length, MaximumLength; PWSTR Buffer; };
struct SysProc {
    ULONG NextEntryOffset, NumberOfThreads; LARGE_INTEGER WorkingSetPrivateSize; ULONG HardFaultCount, NumberOfThreadsHighWatermark;
    ULONGLONG CycleTime; LARGE_INTEGER CreateTime, UserTime, KernelTime; UStr ImageName; LONG BasePriority;
    HANDLE UniqueProcessId, InheritedFromUniqueProcessId; ULONG HandleCount, SessionId; ULONG_PTR UniqueProcessKey;
    SIZE_T PeakVirtualSize, VirtualSize; ULONG PageFaultCount; SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage,
        QuotaPagedPoolUsage, QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivatePageCount;
    LARGE_INTEGER ReadOperationCount, WriteOperationCount, OtherOperationCount, ReadTransferCount, WriteTransferCount, OtherTransferCount;
    SysThread Threads[1];
};
static_assert(sizeof(SysThread) == 0x50, "SYSTEM_THREAD_INFORMATION (x64)");
static_assert(offsetof(SysProc, Threads) == 0x100, "SYSTEM_PROCESS_INFORMATION (x64)");

typedef LONG (WINAPI* NtQsiFn)(ULONG, PVOID, ULONG, PULONG);

constexpr int kMaxProc = 1024, kMaxThr = 512;
struct ProcRec { uint32_t pid; uint64_t cpu; char name[28]; };
struct ThrRec { uint32_t tid; uint64_t cpu; uint32_t state, reason, switches; };
struct Snap {
    double ms = 0;                 /* QueryPerformanceCounter, in ms */
    int nproc = 0, nthr = 0;
    uint32_t hard_faults = 0, page_faults = 0;
    uint64_t read_bytes = 0;
    ProcRec proc[kMaxProc];
    ThrRec thr[kMaxThr];
};
Snap g_snap[3];
uint8_t* g_buf = nullptr;
ULONG g_cap = 0;

double now_ms()
{
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}

bool take_snap(Snap& s)
{
    static NtQsiFn qsi = (NtQsiFn)(void*)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQuerySystemInformation");
    if (!qsi) return false;
    s.nproc = s.nthr = 0;
    for (int tries = 0; tries < 4; tries++) {
        if (!g_buf) { g_cap = 4u << 20; g_buf = (uint8_t*)std::malloc(g_cap); if (!g_buf) return false; }
        ULONG ret = 0;
        const LONG st = qsi(5 /* SystemProcessInformation */, g_buf, g_cap, &ret);
        if (st == 0) break;
        if ((ULONG)st != 0xC0000004u || tries == 3) return false;        /* STATUS_INFO_LENGTH_MISMATCH: a bigger buffer */
        std::free(g_buf); g_buf = nullptr;
        g_cap = ret + (1u << 20);
        g_buf = (uint8_t*)std::malloc(g_cap);
        if (!g_buf) return false;
    }
    s.ms = now_ms();
    const DWORD me = GetCurrentProcessId();
    for (const SysProc* p = (const SysProc*)g_buf;; p = (const SysProc*)((const uint8_t*)p + p->NextEntryOffset)) {
        const uint32_t pid = (uint32_t)(uintptr_t)p->UniqueProcessId;
        if (s.nproc < kMaxProc) {
            ProcRec& r = s.proc[s.nproc++];
            r.pid = pid;
            r.cpu = (uint64_t)p->KernelTime.QuadPart + (uint64_t)p->UserTime.QuadPart;
            r.name[0] = 0;
            if (p->ImageName.Buffer && p->ImageName.Length) {      /* the first 24 characters (a longer name would not fit: no name at all) */
                const int nch = p->ImageName.Length / 2 > 24 ? 24 : p->ImageName.Length / 2;
                const int w = WideCharToMultiByte(CP_ACP, 0, p->ImageName.Buffer, nch, r.name, sizeof r.name - 1, NULL, NULL);
                r.name[w > 0 ? w : 0] = 0;
            }
        }
        if (pid == me) {
            s.hard_faults = p->HardFaultCount; s.page_faults = p->PageFaultCount;
            s.read_bytes = (uint64_t)p->ReadTransferCount.QuadPart;
            for (ULONG i = 0; i < p->NumberOfThreads && s.nthr < kMaxThr; i++) {
                const SysThread& t = p->Threads[i];
                ThrRec& r = s.thr[s.nthr++];
                r.tid = (uint32_t)(uintptr_t)t.UniqueThread;
                r.cpu = (uint64_t)t.KernelTime.QuadPart + (uint64_t)t.UserTime.QuadPart;
                r.state = t.ThreadState; r.reason = t.WaitReason; r.switches = t.ContextSwitches;
            }
        }
        if (!p->NextEntryOffset) break;
    }
    return true;
}

const char* state_name(uint32_t state, uint32_t reason)
{
    static const char* const st[] = { "initialized", "ready", "RUNNING", "standby", "terminated", "waiting", "transition", "ready (deferred)" };
    static const char* const wr[] = {
        "executive", "free page", "PAGE IN", "pool allocation", "sleep", "suspended", "wait", "executive", "free page", "PAGE IN",
        "pool allocation", "sleep", "suspended", "wait", "event pair", "queue", "lpc receive", "lpc reply", "virtual memory",
        "page out", "rendezvous", "keyed event", "terminated", "process in swap", "cpu rate control", "callout stack", "kernel",
        "resource", "push lock", "mutex", "QUANTUM END", "dispatch int", "PREEMPTED", "yield", "fast mutex", "guarded mutex",
        "rundown", "alert by thread id", "deferred preempt" };
    static thread_local char buf[48];
    if (state != 5) return state < 8 ? st[state] : "?";
    std::snprintf(buf, sizeof buf, "waiting (%s)", reason < sizeof wr / sizeof wr[0] ? wr[reason] : "?");
    return buf;
}

/* The exe's image and its executable sections. */
uintptr_t g_base, g_end, g_clo, g_chi;
void image_range()
{
    g_base = (uintptr_t)GetModuleHandleA(NULL);
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(g_base + ((const IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    g_end = g_base + nt->OptionalHeader.SizeOfImage;
    const IMAGE_SECTION_HEADER* sh = IMAGE_FIRST_SECTION(nt);
    g_clo = g_end; g_chi = g_base;
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (!(sh[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        const uintptr_t lo = g_base + sh[i].VirtualAddress, hi = lo + sh[i].Misc.VirtualSize;
        if (lo < g_clo) g_clo = lo;
        if (hi > g_chi) g_chi = hi;
    }
}

constexpr int kFrames = 12;
/* The stack of a SUSPENDED thread: frame 0 = where it is, then the return addresses inside the exe (the frames of ntdll /
 * kernelbase / the graphics driver in between are walked, not kept). No allocation, no print: the thread may hold any lock. */
int walk(HANDLE h, uintptr_t* out)
{
    CONTEXT c; c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    if (!GetThreadContext(h, &c)) return 0;
    int n = 0;
    out[n++] = (uintptr_t)c.Rip;
    for (int depth = 0; depth < 96 && n < kFrames; depth++) {
        if (!c.Rip || !c.Rsp) break;
        DWORD64 img = 0;
        PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(c.Rip, &img, NULL);
        if (!fe) {                       /* leaf: the return address is at [rsp] */
            MEMORY_BASIC_INFORMATION mbi;
            if (!VirtualQuery((LPCVOID)c.Rsp, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) break;
            c.Rip = *(const DWORD64*)c.Rsp;
            c.Rsp += 8;
        } else {
            PVOID hd = NULL; DWORD64 est = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, img, c.Rip, fe, &c, &hd, &est, NULL);
        }
        if (c.Rip >= g_clo && c.Rip < g_chi) out[n++] = (uintptr_t)c.Rip;
    }
    return n;
}

void fmt_addr(char* dst, size_t cap, uintptr_t a)
{
    if (a >= g_base && a < g_end) { std::snprintf(dst, cap, "+%llX", (unsigned long long)(a - g_base)); return; }
    HMODULE m = NULL; char nm[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) && m) {
        GetModuleFileNameA(m, nm, sizeof nm);
        const char* b = std::strrchr(nm, 92);   /* backslash */
        std::snprintf(dst, cap, "%s+%llX", b ? b + 1 : nm, (unsigned long long)(a - (uintptr_t)m));
    } else std::snprintf(dst, cap, "?%llX", (unsigned long long)a);
}

const ThrRec* find_thr(const Snap& s, uint32_t tid)
{
    for (int i = 0; i < s.nthr; i++) if (s.thr[i].tid == tid) return &s.thr[i];
    return nullptr;
}
const ProcRec* find_proc(const Snap& s, uint32_t pid)
{
    for (int i = 0; i < s.nproc; i++) if (s.proc[i].pid == pid) return &s.proc[i];
    return nullptr;
}

/* The report of the interval a -> b (both taken during the stall). */
void report(const Snap& a, const Snap& b, double stalled_ms, unsigned flips, double since_start_s, bool full, const char* what)
{
    const double win = b.ms - a.ms;                 /* ms */
    if (win <= 0) return;
    const double unit = win * 10000.0;              /* 100 ns units of one processor over the interval */
    const DWORD me = GetCurrentProcessId();
    const unsigned ncpu = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    double busy = 0, mine = 0;
    struct Top { double cores; const char* name; } top[4] = {};
    for (int i = 0; i < b.nproc; i++) {
        const ProcRec& pb = b.proc[i];
        if (pb.pid == 0) continue;                  /* the idle process */
        const ProcRec* pa = find_proc(a, pb.pid);
        if (!pa || pb.cpu < pa->cpu) continue;
        const double cores = (double)(pb.cpu - pa->cpu) / unit;
        busy += cores;
        if (pb.pid == me) { mine = cores; continue; }
        for (int k = 0; k < 4; k++)
            if (cores > top[k].cores) { for (int j = 3; j > k; j--) top[j] = top[j - 1]; top[k] = { cores, pb.name }; break; }
    }
    char line[1024];
    int o = std::snprintf(line, sizeof line,
        "[stall] %s %.0f ms (flip %u, %.1f s after the first): over the last %.0f ms the machine was %.0f %% busy (%u processors), "
        "the game used %.1f, page faults +%u (from disk +%u), file reads +%llu KB",
        what, stalled_ms, flips, since_start_s, win, 100.0 * busy / (ncpu ? ncpu : 1), ncpu, mine,
        b.page_faults - a.page_faults, b.hard_faults - a.hard_faults, (unsigned long long)((b.read_bytes - a.read_bytes) >> 10));
    for (int k = 0; k < 4 && top[k].cores >= 0.05 && o < (int)sizeof line - 64; k++)
        o += std::snprintf(line + o, sizeof line - o, "%s %s %.2f", k ? "," : " | other processes:", top[k].name[0] ? top[k].name : "?", top[k].cores);
    std::fprintf(stderr, "%s\n", line);
    if (!full) { std::fflush(stderr); return; }

    /* This process's threads: the ones with a name, and the ones that used CPU. */
    const DWORD self = GetCurrentThreadId();
    int shown = 0;
    for (int i = 0; i < b.nthr && shown < 72; i++) {
        const ThrRec& tb = b.thr[i];
        if (tb.tid == self) continue;
        const ThrRec* ta = find_thr(a, tb.tid);
        const double share = ta && tb.cpu >= ta->cpu ? 100.0 * (double)(tb.cpu - ta->cpu) / unit : 0;
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, FALSE, tb.tid);
        if (!h) continue;
        char nm[96] = {0};
        PWSTR wn = NULL;
        if (SUCCEEDED(GetThreadDescription(h, &wn)) && wn) {
            WideCharToMultiByte(CP_UTF8, 0, wn, -1, nm, sizeof nm - 1, NULL, NULL);
            LocalFree(wn);
        }
        if (!nm[0] && share < 3.0) { CloseHandle(h); continue; }
        uintptr_t fr[kFrames]; int nf = 0;
        if (SuspendThread(h) != (DWORD)-1) { nf = walk(h, fr); ResumeThread(h); }
        CloseHandle(h);
        o = std::snprintf(line, sizeof line, "[stall]   %-22s tid %-6u cpu %3.0f %% switches +%-5u %-28s |", nm[0] ? nm : "(no name)", tb.tid, share,
                          ta ? tb.switches - ta->switches : 0, state_name(tb.state, tb.reason));
        for (int k = 0; k < nf && o < (int)sizeof line - 80; k++) {
            char ad[96]; fmt_addr(ad, sizeof ad, fr[k]);
            o += std::snprintf(line + o, sizeof line - o, " %s", ad);
        }
        std::fprintf(stderr, "%s\n", line);
        shown++;
    }
    for (unsigned t = 0; t < 64u; t++)
        if (g_hle_inflight[t]) std::fprintf(stderr, "[stall]   guest-tid %u is inside %s\n", t, g_hle_inflight[t]);
    ppu_report_guest_lrs();
    std::fflush(stderr);
}

DWORD WINAPI watch(LPVOID p)
{
    const double thr = (double)(uintptr_t)p;
    image_range();
    unsigned last = cellGcm_flip_request_count();
    double tlast = now_ms(), tfirst = 0;
    int stage = 0, stalls = 0;
    for (;;) {
        Sleep(25);
        const unsigned c = cellGcm_flip_request_count();
        const double now = now_ms();
        if (c != last) {
            if (stage >= 2) { std::fprintf(stderr, "[stall] frame after %.0f ms\n", now - tlast); std::fflush(stderr); }
            if (!tfirst) tfirst = now;
            stage = 0; last = c; tlast = now;
            continue;
        }
        if (!tfirst) continue;                       /* not armed before the first flip request */
        const double el = now - tlast;
        if (stage == 0 && el >= 150.0) { stage = take_snap(g_snap[0]) ? 1 : -1; continue; }
        if (stage == 1 && el >= thr) {
            stage = -1;
            if (take_snap(g_snap[1])) {
                stalls++;
                if (stalls <= 100) report(g_snap[0], g_snap[1], el, c, (now - tfirst) / 1000.0, stalls <= 8, "no frame for");
                stage = stalls <= 8 ? 2 : 4;
            }
            continue;
        }
        if (stage == 2 && el >= thr + 500.0) {
            if (take_snap(g_snap[2])) report(g_snap[1], g_snap[2], el, c, (now - tfirst) / 1000.0, true, "still no frame after");
            stage = 3;
        }
    }
    return 0;
}
}   // namespace

extern "C" void port_stall_watch_start(void)
{
    const char* e = std::getenv("PORT_STALL_WATCH");
    const int ms = e ? std::atoi(e) : 0;
    if (ms <= 0) return;
    std::fprintf(stderr, "[stall] recorder on: a report when no frame comes for %d ms (port\\stall_watch.cpp)\n", ms < 200 ? 200 : ms);
    HANDLE h = CreateThread(NULL, 0, watch, (LPVOID)(uintptr_t)(ms < 200 ? 200 : ms), 0, NULL);
    if (h) { SetThreadPriority(h, THREAD_PRIORITY_ABOVE_NORMAL); CloseHandle(h); }
}
