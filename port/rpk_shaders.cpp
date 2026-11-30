/* Every shader program of the title, read from its own data files at the first launch.
 *
 * The launch-time compile of the D3D12 backend (toolkit patches #87 / #88: RSX_PREWARM) replays a list
 * of shader variants before the first frame. This file builds that list from the game's archives, so
 * that a new install compiles every program the title has, not only those an earlier session drew:
 *   <PS3_VFS_ROOT>/PS3_GAME/USRDIR/ms3.psarc and <PS3_HDD0_ROOT>/game/BLES00000/USRDIR/ms3patchv01xx.psarc
 *   -> every .rpk resource pack -> its directory -> the shader objects (type 0x1D, "SHO") -> the RSX
 *   microcode -> <RSX_SHADER_CACHE>/game_shaders.bin, in the format of variants.bin (patch #84).
 * It is the C++ form of scripts/rpk_shader_list.py (formats: that script, scripts/rpk_lib.py and
 * docs/toolkit-patches.md #87). Done once: game_shaders.stamp holds the size and date of each archive,
 * and the list is rebuilt only when one of them changes. The list holds game microcode: it stays in the
 * player's cache folder. PORT_GAME_SHADERS=0 = never build it.
 *
 * Called by the backend from rsx_prewarm (g_rsx_prewarm_prepare), with the game window already up:
 * `progress` moves the bar of the loading screen. */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>
#include <sys/stat.h>

extern "C" int stbi_zlib_decode_buffer(char* obuffer, int olen, const char* ibuffer, int ilen);   /* stb_image (cellPngDec.c) */

namespace {

uint32_t be16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
uint64_t be40(const uint8_t* p) { return (uint64_t)p[0] << 32 | (uint64_t)be32(p + 1); }

/* Read-only PSARC (zlib), random access inside a file: its blocks are independent. */
struct Psarc {
    FILE* f = nullptr;
    uint32_t bs = 0;
    struct Ent { uint32_t blk; uint64_t size, off; };
    std::vector<Ent> ent;
    std::vector<uint32_t> bsz;
    std::vector<std::string> names;          /* names[i] = the path of entry i (entry 0 = the manifest) */
    int cur = -1; std::vector<uint64_t> starts;   /* block offsets of the entry read last */
    std::vector<uint8_t> raw, plain;

    ~Psarc() { if (f) fclose(f); }
    bool open(const std::string& path) {
        f = fopen(path.c_str(), "rb");
        if (!f) return false;
        uint8_t h[32];
        if (fread(h, 1, 32, f) != 32 || memcmp(h, "PSAR", 4) || memcmp(h + 8, "zlib", 4)) return false;
        const uint32_t toc_len = be32(h + 12), esz = be32(h + 16), n = be32(h + 20);
        bs = be32(h + 24);
        if (toc_len <= 32 || esz < 30 || !n || !bs || (uint64_t)n * esz > toc_len - 32) return false;
        std::vector<uint8_t> toc(toc_len - 32);
        if (fread(toc.data(), 1, toc.size(), f) != toc.size()) return false;
        ent.resize(n);
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t* e = toc.data() + (size_t)i * esz;
            ent[i] = { be32(e + 16), be40(e + 20), be40(e + 25) };
        }
        const int w = bs <= 0x10000 ? 2 : bs <= 0x1000000 ? 3 : 4;
        for (size_t p = (size_t)n * esz; p + w <= toc.size(); p += w) {
            uint32_t v = 0;
            for (int k = 0; k < w; k++) v = v << 8 | toc[p + k];
            bsz.push_back(v);
        }
        std::vector<uint8_t> man;
        if (!read(0, 0, ent[0].size, man)) return false;
        names.push_back("<manifest>");
        size_t s = 0;
        for (size_t i = 0; i <= man.size(); i++)
            if (i == man.size() || man[i] == '\n') { names.emplace_back((const char*)man.data() + s, i - s); s = i + 1; }
        return true;
    }
    bool read(int i, uint64_t start, uint64_t length, std::vector<uint8_t>& out) {
        out.clear();
        const Ent& e = ent[(size_t)i];
        if (start >= e.size) return true;
        if (length > e.size - start) length = e.size - start;
        const uint64_t nb = (e.size + bs - 1) / bs;
        if (e.blk + nb > bsz.size()) return false;
        if (cur != i) {
            starts.resize((size_t)nb);
            uint64_t pos = e.off;
            for (uint64_t k = 0; k < nb; k++) { starts[(size_t)k] = pos; const uint32_t z = bsz[e.blk + (size_t)k]; pos += z ? z : bs; }
            cur = i;
        }
        const uint64_t skip = start % bs;
        for (uint64_t k = start / bs; out.size() < skip + length && k < nb; k++) {
            const uint32_t z = bsz[e.blk + (size_t)k];
            const uint64_t want = e.size - k * bs < bs ? e.size - k * bs : bs;   /* plain bytes of this block */
            const uint32_t rd = z ? z : bs;
            raw.resize(rd);
            if (_fseeki64(f, (long long)starts[(size_t)k], SEEK_SET) != 0) return false;
            const size_t got = fread(raw.data(), 1, rd, f);
            if (z == 0 || got == want) { out.insert(out.end(), raw.begin(), raw.begin() + (ptrdiff_t)(got < want ? got : want)); continue; }
            plain.resize((size_t)want);
            const int n = stbi_zlib_decode_buffer((char*)plain.data(), (int)want, (const char*)raw.data(), (int)got);
            if (n > 0) out.insert(out.end(), plain.begin(), plain.begin() + n);
            else out.insert(out.end(), raw.begin(), raw.begin() + (ptrdiff_t)got);             /* stored */
        }
        if (out.size() < skip) { out.clear(); return true; }
        out.erase(out.begin(), out.begin() + (ptrdiff_t)skip);
        if (out.size() > length) out.resize((size_t)length);
        return true;
    }
};

struct Rec { uint32_t type; uint64_t id; uint32_t size, off; };

/* Directory of an EVOSBIG pack (scripts/rpk_lib.py parse_head). d = the header block. */
void parse_head(const std::vector<uint8_t>& d, std::vector<Rec>& recs)
{
    recs.clear();
    if (d.size() < 0x60) return;
    const size_t hsize = be32(&d[0x1E]), hoff = be32(&d[0x22]);
    size_t blk_end = hoff + hsize;
    if (blk_end > d.size()) blk_end = d.size();
    size_t pos = hoff + 0x34;
    while (pos < d.size()) {                     /* the name strings, up to the first that is not text */
        size_t e = pos;
        while (e < d.size() && d[e]) e++;
        if (e >= d.size()) break;
        bool text = true;
        for (size_t k = pos; k < e; k++) if (d[k] < 32 || d[k] >= 127) { text = false; break; }
        if (e > pos && !text) break;
        pos = e + 1;
    }
    const size_t table_start = pos;
    auto parse = [&](size_t p, Rec* out) -> size_t {      /* the next record, or 0 */
        if (p + 18 > d.size()) return 0;
        const uint32_t t = be16(&d[p]);
        uint64_t id = 0;
        for (int k = 0; k < 6; k++) id = id << 8 | d[p + 2 + (size_t)k];
        const uint32_t size = be32(&d[p + 8]), off = be32(&d[p + 12]);
        if (t > 0xFF || size > 0x80000000u) return 0;
        size_t q = p + 16;
        const uint32_t k = be16(&d[q]); q += 2;
        if (k > 20000 || q + 8u * k + 4 > blk_end) return 0;
        q += 8u * k;
        if (q + 2 > d.size()) return 0;
        const uint32_t n = be16(&d[q]); q += 2;
        if (n > 4000 || q + 4u * n + 2 > blk_end) return 0;
        q += 4u * n;
        if (q + 2 > d.size()) return 0;
        const uint32_t m = be16(&d[q]); q += 2;
        if (m > 4000 || q + 4u * m > blk_end) return 0;
        q += 4u * m;
        if (out) *out = { t, id, size, off };
        return q;
    };
    size_t p0 = 0;
    for (size_t p = table_start >= 24 ? table_start - 24 : 0; p < table_start + 64; p++) {
        size_t q = p; int ok = 0;
        for (; ok < 6; ok++) { q = parse(q, nullptr); if (!q) break; }
        if (ok == 6) { p0 = p; break; }
    }
    if (!p0) return;
    for (size_t p = p0; p + 20 < blk_end; ) {
        Rec r;
        const size_t q = parse(p, &r);
        if (!q) break;
        recs.push_back(r);
        p = q;
    }
}

/* The program of a SHO entry: kind 0 = vertex (words byte-swapped to the backend's order), 1 = fragment. */
int sho_program(const std::vector<uint8_t>& b, std::string& uc, uint32_t& ctrl)
{
    const size_t P = 0x18;
    if (b.size() < P + 0x20 || memcmp(&b[P], "SHO", 3)) return -1;
    const int kind = b[P + 7];
    const size_t S = P + be16(&b[P + 0x16]);
    if (S + 0x18 > b.size()) return -1;
    if (kind == 0) {
        const size_t n = be16(&b[S]), uoff = be16(&b[S + 0x12]);
        if (!n || S + uoff + 16 * n > b.size()) return -1;
        uc.resize(16 * n);
        for (size_t i = 0; i < 16 * n; i += 4)
            for (int k = 0; k < 4; k++) uc[i + (size_t)k] = (char)b[S + uoff + i + 3 - (size_t)k];
        ctrl = 0;
        return 0;
    }
    if (kind == 1) {
        const size_t ulen = be32(&b[S]), uoff = be32(&b[S + 0x10]);
        ctrl = be32(&b[S + 8]);
        if (!ulen || (ulen & 15) || ulen > (1u << 20) || uoff > b.size() || S + uoff + ulen > b.size()) return -1;
        uc.assign((const char*)&b[S + uoff], ulen);
        return 1;
    }
    return -1;
}

uint64_t fnv64(uint64_t h, const void* p, size_t n)
{
    const uint8_t* q = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) { h ^= q[i]; h *= 1099511628211ull; }
    return h;
}

bool ends_with_rpk(const std::string& s)
{
    return s.size() > 4 && (_stricmp(s.c_str() + s.size() - 4, ".rpk") == 0);
}

}  // namespace

extern "C" int port_game_shaders_prepare(void (*progress)(long done, long total))
{
    const char* off = getenv("PORT_GAME_SHADERS");
    const char* cache = getenv("RSX_SHADER_CACHE"); const char* root = getenv("PS3_VFS_ROOT"); const char* hdd = getenv("PS3_HDD0_ROOT");
    if ((off && off[0] == '0') || !cache || !*cache || !root || !*root) return 0;
    std::vector<std::string> archives;
    archives.push_back(std::string(root) + "/PS3_GAME/USRDIR/ms3.psarc");
    if (hdd && *hdd)
        for (int v = 1; v <= 6; v++) {
            char nm[64]; snprintf(nm, sizeof nm, "/game/BLES00000/USRDIR/ms3patchv010%d.psarc", v);
            archives.push_back(std::string(hdd) + nm);
        }
    std::string stamp = "game_shaders v1\n";
    std::vector<double> weight;                 /* the bar follows the bytes: ms3.psarc is 95 % of them */
    double weight_all = 0.0;
    for (size_t i = 0; i < archives.size(); ) {
        struct _stat64 st;
        if (_stat64(archives[i].c_str(), &st) != 0) { archives.erase(archives.begin() + (ptrdiff_t)i); continue; }
        weight.push_back((double)st.st_size); weight_all += (double)st.st_size;
        char line[1200]; snprintf(line, sizeof line, "%s %lld %lld\n", archives[i].c_str(), (long long)st.st_size, (long long)st.st_mtime);
        stamp += line; i++;
    }
    if (archives.empty()) return 0;
    const std::string list = std::string(cache) + "/game_shaders.bin", stamp_path = std::string(cache) + "/game_shaders.stamp";
    {   /* already made from these very archives? */
        FILE* s = fopen(stamp_path.c_str(), "rb"); FILE* l = fopen(list.c_str(), "rb");
        std::string have;
        if (s) { char buf[4096]; size_t n; while ((n = fread(buf, 1, sizeof buf, s)) > 0) have.append(buf, n); fclose(s); }
        if (l) fclose(l);
        if (l && have == stamp) return 1;
    }
    std::unordered_set<uint64_t> seen;
    std::unordered_set<std::string> vps, fps;
    const std::string tmp = list + ".tmp";
    FILE* out = fopen(tmp.c_str(), "wb");
    if (!out) return 0;
    long packs = 0, entries = 0, bad = 0;
    std::vector<uint8_t> head, body; std::vector<Rec> recs; std::string uc;
    double weight_done = 0.0;
    for (size_t ai = 0; ai < archives.size(); weight_done += weight[ai], ai++) {
        Psarc a;
        if (!a.open(archives[ai])) { fprintf(stderr, "[game-shaders] cannot read %s\n", archives[ai].c_str()); continue; }
        const long total = (long)a.names.size();
        for (size_t i = 1; i < a.names.size() && i < a.ent.size(); i++) {
            if (progress && (i & 15) == 0 && weight_all > 0.0)
                progress((long)((weight_done + weight[ai] * (double)i / (double)total) / weight_all * 1000.0), 1000);
            if (!ends_with_rpk(a.names[i]) || a.ent[i].size < 0x100) continue;
            if (!a.read((int)i, 0, 0x10000, head) || head.size() < 0x60 || memcmp(head.data(), "EVOSBIG ", 8)) continue;
            const uint64_t need = (uint64_t)be32(&head[0x1E]) + be32(&head[0x22]);
            if (need > head.size() && !a.read((int)i, 0, need, head)) continue;
            parse_head(head, recs);
            packs++;
            for (const Rec& r : recs) {
                if (r.type != 0x1D) continue;
                entries++;
                if (!seen.insert(r.id).second) continue;
                uint32_t ctrl = 0;
                if (!a.read((int)i, r.off, r.size, body)) { bad++; continue; }
                const int kind = sho_program(body, uc, ctrl);
                if (kind < 0) { bad++; continue; }
                if (kind == 0) {
                    if (!vps.insert(uc).second) continue;
                    const uint32_t len = (uint32_t)uc.size();
                    const uint32_t hdr[2] = { 0x31505656u /* VVP1 */, 16u + 4u + len };
                    const uint64_t h = fnv64(fnv64(1469598103934665603ull, &len, 4), uc.data(), uc.size());
                    fwrite(hdr, 4, 2, out); fwrite(&h, 8, 1, out); fwrite(&len, 4, 1, out); fwrite(uc.data(), 1, uc.size(), out);
                } else {
                    if (!fps.insert(uc).second) continue;
                    /* VarFp of the backend (patch #84): 12 u32 + unnorm_dim[16][3] + gamma[16], then 16 shadow descriptors
                     * of 4 bytes. The default inputs; the control word keeps the bits the backend looks at
                     * (0x40 = 32-bit exports, 0x0E = depth export). */
                    uint32_t vf[12 + 48] = { 0 }; uint8_t tail[16 + 64] = { 0 };
                    vf[0] = (uint32_t)uc.size(); vf[2] = vf[3] = ctrl & 0x4Eu; vf[9] = 64;
                    const uint32_t hdr[2] = { 0x31504656u /* VFP1 */, 16u + (uint32_t)sizeof vf + (uint32_t)sizeof tail + (uint32_t)uc.size() };
                    const uint64_t h = fnv64(fnv64(fnv64(1469598103934665603ull, vf, sizeof vf), tail, sizeof tail), uc.data(), uc.size());
                    fwrite(hdr, 4, 2, out); fwrite(&h, 8, 1, out); fwrite(vf, 1, sizeof vf, out); fwrite(tail, 1, sizeof tail, out);
                    fwrite(uc.data(), 1, uc.size(), out);
                }
            }
        }
    }
    const bool ok = fflush(out) == 0 && !ferror(out);
    fclose(out);
    if (!ok || (vps.empty() && fps.empty())) { remove(tmp.c_str()); return 0; }
    remove(list.c_str());
    if (rename(tmp.c_str(), list.c_str()) != 0) return 0;
    if (FILE* s = fopen(stamp_path.c_str(), "wb")) { fwrite(stamp.data(), 1, stamp.size(), s); fclose(s); }
    fprintf(stderr, "[game-shaders] %ld packs, %ld shader entries, %zu unique objects (%ld not understood): %zu vertex programs, %zu fragment programs -> %s\n",
            packs, entries, seen.size(), bad, vps.size(), fps.size(), list.c_str());
    return 1;
}
