/* Kernel test: nk_pvs_core (port/spu_native/spu_native.h) against the lifted pvsjob function 0x7BD8, bit for bit.
 * Built by build_test.bat with the module's own flags (-O2 -mavx2 -mfma, SPU_FLOAT_FAST=1, SPU_FLOAT_XCMP=1, MXCSR RZ+FTZ+DAZ). */
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "spu_context.h"
#include "spu_helpers.h"

/* what the runtime provides and these headers reference */
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*) = 0;
int g_spu_ls_watch_n = 0;
void spu_indirect_branch(spu_context* c) { (void)c; }
void spu_ls_watch_slow(uint32_t lsa, int is_write, const uint8_t* p, uint32_t pc, uint32_t lr) { (void)lsa; (void)is_write; (void)p; (void)pc; (void)lr; }

#include "spu_native.h"
#include "lifted_pvs_cull.inc"

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 20); }
static float rf(float lo, float hi) { return lo + (hi - lo) * ((rnd() & 0xFFFFFF) / 16777216.0f); }
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

/* a float word: mostly an ordinary value, with the cases that differ between host and SPU arithmetic */
static uint32_t word(int wild, int radius)
{
    const uint32_t sign = (rnd() & 1) << 31;
    if (!wild) return fbits(rf(-300.0f, 300.0f));
    switch (rnd() % 24) {
    case 0: return 0;
    case 1: return 0x80000000u;
    case 2: return sign | (rnd() & 0x007FFFFFu);                         /* denormal */
    case 3:                                                              /* biased exponent 255: huge on the SPU, NaN / Inf here */
        if (rnd() % 4 == 0) return sign | 0x7F800000u;                   /* infinity: any position */
        if (!radius && rnd() % 1024 != 0) return sign | 0x7F000000u | (rnd() & 0x007FFFFFu);   /* NaN payloads in x / y / z only now and then (refused by the kernel) */
        return sign | 0x7F800000u | (rnd() & 0x007FFFFFu);
    case 4: return sign | 0x7F000000u | (rnd() & 0x007FFFFFu);            /* exponent 254 */
    case 5: return 0x7FFFFFFFu;                                          /* the game's "infinitely far" */
    case 6: return sign | 0x00800000u | (rnd() & 0x007FFFFFu);            /* smallest normals */
    case 7: return fbits(rf(-1e-3f, 1e-3f));
    case 8: return fbits(rf(-1e7f, 1e7f));
    default: return fbits(rf(-300.0f, 300.0f));
    }
}

static spu_context* mk(void)
{
    spu_context* c = (spu_context*)_aligned_malloc(sizeof(spu_context), 64);
    memset(c, 0, sizeof *c);
    c->ls = c->ls_store;
    return c;
}
static void st32(uint8_t* ls, uint32_t a, uint32_t v) { ls[a] = v >> 24; ls[a + 1] = v >> 16; ls[a + 2] = v >> 8; ls[a + 3] = (uint8_t)v; }

int main(int argc, char** argv)
{
    const int trials = argc > 1 ? atoi(argv[1]) : 100000;
    _mm_setcsr(0xFFC0u);                                   /* RZ + FTZ + DAZ, all exceptions masked: the SPU float mode of the lane threads */
    spu_context* a = mk();                                 /* lifted */
    spu_context* b = mk();                                 /* native */
    const uint32_t TAB = 0x10000, NS = 600, IDX = 0x2000, OUT = 0x3000, PL = 0x1000;
    for (int i = 0; i < 128; i++) { a->ls[NK_PVS_PAT + i] = nk_pvs_pat[i]; b->ls[NK_PVS_PAT + i] = nk_pvs_pat[i]; }
    g_spu_ls_rdiag = 0; g_spu_ls_wdiag = 0;
    unsigned bad = 0, refused = 0, done = 0, why[NKR_COUNT] = { 0 };
    for (int t = 0; t < trials && bad < 8; t++) {
        const int wild = (t % 4) != 0;
        /* plane and spheres */
        uint32_t pl[4]; for (int k = 0; k < 4; k++) pl[k] = word(wild && (t % 3 == 0), 0);
        const u128 plv = nk_u(_mm_setr_epi32((int)pl[0], (int)pl[1], (int)pl[2], (int)pl[3]));
        for (uint32_t s = 0; s < NS; s++) {
            uint32_t v[4]; for (int k = 0; k < 4; k++) v[k] = word(wild, k == 3);
            if (wild && (rnd() & 3) == 0) {                       /* radius = the exact plane distance, +-1 ulp: the compare's boundary */
                const u128 X = nk_u(_mm_set1_epi32((int)v[0])), Y = nk_u(_mm_set1_epi32((int)v[1])), Z = nk_u(_mm_set1_epi32((int)v[2]));
                u128 d = spu_fm(X, nk_u(_mm_set1_epi32((int)pl[0])));
                d = spu_fma(Y, nk_u(_mm_set1_epi32((int)pl[1])), d);
                d = spu_fma(Z, nk_u(_mm_set1_epi32((int)pl[2])), d);
                d = spu_fa(d, nk_u(_mm_set1_epi32((int)pl[3])));
                v[3] = d._u32[0] + (uint32_t)((int)(rnd() % 3) - 1);
            }
            for (int k = 0; k < 4; k++) { st32(a->ls, TAB + s * 16 + k * 4, v[k]); st32(b->ls, TAB + s * 16 + k * 4, v[k]); }
        }
        for (int k = 0; k < 4; k++) { st32(a->ls, PL + k * 4, pl[k]); st32(b->ls, PL + k * 4, pl[k]); }
        (void)plv;
        const int n = 1 + (int)(rnd() % 400);
        const int nq = (n + 3) >> 2;
        for (int g = 0; g < nq + 3; g++) for (int k = 0; k < 4; k++) {
            const uint32_t ix = rnd() % NS; st32(a->ls, IDX + g * 16 + k * 4, ix); st32(b->ls, IDX + g * 16 + k * 4, ix);
        }
        for (int g = 0; g < nq; g++) for (int k = 0; k < 4; k++) {
            const uint32_t o = rnd() % 5; st32(a->ls, OUT + g * 16 + k * 4, o); st32(b->ls, OUT + g * 16 + k * 4, o);
        }
        const uint32_t mask = (rnd() & 1) ? 0xFFFFFFFFu : 0u;
        for (spu_context* c = a; c; c = (c == a ? b : 0)) {
            memset(c->gpr, 0, sizeof c->gpr);
            c->gpr[3]._u32[0] = PL; c->gpr[4]._u32[0] = (uint32_t)n; c->gpr[5]._u32[0] = TAB; c->gpr[6]._u32[0] = IDX; c->gpr[7]._u32[0] = OUT;
            for (int i = 0; i < 4; i++) c->gpr[8]._u32[i] = mask;
            c->gpr[0]._u32[0] = 0x1234; c->gpr[1]._u32[0] = 0x3F000;
            for (int r = 80; r < 128; r++) c->gpr[r]._u32[0] = 0xC0DE0000u + (uint32_t)r;
        }
        g_spu_trampoline_fn = 0;
        lifted_pvs_cull(a);
        nk_pvs_regs rg;
        const int rc = nk_pvs_core(b, b->ls, &rg);
        if (rc != NKR_OK) {
            refused++; why[rc]++;
            static int shown;
            if (rc == NKR_NAN && getenv("NK_TEST_VERBOSE") && shown < 3) {
                for (int g = 0; g < nq * 4 && shown < 3; g++) {
                    uint32_t ixw = 0; for (int k = 0; k < 4; k++) ixw = (ixw << 8) | a->ls[IDX + g * 4 + k];
                    uint32_t sv[4];
                    for (int k = 0; k < 4; k++) { sv[k] = 0; for (int j = 0; j < 4; j++) sv[k] = (sv[k] << 8) | a->ls[TAB + ixw * 16 + k * 4 + j]; }
                    u128 d = spu_fm(nk_u(_mm_set1_epi32((int)sv[0])), nk_u(_mm_set1_epi32((int)pl[0])));
                    d = spu_fma(nk_u(_mm_set1_epi32((int)sv[1])), nk_u(_mm_set1_epi32((int)pl[1])), d);
                    d = spu_fma(nk_u(_mm_set1_epi32((int)sv[2])), nk_u(_mm_set1_epi32((int)pl[2])), d);
                    d = spu_fa(d, nk_u(_mm_set1_epi32((int)pl[3])));
                    const uint32_t db = d._u32[0];
                    if ((db & 0x7F800000u) == 0x7F800000u && (db & 0x7FFFFFu) && db != 0xFFC00000u) {
                        printf("NaN d=%08X  sphere %08X %08X %08X  plane %08X %08X %08X %08X\n", db, sv[0], sv[1], sv[2], pl[0], pl[1], pl[2], pl[3]);
                        shown++;
                    }
                }
            }
            continue;
        }
        nk_pvs_apply(b, &rg);
        done++;
        if (memcmp(a->ls + OUT, b->ls + OUT, (size_t)nq * 16) != 0) {
            for (int i = 0; i < nq * 16; i++) if (a->ls[OUT + i] != b->ls[OUT + i]) {
                printf("OUTPUT MISMATCH trial %d n %d byte %d lifted %02X native %02X wild %d\n", t, n, i, a->ls[OUT + i], b->ls[OUT + i], wild);
                if (getenv("NK_TEST_VERBOSE")) {
                    const int g = i >> 4, lane = (i >> 2) & 3;
                    uint32_t ixw = 0; for (int k = 0; k < 4; k++) ixw = (ixw << 8) | a->ls[IDX + g * 16 + lane * 4 + k];
                    printf("  group %d lane %d sphere index %u mask %08X\n  plane:", g, lane, ixw, mask);
                    for (int k = 0; k < 4; k++) printf(" %08X", pl[k]);
                    printf("\n  sphere:");
                    uint32_t sv[4];
                    for (int k = 0; k < 4; k++) { sv[k] = 0; for (int j = 0; j < 4; j++) sv[k] = (sv[k] << 8) | a->ls[TAB + ixw * 16 + k * 4 + j]; printf(" %08X", sv[k]); }
                    u128 d = spu_fm(nk_u(_mm_set1_epi32((int)sv[0])), nk_u(_mm_set1_epi32((int)pl[0])));
                    d = spu_fma(nk_u(_mm_set1_epi32((int)sv[1])), nk_u(_mm_set1_epi32((int)pl[1])), d);
                    d = spu_fma(nk_u(_mm_set1_epi32((int)sv[2])), nk_u(_mm_set1_epi32((int)pl[2])), d);
                    d = spu_fa(d, nk_u(_mm_set1_epi32((int)pl[3])));
                    const u128 gt = spu_fcgt(d, nk_u(_mm_set1_epi32((int)sv[3])));
                    printf("\n  helpers: dot %08X  dot > w : %08X\n", d._u32[0], gt._u32[0]);
                }
                break;
            }
            bad++;
        }
        static const int obs[] = { 3, 7, 27, 29, 78 };
        for (int j = 0; j < 5; j++) for (int i = 0; i < 4; i++)
            if (a->gpr[obs[j]]._u32[i] != b->gpr[obs[j]]._u32[i]) {
                printf("REG MISMATCH trial %d r%d lane %d lifted %08X native %08X\n", t, obs[j], i, a->gpr[obs[j]]._u32[i], b->gpr[obs[j]]._u32[i]); bad++;
            }
        for (int r = 0; r < 128; r++) if (r < 2 || r == 4 || r == 5 || r == 6 || r == 8 || r >= 80)
            if (memcmp(&a->gpr[r], &b->gpr[r], 16) != 0) { printf("UNTOUCHED REG DIFF trial %d r%d\n", t, r); bad++; }
    }
    printf("trials done %u refused %u BAD %u   (refused: range %u diag %u pat %u wrap %u overlap %u big %u nan %u)\n", done, refused, bad,
           why[NKR_RANGE], why[NKR_DIAG], why[NKR_PAT], why[NKR_WRAP], why[NKR_OVERLAP], why[NKR_BIG], why[NKR_NAN]);

    /* chains (PORT_PVS_MEMO): a first call with r8 = 0 from a known site, then calls with r8 = -1 on the same list with other planes;
     * the kernel reuses the spheres read by the first call. Every call is compared with the lifted function. Now and then the chain
     * is broken the ways the game could break it (another list, an unknown site, spheres rewritten then a new first call), and
     * sometimes the spheres are rewritten under a call that must NOT reuse them (unknown site, or r8 = 0). */
    {
        static const uint32_t starts[] = { 0x90E0, 0x9128, 0x92D8, 0x9444, 0x9590 };
        unsigned cbad = 0, calls = 0, refused2 = 0;
        const unsigned hits0 = nk_pvs_memo_tl;
        for (int t = 0; t < trials / 4 && cbad < 8; t++) {
            const int wild = (t % 4) == 1;
            for (uint32_t s = 0; s < NS; s++) for (int k = 0; k < 4; k++) {
                const uint32_t v = word(wild, k == 3); st32(a->ls, TAB + s * 16 + k * 4, v); st32(b->ls, TAB + s * 16 + k * 4, v);
            }
            for (int j = 0; j < 20; j++) for (int k = 0; k < 4; k++) {
                const uint32_t v = word(wild && (t % 3 == 0), 0); st32(a->ls, PL + j * 16 + k * 4, v); st32(b->ls, PL + j * 16 + k * 4, v);
            }
            const int n = 1 + (int)(rnd() % 400), nq = (n + 3) >> 2;
            for (int g = 0; g < nq + 3; g++) for (int k = 0; k < 4; k++) {
                const uint32_t ix = rnd() % NS; st32(a->ls, IDX + g * 16 + k * 4, ix); st32(b->ls, IDX + g * 16 + k * 4, ix);
            }
            for (int g = 0; g < nq; g++) for (int k = 0; k < 4; k++) {
                const uint32_t o = rnd() % 5; st32(a->ls, OUT + g * 16 + k * 4, o); st32(b->ls, OUT + g * 16 + k * 4, o);
            }
            const uint32_t s0 = starts[rnd() % 5];
            const int len = 1 + (int)(rnd() % 12);
            for (int j = 0; j < len && cbad < 8; j++) {
                uint32_t site = j == 0 ? s0 : (s0 == 0x90E0 || s0 == 0x9128) ? 0x916Cu : s0;
                uint32_t mask = j == 0 ? 0u : 0xFFFFFFFFu, idx = IDX, cnt = (uint32_t)n;
                const int ev = (int)(rnd() % 24);
                if (ev == 0) site = 0x1234;                                       /* an unknown site: it reads its spheres */
                if (ev == 1) cnt = (uint32_t)(1 + rnd() % 400);                  /* another count */
                if (ev == 2) idx = IDX + 16;                                      /* another list */
                if (ev == 3 || ev == 4) {                                         /* spheres rewritten: the next call is a first call or an unknown site */
                    for (uint32_t s = 0; s < NS; s += 1 + rnd() % 7) for (int k = 0; k < 4; k++) {
                        const uint32_t v = word(0, k == 3); st32(a->ls, TAB + s * 16 + k * 4, v); st32(b->ls, TAB + s * 16 + k * 4, v);
                    }
                    if (ev == 3) mask = 0u; else site = 0x4321;
                }
                for (spu_context* c = a; c; c = (c == a ? b : 0)) {
                    memset(c->gpr, 0, sizeof c->gpr);
                    c->gpr[3]._u32[0] = PL + 16u * (uint32_t)j; c->gpr[4]._u32[0] = cnt; c->gpr[5]._u32[0] = TAB; c->gpr[6]._u32[0] = idx; c->gpr[7]._u32[0] = OUT;
                    for (int i = 0; i < 4; i++) c->gpr[8]._u32[i] = mask;
                    c->gpr[0]._u32[0] = site; c->gpr[1]._u32[0] = 0x3F000;
                }
                g_spu_trampoline_fn = 0;
                lifted_pvs_cull(a);
                nk_pvs_regs rg;
                const int rc = nk_pvs_core(b, b->ls, &rg);
                calls++;
                if (rc != NKR_OK) { refused2++; lifted_pvs_cull(b); }               /* what the wrapper does on a refusal */
                else nk_pvs_apply(b, &rg);
                if (memcmp(a->ls, b->ls, 0x40000) != 0) {
                    for (int i = 0; i < 0x40000; i++) if (a->ls[i] != b->ls[i]) {
                        printf("CHAIN LS DIFF trial %d call %d (site %04X mask %08X ev %d) at %05X lifted %02X native %02X\n", t, j, site, mask, ev, i, a->ls[i], b->ls[i]); break; }
                    cbad++;
                }
                static const int obs[] = { 3, 7, 27, 29, 78 };
                for (int q = 0; q < 5; q++) if (memcmp(&a->gpr[obs[q]], &b->gpr[obs[q]], 16) != 0) { printf("CHAIN REG DIFF trial %d call %d r%d\n", t, j, obs[q]); cbad++; }
            }
        }
        printf("chains: %u calls, %u reused the first call's spheres, %u refused, BAD %u\n", calls, nk_pvs_memo_tl - hits0, refused2, cbad);
        bad += cbad;
    }

    /* speed: a chain of 6 planes (the frustum stage) on n = 256 (64 groups), with and without the reuse */
    for (int memo = 1; memo >= 0; memo--) {
        const int n = 256, reps = 4000;
        nk_pvs_memo_v = memo; if (nk_pvs_memo) nk_pvs_memo->armed = 0; if (!memo) nk_pvs_memo = 0;
        for (uint32_t s = 0; s < NS; s++) for (int k = 0; k < 4; k++) {
            const uint32_t v = fbits(rf(-300.0f, 300.0f)); st32(a->ls, TAB + s * 16 + k * 4, v); st32(b->ls, TAB + s * 16 + k * 4, v);
        }
        for (int j = 0; j < 6; j++) for (int k = 0; k < 4; k++) { const uint32_t v = fbits(rf(-5.0f, 5.0f)); st32(a->ls, PL + j * 16 + k * 4, v); st32(b->ls, PL + j * 16 + k * 4, v); }
        for (int g = 0; g < 70; g++) for (int k = 0; k < 4; k++) { const uint32_t ix = rnd() % NS; st32(a->ls, IDX + g * 16 + k * 4, ix); st32(b->ls, IDX + g * 16 + k * 4, ix); }
        for (spu_context* c = a; c; c = (c == a ? b : 0)) {
            memset(c->gpr, 0, sizeof c->gpr);
            c->gpr[5]._u32[0] = TAB; c->gpr[6]._u32[0] = IDX; c->gpr[1]._u32[0] = 0x3F000;
        }
        clock_t t0 = clock();
        for (int i = 0; i < reps; i++) for (int j = 0; j < 6; j++) {
            a->gpr[3]._u32[0] = PL + 16u * (uint32_t)j; a->gpr[7]._u32[0] = OUT; a->gpr[4]._u32[0] = n;
            for (int q = 0; q < 4; q++) a->gpr[8]._u32[q] = j ? 0xFFFFFFFFu : 0u;
            lifted_pvs_cull(a);
        }
        clock_t t1 = clock();
        int rc_last = 0;
        for (int i = 0; i < reps; i++) for (int j = 0; j < 6; j++) {
            nk_pvs_regs rg;
            b->gpr[3]._u32[0] = PL + 16u * (uint32_t)j; b->gpr[7]._u32[0] = OUT; b->gpr[4]._u32[0] = n; b->gpr[0]._u32[0] = j ? 0x916Cu : 0x90E0u;
            for (int q = 0; q < 4; q++) b->gpr[8]._u32[q] = j ? 0xFFFFFFFFu : 0u;
            rc_last |= nk_pvs_core(b, b->ls, &rg);
        }
        clock_t t2 = clock();
        if (rc_last != NKR_OK) printf("chain speed run refused: %d\n", rc_last);
        const double q = (double)reps * 6.0 * 64.0;
        printf("chain of 6 planes, reuse %s: lifted %.1f ns/group, native %.1f ns/group (same counts: %s)\n", memo ? "on" : "off",
               1e9 * (double)(t1 - t0) / CLOCKS_PER_SEC / q, 1e9 * (double)(t2 - t1) / CLOCKS_PER_SEC / q, memcmp(a->ls + OUT, b->ls + OUT, 64 * 16) ? "NO" : "yes");
    }
    nk_pvs_memo_v = 1;

    /* speed: one call of n = 256 (64 groups) over the same data, many times */
    {
        const int n = 256, reps = 20000;
        for (uint32_t s = 0; s < NS; s++) for (int k = 0; k < 4; k++) {          /* clean data: the last trial's may be refused at once */
            const uint32_t v = fbits(rf(-300.0f, 300.0f)); st32(a->ls, TAB + s * 16 + k * 4, v); st32(b->ls, TAB + s * 16 + k * 4, v);
        }
        for (int k = 0; k < 4; k++) { const uint32_t v = fbits(rf(-5.0f, 5.0f)); st32(a->ls, PL + k * 4, v); st32(b->ls, PL + k * 4, v); }
        for (int g = 0; g < 70; g++) for (int k = 0; k < 4; k++) { const uint32_t ix = rnd() % NS; st32(a->ls, IDX + g * 16 + k * 4, ix); st32(b->ls, IDX + g * 16 + k * 4, ix); }
        for (spu_context* c = a; c; c = (c == a ? b : 0)) {
            memset(c->gpr, 0, sizeof c->gpr);
            c->gpr[3]._u32[0] = PL; c->gpr[4]._u32[0] = (uint32_t)n; c->gpr[5]._u32[0] = TAB; c->gpr[6]._u32[0] = IDX; c->gpr[7]._u32[0] = OUT;
        }
        clock_t t0 = clock();
        for (int i = 0; i < reps; i++) { a->gpr[3]._u32[0] = PL; a->gpr[7]._u32[0] = OUT; a->gpr[4]._u32[0] = n; lifted_pvs_cull(a); }
        clock_t t1 = clock();
        int rc_last = 0;
        for (int i = 0; i < reps; i++) { nk_pvs_regs rg; b->gpr[7]._u32[0] = OUT; b->gpr[4]._u32[0] = n; rc_last = nk_pvs_core(b, b->ls, &rg); }
        clock_t t2 = clock();
        if (rc_last != NKR_OK) printf("speed run refused: %d\n", rc_last);
        const double q = (double)reps * 64.0;
        printf("lifted %.1f ns/group, native %.1f ns/group (n = %d)\n", 1e9 * (double)(t1 - t0) / CLOCKS_PER_SEC / q, 1e9 * (double)(t2 - t1) / CLOCKS_PER_SEC / q, n);
    }
    return bad != 0;
}
