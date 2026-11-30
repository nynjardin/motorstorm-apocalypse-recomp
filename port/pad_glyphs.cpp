/* Button pictograms of another controller (Xbox) in place of the title's PlayStation ones.
 *
 * The title's pictograms are small DXT5 textures of its UI packs. scripts/make_pad_glyphs.py makes a
 * replacement for each (same size, same format) and writes a table keyed by the size and a hash of the
 * ORIGINAL bytes (port/pad_glyphs_xbox.bin; the player's folder: recomp\pad_glyphs_xbox.bin). The D3D12
 * backend asks rsx_tex_replace_cb for every texture it uploads (toolkit patch #93): a texture of the table
 * gets the replacement's bytes, everything else its own. The game's files and memory are not touched.
 *   PORT_PAD_GLYPHS=xbox        on (anything else, or the table missing: the title's own pictograms)
 *   PORT_PAD_GLYPHS_FILE=<path> the table (port\run.bat and port\portable.cpp give the default)
 *   PORT_PAD_GLYPHS_TRACE=1     one line per replaced upload (first 64)
 * The pads are read through XInput, which does not tell a PlayStation pad from an Xbox one: the choice is
 * the player's (launcher, "Button pictograms"). docs/lanceur.md. */
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" const unsigned char* (*rsx_tex_replace_cb)(unsigned fmt, unsigned w, unsigned h,
                                                      const unsigned char* src, unsigned nbytes);

namespace {

struct Glyph {
    uint32_t w, h, nbytes;
    uint64_t hash;
    std::vector<unsigned char> data;
};

std::vector<Glyph> s_glyphs;
int s_trace = 0;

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

/* The first upload decides: the environment is complete by then (port\portable.cpp sets its defaults in an
 * early initialiser, the backend starts long after). */
const unsigned char* first(unsigned fmt, unsigned w, unsigned h, const unsigned char* src, unsigned nbytes)
{
    const char* mode = std::getenv("PORT_PAD_GLYPHS");
    const char* path = std::getenv("PORT_PAD_GLYPHS_FILE");
    const char* tr = std::getenv("PORT_PAD_GLYPHS_TRACE");
    s_trace = (tr && tr[0] == '1') ? 1 : 0;
    if (mode && std::strcmp(mode, "xbox") == 0 && path && load_table(path)) {
        std::fprintf(stderr, "[pad-glyphs] Xbox pictograms: %zu textures from %s\n", s_glyphs.size(), path);
        rsx_tex_replace_cb = replace;
        return replace(fmt, w, h, src, nbytes);
    }
    if (mode && std::strcmp(mode, "xbox") == 0)
        std::fprintf(stderr, "[pad-glyphs] PORT_PAD_GLYPHS=xbox but no table (%s): the title's own pictograms\n",
                     path ? path : "PORT_PAD_GLYPHS_FILE not set");
    rsx_tex_replace_cb = nullptr;
    return nullptr;
}

struct Install {
    Install() { rsx_tex_replace_cb = first; }
} s_install;

}  // namespace
