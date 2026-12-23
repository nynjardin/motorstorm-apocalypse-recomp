/* Button pictograms of another controller (Xbox) in place of the title's PlayStation ones.
 *
 * The title's pictograms are small DXT5 textures of its UI packs. scripts/make_pad_glyphs.py makes a
 * replacement for each (same size, same format) and writes a table keyed by the size and a hash of the
 * ORIGINAL bytes (port/pad_glyphs_xbox.bin; the player's folder: recomp\pad_glyphs_xbox.bin). The D3D12
 * backend asks rsx_tex_replace_cb for every texture it uploads (toolkit patch #93): a texture of the table
 * gets the replacement's bytes, everything else its own. The game's files and memory are not touched.
 *   PORT_PAD_GLYPHS=auto (or unset)  PlayStation pictograms when a Sony pad is plugged in, else Xbox ones
 *   PORT_PAD_GLYPHS=ps | xbox         forced
 *   PORT_PAD_GLYPHS_FILE=<path>       the table (port\run.bat and port\portable.cpp give the default;
 *                                     missing: the title's own pictograms whatever the mode)
 *   PORT_PAD_GLYPHS_TRACE=1           one line per replaced upload (first 64)
 * The pads are read through XInput (a DualShock or a DualSense may reach it through DS4Windows or Steam, as a
 * virtual Xbox pad) and, since toolkit patch #158, through SDL2 for the pads XInput does not see; neither
 * path tells this file which kind is there. "auto" looks at the HID
 * devices instead: a Sony one (vendor 054C) means PlayStation. It looks again every 2 s, so plugging another
 * pad in switches the pictograms. A Sony pad hidden by HidHide is not seen: choose "ps" then.
 * The sentences that name a button (START, SELECT, R1, L1) follow the pictograms: port_pad_glyphs_tick below.
 * The mode changes live from the game's PC GRAPHICS screen (port/game_options.cpp): the backend then
 * uploads its textures again (toolkit patch #108). docs/lanceur.md, docs/hle.md. */
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "title_addrs.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

extern "C" const unsigned char* (*rsx_tex_replace_cb)(unsigned fmt, unsigned w, unsigned h,
                                                      const unsigned char* src, unsigned nbytes);
extern "C" void rsx_d3d12_tex_invalidate(void);   /* toolkit patch #108 */
extern "C" uint8_t* vm_base;

namespace {

struct Glyph {
    uint32_t w, h, nbytes;
    uint64_t hash;
    std::vector<unsigned char> data;
};

std::vector<Glyph> s_glyphs;
int s_trace = 0;

enum { MODE_AUTO = 0, MODE_PS = 1, MODE_XBOX = 2 };
std::atomic<int> s_mode{-1};          /* -1 = not read from the environment yet */
std::mutex s_mu;                      /* table load and switches */
int s_table = 0;                      /* 0 not tried, 1 loaded, -1 missing */
std::atomic<int> s_shown{-1};                     /* 1 Xbox pictograms installed, 0 the title's own */
bool s_started = false;               /* the backend has uploaded a texture: a switch must invalidate */

uint64_t fnv64(const unsigned char* p, size_t n)
{
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

bool load_table(const char* path)
{
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    char magic[8];
    uint32_t count = 0;
    bool ok = std::fread(magic, 1, 8, f) == 8 && std::memcmp(magic, "PGLY1\0\0\0", 8) == 0 &&
              std::fread(&count, 4, 1, f) == 1 && count <= 4096;
    for (uint32_t i = 0; ok && i < count; i++) {
        Glyph g;
        ok = std::fread(&g.w, 4, 1, f) == 1 && std::fread(&g.h, 4, 1, f) == 1 && std::fread(&g.nbytes, 4, 1, f) == 1 &&
             std::fread(&g.hash, 8, 1, f) == 1 && g.nbytes && g.nbytes <= (16u << 20);
        if (!ok) break;
        g.data.resize(g.nbytes);
        ok = std::fread(g.data.data(), 1, g.nbytes, f) == g.nbytes;
        if (ok) s_glyphs.push_back(std::move(g));
    }
    std::fclose(f);
    if (!ok) s_glyphs.clear();
    return ok && !s_glyphs.empty();
}

const unsigned char* replace(unsigned, unsigned w, unsigned h, const unsigned char* src, unsigned nbytes)
{
    bool hashed = false;
    uint64_t hv = 0;
    for (const Glyph& g : s_glyphs) {
        if (g.w != w || g.h != h || g.nbytes != nbytes) continue;
        if (!hashed) { hv = fnv64(src, nbytes); hashed = true; }      /* only textures of a size the table holds */
        if (g.hash != hv) continue;
        static std::atomic<int> s_n{0};
        if (s_trace && s_n.fetch_add(1) < 64)
            std::fprintf(stderr, "[pad-glyphs] %u x %u texture %016llX replaced\n", w, h, (unsigned long long)hv);
        return g.data.data();
    }
    return nullptr;
}

int parse_mode(const char* m)
{
    if (m && std::strcmp(m, "xbox") == 0) return MODE_XBOX;
    if (m && std::strcmp(m, "ps") == 0) return MODE_PS;
    return MODE_AUTO;
}

/* A Sony HID device (DualShock 3/4, DualSense, over USB or Bluetooth) is plugged in. */
bool sony_pad_present(unsigned* pid)
{
#ifdef _WIN32
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || n == 0) return false;
    std::vector<RAWINPUTDEVICELIST> list(n + 8);
    n = (UINT)list.size();
    const UINT got = GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST));
    if (got == (UINT)-1) return false;
    for (UINT i = 0; i < got; i++) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info = {};
        info.cbSize = sizeof(info);
        UINT sz = sizeof(info);
        if (GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICEINFO, &info, &sz) == (UINT)-1) continue;
        /* usage page 1 (generic desktop), usage 4 joystick / 5 gamepad: not the touchpad or the audio of a pad */
        if (info.hid.dwVendorId == 0x054C && info.hid.usUsagePage == 1 &&
            (info.hid.usUsage == 4 || info.hid.usUsage == 5)) {
            if (pid) *pid = info.hid.dwProductId;
            return true;
        }
    }
#else
    (void)pid;
#endif
    return false;
}

/* Under s_mu: installs what the mode asks for. */
void apply_locked(const char* why)
{
    int mode = s_mode.load();
    unsigned pid = 0;
    bool sony = false;
    bool xbox = mode == MODE_XBOX;
    if (mode == MODE_AUTO) { sony = sony_pad_present(&pid); xbox = !sony; }
    if (xbox && s_table == 0) {
        const char* path = std::getenv("PORT_PAD_GLYPHS_FILE");
        s_table = (path && load_table(path)) ? 1 : -1;
        if (s_table > 0) std::fprintf(stderr, "[pad-glyphs] Xbox pictograms table: %zu textures from %s\n", s_glyphs.size(), path);
        else std::fprintf(stderr, "[pad-glyphs] no Xbox table (%s): the title's own pictograms\n",
                          path ? path : "PORT_PAD_GLYPHS_FILE not set");
    }
    const int want = (xbox && s_table > 0) ? 1 : 0;
    if (want == s_shown) return;
    s_shown = want;
    rsx_tex_replace_cb = want ? replace : nullptr;
    if (mode == MODE_AUTO)
        std::fprintf(stderr, sony ? "[pad-glyphs] %s: auto, Sony pad found (PID %04X): PlayStation pictograms\n"
                                  : "[pad-glyphs] %s: auto, no Sony pad: Xbox pictograms\n", why, pid);
    else
        std::fprintf(stderr, "[pad-glyphs] %s: %s pictograms\n", why, want ? "Xbox" : "PlayStation");
    if (s_started) rsx_d3d12_tex_invalidate();
}

void read_env()
{
    if (s_mode.load() >= 0) return;
    const char* tr = std::getenv("PORT_PAD_GLYPHS_TRACE");
    s_trace = (tr && tr[0] == '1') ? 1 : 0;
    s_mode.store(parse_mode(std::getenv("PORT_PAD_GLYPHS")));
}

/* "auto" follows the pads plugged in or out. */
void watch()
{
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        if (s_mode.load() != MODE_AUTO) continue;
        std::lock_guard<std::mutex> lk(s_mu);
        apply_locked("pad change");
    }
}

/* The first upload decides: the environment is complete by then (port\portable.cpp sets its defaults in an
 * early initialiser, the backend starts long after). */
const unsigned char* first(unsigned fmt, unsigned w, unsigned h, const unsigned char* src, unsigned nbytes)
{
    {
        std::lock_guard<std::mutex> lk(s_mu);
        read_env();
        apply_locked("launch");
        s_started = true;
    }
    std::thread(watch).detach();
    return rsx_tex_replace_cb ? rsx_tex_replace_cb(fmt, w, h, src, nbytes) : nullptr;
}

struct Install {
    Install() { rsx_tex_replace_cb = first; }
} s_install;

#ifdef T_TEXT_TABLE_PTR
/* The title's texts: [T_TEXT_TABLE_PTR] = object { ?, count, file, ... }, made when the language is loaded; the file is
 * u32 count then count x { u32 id hash, u32 text }, `text` being an address once loaded (func_004CCB84). These are the
 * ids of the sentences that name a button; a title such as "START RACE" is not one of them. */
const uint32_t k_button_texts[] = {
    0xFD47F8CDu, 0xC9A3E75Fu, 0x7C965F3Bu, 0xDD6365DBu, 0x1414B61Au, 0xED248818u, 0xA471709Fu,
    0x2E9C2C55u, 0xDF68F3FEu, 0x64C5A93Fu, 0xEA225E80u, 0x1AB2131Bu, 0x02404B92u };

struct Sentence { uint32_t at; std::string own, xbox; };
std::vector<Sentence> s_texts;
uint32_t s_text_file = 0;
int s_text_shown = 0;

uint32_t g32(uint32_t a)
{
    const uint8_t* p = vm_base + a;
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* Every name is as short as the one it replaces: the sentence stays where it is. */
std::string xbox_words(const std::string& t)
{
    static const char* const k[][2] = { { "START", "MENU" }, { "Start", "MENU" }, { "SELECT", "VIEW" }, { "R1", "RB" }, { "L1", "LB" } };
    auto word = [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
    std::string out;
    for (size_t i = 0; i < t.size();) {
        size_t n = 0;
        if (i == 0 || !word(t[i - 1]))
            for (const auto& w : k) {
                n = std::strlen(w[0]);
                if (t.compare(i, n, w[0]) == 0 && (i + n == t.size() || !word(t[i + n]))) { out += w[1]; break; }
                n = 0;
            }
        if (n) i += n; else out += t[i++];
    }
    return out;
}
#endif

}  // namespace

/* Called on every vblank (main.cpp). A text widget copies its text when its screen opens: a switch shows from the
 * next screen on. */
void port_pad_glyphs_tick(void)
{
#ifdef T_TEXT_TABLE_PTR
    if (!vm_base) return;
    const int want = s_shown.load() == 1;
    const uint32_t obj = g32(T_TEXT_TABLE_PTR);
    if (obj < 0x10000u || obj >= 0xE0000000u) return;
    const uint32_t file = g32(obj + 8), count = g32(obj + 4);
    if (file < 0x10000u || file >= 0xE0000000u || !count || count > 20000u) return;
    /* another language may be loaded at the same address: the first sentence is then not the one left there */
    if (file == s_text_file && !s_texts.empty()) {
        const Sentence& s = s_texts[0];
        const std::string& now = s_text_shown ? s.xbox : s.own;
        if (std::memcmp(vm_base + s.at, now.c_str(), now.size() + 1) != 0) s_text_file = 0;
    }
    if (file != s_text_file) {
        s_texts.clear();
        s_text_file = file;
        s_text_shown = 0;
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t id = g32(file + 4 + 8 * i), at = g32(file + 8 + 8 * i);
            bool named = false;
            for (uint32_t k : k_button_texts) named |= k == id;
            if (!named || at <= file || at - file > (4u << 20)) continue;
            const char* p = (const char*)vm_base + at;
            Sentence s{ at, std::string(p, strnlen(p, 1024)), {} };
            s.xbox = xbox_words(s.own);
            if (s.own.size() < 1024 && s.xbox != s.own && s.xbox.size() <= s.own.size()) s_texts.push_back(std::move(s));
        }
        std::fprintf(stderr, "[pad-glyphs] %zu sentences name a button\n", s_texts.size());
    }
    if (want == s_text_shown) return;
    s_text_shown = want;
    for (const Sentence& s : s_texts) {
        const std::string& t = want ? s.xbox : s.own;
        std::memcpy(vm_base + s.at, t.c_str(), t.size() + 1);
    }
#endif
}

/* From the game's PC GRAPHICS screen (port/game_options.cpp): "auto", "ps" or "xbox", applied at once. */
void port_pad_glyphs_set(const char* mode)
{
    std::lock_guard<std::mutex> lk(s_mu);
    read_env();
    s_mode.store(parse_mode(mode));
    if (s_started) apply_locked("menu");
}
