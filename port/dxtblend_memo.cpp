/* MotorStorm port -- memo of the dxtblendjob SPU job (1.06 build; PORT_DXT_MEMO).
 *
 * On Therapie shopping about half of the runs have 34 dxtblendjob jobs at the start of EVERY frame (docs/journal/2026-11-29.md):
 * each one reads a 16-byte parameter block (the blend factor, 0.1158 over seconds) and two 8 KB blocks A and B of DXT data and
 * writes an 8 KB block C = blend(A, B, factor); ~1 ms of lane time each (35 ms a frame, the frame +3.5 ms). Inputs and factor do
 * not change from frame to frame, so the output does not either.
 *
 * The job's work function (port/spu/jobmod_20bc927a2259_e11C0/spu_recomp.c, scripts/patch_dxtblend_skip.py puts the calls there:
 * its header has the shape of the function and the history of the hook) asks port_dxtblend_skip(ls, 0) before the blend and
 * port_dxtblend_skip(ls, 1) before the output loop. At the job entry only the tail of the record body is in LS 0xC00 (checked 2026-11-29: +0x60 = 0xA00,
 * +0x70 = the EA of the object line; the module EA at +0x0C is NOT there yet) -- the EA of the 128-byte line {n at +0x60, n entries {EA, size << 8 | flags} at +8 i}: flags 1 =
 * input, 2 = output. Signature = hash of every input block + the output EA + sizes. Same signature as the last run of the job
 * that wrote the same output block, and the output block still hashes to what it did when last checked: the job is skipped (the
 * entry function returns at once, as if the job had ended). A real run is forced every PORT_DXT_MEMO_REFRESH skips (default 120)
 * so that nothing can stay stale for long.
 *
 * PORT_DXT_MEMO = 0 off (the exe's own default) | 1 on (the default of port\run.bat and port\portable.cpp since 2026-12-07) | 2 log only (never skips; the first PORT_DXT_MEMO_LOG jobs, default 60) | 3 dry run (decides and logs the first skips, never skips).
* Counters every 30 s on stderr ("[dxt-memo]") when on. */
#include "ppu_recomp.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace {
constexpr uint32_t kModuleEa = 0x01205C00u;
constexpr uint32_t kBodyLs = 0xC00u;
constexpr uint32_t kMaxPart = 0x10000u;   // an input or output part larger than this is not the layout we know

int memo_mode()
{
    static int m = -1;
    if (m < 0) { const char* e = std::getenv("PORT_DXT_MEMO"); m = e ? std::atoi(e) : 0; }
    return m;
}
int memo_refresh()
{
    static int r = -1;
    if (r < 0) { const char* e = std::getenv("PORT_DXT_MEMO_REFRESH"); r = e ? std::atoi(e) : 120; if (r < 1) r = 1; }
    return r;
}
int log_budget()
{
    static int n = -1;
    if (n < 0) { const char* e = std::getenv("PORT_DXT_MEMO_LOG"); n = e ? std::atoi(e) : 60; }
    return n;
}

inline uint32_t be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

// 64-bit hash of a byte range of guest memory (8 bytes at a time, multiply-xor); not cryptographic, only equality matters.
uint64_t hash_bytes(const uint8_t* p, uint32_t n, uint64_t h)
{
    uint32_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w; std::memcpy(&w, p + i, 8);
        h = (h ^ w) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    for (; i < n; i++) { h = (h ^ p[i]) * 0x100000001B3ull; }
    return h;
}

struct Slot { uint32_t key = 0; uint64_t sig = 0, chash = 0; bool valid = false, have_chash = false; uint32_t skips = 0; };
constexpr int kSlots = 256;
Slot g_slots[kSlots];
std::mutex g_mu;

Slot* slot_for(uint32_t key)
{
    for (int k = 0; k < 16; k++) {
        Slot& s = g_slots[(((key >> 8) * 0x9E3779B1u) >> 8 & (kSlots - 1)) ^ k];
        if (s.key == key) return &s;
        if (s.key == 0) { s.key = key; return &s; }
    }
    return nullptr;
}

std::atomic<unsigned long> g_jobs{0}, g_skipped{0}, g_ran{0}, g_foreign{0}, g_changed{0}, g_extmod{0};
// A job whose layout is not the one described above runs normally; the first few are named (mode 2 and 1).
void foreign(const char* why, const uint8_t* ls, uint32_t r3)
{
    g_foreign++;
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1) < 12) {
        std::fprintf(stderr, "[dxt-memo] foreign layout (%s) r3=0x%X body@0xC00:", why, r3);
        for (uint32_t w = 0; w < 0x80; w += 4) std::fprintf(stderr, " %08X", be32(ls + kBodyLs + w));
        std::fprintf(stderr, "\n");
    }
}
void report()
{
    static std::atomic<unsigned long long> last{0};
    const unsigned long long now = (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    unsigned long long l = last.load();
    if (now - l < 30000 || !last.compare_exchange_strong(l, now)) return;   // on by default: a line every 30 s, not every 3
    std::fprintf(stderr, "[dxt-memo] jobs %lu skipped %lu ran %lu (input changed %lu, output touched %lu) foreign layout %lu\n",
                 g_jobs.load(), g_skipped.load(), g_ran.load(), g_changed.load(), g_extmod.load(), g_foreign.load());
}
}   // namespace

extern "C" int port_dxtblend_skip(const uint8_t* ls, uint32_t r3)
{
    const int mode = memo_mode();
    if (!mode) return 0;
    // r3 = which hook: 0 = before the blend (0x4DFC), decides; 2 = in the blend callback (0x4978), asks whether its loop is to
    // be left out; 1 = after it (0x4E50), asks the same so that the output loop and the PUT are skipped exactly when the blend
    // was, and forgets the job. The decision is kept per host thread (a lane) under the job's line EA, read again from the
    // job body at each hook: func_5308, between the hooks, belongs to the job runtime and may run something else in between.
    struct Dec { uint32_t line; int skip; };
    static thread_local Dec t_dec[4];
    static thread_local unsigned t_next = 0;
    const uint32_t line = be32(ls + kBodyLs + 0x70);
    if (r3 != 0) {
        for (Dec& d : t_dec)
            if (d.line == line && line) { const int s = d.skip; if (r3 == 1) { d.line = 0; d.skip = 0; } return s; }
        return 0;
    }
    Dec* dec = nullptr;
    for (Dec& d : t_dec) if (d.line == line) { dec = &d; break; }
    if (!dec) dec = &t_dec[t_next++ & 3];
    dec->line = 0; dec->skip = 0;
    g_jobs++;
    if (line < 0x10000u || line >= 0xE0000000u) { foreign("line EA", ls, r3); return 0; }
    const uint32_t n = vm_read32(line + 0x60);
    if (n != 4) { foreign("n != 4", ls, r3); return 0; }
    // (The end callbacks need nothing here: the hook is called after the job's own GET of the line, so the module's copy of the line
    // is the real one and loc_000050DC calls P+0x44 by itself when the halfword at line+0x74 has bit 4 -- which it has on this circuit.)
    uint64_t sig = 0x1234ABCDull;
    uint32_t out_ea = 0, out_size = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t ea = vm_read32(line + 8 * i), sf = vm_read32(line + 8 * i + 4);
        const uint32_t size = sf >> 8, flags = sf & 0xFF;
        if (size == 0 || size > kMaxPart || ea < 0x10000u) { foreign("part size or EA", ls, r3); return 0; }
        if ((flags & 3) == 1) {
            sig = hash_bytes(vm_base + ea, size, sig ^ ((uint64_t)ea << 17) ^ size);
        } else if ((flags & 3) == 2 && !out_ea) {
            out_ea = ea; out_size = size;
        } else { foreign("flags", ls, r3); return 0; }
    }
    if (!out_ea) { foreign("no output", ls, r3); return 0; }
    sig ^= (uint64_t)out_ea * 0xC2B2AE3D27D4EB4Full;
    const uint64_t cnow = hash_bytes(vm_base + out_ea, out_size, 0x77);

    int skip = 0;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        Slot* s = slot_for(out_ea);
        if (!s) { foreign("no slot", ls, r3); return 0; }
        if (mode == 2) {
            static int logged = 0;
            if (logged < log_budget()) {
                logged++;
                std::fprintf(stderr, "[dxt-memo] job r3=0x%X line=0x%08X out=0x%08X size=%u sig=%016llX out_hash=%016llX same_sig=%d same_out=%d\n",
                             r3, line, out_ea, out_size, (unsigned long long)sig, (unsigned long long)cnow,
                             (int)(s->valid && s->sig == sig), (int)(s->have_chash && s->chash == cnow));
                std::fprintf(stderr, "[dxt-memo]   body:");
                for (uint32_t w = 0; w < 0x80; w += 4) std::fprintf(stderr, " %08X", be32(ls + kBodyLs + w));
                std::fprintf(stderr, "\n[dxt-memo]   line:");
                for (uint32_t w = 0; w < 0x80; w += 4) std::fprintf(stderr, " %08X", vm_read32(line + w));
                std::fprintf(stderr, "\n");
            }
            s->sig = sig; s->valid = true; s->chash = cnow; s->have_chash = true;
        } else if (s->valid && s->sig == sig) {
            if (!s->have_chash) { s->chash = cnow; s->have_chash = true; }   // first skip candidate: the output as the job left it
            if (s->chash != cnow) { g_extmod++; s->have_chash = false; }
            else if (++s->skips % (uint32_t)memo_refresh() != 0) skip = 1;
            static std::atomic<int> sk_logged{0};
            if (skip && sk_logged.fetch_add(1) < 30) {
                std::fprintf(stderr, "[dxt-memo] %s out=0x%08X skips=%u sig=%016llX out_hash=%016llX\n", mode == 3 ? "WOULD SKIP" : "SKIP",
                             out_ea, s->skips, (unsigned long long)sig, (unsigned long long)cnow);
                std::fflush(stderr);
            }
        } else {
            if (s->valid) g_changed++;
            s->sig = sig; s->valid = true; s->have_chash = false; s->skips = 0;
        }
    }
    if (mode == 3) skip = 0;   // dry run: decided and logged above, the job runs
    if (skip) {
        // A skipped job ends in microseconds and the 34 jobs of a frame then finish in a burst; spreading them is an experiment
        // (PORT_DXT_MEMO_DELAY = microseconds of busy wait per skipped job, default 0).
        static int delay_us = -1;
        if (delay_us < 0) { const char* e = std::getenv("PORT_DXT_MEMO_DELAY"); delay_us = e ? std::atoi(e) : 0; if (delay_us < 0) delay_us = 0; }
        if (delay_us > 0) {
            const auto t0 = std::chrono::steady_clock::now();
            while (std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() < delay_us) {}
        }
    }
    if (skip) g_skipped++; else g_ran++;
    report();
    dec->line = line; dec->skip = skip;
    return skip;
}
