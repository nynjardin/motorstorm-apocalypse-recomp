/* Kernel test: nk_vol_core (port/spu_native/spu_native.h, pvs_vol) against the lifted pvsjob function 0x9A28 (a list of boxes x
 * a set of volumes: a box wholly inside one volume is dropped), on random scenes: the whole LS and the 4 words of r3 must be
 * identical whenever the kernel accepts the call, and the LS untouched when it refuses; then a speed figure.
 * Built by build_vol_test.bat (module flags: -O2 -mavx2 -mfma, SPU_FLOAT_FAST=1, SPU_FLOAT_XCMP=1, MXCSR RZ+FTZ+DAZ). */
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
void spu_indirect_branch(spu_context* c) { (void)c; }
void spu_ls_watch_slow(uint32_t lsa, int is_write, const uint8_t* p, uint32_t pc, uint32_t lr) { (void)lsa; (void)is_write; (void)p; (void)pc; (void)lr; }

#include "lifted_9A28.inc"
#define LIFTED jobmod_3a4efdc828fc_e3E50_spu_func_00009A28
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

enum { P = 0x1000, A = 0x2000, IN = 0x3000, OUT = 0x5000, CTR = 0x7000, W = 0x8000, VOLS = W + 0x900, T = 0x20000, NI = 900, NV = 128 };

/* One random scene. Volumes: planes n.x + w <= 0 inside. Kinds: random planes (holds next to nothing), a huge box (holds everything),
 * a box around a part of the scene (holds the objects wholly inside), no plane at all (holds everything). Objects are small boxes. */
static void scene(uint8_t* ls, int wild, int inplace, int big, int hiding, uint32_t* n_out, uint32_t* m_out)
{
    memset(ls, 0, 0x40000);
    const uint32_t n = big ? 200 + rnd() % 600 : 1 + rnd() % 120;
    const uint32_t m = (rnd() % 16 == 0) ? 0 : (rnd() % 8 == 0) ? 60 + rnd() % 60 : 1 + rnd() % 40;
    *n_out = n; *m_out = m;
    for (int j = 0; j < 4; j++) st32(ls, P + j * 4, rnd());                                 /* words 1-3 of the count's quadword: anything */
    st32(ls, P + 0x00, n);
    st32(ls, P + 0x10, A);
    st32(ls, P + 0x30, IN);
    st32(ls, P + 0x40, inplace ? IN : OUT);
    st32(ls, P + 0x80, CTR);
    st32(ls, P + 0x90, W);
    st32(ls, P + 0xC0, m);
    st32(ls, A + 0x30, T);
    for (int p = 0; p < NV; p++) {
        const uint32_t rec = VOLS + p * 0x120;
        const int r = rnd() % 64;
        const int kind = hiding ? (r < 1 ? 4 : r < 3 ? 6 : r < 30 ? 5 : 0) : (r < 20 ? 5 : 0);      /* 0 random, 4 huge box, 5 partial box, 6 no plane */
        uint32_t np = kind == 6 ? 0 : kind == 0 ? 1 + rnd() % 17 : 6 + rnd() % 3;
        for (int k = 0; k < 17; k++) {
            float pl[4];
            if (kind == 0) { for (int j = 0; j < 3; j++) pl[j] = rf(-1.0f, 1.0f); pl[3] = rf(-20.0f, 20.0f); }
            else {
                const int ax = k % 3; const float s = (k / 3) % 2 ? -1.0f : 1.0f;
                const float half = (kind == 4) ? 1000.0f : rf(4.0f, 40.0f), c = (kind == 4) ? 0.0f : rf(-25.0f, 25.0f);
                pl[0] = pl[1] = pl[2] = 0.0f; pl[ax] = s; pl[3] = -(half + s * c);          /* s * (x - c) - half <= 0 */
            }
            for (int j = 0; j < 4; j++) {
                float v = pl[j];
                if (wild && rnd() % 200 == 0) v = 0.0f;
                uint32_t u = fbits(v);
                if (wild == 2 && rnd() % 20011 == 0) u = 0x7FFFFFFFu;                        /* "infinitely far": refused */
                st32(ls, rec + k * 16 + j * 4, u);
            }
        }
        st32(ls, rec + 0x110, np);
        for (int j = 1; j < 4; j++) st32(ls, rec + 0x110 + j * 4, rnd() % 3 == 0 ? rnd() : rnd() % 20);     /* what words 1-3 of r3 depend on */
    }
    for (int i = 0; i < NI; i++) {
        float c[3], h[3];
        for (int j = 0; j < 3; j++) { c[j] = rf(-30.0f, 30.0f); h[j] = rf(0.1f, 3.0f); }
        for (int q = 0; q < 8; q++) for (int j = 0; j < 4; j++) {
            float v = (j == 3) ? 1.0f : c[j] + ((q >> j & 1) ? h[j] : -h[j]);
            if (wild && rnd() % 197 == 0) v = 0.0f;
            uint32_t u = fbits(v);
            if (wild && rnd() % 301 == 0) u = (rnd() & 0x007FFFFFu) | ((rnd() & 1u) << 31);    /* denormal */
            if (wild == 2 && rnd() % 9001 == 0) u = 0x7F800000u;                             /* Inf: refused */
            if (wild == 2 && rnd() % 9001 == 0) u = 0x7FC01234u;                             /* NaN: refused */
            if (wild == 2 && rnd() % 9001 == 0) u = fbits(3.0e30f);                          /* huge: refused */
            st32(ls, T + i * 128 + q * 16 + j * 4, u);
        }
    }
    for (uint32_t k = 0; k < n + 8; k++) st32(ls, IN + k * 4, rnd() % NI);
    for (uint32_t k = 0; k < n + 8; k++) st32(ls, OUT + k * 4, rnd());
    for (int j = 0; j < 4; j++) st32(ls, CTR + j * 4, rnd() % 1000);
}

int main(int argc, char** argv)
{
    const int trials = argc > 1 ? atoi(argv[1]) : 20000;
    _mm_setcsr(0xFFC0u);
    g_spu_ls_rdiag = 0; g_spu_ls_wdiag = 0;
    spu_context* a = mk();   /* lifted */
    spu_context* b = mk();   /* native */
    uint8_t* ref = (uint8_t*)malloc(0x40000);
    unsigned bad = 0, refused = 0, accepted = 0;
    unsigned long long left = 0, objs = 0;
    nk_vol_tl tl; memset(&tl, 0, sizeof tl);
    for (int t = 0; t < trials && bad < 5; t++) {
        uint32_t n, m;
        const int wild = t % 4 == 3 ? 2 : (t % 4 != 0), inplace = (t / 4) % 2, big = (t / 8) % 4 == 0, hiding = (t / 32) % 2;
        const uint64_t save = rs;
        scene(a->ls, wild, inplace, big, hiding, &n, &m);
        rs = save; scene(b->ls, wild, inplace, big, hiding, &n, &m);
        memcpy(ref, b->ls, 0x40000);
        uint32_t g[128][4];
        for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) g[r][i] = rnd();
        for (spu_context* c = a; c; c = (c == a ? b : 0)) {
            for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = g[r][i];
            c->gpr[3]._u32[0] = P; c->gpr[1]._u32[0] = 0x3F000; c->gpr[0]._u32[0] = 0x1234;
            c->steps = 1; c->host_depth = 1; c->int_enable = 0; c->pc = 0;
        }
        g_spu_trampoline_fn = 0;
        LIFTED(a);
        uint32_t ret[4] = { 0xDEAD, 0xDEAD, 0xDEAD, 0xDEAD };
        const int rc = nk_vol_core(b, b->ls, ret, &tl);
        if (rc != NKR_OK) {
            refused++;
            if (memcmp(b->ls, ref, 0x40000) != 0) { printf("REFUSED BUT WROTE trial %d (reason %d)\n", t, rc); bad++; }
            if (wild != 2) { printf("REFUSED an ordinary scene: trial %d reason %d (n %u m %u)\n", t, rc, n, m); bad++; }
            continue;
        }
        accepted++; objs += n; left += ret[0];
        if (memcmp(a->ls, b->ls, 0x40000) != 0) {
            for (int i = 0; i < 0x40000; i++) if (a->ls[i] != b->ls[i]) { printf("LS DIFF trial %d at %05X lifted %02X native %02X (n %u m %u inplace %d wild %d)\n", t, i, a->ls[i], b->ls[i], n, m, inplace, wild); break; }
            bad++;
        }
        for (int i = 0; i < 4; i++) if (a->gpr[3]._u32[i] != ret[i]) { printf("R3 DIFF trial %d word %d lifted %08X native %08X (n %u m %u)\n", t, i, a->gpr[3]._u32[i], ret[i], n, m); bad++; break; }
        for (int r = 80; r < 128; r++) if (memcmp(&a->gpr[r], g[r], 16) != 0) { printf("lifted changed r%d (trial %d)\n", r, t); bad++; break; }
        if (a->gpr[0]._u32[0] != 0x1234 || a->gpr[1]._u32[0] != 0x3F000) { printf("lifted changed r0 / r1 (trial %d)\n", t); bad++; }
    }
    printf("trials %d BAD %u | accepted %u refused %u | objects %llu, kept %llu, dropped %llu | object x volume tests %llu\n",
           trials, bad, accepted, refused, objs, left, tl.dropped, tl.vols);

    /* speed: 600 objects, 38 volumes, few objects hidden (the game's usual case) and many */
    for (int kind = 0; kind < 2; kind++) {
        uint32_t n, m;
        rs = 777 + kind; scene(a->ls, 0, 0, 1, kind, &n, &m); rs = 777 + kind; scene(b->ls, 0, 0, 1, kind, &n, &m);
        st32(a->ls, P, 600); st32(b->ls, P, 600); st32(a->ls, P + 0xC0, 38); st32(b->ls, P + 0xC0, 38);
        const int reps = 2000;
        uint32_t ret[4] = { 0, 0, 0, 0 }, lret = 0;
        memset(&tl, 0, sizeof tl);
        clock_t t0 = clock();
        for (int i = 0; i < reps; i++) {
            a->gpr[3]._u32[0] = P; a->gpr[1]._u32[0] = 0x3F000; a->steps = 1; a->host_depth = 1; LIFTED(a); lret = a->gpr[3]._u32[0];
        }
        clock_t t1 = clock();
        for (int i = 0; i < reps; i++) { b->gpr[3]._u32[0] = P; b->gpr[1]._u32[0] = 0x3F000; nk_vol_core(b, b->ls, ret, &tl); }
        clock_t t2 = clock();
        const double pairs = (double)tl.vols / reps;
        printf("%s: lifted %.0f ns/call, native %.0f ns/call, ratio %.1f | %.0f object x volume tests a call: %.1f -> %.1f ns a test | kept %u / %u of 600\n",
               kind ? "many hidden" : "few hidden",
               1e9 * (double)(t1 - t0) / CLOCKS_PER_SEC / reps, 1e9 * (double)(t2 - t1) / CLOCKS_PER_SEC / reps, (double)(t1 - t0) / (double)(t2 - t1),
               pairs, 1e9 * (double)(t1 - t0) / CLOCKS_PER_SEC / reps / pairs, 1e9 * (double)(t2 - t1) / CLOCKS_PER_SEC / reps / pairs, lret, ret[0]);
    }
    return bad != 0;
}
