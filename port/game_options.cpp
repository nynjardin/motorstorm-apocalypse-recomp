/* MotorStorm port -- the PC GRAPHICS screen of the title's own Options menu (1.06 build only).
 *
 * The screen (port/menus/port_options.xml, put in the place of the unused /ui/fe/test_screens.xml by
 * port/psarc_edits_106.json, entry "PC GRAPHICS" added to Options) talks to the port through the one
 * databinding where a menu can write any text: GameStates/FollowTransition. Its setter,
 * func_002A1B98(GameStates*, const char*), only copies the text into the object (+0x58, a std::string)
 * for the state machine's next update; its getter, func_00C52C78(object), returns that string's
 * characters (a shared accessor: other classes use it too). Found 2026-12-04 from the binding's name
 * table (0x012E6078: GameState, FollowTransition, TransitionInProgress) and its member-function table
 * (0x00F6C568: getter, setter). 1.06 addresses. Texts that start with "port:" are ours and never reach
 * the game:
 *   port:set:NAME=value  an option chosen. Kept; applied at once when it can be (PORT_WINDOW, PORT_AA,
 *                        PORT_FPS_COUNTER, PORT_PAD_GLYPHS, PORT_MOTION_BLUR), the others at the next start; every
 *                        option that differs from the launch is written to PORT_GAME_SETTINGS (Save\game_settings.ini in the
 *                        player's folder: port/portable.cpp reads it before settings.ini, the launcher
 *                        takes it in and removes it). The value written back when the player leaves the
 *                        screen is the entry the port focused if nothing was moved: that one means "as
 *                        it was" (an unlisted size, e.g. 2560x1080, is shown as the nearest entry).
 *   port:get:NAME        the reads of FollowTransition from now on answer "port:set:NAME=<value in use>",
 *                        the value of the list entry to focus;
 *   port:get:restart     ... answer "1" when an option that needs a new start changed since the last
 *                        port:ack, else "0";
 *   port:end, port:ack   the reads are the game's own again (ack: the player saw the restart box);
 *   port:quit            the game ends as when its window is closed (ps3_host_quit).
 * The getter answers only for the GameStates object that took the last "port:" text. */
#include "ppu_recomp.h"

#ifdef PORT_V106
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

extern "C" void rsx_d3d12_set_aa(int on);               /* toolkit patch #107 */
extern "C" void rsx_d3d12_set_fps_overlay(int where);
extern "C" void rsx_d3d12_set_motion_blur(int on);      /* toolkit patch #154 */
extern "C" void rsx_d3d12_set_sharpen(float stops);     /* toolkit patch #111 */
extern "C" void ps3_host_quit(const char* why);
void port_request_window(int fullscreen);               /* port/main.cpp */
const char* port_sharpen_stops(const char* v);          /* port/main.cpp */
void port_pad_glyphs_set(const char* mode);             /* port/pad_glyphs.cpp */

namespace {

constexpr uint32_t PORT_SCRATCH_OPTION_ANSWER = 0x02041000;     /* guest text the getter returns, 128 B */
constexpr size_t   ANSWER_MAX = 127;

struct Option {
    const char* name;
    const char* values[6];      /* the list's entries, in order (port/menus/port_options.xml) */
    bool live;                  /* applied while the game runs */
    std::string launch;         /* the value in use at launch, as one of `values` */
    std::string now;            /* chosen, as one of `values` */
    std::string shown;          /* the entry the screen was given to focus... */
    std::string shown_meant;    /* ...and the value it stood for */
};
Option g_opts[] = {
    { "PORT_RES",         { "1280x720", "1920x1080", "2560x1440", "3840x2160", "screen" }, false },
    { "PORT_WINDOW",      { "window", "fullscreen" }, true },
    { "PORT_SSAA",        { "0.5", "0.67", "0.75", "1", "1.5", "2" }, false },    /* under 1: render scale + FSR */
    { "PORT_SHARPEN",     { "auto", "off", "low", "medium", "high" }, true },     /* FSR RCAS */
    { "PORT_AA",          { "off", "fxaa", "smaa", "fsr" }, true },  /* smaa: toolkit #149, fsr: FSR temporal #155 */
    { "PORT_MOTION_BLUR", { "on", "off" }, true },      /* the title's motion blur (toolkit #154) */
    { "PORT_FRAMEGEN",    { "off", "on", "xess" }, false },     /* on: AMD FSR frame generation (toolkit #127), xess: Intel's (#167) */
    { "PORT_ANISO",       { "0", "4", "8", "16" }, false },
    { "PORT_QUALITY",     { "game", "max", "min" }, false },
    { "PORT_FPS_COUNTER", { "off", "tl", "tr" }, true },
    { "PORT_PAD_GLYPHS",  { "auto", "ps", "xbox" }, true },
};
std::mutex g_mu;
bool       g_init;
uint32_t   g_gs;                /* the GameStates object of the last "port:" text */
std::atomic<bool> g_answering{false};   /* the getter answers g_answer */
std::string g_answer;
bool       g_acked;             /* the restart box was seen for the current choices */

bool listed(const Option& o, const std::string& v)
{
    for (const char* x : o.values) if (x && v == x) return true;
    return false;
}

/* The size of the monitor that shows the game. */
std::string monitor_size()
{
    struct Ctx { HWND hwnd; } found = { NULL };
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        DWORD pid = 0; char cls[64] = "";
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId() && GetClassNameA(h, cls, sizeof cls) && !strcmp(cls, "ps3recomp_d3d12")) {
            ((Ctx*)p)->hwnd = h; return FALSE;
        }
        return TRUE;
    }, (LPARAM)&found);
    MONITORINFO mi = { sizeof mi };
    const HMONITOR m = found.hwnd ? MonitorFromWindow(found.hwnd, MONITOR_DEFAULTTONEAREST)
                                  : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoA(m, &mi)) return "";
    char b[32];
    snprintf(b, sizeof b, "%ldx%ld", mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top);
    return b;
}

/* An environment value as one of the option's entries. */
std::string as_entry(const Option& o, const char* env)
{
    const std::string v = env ? env : "";
    const std::string n = o.name;
    if (n == "PORT_RES") {
        const std::string r = v.empty() ? "1280x720" : v;     /* unset: the title's own 1280x720 (port/main.cpp) */
        if (listed(o, r)) return r;
        if (r == monitor_size()) return "screen";
        int w = 0, h = 0;
        if (sscanf(r.c_str(), "%dx%d", &w, &h) != 2) return "1920x1080";
        return h <= 900 ? "1280x720" : h <= 1260 ? "1920x1080" : h <= 1800 ? "2560x1440" : "3840x2160";
    }
    if (n == "PORT_WINDOW") return (!_stricmp(v.c_str(), "fullscreen") || !_stricmp(v.c_str(), "stretch")) ? "fullscreen" : "window";
    if (n == "PORT_SSAA") {
        const double s = v.empty() ? 1.0 : atof(v.c_str());
        return s >= 1.75 ? "2" : s >= 1.25 ? "1.5" : s >= 0.875 ? "1" : s >= 0.71 ? "0.75" : s >= 0.58 ? "0.67" : "0.5";
    }
    if (n == "PORT_SHARPEN") {
        if (v.empty() || !_stricmp(v.c_str(), "auto")) return "auto";
        for (const char* w : { "off", "low", "medium", "high" }) if (!_stricmp(v.c_str(), w)) return w;
        const double s = atof(v.c_str());       /* a number of stops: the nearest word */
        return s >= 8 ? "off" : s >= 0.75 ? "low" : s >= 0.35 ? "medium" : "high";
    }
    if (n == "PORT_AA") return (!_stricmp(v.c_str(), "fxaa") || v == "1") ? "fxaa"
                             : (!_stricmp(v.c_str(), "smaa") || v == "2") ? "smaa"
                             : (!_stricmp(v.c_str(), "fsr") || !_stricmp(v.c_str(), "taa") || v == "3") ? "fsr" : "off";
    if (n == "PORT_FRAMEGEN") return !_stricmp(v.c_str(), "xess") ? "xess"
                                   : (v == "1" || !_stricmp(v.c_str(), "on") || !_stricmp(v.c_str(), "fsr")) ? "on" : "off";
    if (n == "PORT_MOTION_BLUR") return (v == "0" || !_stricmp(v.c_str(), "off")) ? "off" : "on";
    if (n == "PORT_ANISO") { const int a = atoi(v.c_str()); return a >= 12 ? "16" : a >= 6 ? "8" : a >= 2 ? "4" : "0"; }
    if (n == "PORT_QUALITY") return (v == "max" || v == "min") ? v : "game";
    if (n == "PORT_FPS_COUNTER") return (v == "tl" || v == "1") ? "tl" : v == "tr" ? "tr" : "off";
    if (n == "PORT_PAD_GLYPHS") return (v == "xbox" || v == "ps") ? v : "auto";
    return v;
}

void init_locked()
{
    if (g_init) return;
    g_init = true;
    for (Option& o : g_opts) {
        o.launch = as_entry(o, getenv(o.name));
        o.now = o.launch;
    }
}

Option* find(const std::string& name)
{
    for (Option& o : g_opts) if (name == o.name) return &o;
    return nullptr;
}

bool restart_needed_locked()
{
    for (const Option& o : g_opts) if (!o.live && o.now != o.launch) return true;
    return false;
}

/* What the next start must use: the options that differ from the launch (an empty list removes the file). */
void write_file_locked()
{
    const char* path = getenv("PORT_GAME_SETTINGS");
    if (!path || !*path) {
        fprintf(stderr, "[options] PORT_GAME_SETTINGS unset: the choice lasts until the game ends\n");
        return;
    }
    std::string text = "# Written by the game's PC GRAPHICS screen (Options): the values chosen there, used at the next start.\r\n"
                       "# The launcher takes them into its settings and removes this file.\r\n";
    int n = 0;
    for (const Option& o : g_opts) {
        if (o.now == o.launch) continue;
        std::string v = o.now;
        if (v == "screen") v = monitor_size();
        text += std::string(o.name) + "=" + v + "\r\n";
        n++;
    }
    if (!n) {
        DeleteFileA(path);
        fprintf(stderr, "[options] %s: nothing differs from the launch, file removed\n", path);
        return;
    }
    const std::string tmp = std::string(path) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) { fprintf(stderr, "[options] %s: cannot write\n", tmp.c_str()); return; }
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
    if (!MoveFileExA(tmp.c_str(), path, MOVEFILE_REPLACE_EXISTING))
        fprintf(stderr, "[options] %s: cannot replace (error %lu)\n", path, GetLastError());
    else
        fprintf(stderr, "[options] %s: %d option(s) for the next start\n", path, n);
}

void apply_live(const Option& o)
{
    const std::string n = o.name;
    if (n == "PORT_WINDOW") port_request_window(o.now == "fullscreen");
    else if (n == "PORT_AA") rsx_d3d12_set_aa(o.now == "fxaa" ? 1 : o.now == "smaa" ? 2 : o.now == "fsr" ? 3 : 0);
    else if (n == "PORT_MOTION_BLUR") rsx_d3d12_set_motion_blur(o.now != "off");
    else if (n == "PORT_FPS_COUNTER") rsx_d3d12_set_fps_overlay(o.now == "tl" ? 1 : o.now == "tr" ? 2 : 0);
    else if (n == "PORT_PAD_GLYPHS") port_pad_glyphs_set(o.now.c_str());
    else if (n == "PORT_SHARPEN") {
        const char* s = port_sharpen_stops(o.now.c_str());
        rsx_d3d12_set_sharpen(s ? (float)atof(s) : -2.0f);      /* auto: 0.25 with FSR, else none */
    }
}

void set_locked(const std::string& name, const std::string& value)
{
    Option* o = find(name);
    if (!o || !listed(*o, value)) {
        fprintf(stderr, "[options] set %s=%s: unknown, ignored\n", name.c_str(), value.c_str());
        return;
    }
    /* The focused entry written back unchanged means "as it was when the screen opened". */
    const std::string want = (value == o->shown && !o->shown_meant.empty()) ? o->shown_meant : value;
    if (want == o->now) return;
    fprintf(stderr, "[options] %s: %s -> %s%s\n", o->name, o->now.c_str(), want.c_str(),
            o->live ? " (now)" : " (at the next start)");
    o->now = want;
    o->shown = want;                    /* the list now shows it */
    o->shown_meant = want;
    if (!o->live) g_acked = false;
    if (o->live) apply_live(*o);
    write_file_locked();
}

void answer_locked(const std::string& a)
{
    g_answer = a.substr(0, ANSWER_MAX);
    g_answering = true;
    for (size_t i = 0; i < g_answer.size(); i++) vm_write8(PORT_SCRATCH_OPTION_ANSWER + (uint32_t)i, (uint8_t)g_answer[i]);
    vm_write8(PORT_SCRATCH_OPTION_ANSWER + (uint32_t)g_answer.size(), 0);
}

/* One "port:" text; false = not ours. */
bool command(uint32_t gs, const char* t)
{
    if (strncmp(t, "port:", 5)) return false;
    std::lock_guard<std::mutex> lock(g_mu);
    init_locked();
    g_gs = gs;
    g_answering = false;
    const std::string s = t + 5;
    if (s.rfind("set:", 0) == 0) {
        const size_t eq = s.find('=');
        if (eq != std::string::npos) set_locked(s.substr(4, eq - 4), s.substr(eq + 1));
    } else if (s == "get:restart") {
        answer_locked(restart_needed_locked() && !g_acked ? "1" : "0");
    } else if (s.rfind("get:", 0) == 0) {
        if (Option* o = find(s.substr(4))) {
            o->shown = o->now;
            o->shown_meant = o->now;
            answer_locked(std::string("port:set:") + o->name + "=" + o->now);
        } else answer_locked("");
    } else if (s == "ack") {
        g_acked = true;
    } else if (s == "quit") {
        fprintf(stderr, "[options] quit asked from the PC GRAPHICS screen\n");
        ps3_host_quit("PC GRAPHICS screen");
    } else if (s != "end") {
        fprintf(stderr, "[options] unknown text \"port:%s\"\n", s.c_str());
    }
    static int logged;
    if (logged < 40) { logged++; fprintf(stderr, "[options] %s%s%s\n", t, g_answering ? " -> " : "", g_answering ? g_answer.c_str() : ""); }
    return true;
}

}   // namespace

/* GameStates::FollowTransition setter (r3 = object, r4 = the text). */
int port_hook_002A1B98(ppu_context* c)
{
    const uint32_t p = (uint32_t)c->gpr[4];
    if (p < 0x10000u) return 0;
    char t[160];
    size_t i = 0;
    for (; i + 1 < sizeof t; i++) {
        const char ch = (char)vm_read8(p + (uint32_t)i);
        t[i] = ch;
        if (!ch) break;
    }
    t[i] = 0;
    if (i < 5 || t[0] != 'p') return 0;     /* the game's own transitions: "booted", "options", ... */
    return command((uint32_t)c->gpr[3], t) ? 1 : 0;
}

/* The getter: our answer while one is pending, for that object only. */
int port_hook_00C52C78(ppu_context* c)
{
    if (!g_answering) return 0;             /* unlocked read: a stale false only lets the game answer */
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_answering || (uint32_t)c->gpr[3] != g_gs) return 0;
    c->gpr[3] = PORT_SCRATCH_OPTION_ANSWER;
    return 1;
}
#endif
