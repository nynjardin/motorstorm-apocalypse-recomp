/* MotorStorm local patch #167: the few entry points of Intel's XeSS Frame Generation (libxess_fg.dll, XeSS SDK 3)
 * and Xe Low Latency (libxell.dll) that rsx_d3d12_backend.c calls. Written here from the SDK's developer guides:
 * Intel's own headers are not ours to redistribute. Both DLLs are loaded at run time and never in Git; without
 * them the option stays off. Values and layouts checked against SDK 3.0.2 (every struct is packed on 8 bytes,
 * every enum is an int). */
#ifndef RSX_XEFG_H
#define RSX_XEFG_H

#include <stdint.h>
#include <d3d12.h>
#include <dxgi1_5.h>

typedef struct XefgCtx_* XefgCtx;
typedef struct XellCtx_* XellCtx;

/* result codes: 0 = done, > 0 = warning, < 0 = error */
enum { XEFG_LOG_DEBUG = 0, XEFG_LOG_INFO = 1, XEFG_LOG_WARNING = 2, XEFG_LOG_ERROR = 3 };
enum { XEFG_RES_HUDLESS = 0, XEFG_RES_DEPTH = 1, XEFG_RES_MOTION = 2, XEFG_RES_UI = 3, XEFG_RES_BACKBUFFER = 4 };
enum { XEFG_UNTIL_PRESENT = 0, XEFG_ONLY_NOW = 1 };
enum { XEFG_UI_AUTO = 0, XEFG_UI_NONE = 1, XEFG_UI_BACKBUFFER_HUDLESS = 4 };
enum { XEFG_DBG_ONLY_GENERATED = 0, XEFG_DBG_TAG_GENERATED = 1, XEFG_DBG_SHOW_FAILED = 2 };
enum { XELL_SIM_START = 0, XELL_SIM_END, XELL_SUBMIT_START, XELL_SUBMIT_END, XELL_PRESENT_START, XELL_PRESENT_END };

#pragma pack(push, 8)
typedef struct {
    IDXGISwapChain* app_swapchain;      /* NULL with InitFromSwapChainDesc */
    uint32_t        flags;              /* 0: depth not inverted, motion in pixels, without the jitter */
    uint32_t        max_generated;      /* 1 = one picture between two (all a card that is not Intel's can do) */
    uint32_t        creation_node, visible_node;
    ID3D12Heap*     buffer_heap;  uint64_t buffer_heap_offset;
    ID3D12Heap*     texture_heap; uint64_t texture_heap_offset;
    ID3D12PipelineLibrary* pipeline_library;
    int32_t         ui_mode;
} XefgInit;

typedef struct {
    int32_t         type, validity;
    uint32_t        base_x, base_y, width, height;
    ID3D12Resource* resource;
    D3D12_RESOURCE_STATES state;
} XefgResource;

typedef struct {
    float    view[16], proj[16];        /* row-major, row vectors, no jitter */
    float    jitter_x, jitter_y;        /* pixels, -0.5..0.5 */
    float    motion_scale_x, motion_scale_y;
    uint32_t reset;                     /* no picture made for this frame (cut) */
    float    frame_ms;
} XefgConstants;

typedef struct {
    uint32_t presented;                 /* pictures shown for the last Present */
    int32_t  result;
    uint32_t enabled;
} XefgStatus;

typedef struct { uint16_t major, minor, patch, reserved; } XefgVersion;

typedef struct {
    uint32_t min_interval_us;           /* its own frame limiter: 0 = none */
    uint32_t mode;                      /* bit 0: latency reduction on */
} XellSleep;
#pragma pack(pop)

typedef char XefgInitSize_[sizeof(XefgInit) == 72 ? 1 : -1];
typedef char XefgResourceSize_[sizeof(XefgResource) == 40 ? 1 : -1];
typedef char XefgConstantsSize_[sizeof(XefgConstants) == 152 ? 1 : -1];

typedef void (*XefgLogFn)(const char* text, int32_t level, void* user);

typedef struct {
    int32_t (*GetVersion)(XefgVersion*);
    int32_t (*CreateContext)(ID3D12Device*, XefgCtx*);
    int32_t (*SetLoggingCallback)(XefgCtx, int32_t level, XefgLogFn, void* user);
    int32_t (*SetLatencyReduction)(XefgCtx, void* xell);
    int32_t (*InitFromSwapChainDesc)(XefgCtx, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*,
                                     ID3D12CommandQueue*, IDXGIFactory2*, const XefgInit*);
    int32_t (*GetSwapChainPtr)(XefgCtx, REFIID, void**);
    int32_t (*SetEnabled)(XefgCtx, uint32_t);
    int32_t (*TagFrameResource)(XefgCtx, ID3D12CommandList*, uint32_t id, const XefgResource*);
    int32_t (*TagFrameConstants)(XefgCtx, uint32_t id, const XefgConstants*);
    int32_t (*SetPresentId)(XefgCtx, uint32_t id);
    int32_t (*GetLastPresentStatus)(XefgCtx, XefgStatus*);
    int32_t (*SetUiCompositionState)(XefgCtx, int32_t on);
    int32_t (*EnableDebugFeature)(XefgCtx, int32_t what, uint32_t on, void*);
    int32_t (*Destroy)(XefgCtx);
    int32_t (*XellCreateContext)(ID3D12Device*, XellCtx*);
    int32_t (*XellSetSleepMode)(XellCtx, const XellSleep*);
    int32_t (*XellSleepFrame)(XellCtx, uint32_t id);
    int32_t (*XellAddMarker)(XellCtx, uint32_t id, int32_t marker);
    int32_t (*XellDestroy)(XellCtx);
} XefgApi;

/* Every entry point, or 0 (and *missing = the first one that is not there). */
static int xefg_api_load(XefgApi* a, HMODULE fg, HMODULE ll, const char** missing)
{
    const struct { HMODULE m; const char* name; void** to; } e[] = {
        { fg, "xefgSwapChainGetVersion",               (void**)&a->GetVersion },
        { fg, "xefgSwapChainD3D12CreateContext",       (void**)&a->CreateContext },
        { fg, "xefgSwapChainSetLoggingCallback",       (void**)&a->SetLoggingCallback },
        { fg, "xefgSwapChainSetLatencyReduction",      (void**)&a->SetLatencyReduction },
        { fg, "xefgSwapChainD3D12InitFromSwapChainDesc", (void**)&a->InitFromSwapChainDesc },
        { fg, "xefgSwapChainD3D12GetSwapChainPtr",     (void**)&a->GetSwapChainPtr },
        { fg, "xefgSwapChainSetEnabled",               (void**)&a->SetEnabled },
        { fg, "xefgSwapChainD3D12TagFrameResource",    (void**)&a->TagFrameResource },
        { fg, "xefgSwapChainTagFrameConstants",        (void**)&a->TagFrameConstants },
        { fg, "xefgSwapChainSetPresentId",             (void**)&a->SetPresentId },
        { fg, "xefgSwapChainGetLastPresentStatus",     (void**)&a->GetLastPresentStatus },
        { fg, "xefgSwapChainSetUiCompositionState",    (void**)&a->SetUiCompositionState },
        { fg, "xefgSwapChainEnableDebugFeature",       (void**)&a->EnableDebugFeature },
        { fg, "xefgSwapChainDestroy",                  (void**)&a->Destroy },
        { ll, "xellD3D12CreateContext",                (void**)&a->XellCreateContext },
        { ll, "xellSetSleepMode",                      (void**)&a->XellSetSleepMode },
        { ll, "xellSleep",                             (void**)&a->XellSleepFrame },
        { ll, "xellAddMarkerData",                     (void**)&a->XellAddMarker },
        { ll, "xellDestroyContext",                    (void**)&a->XellDestroy },
    };
    for (int i = 0; i < (int)(sizeof e / sizeof e[0]); i++) {
        *e[i].to = (void*)GetProcAddress(e[i].m, e[i].name);
        if (!*e[i].to) { *missing = e[i].name; return 0; }
    }
    return 1;
}

#endif
