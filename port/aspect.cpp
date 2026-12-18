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
extern "C" int rsx_d3d12_wide_on(void);         /* the swap chain is wider than the guest's display */
extern "C" void rsx_d3d12_set_photo_unwiden(float k); /* toolkit patch #120: undone in the photo mode surfaces */
extern "C" void rsx_d3d12_set_wide_scene(int on);
extern "C" void rsx_d3d12_set_camera_proj(float fov_y, float znear, float zfar); /* toolkit patch #127 */

namespace {
/* "A race is on", from the title itself. Its states (data/gamestate/gamestates.xml) each name a GameConfig
 * and a config says <IsRaceConfig setting="true|false"/>: true for race, quickrace, noperkrace, onlinerace;
 * false for mainmenu and all that derive from it (menus, vehicle select, garage, cutscenes, preloading).
 * The parser (func_001ABB20) stores it at GameConfig + 0x116C; a state change (func_002AD5D4) copies the
 * new state's config into the application's current one (func_001AAA2C: object + 0x14), reached from the
 * global at 0x012ECE5C: [[[0x012ECE5C] + 0x298] + 0xE8] + 0x14. A std::string at + 0x1050 (capacity at
 * + 0x1064, inline under 16) is read for the log. 1.06 addresses. Seen 2026-12-01: menus 0, loading and
 * race and pause 1, back to the menus 0.
 * Returns -1 while the objects are not there yet (boot). */
int race_config(char* name, size_t name_size)
{
    auto ok = [](uint32_t p) { return p >= 0x10000u && p < 0xC0000000u; };
    const uint32_t app = vm_read32(0x012ECE5Cu);
    if (!ok(app)) return -1;
    const uint32_t game = vm_read32(app + 0x298);
    if (!ok(game)) return -1;
    const uint32_t holder = vm_read32(game + 0xE8);
    if (!ok(holder)) return -1;
    const uint32_t cfg = holder + 0x14;
    if (name && name_size) {
        uint32_t s = cfg + 0x1050;
        if (vm_read32(cfg + 0x1064) >= 0x10) s = vm_read32(s);
        size_t i = 0;
        if (ok(s))
            for (; i + 1 < name_size; i++) {
                const char ch = (char)vm_read8(s + (uint32_t)i);
                if (ch < 0x20 || ch > 0x7E) break;
                name[i] = ch;
            }
        name[i] = 0;
    }
    return vm_read8(cfg + 0x116C) ? 1 : 0;
}

/* Tells the backend, at each change (and logs it: the scripts can wait for the line). */
void follow_race_config()
{
    static std::atomic<int> s_last{-2};
    static const int s_force = [] { const char* e = std::getenv("PORT_WIDE_SCENE"); return (e && *e) ? std::atoi(e) : -1; }();
    char name[48];
    const int now = race_config(name, sizeof name);
    if (now == s_last.load(std::memory_order_relaxed)) return;
    s_last.store(now, std::memory_order_relaxed);
    /* PORT_WIDE_SCENE=0 | 1: the scene never / always fills the width, whatever the state (tests). */
    rsx_d3d12_set_wide_scene(s_force >= 0 ? s_force : now > 0);
    /* (the string is empty in the menus and names the pre-race camera file in a race: not the config's
     * name as first thought, kept in the line because it tells the circuit) */
    std::fprintf(stderr, "[aspect] game config%s%s: %s\n", now > 0 && name[0] ? " with " : "", now > 0 ? name : "",
                 now > 0 ? "a race, the scene fills the width" : "not a race, everything in the centred 16:9");
}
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
    /* The scene camera's projection for the frame generation (toolkit patch #127): the 16:9 cameras only
     * (the photo and scene cameras; shadow and other cameras have other shapes). */
    { static const bool s_ct = [] { const char* e = std::getenv("PORT_CAM_TRACE"); return e && *e && *e != '0'; }();
      static std::atomic<unsigned> n{0};
      if (s_ct) { const unsigned k = n.fetch_add(1, std::memory_order_relaxed);
          if (k < 40) std::fprintf(stderr, "[cam] perspective %u: fov %.5f ratio %.5f near %.4f far %.1f lr 0x%08X obj 0x%08X\n",
                                   k, c->fpr[1], c->fpr[2], c->fpr[3], c->fpr[4], (uint32_t)c->lr, (uint32_t)c->gpr[3]); } }
    /* Only the scene camera (called from func_006628E0 every frame, lr 0x00662924 in the 1.06); its planes
     * are negative (right-handed view space: near -0.1, far -21000 on the bridge). */
    if ((uint32_t)c->lr == 0x00662924u && c->fpr[1] > 0.01 && c->fpr[1] < 3.0 &&
        std::fabs(c->fpr[4]) > std::fabs(c->fpr[3]) && c->fpr[3] != 0.0)
        rsx_d3d12_set_camera_proj((float)c->fpr[1], (float)std::fabs(c->fpr[3]), (float)std::fabs(c->fpr[4]));
    const double a = asked_aspect();
    if (a <= 0.0) return 0;
    static const bool s_trace = [] { const char* e = std::getenv("PORT_ASPECT_TRACE"); return e && *e && *e != '0'; }();
    const double fov = c->fpr[1], ratio = c->fpr[2], r = a / (16.0 / 9.0);
    if (rsx_d3d12_wide_on()) follow_race_config();
    /* Only while the backend shows the scene over the whole width (a race: toolkit patch #97); in the menus
     * everything stays 16:9 between black bands. PORT_ASPECT_ALWAYS=1: whatever the backend says. */
    static const bool s_always = [] { const char* e = std::getenv("PORT_ASPECT_ALWAYS"); return e && *e && *e != '0'; }();
    /* The two-player split screen (2026-12-18) draws each view in 1/sqrt(2) of the width over half the height
     * (the title's own pillarbox, PS3 too): its cameras are 16:9 x sqrt(2) = 2.514. The backend stretches the
     * scene the same way in a race, so they are widened by the same factor (without it: everything twice too
     * wide in both views). Four players: quarters, 16:9 already. */
    const double kSplit2 = (16.0 / 9.0) * 1.41421356;
    const bool shaped = (ratio > (16.0 / 9.0) * 0.97 && ratio < (16.0 / 9.0) * 1.03) ||
                        (ratio > kSplit2 * 0.99 && ratio < kSplit2 * 1.01);
    const bool ours = shaped && fov > 0.01 && fov < 3.0 && (s_always || rsx_d3d12_wide_scene());
    if (s_trace) {
        static std::atomic<unsigned> n{0};
        const unsigned k = n.fetch_add(1, std::memory_order_relaxed);
        if (k < 12 || (k & (k - 1)) == 0)
            std::fprintf(stderr, "[aspect] perspective %u: fov %.5f ratio %.5f near %.4f far %.1f lr 0x%08X%s\n", k, fov, ratio,
                         c->fpr[3], c->fpr[4], (uint32_t)c->lr, ours ? " -> widened" : "");
    }
    /* The photo mode shoots this camera into a 16:9 surface in main memory: the backend undoes the
     * widening there (toolkit patch #120), the photo keeps the 16:9 shape of the game's own view. */
    if (shaped) rsx_d3d12_set_photo_unwiden(ours ? (float)r : 0.0f);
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
