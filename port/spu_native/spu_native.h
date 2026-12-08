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
static unsigned nk_pvs_memo_hits;                              /* calls that reused the spheres read by the first call of their chain */
static void nk_pvs_exit(void)
{
    nk_print_stats("pvs_cull", &nk_pvs_st);
    fprintf(stderr, "[spu-native]   pvs_cull: %u calls reused the spheres of their chain's first call (PORT_PVS_MEMO)\n", nk_pvs_memo_hits);
    fflush(stderr);
}

static inline int nk_pvs_pat_ok(const uint8_t* ls)
{
#define NK_X(i) _mm256_xor_si256(_mm256_loadu_si256((const __m256i*)(ls + NK_PVS_PAT) + (i)), _mm256_loadu_si256((const __m256i*)nk_pvs_pat + (i)))
    const __m256i x = _mm256_or_si256(_mm256_or_si256(NK_X(0), NK_X(1)), _mm256_or_si256(NK_X(2), NK_X(3)));
#undef NK_X
    return _mm256_testz_si256(x, x);
}

/* The spheres of a list, read once for all the planes they are tested against (2026-12-09). The six call sites of 0x7BD8 (stages
 * 0x9070, 0x91C0, 0x9390 and 0x94D0 of the module) each run a CHAIN of calls on one list: the first with r8 = 0 (the counts start
 * from zero), the next ones with r8 = -1 (the counts add up), one plane a call; between two calls of a chain the stage only reads
 * the LS and computes registers (no store, no interrupt toggle, no other call). So the 4 indexed loads and the transposition of a
 * group, half of the kernel's work, give the same vectors at every call of a chain: kept here by the first one.
 * A call uses them only when everything says it continues the chain that filled them: r8 = -1, a known call site that follows the
 * site that filled them, same context, LS, list, sphere array, output and count, interrupts off at both calls (none can be taken
 * in between: the code in between does not enable them), and the spheres clear of the output array. Any other call drops them.
 * PORT_PVS_MEMO=0 = every call reads its spheres, as before. */
typedef struct {
    const spu_context* ctx; const uint8_t* ls;
    uint32_t r4, r5, r6, r7, site; int32_t nq; int armed;
    __m128 v[NK_PVS_MAXQ][4];                                 /* xs, ys, zs, ws of each group */
} nk_pvs_memo_t;
static _Thread_local nk_pvs_memo_t* nk_pvs_memo;
static int nk_pvs_memo_v = -1;
static _Thread_local unsigned nk_pvs_memo_tl;
static inline int nk_pvs_memo_on(void)
{
    if (__builtin_expect(nk_pvs_memo_v < 0, 0)) { const char* e = getenv("PORT_PVS_MEMO"); nk_pvs_memo_v = !(e && *e == '0'); }
    return nk_pvs_memo_v;
}
static inline int nk_pvs_site_known(uint32_t s)
{
    return s == 0x90E0u || s == 0x9128u || s == 0x916Cu || s == 0x92D8u || s == 0x9444u || s == 0x9590u;
}

/* Runs the kernel on the LS; fills `rg` with the registers to set. Returns NKR_OK or the reason it refused (nothing written). */
static __attribute__((noinline)) int nk_pvs_core(const spu_context* ctx, uint8_t* ls, nk_pvs_regs* rg)
{
    const int32_t nq = (int32_t)(ctx->gpr[4]._u32[0] + 3u) >> 2;
    nk_pvs_memo_t* mm = nk_pvs_memo;
    int use = 0, fill = 0;
    if (mm) {                                                  /* decide before anything can refuse: a call that does not continue the chain ends it */
        const uint32_t r8 = ctx->gpr[8]._u32[0], site = ctx->gpr[0]._u32[0];
        if (r8 == 0xFFFFFFFFu && mm->armed && !ctx->int_enable && mm->ctx == ctx && mm->ls == ls && mm->nq == nq &&
            mm->r4 == ctx->gpr[4]._u32[0] && mm->r5 == ctx->gpr[5]._u32[0] && mm->r6 == ctx->gpr[6]._u32[0] && mm->r7 == ctx->gpr[7]._u32[0] &&
            nk_pvs_site_known(site) && (site == mm->site || (site == 0x916Cu && (mm->site == 0x90E0u || mm->site == 0x9128u)))) {
            use = 1; mm->site = site;
        } else {
            mm->armed = 0;
            fill = r8 == 0 && !ctx->int_enable && nk_pvs_site_known(site);
        }
    } else if (nk_pvs_memo_on() && ctx->gpr[8]._u32[0] == 0 && !ctx->int_enable && nk_pvs_site_known(ctx->gpr[0]._u32[0])) {
        mm = nk_pvs_memo = (nk_pvs_memo_t*)_mm_malloc(sizeof *mm, 64);
        if (mm) { mm->armed = 0; fill = 1; }
    }
    if (nq < 1 || nq > 16384) return NKR_RANGE;
    if (nq > NK_PVS_MAXQ) return NKR_BIG;
    if (g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0) { if (mm) mm->armed = 0; return NKR_DIAG; }   /* LS watches armed (or not yet settled): the lifted code runs them */
    if (!nk_pvs_pat_ok(ls)) { if (mm) mm->armed = 0; return NKR_PAT; }
    const uint32_t pa = ctx->gpr[3]._u32[0], r5 = ctx->gpr[5]._u32[0], r6 = ctx->gpr[6]._u32[0], r7 = ctx->gpr[7]._u32[0];
    const uint32_t M = SPU_LS_MASK & ~0xFu, SZ = SPU_LS_MASK + 1u;
    const uint32_t o0 = r7 & M, olen = (uint32_t)nq * 16u, i0 = r6 & M, ilen = ((uint32_t)nq + 2u) * 16u, p0 = pa & M;
    if (o0 + olen > SZ || i0 + ilen > SZ) { if (mm) mm->armed = 0; return NKR_WRAP; }
    if ((o0 < i0 + ilen && i0 < o0 + olen) || (o0 < p0 + 16u && p0 < o0 + olen)) { if (mm) mm->armed = 0; return NKR_OVERLAP; }

    const u128 pl = nk_u(nk_ldi(ls, pa));
    const u128 PX = nk_u(_mm_shuffle_epi32(nk_x(pl), 0x00)), PY = nk_u(_mm_shuffle_epi32(nk_x(pl), 0x55)),
               PZ = nk_u(_mm_shuffle_epi32(nk_x(pl), 0xAA)), PW = nk_u(_mm_shuffle_epi32(nk_x(pl), 0xFF));
    const __m128i msk = _mm_set1_epi32((int)ctx->gpr[8]._u32[0]);
    const u128 MS = nk_u(msk), ONE = nk_u(_mm_set1_epi32(1));
    uint8_t* const save = (uint8_t*)__builtin_alloca(olen);        /* the outputs as they were, to put back on a refusal */
    memcpy(save, ls + o0, olen);
    __m128 nan_acc = _mm_setzero_ps();                             /* lanes where a distance came out NaN */
    const uint8_t* ip = ls + i0;
    uint32_t amin = 0xFFFFFFFFu, amax = 0;                         /* fill: the sphere quadwords read (addresses in the LS, before any wrap) */
    int wrapped = 0;
    for (int32_t k = 0; k < nq; k++, ip += 16) {
        __m128 v0, v1, v2, v3;
        if (use) { v0 = mm->v[k][0]; v1 = mm->v[k][1]; v2 = mm->v[k][2]; v3 = mm->v[k][3]; }
        else {
            uint32_t w0, w1, w2, w3;                               /* the 4 indices (big-endian words of the list) */
            memcpy(&w0, ip, 4); memcpy(&w1, ip + 4, 4); memcpy(&w2, ip + 8, 4); memcpy(&w3, ip + 12, 4);
            const uint32_t a0 = r5 + (__builtin_bswap32(w0) << 4), a1 = r5 + (__builtin_bswap32(w1) << 4),
                           a2 = r5 + (__builtin_bswap32(w2) << 4), a3 = r5 + (__builtin_bswap32(w3) << 4);
            v0 = _mm_castsi128_ps(nk_ldi(ls, a0)); v1 = _mm_castsi128_ps(nk_ldi(ls, a1));
            v2 = _mm_castsi128_ps(nk_ldi(ls, a2)); v3 = _mm_castsi128_ps(nk_ldi(ls, a3));
            _MM_TRANSPOSE4_PS(v0, v1, v2, v3);                      /* v0..v3 = xs, ys, zs, ws */
            if (fill) {
                mm->v[k][0] = v0; mm->v[k][1] = v1; mm->v[k][2] = v2; mm->v[k][3] = v3;
                const uint32_t lo = a0 < a1 ? a0 : a1, lo2 = a2 < a3 ? a2 : a3, hi = a0 > a1 ? a0 : a1, hi2 = a2 > a3 ? a2 : a3;
                if ((lo < lo2 ? lo : lo2) < amin) amin = lo < lo2 ? lo : lo2;
                if ((hi > hi2 ? hi : hi2) > amax) amax = hi > hi2 ? hi : hi2;
                wrapped |= (int)((a0 | a1 | a2 | a3) >> 18);        /* an address past the LS (it wraps): no chain */
            }
        }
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
        return NKR_NAN;                                            /* a chain in progress stays: its inputs have not changed */
    }
    if (use) nk_pvs_memo_tl++;
    else if (fill) {
        const uint32_t s0 = amin & ~0xFu, s1 = (amax & ~0xFu) + 16u;                 /* the spheres must stay clear of what the calls write */
        if (!wrapped && r5 < SZ && s1 <= SZ && !(o0 < s1 && s0 < o0 + olen)) {
            mm->ctx = ctx; mm->ls = ls; mm->nq = nq; mm->site = ctx->gpr[0]._u32[0];
            mm->r4 = ctx->gpr[4]._u32[0]; mm->r5 = r5; mm->r6 = r6; mm->r7 = r7;
            mm->armed = 1;
        }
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
        if (__builtin_expect(tl->calls >= 4096, 0)) {
            NK_ADD(nk_pvs_memo_hits, nk_pvs_memo_tl); nk_pvs_memo_tl = 0;
            nk_flush(&nk_pvs_st, tl, "pvs_cull");
        }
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

/* ===================================================================================================================
 * pvs_occ: pvsjob (image 221) function 0xA4C0, the OCCLUSION stage of the culling pipeline (a third of the module's time on a heavy
 * frame: every object left by the earlier stages x every occluder volume of the view). Hand-written, 2026-12-08; it replaces the
 * generated "fuse" kernel pvs_pass.
 *
 *   r3 = P (LS):  [P] n objects   [P+0x10] A   [P+0x14] B   [P+0x30] input list (u32 object indices)   [P+0x40] output list
 *                 [P+0x80] -> counter of culled objects   [P+0xA0] m volumes
 *   objects: 128 bytes each at OBJ = [A+0x30] + 128 * index = the 8 corners of a box (x, y, z, w);
 *   volumes: 0x120 bytes each at B + 0x4800 * (byte at B+0x4A0C) + 0x120 * (pass & 63): planes (x, y, z, w) from +0, their count at +0x110.
 *   For each volume (while objects are left): for each object of the current list: out[kept so far] = index, then
 *       more than 4 planes: if corner 0 is OUTSIDE one of the first 5 planes (dot < 0) the object is kept, else
 *       all the planes: the object is kept if one of its 8 corners is outside one plane; else (the box is wholly inside the
 *       volume: hidden) it is dropped and the counter goes up.
 *     The list left by a volume is the input of the next one (in place in the output list). Returns the count left (r3).
 *   dot = fa(fma(c.y, p.y, fm(c.x, p.x)), fma(c.w, p.w, fm(c.z, p.z))) (the lifted code's word 0), and the lifted "0 > min of the dots"
 *   is "one dot < 0" as long as no dot is a NaN.
 *   How it is the same: the dots are the lifted operations on the same values, one lane per object (first 5 planes) or per corner
 *   (all the planes) instead of one lane per association order; the lifted compares look at 4 lanes and take another path when one
 *   of them is unordered (SPU_FLOAT_XCMP), so the kernel REFUSES (nothing written, the lifted function runs) unless every plane and
 *   corner component it used is below 1e18 in magnitude (then no product overflows, no lane is Inf or NaN). The output list is left
 *   as the lifted code leaves it, stale entries past the count included (it stores an index BEFORE testing the object).
 *   Refused too: anything not aligned as the game's data is, lists or objects that wrap or overlap what is written, n > 4096,
 *   more than 32 planes. Registers: r3 (4 words = the count); the caller reaches the stage through a pointer (C code: r2-r79 dead).
 * =================================================================================================================== */
#define NK_OCC_MAXN 4096u
#define NK_OCC_MAXPL 32u
typedef struct {
    float ox[NK_OCC_MAXN + 16], oy[NK_OCC_MAXN + 16], oz[NK_OCC_MAXN + 16], ow[NK_OCC_MAXN + 16];   /* corner 0 of the objects of the current list */
    uint32_t in0[NK_OCC_MAXN + 16];      /* the input list (host order) */
    uint32_t img[NK_OCC_MAXN + 16];      /* the output list's n words as the lifted code would leave them */
    uint32_t prev[NK_OCC_MAXN + 16];     /* img before the current volume */
} nk_occ_buf;
static _Thread_local nk_occ_buf* nk_occ_b;
static uint32_t nk_occ_lut[256][8];      /* keep mask of 8 lanes -> permutation that packs the kept lanes first */
static int nk_occ_lut_ok;
typedef struct { unsigned calls, native; unsigned long long objs, pairs, detail, small_vol, passes; } nk_occ_tl;
static nk_stats nk_occ_st;
static struct { unsigned long long objs, pairs, detail, small_vol, passes; } nk_occ_tot;
static _Thread_local nk_occ_tl nk_occ_t;
static int nk_occ_atexit;
static void nk_occ_print(void)
{
    nk_print_stats("pvs_occ", &nk_occ_st);
    fprintf(stderr, "[spu-native]   pvs_occ: %llu objects, %llu volumes run (%llu with 4 planes or less), %llu object x volume tests, %llu of them with all the planes\n",
            nk_occ_tot.objs, nk_occ_tot.passes, nk_occ_tot.small_vol, nk_occ_tot.pairs, nk_occ_tot.detail);
    fflush(stderr);
}
static __attribute__((noinline)) void nk_occ_flush(nk_occ_tl* t)
{
    const unsigned before = NK_ADD(nk_occ_st.calls, t->calls);
    NK_ADD(nk_occ_st.native, t->native); NK_ADD(nk_occ_st.quads, t->objs);
    NK_ADD(nk_occ_tot.objs, t->objs); NK_ADD(nk_occ_tot.pairs, t->pairs); NK_ADD(nk_occ_tot.detail, t->detail);
    NK_ADD(nk_occ_tot.small_vol, t->small_vol); NK_ADD(nk_occ_tot.passes, t->passes);
    if (((before + t->calls) >> 18) != (before >> 18)) nk_occ_print();
    memset(t, 0, sizeof *t);
}

static inline uint32_t nk_rd32(const uint8_t* ls, uint32_t a) { uint32_t v; memcpy(&v, ls + a, 4); return __builtin_bswap32(v); }
static inline void nk_wr32(uint8_t* ls, uint32_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(ls + a, &v, 4); }
static inline int nk_ovl(uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1) { return a0 < b1 && b0 < a1; }

/* all the planes against the 8 corners of one object: 1 = a corner is outside a plane (kept), 0 = the box is inside the volume */
static inline int nk_occ_detail(const uint8_t* o, const float (*pl)[4], uint32_t np, __m256* bad)
{
    const __m256i bs = _mm256_broadcastsi128_si256(nk_bswap_mask());
    const __m256 absm = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF)), bnd = _mm256_set1_ps(1e18f);
#define NK_LD2(a) _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256( \
                      _mm_loadu_si128((const __m128i*)(o + (a)))), _mm_loadu_si128((const __m128i*)(o + (a) + 0x40)), 1), bs))
    const __m256 r0 = NK_LD2(0x00), r1 = NK_LD2(0x10), r2 = NK_LD2(0x20), r3 = NK_LD2(0x30);     /* corners 0 | 4, 1 | 5, 2 | 6, 3 | 7 */
#undef NK_LD2
#define NK_BIG(v) _mm256_cmp_ps(_mm256_and_ps((v), absm), bnd, _CMP_NLT_UQ)
    *bad = _mm256_or_ps(*bad, _mm256_or_ps(_mm256_or_ps(NK_BIG(r0), NK_BIG(r1)), _mm256_or_ps(NK_BIG(r2), NK_BIG(r3))));
#undef NK_BIG
    const __m256 t0 = _mm256_unpacklo_ps(r0, r1), t1 = _mm256_unpackhi_ps(r0, r1), t2 = _mm256_unpacklo_ps(r2, r3), t3 = _mm256_unpackhi_ps(r2, r3);
    const __m256 CX = _mm256_shuffle_ps(t0, t2, 0x44), CY = _mm256_shuffle_ps(t0, t2, 0xEE),
                 CZ = _mm256_shuffle_ps(t1, t3, 0x44), CW = _mm256_shuffle_ps(t1, t3, 0xEE);
    const __m256 zero = _mm256_setzero_ps();
    for (uint32_t k = 0; k < np; k++) {
        const __m256 d = _mm256_add_ps(_mm256_fmadd_ps(CY, _mm256_set1_ps(pl[k][1]), _mm256_mul_ps(CX, _mm256_set1_ps(pl[k][0]))),
                                       _mm256_fmadd_ps(CW, _mm256_set1_ps(pl[k][3]), _mm256_mul_ps(CZ, _mm256_set1_ps(pl[k][2]))));
        if (_mm256_movemask_ps(_mm256_cmp_ps(d, zero, _CMP_LT_OQ))) return 1;
    }
    return 0;
}

/* Runs the stage on `ls`; *ret = the count left. NKR_OK, or the reason it refused (nothing written then). */
static __attribute__((noinline)) int nk_occ_core(const spu_context* ctx, uint8_t* ls, uint32_t* ret, nk_occ_tl* tl)
{
    const uint32_t SZ = SPU_LS_MASK + 1u;
    if (g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0) return NKR_DIAG;
    const uint32_t P = ctx->gpr[3]._u32[0];
    if ((P & 15u) || P > SZ - 0xB0u) return NKR_RANGE;
    const uint32_t n = nk_rd32(ls, P), m = nk_rd32(ls, P + 0xA0);
    if (n == 0 || m == 0) { *ret = 0; return NKR_OK; }
    if (n > NK_OCC_MAXN) return NKR_BIG;
    const uint32_t in = nk_rd32(ls, P + 0x30), A = nk_rd32(ls, P + 0x10), Bp = nk_rd32(ls, P + 0x14), out = nk_rd32(ls, P + 0x40), ctr = nk_rd32(ls, P + 0x80);
    if ((A & 3u) || A > SZ - 0x40u || (Bp & 15u) || Bp > SZ - 0x4A10u) return NKR_RANGE;
    const uint32_t OBJ = nk_rd32(ls, A + 0x30);
    const uint32_t VS = Bp + (uint32_t)ls[Bp + 0x4A0C] * 0x4800u;
    if ((OBJ & 15u) || OBJ >= SZ || VS > SZ - 0x4800u - 16u * NK_OCC_MAXPL) return NKR_RANGE;
    if ((in & 3u) || (out & 3u) || in > SZ - 4u * n || out > SZ - 4u * n || ctr >= SZ || (ctx->gpr[1]._u32[0] & 15u)) return NKR_RANGE;
    const uint32_t cq = ctr & ~15u, oq0 = out & ~15u, oq1 = (out + 4u * n + 15u) & ~15u;
    if (nk_ovl(oq0, oq1, cq, cq + 16u)) return NKR_OVERLAP;
    if (in != out && nk_ovl(oq0, oq1, in & ~15u, (in + 4u * n + 15u) & ~15u)) return NKR_OVERLAP;
    if (nk_ovl(cq, cq + 16u, in & ~15u, (in + 4u * n + 15u) & ~15u)) return NKR_OVERLAP;
    const uint32_t v0 = VS, v1 = VS + 0x4800u + 16u * NK_OCC_MAXPL, b0 = Bp + 0x4A00u, b1 = Bp + 0x4A10u;
    if (nk_ovl(oq0, oq1, v0, v1) || nk_ovl(cq, cq + 16u, v0, v1) || nk_ovl(oq0, oq1, b0, b1) || nk_ovl(cq, cq + 16u, b0, b1)) return NKR_OVERLAP;

    nk_occ_buf* b = nk_occ_b;
    if (__builtin_expect(!b, 0)) {
        b = nk_occ_b = (nk_occ_buf*)malloc(sizeof *b);
        if (!b) return NKR_RANGE;
        if (!nk_occ_lut_ok) {
            for (unsigned mk = 0; mk < 256; mk++) {
                unsigned w = 0;
                for (unsigned i = 0; i < 8; i++) if (mk >> i & 1) nk_occ_lut[mk][w++] = i;
                for (unsigned i = 0; i < 8; i++) if (!(mk >> i & 1)) nk_occ_lut[mk][w++] = i;
            }
            nk_occ_lut_ok = 1;
        }
    }
    /* the two lists in host order, the largest index */
    const __m256i bs = _mm256_broadcastsi128_si256(nk_bswap_mask());
    __m256i mx = _mm256_setzero_si256();
    for (uint32_t j = 0; j < n; j += 8) {
        uint32_t t[8], u[8];
        const uint32_t k = n - j >= 8 ? 8 : n - j;
        memset(t, 0, sizeof t); memset(u, 0, sizeof u);
        memcpy(t, ls + in + 4u * j, 4u * k); memcpy(u, ls + out + 4u * j, 4u * k);
        const __m256i v = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)t), bs);
        _mm256_storeu_si256((__m256i*)(b->in0 + j), v);
        _mm256_storeu_si256((__m256i*)(b->img + j), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)u), bs));
        mx = _mm256_max_epu32(mx, v);
    }
    uint32_t mxa[8], maxidx = 0;
    _mm256_storeu_si256((__m256i*)mxa, mx);
    for (int i = 0; i < 8; i++) if (mxa[i] > maxidx) maxidx = mxa[i];
    if (maxidx >= (SZ - OBJ) / 128u) return NKR_WRAP;
    const uint32_t ob1 = OBJ + 128u * (maxidx + 1u);
    if (nk_ovl(oq0, oq1, OBJ, ob1) || nk_ovl(cq, cq + 16u, OBJ, ob1)) return NKR_OVERLAP;

    /* corner 0 of every object, one array per component */
    __m256 bad = _mm256_setzero_ps();
    const __m256 absm = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF)), bnd = _mm256_set1_ps(1e18f), zero = _mm256_setzero_ps();
    {
        __m128 badq = _mm_setzero_ps();
        const __m128 absq = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)), bndq = _mm_set1_ps(1e18f);
        for (uint32_t j = n; j < ((n + 7u) & ~7u) + 8u; j++) b->in0[j] = b->in0[0];
        for (uint32_t j = 0; j < ((n + 3u) & ~3u); j += 4) {
            __m128 q0 = _mm_castsi128_ps(nk_ldi(ls, OBJ + 128u * b->in0[j])),      q1 = _mm_castsi128_ps(nk_ldi(ls, OBJ + 128u * b->in0[j + 1])),
                   q2 = _mm_castsi128_ps(nk_ldi(ls, OBJ + 128u * b->in0[j + 2])),  q3 = _mm_castsi128_ps(nk_ldi(ls, OBJ + 128u * b->in0[j + 3]));
            badq = _mm_or_ps(badq, _mm_or_ps(_mm_or_ps(_mm_cmpnlt_ps(_mm_and_ps(q0, absq), bndq), _mm_cmpnlt_ps(_mm_and_ps(q1, absq), bndq)),
                                             _mm_or_ps(_mm_cmpnlt_ps(_mm_and_ps(q2, absq), bndq), _mm_cmpnlt_ps(_mm_and_ps(q3, absq), bndq))));
            _MM_TRANSPOSE4_PS(q0, q1, q2, q3);
            _mm_storeu_ps(b->ox + j, q0); _mm_storeu_ps(b->oy + j, q1); _mm_storeu_ps(b->oz + j, q2); _mm_storeu_ps(b->ow + j, q3);
        }
        if (_mm_movemask_ps(badq)) return NKR_NAN;
        for (uint32_t j = (n + 3u) & ~3u; j < ((n + 7u) & ~7u) + 8u; j++) b->ox[j] = b->oy[j] = b->oz[j] = b->ow[j] = 0.0f;
    }

    uint32_t cnt = n, pass = 0;
    const uint32_t img_n = n;
    for (;;) {
        const uint32_t V = VS + (pass & 63u) * 0x120u;
        const uint32_t np = nk_rd32(ls, V + 0x110);
        if (np > NK_OCC_MAXPL) return NKR_RANGE;
        float pl[NK_OCC_MAXPL][4];
        {
            __m128 badq = _mm_setzero_ps();
            const __m128 absq = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)), bndq = _mm_set1_ps(1e18f);
            for (uint32_t k = 0; k < np; k++) {
                const __m128 q = _mm_castsi128_ps(nk_ldi(ls, V + 16u * k));
                badq = _mm_or_ps(badq, _mm_cmpnlt_ps(_mm_and_ps(q, absq), bndq));
                _mm_storeu_ps(pl[k], q);
            }
            if (_mm_movemask_ps(badq)) return NKR_NAN;
        }
        const uint32_t keep_n = cnt + 8u < img_n ? cnt + 8u : img_n;           /* img words this volume may touch */
        memcpy(b->prev, b->img, 4u * keep_n);
        const uint32_t* const src = pass ? b->prev : b->in0;
        uint32_t w = 0, last_keep = 1;
        tl->passes++; tl->pairs += cnt; if (np <= 4) tl->small_vol++;
        __m256 PX[5], PY[5], PZ[5], PW[5];
        if (np > 4) for (int k = 0; k < 5; k++) { PX[k] = _mm256_set1_ps(pl[k][0]); PY[k] = _mm256_set1_ps(pl[k][1]); PZ[k] = _mm256_set1_ps(pl[k][2]); PW[k] = _mm256_set1_ps(pl[k][3]); }
        for (uint32_t g = 0; g < cnt; g += 8) {
            const __m256 OX = _mm256_loadu_ps(b->ox + g), OY = _mm256_loadu_ps(b->oy + g), OZ = _mm256_loadu_ps(b->oz + g), OW = _mm256_loadu_ps(b->ow + g);
            const unsigned valid = cnt - g >= 8 ? 0xFFu : (1u << (cnt - g)) - 1u;
            unsigned keep = 0, cand = valid;
            if (np > 4) {
                __m256 neg = zero;
                for (int k = 0; k < 5; k++) {
                    const __m256 d = _mm256_add_ps(_mm256_fmadd_ps(OY, PY[k], _mm256_mul_ps(OX, PX[k])), _mm256_fmadd_ps(OW, PW[k], _mm256_mul_ps(OZ, PZ[k])));
                    neg = _mm256_or_ps(neg, _mm256_cmp_ps(d, zero, _CMP_LT_OQ));
                }
                keep = (unsigned)_mm256_movemask_ps(neg) & valid;
                cand = ~keep & valid;
            }
            while (cand) {
                const unsigned i = (unsigned)__builtin_ctz(cand);
                cand &= cand - 1u;
                tl->detail++;
                if (nk_occ_detail(ls + OBJ + 128u * src[g + i], pl, np, &bad)) keep |= 1u << i;
            }
            const __m256i perm = _mm256_loadu_si256((const __m256i*)nk_occ_lut[keep]);
            _mm256_storeu_ps(b->ox + w, _mm256_permutevar8x32_ps(OX, perm)); _mm256_storeu_ps(b->oy + w, _mm256_permutevar8x32_ps(OY, perm));
            _mm256_storeu_ps(b->oz + w, _mm256_permutevar8x32_ps(OZ, perm)); _mm256_storeu_ps(b->ow + w, _mm256_permutevar8x32_ps(OW, perm));
            _mm256_storeu_si256((__m256i*)(b->img + w), _mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)(src + g)), perm));
            w += (unsigned)__builtin_popcount(keep);
            if (cnt - g <= 8) last_keep = keep >> (cnt - g - 1u) & 1u;
        }
        /* what the lifted loop leaves past the kept ones: the words as they were, but the last object's index when it was dropped */
        for (uint32_t j = w; j < keep_n; j++) b->img[j] = b->prev[j];
        if (!last_keep) b->img[w] = src[cnt - 1u];
        pass++;
        cnt = w;
        if (!(m > pass && cnt != 0)) break;
    }
    if (_mm256_movemask_ps(bad)) return NKR_NAN;
    for (uint32_t j = 0; j < n; j++) nk_wr32(ls, out + 4u * j, b->img[j]);
    nk_wr32(ls, cq, nk_rd32(ls, cq) + (n - cnt));
    tl->objs += n;
    *ret = cnt;
    return NKR_OK;
}

typedef struct { uint8_t* ls; uint32_t ret; int armed; u128 gpr[128]; unsigned long long t0, ticks_native; } nk_occ_cmp;
static _Thread_local nk_occ_cmp nk_occ_c;

/* returns 1 = handled (the caller returns), 0 = run the lifted function, 2 = run it, then call nk_pvs_occ_end */
static int nk_pvs_occ_begin(spu_context* ctx)
{
    const int mode = nk_mode();
    if (mode == 0) return 0;
    if (__builtin_expect(ctx->int_enable && (ctx->event_status & ctx->event_mask), 0)) return 0;   /* an event is pending: the lifted fragments take it */
    if (__builtin_expect(!nk_occ_atexit, 0)) { nk_occ_atexit = 1; atexit(nk_occ_print); }
    nk_occ_tl* const tl = &nk_occ_t;
    uint32_t ret = 0;
    if (mode == 1) {
        const int rc = nk_occ_core(ctx, ctx->ls, &ret, tl);
        tl->calls++;
        if (rc == NKR_OK) { tl->native++; for (int i = 0; i < 4; i++) ctx->gpr[3]._u32[i] = ret; }
        else NK_ADD(nk_occ_st.reason[rc], 1);
        if (__builtin_expect(tl->calls >= 1024, 0)) nk_occ_flush(tl);
        return rc == NKR_OK;
    }
    /* mode 2: the kernel on a copy of the LS, then the lifted function for real (the first PORT_SPU_FUSE_CMP calls) */
    nk_occ_cmp* c = &nk_occ_c;
    c->armed = 0;
    const unsigned nc = NK_ADD(nk_occ_st.calls, 1) + 1;
    if ((int)nc > nkf_cmp_limit()) return 0;
    if (!c->ls) { c->ls = (uint8_t*)malloc(SPU_LS_SIZE); if (!c->ls) return 0; }
    memcpy(c->ls, ctx->ls, SPU_LS_SIZE);
    nk_occ_tl t2; memset(&t2, 0, sizeof t2);
    const unsigned long long t0 = __rdtsc();
    const int rc = nk_occ_core(ctx, c->ls, &ret, &t2);
    c->ticks_native = __rdtsc() - t0;
    if (rc != NKR_OK) { NK_ADD(nk_occ_st.reason[rc], 1); return 0; }
    NK_ADD(nk_occ_st.quads, t2.objs);
    NK_ADD(nk_occ_tot.objs, t2.objs); NK_ADD(nk_occ_tot.pairs, t2.pairs); NK_ADD(nk_occ_tot.detail, t2.detail);
    NK_ADD(nk_occ_tot.small_vol, t2.small_vol); NK_ADD(nk_occ_tot.passes, t2.passes);
    c->ret = ret; memcpy(c->gpr, ctx->gpr, sizeof c->gpr); c->armed = 1;
    if (nc == (unsigned)nkf_cmp_limit() || (nc & 0xFFFu) == 0) nk_occ_print();
    c->t0 = __rdtsc();
    return 2;
}

static void nk_pvs_occ_end(spu_context* ctx)
{
    nk_occ_cmp* c = &nk_occ_c;
    if (!c->armed) return;
    c->armed = 0;
    const unsigned long long lifted_ticks = __rdtsc() - c->t0;
    if (g_spu_trampoline_fn) { NK_ADD(nk_occ_st.cmp_skipped, 1); return; }      /* the lifted loop left through an interrupt: not finished */
    NK_ADD(nk_occ_st.timed_calls, 1); NK_ADD(nk_occ_st.timed_quads, (unsigned long long)(nk_rd32(c->ls, c->gpr[3]._u32[0] & SPU_LS_MASK & ~15u) + 1u));
    NK_ADD(nk_occ_st.ticks_native, c->ticks_native); NK_ADD(nk_occ_st.ticks_lifted, lifted_ticks);
    int bad = 0;
    static unsigned logged;
    if (memcmp(ctx->ls, c->ls, SPU_LS_SIZE) != 0) {
        bad = 1;
        for (uint32_t i = 0; i < SPU_LS_SIZE; i++)
            if (ctx->ls[i] != c->ls[i]) {
                if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH pvs_occ: LS %05X lifted %02X native %02X (P %05X)\n", i, ctx->ls[i], c->ls[i], c->gpr[3]._u32[0]);
                break;
            }
    }
    for (int i = 0; i < 4; i++)
        if (ctx->gpr[3]._u32[i] != c->ret) {
            if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH pvs_occ: r3 word %d lifted %u native %u\n", i, ctx->gpr[3]._u32[i], c->ret);
            bad = 1;
        }
    for (int r = 0; r < 128; r++) {
        if (r >= 2 && r < 80) continue;
        if (memcmp(&ctx->gpr[r], &c->gpr[r], 16) != 0) {
            if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH pvs_occ: r%d changed by the lifted function\n", r);
            bad = 1;
        }
    }
    if (bad) NK_ADD(nk_occ_st.cmp_bad, 1); else NK_ADD(nk_occ_st.cmp_ok, 1);
}

/* ===================================================================================================================
 * pvs_vol: pvsjob (image 221) function 0x9A28, another stage of the culling pipeline: every object of a list (a box, 8 corners)
 * against a set of volumes; the object is dropped when it is wholly inside one volume. Hand-written, 2026-12-09: 28 % of the
 * longest pvsjob of a heavy frame (1.46 of 5.2 ms).
 *
 *   r3 = P (LS):  [P] n objects   [P+0x10] A   [P+0x30] input list (u32 object indices)   [P+0x40] output list
 *                 [P+0x80] -> counter of dropped objects   [P+0x90] W   [P+0xC0] m volumes
 *   objects: 128 bytes each at OBJ = [A+0x30] + 128 * index = 8 corners (x, y, z, w);
 *   volumes: 0x120 bytes each from W + 0x900: planes (x, y, z, w) from +0, their count at +0x110.
 *   For each object, in list order: out[kept so far] = index, then for each volume: for each plane,
 *       d(corner) = fa(fma(p.z, c.z, fma(p.y, c.y, fm(p.x, c.x))), p.w);  "max of the 8 d > 0" -> the box is not inside: next volume;
 *     a volume whose planes all fail that test holds the box: the object is dropped (the count does not advance); an object
 *     no volume holds is kept. At the end the counter word goes up by the number dropped; returns the count kept (r3).
 *   How it is the same: the dots are the lifted operations on the same values, one lane per corner; the lifted "max > 0" is
 *   "one d > 0" as long as no d is a NaN, and the lifted compares take another path when a lane is unordered (SPU_FLOAT_XCMP),
 *   so the kernel REFUSES (nothing written, the lifted function runs) unless every component of the planes and of the corners
 *   it used is below 1e18 in magnitude. The output list is left as the lifted code leaves it: the kept indices, then the last
 *   object's index when that one was dropped (an index is stored BEFORE the object is tested).
 *   r3 words 1-3: the lifted code adds "words 1-3 of the plane count's quadword > the plane count" (0 or -1) for every object
 *   dropped, 1 for every object kept; reproduced. The other registers it leaves are volatile (the stage is called by pointer).
 *   Refused too: data not aligned as the game's is, lists / objects / volumes that wrap or overlap what is written, n > 4096,
 *   m > 128, a volume of more than 17 planes.
 * =================================================================================================================== */
#define NK_VOL_MAXN 4096u
#define NK_VOL_MAXM 128u
#define NK_VOL_MAXPL 17u
typedef struct {
    uint32_t in0[NK_VOL_MAXN + 8];                       /* the input list (host order) */
    uint32_t kept[NK_VOL_MAXN + 8];                      /* the output list's first words as the lifted code would leave them */
    float pl[NK_VOL_MAXM][NK_VOL_MAXPL][4];
    uint32_t np[NK_VOL_MAXM];
    uint32_t g[NK_VOL_MAXM][3];                          /* what an object dropped by this volume adds to words 1-3 of r3 */
} nk_vol_buf;
static _Thread_local nk_vol_buf* nk_vol_b;
typedef struct { unsigned calls, native; unsigned long long objs, dropped, vols; } nk_vol_tl;
static nk_stats nk_vol_st;
static struct { unsigned long long objs, dropped, vols; } nk_vol_tot;
static _Thread_local nk_vol_tl nk_vol_t;
static int nk_vol_atexit;
static void nk_vol_print(void)
{
    nk_print_stats("pvs_vol", &nk_vol_st);
    fprintf(stderr, "[spu-native]   pvs_vol: %llu objects, %llu dropped, %llu object x volume tests\n", nk_vol_tot.objs, nk_vol_tot.dropped, nk_vol_tot.vols);
    fflush(stderr);
}
static __attribute__((noinline)) void nk_vol_flush(nk_vol_tl* t)
{
    const unsigned before = NK_ADD(nk_vol_st.calls, t->calls);
    NK_ADD(nk_vol_st.native, t->native); NK_ADD(nk_vol_st.quads, t->objs);
    NK_ADD(nk_vol_tot.objs, t->objs); NK_ADD(nk_vol_tot.dropped, t->dropped); NK_ADD(nk_vol_tot.vols, t->vols);
    if (((before + t->calls) >> 18) != (before >> 18)) nk_vol_print();
    memset(t, 0, sizeof *t);
}

/* Runs the stage on `ls`; ret = the 4 words of r3. NKR_OK, or the reason it refused (nothing written then). */
static __attribute__((noinline)) int nk_vol_core(const spu_context* ctx, uint8_t* ls, uint32_t ret[4], nk_vol_tl* tl)
{
    const uint32_t SZ = SPU_LS_MASK + 1u;
    if (g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0) return NKR_DIAG;
    const uint32_t P = ctx->gpr[3]._u32[0];
    if ((P & 15u) || P > SZ - 0xD0u || (ctx->gpr[1]._u32[0] & 15u)) return NKR_RANGE;
    const uint32_t n = nk_rd32(ls, P), m = nk_rd32(ls, P + 0xC0);
    if (n == 0) { ret[0] = ret[1] = ret[2] = ret[3] = 0; return NKR_OK; }      /* the lifted code rewrites the counter with itself */
    if (n > NK_VOL_MAXN || m > NK_VOL_MAXM) return NKR_BIG;
    const uint32_t in = nk_rd32(ls, P + 0x30), A = nk_rd32(ls, P + 0x10), out = nk_rd32(ls, P + 0x40), ctr = nk_rd32(ls, P + 0x80);
    const uint32_t VB = nk_rd32(ls, P + 0x90) + 0x900u;
    if ((A & 3u) || A > SZ - 0x40u) return NKR_RANGE;
    const uint32_t OBJ = nk_rd32(ls, A + 0x30);
    if ((OBJ & 15u) || OBJ >= SZ || (VB & 15u) || VB > SZ || 0x120u * m > SZ - VB) return NKR_RANGE;
    if ((in & 3u) || (out & 3u) || in > SZ - 4u * n || out > SZ - 4u * n || ctr >= SZ) return NKR_RANGE;
    const uint32_t cq = ctr & ~15u, oq0 = out & ~15u, oq1 = (out + 4u * n + 15u) & ~15u, iq0 = in & ~15u, iq1 = (in + 4u * n + 15u) & ~15u;
    if (nk_ovl(oq0, oq1, cq, cq + 16u) || nk_ovl(cq, cq + 16u, iq0, iq1)) return NKR_OVERLAP;
    if (in != out && nk_ovl(oq0, oq1, iq0, iq1)) return NKR_OVERLAP;
    const uint32_t v1 = VB + 0x120u * m, aq = (A + 0x30u) & ~15u;
    if (nk_ovl(oq0, oq1, VB, v1) || nk_ovl(cq, cq + 16u, VB, v1) || nk_ovl(oq0, oq1, P, P + 0xD0u) || nk_ovl(cq, cq + 16u, P, P + 0xD0u) ||
        nk_ovl(oq0, oq1, aq, aq + 16u) || nk_ovl(cq, cq + 16u, aq, aq + 16u)) return NKR_OVERLAP;

    nk_vol_buf* b = nk_vol_b;
    if (__builtin_expect(!b, 0)) {
        b = nk_vol_b = (nk_vol_buf*)malloc(sizeof *b);
        if (!b) return NKR_RANGE;
    }
    /* the input list in host order, the largest index */
    const __m256i bs = _mm256_broadcastsi128_si256(nk_bswap_mask());
    __m256i mx = _mm256_setzero_si256();
    for (uint32_t j = 0; j < n; j += 8) {
        uint32_t t[8];
        const uint32_t k = n - j >= 8 ? 8 : n - j;
        memset(t, 0, sizeof t);
        memcpy(t, ls + in + 4u * j, 4u * k);
        const __m256i v = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)t), bs);
        _mm256_storeu_si256((__m256i*)(b->in0 + j), v);
        mx = _mm256_max_epu32(mx, v);
    }
    uint32_t mxa[8], maxidx = 0;
    _mm256_storeu_si256((__m256i*)mxa, mx);
    for (int i = 0; i < 8; i++) if (mxa[i] > maxidx) maxidx = mxa[i];
    if (m) {
        if (maxidx >= (SZ - OBJ) / 128u) return NKR_WRAP;
        const uint32_t ob1 = OBJ + 128u * (maxidx + 1u);
        if (nk_ovl(oq0, oq1, OBJ, ob1) || nk_ovl(cq, cq + 16u, OBJ, ob1)) return NKR_OVERLAP;
    }
    /* the planes of the m volumes */
    {
        __m128 badq = _mm_setzero_ps();
        const __m128 absq = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)), bndq = _mm_set1_ps(1e18f);
        for (uint32_t v = 0; v < m; v++) {
            const uint32_t V = VB + 0x120u * v, np = nk_rd32(ls, V + 0x110);
            if (np > NK_VOL_MAXPL) return NKR_RANGE;
            b->np[v] = np;
            for (int k = 0; k < 3; k++) b->g[v][k] = nk_rd32(ls, V + 0x114u + 4u * (uint32_t)k) > np ? 0xFFFFFFFFu : 0u;
            for (uint32_t k = 0; k < np; k++) {
                const __m128 q = _mm_castsi128_ps(nk_ldi(ls, V + 16u * k));
                badq = _mm_or_ps(badq, _mm_cmpnlt_ps(_mm_and_ps(q, absq), bndq));
                _mm_storeu_ps(b->pl[v][k], q);
            }
        }
        if (_mm_movemask_ps(badq)) return NKR_NAN;
    }

    __m256 bad = _mm256_setzero_ps();
    const __m256 absm = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF)), bnd = _mm256_set1_ps(1e18f), zero = _mm256_setzero_ps();
    uint32_t K = 0, acc[3] = { 0, 0, 0 }, last_keep = 1;
    unsigned long long vols = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t idx = b->in0[i];
        b->kept[K] = idx;
        uint32_t keep = 1, dv = 0;
        if (m) {
            const uint8_t* const o = ls + OBJ + 128u * idx;
#define NK_LD2(a) _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256( \
                      _mm_loadu_si128((const __m128i*)(o + (a)))), _mm_loadu_si128((const __m128i*)(o + (a) + 0x40)), 1), bs))
            const __m256 r0 = NK_LD2(0x00), r1 = NK_LD2(0x10), r2 = NK_LD2(0x20), r3 = NK_LD2(0x30);     /* corners 0 | 4, 1 | 5, 2 | 6, 3 | 7 */
#undef NK_LD2
#define NK_BIG(v) _mm256_cmp_ps(_mm256_and_ps((v), absm), bnd, _CMP_NLT_UQ)
            bad = _mm256_or_ps(bad, _mm256_or_ps(_mm256_or_ps(NK_BIG(r0), NK_BIG(r1)), _mm256_or_ps(NK_BIG(r2), NK_BIG(r3))));
#undef NK_BIG
            const __m256 t0 = _mm256_unpacklo_ps(r0, r1), t1 = _mm256_unpackhi_ps(r0, r1), t2 = _mm256_unpacklo_ps(r2, r3), t3 = _mm256_unpackhi_ps(r2, r3);
            const __m256 CX = _mm256_shuffle_ps(t0, t2, 0x44), CY = _mm256_shuffle_ps(t0, t2, 0xEE), CZ = _mm256_shuffle_ps(t1, t3, 0x44);
            uint32_t v = 0;
            for (; v < m; v++) {
                const uint32_t np = b->np[v];
                const float (*pl)[4] = b->pl[v];
                uint32_t k = 0;
                for (; k < np; k++) {
                    const __m256 d = _mm256_add_ps(_mm256_fmadd_ps(_mm256_broadcast_ss(&pl[k][2]), CZ,
                                                   _mm256_fmadd_ps(_mm256_broadcast_ss(&pl[k][1]), CY, _mm256_mul_ps(_mm256_broadcast_ss(&pl[k][0]), CX))),
                                                   _mm256_broadcast_ss(&pl[k][3]));
                    if (_mm256_movemask_ps(_mm256_cmp_ps(d, zero, _CMP_GT_OQ))) break;
                }
                if (k == np) { keep = 0; dv = v; break; }
            }
            vols += (v < m) ? v + 1u : m;
        }
        if (keep) K++;
        else { acc[0] += b->g[dv][0]; acc[1] += b->g[dv][1]; acc[2] += b->g[dv][2]; }
        last_keep = keep;
    }
    if (_mm256_movemask_ps(bad)) return NKR_NAN;
    const uint32_t nw = K + (last_keep ? 0u : 1u);
    for (uint32_t j = 0; j < nw; j++) nk_wr32(ls, out + 4u * j, b->kept[j]);
    nk_wr32(ls, cq, nk_rd32(ls, cq) + (n - K));
    ret[0] = K; ret[1] = K + acc[0]; ret[2] = K + acc[1]; ret[3] = K + acc[2];
    tl->objs += n; tl->dropped += n - K; tl->vols += vols;
    return NKR_OK;
}

typedef struct { uint8_t* ls; uint32_t ret[4]; int armed; u128 gpr[128]; unsigned long long t0, ticks_native; } nk_vol_cmp;
static _Thread_local nk_vol_cmp nk_vol_c;

/* returns 1 = handled (the caller returns), 0 = run the lifted function, 2 = run it, then call nk_pvs_vol_end */
static int nk_pvs_vol_begin(spu_context* ctx)
{
    const int mode = nk_mode();
    if (mode == 0) return 0;
    if (__builtin_expect(ctx->int_enable && (ctx->event_status & ctx->event_mask), 0)) return 0;   /* an event is pending: the lifted code takes it */
    if (__builtin_expect(!nk_vol_atexit, 0)) { nk_vol_atexit = 1; atexit(nk_vol_print); }
    nk_vol_tl* const tl = &nk_vol_t;
    uint32_t ret[4] = { 0, 0, 0, 0 };
    if (mode == 1) {
        const int rc = nk_vol_core(ctx, ctx->ls, ret, tl);
        tl->calls++;
        if (rc == NKR_OK) { tl->native++; for (int i = 0; i < 4; i++) ctx->gpr[3]._u32[i] = ret[i]; }
        else NK_ADD(nk_vol_st.reason[rc], 1);
        if (__builtin_expect(tl->calls >= 1024, 0)) nk_vol_flush(tl);
        return rc == NKR_OK;
    }
    /* mode 2: the kernel on a copy of the LS, then the lifted function for real (the first PORT_SPU_FUSE_CMP calls) */
    nk_vol_cmp* c = &nk_vol_c;
    c->armed = 0;
    const unsigned nc = NK_ADD(nk_vol_st.calls, 1) + 1;
    if ((int)nc > nkf_cmp_limit()) return 0;
    if (!c->ls) { c->ls = (uint8_t*)malloc(SPU_LS_SIZE); if (!c->ls) return 0; }
    memcpy(c->ls, ctx->ls, SPU_LS_SIZE);
    nk_vol_tl t2; memset(&t2, 0, sizeof t2);
    const unsigned long long t0 = __rdtsc();
    const int rc = nk_vol_core(ctx, c->ls, ret, &t2);
    c->ticks_native = __rdtsc() - t0;
    if (rc != NKR_OK) { NK_ADD(nk_vol_st.reason[rc], 1); return 0; }
    NK_ADD(nk_vol_st.quads, t2.objs);
    NK_ADD(nk_vol_tot.objs, t2.objs); NK_ADD(nk_vol_tot.dropped, t2.dropped); NK_ADD(nk_vol_tot.vols, t2.vols);
    memcpy(c->ret, ret, sizeof c->ret); memcpy(c->gpr, ctx->gpr, sizeof c->gpr); c->armed = 1;
    if (nc == (unsigned)nkf_cmp_limit() || (nc & 0xFFFu) == 0) nk_vol_print();
    c->t0 = __rdtsc();
    return 2;
}

static void nk_pvs_vol_end(spu_context* ctx)
{
    nk_vol_cmp* c = &nk_vol_c;
    if (!c->armed) return;
    c->armed = 0;
    const unsigned long long lifted_ticks = __rdtsc() - c->t0;
    if (g_spu_trampoline_fn) { NK_ADD(nk_vol_st.cmp_skipped, 1); return; }      /* the lifted loop left through an interrupt: not finished */
    NK_ADD(nk_vol_st.timed_calls, 1); NK_ADD(nk_vol_st.timed_quads, (unsigned long long)(nk_rd32(c->ls, c->gpr[3]._u32[0] & SPU_LS_MASK & ~15u) + 1u));
    NK_ADD(nk_vol_st.ticks_native, c->ticks_native); NK_ADD(nk_vol_st.ticks_lifted, lifted_ticks);
    int bad = 0;
    static unsigned logged;
    if (memcmp(ctx->ls, c->ls, SPU_LS_SIZE) != 0) {
        bad = 1;
        for (uint32_t i = 0; i < SPU_LS_SIZE; i++)
            if (ctx->ls[i] != c->ls[i]) {
                if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH pvs_vol: LS %05X lifted %02X native %02X (P %05X)\n", i, ctx->ls[i], c->ls[i], c->gpr[3]._u32[0]);
                break;
            }
    }
    for (int i = 0; i < 4; i++)
        if (ctx->gpr[3]._u32[i] != c->ret[i]) {
            if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH pvs_vol: r3 word %d lifted %u native %u\n", i, ctx->gpr[3]._u32[i], c->ret[i]);
            bad = 1;
        }
    for (int r = 0; r < 128; r++) {
        if (r >= 2 && r < 80) continue;
        if (memcmp(&ctx->gpr[r], &c->gpr[r], 16) != 0) {
            if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH pvs_vol: r%d changed by the lifted function\n", r);
            bad = 1;
        }
    }
    if (bad) NK_ADD(nk_vol_st.cmp_bad, 1); else NK_ADD(nk_vol_st.cmp_ok, 1);
}

/* ===================================================================================================================
 * pvs_fr / pvs_sv / pvs_sw: the three SPHERE STAGES of pvsjob as whole functions (2026-12-09).
 *
 * Stage functions 0x9070, 0x91C0 and 0x94D0 (P = r3, the block pvs_occ and pvs_vol read) test the bounding spheres of a list
 * of objects against planes and compact the list. Each is made of two calls:
 *   0x7BD8 (pvs_cull above): one plane against every group of 4 spheres of the list, counts[] += (distance > radius);
 *   0x7D68: partition(n, in, out, counts, counter, threshold, mode): one object at a time, out[K] = in[i] always, then
 *           K += keep with keep = 1 - ((((count == t) & ~m12) | ((count > t) & m12)) ^ m13) & 1, m12 / m13 = the quadwords at
 *           0xB7C0 / 0xB800 + 16 * mode; the counter word += n - K; r3 = K, and in its three other words the same sum made
 *           with the neighbouring words of counts[] (rotated inside their quadword), of the threshold and of the masks.
 *   0x9070 (pvs_fr): the 6 planes at [P+0x60] + 352 in one chain; partition(threshold 0, mode 1, counter [P+0x80] + 4).
 *   0x91C0 (pvs_sv): for each of the [P+0xA0] volumes V = B + 0x4800 * byte(B + 0x4A0C) + 0x120 * (v & 63), B = [P+0x14], while
 *           objects are left: its [V+0x110] planes, then partition(threshold = the quadword at V+0x110, mode 0, counter
 *           [P+0x80]); the output list [P+0x40] is the next volume's input.
 *   0x94D0 (pvs_sw): the same over the [P+0xC0] volumes V = [P+0x90] + 2304 + 288 v.
 * On the heaviest circuit (Vertigo, 2026-12-09) 0x91C0 alone made 86 % of the pvs_cull calls: ~230 calls of 15 groups and ~38
 * partitions a stage call, each through the lifted glue; the longest pvsjob of the frame spent half of its 7.5 ms there.
 *
 * The kernel: the spheres of the list are read ONCE into four arrays (they follow the list when it is compacted); a volume is
 * then 8 spheres a vector against all its planes, the counts written to the LS as the calls would have left them (every group
 * of 4, the lanes past the end of the list included: they are read through the list words that lie there, as the lifted code
 * does), and a plain loop for the partition. Same operations as pvs_cull on every lane whose sphere and planes are finite and
 * below 1e18 in magnitude (no NaN can come out and the compare is the host's ordered one); a block of 8 with any other value
 * goes through the runtime's own helpers by groups of 4, exactly as pvs_cull does, and a distance that comes out a NaN with a
 * payload makes the whole stage refuse (what it wrote is put back, the lifted stage runs: see pvs_cull). Refused before
 * anything is written: misaligned, out-of-range or overlapping blocks, n = 0 or > 4096, no volume, LS watches armed, shuffle
 * constants of pvs_cull not the expected ones.
 * Registers: r3 = the last partition's four sums; r0, r1 and r80+ are restored by the lifted stage, so they are left alone;
 * the stage's stack frame (the callee-saved registers stored below the stack pointer) is written as the lifted code does.
 * =================================================================================================================== */
#define NK_SS_MAXN 4096
#define NK_SS_MAXPL 32
typedef struct {
    float x[NK_SS_MAXN + 16], y[NK_SS_MAXN + 16], z[NK_SS_MAXN + 16], r[NK_SS_MAXN + 16];
    uint32_t c[NK_SS_MAXN + 16];                              /* the counts of the last chain, as in the LS */
    uint8_t dirty[NK_SS_MAXN + 16];                           /* a component that is not finite and below 1e18 */
    uint8_t s_out[4 * NK_SS_MAXN + 64], s_cnt[4 * NK_SS_MAXN + 64], s_ctr[16];   /* what the stage overwrites, to put back on a refusal */
} nk_ss_buf;
static _Thread_local nk_ss_buf* nk_ss_b;

typedef struct {
    uint8_t* ls; nk_ss_buf* b;
    uint32_t sph, cnt, in, out, ctr, n;                       /* sphere table, counts, lists, counter word (all LS addresses), objects left */
    uint32_t o[4][2];                                         /* what the stage writes: counts, list, counter quadword, stack frame */
    uint32_t nq0;
    int saved, counts_valid;
    __m128i m12, m13;
    uint32_t kv[4];
    unsigned long long tests;
} nk_ss;
typedef struct { unsigned calls, native; unsigned long long objs, tests; } nk_ss_tl;

static inline int nk_ss_hits(const nk_ss* s, uint32_t a0, uint32_t a1)
{
    return nk_ovl(a0, a1, s->o[0][0], s->o[0][1]) || nk_ovl(a0, a1, s->o[1][0], s->o[1][1]) ||
           nk_ovl(a0, a1, s->o[2][0], s->o[2][1]) || nk_ovl(a0, a1, s->o[3][0], s->o[3][1]);
}

/* the spheres of the list entries i0 .. i1-1 (read through the list in the LS, like the lifted code) */
static inline int nk_ss_gather(nk_ss* s, uint32_t i0, uint32_t i1)
{
    nk_ss_buf* const b = s->b;
    const uint32_t M = SPU_LS_MASK & ~0xFu;
    const __m128 absq = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)), bnd = _mm_set1_ps(1e18f);
    for (uint32_t i = i0; i < i1; i++) {
        const uint32_t a = (s->sph + (nk_rd32(s->ls, s->in + 4u * i) << 4)) & M;
        if (__builtin_expect(nk_ss_hits(s, a, a + 16u), 0)) return NKR_OVERLAP;
        const __m128 q = _mm_castsi128_ps(nk_ldi(s->ls, a));
        float t[4];
        _mm_storeu_ps(t, q);
        memcpy(&b->x[i], &t[0], 4); memcpy(&b->y[i], &t[1], 4); memcpy(&b->z[i], &t[2], 4); memcpy(&b->r[i], &t[3], 4);
        b->dirty[i] = (uint8_t)(_mm_movemask_ps(_mm_cmplt_ps(_mm_and_ps(q, absq), bnd)) != 15);
    }
    return NKR_OK;
}

static inline void nk_ss_save(nk_ss* s)
{
    if (s->saved) return;
    memcpy(s->b->s_out, s->ls + s->out, 16u * s->nq0);
    memcpy(s->b->s_cnt, s->ls + s->cnt, 16u * s->nq0);
    memcpy(s->b->s_ctr, s->ls + (s->ctr & ~15u), 16);
    s->saved = 1;
}
static inline int nk_ss_undo(nk_ss* s, int rc)
{
    if (s->saved) {
        memcpy(s->ls + s->out, s->b->s_out, 16u * s->nq0);
        memcpy(s->ls + s->cnt, s->b->s_cnt, 16u * s->nq0);
        memcpy(s->ls + (s->ctr & ~15u), s->b->s_ctr, 16);
    }
    return rc;
}

/* P, the stack pointer and what every stage reads of them; the spheres of the whole list. frame = bytes the stage stores below
 * the stack pointer; ctr_add / mode = what the stage gives the partition. Nothing is written. */
static inline int nk_ss_setup(nk_ss* s, uint8_t* ls, uint32_t P, uint32_t sp, uint32_t frame, uint32_t ctr_add, uint32_t mode)
{
    const uint32_t SZ = SPU_LS_MASK + 1u;
    if (g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0) return NKR_DIAG;
    if ((P & 15u) || P > SZ - 0xD0u || (sp & 15u) || sp < frame || sp > SZ - 0x20u) return NKR_RANGE;
    if (!nk_pvs_pat_ok(ls)) return NKR_PAT;
    const uint32_t n = nk_rd32(ls, P), A = nk_rd32(ls, P + 0x10);
    if (n < 1u) return NKR_RANGE;
    if (n > NK_SS_MAXN) return NKR_BIG;
    if ((A & 3u) || A > SZ - 0x40u) return NKR_RANGE;
    const uint32_t nq = (n + 3u) >> 2, span = 16u * nq, ispan = 16u * (nq + 2u);      /* the lifted plane test reads the list two groups ahead */
    s->ls = ls; s->n = n; s->nq0 = nq;
    s->sph = nk_rd32(ls, A + 0x30); s->cnt = nk_rd32(ls, A + 0x3C);
    s->in = nk_rd32(ls, P + 0x30); s->out = nk_rd32(ls, P + 0x40); s->ctr = nk_rd32(ls, P + 0x80) + ctr_add;
    if ((s->cnt & 15u) || (s->in & 15u) || (s->out & 15u) || (s->ctr & 3u)) return NKR_RANGE;
    if (s->cnt > SZ - span || s->in > SZ - ispan || s->out > SZ - ispan || s->ctr > SZ - 4u) return NKR_WRAP;
    s->o[0][0] = s->cnt; s->o[0][1] = s->cnt + span;
    s->o[1][0] = s->out; s->o[1][1] = s->out + span;
    s->o[2][0] = s->ctr & ~15u; s->o[2][1] = s->o[2][0] + 16u;
    s->o[3][0] = sp - frame; s->o[3][1] = sp + 0x20u;
    for (int i = 0; i < 4; i++)
        for (int j = i + 1; j < 4; j++)
            if (nk_ovl(s->o[i][0], s->o[i][1], s->o[j][0], s->o[j][1])) return NKR_OVERLAP;
    /* what the stage reads must be clear of what it writes (the output list is read in place from the second volume on) */
    if (nk_ss_hits(s, P, P + 0xD0u) || nk_ss_hits(s, A + 0x30u, A + 0x40u) || nk_ss_hits(s, 0xB7C0u, 0xB8D0u)) return NKR_OVERLAP;
    /* (the two groups the lifted plane test reads past the end of a list are not used: they only have to lie inside the LS) */
    if (s->in != s->out && nk_ss_hits(s, s->in, s->in + span)) return NKR_OVERLAP;
    s->m12 = nk_ldi(ls, 0xB7C0u + 16u * mode); s->m13 = nk_ldi(ls, 0xB800u + 16u * mode);
    nk_ss_buf* b = nk_ss_b;
    if (__builtin_expect(!b, 0)) {
        b = nk_ss_b = (nk_ss_buf*)_mm_malloc(sizeof *b, 64);
        if (!b) return NKR_RANGE;
    }
    s->b = b; s->saved = 0; s->counts_valid = 0; s->tests = 0;
    s->kv[0] = s->kv[1] = s->kv[2] = s->kv[3] = 0;
    return nk_ss_gather(s, 0, 4u * nq);
}

/* one chain of plane tests: the np planes at pbase + 16 j against the s->n objects left; counts[] in the LS */
static inline int nk_ss_chain(nk_ss* s, uint32_t pbase, uint32_t np)
{
    uint8_t* const ls = s->ls; nk_ss_buf* const b = s->b;
    const uint32_t SZ = SPU_LS_MASK + 1u;
    const uint32_t nq = (s->n + 3u) >> 2, nl = 4u * nq, p0 = pbase & ~15u;
    if (np > NK_SS_MAXPL) return NKR_RANGE;
    if (pbase >= SZ || p0 + 16u * np > SZ) return NKR_WRAP;
    if (nk_ss_hits(s, p0, p0 + 16u * np)) return NKR_OVERLAP;
    float pt[NK_SS_MAXPL][4];
    const __m128 absq = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)), bnd = _mm_set1_ps(1e18f);
    __m128 pbad = _mm_setzero_ps();
    for (uint32_t j = 0; j < np; j++) {
        const __m128 q = _mm_castsi128_ps(nk_ldi(ls, pbase + 16u * j));
        pbad = _mm_or_ps(pbad, _mm_cmpnlt_ps(_mm_and_ps(q, absq), bnd));
        _mm_storeu_ps(pt[j], q);
    }
    const int pclean = !_mm_movemask_ps(pbad);
    for (uint32_t i = nl; i < nl + 8u; i++) { b->x[i] = b->y[i] = b->z[i] = b->r[i] = 0.0f; b->dirty[i] = 0; }   /* the tail of the last block of 8 */
    for (uint32_t k = 0; k < nl; k += 8) {
        uint64_t dq;
        memcpy(&dq, b->dirty + k, 8);
        if (__builtin_expect(pclean && dq == 0, 1)) {
            const __m256 X = _mm256_loadu_ps(b->x + k), Y = _mm256_loadu_ps(b->y + k), Z = _mm256_loadu_ps(b->z + k), R = _mm256_loadu_ps(b->r + k);
            __m256i acc = _mm256_setzero_si256();
            for (uint32_t j = 0; j < np; j++) {
                const __m256 d = _mm256_add_ps(_mm256_fmadd_ps(Z, _mm256_broadcast_ss(&pt[j][2]),
                                               _mm256_fmadd_ps(Y, _mm256_broadcast_ss(&pt[j][1]), _mm256_mul_ps(X, _mm256_broadcast_ss(&pt[j][0])))),
                                               _mm256_broadcast_ss(&pt[j][3]));
                acc = _mm256_sub_epi32(acc, _mm256_castps_si256(_mm256_cmp_ps(d, R, _CMP_GT_OQ)));
            }
            _mm256_storeu_si256((__m256i*)(b->c + k), acc);
        } else {
            for (uint32_t g = k; g < k + 8u && g < nl; g += 4) {                 /* pvs_cull's own arithmetic, group by group */
                u128 vx, vy, vz, vr;
                memcpy(&vx, b->x + g, 16); memcpy(&vy, b->y + g, 16); memcpy(&vz, b->z + g, 16); memcpy(&vr, b->r + g, 16);
                __m128i acc = _mm_setzero_si128();
                __m128 nan_acc = _mm_setzero_ps();
                for (uint32_t j = 0; j < np; j++) {
                    __m128i pl;
                    memcpy(&pl, pt[j], 16);
                    const u128 PX = nk_u(_mm_shuffle_epi32(pl, 0x00)), PY = nk_u(_mm_shuffle_epi32(pl, 0x55)),
                               PZ = nk_u(_mm_shuffle_epi32(pl, 0xAA)), PW = nk_u(_mm_shuffle_epi32(pl, 0xFF));
                    u128 t = spu_fm(vx, PX);
                    t = spu_fma(vy, PY, t);
                    t = spu_fma(vz, PZ, t);
                    const u128 d = spu_fa(t, PW);
                    const __m128 dps = _mm_castsi128_ps(nk_x(d));
                    const __m128i canon = _mm_or_si128(_mm_cmpeq_epi32(nk_x(d), _mm_set1_epi32((int)0xFFC00000u)), _mm_cmpeq_epi32(nk_x(d), _mm_set1_epi32(0x7FFFFFFF)));
                    nan_acc = _mm_or_ps(nan_acc, _mm_andnot_ps(_mm_castsi128_ps(canon), _mm_cmpunord_ps(dps, dps)));
                    acc = _mm_sub_epi32(acc, nk_x(spu_fcgt(d, vr)));
                }
                if (__builtin_expect(_mm_movemask_ps(nan_acc) != 0, 0)) return NKR_NAN;
                _mm_storeu_si128((__m128i*)(b->c + g), acc);
            }
        }
    }
    nk_ss_save(s);
    for (uint32_t k = 0; k < nq; k++) nk_sti(ls, s->cnt + 16u * k, _mm_loadu_si128((const __m128i*)(b->c + 4u * k)));
    s->counts_valid = 1;
    s->tests += (unsigned long long)s->n * np;
    return NKR_OK;
}

/* the partition of the s->n objects left by their counts: the list compacted into `out`, the spheres with it */
static inline void nk_ss_part(nk_ss* s, __m128i thr)
{
    uint8_t* const ls = s->ls; nk_ss_buf* const b = s->b;
    const uint32_t n = s->n;
    nk_ss_save(s);
    if (!s->counts_valid) {                                   /* no chain yet (a volume without a plane): the counts that lie in the LS */
        const uint32_t nq = (n + 3u) >> 2;
        for (uint32_t k = 0; k < nq; k++) _mm_storeu_si128((__m128i*)(b->c + 4u * k), nk_ldi(ls, s->cnt + 16u * k));
        s->counts_valid = 1;
    }
    const __m128i m12 = s->m12, m13 = s->m13, one = _mm_set1_epi32(1);
    __m128i kv = _mm_setzero_si128();
    uint32_t K = 0;
    for (uint32_t g = 0; g < n; g += 4) {
        const uint32_t e = n - g < 4u ? n - g : 4u;
        __m128i q = _mm_loadu_si128((const __m128i*)(b->c + g));
        for (uint32_t p = 0; p < e; p++) {
            const uint32_t i = g + p;
            const __m128i sel = _mm_or_si128(_mm_andnot_si128(m12, _mm_cmpeq_epi32(q, thr)), _mm_and_si128(m12, _mm_cmpgt_epi32(q, thr)));
            const __m128i keep = _mm_sub_epi32(one, _mm_and_si128(_mm_xor_si128(sel, m13), one));
            uint32_t w;
            memcpy(&w, ls + s->in + 4u * i, 4);
            memcpy(ls + s->out + 4u * K, &w, 4);
            b->x[K] = b->x[i]; b->y[K] = b->y[i]; b->z[K] = b->z[i]; b->r[K] = b->r[i]; b->dirty[K] = b->dirty[i];
            kv = _mm_add_epi32(kv, keep);
            K += (uint32_t)_mm_cvtsi128_si32(keep);
            q = _mm_shuffle_epi32(q, 0x39);                   /* the next object's key first, its quadword's other words after it */
        }
    }
    nk_wr32(ls, s->ctr, nk_rd32(ls, s->ctr) + (n - K));
    _mm_storeu_si128((__m128i*)s->kv, kv);
    s->n = K; s->in = s->out;
}

typedef struct { int16_t off; uint8_t reg; } nk_ss_slot;
static inline void nk_ss_frame(const spu_context* ctx, uint8_t* ls, const nk_ss_slot* f, int nf)
{
    const uint32_t sp = ctx->gpr[1]._u32[0];
    for (int i = 0; i < nf; i++) nk_sti(ls, sp + (uint32_t)(int32_t)f[i].off, nk_x(ctx->gpr[f[i].reg]));
}

/* 0x9070: the six planes of the view */
static __attribute__((noinline)) int nk_fr_core(const spu_context* ctx, uint8_t* ls, uint32_t ret[4], nk_ss_tl* tl)
{
    static const nk_ss_slot fr[] = { { -0x10, 80 }, { -0x20, 81 }, { -0x30, 82 }, { 0x10, 0 }, { -0x50, 1 } };
    const uint32_t P = ctx->gpr[3]._u32[0], SZ = SPU_LS_MASK + 1u;
    nk_ss s;
    int rc = nk_ss_setup(&s, ls, P, ctx->gpr[1]._u32[0], 0x50, 4, 1);
    if (rc != NKR_OK) return rc;
    const uint32_t n0 = s.n, PB = nk_rd32(ls, P + 0x60) + 352u;
    if (PB >= SZ) return NKR_WRAP;
    rc = nk_ss_chain(&s, PB, 6);
    if (rc != NKR_OK) return nk_ss_undo(&s, rc);
    nk_ss_part(&s, _mm_setzero_si128());
    nk_ss_frame(ctx, ls, fr, 5);
    memcpy(ret, s.kv, 16);
    tl->objs += n0; tl->tests += s.tests;
    return NKR_OK;
}

/* 0x91C0 (which = 0) and 0x94D0 (which = 1): the volumes one after the other */
static inline int nk_sv_run(const spu_context* ctx, uint8_t* ls, uint32_t ret[4], nk_ss_tl* tl, int which)
{
    static const nk_ss_slot f0[] = { { -0x10, 80 }, { -0x20, 81 }, { -0x30, 82 }, { -0x40, 83 }, { -0x50, 84 }, { -0x60, 85 }, { -0x70, 86 },
                                     { -0x80, 87 }, { -0x90, 88 }, { 0x10, 0 }, { -0xB0, 1 } };
    static const nk_ss_slot f1[] = { { -0x10, 80 }, { -0x20, 81 }, { -0x30, 82 }, { -0x40, 83 }, { -0x50, 84 }, { -0x60, 85 }, { -0x70, 86 },
                                     { 0x10, 0 }, { -0x90, 1 } };
    const uint32_t P = ctx->gpr[3]._u32[0], SZ = SPU_LS_MASK + 1u;
    if ((P & 15u) || P > SZ - 0xD0u) return NKR_RANGE;
    const uint32_t m = nk_rd32(ls, P + (which ? 0xC0u : 0xA0u));
    if (m == 0) return NKR_RANGE;                              /* the lifted stage: it only stores its frame and answers 0 */
    nk_ss s;
    int rc = nk_ss_setup(&s, ls, P, ctx->gpr[1]._u32[0], which ? 0x90 : 0xB0, 0, 0);
    if (rc != NKR_OK) return rc;
    const uint32_t n0 = s.n;
    const uint32_t B = which ? nk_rd32(ls, P + 0x90) + 2304u : nk_rd32(ls, P + 0x14);
    for (uint32_t v = 0;;) {
        uint32_t V;
        if (which) V = B + 288u * v;
        else {
            const uint32_t sa = B + 0x4A0Cu;
            if (sa >= SZ || nk_ss_hits(&s, sa & ~15u, (sa & ~15u) + 16u)) return nk_ss_undo(&s, NKR_OVERLAP);
            V = B + 0x4800u * ls[sa] + 0x120u * (v & 63u);
        }
        if ((V & 15u) || V > SZ - 0x120u) return nk_ss_undo(&s, NKR_RANGE);
        if (nk_ss_hits(&s, V, V + 0x120u)) return nk_ss_undo(&s, NKR_OVERLAP);
        const __m128i thr = nk_ldi(ls, V + 0x110u);
        const uint32_t np = (uint32_t)_mm_cvtsi128_si32(thr);
        if (np > 17u) return nk_ss_undo(&s, NKR_RANGE);
        if (np) {
            rc = nk_ss_chain(&s, V, np);
            if (rc != NKR_OK) return nk_ss_undo(&s, rc);
        }
        nk_ss_part(&s, thr);
        v++;
        if (v >= m || s.n == 0) break;
        rc = nk_ss_gather(&s, s.n, (s.n + 3u) & ~3u);          /* the lanes past the end of the shorter list: what lies there now */
        if (rc != NKR_OK) return nk_ss_undo(&s, rc);
    }
    if (which) nk_ss_frame(ctx, ls, f1, 9); else nk_ss_frame(ctx, ls, f0, 11);
    memcpy(ret, s.kv, 16);
    tl->objs += n0; tl->tests += s.tests;
    return NKR_OK;
}
static __attribute__((noinline)) int nk_sv_core(const spu_context* ctx, uint8_t* ls, uint32_t ret[4], nk_ss_tl* tl) { return nk_sv_run(ctx, ls, ret, tl, 0); }
static __attribute__((noinline)) int nk_sw_core(const spu_context* ctx, uint8_t* ls, uint32_t ret[4], nk_ss_tl* tl) { return nk_sv_run(ctx, ls, ret, tl, 1); }

/* the three stages share their statistics and their compare mode (id 0 = pvs_fr, 1 = pvs_sv, 2 = pvs_sw) */
typedef int (*nk_ss_core_fn)(const spu_context*, uint8_t*, uint32_t*, nk_ss_tl*);
typedef struct { uint8_t* ls; uint32_t ret[4]; int armed; u128 gpr[128]; unsigned long long t0, ticks_native; uint32_t n; } nk_ss_cmp;
static const char* const nk_ss_name[3] = { "pvs_fr", "pvs_sv", "pvs_sw" };
static nk_stats nk_ss_st[3];
static unsigned long long nk_ss_tests[3];
static _Thread_local nk_ss_tl nk_ss_t[3];
static _Thread_local nk_ss_cmp nk_ss_c[3];
static int nk_ss_atexit;
static void nk_ss_print(void)
{
    for (int i = 0; i < 3; i++) {
        nk_print_stats(nk_ss_name[i], &nk_ss_st[i]);
        fprintf(stderr, "[spu-native]   %s: %llu object x plane tests\n", nk_ss_name[i], nk_ss_tests[i]);
    }
    fflush(stderr);
}
static __attribute__((noinline)) void nk_ss_flush(int id, nk_ss_tl* t)
{
    const unsigned before = NK_ADD(nk_ss_st[id].calls, t->calls);
    NK_ADD(nk_ss_st[id].native, t->native); NK_ADD(nk_ss_st[id].quads, t->objs); NK_ADD(nk_ss_tests[id], t->tests);
    if (((before + t->calls) >> 18) != (before >> 18)) nk_ss_print();
    memset(t, 0, sizeof *t);
}

/* returns 1 = handled (the caller returns), 0 = run the lifted function, 2 = run it, then call nk_ss_end */
static inline int nk_ss_begin(spu_context* ctx, int id, nk_ss_core_fn core)
{
    const int mode = nk_mode();
    if (mode == 0) return 0;
    if (__builtin_expect(ctx->int_enable && (ctx->event_status & ctx->event_mask), 0)) return 0;   /* an event is pending: the lifted code takes it */
    if (__builtin_expect(!nk_ss_atexit, 0)) { nk_ss_atexit = 1; atexit(nk_ss_print); }
    nk_ss_tl* const tl = &nk_ss_t[id];
    uint32_t ret[4] = { 0, 0, 0, 0 };
    if (mode == 1) {
        const int rc = core(ctx, ctx->ls, ret, tl);
        tl->calls++;
        if (rc == NKR_OK) { tl->native++; for (int i = 0; i < 4; i++) ctx->gpr[3]._u32[i] = ret[i]; }
        else NK_ADD(nk_ss_st[id].reason[rc], 1);
        if (__builtin_expect(tl->calls >= 1024, 0)) nk_ss_flush(id, tl);
        return rc == NKR_OK;
    }
    /* mode 2: the kernel on a copy of the LS, then the lifted function for real (the first PORT_SPU_FUSE_CMP calls) */
    nk_ss_cmp* c = &nk_ss_c[id];
    c->armed = 0;
    const unsigned nc = NK_ADD(nk_ss_st[id].calls, 1) + 1;
    if ((int)nc > nkf_cmp_limit()) return 0;
    if (!c->ls) { c->ls = (uint8_t*)malloc(SPU_LS_SIZE); if (!c->ls) return 0; }
    memcpy(c->ls, ctx->ls, SPU_LS_SIZE);
    nk_ss_tl t2;
    memset(&t2, 0, sizeof t2);
    const unsigned long long t0 = __rdtsc();
    const int rc = core(ctx, c->ls, ret, &t2);
    c->ticks_native = __rdtsc() - t0;
    if (rc != NKR_OK) {
        NK_ADD(nk_ss_st[id].reason[rc], 1);
        if (memcmp(c->ls, ctx->ls, SPU_LS_SIZE) != 0) {
            static unsigned logged;
            if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH %s: refused (reason %d) but the LS was written\n", nk_ss_name[id], rc);
            NK_ADD(nk_ss_st[id].cmp_bad, 1);
        }
        return 0;
    }
    NK_ADD(nk_ss_st[id].quads, t2.objs); NK_ADD(nk_ss_tests[id], t2.tests);
    memcpy(c->ret, ret, sizeof c->ret); memcpy(c->gpr, ctx->gpr, sizeof c->gpr); c->armed = 1; c->n = (uint32_t)t2.objs;
    if (nc == (unsigned)nkf_cmp_limit() || (nc & 0xFFFu) == 0) nk_ss_print();
    c->t0 = __rdtsc();
    return 2;
}

static inline void nk_ss_end(spu_context* ctx, int id)
{
    nk_ss_cmp* c = &nk_ss_c[id];
    if (!c->armed) return;
    c->armed = 0;
    const unsigned long long lifted_ticks = __rdtsc() - c->t0;
    if (g_spu_trampoline_fn) { NK_ADD(nk_ss_st[id].cmp_skipped, 1); return; }    /* the lifted stage left through an interrupt: not finished */
    NK_ADD(nk_ss_st[id].timed_calls, 1); NK_ADD(nk_ss_st[id].timed_quads, (unsigned long long)c->n);
    NK_ADD(nk_ss_st[id].ticks_native, c->ticks_native); NK_ADD(nk_ss_st[id].ticks_lifted, lifted_ticks);
    int bad = 0;
    static unsigned logged;
    if (memcmp(ctx->ls, c->ls, SPU_LS_SIZE) != 0) {
        bad = 1;
        for (uint32_t i = 0; i < SPU_LS_SIZE; i++)
            if (ctx->ls[i] != c->ls[i]) {
                if (NK_ADD(logged, 1) < 12)
                    fprintf(stderr, "[spu-native] MISMATCH %s: LS %05X lifted %02X native %02X (P %05X, sp %05X, n %u)\n", nk_ss_name[id], i, ctx->ls[i], c->ls[i],
                            c->gpr[3]._u32[0], c->gpr[1]._u32[0], c->n);
                break;
            }
    }
    for (int i = 0; i < 4; i++)
        if (ctx->gpr[3]._u32[i] != c->ret[i]) {
            if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH %s: r3 word %d lifted %u native %u\n", nk_ss_name[id], i, ctx->gpr[3]._u32[i], c->ret[i]);
            bad = 1;
        }
    for (int r = 0; r < 128; r++) {
        if (r >= 2 && r < 80) continue;
        if (memcmp(&ctx->gpr[r], &c->gpr[r], 16) != 0) {
            if (NK_ADD(logged, 1) < 12) fprintf(stderr, "[spu-native] MISMATCH %s: r%d changed by the lifted function\n", nk_ss_name[id], r);
            bad = 1;
        }
    }
    if (bad) NK_ADD(nk_ss_st[id].cmp_bad, 1); else NK_ADD(nk_ss_st[id].cmp_ok, 1);
}

static int nk_pvs_fr_begin(spu_context* ctx) { return nk_ss_begin(ctx, 0, nk_fr_core); }
static void nk_pvs_fr_end(spu_context* ctx) { nk_ss_end(ctx, 0); }
static int nk_pvs_sv_begin(spu_context* ctx) { return nk_ss_begin(ctx, 1, nk_sv_core); }
static void nk_pvs_sv_end(spu_context* ctx) { nk_ss_end(ctx, 1); }
static int nk_pvs_sw_begin(spu_context* ctx) { return nk_ss_begin(ctx, 2, nk_sw_core); }
static void nk_pvs_sw_end(spu_context* ctx) { nk_ss_end(ctx, 2); }
