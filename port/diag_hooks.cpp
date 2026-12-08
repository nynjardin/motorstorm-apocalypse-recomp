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
#include "ps3emu/ps3_ftrace.h"

#include <immintrin.h>
#include <intrin.h>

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

/* PORT_FENCE_CHAIN=<n>: who waits on a fence. The first n distinct guest call chains (thread + return addresses,
 * walked on the guest stack: back chain at sp, saved LR at caller frame + 0x10) of a fence Wait, each printed once
 * ("[fence-chain]"). Written 2026-12-08 to find the loop of the main thread that waits for the culling jobs of each
 * view before it queues the view's render jobs. */
namespace {
void fence_chain(ppu_context* c)
{
    static int budget = -1;
    if (budget < 0) { const char* e = std::getenv("PORT_FENCE_CHAIN"); budget = e ? std::atoi(e) : 0; }
    if (budget == 0) return;
    uint32_t lr[10]; int n = 0;
    lr[n++] = (uint32_t)c->lr;
    uint32_t sp = (uint32_t)c->gpr[1];
    for (int d = 0; d < 9; d++) {
        if (sp < 0x10000 || (sp & 3)) break;
        const uint32_t up = vm_read32(sp + 4);
        if (up <= sp || up - sp > 0x100000) break;
        lr[n++] = vm_read32(up + 0x14);
        sp = up;
    }
    uint64_t h = 1469598103934665603ull ^ (uint64_t)c->thread_id;
    for (int i = 0; i < n; i++) h = (h ^ lr[i]) * 1099511628211ull;
    static std::mutex mu;
    static std::unordered_map<uint64_t, uint32_t> seen;
    std::lock_guard<std::mutex> g(mu);
    uint32_t& cnt = seen[h];
    if (cnt++ == 0 && (int)seen.size() <= budget) {
        std::fprintf(stderr, "[fence-chain] #%u tid=%d fence=0x%08X:", (unsigned)seen.size(), (int)c->thread_id, (uint32_t)c->gpr[3]);
        for (int i = 0; i < n; i++) std::fprintf(stderr, " %08X", lr[i]);
        std::fprintf(stderr, "\n");
    }
}
}   // namespace

/* PORT_FENCE_FT=1 (with PS3_FTRACE): every fence Wait and Signal as instants of the frame trace, to name the waits
 * of a frame (which job set, asked from where, released when and by which thread). Kind 32 = Wait (a = fence,
 * b = return address), kind 33 right after it (a, b = the two return addresses above), kind 34 = Signal
 * (a = fence, b = return address). Read with scripts\fence_waits.py. */
namespace {
bool fence_ft_on()
{
    static int s = -1;
    if (s < 0) { const char* e = std::getenv("PORT_FENCE_FT"); s = (e && *e && *e != '0') ? 1 : 0; }
    return s == 1 && PS3_FT_ON();
}
void fence_ft_wait(ppu_context* c)
{
    uint32_t lr[3] = { (uint32_t)c->lr, 0, 0 };
    uint32_t sp = (uint32_t)c->gpr[1];
    for (int d = 1; d < 3; d++) {
        if (sp < 0x10000 || (sp & 3)) break;
        const uint32_t up = vm_read32(sp + 4);
        if (up <= sp || up - sp > 0x100000) break;
        lr[d] = vm_read32(up + 0x14);
        sp = up;
    }
    const uint64_t t = ps3_ft_now();
    ps3_ft_span(32, (uint32_t)c->thread_id, (uint32_t)c->gpr[3], lr[0], t, t);
    ps3_ft_span(33, (uint32_t)c->thread_id, lr[1], lr[2], t, t);
}
}   // namespace

int port_hook_00639FDC(ppu_context* c)
{
    fence_chain(c);
    if (fence_ft_on()) fence_ft_wait(c);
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
    if (fence_ft_on()) { const uint64_t t = ps3_ft_now(); ps3_ft_span(34, (uint32_t)c->thread_id, (uint32_t)c->gpr[3], (uint32_t)c->lr, t, t); }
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

/* PORT_WAIT_FAST=1 (default 0 = as before; measured 2026-12-06: no gain, 35.4 / 35.1 ms a frame against 33.7, the
 * wake-up latency is not on the critical path: kept as a tool). The engine's two waits on work done by other threads poll with a lv2
 * usleep between two looks: the spin lock Acquire func_0063C1D4 (200 looks, then usleep(250)) and the wait for the end
 * of the frame's jobs func_0067DC64 (usleep(100) until [this+0x2700] == [this+0x5C0]). Our usleep spins the whole
 * delay before the next look, so each wait ended on average 50-125 us after its condition came true, several times a
 * frame on the main thread (usleep@00E9B9A4 / 00E9B9B4 / 0067DF90: ~17 ms of waiting a frame in 5120x1440, 2026-12-06)
 * and on JobBatchHandler. The hooks below wait first, natively, until the condition holds (PAUSE between two looks,
 * a yield every 64 turns as PS3_USLEEP_SPIN does), then let the game's function run: it finds the lock free or the
 * counters equal and goes on at once. The game still takes the lock itself (lwarx / stwcx), and when the condition
 * no longer holds by then it waits as before: exact by construction. Only for the waits without a time limit (the
 * Acquire with r4 == 0; func_0067DC64 has none): they spun until the condition anyway. A guard gives the wait back to
 * the game after PORT_WAIT_FAST_MS (1000) ms. */
namespace {
int wait_fast_on()
{
    static int s = -1;
    if (s < 0) { const char* e = std::getenv("PORT_WAIT_FAST"); s = (e && *e == '1') ? 1 : 0; }
    return s;
}
inline uint32_t rd32_live(uint32_t a)
{
    return _byteswap_ulong(*(volatile const uint32_t*)(vm_base + a));
}
template <class F> void prewait(F done)
{
    if (done()) return;
    static long long budget_us = -1;
    if (budget_us < 0) { const char* e = std::getenv("PORT_WAIT_FAST_MS"); budget_us = (e && *e ? std::atoll(e) : 1000) * 1000; }
    const auto t0 = std::chrono::steady_clock::now();
    for (unsigned turn = 1;; turn++) {
        for (int i = 0; i < 8; i++) _mm_pause();
        if (done()) return;
        if ((turn & 63) == 0) {
            std::this_thread::yield();
            if (std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() > budget_us)
                return;
        }
    }
}
}   // namespace

int port_hook_0063C1D4(ppu_context* c)
{
    lock_log(c, 'A');
    if (wait_fast_on() && (int32_t)c->gpr[4] == 0) {
        const uint32_t w = (uint32_t)c->gpr[3];
        prewait([w] { return rd32_live(w) == 0; });
    }
    return 0;
}
int port_hook_0063C2F4(ppu_context* c) { lock_log(c, 'R'); return 0; }

/* Every render job block of the frame (renderer o: 0x1C0 bytes a job from [o+0x25E0], [o+0x5C0] jobs): the words the
 * game's func_00680280 fills from +0x100, and the two 16-byte entries +0x180 / +0x184 point to. Study tool. */
static void rj_dump(uint32_t o, const char* tag)
{
    const uint32_t sub = vm_read32(o + 0x5C0), base = vm_read32(o + 0x25E0);
    std::fprintf(stderr, "[rj-dump] %s: %u jobs submitted, %u ended, chunk counter %u, parity %u, renderer 0x%08X\n", tag, sub,
                 vm_read32(o + 0x2700), vm_read32(o + 0x2670), vm_read32(o + 0x2F2C), o);
    for (uint32_t k = 0; k < sub && k < 64; k++) {
        const uint32_t b = base + 0x1C0 * k;
        char line[1024]; int n = std::snprintf(line, sizeof line, "[rj-dump] job %2u 0x%08X:", k, b);
        for (uint32_t off = 0x100; off < 0x1C0 && n < 900; off += 4)
            n += std::snprintf(line + n, sizeof line - n, "%s%08X", (off & 0xF) ? " " : "  ", vm_read32(b + off));
        std::fprintf(stderr, "%s\n", line);
        {   /* the job's list: its first twelve and last four entries */
            const uint32_t lp = vm_read32(b + 0x110), cnt = vm_read32(b + 0x114), esz = cnt ? vm_read32(b + 0x10C) / cnt : 0;
            if (lp >= 0x10000 && lp < 0xD0000000u && esz == 4) {
                n = std::snprintf(line, sizeof line, "[rj-dump]    list 0x%08X (%u):", lp, cnt);
                for (uint32_t w = 0; w < cnt && w < 12; w++) n += std::snprintf(line + n, sizeof line - n, " %08X", vm_read32(lp + 4 * w));
                n += std::snprintf(line + n, sizeof line - n, " ...");
                for (uint32_t w = cnt > 4 ? cnt - 4 : 0; w < cnt; w++) n += std::snprintf(line + n, sizeof line - n, " %08X", vm_read32(lp + 4 * w));
                std::fprintf(stderr, "%s\n", line);
            }
        }
        /* +0x17C, +0x180, +0x184: per bucket; +0x18C: 128 bytes per (bucket, view); +0x194: the job's word in the frame's
         * command stream; +0x1A8: a word of the renderer. */
        static const struct { uint32_t off, words; } ptrs[] = { { 0x17C, 16 }, { 0x180, 4 }, { 0x184, 4 }, { 0x18C, 32 }, { 0x194, 2 }, { 0x1A8, 4 } };
        for (const auto& f : ptrs) {
            const uint32_t p = vm_read32(b + f.off);
            if (p < 0x10000 || p >= 0xD0000000u) continue;
            n = std::snprintf(line, sizeof line, "[rj-dump]    +0x%03X -> 0x%08X:", f.off, p);
            for (uint32_t w = 0; w < f.words && n < 900; w++)
                n += std::snprintf(line + n, sizeof line - n, "%s%08X", (w & 3) ? " " : "  ", vm_read32(p + 4 * w));
            std::fprintf(stderr, "%s\n", line);
        }
    }
}

int port_hook_0067DC64(ppu_context* c)
{
    /* PORT_RJ_SPLIT experiment: a frame whose jobs never all end is reported once, with what the renderer holds
     * (jobs submitted and ended, the free records of the job-record pool, the blocks of the frame's jobs). */
    /* PORT_RJ_WATCH=1 (study only: it waits for the jobs here, in 100 us sleeps). It also logs each new maximum of the
     * frame's command chunks ([o+0x2670], the renderer holds [o+0x2684]): a split job starts a chunk of its own. */
    static int split = -1;
    if (split < 0) { const char* e = std::getenv("PORT_RJ_WATCH"); split = (e && std::atoi(e) > 0) ? 1 : 0; }
    /* PORT_RJ_DUMP=<n>: the first two frames with n render jobs or more, once their jobs have all ended: every job block. */
    static int dump_min = -1;
    static std::atomic<int> dumped{0};
    if (dump_min < 0) { const char* e = std::getenv("PORT_RJ_DUMP"); dump_min = e ? std::atoi(e) : 0; }
    if (split) {
        const uint32_t o = (uint32_t)c->gpr[3];
        const auto t0 = std::chrono::steady_clock::now();
        static std::atomic<int> told{0};
        bool stuck = false;
        while ((int32_t)rd32_live(o + 0x2700) < (int32_t)rd32_live(o + 0x5C0)) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
            if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(3)) {
                if (told.fetch_add(1) == 0) {
                    const uint32_t sub = vm_read32(o + 0x5C0), done = vm_read32(o + 0x2700), base = vm_read32(o + 0x25E0);
                    const uint32_t pool = vm_read32(0x012EC2F8);
                    std::fprintf(stderr, "[rj-split] STUCK: %u jobs submitted, %u ended; chunk counter %u; record pool 0x%08X free %u; current set 0x%08X\n",
                                 sub, done, vm_read32(o + 0x2670), pool, pool ? vm_read32(pool + 4) : 0, vm_read32(o + 0x2604));
                    for (uint32_t k = 0; k < sub && k < 64; k++) {
                        const uint32_t b = base + 0x1C0 * k;
                        std::fprintf(stderr, "[rj-split]   job %2u block 0x%08X chunk %u list 0x%08X size %u count %u flags 0x%08X line 0x%08X\n",
                                     k, b, vm_read32(b + 0x108), vm_read32(b + 0x110), vm_read32(b + 0x10C), vm_read32(b + 0x114),
                                     vm_read32(b + 0x174), vm_read32(b + 0x118));
                    }
                    rj_dump(o, "stuck");
                }
                stuck = true;
                break;
            }
        }
        if (!stuck && dump_min > 0 && (int)vm_read32(o + 0x5C0) >= dump_min && dumped.fetch_add(1) < 2) rj_dump(o, "frame");
        if (!stuck) {
            static std::atomic<uint32_t> chunk_max{0};
            const uint32_t used = vm_read32(o + 0x2670);
            uint32_t was = chunk_max.load();
            if (used > was + 15 && chunk_max.compare_exchange_strong(was, used))
                std::fprintf(stderr, "[rj-watch] %u command chunks in a frame so far (%u jobs; the renderer holds %u)\n",
                             used, vm_read32(o + 0x5C0), vm_read32(o + 0x2684));
        }
        return 0;
    }
    if (dump_min > 0) {
        const uint32_t o = (uint32_t)c->gpr[3];
        if ((int)vm_read32(o + 0x5C0) >= dump_min && dumped.load() < 2) {
            const auto t0 = std::chrono::steady_clock::now();
            while ((int32_t)rd32_live(o + 0x2700) < (int32_t)rd32_live(o + 0x5C0) &&
                   std::chrono::steady_clock::now() - t0 < std::chrono::seconds(1))
                std::this_thread::sleep_for(std::chrono::microseconds(100));
            if (dumped.fetch_add(1) < 2) rj_dump(o, "frame");
        }
        return 0;
    }
    if (wait_fast_on()) {
        const uint32_t o = (uint32_t)c->gpr[3];
        prewait([o] { return rd32_live(o + 0x2700) == rd32_live(o + 0x5C0); });
    }
    return 0;
}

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
    if ((c->gpr[4] & 0xFF) != 0 && fence_ft_on()) {   /* kind 37 = an Event is signalled (a = event, b = return address) */
        const uint64_t t = ps3_ft_now(); ps3_ft_span(37, (uint32_t)c->thread_id, (uint32_t)c->gpr[3], (uint32_t)c->lr, t, t);
    }
    if (!fix || (c->gpr[4] & 0xFF) == 0) return 0;
    std::atomic_thread_fence(std::memory_order_seq_cst);
    vm_write32((uint32_t)c->gpr[3] + 0xC, 0);
    return 1;
}

/* Event Wait (func_00E9B97C, the function every wait of the engine ends in: a fence Wait calls it, and so do waits
 * that are not fences). With PORT_FENCE_FT=1: kind 35 = the wait begins (a = event, b = return address), kind 36 right
 * after it (a, b = the two return addresses above). */
int port_hook_00E9B97C(ppu_context* c)
{
    if (!fence_ft_on()) return 0;
    uint32_t lr[3] = { (uint32_t)c->lr, 0, 0 };
    uint32_t sp = (uint32_t)c->gpr[1];
    for (int d = 1; d < 3; d++) {
        if (sp < 0x10000 || (sp & 3)) break;
        const uint32_t up = vm_read32(sp + 4);
        if (up <= sp || up - sp > 0x100000) break;
        lr[d] = vm_read32(up + 0x14);
        sp = up;
    }
    const uint64_t t = ps3_ft_now();
    ps3_ft_span(35, (uint32_t)c->thread_id, (uint32_t)c->gpr[3], lr[0], t, t);
    ps3_ft_span(36, (uint32_t)c->thread_id, lr[1], lr[2], t, t);
    return 0;
}

/* PORT_RJ_LINK=<n>: who the render passes of a view call (study of 2026-12-08: can the second long renderablejob of the
 * main view start with the first?). func_0066FAF8(render context, bucket job) links one bucket of a pass: it asks the
 * job for a handle (vtable slot 2), appends a command {6, handle} to the context's current command list (list at
 * context + 0x2EC, its vtable slot 2) and calls the job's vtable slot 3 with the list. The first n calls print the
 * objects and the guest functions behind those slots; func_0044F374 (the pass of the second long job) prints its own. */
namespace {
int rj_link_budget()
{
    static int s = -1;
    if (s < 0) { const char* e = std::getenv("PORT_RJ_LINK"); s = e ? std::atoi(e) : 0; }
    return s;
}
std::atomic<int> g_rj_armed{0};
uint32_t vslot(uint32_t obj, uint32_t off)      // guest function behind a vtable slot (the slot holds a descriptor)
{
    if (obj < 0x10000) return 0;
    const uint32_t vt = vm_read32(obj);
    if (vt < 0x10000) return 0;
    const uint32_t d = vm_read32(vt + off);
    return d < 0x10000 ? 0 : vm_read32(d);
}
}   // namespace

int port_hook_0066FAF8(ppu_context* c)
{
    const int budget = rj_link_budget();
    if (budget == 0) return 0;
    static std::atomic<int> n{0};
    if (!g_rj_armed.load(std::memory_order_relaxed)) return 0;  // armed by func_0044F374, well after the start
    if (n.fetch_add(1) >= budget) return 0;
    const uint32_t rc = (uint32_t)c->gpr[3], job = (uint32_t)c->gpr[4], list = vm_read32(rc + 0x2EC);
    std::fprintf(stderr, "[rj-link] tid=%d lr=%08X rc=%08X view=%u job=%08X vt=%08X s2=%08X s3=%08X mode=%u/%u list=%08X vt=%08X s2=%08X flags=%02X n=%08X\n",
                 (int)c->thread_id, (uint32_t)c->lr, rc, vm_read32(rc + 0x470), job, vm_read32(job), vslot(job, 8), vslot(job, 0xC),
                 vm_read32(job + 0x58), vm_read32(job + 0x5C), list, list ? vm_read32(list) : 0, vslot(list, 8),
                 list ? vm_read8(list + 0xD) : 0, list ? vm_read32(list + 0x10) : 0);
    return 0;
}

int port_hook_0044F374(ppu_context* c)
{
    const int budget = rj_link_budget();
    if (budget == 0) return 0;
    static std::atomic<int> n{0};
    const int k = n.fetch_add(1);
    if (k != 600 && k != 601) return 0;                        // two frames, well after the start of the race
    g_rj_armed.store(1, std::memory_order_relaxed);
    const uint32_t self = (uint32_t)c->gpr[3], rend = vm_read32(self + 4), r5 = (uint32_t)c->gpr[5], rc = (uint32_t)c->gpr[6];
    std::fprintf(stderr, "[rj-link] pass of the 2nd long job: tid=%d lr=%08X this=%08X vt=%08X renderer=%08X vt=%08X begin(C4)=%08X end(C8)=%08X DC=%08X E0=%08X D4=%08X D8=%08X "
                         "r4=%08X r5=%08X vt=%08X s6=%08X rc=%08X list=%08X [1CC]=%08X [13C]=%08X [140]=%08X [1D4]=%u\n",
                 (int)c->thread_id, (uint32_t)c->lr, self, vm_read32(self), rend, vm_read32(rend), vslot(rend, 0xC4), vslot(rend, 0xC8),
                 vslot(rend, 0xDC), vslot(rend, 0xE0), vslot(rend, 0xD4), vslot(rend, 0xD8), (uint32_t)c->gpr[4], r5, vm_read32(r5),
                 vslot(r5, 0x18), rc, vm_read32(rc + 0x2EC), vm_read32(self + 0x1CC), vm_read32(self + 0x13C), vm_read32(self + 0x140),
                 vm_read32(self + 0x1D4));
    return 0;
}
#endif
