/* What the port adds to the registration file of the job modules (scripts/jobmods_tu_106.py puts the two parts into
 * port/spu/jobmods_register_106.c): hand-written, nothing of the game in it. Part 1 goes before the module list. */
#include <string.h>
#include <stdlib.h>
/* port A/B: PORT_JOBMODS_RANGE=lo-hi registers only those image ids */
/* port: PORT_JOBMODS_EXCLUDE=a,b-c,... leaves those ids to the interpreter (hand edit, redo
 * after regenerating this file). */
static int jm_in_list(const char* e, int id) {
    while (e && *e) { int lo = atoi(e); int hi = lo; const char* p = e; while (*p >= '0' && *p <= '9') p++;
        if (*p == '-') { hi = atoi(p + 1); p++; while (*p >= '0' && *p <= '9') p++; }
        if (id >= lo && id <= hi) return 1;
        e = (*p == ',') ? p + 1 : NULL; }
    return 0; }
/* Length of a job module's code: up to the first run of >= 1 KB of zero bytes (its BSS and
 * buffers, which the job DMAs into; a GET there must not drop the lifted residency). */
static uint32_t jm_code_len(const uint8_t* b, uint32_t n)
{
    uint32_t run = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (b[i]) { run = 0; continue; }
        if (++run >= 1024) { uint32_t end = i + 1 - run; return (end + 15u) & ~15u; }
    }
    return n;
}
static uint32_t jm_span(uint32_t seg_lsa, uint32_t base, uint32_t len, uint32_t span)
{
    if (getenv("PORT_JOBMODS_FULLSPAN")) return span;   /* old behaviour, for A/B */
    uint32_t s = seg_lsa - base + len;
    return s < span ? s : span;
}
static int jm_on(int id) { if (jm_in_list(getenv("PORT_JOBMODS_EXCLUDE"), id)) return 0;
    const char* e = getenv("PORT_JOBMODS_RANGE"); if (!e) return 1;
    int lo = atoi(e); const char* d = strchr(e, '-'); int hi = d ? atoi(d + 1) : lo; return id >= lo && id <= hi; }
/* ==== part 2: the constructor, in place of the generated one ==== */
#include <stdlib.h>
__attribute__((constructor)) static void port_jobmods_register_ctor(void)
{
    /* port: PORT_JOBMODS=1 (run.bat's default since 2026-11-20: all 39 boot and race once their
     * verified regions cover all their lifted code, scripts/relift_jobmods.py); unset or 0 = all
     * jobs interpreted. PORT_JOBMODS_RANGE=lo-hi / _EXCLUDE=a,b-c restrict (bisection). */
    { const char* e = getenv("PORT_JOBMODS"); if (!e || e[0] == '0') return; }
    port_jobmods_register_all();
}
