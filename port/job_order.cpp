/* MotorStorm port -- order of the renderablejob records (1.06 build only, PORT_JOB_ORDER).
 *
 * func_00639614 (vtable 0x01098900 slot 3) builds the SPU job records of a pass: for k in [0, count) it takes the
 * object arr[start + k] (arr = *(container + 4), 4-byte pointers) and fills the 0x180-byte record `rec + k * 0x180`
 * (func_0063BBE8). The WWS job manager (SPU) empties its queue from the LAST created record to the first, so the
 * objects at the END of the array run first. The game's array order puts the heavy objects first, so the heaviest
 * renderablejob starts late and the frame waits for it (docs/journal/2026-11-28.md, 14 h 30 and 15 h 30).
 *
 * This hook reorders arr[start .. start+count) before the records are built, runs the game's function, then puts the
 * array back as it was (only the record slots follow the new order). Cost of an object = the sum of its part sizes
 * (the 8-byte entries at obj + 8*i, i < *(obj + 0x60): {EA, size24 << 8 | flags}), the sizes func_0063BBE8 turns into
 * DMA lists.
 *
 * PORT_JOB_ORDER = 0 off (default) | 1 log only | 2 cheapest first in the array (heaviest job runs first) | 3 reverse.
 * PORT_JOB_ORDER_LOG = n lines of log (mode 1: one line per call and per object; default 60).
 * Entry hook: scripts/func_hooks.py (port/func_hooks_106.txt). Redo it after a relift. */
#include "ppu_recomp.h"
#include "ps3emu/ps3_ftrace.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef PORT_V106
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);     /* lifted tail calls */
#define DRAIN_TRAMPOLINE(ctx) do { while (g_trampoline_fn) { void (*_tf)(void*) = g_trampoline_fn; g_trampoline_fn = 0; _tf((void*)(ctx)); } } while (0)
extern "C" uint32_t spu_jobcost_lookup(uint32_t key);   /* toolkit patch #79, 1/16 us, 0 = unknown */
extern "C" void spu_jobcost_enable(int on);

namespace {
struct Obj { uint32_t ea; uint32_t cost; uint32_t idx; };

int order_mode()
{
    static int m = -1;
    if (m < 0) { const char* e = std::getenv("PORT_JOB_ORDER"); m = e ? std::atoi(e) : 0; }
    return m;
}

/* PORT_SET_ORDER (2026-12-08): the order of the culling job sets. JobBatchHandler (func_00637038) takes the job sets
 * the game queued (count at this+0x48, pointers from this+0x4C), and builds them (func_0063A410) in the queue's order
 * inside a category; the SPU job manager then runs the records in the order they were built. The five pvsjob sets of
 * a frame (one per view, eight jobs each) come as "four secondary views, then the main view": the main view's longest
 * job (7 ms on the heaviest scenes) starts 2 ms after the first one, behind 33 short jobs, and the main thread waits
 * for it before it releases the render jobs of the main view, the longest of the frame.
 * 1 = among the queued sets whose records are all pvsjob (PORT_SET_ORDER_MOD, default 0x011B4B80), the set with the
 * longest job first (cost learned on the previous frames, toolkit #79), the others following by decreasing cost;
 * 2 = only the heaviest set moves to the front; 3 = learn and log, change nothing. 0 = off.
 * PORT_SET_ORDER_LOG = n lines (default 12). */
int set_order_mode()
{
    static int m = -1;
    if (m < 0) { const char* e = std::getenv("PORT_SET_ORDER"); m = e ? std::atoi(e) : 0; }
    return m;
}

// The cost model (every SPU job timed) only runs when a mode that uses it is chosen.
// SPU_GIANT_CORE (toolkit #136) needs it too.
const int g_cost_init = ((order_mode() >= 6 || set_order_mode() != 0 || std::getenv("SPU_GIANT_CORE")) ? (spu_jobcost_enable(1), 1) : 0);

struct SetInfo { uint32_t ea; uint32_t cost; bool culling; };
SetInfo g_sets[64];                 // JobBatchHandler thread only (func_0063A410 has one call site, in func_00637038)
thread_local uint32_t t_set_region = 0, t_set_total = 0;   // what func_00636110 was given, inside the current func_0063A410

SetInfo* set_find(uint32_t ea, bool create)
{
    SetInfo* free_ = nullptr;
    for (SetInfo& s : g_sets) {
        if (s.ea == ea) return &s;
        if (!s.ea && !free_) free_ = &s;
    }
    if (!create || !free_) return nullptr;
    free_->ea = ea; free_->cost = 0; free_->culling = false;
    return free_;
}

// After a job set is built: is it a set of culling jobs, and how long is its longest job?
void set_learn(uint32_t self)
{
    static uint32_t module = 0;
    if (!module) { const char* e = std::getenv("PORT_SET_ORDER_MOD"); module = e ? (uint32_t)std::strtoul(e, nullptr, 16) : 0x011B4B80u; }
    const uint32_t region = t_set_region, total = t_set_total;
    bool culling = region >= 0x10000 && !(region & 0x7F) && total >= 0x180 && total <= 0x18000 && total % 0x180 == 0;
    uint32_t cost = 0;
    if (culling) {
        const uint32_t n = total / 0x180;
        for (uint32_t k = 0; k < n; k++) {
            const uint32_t b = region + 0x180 * k;
            if (vm_read32(b + 0x164) != b || vm_read32(b + 0x0C) != module) { culling = false; break; }
            const uint32_t c1 = spu_jobcost_lookup(vm_read32(b + 0x1C));
            if (c1 > cost) cost = c1;
        }
    }
    if (!culling) {
        if (SetInfo* s = set_find(self, false)) s->culling = false;
        return;
    }
    if (SetInfo* s = set_find(self, true)) { s->culling = true; s->cost = cost; }
}

int log_budget()
{
    static int n = -1;
    if (n < 0) { const char* e = std::getenv("PORT_JOB_ORDER_LOG"); n = e ? std::atoi(e) : 60; }
    return n;
}

uint32_t part_cost(uint32_t obj, uint32_t* vis_cost, uint32_t* nparts, uint32_t* mask)
{
    uint32_t n = vm_read32(obj + 0x60);
    if (n > 12) n = 12;
    uint32_t m = vm_read16(obj + 0x76);
    uint32_t all = 0, vis = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t sz = vm_read32(obj + 8 * i + 4) >> 8;
        all += sz;
        if ((m >> i) & 1 && (vm_read8(obj + 8 * i + 7) & 1)) vis += sz;
    }
    if (vis_cost) *vis_cost = vis;
    if (nparts) *nparts = n;
    if (mask) *mask = m;
    return all;
}

thread_local bool g_inside = false;
std::atomic<int> g_calls{0};

/* PORT_JOB_TRACE=1 (with PS3_FTRACE, mode 0): the passes the JobBatchHandler thread builds, as kind-30 spans of the
 * frame trace (scripts/ftrace_passes.py): a = 1 func_0063A410 (a job set), 2 func_00636110 (all its groups), 3
 * func_00639614 (one group); b = this / region / first record address. The game's function runs inside the hook, its
 * trampolined pieces drained, so the span covers all of it. */
bool trace_on()
{
    static int t = -1;
    if (t < 0) { const char* e = std::getenv("PORT_JOB_TRACE"); t = (e && *e && *e != '0') ? 1 : 0; }
    return t == 1;
}
}   // namespace

int port_hook_0063A410(ppu_context* c)
{
    const bool tr = trace_on() && order_mode() == 0 && PS3_FT_ON();
    const bool so = set_order_mode() != 0;
    if (!tr && !so) return 0;
    static thread_local bool inside_ = false;
    if (inside_) return 0;
    const uint64_t t0 = tr ? ps3_ft_now() : 0;
    const uint32_t b = (uint32_t)c->gpr[3];
    t_set_region = t_set_total = 0;
    inside_ = true;
    func_0063A410(c);
    DRAIN_TRAMPOLINE(c);
    inside_ = false;
    if (so) set_learn(b);
    if (tr) ps3_ft_span(30, (uint32_t)c->thread_id, 1, b, t0, ps3_ft_now());
    return 1;
}

/* PORT_SET_ORDER: the queued job sets, before JobBatchHandler takes them. Only entries below the count read here are
 * moved, and only among the places the culling sets already hold: a game thread that queues a set at the same time
 * writes at or above the count. */
int port_hook_00637038(ppu_context* c)
{
    const int mode = set_order_mode();
    if (mode == 0) return 0;
    const uint32_t self = (uint32_t)c->gpr[3];
    const uint32_t count = vm_read32(self + 0x48);
    if (count < 2 || count > 256) return 0;
    struct Q { uint32_t pos, ea, cost; };
    Q q[16];
    uint32_t n = 0;
    for (uint32_t i = 0; i < count && n < 16; i++) {
        const uint32_t ea = vm_read32(self + 0x4C + 4 * i);
        const SetInfo* s = set_find(ea, false);
        if (s && s->culling) q[n++] = { i, ea, s->cost };
    }
    if (n < 2) return 0;
    Q o[16];
    for (uint32_t i = 0; i < n; i++) o[i] = q[i];
    if (mode == 1)
        std::stable_sort(o, o + n, [](const Q& a, const Q& b) { return a.cost > b.cost; });
    else if (mode == 2) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < n; i++) if (o[i].cost > o[best].cost) best = i;
        std::rotate(o, o + best, o + best + 1);
    }
    static int nlog = -1;
    static std::atomic<int> calls{0};
    if (nlog < 0) { const char* e = std::getenv("PORT_SET_ORDER_LOG"); nlog = e ? std::atoi(e) : 12; }
    const int call = calls.fetch_add(1);
    if (call < nlog || (call % 2000 == 0 && call < 20000)) {
        std::fprintf(stderr, "[set-order] batch of %u sets, %u culling sets (queue place:set=longest job ms):", count, n);
        for (uint32_t i = 0; i < n; i++) std::fprintf(stderr, " %u:%08X=%.2f", q[i].pos, q[i].ea, q[i].cost / 16000.0);
        std::fprintf(stderr, " ->");
        for (uint32_t i = 0; i < n; i++) std::fprintf(stderr, " %08X", o[i].ea);
        std::fprintf(stderr, "\n");
    }
    if (mode == 3) return 0;
    for (uint32_t i = 0; i < n; i++)
        if (o[i].ea != q[i].ea) vm_write32(self + 0x4C + 4 * q[i].pos, o[i].ea);
    return 0;
}

int port_hook_00639614(ppu_context* c)
{
    const int mode = order_mode();
    if (trace_on() && mode == 0 && !g_inside && PS3_FT_ON()) {
        const uint64_t t0 = ps3_ft_now();
        const uint32_t b = (uint32_t)c->gpr[7], cnt = (uint32_t)c->gpr[6];
        g_inside = true;
        func_00639614(c);
        DRAIN_TRAMPOLINE(c);
        g_inside = false;
        const uint64_t t1 = ps3_ft_now();
        ps3_ft_span(30, (uint32_t)c->thread_id, 3, b, t0, t1);
        // one kind-31 instant per record: a = the object block EA (the job key of toolkit #78), b = the job module image EA
        if (cnt <= 512)
            for (uint32_t k = 0; k < cnt; k++)
                ps3_ft_span(31, (uint32_t)c->thread_id, vm_read32(b + 0x180 * k + 0x1C), vm_read32(b + 0x180 * k + 0x0C), t1, t1);
        return 1;
    }
    if (mode == 0 || mode == 8 || g_inside) return 0;
    const uint32_t container = (uint32_t)c->gpr[4], start = (uint32_t)c->gpr[5], count = (uint32_t)c->gpr[6];
    if (count < 2 || count > 512) return 0;
    const uint32_t arr = vm_read32(container + 4);
    if (arr < 0x10000) return 0;

    std::vector<Obj> v(count);
    std::vector<uint32_t> orig(count);
    for (uint32_t k = 0; k < count; k++) {
        orig[k] = vm_read32(arr + 4 * (start + k));
        if (orig[k] < 0x10000) return 0;
        v[k] = { orig[k], part_cost(orig[k], nullptr, nullptr, nullptr), k };
    }

    {
        static std::atomic<int> hist[8];   // calls by count: 2, 3-5, 6-11, 12-23, 24-47, 48-95, 96+
        static std::atomic<int> big_logged{0}, total{0};
        int b = count < 3 ? 0 : count < 6 ? 1 : count < 12 ? 2 : count < 24 ? 3 : count < 48 ? 4 : count < 96 ? 5 : 6;
        hist[b]++;
        if (++total % 2000 == 0)
            std::fprintf(stderr, "[job-order] hist after %d calls: 2:%d 3-5:%d 6-11:%d 12-23:%d 24-47:%d 48-95:%d 96+:%d\n", total.load(),
                         hist[0].load(), hist[1].load(), hist[2].load(), hist[3].load(), hist[4].load(), hist[5].load(), hist[6].load());
        static uint32_t rlo = 0, rhi = 0xFFFFFFFF; static bool rinit = false;
        if (!rinit) { rinit = true; const char* e = std::getenv("PORT_JOB_ORDER_REC"); if (e) std::sscanf(e, "%x-%x", &rlo, &rhi); }
        const uint32_t rec = (uint32_t)c->gpr[7];
        int call = (count >= 6 && rec >= rlo && rec <= rhi) ? big_logged.fetch_add(1) : 1 << 30;
        if (call < log_budget()) {
            std::fprintf(stderr, "[job-order] call=%d tid=%d lr=0x%08X self=0x%08X cont=0x%08X start=%u count=%u flag=%u rec=0x%08X:", call, (int)c->thread_id,
                         (uint32_t)c->lr, (uint32_t)c->gpr[3], container, start, count, (unsigned)(c->gpr[8] & 0xFF), (uint32_t)c->gpr[7]);
            if (call < 8) {
                uint32_t l0 = v[0].ea;
                std::fprintf(stderr, " LINE0@%08X:", l0);
                for (uint32_t w = 0; w < 32; w++) std::fprintf(stderr, " %08X", vm_read32(l0 + 4 * w));
                std::fprintf(stderr, " |");
            }
            for (uint32_t k = 0; k < count && k < 48; k++) {
                uint32_t vis, np, mk;
                uint32_t all = part_cost(v[k].ea, &vis, &np, &mk);
                std::fprintf(stderr, " [%08X n=%u m=%X all=%u vis=%u]", v[k].ea, np, mk, all, vis);
            }
            std::fprintf(stderr, "\n");
        }
    }
    if (mode == 5) {   // run the game's function, then dump the records it wrote (chain structure)
        static std::atomic<int> dumped{0};
        const uint32_t rec = (uint32_t)c->gpr[7];
        g_inside = true;
        func_00639614(c);
        g_inside = false;
        if (count >= 6 && rec >= 0x18370000 && rec <= 0x18390000 && dumped.fetch_add(1) < 24) {
            std::fprintf(stderr, "[job-rec] call lr=0x%08X rec=0x%08X count=%u cont=0x%08X\n", (uint32_t)c->lr, rec, count, container);
            for (uint32_t k = 0; k < count; k += (count > 2 ? count - 1 : 1)) {
                const uint32_t b = rec + 0x180 * k;
                std::fprintf(stderr, "[job-rec]  k=%u slot=%08X:", k, b);
                for (uint32_t w = 0; w < 24; w++) std::fprintf(stderr, " %08X", vm_read32(b + 4 * w));
                std::fprintf(stderr, " ..");
                for (uint32_t w = 0x58; w < 0x60; w++) std::fprintf(stderr, " %08X", vm_read32(b + 4 * w));
                std::fprintf(stderr, "\n");
            }
        }
        return 1;
    }
    if (mode == 1) return 0;

    if (mode == 2)
        std::stable_sort(v.begin(), v.end(), [](const Obj& a, const Obj& b) { return a.cost < b.cost; });
    else if (mode == 3)
        std::reverse(v.begin(), v.end());
    else if (mode == 6 || mode == 7) {
        // Measured cost of the object (EMA of its last jobs, toolkit #79); the key is the first word of the job's input
        // line = EA of the object block. Mode 6: cheapest first in the array, array put back after the call. Mode 7: heaviest
        // first, array LEFT sorted (the queue of jobs is built later from the array order, not from the slot order: the
        // 2026-11-28 trace of mode 6 showed the jobs starting in the original array order whatever the slots held).
        for (uint32_t k = 0; k < count; k++) v[k].cost = spu_jobcost_lookup(vm_read32(v[k].ea));
        if (mode == 7)
            std::stable_sort(v.begin(), v.end(), [](const Obj& a, const Obj& b) { return a.cost > b.cost; });
        else
            std::stable_sort(v.begin(), v.end(), [](const Obj& a, const Obj& b) { return a.cost < b.cost; });
        static std::atomic<int> shown{0};
        if (count >= 6 && (c->gpr[7] & 0xFFFFFFFFu) >= 0x18370000u && (c->gpr[7] & 0xFFFFFFFFu) <= 0x18390000u && shown.fetch_add(1) % 400 == 0 && shown < 4000) {
            std::fprintf(stderr, "[job-order] sort count=%u:", count);
            for (uint32_t k = 0; k < count; k++) std::fprintf(stderr, " %08X=%.2f", vm_read32(v[k].ea), v[k].cost / 16000.0);
            std::fprintf(stderr, "\n");
        }
    } else
        return 0;

    for (uint32_t k = 0; k < count; k++) vm_write32(arr + 4 * (start + k), v[k].ea);
    const uint32_t rec0 = (uint32_t)c->gpr[7];
    g_inside = true;
    func_00639614(c);
    g_inside = false;
    if (mode != 7) for (uint32_t k = 0; k < count; k++) vm_write32(arr + 4 * (start + k), orig[k]);
    if (mode >= 6 && count >= 6 && rec0 >= 0x18370000u && rec0 <= 0x18390000u) {
        static std::atomic<int> chk{0};
        if (chk.fetch_add(1) % 300 == 0 && chk < 3000) {
            std::fprintf(stderr, "[job-order] slots rec=0x%08X count=%u (slot: body entry1 EA / wanted):", rec0, count);
            for (uint32_t k = 0; k < count; k++)
                std::fprintf(stderr, " %u:%08X/%08X", k, vm_read32(rec0 + 0x180 * k + 0x1C), vm_read32(v[k].ea));
            std::fprintf(stderr, "\n");
        }
    }
    return 1;
}

/* Mode 8: after the whole pass is built (func_00636110 fills one region of 0x180-byte slots, group after group, and the
 * manager takes the slots in ascending order), move the record of the heaviest job of module PORT_JOB_ORDER_MOD
 * (default 0x011DF600, renderablejob) to the front of the slots that module occupies. A slot is self-contained:
 * body at +0x00, and four words that hold its own address (+0x164, +0x168, +0x174, +0x17C) which are rebased.
 * Only done when every slot of the region is a valid record (no skipped object). */
int port_hook_00636110(ppu_context* c)
{
    static thread_local bool inside = false;
    if (!inside) { t_set_region = (uint32_t)c->gpr[6]; t_set_total = (uint32_t)c->gpr[7]; }   // for set_learn (PORT_SET_ORDER)
    if (trace_on() && order_mode() == 0 && !inside && PS3_FT_ON()) {
        const uint64_t t0 = ps3_ft_now();
        const uint32_t b = (uint32_t)c->gpr[6];
        inside = true;
        func_00636110(c);
        DRAIN_TRAMPOLINE(c);
        inside = false;
        ps3_ft_span(30, (uint32_t)c->thread_id, 2, b, t0, ps3_ft_now());
        return 1;
    }
    if (order_mode() != 8 || inside) return 0;
    const uint32_t region = (uint32_t)c->gpr[6], total = (uint32_t)c->gpr[7];
    inside = true;
    func_00636110(c);
    inside = false;

    static uint32_t module = 0;
    if (!module) { const char* e = std::getenv("PORT_JOB_ORDER_MOD"); module = e ? (uint32_t)std::strtoul(e, nullptr, 16) : 0x011DF600u; }
    static std::atomic<int> nlog{0}, nskip{0}, ndone{0};
    if (region < 0x10000 || (region & 0x7F) || total < 0x180 || total > 0x100000) return 1;
    const uint32_t n = total / 0x180;
    if (n >= 8) {
        static std::atomic<int> diag{0};
        if (diag.fetch_add(1) < 12) {
            std::fprintf(stderr, "[job-order] big pass region=0x%08X total=0x%X n=%u validity:", region, total, n);
            for (uint32_t k = 0; k < n && k < 64; k++) std::fprintf(stderr, "%c", vm_read32(region + 0x180 * k + 0x164) == region + 0x180 * k ? '1' : '0');
            std::fprintf(stderr, " r4=%u r3=0x%08X r5=0x%08X r8=%u\n", (uint32_t)c->gpr[4], (uint32_t)c->gpr[3], (uint32_t)c->gpr[5], (uint32_t)(c->gpr[8] & 0xFF));
        }
    }
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t b = region + 0x180 * k;
        if (vm_read32(b + 0x164) != b) {
            if (nskip.fetch_add(1) < 5) std::fprintf(stderr, "[job-order] pass region 0x%08X total=0x%X: slot %u of %u is not a record, left as built\n", region, total, k, n);
            return 1;
        }
    }
    if (n >= 8) {
        static std::atomic<int> diag2{0};
        if (diag2.fetch_add(1) < 6) {
            std::fprintf(stderr, "[job-order] valid pass region=0x%08X n=%u slots (module/key=cost):", region, n);
            for (uint32_t k = 0; k < n; k++) {
                const uint32_t b = region + 0x180 * k;
                std::fprintf(stderr, " %u:%08X/%08X=%.2f", k, vm_read32(b + 0x0C), vm_read32(b + 0x1C), spu_jobcost_lookup(vm_read32(b + 0x1C)) / 16000.0);
            }
            std::fprintf(stderr, "\n");
        }
    }
    struct Slot { uint32_t pos, cost; };
    std::vector<uint32_t> pos;      // slots of the module, ascending
    std::vector<Slot> items;        // the same slots with their predicted cost
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t b = region + 0x180 * k;
        if (vm_read32(b + 0x0C) != module) continue;
        pos.push_back(k);
        items.push_back({ k, spu_jobcost_lookup(vm_read32(b + 0x1C)) });
    }
    if (pos.size() < 2) return 1;
    std::stable_sort(items.begin(), items.end(), [](const Slot& a, const Slot& b) { return a.cost > b.cost; });
    bool same = true;
    for (size_t i = 0; i < pos.size(); i++) if (items[i].pos != pos[i]) { same = false; break; }
    if (same) return 1;

    // gather the records, then lay them down in the new order
    std::vector<uint32_t> img(pos.size() * 0x60);
    for (size_t i = 0; i < pos.size(); i++) {
        const uint32_t b = region + 0x180 * items[i].pos;
        for (uint32_t w = 0; w < 0x60; w++) img[i * 0x60 + w] = vm_read32(b + 4 * w);
    }
    for (size_t i = 0; i < pos.size(); i++) {
        const uint32_t from = region + 0x180 * items[i].pos, to = region + 0x180 * pos[i];
        const uint32_t delta = to - from;
        for (uint32_t w = 0; w < 0x60; w++) {
            uint32_t v = img[i * 0x60 + w];
            if (w == 0x59 || w == 0x5A || w == 0x5D || w == 0x5F) v += delta;   // +0x164, +0x168, +0x174, +0x17C
            vm_write32(to + 4 * w, v);
        }
    }
    ndone++;
    if (nlog.fetch_add(1) % 300 == 0 && nlog < 3000) {
        std::fprintf(stderr, "[job-order] pass region 0x%08X: %zu slots of module %08X reordered (%d passes):", region, pos.size(), module, ndone.load());
        for (size_t i = 0; i < pos.size(); i++) std::fprintf(stderr, " %u:%08X=%.2f", pos[i], vm_read32(region + 0x180 * pos[i] + 0x1C), items[i].cost / 16000.0);
        std::fprintf(stderr, "\n");
    }
    return 1;
}

/* PORT_RJ_SPLIT=<min>[:<parts>[:<piece>]] (2026-12-08; run.bat sets 200, 0 or unset = off): one renderablejob per HALF
 * of a long element list (<parts> = so many jobs a list; with <piece>, jobs of about <piece> elements, 2 to <parts>). A bucket of a render pass submits its job through renderer->vtable[+0xC0] = func_00680DD8(renderer,
 * params, list flags, mode); params + 4 = the array of 32-bit element entries, + 8 = its size in bytes, + 0xC = its
 * count (func_0060D750 builds them, func_00680280 copies them into the job's 0x1C0-byte block at +0x110, +0x10C,
 * +0x114). In a heavy frame the two longest jobs of the main view (14 and 15 ms, alone on their lanes from +28 ms)
 * end the frame. With a count of <min> or more and mode 0, the game's function is called <parts> times (2 by
 * default, at most 8), each with a slice of the array: as many jobs, queued one after the other in the same set.
 * Each job has its own chain of command chunks and its own word in the frame's command stream ([block + 0x194], where
 * it writes a jump to its first chunk when it ends), so the slices are drawn one after the other, in the list's order.
 * What changes: each job orders its own slice, so the draw order inside the bucket is no longer one sorted run.
 * Measured on the heavy shot of Interstate (5120x1440 max, with PORT_FIFO_WAIT=3 and EvoHigh:6 on both sides): longest
 * job 16.7 -> 9.3 ms, last job end 37.9 -> 33.6 / 34.4 ms, frame 38.1 -> 35.5 / 36.0 ms (the FIFO drain then bounds;
 * three parts are no better). */
namespace {
int rj_split_min(int* parts, int* piece)
{
    static int mn = -1, pt = 2, pc = 0;
    if (mn < 0) {
        const char* e = std::getenv("PORT_RJ_SPLIT");
        int m = e ? std::atoi(e) : 0;
        if (e) {
            const char* q = std::strchr(e, ':');
            if (q) { pt = std::atoi(q + 1); q = std::strchr(q + 1, ':'); if (q) pc = std::atoi(q + 1); }
        }
        if (pt < 2) pt = 2;
        if (pt > 8) pt = 8;
        if (pc < 0) pc = 0;
        if (m < 0) m = 0;
        if (m && pc) std::fprintf(stderr, "[rj-split] lists of %d elements or more go to jobs of about %d elements (2 to %d jobs)\n", m, pc, pt);
        else if (m) std::fprintf(stderr, "[rj-split] lists of %d elements or more go to %d jobs\n", m, pt);
        mn = m;
    }
    *parts = pt; *piece = pc;
    return mn;
}
}   // namespace

int port_hook_00680DD8(ppu_context* c)
{
    static thread_local bool inside = false;
    int parts = 2, piece = 0;
    const int mn = rj_split_min(&parts, &piece);
    if (!mn || inside || (int32_t)c->gpr[6] != 0) return 0;
    const uint32_t p = (uint32_t)c->gpr[4];
    const uint32_t arr = vm_read32(p + 4), size = vm_read32(p + 8), cnt = vm_read32(p + 0xC);
    /* The renderer's job blocks are an array of [renderer + 0x5A4] entries (func_0067C6C0 takes the figure from its
     * creation parameters); [renderer + 0x5C0] = the jobs submitted so far in this frame. Never go past it. */
    const uint32_t rd = (uint32_t)c->gpr[3], cap = vm_read32(rd + 0x5A4), idx = vm_read32(rd + 0x5C0);
    static std::atomic<uint32_t> max_idx{0};
    uint32_t seen = max_idx.load(std::memory_order_relaxed);
    if (idx + 1 > seen && max_idx.compare_exchange_strong(seen, idx + 1) && ((idx + 1) % 4 == 0 || idx + 1 >= cap))
        std::fprintf(stderr, "[rj-split] %u render jobs in a frame so far (the renderer holds %u)\n", idx + 1, cap);
    if (cnt < (uint32_t)mn || size != cnt * 4) return 0;
    /* <min>:<parts>:<piece> = jobs of about <piece> elements: as many as the list is long (2 at least, <parts> at most) */
    if (piece) { const int want = (int)((cnt + (uint32_t)piece - 1) / (uint32_t)piece); parts = want < 2 ? 2 : want < parts ? want : parts; }
    if (cnt < (uint32_t)parts * 2) return 0;
    /* Only the call of func_0060D750 (a bucket's list of 32-bit entries "element index << 19 | lod << 16 | key"): the
     * one caller whose lists were read and whose halves were checked. */
    if ((uint32_t)c->lr != 0x0060D9E4u || (arr & 0xF)) return 0;
    if (idx + (uint32_t)parts + 2 > cap) {
        static std::atomic<int> nfull{0};
        if (nfull.fetch_add(1) < 5) std::fprintf(stderr, "[rj-split] no room to split: job %u of %u\n", idx, cap);
        return 0;
    }
    const uint64_t r3 = c->gpr[3], r4 = c->gpr[4], r5 = c->gpr[5], r6 = c->gpr[6];
    static std::atomic<int> nlog{0};
    if (nlog.fetch_add(1) < 12)
        std::fprintf(stderr, "[rj-split] list of %u elements at 0x%08X (type %u, lr 0x%08X) -> %d jobs\n", cnt, arr, vm_read32(p), (uint32_t)c->lr, parts);
    inside = true;
    uint32_t done = 0;
    for (int k = 0; k < parts; k++) {
        /* Each cut falls on an address that is a multiple of PORT_RJ_SPLIT_ALIGN bytes (default 128, 0 = anywhere):
         * the job moves its list in blocks of 16 bytes, and two halves that met inside a block broke each other when
         * they ran at the same time (2026-12-08: a half ran twice as long and never published its output). */
        static int align = -1;
        if (align < 0) { const char* e = std::getenv("PORT_RJ_SPLIT_ALIGN"); align = e ? std::atoi(e) : 128; if (align < 0 || (align & 3)) align = 128; }
        uint32_t n = (k == parts - 1) ? cnt - done : cnt / (uint32_t)parts;
        if (align && k != parts - 1) {
            const uint32_t end = (arr + 4 * (done + n)) / (uint32_t)align * (uint32_t)align;   // the cut, rounded down
            n = end > arr + 4 * done ? (end - (arr + 4 * done)) / 4 : 0;
            if (!n) continue;                                                                  // nothing left for this part
        }
        vm_write32(p + 4, arr + 4 * done); vm_write32(p + 8, 4 * n); vm_write32(p + 0xC, n);
        c->gpr[3] = r3; c->gpr[4] = r4; c->gpr[5] = r5; c->gpr[6] = r6;
        func_00680DD8(c);
        DRAIN_TRAMPOLINE(c);
        done += n;
    }
    inside = false;
    vm_write32(p + 4, arr); vm_write32(p + 8, size); vm_write32(p + 0xC, cnt);
    return 1;
}
#endif
