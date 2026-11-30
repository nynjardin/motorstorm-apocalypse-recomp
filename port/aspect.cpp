/* MotorStorm port -- the shape of the picture (1.06 build only).
 *
 * The title asks one function for the display's aspect ratio (1.06: func_005BE690, 23 call sites): it
 * returns 4/3, or 16/9 when the video mode's aspect byte is 2 (table at 0x005BE688). The cameras take it
 * when they are made, so it must be right from the start: a value written in memory during a race
 * changes nothing (tried 2026-11-30).
 *
 *   PORT_ASPECT=<w>:<h> | <w>x<h> | <ratio>   what that function answers (e.g. 32:9, 5120x1440, 2.3889).
 *                                             Unset: the game's own answer.
 * Entry hook (port/func_hooks_106.txt; redo scripts/func_hooks.py after a relift). */
#include "ppu_recomp.h"

#include <cstdio>
#include <cstdlib>

#ifdef PORT_V106
namespace {
double asked_aspect()
{
    static double s = -1.0;
    if (s < 0.0) {
        s = 0.0;
        if (const char* e = std::getenv("PORT_ASPECT"); e && *e) {
            double w = 0.0, h = 0.0;
            if (std::sscanf(e, "%lf:%lf", &w, &h) == 2 || std::sscanf(e, "%lfx%lf", &w, &h) == 2) {
                if (h > 0.0) s = w / h;
            } else if (std::sscanf(e, "%lf", &w) == 1) s = w;
            if (s < 1.0 || s > 8.0) s = 0.0;
            std::fprintf(stderr, "[port] PORT_ASPECT=%s: aspect ratio %.6f%s\n", e, s, s > 0.0 ? "" : " (ignored)");
        }
    }
    return s;
}
}   // namespace

int port_hook_005BE690(ppu_context* c)
{
    const double a = asked_aspect();
    if (a <= 0.0) return 0;
    c->fpr[1] = (double)(float)a;
    return 1;
}
#endif
