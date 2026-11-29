/* MotorStorm port -- diagnostic entry hooks (1.06 build only, PORT_DIAG_FENCE=1).
 *
 * The engine's "fence" (1.06 addresses): a Fence object holds an Event at +0xC (vtable 0x01098A08, locks at
 * +8 = guard A and +0xC = value B, B starts at 0 for an event created "initially set"). Wait = func_00639FDC,
 * Signal = func_0063A3C4, Event constructor = func_0063C3E4. Wait takes A and then B (spins until B == 0, then
 * B = 1) and keeps A while it waits; Signal takes A, sets B = 0. So a Wait that finds B == 1 blocks, and the
 * Signal that should release it can never take A: the 1.06 boot stalled like that (docs/PROGRESS.md "Port de
 * l'EBOOT 1.06"). These hooks count Waits and Signals per event and log a Wait that will block.
 * Return 0 always: the game's function runs. Redo scripts/func_hooks.py after a relift. */
#include "ppu_recomp.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <unordered_map>

#ifdef PORT_V106
namespace {
struct EvStat { uint32_t nw = 0, ns = 0, last_set_lr = 0, last_wait_lr = 0; int last_set_tid = 0, last_wait_tid = 0; };
std::mutex g_mu;
std::unordered_map<uint32_t, EvStat> g_ev;

bool diag_on()
{
    static int s = -1;
    if (s < 0) { const char* e = std::getenv("PORT_DIAG_FENCE"); s = (e && *e && *e != '0') ? 1 : 0; }
    return s == 1;
}
}   // namespace

int port_hook_00639FDC(ppu_context* c)
{
    if (!diag_on()) return 0;
    const uint32_t obj = (uint32_t)c->gpr[3], ev = vm_read32(obj + 0xC);
    std::lock_guard<std::mutex> g(g_mu);
    EvStat& s = g_ev[ev];
    s.nw++;
    s.last_wait_lr = (uint32_t)c->lr;
    s.last_wait_tid = (int)c->thread_id;
    const uint32_t B = vm_read32(ev + 0xC), A = vm_read32(ev + 8);
    static std::atomic<int> n{0};
    if (B != 0 && n.fetch_add(1) < 200)
        std::fprintf(stderr, "[fence] BLOCKING WAIT tid=%d this=0x%08X ev=0x%08X A=%u B=%u waits=%u sets=%u lr=0x%08X (last set tid=%d lr=0x%08X, previous wait tid=%d)\n",
                     (int)c->thread_id, obj, ev, A, B, s.nw, s.ns, (uint32_t)c->lr, s.last_set_tid, s.last_set_lr, s.last_wait_tid);
    return 0;
}

int port_hook_0063A3C4(ppu_context* c)
{
    if (!diag_on()) return 0;
    const uint32_t obj = (uint32_t)c->gpr[3], ev = vm_read32(obj + 0xC);
    std::lock_guard<std::mutex> g(g_mu);
    EvStat& s = g_ev[ev];
    s.ns++;
    s.last_set_lr = (uint32_t)c->lr;
    s.last_set_tid = (int)c->thread_id;
    const uint32_t A = vm_read32(ev + 8);
    static std::atomic<int> n{0};
    if (A != 0 && n.fetch_add(1) < 200)
        std::fprintf(stderr, "[fence] SET finds the guard taken tid=%d ev=0x%08X A=%u B=%u waits=%u sets=%u (last wait tid=%d lr=0x%08X)\n",
                     (int)c->thread_id, ev, A, vm_read32(ev + 0xC), s.nw, s.ns, s.last_wait_tid, s.last_wait_lr);
    return 0;
}

int port_hook_0063C3E4(ppu_context* c)
{
    (void)c;
    return 0;
}

/* PORT_LOCK_TRACE=1: who holds a spin lock that never comes free (2026-11-29, the dxtblendjob skip experiment: the main
 * thread spins on lock word 0x1B72266C for ever). func_0063C1D4(r3 = lock word, r4 = timeout) is the engine's spin lock
 * Acquire (lwarx / stwcx 0 -> 1, usleep when contended) and func_0063C2F4(r3) its Release (lwsync; stw 0,0(r3)). Both log
 * into a ring (address, thread, sp, lr, time). A watcher thread folds the ring into one history per address and, when an
 * address whose last event is an Acquire has been quiet for 4 s, prints its last 10 events once ("[locktrace]"): the
 * Acquire before the spinners' is the holder (tid = guest thread id, sp = its stack, lr = the caller). Return 0 always. */
namespace {
struct LockEv { uint32_t addr, lr, sp, ms; uint16_t tid; uint8_t kind, pad; };
constexpr uint32_t kLockRing = 1u << 18;
LockEv* g_lring = nullptr;
std::atomic<uint32_t> g_lring_n{0};

uint32_t now_ms()
{
    return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void lock_watcher()
{
    struct Hist { LockEv ev[10]; uint32_t n = 0; bool dumped = false; };
    std::unordered_map<uint32_t, Hist> hist;
    uint32_t done = 0;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const uint32_t n = g_lring_n.load(std::memory_order_acquire);
        if (n - done > kLockRing) done = n - kLockRing;   // lost events: the ring wrapped between two scans
        for (; done != n; done++) {
            const LockEv e = g_lring[done & (kLockRing - 1)];
            Hist& h = hist[e.addr];
            h.ev[h.n % 10] = e; h.n++; h.dumped = false;
        }
        const uint32_t t = now_ms();
        for (auto& kv : hist) {
            Hist& h = kv.second;
            const LockEv& last = h.ev[(h.n - 1) % 10];
            if (h.dumped || last.kind != 'A' || t - last.ms < 4000) continue;
            h.dumped = true;
            std::fprintf(stderr, "[locktrace] lock 0x%08X: last Acquire %u ms ago, no Release after it; its last events (oldest first):\n", kv.first, t - last.ms);
            const uint32_t cnt = h.n < 10 ? h.n : 10;
            for (uint32_t i = 0; i < cnt; i++) {
                const LockEv& e = h.ev[(h.n - cnt + i) % 10];
                std::fprintf(stderr, "[locktrace]   %c tid=%u sp=0x%08X lr=0x%08X (%d ms before now)\n", e.kind, e.tid, e.sp, e.lr, (int)(t - e.ms));
            }
            std::fprintf(stderr, "[locktrace]   word now = 0x%08X\n", vm_read32(kv.first));
            std::fflush(stderr);
        }
    }
}

inline void lock_log(ppu_context* c, uint8_t kind)
{
    static int on = -1;
    if (on < 0) {
        const char* e = std::getenv("PORT_LOCK_TRACE");
        on = (e && *e && *e != '0') ? 1 : 0;
        if (on) { g_lring = new LockEv[kLockRing](); std::thread(lock_watcher).detach(); }
    }
    if (on != 1) return;
    const uint32_t i = g_lring_n.fetch_add(1, std::memory_order_relaxed);
    LockEv& e = g_lring[i & (kLockRing - 1)];
    e.addr = (uint32_t)c->gpr[3]; e.lr = (uint32_t)c->lr; e.sp = (uint32_t)c->gpr[1]; e.ms = now_ms();
    e.tid = (uint16_t)c->thread_id; e.kind = kind;
    std::atomic_thread_fence(std::memory_order_release);
}
}   // namespace

int port_hook_0063C1D4(ppu_context* c) { lock_log(c, 'A'); return 0; }
int port_hook_0063C2F4(ppu_context* c) { lock_log(c, 'R'); return 0; }

/* WORKAROUND (PORT_FENCE_FIX=0 turns it off). func_00E9B9DC is the Event method behind Wait (flag 0) and Signal
 * (flag != 0): both take guard A (+8) first, and Wait keeps A while it spins on B (+0xC). When the main thread
 * calls Wait before the job thread's Signal of the previous round has run, the Signal blocks on A for ever and
 * the game stalls at the first movie (1.06: fence 0x1B65CE90, 749 waits / 747 signals). Nothing in the game
 * prevents that order, only thread timing did on the console. A Signal only has to put B back to 0: do it
 * without the guard (an aligned 32-bit store, as the original release does after its lwsync), so the pending
 * Wait takes B and finishes. Wait is untouched. */
int port_hook_00E9B9DC(ppu_context* c)
{
    static int fix = -1;
    if (fix < 0) { const char* e = std::getenv("PORT_FENCE_FIX"); fix = (e && *e == '0') ? 0 : 1; }
    if (!fix || (c->gpr[4] & 0xFF) == 0) return 0;
    std::atomic_thread_fence(std::memory_order_seq_cst);
    vm_write32((uint32_t)c->gpr[3] + 0xC, 0);
    return 1;
}
#endif
