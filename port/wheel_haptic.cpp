/* wheel_haptic.cpp -- the forces the title gives its G27 (wheel_force.h), on the player's own wheel, through SDL2.
 *
 *   PORT_WHEEL_FFB=<0-100>   the most the forces may reach, in percent of what the wheel can do; 30 without the variable, 0 = off.
 *                            A direct drive wheel can hurt: the limit is applied here, to each effect and to their sum, whatever
 *                            the title or the wheel's driver say.
 *   PORT_WHEEL_FFB_INVERT=1  the wheel pushes the wrong way (the launcher's test tells: it must pull to the LEFT).
 *   WHEEL_FFB_LOG=1          writes what is played to the log, with or without a wheel that has motors (tests).
 *
 * Forces go through only while the game's window is the active one AND the race clock moves: none in the menus, on pause, in
 * another window, or with a frozen game. They stop at once and come back over RAMP_MS. An effect lasts one second and is
 * started again before that: with the exe stopped dead, the wheel lets go by itself. */

#include "wheel.h"
#include "wheel_force.h"

#include <atomic>
#include <cstdio>
#include <mutex>

namespace {
std::mutex      g_lock;
WheelForceModel g_model;                           /* written by the title's side, read by the SDL thread */
}

void wheel_force_command(const unsigned char* b, unsigned length)
{
    static std::atomic<int> said{0};
    bool unknown = false;
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_model.command(b, length, &unknown);
    }
    if (unknown && said.fetch_add(1) < 10) std::fprintf(stderr, "[wheel] force of kind %02X not played\n", b[1]);
}

void wheel_force_reset(void)
{
    std::lock_guard<std::mutex> l(g_lock);
    g_model.reset();
}

#if defined(_WIN32) && defined(PORT_HAVE_SDL2)
#define SDL_MAIN_HANDLED
#include <SDL.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "ppu_recomp.h"
#include "title_addrs.h"

namespace {

constexpr DWORD RAMP_MS = 400;
constexpr DWORD LENGTH_MS = 1000, RENEW_MS = 400;  /* an effect's life, and when it is started again */
constexpr DWORD LEVEL_MS = 4, CONDITION_MS = 20;   /* at most one change per ... */
constexpr DWORD CLOCK_MS = 250;                    /* the race clock stood still that long: no race */

struct Effect {
    int id = -1;
    SDL_HapticEffect last;
    DWORD changed = 0, started = 0;
};

SDL_Haptic* g_haptic;
unsigned    g_can;
Effect      g_level, g_slot[4];
bool        g_active;                              /* something may be playing */
float       g_gate;
int         g_errors[3];                           /* in a row, per kind of effect */
std::atomic<bool> g_open{false}, g_quit{false}, g_quiet{false};

float strength()
{
    static const float s = [] {
        const char* e = std::getenv("PORT_WHEEL_FFB");
        const int n = e && *e ? std::atoi(e) : 30;
        return (float)(n < 0 ? 0 : n > 100 ? 100 : n) / 100.0f;
    }();
    return s;
}
bool flag(const char* name)
{
    const char* e = std::getenv(name);
    return e && *e == '1';
}

Sint16 s16(float v) { return (Sint16)(v > 1 ? 32767 : v < -1 ? -32767 : v * 32767); }
Uint16 u16(float v) { return (Uint16)(v > 1 ? 65535 : v < 0 ? 0 : v * 65535); }

/* The game is played, now: its window is active and the race clock moves. */
const char* why_not()
{
    static uint32_t last;
    static DWORD moved;
    static bool ever;
    const DWORD now = GetTickCount();
    if (vm_base) {
        uint32_t v;
        std::memcpy(&v, vm_base + T_RACE_CLOCK, 4);
        if (v != last) { last = v; if (v) { moved = now; ever = true; } }
    }
    DWORD pid = 0;
    if (const HWND w = GetForegroundWindow()) GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId()) return "the window is not active";
    if (!ever || now - moved > CLOCK_MS) return "no race, or on pause";
    return nullptr;
}

void drop(Effect& e)
{
    if (e.id >= 0 && g_haptic) SDL_HapticDestroyEffect(g_haptic, e.id);
    e = Effect();
}

void all_off()
{
    if (g_haptic && g_active) {
        SDL_HapticStopAll(g_haptic);
        for (Effect& e : g_slot) drop(e);
        drop(g_level);
    }
    g_active = false;
    g_gate = 0;
}

void play(Effect& e, const SDL_HapticEffect& want, DWORD period)
{
    const DWORD now = GetTickCount();
    if (e.id >= 0 && e.last.type != want.type) drop(e);
    bool ok = true;
    if (e.id < 0) {
        SDL_HapticEffect first = want;
        e.id = SDL_HapticNewEffect(g_haptic, &first);
        ok = e.id >= 0 && SDL_HapticRunEffect(g_haptic, e.id, 1) == 0;
        e.last = want;
        e.changed = e.started = now;
    } else {
        if (std::memcmp(&e.last, &want, sizeof want) != 0 && now - e.changed >= period) {
            SDL_HapticEffect next = want;
            ok = SDL_HapticUpdateEffect(g_haptic, e.id, &next) == 0;
            e.last = want;
            e.changed = now;
        }
        if (now - e.started >= RENEW_MS) {
            ok = SDL_HapticRunEffect(g_haptic, e.id, 1) == 0 && ok;
            e.started = now;
        }
    }
    g_active = true;
    int& errors = g_errors[want.type == SDL_HAPTIC_CONSTANT ? 0 : want.type == SDL_HAPTIC_SPRING ? 1 : 2];
    if (ok) { errors = 0; return; }
    if (errors < 3) std::fprintf(stderr, "[wheel] force: %s\n", SDL_GetError());
    drop(e);                                       /* not left playing with an old value */
    if (++errors == 50) {
        std::fprintf(stderr, "[wheel] effect %#x does not get through: no longer tried\n", want.type);
        g_can &= ~(unsigned)want.type;
    }
}

void log_out(const WheelForces& f, float position)
{
    static const bool on = flag("WHEEL_FFB_LOG");
    static DWORD next;
    static int lines;
    if (!on || (LONG)(GetTickCount() - next) < 0 || lines++ > 3000) return;
    next = GetTickCount() + 50;
    std::fprintf(stderr, "[wheel] out: at %+.3f level %+.3f", position, f.level);
    for (int i = 0; i < 4; i++) {
        const WheelCondition& c = f.slot[i];
        if (c.kind == WheelCondition::SPRING)
            std::fprintf(stderr, " | spring %d: %+.2f +-%.2f k %.2f %.2f max %.2f", i, c.centre, c.dead, c.left, c.right, c.limit);
        else if (c.kind == WheelCondition::DAMPER)
            std::fprintf(stderr, " | damper %d: k %.2f %.2f max %.2f", i, c.left, c.right, c.limit);
    }
    std::fprintf(stderr, "\n");
}

/* exit() on another thread: the SDL thread still runs, it stops the motors. */
void at_exit()
{
    g_quit = true;
    for (int i = 0; i < 100 && g_open && !g_quiet; i++) Sleep(1);
}

} // namespace

void wheel_haptic_open(void* joystick)
{
    if (strength() <= 0) {
        std::fprintf(stderr, "[wheel] force feedback off (PORT_WHEEL_FFB=0)\n");
        return;
    }
    if (!SDL_WasInit(SDL_INIT_HAPTIC) && SDL_InitSubSystem(SDL_INIT_HAPTIC) < 0) {
        std::fprintf(stderr, "[wheel] no force feedback: %s\n", SDL_GetError());
        return;
    }
    g_haptic = SDL_HapticOpenFromJoystick((SDL_Joystick*)joystick);
    if (!g_haptic) {
        std::fprintf(stderr, "[wheel] no force feedback on this wheel: %s\n", SDL_GetError());
        return;
    }
    g_can = SDL_HapticQuery(g_haptic);
    std::memset(g_errors, 0, sizeof g_errors);
    g_open = true;
    static std::once_flag once;
    std::call_once(once, [] { std::atexit(at_exit); });
    std::fprintf(stderr, "[wheel] force feedback at %d %%%s: level %s, spring %s, damper %s\n", (int)(strength() * 100 + 0.5f),
                 flag("PORT_WHEEL_FFB_INVERT") ? ", inverted" : "", g_can & SDL_HAPTIC_CONSTANT ? "yes" : "NO",
                 g_can & SDL_HAPTIC_SPRING ? "yes" : "NO", g_can & SDL_HAPTIC_DAMPER ? "yes" : "NO");
}

void wheel_haptic_close(void)
{
    if (!g_haptic) return;
    all_off();
    SDL_HapticClose(g_haptic);
    g_haptic = nullptr;
    g_open = false;
}

void wheel_haptic_tick(float position, int from, int to, bool in_use)
{
    static DWORD last = GetTickCount();
    static const char* why = "";
    static int said;
    const DWORD now = GetTickCount(), passed = now - last;
    last = now;
    if (g_quit) {
        all_off();
        g_quiet = true;
        return;
    }
    const char* no = in_use ? why_not() : "the title does not read the wheel";
    if (no != why) {
        why = no;
        if (said++ < 60) std::fprintf(stderr, "[wheel] forces %s%s%s\n", no ? "off (" : "on", no ? no : "", no ? ")" : "");
    }
    if (no) return all_off();
    g_gate += (float)passed / (float)RAMP_MS;
    if (g_gate > 1) g_gate = 1;

    WheelForces f;
    {
        std::lock_guard<std::mutex> l(g_lock);
        f = g_model.render(position, strength() * g_gate);
    }
    log_out(f, position);
    if (!g_haptic) return;

    /* From the wheel as the title sees it to the device's own axis: `from` is its full left, `to` its full right. */
    const bool mirrored = to < from;
    const float half = (float)std::abs(to - from) / 65535.0f, middle = ((float)from + (float)to + 1) / 65535.0f;
    static const bool invert = flag("PORT_WHEEL_FFB_INVERT");
    if (g_can & SDL_HAPTIC_CONSTANT) {
        SDL_HapticEffect e;
        std::memset(&e, 0, sizeof e);
        e.type = SDL_HAPTIC_CONSTANT;
        e.constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
        e.constant.length = LENGTH_MS;
        e.constant.level = s16(mirrored != invert ? -f.level : f.level);
        play(g_level, e, LEVEL_MS);
    }
    for (int i = 0; i < 4 && g_haptic; i++) {
        const WheelCondition& c = f.slot[i];
        const unsigned type = c.kind == WheelCondition::SPRING ? SDL_HAPTIC_SPRING : c.kind == WheelCondition::DAMPER ? SDL_HAPTIC_DAMPER : 0;
        if (!type || !(g_can & type)) { drop(g_slot[i]); continue; }
        SDL_HapticEffect e;
        std::memset(&e, 0, sizeof e);
        e.type = (Uint16)type;
        e.condition.direction.type = SDL_HAPTIC_STEERING_AXIS;
        e.condition.length = LENGTH_MS;
        e.condition.right_sat[0] = e.condition.left_sat[0] = u16(c.limit);
        const float k = type == SDL_HAPTIC_SPRING && half > 0.01f ? 1 / half : 1;     /* same push for the same turn */
        e.condition.right_coeff[0] = s16((mirrored ? c.left : c.right) * k);
        e.condition.left_coeff[0] = s16((mirrored ? c.right : c.left) * k);
        if (type == SDL_HAPTIC_SPRING) {
            e.condition.center[0] = s16(middle + (mirrored ? -c.centre : c.centre) * half);
            e.condition.deadband[0] = u16(c.dead * half);
        }
        play(g_slot[i], e, CONDITION_MS);
    }
}

const char* wheel_haptic_push(void* joystick, int percent, bool invert)
{
    static SDL_Haptic* h;
    static void* of;
    static int id = -1;
    if (h && of != joystick) { SDL_HapticClose(h); h = nullptr; id = -1; }
    if (!joystick) return "";
    if (!SDL_WasInit(SDL_INIT_HAPTIC) && SDL_InitSubSystem(SDL_INIT_HAPTIC) < 0) return SDL_GetError();
    if (!h) h = SDL_HapticOpenFromJoystick((SDL_Joystick*)joystick);
    if (!h) return SDL_GetError();
    of = joystick;
    if (id >= 0) SDL_HapticDestroyEffect(h, id);
    SDL_HapticEffect e;
    std::memset(&e, 0, sizeof e);
    e.type = SDL_HAPTIC_CONSTANT;
    e.constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
    e.constant.length = 500;
    e.constant.attack_length = 200;
    e.constant.fade_length = 200;
    const float v = (float)(percent < 0 ? 0 : percent > 40 ? 40 : percent) / 100.0f;        /* a test stays mild */
    e.constant.level = s16(invert ? -v : v);
    id = SDL_HapticNewEffect(h, &e);
    if (id < 0 || SDL_HapticRunEffect(h, id, 1) < 0) return SDL_GetError();
    return nullptr;
}

#else
void wheel_haptic_open(void*) {}
void wheel_haptic_close(void) {}
void wheel_haptic_tick(float, int, int, bool) {}
const char* wheel_haptic_push(void*, int, bool) { return "no SDL2"; }
#endif
