/* What wheel_haptic.cpp sends to a wheel, with a made-up SDL_Haptic and a made-up clock (no wheel, no game needed).
 *   g++ -static -std=c++17 -I <SDL2 headers> -I work/BCES00484_106/recomp -I port port/tests/wheel_haptic_test.cpp -o t && ./t */
#define PORT_HAVE_SDL2
#define PORT_V106 1
#define SDL_MAIN_HANDLED
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdlib>
#include <map>

static DWORD g_now = 100000;
static bool  g_front = true;
static DWORD fake_time() { return g_now; }
static HWND  fake_front() { return (HWND)1; }
static DWORD fake_owner(HWND, DWORD* pid) { *pid = g_front ? GetCurrentProcessId() : 0; return 0; }
#define GetTickCount fake_time
#define GetForegroundWindow fake_front
#define GetWindowThreadProcessId fake_owner
#include "../wheel_haptic.cpp"

uint8_t* vm_base;

/* ---- the made-up motors: an effect plays until its length is over ---- */
struct Fx { SDL_HapticEffect e; DWORD until = 0; };
static std::map<int, Fx> g_fx;
static int g_next, g_runs, g_updates, g_news;
static unsigned g_refused;                         /* kinds of effect this wheel says it has, and refuses */
extern "C" {
Uint32 SDLCALL SDL_WasInit(Uint32 f) { return f; }
int SDLCALL SDL_InitSubSystem(Uint32) { return 0; }
const char* SDLCALL SDL_GetError(void) { return "made up"; }
SDL_Haptic* SDLCALL SDL_HapticOpenFromJoystick(SDL_Joystick*) { return (SDL_Haptic*)1; }
void SDLCALL SDL_HapticClose(SDL_Haptic*) { g_fx.clear(); }
unsigned SDLCALL SDL_HapticQuery(SDL_Haptic*) { return SDL_HAPTIC_CONSTANT | SDL_HAPTIC_SPRING | SDL_HAPTIC_DAMPER; }
int SDLCALL SDL_HapticNewEffect(SDL_Haptic*, SDL_HapticEffect* e)
{
    g_news++;
    if (e->type & g_refused) return -1;
    g_fx[g_next].e = *e;
    return g_next++;
}
int SDLCALL SDL_HapticUpdateEffect(SDL_Haptic*, int id, SDL_HapticEffect* e) { g_updates++; g_fx.at(id).e = *e; return 0; }
int SDLCALL SDL_HapticRunEffect(SDL_Haptic*, int id, Uint32) { g_runs++; g_fx.at(id).until = g_now + g_fx.at(id).e.constant.length; return 0; }
void SDLCALL SDL_HapticDestroyEffect(SDL_Haptic*, int id) { g_fx.erase(id); }
int SDLCALL SDL_HapticStopAll(SDL_Haptic*) { for (auto& f : g_fx) f.second.until = 0; return 0; }
}

static int g_bad;
#define CHECK(x) do { if (!(x)) { g_bad++; std::printf("line %d: %s\n", __LINE__, #x); } } while (0)

static int playing(unsigned type, SDL_HapticEffect* e = nullptr)
{
    int n = 0;
    for (auto& f : g_fx) if (f.second.e.type == type && f.second.until > g_now) { n++; if (e) *e = f.second.e; }
    return n;
}
static int playing() { return playing(SDL_HAPTIC_CONSTANT) + playing(SDL_HAPTIC_SPRING) + playing(SDL_HAPTIC_DAMPER); }
static void run(int ms, bool race = true, float at = 0, int from = -32768, int to = 32767)
{
    for (int i = 0; i < ms; i += 4) {
        g_now += 4;
        if (race) ++*(uint32_t*)(vm_base + T_RACE_CLOCK);
        wheel_haptic_tick(at, from, to, true);
    }
}
static void send(std::initializer_list<int> l) { unsigned char b[7]; int n = 0; for (int v : l) b[n++] = (unsigned char)v; wheel_force_command(b, 7); }

int main()
{
    vm_base = (uint8_t*)std::calloc(1, 0x02000000);
    _putenv("PORT_WHEEL_FFB=30");
    const int most = (int)(0.30f * 32767) + 1;
    SDL_HapticEffect e;
    wheel_haptic_open((void*)1);
    send({0x11, 0x08, 0xFF, 0x80, 0, 0, 0});       /* full left */
    send({0x21, 0x0B, 0x73, 0x8B, 0xFF, 0, 0xFF});
    send({0x81, 0x0C, 0x03, 0, 0x03, 0, 0xFF});

    run(1000, false); CHECK(playing() == 0);       /* no race yet */
    run(100);  CHECK(playing(SDL_HAPTIC_CONSTANT, &e) == 1 && e.constant.level > 0 && e.constant.level < most / 2);   /* ramp */
    run(900);  CHECK(playing(SDL_HAPTIC_CONSTANT, &e) == 1 && e.constant.level > most - 5 && e.constant.level <= most);
    CHECK(playing(SDL_HAPTIC_SPRING, &e) == 1 && e.condition.right_sat[0] <= 2 * most + 1 && e.condition.right_coeff[0] > 0);
    CHECK(playing(SDL_HAPTIC_DAMPER) == 1);
    const int news = g_news, updates = g_updates;
    run(5000); CHECK(playing() == 3 && g_news == news && g_updates == updates);      /* kept alive, nothing else sent */

    run(300, false); CHECK(playing() == 0 && g_fx.empty());                          /* pause */
    run(1000); CHECK(playing() == 3);
    g_front = false; run(4); CHECK(playing() == 0); run(1000); CHECK(playing() == 0); /* another window */
    g_front = true; run(100); CHECK(playing(SDL_HAPTIC_CONSTANT, &e) == 1 && e.constant.level < most / 2);
    run(1000); g_now += 1001; CHECK(playing() == 0);                                 /* the exe stopped dead: it lets go */

    run(1000, true, 0, 32767, -32768);             /* an axis that counts the other way */
    CHECK(playing(SDL_HAPTIC_CONSTANT, &e) == 1 && e.constant.level < 0 && e.constant.level >= -most);
    send({0x13, 0, 0, 0, 0, 0, 0}); run(100);
    CHECK(playing(SDL_HAPTIC_CONSTANT, &e) == 1 && e.constant.level == 0);           /* the title stopped it */
    wheel_force_reset(); run(100); CHECK(playing(SDL_HAPTIC_SPRING) == 0 && playing(SDL_HAPTIC_DAMPER) == 0);

    send({0x11, 0x08, 0xFF, 0x80, 0, 0, 0});       /* a wheel that refuses springs keeps the rest, and is not asked for ever */
    send({0x21, 0x0B, 0x73, 0x8B, 0xFF, 0, 0xFF});
    g_refused = SDL_HAPTIC_SPRING; run(2000);
    const int asked = g_news; run(2000);
    CHECK(g_news == asked && playing(SDL_HAPTIC_CONSTANT) == 1 && playing(SDL_HAPTIC_SPRING) == 0);

    CHECK(wheel_haptic_push((void*)1, 100, false) == nullptr);
    CHECK(g_fx.rbegin()->second.e.constant.level <= (int)(0.4f * 32767) + 1);        /* the launcher's test stays mild */
    g_quit = true; run(4); CHECK(playing() == 0 && g_quiet);                         /* the game quits */
    wheel_haptic_close(); CHECK(g_fx.empty() && !g_open);
    std::printf(g_bad ? "%d FAILED\n" : "all passed\n", g_bad);
    std::fflush(stdout);
    std::_Exit(g_bad != 0);
}
