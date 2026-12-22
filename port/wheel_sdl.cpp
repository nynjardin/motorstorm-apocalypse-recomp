/* wheel_sdl.cpp -- the player's own steering wheel, any brand, read through SDL2.
 *
 * SDL is already in the exe for the controllers XInput does not see (toolkit patch #158) and lives in one thread, so the
 * wheel is read from that thread through the hooks of toolkit patch #162. What it gives goes to the title as the
 * Logitech G27 of usb_wheel.cpp.
 *
 *   PORT_WHEEL=auto          the first device SDL knows as a steering wheel
 *   PORT_WHEEL=0EB7:0020     that device (vendor:product), a wheel for SDL or not
 *   PORT_WHEEL_MAP=<map>     what does what; PORT_WHEEL_MAP_0EB7_0020=<map> for one wheel (wins). A map is a list of
 *                            <control>=<source> separated by ';', added to the defaults:
 *       controls  steer throttle brake clutch, cross square circle triangle r1 l1 r2 l2 select start r3 l3
 *                 (r1 / l1 = right / left paddle), up right down left
 *       sources   a<axis>:<from>:<to>   raw values at rest (steer: full left) and at the end (full right)
 *                 b<button>
 *                 h<hat>:<1 up, 2 right, 4 down, 8 left>
 *                 none
 *                 <VID>:<PID>/<source>  on another device (pedals with their own USB plug)
 *   PORT_WHEEL_PAD=2         the controller stays the second player. Default: it helps the wheel (same player: menus,
 *                            triggers as pedals), as the title makes the wheel player 1.
 *
 * Pedals differ from one brand to the next and SDL does not say which axis is which: the launcher's "Steering wheel" page
 * asks the player to press each one. It reads the devices through the exe itself, `--wheel-watch` below.
 *
 * WHEEL_VIRTUAL=<file> (test, no hardware needed): SDL gets a made-up wheel (0EB7:0020) and a made-up controller, moved by
 * the file's lines: "w <a0> <a1> <a2> <a3> <buttons, hex> <hat, SDL mask>", "p <buttons, hex> <lx> <lt> <rt>" (raw SDL
 * values), "x" = the wheel is unplugged. */

#include "wheel.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32) && defined(PORT_HAVE_SDL2)
#define SDL_MAIN_HANDLED
#include <SDL.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

/* cellPad.c, toolkit patch #162 */
extern "C" int  (*g_pad_sdl_claim)(int device_index);
extern "C" void (*g_pad_sdl_tick)(void);
extern "C" int  (*g_pad_host_fold)(unsigned buttons, int lx, int l2, int r2);
extern "C" void cellPad_host_sdl_hints(void);

namespace {

/* ---- devices ---- */

struct Device {
    std::string    key;                            /* "0EB7:0020" */
    SDL_Joystick*  joy = nullptr;
    SDL_JoystickID id = -1;
    /* A DirectInput axis reads as centred until it moves once: a pedal nobody touched would be half pressed. */
    std::vector<Sint16> first;
    std::vector<char>   moved;
};

std::string key_of(int index)
{
    char b[16];
    std::snprintf(b, sizeof b, "%04X:%04X", SDL_JoystickGetDeviceVendor(index), SDL_JoystickGetDeviceProduct(index));
    return b;
}
bool is_wheel(int index) { return SDL_JoystickGetDeviceType(index) == SDL_JOYSTICK_TYPE_WHEEL; }

bool open_device(Device& d, int index)
{
    d.joy = SDL_JoystickOpen(index);
    if (!d.joy) {
        std::fprintf(stderr, "[wheel] %s cannot be opened: %s\n", key_of(index).c_str(), SDL_GetError());
        return false;
    }
    d.key = key_of(index);
    d.id = SDL_JoystickInstanceID(d.joy);
    const int n = SDL_JoystickNumAxes(d.joy);
    d.first.assign(n > 0 ? n : 0, 0);
    d.moved.assign(n > 0 ? n : 0, 0);
    for (int a = 0; a < n; a++) d.first[a] = SDL_JoystickGetAxis(d.joy, a);
    return true;
}
void close_device(Device& d)
{
    SDL_JoystickClose(d.joy);
    d.joy = nullptr;
    d.id = -1;
}

/* ---- the map ---- */

const char* const kControls[] = {
    "steer", "throttle", "brake", "clutch",
    "cross", "square", "circle", "triangle", "r1", "l1", "r2", "l2", "select", "start", "r3", "l3",   /* report order */
    "up", "right", "down", "left",
};
constexpr int CONTROLS = (int)(sizeof kControls / sizeof kControls[0]);
constexpr int BUTTON0 = 4, HAT0 = 16;

struct Source {
    char kind = 0;                                 /* 0 none, 'a' axis, 'b' button, 'h' hat */
    int  index = 0, from = -32768, to = 32767;     /* 'h': from = the direction's bit */
    std::string device;                            /* "" = the wheel */
};

/* Buttons in the G27's own order: right for Logitech, a starting point for the others. Pedals: only Logitech's order
 * (as its Windows driver gives them) is assumed; a wrong guess on another brand could hold the brake down. */
std::string default_map(const std::string& key)
{
    std::string m = "steer=a0:-32768:32767;cross=b0;square=b1;circle=b2;triangle=b3;r1=b4;l1=b5;r2=b6;l2=b7;"
                    "select=b8;start=b9;r3=b10;l3=b11;up=h0:1;right=h0:2;down=h0:4;left=h0:8";
    if (key.compare(0, 5, "046D:") == 0)
        m += ";throttle=a1:32767:-32768;brake=a2:32767:-32768;clutch=a3:32767:-32768";
    return m;
}

bool parse_source(std::string t, Source& out)
{
    Source s;
    const size_t slash = t.find('/');
    if (slash != std::string::npos) {
        s.device = t.substr(0, slash);
        for (char& c : s.device) if (c >= 'a' && c <= 'f') c = (char)(c - 'a' + 'A');
        t.erase(0, slash + 1);
    }
    if (t == "none") { out = s; return true; }
    int a = 0, b = 0, c = 0;
    if (std::sscanf(t.c_str(), "a%d:%d:%d", &a, &b, &c) == 3 && a >= 0 && b != c) { s.kind = 'a'; s.index = a; s.from = b; s.to = c; }
    else if (std::sscanf(t.c_str(), "h%d:%d", &a, &b) == 2 && a >= 0) { s.kind = 'h'; s.index = a; s.from = b; }
    else if (std::sscanf(t.c_str(), "b%d", &a) == 1 && a >= 0) { s.kind = 'b'; s.index = a; }
    else return false;
    out = s;
    return true;
}

void parse_map(const std::string& map, Source (&out)[CONTROLS])
{
    for (size_t at = 0; at < map.size();) {
        size_t end = map.find(';', at);
        if (end == std::string::npos) end = map.size();
        const std::string item = map.substr(at, end - at);
        at = end + 1;
        const size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        int k = 0;
        while (k < CONTROLS && item.compare(0, eq, kControls[k]) != 0) k++;
        if (k == CONTROLS || !parse_source(item.substr(eq + 1), out[k]))
            std::fprintf(stderr, "[wheel] map: '%s' not understood\n", item.c_str());
    }
}

/* ---- state (the SDL thread's, but for what g_lock covers) ---- */

std::string         g_want;                        /* "auto" or "0EB7:0020" */
Device              g_main;
std::vector<Device> g_extra;                       /* other devices the map names */
Source              g_map[CONTROLS];
bool                g_pad_helps = true;

std::mutex g_lock;
Wheel      g_wheel;
bool       g_present;
struct { unsigned buttons = 0; float steering = 0, throttle = 0, brake = 0; } g_pad;
std::atomic<bool> g_in_use{false};

const char* env(const char* name)
{
    const char* e = std::getenv(name);
    return e ? e : "";
}

void choose_map()
{
    for (Source& s : g_map) s = Source();
    std::string own = "PORT_WHEEL_MAP_" + g_main.key;
    own[own.size() - 5] = '_';
    const char* map = env(own.c_str());
    if (!*map) map = env("PORT_WHEEL_MAP");
    parse_map(default_map(g_main.key), g_map);
    parse_map(map, g_map);
    std::fprintf(stderr, "[wheel] map: %s\n", *map ? map : "the default one");
    for (int k = 1; k <= 2; k++)
        if (!g_map[k].kind) std::fprintf(stderr, "[wheel] no %s: choose it in the launcher (Steering wheel)\n", kControls[k]);
}

/* 0..1, from rest to the end. */
float value(const Source& s, bool steering)
{
    Device* d = &g_main;
    if (!s.device.empty() && s.device != g_main.key) {
        d = nullptr;
        for (Device& e : g_extra) if (e.key == s.device) d = &e;
    }
    const float idle = steering ? 0.5f : 0.0f;
    if (!s.kind || !d || !d->joy) return idle;
    if (s.kind == 'b') return SDL_JoystickGetButton(d->joy, s.index) ? 1.0f : 0.0f;
    if (s.kind == 'h') return (SDL_JoystickGetHat(d->joy, s.index) & s.from) ? 1.0f : 0.0f;
    if (s.index >= (int)d->first.size()) return idle;
    const int raw = SDL_JoystickGetAxis(d->joy, s.index);
    if (!d->moved[s.index]) {
        if (std::abs(raw - d->first[s.index]) > 600) d->moved[s.index] = 1;
        else if (!steering && std::abs(raw) < 2000) return 0.0f;
    }
    const float v = (float)(raw - s.from) / (float)(s.to - s.from);
    return v < 0 ? 0.0f : v > 1 ? 1.0f : v;
}

/* A pedal never quite reaches its ends. */
float pedal(const Source& s)
{
    const float v = (value(s, false) - 0.03f) / 0.94f;
    return v < 0 ? 0.0f : v > 1 ? 1.0f : v;
}

/* up / right / down / left (bits 0-3) -> the report's hat */
unsigned hat_of(unsigned m)
{
    static const unsigned char h[16] = { 8, 0, 2, 1, 4, 8, 3, 2, 6, 7, 8, 0, 5, 6, 4, 8 };
    return h[m & 15];
}

/* ---- the made-up devices of WHEEL_VIRTUAL ---- */

SDL_JoystickID g_vwheel = -1, g_vpad = -1;

SDL_JoystickID attach_virtual(SDL_JoystickType type, const char* name, Uint16 vendor, Uint16 product, int axes, int buttons, int hats)
{
    SDL_VirtualJoystickDesc d;
    SDL_zero(d);
    d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    d.type = (Uint16)type;
    d.naxes = (Uint16)axes; d.nbuttons = (Uint16)buttons; d.nhats = (Uint16)hats;
    d.vendor_id = vendor; d.product_id = product;
    d.name = name;
    const int index = SDL_JoystickAttachVirtualEx(&d);
    if (index < 0) std::fprintf(stderr, "[wheel] virtual device: %s\n", SDL_GetError());
    return index < 0 ? -1 : SDL_JoystickGetDeviceInstanceID(index);
}

void move_virtual()
{
    static const char* path = env("WHEEL_VIRTUAL");
    static DWORD next = 0;
    if (!*path || (LONG)(GetTickCount() - next) < 0) return;
    next = GetTickCount() + 10;
    FILE* f = std::fopen(path, "r");
    if (!f) return;
    char line[128];
    bool gone = false;
    if (g_vpad < 0) g_vpad = attach_virtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, "Virtual test controller", 0, 0, 6, 15, 0);
    while (std::fgets(line, sizeof line, f)) {
        int a[4] = {};
        unsigned buttons = 0, hat = 0;
        if (line[0] == 'x') {
            gone = true;
        } else if (std::sscanf(line, "w %d %d %d %d %x %u", &a[0], &a[1], &a[2], &a[3], &buttons, &hat) >= 4) {
            if (SDL_Joystick* j = g_vwheel >= 0 ? SDL_JoystickFromInstanceID(g_vwheel) : nullptr) {
                for (int k = 0; k < 4; k++) SDL_JoystickSetVirtualAxis(j, k, (Sint16)a[k]);
                for (int k = 0; k < 20; k++) SDL_JoystickSetVirtualButton(j, k, buttons >> k & 1);
                SDL_JoystickSetVirtualHat(j, 0, (Uint8)hat);
            }
        } else if (std::sscanf(line, "p %x %d %d %d", &buttons, &a[0], &a[1], &a[2]) >= 1) {
            if (SDL_Joystick* j = g_vpad >= 0 ? SDL_JoystickFromInstanceID(g_vpad) : nullptr) {
                SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_LEFTX, (Sint16)a[0]);
                SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_TRIGGERLEFT, (Sint16)a[1]);
                SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, (Sint16)a[2]);
                for (int k = 0; k < 15; k++) SDL_JoystickSetVirtualButton(j, k, buttons >> k & 1);
            }
        }
    }
    std::fclose(f);
    if (gone && g_vwheel >= 0) {
        for (int i = 0; i < SDL_NumJoysticks(); i++)
            if (SDL_JoystickGetDeviceInstanceID(i) == g_vwheel) { SDL_JoystickDetachVirtual(i); break; }
        g_vwheel = -1;
    } else if (!gone && g_vwheel < 0) {
        g_vwheel = attach_virtual(SDL_JOYSTICK_TYPE_WHEEL, "Virtual test wheel", 0x0EB7, 0x0020, 4, 20, 1);
    }
}

/* ---- called from the pads' SDL thread ---- */

int claim(int index)
{
    const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);
    if (g_main.joy && g_main.id == id) return 1;
    for (const Device& e : g_extra) if (e.joy && e.id == id) return 1;
    const std::string key = key_of(index);
    if (!g_main.joy && (g_want == "auto" ? is_wheel(index) : key == g_want)) {
        if (!open_device(g_main, index)) return 0;
        const char* name = SDL_JoystickName(g_main.joy);
        std::fprintf(stderr, "[wheel] %s %s: %d axes, %d buttons, %d hats\n", g_main.key.c_str(), name ? name : "?",
                     SDL_JoystickNumAxes(g_main.joy), SDL_JoystickNumButtons(g_main.joy), SDL_JoystickNumHats(g_main.joy));
        choose_map();
        wheel_haptic_open(g_main.joy);
        return 1;
    }
    if (g_main.joy && key != g_main.key)
        for (const Source& s : g_map) {
            if (s.device != key) continue;
            for (const Device& e : g_extra) if (e.key == key) return 0;       /* a second one of the same model */
            Device d;
            if (!open_device(d, index)) return 0;
            std::fprintf(stderr, "[wheel] also %s %s\n", key.c_str(), SDL_JoystickName(d.joy) ? SDL_JoystickName(d.joy) : "?");
            g_extra.push_back(d);
            return 1;
        }
    return 0;
}

void tick()
{
    move_virtual();
    for (size_t i = g_extra.size(); i-- > 0;)
        if (!SDL_JoystickGetAttached(g_extra[i].joy)) { close_device(g_extra[i]); g_extra.erase(g_extra.begin() + i); }
    if (g_main.joy && !SDL_JoystickGetAttached(g_main.joy)) {
        std::fprintf(stderr, "[wheel] %s unplugged\n", g_main.key.c_str());
        wheel_haptic_close();
        close_device(g_main);
    }
    Wheel w;
    if (g_main.joy) {
        w.steering = value(g_map[0], true) * 2.0f - 1.0f;
        w.throttle = pedal(g_map[1]);
        w.brake = pedal(g_map[2]);
        w.clutch = pedal(g_map[3]);
        for (int k = BUTTON0; k < HAT0; k++) if (value(g_map[k], false) > 0.5f) w.buttons |= 1u << (k - BUTTON0);
        unsigned m = 0;
        for (int k = HAT0; k < CONTROLS; k++) if (value(g_map[k], false) > 0.5f) m |= 1u << (k - HAT0);
        w.hat = hat_of(m);
        const Source& s = g_map[0];
        const bool own = s.kind == 'a' && (s.device.empty() || s.device == g_main.key);
        wheel_haptic_tick(w.steering, s.from, s.to, own && g_in_use);
    }
    std::lock_guard<std::mutex> l(g_lock);
    g_wheel = w;
    g_present = g_main.joy != nullptr;
}

/* The controller's presses, from the pad poll (CELL_PAD_CTRL_* bits). */
int fold(unsigned b, int lx, int l2, int r2)
{
    if (!g_pad_helps || !g_in_use) return 0;
    static const struct { unsigned pad, wheel; } map[] = {
        { 0x4000, WHEEL_CROSS }, { 0x8000, WHEEL_SQUARE }, { 0x2000, WHEEL_CIRCLE }, { 0x1000, WHEEL_TRIANGLE },
        { 0x0800, WHEEL_R1 }, { 0x0400, WHEEL_L1 }, { 0x0001, WHEEL_SELECT }, { 0x0008, WHEEL_START },
        { 0x0004, WHEEL_R3 }, { 0x0002, WHEEL_L3 },
    };
    unsigned buttons = (b >> 4 & 15) << 16;        /* up, right, down, left: above the wheel's own twelve */
    for (const auto& m : map) if (b & m.pad) buttons |= m.wheel;
    std::lock_guard<std::mutex> l(g_lock);
    g_pad.buttons = buttons;
    g_pad.steering = lx == 128 ? 0.0f : lx < 128 ? (lx - 128) / 128.0f : (lx - 128) / 127.0f;
    g_pad.brake = l2 / 255.0f;
    g_pad.throttle = r2 / 255.0f;
    return 1;
}

} // namespace

bool wheel_sdl_setup(void)
{
    std::string want = env("PORT_WHEEL");
    if (want != "auto") {
        unsigned v = 0, p = 0;
        if (std::sscanf(want.c_str(), "%4x:%4x", &v, &p) != 2) return false;
        char b[16];
        std::snprintf(b, sizeof b, "%04X:%04X", v & 0xFFFF, p & 0xFFFF);
        want = b;
    }
    g_want = want;
    g_pad_helps = std::strcmp(env("PORT_WHEEL_PAD"), "2") != 0;
    g_pad_sdl_claim = claim;
    g_pad_sdl_tick = tick;
    g_pad_host_fold = fold;
    return true;
}

bool wheel_sdl_read(Wheel& w)
{
    std::lock_guard<std::mutex> l(g_lock);
    if (!g_present) return false;
    w = g_wheel;
    if (g_pad_helps && g_in_use) {
        w.buttons |= g_pad.buttons & 0xFFFF;
        if (g_pad.buttons >> 16) w.hat = hat_of(g_pad.buttons >> 16);
        if (g_pad.steering != 0) w.steering = g_pad.steering;
        if (g_pad.throttle > w.throttle) w.throttle = g_pad.throttle;
        if (g_pad.brake > w.brake) w.brake = g_pad.brake;
    }
    return true;
}

void wheel_sdl_in_use(bool in_use)
{
    g_in_use = in_use;
    std::lock_guard<std::mutex> l(g_lock);
    g_pad = {};
}

/* ---- for the launcher ---- */

namespace {
const char* name_of(int index)
{
    const char* n = SDL_JoystickNameForIndex(index);
    return n ? n : "?";
}
/* Wheels, and anything that is not a controller (pedals, a base SDL does not know). */
bool shown(int index)
{
    return SDL_JoystickGetDeviceGUID(index).data[14] != 'x' && (is_wheel(index) || !SDL_IsGameController(index));
}
} // namespace

/* `--list-pads`, after the controllers: "wheel<TAB>1 = a wheel for SDL, 0 = something else<TAB>VID:PID<TAB>name". */
extern "C" void port_wheel_list(void)
{
    if (!SDL_WasInit(SDL_INIT_JOYSTICK)) return;
    move_virtual();
    SDL_JoystickUpdate();
    std::vector<std::string> done;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (!shown(i)) continue;
        const std::string key = key_of(i);
        bool again = false;
        for (const std::string& k : done) again |= k == key;
        if (again) continue;
        done.push_back(key);
        std::printf("wheel\t%d\t%s\t%s\n", is_wheel(i) ? 1 : 0, key.c_str(), name_of(i));
    }
    std::fflush(stdout);
}

/* `--wheel-watch`: what the wheels and pedals say, until stdin closes (the launcher keeps it open). Lines:
 *   dev   VID:PID  0|1 (wheel)  axes  buttons  hats  default map  name
 *   gone  VID:PID
 *   st    VID:PID  <axis,axis..>  <pressed button,button..>  <hat,hat..>          when something changed
 *   push  VID:PID  <what went wrong, or nothing>                                   answer to a push
 * It takes lines too: "push VID:PID <percent> <0|1 inverted>", a short push to the left (wheel_haptic.cpp). */
namespace { struct { std::string key; int percent = 0; bool inverted = false; } g_push; }

extern "C" int port_wheel_watch(void)
{
    cellPad_host_sdl_hints();
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) < 0) return 1;
    CreateThread(nullptr, 0, [](void*) -> DWORD {
        char b[64], key[16];
        int percent, inverted;
        while (std::fgets(b, sizeof b, stdin))
            if (std::sscanf(b, "push %15s %d %d", key, &percent, &inverted) == 3) {
                std::lock_guard<std::mutex> l(g_lock);
                g_push = { key, percent, inverted != 0 };
            }
        ExitProcess(0);
    }, nullptr, 0, nullptr);
    struct Seen { Device d; std::string last; };
    std::vector<Seen> open;
    for (;;) {
        SDL_JoystickUpdate();
        move_virtual();
        for (size_t i = open.size(); i-- > 0;)
            if (!SDL_JoystickGetAttached(open[i].d.joy)) {
                std::printf("gone\t%s\n", open[i].d.key.c_str());
                wheel_haptic_push(nullptr, 0, false);
                close_device(open[i].d);
                open.erase(open.begin() + i);
            }
        for (int i = 0; i < SDL_NumJoysticks(); i++) {
            if (!shown(i)) continue;
            const std::string key = key_of(i);
            bool known = false;
            for (const Seen& s : open) known |= s.d.key == key;
            Seen s;
            if (known || !open_device(s.d, i)) continue;
            std::printf("dev\t%s\t%d\t%d\t%d\t%d\t%s\t%s\n", key.c_str(), is_wheel(i) ? 1 : 0, SDL_JoystickNumAxes(s.d.joy),
                        SDL_JoystickNumButtons(s.d.joy), SDL_JoystickNumHats(s.d.joy), default_map(key).c_str(), name_of(i));
            open.push_back(s);
        }
        decltype(g_push) push;
        {
            std::lock_guard<std::mutex> l(g_lock);
            std::swap(push, g_push);
        }
        for (const Seen& s : open)
            if (s.d.key == push.key) {
                const char* wrong = wheel_haptic_push(s.d.joy, push.percent, push.inverted);
                std::printf("push\t%s\t%s\n", push.key.c_str(), wrong ? wrong : "");
            }
        for (Seen& s : open) {
            std::string t = "st\t" + s.d.key + "\t";
            for (int a = 0, n = SDL_JoystickNumAxes(s.d.joy); a < n; a++) {
                if (a) t += ',';
                t += std::to_string(SDL_JoystickGetAxis(s.d.joy, a));
            }
            t += '\t';
            bool comma = false;
            for (int b = 0, n = SDL_JoystickNumButtons(s.d.joy); b < n; b++)
                if (SDL_JoystickGetButton(s.d.joy, b)) {
                    if (comma) t += ',';
                    t += std::to_string(b);
                    comma = true;
                }
            t += '\t';
            for (int h = 0, n = SDL_JoystickNumHats(s.d.joy); h < n; h++) {
                if (h) t += ',';
                t += std::to_string(SDL_JoystickGetHat(s.d.joy, h));
            }
            if (t == s.last) continue;
            s.last = t;
            std::printf("%s\n", t.c_str());
        }
        std::fflush(stdout);
        Sleep(16);
    }
}

#else   /* no SDL2 in this build: no real wheel (PORT_WHEEL=fake still works) */

bool wheel_sdl_setup(void)
{
    const char* e = std::getenv("PORT_WHEEL");
    if (e && *e && std::strcmp(e, "0") != 0 && std::strcmp(e, "fake") != 0)
        std::fprintf(stderr, "[wheel] PORT_WHEEL=%s: this build has no SDL2, no wheel can be read\n", e);
    return false;
}
bool wheel_sdl_read(Wheel&) { return false; }
void wheel_sdl_in_use(bool) {}
extern "C" void port_wheel_list(void) {}
extern "C" int port_wheel_watch(void) { return 1; }

#endif
