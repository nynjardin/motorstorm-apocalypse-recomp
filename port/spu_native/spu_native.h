/* MotorStorm port -- native replacements for hot lifted SPU functions (PORT_SPU_NATIVE).
 *
 * Included at the top of a lifted job module (port/spu/jobmod_*\spu_recomp.c) by scripts/patch_spu_native.py, AFTER
 * spu_recomp.h and spu_helpers.h: the kernels below are compiled in the module's own translation unit, so they get the
 * module's flags and definitions (-mavx2 -mfma, SPU_FLOAT_FAST, SPU_FLOAT_XCMP) and use the runtime's own spu_fm / spu_fma /
 * spu_fa / spu_fcgt helpers: the arithmetic is the lifted code's, by construction, whatever the float mode.
 *
 * What a kernel is: the same function as the lifted one (same inputs from the register file and LS, same LS writes), but written
 * as a plain loop on locals instead of ~100 `ctx->gpr[]` slots (a union clang cannot keep in registers) -- docs/journal/2026-11-29.md
 * "19 h-20 h". The registers a lifted function leaves behind are NOT all reproduced: r2-r79 are volatile in the SPU ABI, and
 * only the ones listed in each kernel are set (they are the ones whose final value is observable, see the kernel).
 *
 * PORT_SPU_NATIVE = 0 off | 1 on (default) | 2 compare: every call runs the native kernel on a copy of the output, then the lifted
 *   function for real, and reports any difference (output bytes, observable registers) on stderr as "[spu-native] MISMATCH".
 * Kernels refuse (return "not handled", the lifted function runs) whenever one of their assumptions does not hold:
 * counted in the "[spu-native]" lines (every 16384 calls and at exit).
 */
#pragma once
#include <immintrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if !defined(__AVX2__) || !defined(__FMA__) || !SPU__FLOAT_FAST
#define SPU_NATIVE_OK 0      /* only the fast float modes are reproduced here (the exact emulation has its own paths) */
#else
#define SPU_NATIVE_OK 1
#endif

enum { NKR_OK = 0, NKR_OFF, NKR_RANGE, NKR_DIAG, NKR_PAT, NKR_WRAP, NKR_OVERLAP, NKR_BIG, NKR_NAN, NKR_COUNT };

typedef struct {
    unsigned calls, native, cmp_ok, cmp_bad, cmp_skipped;
    unsigned reason[NKR_COUNT];
    unsigned long long quads;
    unsigned long long ticks_native, ticks_lifted, timed_calls, timed_quads;   /* mode 2: TSC ticks of the kernel and of the lifted function on the same calls */
} nk_stats;

static int nk_mode_v = -1;
static inline int nk_mode(void)
{
    if (__builtin_expect(nk_mode_v < 0, 0)) {
        const char* e = getenv("PORT_SPU_NATIVE");
        nk_mode_v = SPU_NATIVE_OK ? (e ? atoi(e) : 1) : 0;      /* on by default: PORT_SPU_NATIVE=0 is the kill switch */
    }
    return nk_mode_v;
}

#define NK_ADD(c, n) __atomic_fetch_add(&(c), (n), __ATOMIC_RELAXED)

static void nk_print_stats(const char* name, const nk_stats* s)
{
    fprintf(stderr, "[spu-native] t=%.1fs %s: calls %u native %u quads %llu | compare ok %u BAD %u skipped %u | fallback range %u diag %u pat %u wrap %u overlap %u big %u nan %u\n",
            (double)clock() / CLOCKS_PER_SEC, name, s->calls, s->native, s->quads, s->cmp_ok, s->cmp_bad, s->cmp_skipped,
            s->reason[NKR_RANGE], s->reason[NKR_DIAG], s->reason[NKR_PAT], s->reason[NKR_WRAP], s->reason[NKR_OVERLAP], s->reason[NKR_BIG], s->reason[NKR_NAN]);
    if (s->timed_calls)
        fprintf(stderr, "[spu-native]   timed (TSC ticks, ~3 GHz): %llu calls, %.1f groups a call | native %.0f ticks a call (%.1f a group) | lifted %.0f ticks a call (%.1f a group)\n",
                s->timed_calls, (double)s->timed_quads / (double)s->timed_calls,
                (double)s->ticks_native / (double)s->timed_calls, (double)s->ticks_native / (double)s->timed_quads,
                (double)s->ticks_lifted / (double)s->timed_calls, (double)s->ticks_lifted / (double)s->timed_quads);
    fflush(stderr);
}

static inline __m128i nk_bswap_mask(void) { return _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); }
/* spu_ls_read128 / spu_ls_write128 without the diagnostics gate: 16 bytes at a 16-byte aligned address, words byte-swapped */
static inline __m128i nk_ldi(const uint8_t* ls, uint32_t lsa)
{
    return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + (lsa & SPU_LS_MASK & ~0xFu))), nk_bswap_mask());
}
static inline void nk_sti(uint8_t* ls, uint32_t lsa, __m128i v)
{
    _mm_storeu_si128((__m128i*)(ls + (lsa & SPU_LS_MASK & ~0xFu)), _mm_shuffle_epi8(v, nk_bswap_mask()));
}
static inline u128 nk_u(__m128i v) { u128 r; memcpy(&r, &v, 16); return r; }
static inline __m128i nk_x(u128 v) { __m128i r; memcpy(&r, &v, 16); return r; }

/* ===================================================================================================================
 * Fused regions (scripts/spu_fuse.py, kind 'fuse' of scripts/patch_spu_native.py): a hot lifted function (all the fragments reachable
 * from it by SPU_DIRECT) rewritten as ONE C function with the registers in locals, the same operations in the same order. Nothing to
 * write by hand here, only this wrapper:
 *   mode 1: the fused function (the lifted one when an event is pending at entry: the fused one takes no interrupt between fragments)
 *   mode 2: compare: run the fused function on a COPY of the context (registers and the whole LS), the lifted one for real, then
 *           compare every register, the whole LS, pc and the trampoline target: "[spu-native] MISMATCH fuse <name>" on any difference
 *           (the first PORT_SPU_FUSE_CMP calls, default 20000; then the lifted function alone).
 * =================================================================================================================== */
typedef void (*nkf_fn)(spu_context*);
typedef struct { unsigned calls, fused, events, cmp_ok, cmp_bad; } nkf_stats;
typedef struct { spu_context* copy; uint8_t* ls; } nkf_scratch;
static _Thread_local nkf_scratch nkf_sc;

static int nkf_cmp_limit_v = -1;
static inline int nkf_cmp_limit(void)
{
    if (nkf_cmp_limit_v < 0) { const char* e = getenv("PORT_SPU_FUSE_CMP"); nkf_cmp_limit_v = e ? atoi(e) : 20000; }
    return nkf_cmp_limit_v;
}

static int nkf_on_v = -1;
static __attribute__((noinline)) void nkf_run(spu_context* ctx, nkf_fn lifted, nkf_fn fused, nkf_stats* st, const char* name)
{
    const int mode = nk_mode();
    if (__builtin_expect(nkf_on_v < 0, 0)) { const char* e = getenv("PORT_SPU_FUSE"); nkf_on_v = (e && e[0] == '0') ? 0 : 1; }   /* PORT_SPU_FUSE=0: the fused kernels off, the hand-written ones stay */
    if (!nkf_on_v) { lifted(ctx); return; }
    if (__builtin_expect(ctx->int_enable && (ctx->event_status & ctx->event_mask), 0)) {   /* an event is pending: the lifted fragments take it */
        NK_ADD(st->events, 1);
        lifted(ctx);
        return;
    }
    if (mode == 1) { fused(ctx); return; }
    const unsigned n = NK_ADD(st->calls, 1) + 1;
    if ((int)n > nkf_cmp_limit()) { lifted(ctx); return; }
    if (!nkf_sc.copy) { nkf_sc.copy = (spu_context*)malloc(sizeof(spu_context)); nkf_sc.ls = (uint8_t*)malloc(SPU_LS_SIZE); }
    spu_context* S = nkf_sc.copy;
    memcpy(S, ctx, sizeof(spu_context));
    if (ctx->ls == ctx->ls_store) S->ls = S->ls_store; else { memcpy(nkf_sc.ls, ctx->ls, SPU_LS_SIZE); S->ls = nkf_sc.ls; }
    void (*const tramp0)(spu_context*) = g_spu_trampoline_fn;
    fused(S);
    void (*const tramp_f)(spu_context*) = g_spu_trampoline_fn;
    g_spu_trampoline_fn = tramp0;
    lifted(ctx);
    int bad = 0;
    if (g_spu_trampoline_fn != tramp_f || ctx->pc != S->pc) bad = 1;
    for (int r = 0; r < 128 && !bad; r++) if (memcmp(&ctx->gpr[r], &S->gpr[r], 16) != 0) { bad = 1; fprintf(stderr, "[spu-native] MISMATCH fuse %s: r%d\n", name, r); }
    if (!bad && memcmp(ctx->ls, S->ls, SPU_LS_SIZE) != 0) {
        bad = 1;
        for (uint32_t i = 0; i < SPU_LS_SIZE; i++) if (ctx->ls[i] != S->ls[i]) { fprintf(stderr, "[spu-native] MISMATCH fuse %s: LS %05X lifted %02X fused %02X\n", name, i, ctx->ls[i], S->ls[i]); break; }
    }
    if (bad) { if (NK_ADD(st->cmp_bad, 1) < 8) fprintf(stderr, "[spu-native] MISMATCH fuse %s (call %u)\n", name, n); }
    else NK_ADD(st->cmp_ok, 1);
    if (n == (unsigned)nkf_cmp_limit() || (n & 0xFFFFu) == 0)
        fprintf(stderr, "[spu-native] fuse %s: compare ok %u BAD %u of %u calls (events %u)\n", name, st->cmp_ok, st->cmp_bad, n, st->events);
}

/* ===================================================================================================================
 * pvs_cull: pvsjob (image 221, jobmod_3a4efdc828fc_e3E50) function 0x7BD8, the module's hot loop (31 % of its time).
 *
 *   r3 = plane (x, y, z, w) at LS r3;  r4 = n;  r5 = base of a table of 16-byte bounding spheres (x, y, z, radius);
 *   r6 = list of u32 indices (4 per quadword; entry i of a group addresses r5 + 16 * index);  r7 = output (one u32 per object,
 *   4 per quadword);  r8.x = mask.  For each group of 4 objects of ceil(n / 4) groups:
 *       d = fa(fma(fma(fm(xs, plane.x), ys, plane.y), zs, plane.z), plane.w)        (zs.. = the 4 spheres' components)
 *       out = (out & mask) + (d > radius ? 1 : 0)                                    per lane
 *   i.e. the plane test of a culling pass; the output counts the planes an object is outside of (mask = 0 for the first plane).
 *   The lifted loop is software pipelined (it reads the indices two groups ahead and gathers spheres two groups ahead), the
 *   native one is a plain loop: the same unless an output group overlaps what is read ahead (refused: NKR_OVERLAP for the index
 *   list and the plane; the sphere table is the module's data and is never an output).
 *   Registers left behind that matter: r3 (= r4 + 3), r7 (+ 16 per group), r27 (counter), r29 (r6 + 32 + 16 per group), r78
 *   (= r6 + 16); the callers (six sites, all r2-r79 rewritten before use, r80+ untouched) read nothing else.
 *   The shuffle constants at LS 0xB850..0xB8CF are the module's data: they are checked against the transposition this kernel
 *   assumes at every call (128 bytes), anything else runs the lifted function.
 * =================================================================================================================== */
#define NK_PVS_PAT 0xB850u
static const uint8_t nk_pvs_pat[128] = {
    /* B850 splat w3 */ 0x0c, 0x0d, 0x0e, 0x0f, 0x0c, 0x0d, 0x0e, 0x0f, 0x0c, 0x0d, 0x0e, 0x0f, 0x0c, 0x0d, 0x0e, 0x0f,
    /* B860 a.z a.w b.z b.w */ 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
    /* B870 splat w2 */ 0x08, 0x09, 0x0a, 0x0b, 0x08, 0x09, 0x0a, 0x0b, 0x08, 0x09, 0x0a, 0x0b, 0x08, 0x09, 0x0a, 0x0b,
    /* B880 a.y a.w b.y b.w */ 0x04, 0x05, 0x06, 0x07, 0x0c, 0x0d, 0x0e, 0x0f, 0x14, 0x15, 0x16, 0x17, 0x1c, 0x1d, 0x1e, 0x1f,
    /* B890 splat w1 */ 0x04, 0x05, 0x06, 0x07, 0x04, 0x05, 0x06, 0x07, 0x04, 0x05, 0x06, 0x07, 0x04, 0x05, 0x06, 0x07,
    /* B8A0 a.x a.z b.x b.z */ 0x00, 0x01, 0x02, 0x03, 0x08, 0x09, 0x0a, 0x0b, 0x10, 0x11, 0x12, 0x13, 0x18, 0x19, 0x1a, 0x1b,
    /* B8B0 a.x a.y b.x b.y */ 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
    /* B8C0 splat w0 */ 0x00, 0x01, 0x02, 0x03, 0x00, 0x01, 0x02, 0x03, 0x00, 0x01, 0x02, 0x03, 0x00, 0x01, 0x02, 0x03,
};

#define NK_PVS_MAXQ 1024        /* groups a call may have (4096 objects; the outputs are copied to the stack to be put back on a refusal); more runs the lifted function */
typedef struct { uint32_t r3[4], r7[4], r27[4], r29[4], r78[4]; int32_t nq; } nk_pvs_regs;

/* mode 1 counts on the host thread and adds to the shared totals every 4096 calls: a shared atomic per call, 25 000 calls a frame from
 * 5 lane threads, is a cache line bouncing between cores (it would eat the gain) */
typedef struct { unsigned calls, native; unsigned long long quads; } nk_tl;
static __attribute__((noinline)) void nk_flush(nk_stats* s, nk_tl* t, const char* name)
{
    const unsigned before = NK_ADD(s->calls, t->calls);
    NK_ADD(s->native, t->native); NK_ADD(s->quads, t->quads);
    if (((before + t->calls) >> 20) != (before >> 20)) nk_print_stats(name, s);
    t->calls = t->native = 0; t->quads = 0;
}
static nk_stats nk_pvs_st;
static _Thread_local nk_tl nk_pvs_tl;
static int nk_pvs_atexit;
static void nk_pvs_exit(void) { nk_print_stats("pvs_cull", &nk_pvs_st); }

static inline int nk_pvs_pat_ok(const uint8_t* ls)
{
#define NK_X(i) _mm256_xor_si256(_mm256_loadu_si256((const __m256i*)(ls + NK_PVS_PAT) + (i)), _mm256_loadu_si256((const __m256i*)nk_pvs_pat + (i)))
    const __m256i x = _mm256_or_si256(_mm256_or_si256(NK_X(0), NK_X(1)), _mm256_or_si256(NK_X(2), NK_X(3)));
#undef NK_X
    return _mm256_testz_si256(x, x);
}

/* Runs the kernel on the LS; fills `rg` with the registers to set. Returns NKR_OK or the reason it refused (nothing written). */
static __attribute__((noinline)) int nk_pvs_core(const spu_context* ctx, uint8_t* ls, nk_pvs_regs* rg)
{
    const int32_t nq = (int32_t)(ctx->gpr[4]._u32[0] + 3u) >> 2;
    if (nq < 1 || nq > 16384) return NKR_RANGE;
    if (nq > NK_PVS_MAXQ) return NKR_BIG;
    if (g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0) return NKR_DIAG;   /* LS watches armed (or not yet settled): the lifted code runs them */
    if (!nk_pvs_pat_ok(ls)) return NKR_PAT;
    const uint32_t pa = ctx->gpr[3]._u32[0], r5 = ctx->gpr[5]._u32[0], r6 = ctx->gpr[6]._u32[0], r7 = ctx->gpr[7]._u32[0];
    const uint32_t M = SPU_LS_MASK & ~0xFu, SZ = SPU_LS_MASK + 1u;
    const uint32_t o0 = r7 & M, olen = (uint32_t)nq * 16u, i0 = r6 & M, ilen = ((uint32_t)nq + 2u) * 16u, p0 = pa & M;
    if (o0 + olen > SZ || i0 + ilen > SZ) return NKR_WRAP;
    if ((o0 < i0 + ilen && i0 < o0 + olen) || (o0 < p0 + 16u && p0 < o0 + olen)) return NKR_OVERLAP;

    const u128 pl = nk_u(nk_ldi(ls, pa));
    const u128 PX = nk_u(_mm_shuffle_epi32(nk_x(pl), 0x00)), PY = nk_u(_mm_shuffle_epi32(nk_x(pl), 0x55)),
               PZ = nk_u(_mm_shuffle_epi32(nk_x(pl), 0xAA)), PW = nk_u(_mm_shuffle_epi32(nk_x(pl), 0xFF));
    const __m128i msk = _mm_set1_epi32((int)ctx->gpr[8]._u32[0]);
    const u128 MS = nk_u(msk), ONE = nk_u(_mm_set1_epi32(1));
    uint8_t* const save = (uint8_t*)__builtin_alloca(olen);        /* the outputs as they were, to put back on a refusal */
    memcpy(save, ls + o0, olen);
    __m128 nan_acc = _mm_setzero_ps();                             /* lanes where a distance came out NaN */
    const uint8_t* ip = ls + i0;
    for (int32_t k = 0; k < nq; k++, ip += 16) {
        uint32_t w0, w1, w2, w3;                                   /* the 4 indices (big-endian words of the list) */
        memcpy(&w0, ip, 4); memcpy(&w1, ip + 4, 4); memcpy(&w2, ip + 8, 4); memcpy(&w3, ip + 12, 4);
        __m128 v0 = _mm_castsi128_ps(nk_ldi(ls, r5 + (__builtin_bswap32(w0) << 4)));
        __m128 v1 = _mm_castsi128_ps(nk_ldi(ls, r5 + (__builtin_bswap32(w1) << 4)));
        __m128 v2 = _mm_castsi128_ps(nk_ldi(ls, r5 + (__builtin_bswap32(w2) << 4)));
        __m128 v3 = _mm_castsi128_ps(nk_ldi(ls, r5 + (__builtin_bswap32(w3) << 4)));
        _MM_TRANSPOSE4_PS(v0, v1, v2, v3);                          /* v0..v3 = xs, ys, zs, ws */
        u128 t = spu_fm(nk_u(_mm_castps_si128(v0)), PX);
        t = spu_fma(nk_u(_mm_castps_si128(v1)), PY, t);
        t = spu_fma(nk_u(_mm_castps_si128(v2)), PZ, t);
        const u128 d = spu_fa(t, PW);
        const __m128 dps = _mm_castsi128_ps(nk_x(d));
        /* a NaN other than the two canonical ones: 0xFFC00000 (what the host makes of Inf - Inf) and 0x7FFFFFFF ("infinitely far" for
         * the game: the lifted code compares it as the largest integer key). Operands of one pattern give the same result whatever
         * their order. */
        const __m128i canon = _mm_or_si128(_mm_cmpeq_epi32(nk_x(d), _mm_set1_epi32((int)0xFFC00000u)), _mm_cmpeq_epi32(nk_x(d), _mm_set1_epi32(0x7FFFFFFF)));
        nan_acc = _mm_or_ps(nan_acc, _mm_andnot_ps(_mm_castsi128_ps(canon), _mm_cmpunord_ps(dps, dps)));
        const u128 gt = spu_fcgt(d, nk_u(_mm_castps_si128(v3)));
        const u128 old = nk_u(nk_ldi(ls, r7 + 16u * (uint32_t)k));
        nk_sti(ls, r7 + 16u * (uint32_t)k, nk_x(spu_a(spu_and(old, MS), spu_and(gt, ONE))));
    }
    /* A NaN WITH a payload reached a distance: some operand was one, and the zero-product rule did not cancel it. With two NaN
     * operands the host takes the payload of one of them by their order in the instruction, which the compiler chose differently in
     * the lifted code: the lifted result is arbitrary there, nothing to match. Refused (the outputs put back, the lifted function
     * runs). Infinities are fine (no order dependence; Inf - Inf is the default NaN), and so is a NaN-class radius (compared as an
     * integer key). What this lets through: two NaN operands of different patterns whose result happens to be a canonical one (the
     * game has only 0x7FFFFFFF; PORT_SPU_NATIVE=2 would show a mismatch on real data). */
    if (__builtin_expect(_mm_movemask_ps(nan_acc) != 0, 0)) {
        memcpy(ls + o0, save, olen);
        return NKR_NAN;
    }
    rg->nq = nq;
    for (int i = 0; i < 4; i++) {
        rg->r3[i] = ctx->gpr[4]._u32[i] + 3u;
        rg->r27[i] = (uint32_t)((int32_t)rg->r3[i] >> 2) - (uint32_t)nq;
        rg->r7[i] = ctx->gpr[7]._u32[i] + 16u * (uint32_t)nq;
        rg->r29[i] = ctx->gpr[6]._u32[i] + 32u + 16u * (uint32_t)nq;
        rg->r78[i] = ctx->gpr[6]._u32[i] + 16u;
    }
    return NKR_OK;
}

static inline void nk_pvs_apply(spu_context* ctx, const nk_pvs_regs* rg)
{
    for (int i = 0; i < 4; i++) {
        ctx->gpr[3]._u32[i] = rg->r3[i];   ctx->gpr[7]._u32[i] = rg->r7[i];   ctx->gpr[27]._u32[i] = rg->r27[i];
        ctx->gpr[29]._u32[i] = rg->r29[i]; ctx->gpr[78]._u32[i] = rg->r78[i];
    }
}

/* compare mode: what begin() prepared for end() (one set per host thread; a lifted call never nests in itself) */
typedef struct {
    uint8_t* before; uint8_t* native; uint32_t cap;
    uint32_t o0, olen; nk_pvs_regs rg; u128 gpr[128]; int armed; unsigned long long t_lifted0, ticks_native;
} nk_pvs_cmp;
static _Thread_local nk_pvs_cmp nk_pvs_c;

/* returns 1 = handled (the caller returns), 0 = run the lifted function, 2 = run it, then call nk_pvs_cull_end */
static int nk_pvs_cull_begin(spu_context* ctx)
{
    const int mode = nk_mode();
    if (mode == 0) return 0;
    if (__builtin_expect(!nk_pvs_atexit, 0)) { nk_pvs_atexit = 1; atexit(nk_pvs_exit); }
    nk_pvs_regs rg;
    if (mode == 1) {
        nk_tl* const tl = &nk_pvs_tl;
        const int rc = nk_pvs_core(ctx, ctx->ls, &rg);
        tl->calls++;
        if (rc == NKR_OK) { nk_pvs_apply(ctx, &rg); tl->native++; tl->quads += (unsigned)rg.nq; }
        else NK_ADD(nk_pvs_st.reason[rc], 1);                        /* rare */
        if (__builtin_expect(tl->calls >= 4096, 0)) nk_flush(&nk_pvs_st, tl, "pvs_cull");
        return rc == NKR_OK;
    }
    const unsigned n = NK_ADD(nk_pvs_st.calls, 1) + 1;
    if ((n & 0x3FFFu) == 0) nk_print_stats("pvs_cull", &nk_pvs_st);
    /* mode 2: native on the real LS, keep its output, put the LS back, let the lifted function run */
    nk_pvs_cmp* c = &nk_pvs_c;
    c->armed = 0;
    const int32_t nq = (int32_t)(ctx->gpr[4]._u32[0] + 3u) >> 2;
    if (nq >= 1 && nq <= 16384) {
        if ((uint32_t)nq * 16u > c->cap) {
            c->cap = (uint32_t)nq * 16u; free(c->before); free(c->native);
            c->before = (uint8_t*)malloc(c->cap); c->native = (uint8_t*)malloc(c->cap);
            if (!c->before || !c->native) { c->cap = 0; return 0; }
        }
        const uint32_t o0 = ctx->gpr[7]._u32[0] & SPU_LS_MASK & ~0xFu, olen = (uint32_t)nq * 16u;
        if (o0 + olen <= SPU_LS_MASK + 1u) {
            memcpy(c->before, ctx->ls + o0, olen);
            const unsigned long long t0 = __rdtsc();
            const int rc = nk_pvs_core(ctx, ctx->ls, &rg);
            c->ticks_native = __rdtsc() - t0;
            if (rc != NKR_OK) { NK_ADD(nk_pvs_st.reason[rc], 1); return 0; }
            memcpy(c->native, ctx->ls + o0, olen);
            memcpy(ctx->ls + o0, c->before, olen);
            c->o0 = o0; c->olen = olen; c->rg = rg; memcpy(c->gpr, ctx->gpr, sizeof c->gpr); c->armed = 1;
            NK_ADD(nk_pvs_st.quads, (unsigned)nq);
            c->t_lifted0 = __rdtsc();
            return 2;
        }
    }
    NK_ADD(nk_pvs_st.reason[NKR_RANGE], 1);
    return 0;
}

static void nk_pvs_cull_end(spu_context* ctx)
{
    nk_pvs_cmp* c = &nk_pvs_c;
    if (!c->armed) return;
    c->armed = 0;
    const unsigned long long lifted_ticks = __rdtsc() - c->t_lifted0;
    if (g_spu_trampoline_fn) { NK_ADD(nk_pvs_st.cmp_skipped, 1); return; }   /* the lifted loop left through an interrupt: not finished */
    NK_ADD(nk_pvs_st.timed_calls, 1); NK_ADD(nk_pvs_st.timed_quads, (unsigned long long)c->rg.nq);
    NK_ADD(nk_pvs_st.ticks_native, c->ticks_native); NK_ADD(nk_pvs_st.ticks_lifted, lifted_ticks);
    int bad = 0;
    for (uint32_t i = 0; i < c->olen; i++)
        if (ctx->ls[c->o0 + i] != c->native[i]) {
            static unsigned logged;
            if (!bad && NK_ADD(logged, 1) < 12)
                fprintf(stderr, "[spu-native] MISMATCH pvs_cull output byte %u (group %u lane %u): lifted %02X native %02X (before %02X, nq %d, r5 %08X r6 %08X r7 %08X)\n",
                        i, i >> 4, (i >> 2) & 3, ctx->ls[c->o0 + i], c->native[i], c->before[i], c->rg.nq,
                        c->gpr[5]._u32[0], c->gpr[6]._u32[0], c->gpr[7]._u32[0]);
            bad = 1; break;
        }
    static const int same[] = { 0, 1, 4, 5, 6, 8 };
    for (int j = 0; j < 6 + 48; j++) {
        const int r = j < 6 ? same[j] : 80 + (j - 6);
        if (memcmp(&ctx->gpr[r], &c->gpr[r], 16) != 0) {
            static unsigned logged;
            if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH pvs_cull: r%d changed by the lifted function\n", r);
            bad = 1;
        }
    }
    static const int obs[] = { 3, 7, 27, 29, 78 };
    const uint32_t* want[] = { c->rg.r3, c->rg.r7, c->rg.r27, c->rg.r29, c->rg.r78 };
    for (int j = 0; j < 5; j++)
        for (int i = 0; i < 4; i++)
            if (ctx->gpr[obs[j]]._u32[i] != want[j][i]) {
                static unsigned logged;
                if (NK_ADD(logged, 1) < 12)
                    fprintf(stderr, "[spu-native] MISMATCH pvs_cull: r%d lane %d lifted %08X native %08X\n", obs[j], i, ctx->gpr[obs[j]]._u32[i], want[j][i]);
                bad = 1;
            }
    if (bad) NK_ADD(nk_pvs_st.cmp_bad, 1); else NK_ADD(nk_pvs_st.cmp_ok, 1);
}
