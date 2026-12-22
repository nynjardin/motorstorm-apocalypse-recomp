/* usb_wheel.cpp -- PORT_WHEEL: the title sees a Logitech G27 on its USB port.
 *
 * The title carries Logitech's own PS3 wheel driver, which talks to the wheel through cellUsbd: it registers itself
 * (cellUsbdRegisterExtraLdd2, vendor 046D products C283-C29B), is asked "is this yours?" (probe), sets the wheel up
 * (attach), then reads an 11-byte report again and again and writes the force feedback commands. This file is the
 * other side: the USB bus with one G27 on it. The toolkit's cellUsbd.c is a stub whose signatures are not the
 * console's, so the eleven functions the title imports are answered here instead, and only with PORT_WHEEL set:
 * without it nothing is registered and the title behaves exactly as before.
 *
 * The wheel behind it:
 *   PORT_WHEEL=auto | <VID>:<PID>   the player's own wheel, read through SDL2 (wheel_sdl.cpp); plugged in and out as it is.
 *   PORT_WHEEL=fake                 none (tests): WHEEL_FILE=<path> moves it, one line:
 *       <steering -1000..1000> <throttle 0..1000> <brake 0..1000> <clutch 0..1000> [buttons, hex] [hat 0-7, 8 = released]
 *     or "x" = unplugged. Buttons: wheel.h.
 * The force feedback commands go to that wheel (wheel_haptic.cpp); the first ones are written to the log.
 *
 * Threads: every callback into the title comes from one host thread (the console's USB thread); nothing is called
 * back from inside a cellUsbd call, whose caller may hold the driver's locks. */

#include "ppu_recomp.h"
#include "wheel.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" void ps3_hle_register_ctx(uint32_t nid, const char* name, void (*fn)(ppu_context*));
extern "C" uint64_t ppu_guest_call(uint32_t opd, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3,
                                   uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7);

namespace {

constexpr uint32_t USBD_INVALID = 0x80110003u;     /* any negative value: the driver only tests the sign or zero */
constexpr uint32_t DEVICE_ID = 1;
constexpr uint32_t PIPE_CONTROL = 1, PIPE_IN = 2, PIPE_OUT = 3;
constexpr uint16_t VENDOR = 0x046D, PRODUCT = 0xC29B;
constexpr uint32_t STALL = 4;                      /* completion code: the device refused the request */
constexpr uint32_t NO_ANSWER = 5;                  /* ... the device is gone */
constexpr DWORD    REPORT_MS = 4;

/* The G27's descriptors: device, configuration, interface, HID, interrupt IN 0x81, interrupt OUT 0x01. */
const uint8_t kDescriptors[] = {
    0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x08, 0x6D, 0x04, 0x9B, 0xC2, 0x38, 0x12, 0x01, 0x02, 0x00, 0x01,
    0x09, 0x02, 0x29, 0x00, 0x01, 0x01, 0x04, 0x80, 0x31,
    0x09, 0x04, 0x00, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00,
    0x09, 0x21, 0x11, 0x01, 0x21, 0x01, 0x22, 0x85, 0x00,
    0x07, 0x05, 0x81, 0x03, 0x10, 0x00, 0x02,
    0x07, 0x05, 0x01, 0x03, 0x10, 0x00, 0x02,
};
/* Guest copy of them: port scratch, past game_options.cpp's 0x02041000 (see hle_overrides.cpp). */
constexpr uint32_t GUEST_DESCRIPTORS = 0x02041100;

struct Ldd { uint32_t ops, vendor, first, last; };
struct Done { uint32_t callback, result, count, arg; };
struct Read { uint32_t buffer, length, callback, arg; };

std::mutex        g_lock;                          /* everything below */
Ldd               g_ldd[8];
int               g_ldds;
std::deque<Done>  g_done;                          /* transfers finished, callback still to be made */
Read              g_read;
bool              g_reading;
uint32_t          g_private;
std::atomic<uint32_t> g_owner_ops{0};              /* ops of the driver that took the wheel */
HANDLE            g_wake;

uint32_t arg(const ppu_context* c, int n) { return (uint32_t)c->gpr[3 + n]; }

/* WHEEL_TRACE=1: the first calls of the driver, with their return address in the title. */
void ret(ppu_context* c, uint32_t v)
{
    static const char* on = std::getenv("WHEEL_TRACE");
    static std::atomic<int> n{0};
    if (on && *on == '1' && n.fetch_add(1) < 200)
        std::fprintf(stderr, "[wheel] call from %08X (%08X %08X %08X) -> %08X\n", (uint32_t)c->lr, arg(c, 0), arg(c, 1), arg(c, 2), v);
    c->gpr[3] = (uint64_t)(int64_t)(int32_t)v;
}

/* ---- the wheel ---- */

int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

bool g_real;                                       /* the player's wheel, not WHEEL_FILE */

/* false: unplugged */
bool read_wheel_file(Wheel& out)
{
    static Wheel w;
    static bool plugged = true;
    static const char* path = std::getenv("WHEEL_FILE");
    static DWORD next = 0;
    const DWORD now = GetTickCount();
    if (!path || !*path || (LONG)(now - next) < 0) { out = w; return plugged; }
    next = now + 20;
    if (FILE* f = std::fopen(path, "r")) {
        char line[96] = "";
        int s, t = 0, b = 0, c = 0;
        Wheel n;
        if (std::fgets(line, sizeof line, f)) {
            if (std::sscanf(line, "%d %d %d %d %x %u", &s, &t, &b, &c, &n.buttons, &n.hat) >= 1) {
                n.steering = s / 1000.0f; n.throttle = t / 1000.0f; n.brake = b / 1000.0f; n.clutch = c / 1000.0f;
                w = n;
                plugged = true;
            } else if (line[0] == 'x') {
                plugged = false;
            }
        }
        std::fclose(f);
    }
    out = w;
    return plugged;
}

bool read_wheel(Wheel& w) { return g_real ? wheel_sdl_read(w) : read_wheel_file(w); }

/* The G27's native report, as the title's driver takes it apart (func_007EC1B8). A pedal at rest reads 0xFF. */
void make_report(const Wheel& w, uint8_t r[11])
{
    const unsigned s = (unsigned)clamp(0x2000 + (int)(w.steering * 0x1FFF), 0, 0x3FFF);
    auto pedal = [](float v) { return (uint8_t)clamp(255 - (int)(v * 255 + 0.5f), 0, 255); };
    std::memset(r, 0, 11);
    r[0] = (uint8_t)((w.hat > 8 ? 8 : w.hat) | (w.buttons & 0xF) << 4);
    r[1] = (uint8_t)(w.buttons >> 4);
    r[3] = (uint8_t)((s & 0x3F) << 2);
    r[4] = (uint8_t)(s >> 6);
    r[5] = pedal(w.throttle);
    r[6] = pedal(w.brake);
    r[7] = pedal(w.clutch);
    r[8] = r[9] = 0x80;                            /* gear lever at rest */
}

void take_force(uint32_t buffer, uint32_t length)
{
    static uint8_t last[16];
    static unsigned lines, total;
    uint8_t b[16] = {};
    const uint32_t n = length < sizeof b ? length : (uint32_t)sizeof b;
    for (uint32_t i = 0; i < n; i++) b[i] = vm_read8(buffer + i);
    wheel_force_command(b, n);
    total++;
    if (std::memcmp(b, last, sizeof b) == 0 || lines >= 400) return;
    std::memcpy(last, b, sizeof b);
    lines++;
    std::fprintf(stderr, "[wheel] force #%u:", total);
    for (uint32_t i = 0; i < n; i++) std::fprintf(stderr, " %02X", b[i]);
    std::fprintf(stderr, "\n");
}

/* ---- the USB thread ---- */

/* Asks each registered driver about the wheel; the first that takes it is its owner. */
bool plug_in()
{
    for (int i = 0;; i++) {
        Ldd d;
        {
            std::lock_guard<std::mutex> l(g_lock);
            if (i >= g_ldds) return false;
            d = g_ldd[i];
        }
        if (d.vendor != VENDOR || PRODUCT < d.first || PRODUCT > d.last) continue;
        const int32_t probe = (int32_t)ppu_guest_call(vm_read32(d.ops + 4), DEVICE_ID, 0, 0, 0, 0, 0, 0, 0);
        std::fprintf(stderr, "[wheel] probe -> %d\n", probe);
        if (probe != 0) continue;
        g_owner_ops = d.ops;
        const int32_t attach = (int32_t)ppu_guest_call(vm_read32(d.ops + 8), DEVICE_ID, 0, 0, 0, 0, 0, 0, 0);
        std::fprintf(stderr, "[wheel] attach -> %d\n", attach);
        if (attach == 0) return true;
        g_owner_ops = 0;
    }
}

/* The wheel is gone: the read under way ends with an error, then the driver is told. */
void unplug()
{
    Read r;
    bool reading;
    {
        std::lock_guard<std::mutex> l(g_lock);
        r = g_read;
        reading = g_reading;
        g_reading = false;
    }
    wheel_sdl_in_use(false);
    wheel_force_reset();
    if (reading) ppu_guest_call(r.callback, NO_ANSWER, 0, r.arg, 0, 0, 0, 0, 0);
    const uint32_t ops = g_owner_ops.exchange(0);
    if (!ops) return;
    const int32_t detach = (int32_t)ppu_guest_call(vm_read32(ops + 12), DEVICE_ID, 0, 0, 0, 0, 0, 0, 0);
    std::fprintf(stderr, "[wheel] detach -> %d\n", detach);
}

DWORD WINAPI usb_thread(void*)
{
    Wheel wheel;
    bool plugged = false;
    int tried = 0;                                 /* drivers already asked without success */
    unsigned long long reports = 0;
    for (;;) {
        WaitForSingleObject(g_wake, REPORT_MS);
        int drivers;
        {
            std::lock_guard<std::mutex> l(g_lock);
            drivers = g_ldds;
        }
        if (!read_wheel(wheel)) {
            if (plugged) unplug();
            plugged = false;
            tried = 0;
        } else if (!plugged && drivers > tried) {
            Sleep(100);                            /* let the driver finish registering */
            reports = 0;
            plugged = plug_in();
            tried = drivers;
        }
        for (;;) {
            Done d;
            {
                std::lock_guard<std::mutex> l(g_lock);
                if (g_done.empty()) break;
                d = g_done.front();
                g_done.pop_front();
            }
            if (d.callback) ppu_guest_call(d.callback, d.result, d.count, d.arg, 0, 0, 0, 0, 0);
        }
        static DWORD last_report = 0;
        if (GetTickCount() - last_report < REPORT_MS) continue;
        Read r;
        {
            std::lock_guard<std::mutex> l(g_lock);
            if (!g_reading) continue;
            if (!plugged) continue;
            r = g_read;
            g_reading = false;
        }
        last_report = GetTickCount();
        uint8_t report[11];
        make_report(wheel, report);
        const uint32_t n = r.length < sizeof report ? r.length : (uint32_t)sizeof report;
        for (uint32_t i = 0; i < n; i++) vm_write8(r.buffer + i, report[i]);
        if (reports++ == 0) {
            std::fprintf(stderr, "[wheel] first report read by the title (%u of %u bytes)\n", n, r.length);
            wheel_sdl_in_use(true);
        }
        ppu_guest_call(r.callback, 0, n, r.arg, 0, 0, 0, 0, 0);
    }
}

/* ---- cellUsbd, as the title calls it ---- */

void usbd_init(ppu_context* c)
{
    for (uint32_t i = 0; i < sizeof kDescriptors; i++) vm_write8(GUEST_DESCRIPTORS + i, kDescriptors[i]);
    ret(c, 0);
}

void usbd_register(ppu_context* c)                 /* (ops, vendor, first product, last product) */
{
    std::fprintf(stderr, "[wheel] driver registered: vendor %04X, products %04X-%04X\n", arg(c, 1), arg(c, 2), arg(c, 3));
    {
        std::lock_guard<std::mutex> l(g_lock);
        if (g_ldds < 8) g_ldd[g_ldds++] = { arg(c, 0), arg(c, 1), arg(c, 2), arg(c, 3) };
    }
    static std::once_flag once;
    std::call_once(once, [] {
        HANDLE t = CreateThread(nullptr, 16u << 20, usb_thread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (t) CloseHandle(t);
    });
    SetEvent(g_wake);
    ret(c, 0);
}

void usbd_unregister(ppu_context* c)
{
    std::lock_guard<std::mutex> l(g_lock);
    g_ldds = 0;
    g_reading = false;
    g_done.clear();
    ret(c, 0);
}

void usbd_scan(ppu_context* c)                     /* (device, after this descriptor or 0, type) -> descriptor or 0 */
{
    uint32_t at = 0;
    if (const uint32_t from = arg(c, 1)) {
        at = from - GUEST_DESCRIPTORS;
        if (at >= sizeof kDescriptors) return ret(c, 0);
        at += kDescriptors[at];
    }
    for (; at < sizeof kDescriptors; at += kDescriptors[at])
        if (kDescriptors[at + 1] == (uint8_t)arg(c, 2)) return ret(c, GUEST_DESCRIPTORS + at);
    ret(c, 0);
}

void usbd_open_pipe(ppu_context* c)                /* (device, endpoint descriptor or 0 = the control pipe) */
{
    const uint32_t endpoint = arg(c, 1);
    if (!endpoint) return ret(c, PIPE_CONTROL);
    ret(c, vm_read8(endpoint + 2) & 0x80 ? PIPE_IN : PIPE_OUT);
}

void usbd_close_pipe(ppu_context* c)
{
    if (arg(c, 0) == PIPE_IN) {
        std::lock_guard<std::mutex> l(g_lock);
        g_reading = false;
    }
    ret(c, 0);
}

void finish(const Done& d)
{
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_done.push_back(d);
    }
    SetEvent(g_wake);
}

void usbd_control(ppu_context* c)                  /* (pipe, request, buffer, callback, callback argument) */
{
    const uint32_t q = arg(c, 1);
    const unsigned type = vm_read8(q), request = vm_read8(q + 1), value = vm_read16(q + 2);
    const bool known = type == 0x00 && request == 9;       /* SET_CONFIGURATION */
    std::fprintf(stderr, "[wheel] control %02X/%02X value %04X index %04X length %u%s\n", type, request, value,
                 vm_read16(q + 4), vm_read16(q + 6), known ? "" : " (refused)");
    finish({ arg(c, 3), known ? 0 : STALL, 0, arg(c, 4) });
    ret(c, 0);
}

void usbd_interrupt(ppu_context* c)                /* (pipe, buffer, length, callback, callback argument) */
{
    const uint32_t buffer = arg(c, 1), length = arg(c, 2);
    if (arg(c, 0) == PIPE_IN) {
        std::lock_guard<std::mutex> l(g_lock);
        g_read = { buffer, length, arg(c, 3), arg(c, 4) };
        g_reading = true;
    } else if (arg(c, 0) == PIPE_OUT) {
        take_force(buffer, length);
        finish({ arg(c, 3), 0, length, arg(c, 4) });
    } else {
        return ret(c, USBD_INVALID);
    }
    ret(c, 0);
}

void usbd_set_private(ppu_context* c) { g_private = arg(c, 1); ret(c, 0); }
void usbd_get_private(ppu_context* c) { ret(c, g_private); }

void usbd_location(ppu_context* c)                 /* (device, u8 location[7]): port 1, no hub */
{
    for (int i = 0; i < 7; i++) vm_write8(arg(c, 1) + i, i == 0);
    ret(c, 0);
}

/* ---- sys_mempool ----
 * The driver keeps its wheels and effects in four fixed-block pools; the toolkit has no sys_mempool (its creation was an
 * unresolved call answered 0), so the driver found no memory and refused the wheel. */

struct Pool { uint32_t chunk = 0, block = 0, count = 0; std::vector<uint32_t> free; };
std::mutex              g_pool_lock;
std::condition_variable g_pool_freed;
Pool                    g_pools[16];

void pool_create(ppu_context* c)                   /* (id*, chunk, chunk size, block size, alignment) -> 0 */
{
    const uint32_t chunk = arg(c, 1), size = arg(c, 2), block = arg(c, 3);
    if (!chunk || !block || size < block) return ret(c, 0x80010002u);          /* EINVAL */
    std::lock_guard<std::mutex> l(g_pool_lock);
    for (uint32_t i = 0; i < 16; i++) {
        Pool& p = g_pools[i];
        if (p.chunk) continue;
        p.chunk = chunk; p.block = block; p.count = size / block;
        p.free.clear();
        for (uint32_t k = p.count; k-- > 0;) p.free.push_back(chunk + k * block);
        vm_write32(arg(c, 0), i + 1);
        return ret(c, 0);
    }
    ret(c, 0x80010004u);                           /* ENOMEM */
}

Pool* pool_of(uint32_t id) { return id >= 1 && id <= 16 && g_pools[id - 1].chunk ? &g_pools[id - 1] : nullptr; }

void pool_allocate(ppu_context* c, bool wait)
{
    std::unique_lock<std::mutex> l(g_pool_lock);
    Pool* p = pool_of(arg(c, 0));
    if (p && wait) g_pool_freed.wait(l, [p] { return !p->free.empty() || !p->chunk; });
    if (!p || p->free.empty()) return ret(c, 0);
    const uint32_t b = p->free.back();
    p->free.pop_back();
    ret(c, b);
}
void pool_allocate_block(ppu_context* c) { pool_allocate(c, true); }
void pool_try_allocate_block(ppu_context* c) { pool_allocate(c, false); }

void pool_free_block(ppu_context* c)
{
    std::lock_guard<std::mutex> l(g_pool_lock);
    Pool* p = pool_of(arg(c, 0));
    const uint32_t b = arg(c, 1);
    if (!p || b < p->chunk || (b - p->chunk) % p->block || (b - p->chunk) / p->block >= p->count)
        return ret(c, 0x80010002u);
    p->free.push_back(b);
    g_pool_freed.notify_one();
    ret(c, 0);
}

void pool_get_count(ppu_context* c)
{
    std::lock_guard<std::mutex> l(g_pool_lock);
    const Pool* p = pool_of(arg(c, 0));
    ret(c, p ? (uint32_t)p->free.size() : 0);
}

void pool_destroy(ppu_context* c)
{
    std::lock_guard<std::mutex> l(g_pool_lock);
    if (Pool* p = pool_of(arg(c, 0))) *p = Pool();
    g_pool_freed.notify_all();
    ret(c, 0);
}

} // namespace

extern "C" void port_register_wheel(void)
{
    const char* e = std::getenv("PORT_WHEEL");
    const bool fake = e && std::strcmp(e, "fake") == 0;
    g_real = !fake && wheel_sdl_setup();
    if (!fake && !g_real) return;
    g_wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    ps3_hle_register_ctx(0xD0E766FEu, "cellUsbdInit", usbd_init);
    ps3_hle_register_ctx(0xBD554BCBu, "cellUsbdRegisterExtraLdd2", usbd_register);
    ps3_hle_register_ctx(0x90460081u, "cellUsbdUnregisterExtraLdd", usbd_unregister);
    ps3_hle_register_ctx(0x2FB08E1Eu, "cellUsbdScanStaticDescriptor", usbd_scan);
    ps3_hle_register_ctx(0x254289ACu, "cellUsbdOpenPipe", usbd_open_pipe);
    ps3_hle_register_ctx(0x9763E962u, "cellUsbdClosePipe", usbd_close_pipe);
    ps3_hle_register_ctx(0x97CF128Eu, "cellUsbdControlTransfer", usbd_control);
    ps3_hle_register_ctx(0x0F411262u, "cellUsbdInterruptTransfer", usbd_interrupt);
    ps3_hle_register_ctx(0x63BFDB97u, "cellUsbdSetPrivateData", usbd_set_private);
    ps3_hle_register_ctx(0x5DE3AF36u, "cellUsbdGetPrivateData", usbd_get_private);
    ps3_hle_register_ctx(0xDB819E03u, "cellUsbdGetDeviceLocation", usbd_location);
    ps3_hle_register_ctx(0xCA9A60BFu, "sys_mempool_create", pool_create);
    ps3_hle_register_ctx(0x9D3C0F81u, "sys_mempool_destroy", pool_destroy);
    ps3_hle_register_ctx(0xA146A143u, "sys_mempool_allocate_block", pool_allocate_block);
    ps3_hle_register_ctx(0x05C65656u, "sys_mempool_try_allocate_block", pool_try_allocate_block);
    ps3_hle_register_ctx(0x608212FCu, "sys_mempool_free_block", pool_free_block);
    ps3_hle_register_ctx(0x25596F51u, "sys_mempool_get_count", pool_get_count);
    std::fprintf(stderr, "[wheel] PORT_WHEEL=%s: %s is a Logitech G27 for the title\n", e, fake ? "WHEEL_FILE" : "the steering wheel");
}

#else
extern "C" void port_register_wheel(void) {}
#endif
