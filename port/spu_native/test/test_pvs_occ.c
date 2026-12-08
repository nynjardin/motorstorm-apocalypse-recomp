/* Kernel test: nk_occ_core (port/spu_native/spu_native.h, pvs_occ) against the lifted pvsjob function 0xA4C0 (the occlusion stage:
 * a list of objects x the occluder volumes), on random scenes: the whole LS and the count returned must be identical whenever the
 * kernel accepts the call, and the LS untouched when it refuses; then a speed figure.
 * Built by build_occ_test.bat (module flags: -O2 -mavx2 -mfma, SPU_FLOAT_FAST=1, SPU_FLOAT_XCMP=1, MXCSR RZ+FTZ+DAZ). */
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

#include "lifted_A4C0.inc"
#define LIFTED jobmod_3a4efdc828fc_e3E50_spu_func_0000A4C0
#include "spu_native.h"

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 20); }
static float rf(float lo, float hi) { return lo + (hi - lo) * ((rnd() & 0xFFFFFF) / 16777216.0f); }
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static void st32(uint8_t* ls, uint32_t a, uint32_t v) { ls[a] = (uint8_t)(v >> 24); ls[a + 1] = (uint8_t)(v >> 16); ls[a + 2] = (uint8_t)(v >> 8); ls[a + 3] = (uint8_t)v; }
static uint32_t ld32(const uint8_t* ls, uint32_t a) { return (uint32_t)ls[a] << 24 | (uint32_t)ls[a + 1] << 16 | (uint32_t)ls[a + 2] << 8 | ls[a + 3]; }

static spu_context* mk(void)
{
    spu_context* c = (spu_context*)_aligned_malloc(sizeof(spu_context), 64);
    memset(c, 0, sizeof *c);
    c->ls = c->ls_store;
    return c;
}

enum { P = 0x1000, A = 0x2000, IN = 0x3000, OUT = 0x5000, CTR = 0x7000, B = 0x8000, T = 0x20000, NI = 900 };

/* One random scene. Volumes are of three kinds: random planes (keeps nearly everything), a big box around the whole scene (hides
 * everything), a box around a part of it (hides the objects wholly inside: both paths and both outcomes). Objects are small boxes. */
static void scene(uint8_t* ls, int wild, int inplace, int big, uint32_t* n_out, uint32_t* m_out)
{
    memset(ls, 0, 0x40000);
    const uint32_t n = big ? 200 + rnd() % 600 : 1 + rnd() % 120;
    const uint32_t m = (rnd() % 8 == 0) ? 60 + rnd() % 80 : 1 + rnd() % 12;       /* more than 64: the volume index wraps */
    *n_out = n; *m_out = m;
    st32(ls, P + 0x00, n);
    st32(ls, P + 0x10, A); st32(ls, P + 0x14, B);
    st32(ls, P + 0x30, IN);
    st32(ls, P + 0x40, inplace ? IN : OUT);
    st32(ls, P + 0x80, CTR);
    st32(ls, P + 0xA0, m);
    st32(ls, A + 0x30, T);
    for (int g = 0; g < 2; g++) for (int p = 0; p < 64; p++) {
        const uint32_t rec = B + g * 0x4800 + p * 0x120;
        const int kind = rnd() % 8;              /* 0-3 random, 4 all-hiding, 5-7 partial box */
        uint32_t np = (rnd() % 3 == 0) ? (rnd() % 5) : (5 + rnd() % 8);            /* 0-4 planes: the path without the quick test */
        if (kind >= 4 && np < 6 && np > 4) np = 6;
        for (int k = 0; k < 17; k++) {
            float pl[4];
            if (kind < 4) { for (int j = 0; j < 3; j++) pl[j] = rf(-1.0f, 1.0f); pl[3] = rf(-20.0f, 20.0f); }
            else {
                const int ax = k % 3; const float s = (k / 3) % 2 ? -1.0f : 1.0f;
                const float half = (kind == 4) ? 1000.0f : rf(5.0f, 40.0f), c = (kind == 4) ? 0.0f : rf(-20.0f, 20.0f);
                pl[0] = pl[1] = pl[2] = 0.0f; pl[ax] = s; pl[3] = half - s * c;          /* s * (x - c) + half >= 0 */
            }
            for (int j = 0; j < 4; j++) {
                float v = pl[j];
                if (wild && rnd() % 200 == 0) v = 0.0f;
                st32(ls, rec + k * 16 + j * 4, fbits(v));
            }
        }
        st32(ls, rec + 0x110, np);
    }
    ls[B + 0x4A0C] = (uint8_t)(rnd() % 2);                                                   /* the record group */
    for (int i = 0; i < NI; i++) {
        float c[3], h[3];
        for (int j = 0; j < 3; j++) { c[j] = rf(-30.0f, 30.0f); h[j] = rf(0.1f, 4.0f); }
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
    nk_occ_tl tl; memset(&tl, 0, sizeof tl);
    for (int t = 0; t < trials && bad < 5; t++) {
        uint32_t n, m;
        const int wild = t % 4 == 3 ? 2 : (t % 4 != 0), inplace = (t / 4) % 2, big = (t / 8) % 4 == 0;
        const uint64_t save = rs;
        scene(a->ls, wild, inplace, big, &n, &m);
        rs = save; scene(b->ls, wild, inplace, big, &n, &m);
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
        uint32_t ret = 0xDEAD;
        const int rc = nk_occ_core(b, b->ls, &ret, &tl);
        if (rc != NKR_OK) {
            refused++;
            if (memcmp(b->ls, ref, 0x40000) != 0) { printf("REFUSED BUT WROTE trial %d (reason %d)\n", t, rc); bad++; }
            if (wild != 2) { printf("REFUSED an ordinary scene: trial %d reason %d (n %u m %u)\n", t, rc, n, m); bad++; }
            continue;
        }
        accepted++; objs += n; left += ret;
        if (memcmp(a->ls, b->ls, 0x40000) != 0) {
            for (int i = 0; i < 0x40000; i++) if (a->ls[i] != b->ls[i]) { printf("LS DIFF trial %d at %05X lifted %02X native %02X (n %u m %u inplace %d wild %d)\n", t, i, a->ls[i], b->ls[i], n, m, inplace, wild); break; }
            bad++;
        }
        for (int i = 0; i < 4; i++) if (a->gpr[3]._u32[i] != ret) { printf("R3 DIFF trial %d word %d lifted %u native %u (n %u m %u)\n", t, i, a->gpr[3]._u32[i], ret, n, m); bad++; break; }
    }
    printf("trials %d BAD %u | accepted %u refused %u | objects %llu, left after the stage %llu | volumes %llu (%llu with <= 4 planes), tests %llu, with all planes %llu\n",
           trials, bad, accepted, refused, objs, left, tl.passes, tl.small_vol, tl.pairs, tl.detail);

    /* speed: scenes of n = 600 objects, 12 volumes */
    for (int kind = 0; kind < 2; kind++) {
        uint32_t n, m;
        rs = 777 + kind; scene(a->ls, 0, 0, 1, &n, &m); rs = 777 + kind; scene(b->ls, 0, 0, 1, &n, &m);
        st32(a->ls, P, 600); st32(b->ls, P, 600); st32(a->ls, P + 0xA0, 12); st32(b->ls, P + 0xA0, 12);
        if (kind == 1) for (int p = 0; p < 64; p++) for (int g = 0; g < 2; g++) {               /* every volume with 3 planes: all the planes for every object */
            st32(a->ls, B + g * 0x4800 + p * 0x120 + 0x110, 3); st32(b->ls, B + g * 0x4800 + p * 0x120 + 0x110, 3); }
        const int reps = 4000;
        uint32_t ret = 0, lret = 0;
        memset(&tl, 0, sizeof tl);
        clock_t t0 = clock();
        for (int i = 0; i < reps; i++) {
            a->gpr[3]._u32[0] = P; a->gpr[1]._u32[0] = 0x3F000; a->steps = 1; a->host_depth = 1; LIFTED(a); lret = a->gpr[3]._u32[0];
        }
        clock_t t1 = clock();
        for (int i = 0; i < reps; i++) { b->gpr[3]._u32[0] = P; b->gpr[1]._u32[0] = 0x3F000; nk_occ_core(b, b->ls, &ret, &tl); }
        clock_t t2 = clock();
        const double pairs = (double)tl.pairs / reps;
        printf("%s: lifted %.0f ns/call, native %.0f ns/call, ratio %.1f | %.0f tests a call (%.0f with all planes): %.1f -> %.1f ns a test | left %u / %u\n",
               kind ? "3 planes a volume" : "mixed volumes",
               1e9 * (double)(t1 - t0) / CLOCKS_PER_SEC / reps, 1e9 * (double)(t2 - t1) / CLOCKS_PER_SEC / reps, (double)(t1 - t0) / (double)(t2 - t1),
               pairs, (double)tl.detail / reps, 1e9 * (double)(t1 - t0) / CLOCKS_PER_SEC / reps / pairs, 1e9 * (double)(t2 - t1) / CLOCKS_PER_SEC / reps / pairs, lret, ret);
    }
    (void)ld32;
    return bad != 0;
}
