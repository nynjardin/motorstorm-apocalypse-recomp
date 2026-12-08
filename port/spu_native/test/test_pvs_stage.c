/* Kernel test: nk_fr_core / nk_sv_core / nk_sw_core (port/spu_native/spu_native.h: pvs_fr, pvs_sv, pvs_sw) against the lifted
 * pvsjob stages 0x9070, 0x91C0 and 0x94D0 WITH the lifted functions they call (0x7BD8 plane test, 0x7D68 partition), on random
 * scenes: the whole LS and the 4 words of r3 must be identical whenever the kernel accepts the call, and the LS untouched when
 * it refuses; then a speed figure.
 * Built by build_stage_test.bat (module flags: -O2 -mavx2 -mfma, SPU_FLOAT_FAST=1, SPU_FLOAT_XCMP=1, MXCSR RZ+FTZ+DAZ). */
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>

#include "spu_context.h"
#include "spu_helpers.h"

SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*) = 0;
int g_spu_ls_watch_n = 0;
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
int g_spu_drain_fast = 1;
uint32_t g_spu_depth_guard_limit = 1000;
void spu_indirect_branch(spu_context* c) { (void)c; }
void spu_ls_watch_slow(uint32_t lsa, int is_write, const uint8_t* p, uint32_t pc, uint32_t lr) { (void)lsa; (void)is_write; (void)p; (void)pc; (void)lr; }
void spu_img_restore(spu_context* ctx, int32_t saved_img) { (void)ctx; (void)saved_img; }
void (spu_drain_call)(spu_context* ctx, uint32_t return_pc) { printf("spu_drain_call reached (pc %05X, return %05X): the harness is wrong\n", ctx->pc, return_pc); exit(3); }

#include "lifted_stage.inc"
#define LIFTED_FR jobmod_3a4efdc828fc_e3E50_spu_func_00009070
#define LIFTED_SV jobmod_3a4efdc828fc_e3E50_spu_func_000091C0
#define LIFTED_SW jobmod_3a4efdc828fc_e3E50_spu_func_000094D0
#include "spu_native.h"

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 20); }
static float rf(float lo, float hi) { return lo + (hi - lo) * ((rnd() & 0xFFFFFF) / 16777216.0f); }
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static void st32(uint8_t* ls, uint32_t a, uint32_t v) { ls[a] = (uint8_t)(v >> 24); ls[a + 1] = (uint8_t)(v >> 16); ls[a + 2] = (uint8_t)(v >> 8); ls[a + 3] = (uint8_t)v; }

static spu_context* mk(void)
{
    spu_context* c = (spu_context*)_aligned_malloc(sizeof(spu_context), 64);
    memset(c, 0, sizeof *c);
    c->ls = c->ls_store;
    return c;
}

enum { P = 0x1000, A0 = 0x2000, IN = 0x3000, OUT = 0x5000, CNT = 0x7000, CTR = 0x8800, SVB = 0xC000, SWB = 0x1A000, FRB = 0x1E000,
       T = 0x20000, NI = 1500, SP = 0x3F000 };

static void put_plane(uint8_t* ls, uint32_t at, const float pl[4], int wild)
{
    for (int j = 0; j < 4; j++) {
        float v = pl[j];
        if (wild && rnd() % 200 == 0) v = 0.0f;
        uint32_t u = fbits(v);
        if (wild == 2 && rnd() % 20011 == 0) u = 0x7FFFFFFFu;                                /* "infinitely far" */
        if (wild == 2 && rnd() % 20011 == 0) u = fbits(-4.0e25f);
        st32(ls, at + j * 4, u);
    }
}

/* One volume record: 17 planes then the quadword of its plane count. A sphere is "in" for a plane when n.c + w > radius.
 * Kinds: random planes, a huge box (everything in), a box around a part of the scene, no plane at all. */
static void volume(uint8_t* ls, uint32_t rec, int hiding, int wild)
{
    const int r = rnd() % 64;
    const int kind = hiding ? (r < 2 ? 4 : r < 5 ? 6 : r < 34 ? 5 : 0) : (r < 2 ? 6 : r < 16 ? 5 : 0);
    const uint32_t np = kind == 6 ? 0 : kind == 0 ? 1 + rnd() % 17 : 6 + rnd() % 3;
    float c[3], half[3];
    for (int j = 0; j < 3; j++) { c[j] = kind == 4 ? 0.0f : rf(-25.0f, 25.0f); half[j] = kind == 4 ? 1000.0f : rf(4.0f, 40.0f); }
    for (int k = 0; k < 17; k++) {
        float pl[4];
        if (kind == 0) { for (int j = 0; j < 3; j++) pl[j] = rf(-1.0f, 1.0f); pl[3] = rf(-20.0f, 20.0f); }
        else {
            const int ax = k % 3; const float s = (k / 3) % 2 ? -1.0f : 1.0f;
            pl[0] = pl[1] = pl[2] = 0.0f; pl[ax] = s; pl[3] = half[ax] - s * c[ax];             /* s (x - c) + half > radius */
        }
        put_plane(ls, rec + k * 16, pl, wild);
    }
    st32(ls, rec + 0x110, np);
    for (int j = 1; j < 4; j++) st32(ls, rec + 0x110 + j * 4, rnd() % 3 == 0 ? rnd() : rnd() % 20);         /* what words 1-3 of r3 depend on */
}

typedef struct { uint32_t n, m_sv, m_sw; } scene_t;

/* wild: 0 plain values, 1 + zeros and denormals, 2 + Inf, NaN, huge. tabs: the partition's mask tables: 0 = dropped when every
 * plane says "in" (volumes) / kept when none does (view), 1 = each lane all ones or zero, 2 = any words. garbage: the words past
 * the end of the lists are anything (their "spheres" are read anywhere in the LS). */
static void scene(uint8_t* ls, int wild, int inplace, int big, int hiding, int tabs, int garbage, scene_t* sc)
{
    memset(ls, 0, 0x40000);
    for (int i = 0; i < 128; i++) ls[NK_PVS_PAT + i] = nk_pvs_pat[i];
    const uint32_t n = big ? 200 + rnd() % 1000 : 1 + rnd() % 120;
    const uint32_t A = (rnd() % 4 == 0) ? A0 + 4 * (rnd() % 4) : A0;
    sc->n = n;
    sc->m_sv = (rnd() % 16 == 0) ? 0 : (rnd() % 8 == 0) ? 60 + rnd() % 60 : 1 + rnd() % 40;
    sc->m_sw = (rnd() % 16 == 0) ? 0 : 1 + rnd() % 40;
    for (uint32_t a = P; a < P + 0xD0; a += 4) st32(ls, a, rnd());                          /* the words the stages do not use: anything */
    st32(ls, P + 0x00, n);
    st32(ls, P + 0x10, A);
    st32(ls, P + 0x14, SVB);
    /* one time in three the lists and the counts follow each other with no gap (what the lifted plane test reads past the end
     * of a list is then the next block) */
    const uint32_t nq = (n + 3) >> 2, tight = rnd() % 3 == 0, pad = tight ? 0 : 12;
    const uint32_t out = inplace ? IN : tight ? IN + 16 * nq : OUT, cnt = tight ? out + 16 * nq : CNT;
    st32(ls, P + 0x30, IN);
    st32(ls, P + 0x40, out);
    st32(ls, P + 0x60, FRB);
    st32(ls, P + 0x80, CTR + 4 * (rnd() % 3));
    st32(ls, P + 0x90, SWB);
    st32(ls, P + 0xA0, sc->m_sv);
    st32(ls, P + 0xC0, sc->m_sw);
    for (uint32_t a = A0; a < A0 + 0x60; a += 4) st32(ls, a, rnd());
    st32(ls, A + 0x30, T);
    st32(ls, A + 0x3C, cnt);
    /* the partition's tables: modes 0 and 1 */
    for (int mode = 0; mode < 2; mode++)
        for (int j = 0; j < 4; j++) {
            uint32_t m12 = mode ? 0xFFFFFFFFu : 0, m13 = 0;
            if (tabs == 1) { m12 = (rnd() & 1) ? 0xFFFFFFFFu : 0; m13 = (rnd() & 1) ? 0xFFFFFFFFu : 0; }
            if (tabs == 2) { m12 = rnd() ^ (rnd() << 12); m13 = rnd() ^ (rnd() << 12); }
            st32(ls, 0xB7C0 + 16 * mode + 4 * j, m12);
            st32(ls, 0xB800 + 16 * mode + 4 * j, m13);
        }
    /* 0x91C0: two sets of 64 volumes, the byte at B + 0x4A0C says which */
    const uint32_t sel = (rnd() & 1) ? 2 : 0;
    ls[SVB + 0x4A0C] = (uint8_t)sel;
    for (int v = 0; v < 64; v++) volume(ls, SVB + 0x4800 * sel + 0x120 * v, hiding, wild);
    /* 0x94D0 */
    for (int v = 0; v < 40; v++) volume(ls, SWB + 2304 + 288 * v, hiding, wild);
    /* 0x9070: six planes, a sphere is dropped when one of them says "in" */
    {
        float c[3], half[3];
        for (int j = 0; j < 3; j++) { c[j] = rf(-10.0f, 10.0f); half[j] = rf(10.0f, 45.0f); }
        for (int k = 0; k < 6; k++) {
            float pl[4];
            const int ax = k % 3; const float s = (k / 3) % 2 ? -1.0f : 1.0f;
            pl[0] = pl[1] = pl[2] = 0.0f; pl[ax] = s; pl[3] = -half[ax] - s * c[ax];            /* s (x - c) - half > radius: outside */
            if (rnd() % 8 == 0) { for (int j = 0; j < 3; j++) pl[j] = rf(-1.0f, 1.0f); pl[3] = rf(-30.0f, 10.0f); }
            put_plane(ls, FRB + 352 + 16 * k, pl, wild);
        }
    }
    for (int i = 0; i < NI; i++)
        for (int j = 0; j < 4; j++) {
            float v = (j == 3) ? rf(0.1f, 3.0f) : rf(-30.0f, 30.0f);
            if (wild && rnd() % 197 == 0) v = 0.0f;
            uint32_t u = fbits(v);
            if (wild && rnd() % 301 == 0) u = (rnd() & 0x007FFFFFu) | ((rnd() & 1u) << 31);    /* denormal */
            if (wild == 2 && rnd() % 6001 == 0) u = 0x7F800000u | ((rnd() & 1u) << 31);       /* Inf */
            if (wild == 2 && rnd() % 9001 == 0) u = 0x7FC01234u;                              /* a NaN with a payload */
            if (wild == 2 && rnd() % 9001 == 0) u = 0x7FFFFFFFu;
            if (wild == 2 && rnd() % 6001 == 0) u = fbits(3.0e30f);                           /* huge */
            st32(ls, T + i * 16 + j * 4, u);
        }
    for (uint32_t k = 0; k < 4 * nq + pad; k++) st32(ls, IN + k * 4, (garbage && k >= n) ? rnd() ^ (rnd() << 12) : rnd() % NI);
    if (!inplace) for (uint32_t k = 0; k < 4 * nq + pad; k++) st32(ls, out + k * 4, garbage ? rnd() ^ (rnd() << 12) : rnd() % NI);
    for (uint32_t k = 0; k < 4 * nq + pad; k++) st32(ls, cnt + k * 4, rnd() % 4);            /* what a volume without a plane is judged on */
    for (int j = 0; j < 4; j++) st32(ls, CTR + j * 4, rnd() % 1000);
}

typedef int (*core_fn)(const spu_context*, uint8_t*, uint32_t*, nk_ss_tl*);
static const char* const stage_name[3] = { "0x9070 view", "0x91C0 volumes", "0x94D0 volumes" };

int main(int argc, char** argv)
{
    const int trials = argc > 1 ? atoi(argv[1]) : 30000;
    _mm_setcsr(0xFFC0u);
    g_spu_ls_rdiag = 0; g_spu_ls_wdiag = 0;
    spu_context* a = mk();   /* lifted */
    spu_context* b = mk();   /* native */
    uint8_t* ref = (uint8_t*)malloc(0x40000);
    void (*const lifted[3])(spu_context*) = { LIFTED_FR, LIFTED_SV, LIFTED_SW };
    const core_fn core[3] = { nk_fr_core, nk_sv_core, nk_sw_core };
    unsigned bad = 0, refused[3] = { 0, 0, 0 }, accepted[3] = { 0, 0, 0 }, why[NKR_COUNT];
    unsigned long long left[3] = { 0, 0, 0 }, objs[3] = { 0, 0, 0 };
    nk_ss_tl tl[3];
    memset(tl, 0, sizeof tl); memset(why, 0, sizeof why);
    for (int t = 0; t < trials && bad < 5; t++) {
        scene_t sc;
        const int st = t % 3;
        const int wild = t % 4 == 3 ? 2 : (t % 4 != 0), inplace = (t / 4) % 2, big = (t / 8) % 4 == 0, hiding = (t / 32) % 2, tabs = (t / 64) % 3;
        const int garbage = (t / 192) % 4 == 3;
        const uint64_t save = rs;
        scene(a->ls, wild, inplace, big, hiding, tabs, garbage, &sc);
        rs = save; scene(b->ls, wild, inplace, big, hiding, tabs, garbage, &sc);
        memcpy(ref, b->ls, 0x40000);
        uint32_t g[128][4];
        for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) g[r][i] = rnd();
        for (spu_context* c = a; c; c = (c == a ? b : 0)) {
            for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = g[r][i];
            c->gpr[3]._u32[0] = P; c->gpr[1]._u32[0] = SP; c->gpr[0]._u32[0] = 0x1234;
            c->steps = 1; c->host_depth = 1; c->int_enable = 0; c->pc = 0;
        }
        g_spu_trampoline_fn = 0;
        lifted[st](a);
        if (g_spu_trampoline_fn) { printf("the lifted stage left through the trampoline (trial %d)\n", t); bad++; continue; }
        uint32_t ret[4] = { 0xDEAD, 0xDEAD, 0xDEAD, 0xDEAD };
        const int rc = core[st](b, b->ls, ret, &tl[st]);
        if (rc != NKR_OK) {
            refused[st]++; why[rc]++;
            if (memcmp(b->ls, ref, 0x40000) != 0) { printf("REFUSED BUT WROTE trial %d (%s, reason %d)\n", t, stage_name[st], rc); bad++; }
            const int no_vol = (st == 1 && sc.m_sv == 0) || (st == 2 && sc.m_sw == 0);
            /* garbage past the end of a list: a "sphere" read in the stage's outputs, or one that is a NaN with a payload */
            if (!((wild == 2 || garbage) && rc == NKR_NAN) && !(garbage && rc == NKR_OVERLAP) && !(no_vol && rc == NKR_RANGE)) {
                printf("REFUSED an ordinary scene: trial %d %s reason %d (n %u)\n", t, stage_name[st], rc, sc.n); bad++;
            }
            continue;
        }
        accepted[st]++; objs[st] += sc.n; left[st] += ret[0];
        if (memcmp(a->ls, b->ls, 0x40000) != 0) {
            for (int i = 0; i < 0x40000; i++)
                if (a->ls[i] != b->ls[i]) {
                    printf("LS DIFF trial %d %s at %05X lifted %02X native %02X (n %u m %u/%u inplace %d wild %d tabs %d garbage %d)\n", t, stage_name[st], i,
                           a->ls[i], b->ls[i], sc.n, sc.m_sv, sc.m_sw, inplace, wild, tabs, garbage);
                    break;
                }
            bad++;
        }
        for (int i = 0; i < 4; i++)
            if (a->gpr[3]._u32[i] != ret[i]) {
                printf("R3 DIFF trial %d %s word %d lifted %08X native %08X (n %u m %u/%u tabs %d)\n", t, stage_name[st], i, a->gpr[3]._u32[i], ret[i], sc.n, sc.m_sv, sc.m_sw, tabs);
                bad++; break;
            }
        for (int r = 80; r < 128; r++) if (memcmp(&a->gpr[r], g[r], 16) != 0) { printf("lifted changed r%d (trial %d)\n", r, t); bad++; break; }
        if (a->gpr[0]._u32[0] != 0x1234 || a->gpr[1]._u32[0] != SP) { printf("lifted changed r0 / r1 (trial %d)\n", t); bad++; }
    }
    printf("trials %d BAD %u | refusals: range %u overlap %u nan %u other %u\n", trials, bad, why[NKR_RANGE], why[NKR_OVERLAP], why[NKR_NAN],
           why[NKR_DIAG] + why[NKR_PAT] + why[NKR_WRAP] + why[NKR_BIG]);
    for (int st = 0; st < 3; st++)
        printf("  %-15s accepted %u refused %u | objects %llu, kept %llu | object x plane tests %llu\n", stage_name[st], accepted[st], refused[st], objs[st], left[st], tl[st].tests);

    /* speed: the game's usual calls on its heaviest circuit (60 objects against 38 volumes), a long list, the view stage */
    static const struct { int st; uint32_t n, m; const char* what; } sp[4] = {
        { 1, 60, 38, "0x91C0, 60 objects x 38 volumes" }, { 1, 600, 38, "0x91C0, 600 objects x 38 volumes" },
        { 2, 60, 38, "0x94D0, 60 objects x 38 volumes" }, { 0, 600, 0, "0x9070, 600 objects x 6 planes" } };
    for (int k = 0; k < 4; k++) {
        scene_t sc;
        rs = 777 + k; scene(a->ls, 0, 0, 1, 0, 0, 0, &sc); rs = 777 + k; scene(b->ls, 0, 0, 1, 0, 0, 0, &sc);
        st32(a->ls, P, sp[k].n); st32(b->ls, P, sp[k].n);
        st32(a->ls, P + 0xA0, sp[k].m); st32(b->ls, P + 0xA0, sp[k].m); st32(a->ls, P + 0xC0, sp[k].m); st32(b->ls, P + 0xC0, sp[k].m);
        const int reps = 4000, st = sp[k].st;
        uint32_t ret[4] = { 0, 0, 0, 0 }, lret = 0;
        nk_ss_tl t2; memset(&t2, 0, sizeof t2);
        int rc = 0;
        clock_t t0 = clock();
        for (int i = 0; i < reps; i++) {
            a->gpr[3]._u32[0] = P; a->gpr[1]._u32[0] = SP; a->gpr[0]._u32[0] = 0x1234; a->steps = 1; a->host_depth = 1; lifted[st](a); lret = a->gpr[3]._u32[0];
        }
        clock_t t1 = clock();
        for (int i = 0; i < reps; i++) { b->gpr[3]._u32[0] = P; b->gpr[1]._u32[0] = SP; rc |= core[st](b, b->ls, ret, &t2); }
        clock_t t2c = clock();
        printf("%s: lifted %.0f ns/call, native %.0f ns/call, ratio %.1f | %.0f object x plane tests a call | kept %u / %u (rc %d)\n", sp[k].what,
               1e9 * (double)(t1 - t0) / CLOCKS_PER_SEC / reps, 1e9 * (double)(t2c - t1) / CLOCKS_PER_SEC / reps, (double)(t1 - t0) / (double)(t2c - t1 ? t2c - t1 : 1),
               (double)t2.tests / reps, lret, ret[0], rc);
    }
    return bad != 0;
}
