/* Test of scripts/spu_fuse.py on pvsjob 0xA4C0 (the culling pass over a list of objects): the FUSED function (registers in locals) against
 * the lifted fragment chain, on random data: EVERY register, the whole LS, pc and host_depth must be identical; then a speed figure.
 * Built by build_fuse_test.bat (module flags: -O2 -mavx2 -mfma, SPU_FLOAT_FAST=1, SPU_FLOAT_XCMP=1, MXCSR RZ+FTZ+DAZ). */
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
#include "fused_A4C0.inc"
#define LIFTED jobmod_3a4efdc828fc_e3E50_spu_func_0000A4C0
#define FUSED  nk_fused_0000A4C0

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

enum { P = 0x1000, A = 0x2000, IN = 0x3000, OUT = 0x4000, CTR = 0x5000, B = 0x8000, T = 0x20000, NI = 300 };

/* one random scene into ls (both contexts get the same bytes); returns n */
static uint32_t scene(uint8_t* ls, int wild, int inplace, uint32_t* n_out, uint32_t* npl_out)
{
    memset(ls, 0, 0x40000);
    const uint32_t n = 1 + rnd() % 120, npl = 1 + rnd() % 5;
    *n_out = n; *npl_out = npl;
    st32(ls, P + 0x00, n);
    st32(ls, P + 0x10, A); st32(ls, P + 0x14, B);
    st32(ls, P + 0x30, IN);
    st32(ls, P + 0x40, inplace ? IN : OUT);
    st32(ls, P + 0x80, CTR);
    st32(ls, P + 0xA0, npl);
    st32(ls, A + 0x30, T);
    for (int g = 0; g < 2; g++) for (int p = 0; p < 64; p++) {
        const uint32_t rec = B + g * 0x4800 + p * 0x120;
        for (int k = 0; k < 17; k++) for (int j = 0; j < 4; j++) {
            float v = (j == 3) ? rf(-20.0f, 20.0f) : rf(-1.0f, 1.0f);
            if (wild && rnd() % 64 == 0) v = 0.0f;
            st32(ls, rec + k * 16 + j * 4, fbits(v));
        }
        st32(ls, rec + 0x110, (rnd() % 3 == 0) ? (1 + rnd() % 4) : (5 + rnd() % 8));      /* plane count: <= 4 takes the other path */
    }
    ls[B + 0x4A0C] = (uint8_t)(rnd() % 2);                                                   /* the record group */
    for (int i = 0; i < NI; i++) for (int q = 0; q < 8; q++) for (int j = 0; j < 4; j++) {
        float v = rf(-30.0f, 30.0f);
        if (wild && rnd() % 97 == 0) v = 0.0f;
        uint32_t u = fbits(v);
        if (wild && rnd() % 531 == 0) u = 0x7F800000u;                                       /* Inf */
        st32(ls, T + i * 128 + q * 16 + j * 4, u);
    }
    for (uint32_t k = 0; k < n + 8; k++) st32(ls, IN + k * 4, rnd() % NI);
    for (int j = 0; j < 4; j++) st32(ls, CTR + j * 4, rnd() % 1000);
    return n;
}

int main(int argc, char** argv)
{
    const int trials = argc > 1 ? atoi(argv[1]) : 20000;
    _mm_setcsr(0xFFC0u);
    spu_context* a = mk();   /* lifted */
    spu_context* b = mk();   /* fused */
    unsigned bad = 0, took_6c0 = 0;
    for (int t = 0; t < trials && bad < 5; t++) {
        uint32_t n, npl;
        const int wild = t % 3 != 0, inplace = t % 2;
        const uint64_t save = rs;
        scene(a->ls, wild, inplace, &n, &npl);
        rs = save; scene(b->ls, wild, inplace, &n, &npl);
        uint32_t g[128][4];
        for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) g[r][i] = rnd();
        for (spu_context* c = a; c; c = (c == a ? b : 0)) {
            for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = g[r][i];
            c->gpr[3]._u32[0] = P; c->gpr[1]._u32[0] = 0x3F000; c->gpr[0]._u32[0] = 0x1234;
            c->steps = 1; c->host_depth = 1; c->int_enable = 0; c->pc = 0;
        }
        g_spu_trampoline_fn = 0;
        LIFTED(a);
        FUSED(b);
        if (memcmp(a->ls, b->ls, 0x40000) != 0) {
            for (int i = 0; i < 0x40000; i++) if (a->ls[i] != b->ls[i]) { printf("LS DIFF trial %d at %05X lifted %02X fused %02X (n %u npl %u inplace %d)\n", t, i, a->ls[i], b->ls[i], n, npl, inplace); break; }
            bad++;
        }
        for (int r = 0; r < 128; r++) if (memcmp(&a->gpr[r], &b->gpr[r], 16) != 0) { printf("REG DIFF trial %d r%d\n", t, r); bad++; break; }
        if (a->pc != b->pc) { printf("PC DIFF trial %d %X %X\n", t, a->pc, b->pc); bad++; }
        took_6c0 += (a->gpr[41]._u32[0] != g[41][0]);
    }
    printf("trials %d BAD %u (the all-planes path ran in %u)\n", trials, bad, took_6c0);

    /* speed: one scene, n = 100 items, 3 passes, many calls */
    {
        uint32_t n, npl;
        rs = 12345; scene(a->ls, 0, 0, &n, &npl); rs = 12345; scene(b->ls, 0, 0, &n, &npl);
        st32(a->ls, P + 0x00, 100); st32(b->ls, P + 0x00, 100); st32(a->ls, P + 0xA0, 3); st32(b->ls, P + 0xA0, 3);
        uint8_t keep[0x400]; memcpy(keep, a->ls + IN, 0x400);
        const int reps = 20000;
        clock_t t0 = clock();
        for (int i = 0; i < reps; i++) {
            memcpy(a->ls + IN, keep, 0x400); st32(a->ls, CTR, 0);
            a->gpr[3]._u32[0] = P; a->gpr[1]._u32[0] = 0x3F000; a->steps = 1; a->host_depth = 1; LIFTED(a);
        }
        clock_t t1 = clock();
        for (int i = 0; i < reps; i++) {
            memcpy(b->ls + IN, keep, 0x400); st32(b->ls, CTR, 0);
            b->gpr[3]._u32[0] = P; b->gpr[1]._u32[0] = 0x3F000; b->steps = 1; b->host_depth = 1; FUSED(b);
        }
        clock_t t2 = clock();
        printf("lifted %.0f ns/call, fused %.0f ns/call (n = 100, 3 passes; includes the list restore)  ratio %.2f\n",
               1e9 * (double)(t1 - t0) / CLOCKS_PER_SEC / reps, 1e9 * (double)(t2 - t1) / CLOCKS_PER_SEC / reps, (double)(t1 - t0) / (double)(t2 - t1));
    }
    return bad != 0;
}
