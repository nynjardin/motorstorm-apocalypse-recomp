/*
 * MotorStorm: Apocalypse -- cellJpgEnc, the firmware JPEG encoder the photo mode uses.
 *
 * The toolkit has no cellJpgEnc of the real API (libs/codec/cellJpgEnc.c is a Create/Encode
 * shape nothing imports) and RPCS3 only stubs it: the eight imports were unresolved, faked
 * CELL_OK, and every photo (photo.jpg, thumb.jpg) was written with 0 bytes. Here the encode
 * is done at once (stb_image_write, compiled by the toolkit's cellPngEnc.c) when the title
 * hands a picture over; WaitForOutput then reports one finished stream.
 *
 * Structure layouts, from the title's own calls (1.06 func_00A6D898 opens the encoder,
 * func_00A6CF80 encodes one picture) and RPCS3's cellPngEnc.h, the sister library:
 *   Config        +0 maxWidth, +4 maxHeight, +8 (3), +0xC (1), +0x10 u8 enableSpu, +0x14, +0x18
 *   Attr          +0 memSize, +4 u8 cmdQueueDepth, +8 versionUpper, +0xC versionLower
 *   Resource      +0 memAddr, +4 memSize, +8 ppuThreadPriority, +0xC spuThreadPriority
 *   Picture       +0 width, +4 height, +8 pitchWidth (bytes), +0xC colorSpace, +0x10 pictureAddr,
 *                 +0x18 u64 userData
 *   EncodeParam   +0 u8 enableSpu, +4 (0), +8 dctMethod (5 = fast), +0xC (1), +0x10 (title value),
 *                 +0x14, +0x18
 *   OutputParam   +0 location (1 = buffer), +4 streamFileName, +8 streamAddr, +0xC limitSize
 *   StreamInfo    +0 state, +4 location, +8 streamFileName, +0xC streamAddr, +0x10 limitSize,
 *                 +0x14 streamSize, +0x18 processedLine, +0x20 u64 userData (the title reads
 *                 +0xC and +0x14)
 * The first calls are logged with the raw words ([port] jpgenc), to check these on a new title.
 * PORT_JPGENC=0 = the old behaviour (imports left unresolved).
 */

#include "ppu_recomp.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

extern "C" void ps3_hle_register_ctx(uint32_t nid, const char* name, void (*fn)(ppu_context*));
extern "C" void sys_fs_translate_path(const char* ps3_path, char* host_path, int host_path_size);
typedef void stbi_write_func(void* context, void* data, int size);
extern "C" int stbi_write_jpg_to_func(stbi_write_func* func, void* context, int x, int y, int comp,
                                      const void* data, int quality);

namespace {

constexpr uint32_t kErrArg = 0x80611191u, kErrEmpty = 0x80611194u, kErrOverflow = 0x806111A3u,
                   kErrFatal = 0x80611196u;
constexpr uint32_t kHandle = 0x4A50u;   /* "JP": one encoder at a time is all the title opens */

struct Stream {
    uint32_t state, location, file, addr, limit, size, lines;
    uint64_t user;
};

std::mutex g_mu;
std::vector<Stream> g_done;             /* finished, not yet taken by GetStreamInfo */

void set_rc(ppu_context* c, uint32_t rc) { c->gpr[3] = (uint64_t)(int64_t)(int32_t)rc; }

bool log_more()
{
    static std::atomic<int> n{0};
    return n.fetch_add(1) < 24;
}

void dump(const char* what, uint32_t ea, int words)
{
    if (!ea) { std::fprintf(stderr, "[port] jpgenc %s: null\n", what); return; }
    std::fprintf(stderr, "[port] jpgenc %s @%08X:", what, ea);
    for (int i = 0; i < words; i++) std::fprintf(stderr, " %08X", vm_read32(ea + 4u * (uint32_t)i));
    std::fprintf(stderr, "\n");
}

/* QueryAttr(config, attr) */
void jpg_QueryAttr(ppu_context* c)
{
    const uint32_t cfg = (uint32_t)c->gpr[3], attr = (uint32_t)c->gpr[4];
    if (!cfg || !attr) return set_rc(c, kErrArg);
    const uint32_t w = vm_read32(cfg), h = vm_read32(cfg + 4);
    if (log_more()) dump("QueryAttr config", cfg, 7);
    /* The title allocates this much and hands it back to Open; our encode works on the host. */
    vm_write32(attr + 0, 0x10000u + (w * 16u > 0x40000u ? 0x40000u : w * 16u));
    vm_write8(attr + 4, 4);
    vm_write32(attr + 8, 0x270000u);
    vm_write32(attr + 12, 0);
    (void)h;
    set_rc(c, 0);
}

/* Open(config, resource, handle*) and OpenEx(config, resourceEx, handle*) */
void jpg_Open(ppu_context* c)
{
    const uint32_t cfg = (uint32_t)c->gpr[3], res = (uint32_t)c->gpr[4], hp = (uint32_t)c->gpr[5];
    if (!cfg || !res || !hp) return set_rc(c, kErrArg);
    if (log_more()) { dump("Open config", cfg, 7); dump("Open resource", res, 4); }
    { std::lock_guard<std::mutex> lk(g_mu); g_done.clear(); }
    vm_write32(hp, kHandle);
    set_rc(c, 0);
}

void jpg_Close(ppu_context* c)
{
    if ((uint32_t)c->gpr[3] != kHandle) return set_rc(c, kErrArg);
    { std::lock_guard<std::mutex> lk(g_mu); g_done.clear(); }
    set_rc(c, 0);
}

/* WaitForInput(handle, block): the encoder is never busy (each encode finishes in its call). */
void jpg_WaitForInput(ppu_context* c)
{
    set_rc(c, (uint32_t)c->gpr[3] == kHandle ? 0 : kErrArg);
}

void jpg_write_cb(void* ctx, void* data, int size)
{
    auto* out = static_cast<std::vector<uint8_t>*>(ctx);
    out->insert(out->end(), (const uint8_t*)data, (const uint8_t*)data + size);
}

/* EncodePicture2(handle, picture, encodeParam, outputParam) */
void jpg_EncodePicture2(ppu_context* c)
{
    const uint32_t h = (uint32_t)c->gpr[3], pic = (uint32_t)c->gpr[4], ep = (uint32_t)c->gpr[5],
                   op = (uint32_t)c->gpr[6];
    if (h != kHandle || !pic || !op) return set_rc(c, kErrArg);
    const bool log = log_more();
    if (log) { dump("picture", pic, 8); dump("encodeParam", ep, 7); dump("outputParam", op, 4); }
    const uint32_t w = vm_read32(pic), ht = vm_read32(pic + 4), cs = vm_read32(pic + 12),
                   src = vm_read32(pic + 16);
    uint32_t pitch = vm_read32(pic + 8);
    const uint64_t user = vm_read64(pic + 24);
    if (!w || !ht || !src || w > 8192 || ht > 8192) return set_rc(c, kErrArg);
    /* Bytes per pixel of the input: RGB 2 = 3, RGBA 10 / ARGB 20 = 4, grayscale 1 = 1. */
    const uint32_t bpp = cs == 1 ? 1u : cs == 2 ? 3u : 4u;
    if (pitch < w * bpp) pitch = w * bpp;
    int quality = 90;
    if (ep) { const uint32_t q = vm_read32(ep + 16); if (q >= 1 && q <= 100) quality = (int)q; }

    std::vector<uint8_t> rgb((size_t)w * ht * 3);
    for (uint32_t y = 0; y < ht; y++) {
        uint8_t* d = &rgb[(size_t)y * w * 3];
        const uint32_t row = src + y * pitch;
        for (uint32_t x = 0; x < w; x++, d += 3) {
            if (bpp == 4) {
                const uint32_t p = vm_read32(row + x * 4);          /* bytes in memory order */
                const uint8_t b0 = (uint8_t)(p >> 24), b1 = (uint8_t)(p >> 16), b2 = (uint8_t)(p >> 8), b3 = (uint8_t)p;
                if (cs == 20) { d[0] = b1; d[1] = b2; d[2] = b3; }   /* ARGB */
                else          { d[0] = b0; d[1] = b1; d[2] = b2; }   /* RGBA */
            } else if (bpp == 3) {
                d[0] = vm_read8(row + x * 3); d[1] = vm_read8(row + x * 3 + 1); d[2] = vm_read8(row + x * 3 + 2);
            } else {
                d[0] = d[1] = d[2] = vm_read8(row + x);
            }
        }
    }
    std::vector<uint8_t> jpg;
    jpg.reserve((size_t)w * ht / 4);
    if (!stbi_write_jpg_to_func(jpg_write_cb, &jpg, (int)w, (int)ht, 3, rgb.data(), quality))
        return set_rc(c, kErrFatal);

    Stream s{};
    s.location = vm_read32(op);
    s.file = vm_read32(op + 4);
    s.addr = vm_read32(op + 8);
    s.limit = vm_read32(op + 12);
    s.lines = ht;
    s.user = user;
    s.size = (uint32_t)jpg.size();
    if (s.addr) {                                           /* buffer output */
        const uint32_t n = s.limit && s.size > s.limit ? s.limit : s.size;
        for (uint32_t i = 0; i < n; i++) vm_write8(s.addr + i, jpg[i]);
        if (n < s.size) { s.state = kErrOverflow; s.size = n; }
    } else if (s.file) {                                    /* file output */
        char gpath[512], hpath[1024];
        uint32_t i = 0;
        for (; i + 1 < sizeof gpath; i++) { gpath[i] = (char)vm_read8(s.file + i); if (!gpath[i]) break; }
        gpath[i] = 0;
        sys_fs_translate_path(gpath, hpath, (int)sizeof hpath);
        FILE* f = std::fopen(hpath, "wb");
        if (!f || std::fwrite(jpg.data(), 1, jpg.size(), f) != jpg.size()) s.state = 0x806111A4u;
        if (f) std::fclose(f);
    }
    if (log)
        std::fprintf(stderr, "[port] jpgenc encode %ux%u pitch %u colour %u q%d from %08X (first pixel %08X) -> "
                     "%u bytes to %s %08X (limit %u) state %08X\n", w, ht, pitch, cs, quality, src, vm_read32(src),
                     s.size, s.addr ? "buffer" : "file", s.addr ? s.addr : s.file, s.limit, s.state);
    { std::lock_guard<std::mutex> lk(g_mu); g_done.push_back(s); }
    set_rc(c, 0);
}

/* WaitForOutput(handle, streamInfoNum*, block) */
void jpg_WaitForOutput(ppu_context* c)
{
    const uint32_t h = (uint32_t)c->gpr[3], num = (uint32_t)c->gpr[4];
    if (h != kHandle || !num) return set_rc(c, kErrArg);
    uint32_t n;
    { std::lock_guard<std::mutex> lk(g_mu); n = (uint32_t)g_done.size(); }
    vm_write32(num, n);
    set_rc(c, n ? 0 : kErrEmpty);
}

/* GetStreamInfo(handle, streamInfo*) */
void jpg_GetStreamInfo(ppu_context* c)
{
    const uint32_t h = (uint32_t)c->gpr[3], si = (uint32_t)c->gpr[4];
    if (h != kHandle || !si) return set_rc(c, kErrArg);
    Stream s;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_done.empty()) return set_rc(c, kErrEmpty);
        s = g_done.front();
        g_done.erase(g_done.begin());
    }
    vm_write32(si + 0x00, s.state);
    vm_write32(si + 0x04, s.location);
    vm_write32(si + 0x08, s.file);
    vm_write32(si + 0x0C, s.addr);
    vm_write32(si + 0x10, s.limit);
    vm_write32(si + 0x14, s.size);
    vm_write32(si + 0x18, s.lines);
    vm_write32(si + 0x1C, 0);
    vm_write64(si + 0x20, s.user);
    set_rc(c, 0);
}

void jpg_Reset(ppu_context* c)
{
    { std::lock_guard<std::mutex> lk(g_mu); g_done.clear(); }
    set_rc(c, (uint32_t)c->gpr[3] == kHandle ? 0 : kErrArg);
}

} // namespace

extern "C" void port_register_jpgenc(void)
{
    const char* e = std::getenv("PORT_JPGENC");
    if (e && e[0] == '0') return;
    ps3_hle_register_ctx(0x12D9B6C5u, "cellJpgEncQueryAttr",      jpg_QueryAttr);
    ps3_hle_register_ctx(0xA4BFAE51u, "cellJpgEncOpen",           jpg_Open);
    ps3_hle_register_ctx(0x6F2D371Cu, "cellJpgEncOpenEx",         jpg_Open);
    ps3_hle_register_ctx(0x969FC5F7u, "cellJpgEncClose",          jpg_Close);
    ps3_hle_register_ctx(0x2AE79BE8u, "cellJpgEncWaitForInput",   jpg_WaitForInput);
    ps3_hle_register_ctx(0x636DC89Eu, "cellJpgEncEncodePicture2", jpg_EncodePicture2);
    ps3_hle_register_ctx(0x9B4E3A74u, "cellJpgEncWaitForOutput",  jpg_WaitForOutput);
    ps3_hle_register_ctx(0x4262E880u, "cellJpgEncGetStreamInfo",  jpg_GetStreamInfo);
    ps3_hle_register_ctx(0x0CF2B78Bu, "cellJpgEncReset",          jpg_Reset);
}
