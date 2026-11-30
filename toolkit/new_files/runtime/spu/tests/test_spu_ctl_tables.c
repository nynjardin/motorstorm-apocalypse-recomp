/* Local patch #92: the table forms of the generate-controls helpers (cbd/chd/cwd/cdd and their
 * indexed forms) against the reference forms, every position and a few addresses around it.
 *   clang-cl /O2 /arch:AVX2 /I runtime\spu /I include runtime\spu\tests\test_spu_ctl_tables.c
 * Prints "ok" and returns 0, or the first difference and 1. */
#include <stdio.h>
#include <string.h>
#include "spu_helpers.h"

static int same(u128 a, u128 b) { return memcmp(&a, &b, 16) == 0; }

static int fail(const char* what, int pos, u128 got, u128 want)
{
    printf("DIFF %s pos=%d got %08X %08X %08X %08X want %08X %08X %08X %08X\n", what, pos,
           got._u32[0], got._u32[1], got._u32[2], got._u32[3],
           want._u32[0], want._u32[1], want._u32[2], want._u32[3]);
    return 1;
}

int main(void)
{
    long n = 0;
    for (int pos = -70000; pos <= 70000; pos++) {
        if (!same(spu_cbd_pos(pos), spu_cbd_pos_ref(pos))) return fail("cbd", pos, spu_cbd_pos(pos), spu_cbd_pos_ref(pos));
        if (!same(spu_chd_pos(pos), spu_chd_pos_ref(pos))) return fail("chd", pos, spu_chd_pos(pos), spu_chd_pos_ref(pos));
        if (!same(spu_cwd_pos(pos), spu_cwd_pos_ref(pos))) return fail("cwd", pos, spu_cwd_pos(pos), spu_cwd_pos_ref(pos));
        if (!same(spu_cdd_pos(pos), spu_cdd_pos_ref(pos))) return fail("cdd", pos, spu_cdd_pos(pos), spu_cdd_pos_ref(pos));
        n += 4;
    }
    /* The instruction forms, through their operands. */
    for (uint32_t a = 0; a < 64; a++)
        for (uint32_t b = 0; b < 64; b += 3) {
            u128 ra, rb; memset(&ra, 0xA5, 16); memset(&rb, 0x5A, 16);
            ra._u32[0] = 0x3F000u + a; rb._u32[0] = 0xFFFFFFF0u + b;
            const int pos = (int)(ra._u32[0] + rb._u32[0]);
            if (!same(spu_cbx(ra, rb), spu_cbd_pos_ref(pos))) return fail("cbx", pos, spu_cbx(ra, rb), spu_cbd_pos_ref(pos));
            if (!same(spu_chx(ra, rb), spu_chd_pos_ref(pos))) return fail("chx", pos, spu_chx(ra, rb), spu_chd_pos_ref(pos));
            if (!same(spu_cwx(ra, rb), spu_cwd_pos_ref(pos))) return fail("cwx", pos, spu_cwx(ra, rb), spu_cwd_pos_ref(pos));
            if (!same(spu_cdx(ra, rb), spu_cdd_pos_ref(pos))) return fail("cdx", pos, spu_cdx(ra, rb), spu_cdd_pos_ref(pos));
            const int i7 = (int)b - 32, p2 = (int)ra._u32[0] + i7;
            if (!same(spu_cbd(ra, i7), spu_cbd_pos_ref(p2))) return fail("cbd i7", p2, spu_cbd(ra, i7), spu_cbd_pos_ref(p2));
            if (!same(spu_chd(ra, i7), spu_chd_pos_ref(p2))) return fail("chd i7", p2, spu_chd(ra, i7), spu_chd_pos_ref(p2));
            if (!same(spu_cwd(ra, i7), spu_cwd_pos_ref(p2))) return fail("cwd i7", p2, spu_cwd(ra, i7), spu_cwd_pos_ref(p2));
            if (!same(spu_cdd(ra, i7), spu_cdd_pos_ref(p2))) return fail("cdd i7", p2, spu_cdd(ra, i7), spu_cdd_pos_ref(p2));
            n += 8;
        }
    printf("ok: %ld comparisons\n", n);
    return 0;
}
