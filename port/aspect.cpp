/* MotorStorm port -- the shape of the picture (1.06 build only).
 *
 * The title asks one function for the display's aspect ratio (1.06: func_005BE690, 23 call sites): it
 * returns 4/3, or 16/9 when the video mode's aspect byte is 2 (table at 0x005BE688). The cameras take it
 * when they are made, so it must be right from the start: a value written in memory during a race
 * changes nothing (tried 2026-11-30).
 *
 * Not every caller wants the real shape. The projection is cot(fov_y / 2) over the ratio (vertical field
 * fixed: a wider picture shows more on the sides), but some callers correct for 4/3 against 16/9 with it,
 * e.g. func_0044D150: zoom = 1 + 2 * (0.5 / ratio - 0.5 / 1.778), which is 1 at 16/9, 1.19 at 4/3 and
 * 0.72 at 32/9: the picture zoomed in (the user's first look, 2026-11-30). Those must keep 16/9.
 *
 *   PORT_ASPECT=<w>:<h> | <w>x<h> | <ratio>   what that function answers (e.g. 32:9, 5120x1440, 2.3889).
 *                                             Unset: the game's own answer.
 *   PORT_ASPECT_NOT=<lr>,<lr>...   return addresses (hex) that keep the game's own answer.
 *   PORT_ASPECT_ONLY=<lr>,<lr>...  when set, only these return addresses get PORT_ASPECT.
 *   PORT_ASPECT_TRACE=1            logs each calling address the first time, then its count at powers of 4.
 * Entry hook (port/func_hooks_106.txt; redo scripts/func_hooks.py after a relift). */
#include "ppu_recomp.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef PORT_V106
extern "C" int rsx_d3d12_wide_scene(void);      /* toolkit patch #97: the scene fills a wide backbuffer now */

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

struct LrList {
    uint32_t v[32];
    int n = 0;
    explicit LrList(const char* name)
    {
        const char* e = std::getenv(name);
        while (e && *e && n < 32) {
            char* end = nullptr;
            const unsigned long x = std::strtoul(e, &end, 16);
            if (end == e) break;
            v[n++] = (uint32_t)x;
            e = (*end == ',') ? end + 1 : end;
        }
    }
    bool has(uint32_t lr) const
    {
        for (int i = 0; i < n; i++) if (v[i] == lr) return true;
        return false;
    }
};

void trace(uint32_t lr, bool wide)
{
    static std::atomic<uint32_t> s_lr[32];
    static std::atomic<uint32_t> s_n[32];
    for (int i = 0; i < 32; i++) {
        uint32_t cur = s_lr[i].load(std::memory_order_relaxed);
        if (cur == 0 && s_lr[i].compare_exchange_strong(cur, lr)) cur = lr;
        if (cur != lr) continue;
        const uint32_t n = s_n[i].fetch_add(1, std::memory_order_relaxed) + 1;
        if ((n & (n - 1)) == 0 && (n & 0x55555555u))
            std::fprintf(stderr, "[aspect] lr 0x%08X: call %u, %s\n", lr, n, wide ? "wide" : "game's own");
        return;
    }
}
}   // namespace

/* The engine's perspective builder, func_006626C0(object, f1 = VERTICAL field of view, f2 = aspect ratio,
 * f3 = near, f4 = far): m11 = cot(f1 / 2), m00 = m11 / f2 (seen on the default cameras: 90 degrees, 16/9 ->
 * 0.5625, 1). Two callers; func_006628E0 = the scene cameras, every frame, and the frustum planes are made
 * from the same object right after. The race camera itself holds a HORIZONTAL field and derives f1 from it
 * with the ratio the aspect getter gave: told 32:9 there, the vertical field fell from 50 to 26 degrees (a
 * zoom, the user's first look, 2026-11-30). So the game keeps believing in 16:9 (its cameras, 2D layouts and
 * 4/3 corrections stay as they are) and only the ratio handed to this builder is multiplied by
 * R = PORT_ASPECT / (16/9), for a camera that has the display's own 16:9 shape: same vertical field, a wider
 * horizontal one. (Widening f1 as well was wrong: everything shrank, tried the same evening.)
 * PORT_ASPECT_GETTER=1 also answers PORT_ASPECT from the aspect getter (the first experiment). */
int port_hook_006626C0(ppu_context* c)
{
    const double a = asked_aspect();
    if (a <= 0.0) return 0;
    static const bool s_trace = [] { const char* e = std::getenv("PORT_ASPECT_TRACE"); return e && *e && *e != '0'; }();
    const double fov = c->fpr[1], ratio = c->fpr[2], r = a / (16.0 / 9.0);
    /* Only while the backend shows the scene over the whole width (a race: toolkit patch #97); in the menus
     * everything stays 16:9 between black bands. PORT_ASPECT_ALWAYS=1: whatever the backend says. */
    static const bool s_always = [] { const char* e = std::getenv("PORT_ASPECT_ALWAYS"); return e && *e && *e != '0'; }();
    const bool ours = ratio > (16.0 / 9.0) * 0.97 && ratio < (16.0 / 9.0) * 1.03 && fov > 0.01 && fov < 3.0 &&
                      (s_always || rsx_d3d12_wide_scene());
    if (s_trace) {
        static std::atomic<unsigned> n{0};
        const unsigned k = n.fetch_add(1, std::memory_order_relaxed);
        if (k < 12 || (k & (k - 1)) == 0)
            std::fprintf(stderr, "[aspect] perspective %u: fov %.5f ratio %.5f near %.4f far %.1f lr 0x%08X%s\n", k, fov, ratio,
                         c->fpr[3], c->fpr[4], (uint32_t)c->lr, ours ? " -> widened" : "");
    }
    if (ours) c->fpr[2] = (double)(float)(ratio * r);
    return 0;
}

int port_hook_005BE690(ppu_context* c)
{
    const double a = asked_aspect();
    if (a <= 0.0) return 0;
    static const bool s_getter = [] { const char* e = std::getenv("PORT_ASPECT_GETTER"); return e && *e && *e != '0'; }();
    static const LrList s_not("PORT_ASPECT_NOT"), s_only("PORT_ASPECT_ONLY");
    static const bool s_trace = [] { const char* e = std::getenv("PORT_ASPECT_TRACE"); return e && *e && *e != '0'; }();
    const uint32_t lr = (uint32_t)c->lr;
    const bool wide = s_getter && (s_only.n ? s_only.has(lr) : !s_not.has(lr));
    if (s_trace) trace(lr, wide);
    if (!wide) return 0;
    c->fpr[1] = (double)(float)a;
    return 1;
}
#endif
