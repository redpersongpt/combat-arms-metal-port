// direct3d.mm - IDirect3D9 subset: adapter/mode/format queries and CreateDevice.
#include "internal.h"

#import <CoreGraphics/CoreGraphics.h>

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <utility>
#include <vector>

using namespace d3d9m;

static void* g_presentationLayer = nullptr;

// Depth-stencil formats that NVIDIA/AMD/Intel D3D9 drivers do not expose (CheckDeviceFormat with
// D3DUSAGE_DEPTHSTENCIL fails): D32, D24X4S4 and D15S1.  Creating them still works (Metal stores
// every depth format as Depth32Float_Stencil8), only the capability queries say no.
static bool isUnofferedDepthFormat(D3DFORMAT f) {
    return f == D3DFMT_D32 || f == D3DFMT_D24X4S4 || f == D3DFMT_D15S1;
}

// Device types the capability queries answer for (R18).  D3D9 reports the reference rasterizer
// (D3DDEVTYPE_REF) next to the HAL - GetDeviceCaps and the Check* format queries answer for it as
// for the HAL (wined3d does the same) - while creating it needs the SDK's d3dref9.dll, which a
// player's machine does not have.  render_a's BuildDeviceList checks every format for HAL and REF
// and prints "CheckDeviceType false" for each one that fails; PickDefaultDev never picks REF
// unless the RefRast console variable asks for it.  D3DDEVTYPE_SW (no RegisterSoftwareDevice) and
// D3DDEVTYPE_NULLREF are not offered.
static bool offeredDeviceType(D3DDEVTYPE t) { return t == D3DDEVTYPE_HAL || t == D3DDEVTYPE_REF; }

void D3D9MSetPresentationLayer(void* layer) { g_presentationLayer = layer; }

D3D9MDirect3D* Direct3DCreate9(UINT) { return new D3D9MDirect3D; }

// Adapter modes: every mode the main display offers - CGDisplayCopyAllDisplayModes with the
// duplicate low-resolution (HiDPI) modes, each one with its size in points (the "looks like" desktop
// size, e.g. 1728x1117) and its backing size in pixels (the Retina native / scaled pixel modes, e.g.
// 3456x2234, 2560x1600; one back buffer pixel per physical pixel) - plus the common windowed sizes
// up to the largest of them (any size works windowed / fitted fullscreen: the window layer scales).
// Refresh rates are not told apart (render_a drops duplicate sizes); sorted by width, height.
// Computed by GetAdapterModeCount and kept for the EnumAdapterModes calls that follow it.
static std::mutex g_modeLock;
static std::vector<D3DDISPLAYMODE> g_modes;

static std::vector<D3DDISPLAYMODE> queryDisplayModes() {
    static const UINT kCommon[][2] = {
        {640, 480},   {800, 600},   {1024, 768},  {1152, 864},  {1280, 720},  {1280, 800},  {1280, 960},
        {1280, 1024}, {1366, 768},  {1440, 900},  {1600, 900},  {1600, 1200}, {1680, 1050}, {1920, 1080},
        {1920, 1200}, {2560, 1080}, {2560, 1440}, {2560, 1600}, {3440, 1440}, {3840, 2160}};
    std::vector<std::pair<UINT, UINT>> sizes;
    UINT maxW = 0, maxH = 0;
    CGDirectDisplayID d = CGMainDisplayID();
    @autoreleasepool {
        NSDictionary* opt = @{(__bridge NSString*)kCGDisplayShowDuplicateLowResolutionModes : @YES};
        CFArrayRef all = CGDisplayCopyAllDisplayModes(d, (__bridge CFDictionaryRef)opt);
        if (all) {
            for (CFIndex i = 0; i < CFArrayGetCount(all); ++i) {
                CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(all, i);
                const UINT pw = (UINT)CGDisplayModeGetPixelWidth(m), ph = (UINT)CGDisplayModeGetPixelHeight(m);
                const UINT w = (UINT)CGDisplayModeGetWidth(m), h = (UINT)CGDisplayModeGetHeight(m);
                if (w && h) sizes.push_back({w, h});
                if (pw && ph) sizes.push_back({pw, ph});
                maxW = std::max(maxW, std::max(w, pw));
                maxH = std::max(maxH, std::max(h, ph));
            }
            CFRelease(all);
        }
    }
    if (!maxW) {   // no display (headless): the current size, else the classic list up to 1920x1200
        maxW = (UINT)CGDisplayPixelsWide(d);
        maxH = (UINT)CGDisplayPixelsHigh(d);
        if (maxW) sizes.push_back({maxW, maxH});
        else maxW = 1920, maxH = 1200;
    }
    for (auto& c : kCommon)
        if (c[0] <= maxW && c[1] <= maxH) sizes.push_back({c[0], c[1]});
    std::sort(sizes.begin(), sizes.end());
    sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
    std::vector<D3DDISPLAYMODE> out;
    for (auto& sz : sizes) out.push_back({sz.first, sz.second, 60, D3DFMT_X8R8G8B8});
    return out;
}

static std::vector<D3DDISPLAYMODE> displayModes(bool refresh) {
    std::lock_guard<std::mutex> g(g_modeLock);
    if (refresh || g_modes.empty()) g_modes = queryDisplayModes();
    return g_modes;
}

HRESULT D3D9MDirect3D::GetAdapterIdentifier(UINT Adapter, DWORD, D3DADAPTER_IDENTIFIER9* p) {
    if (Adapter != 0 || !p) return D3DERR_INVALIDCALL;
    memset(p, 0, sizeof *p);
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    snprintf(p->Driver, sizeof p->Driver, "d3d9metal");
    snprintf(p->Description, sizeof p->Description, "%s (Metal)", dev ? dev.name.UTF8String : "Metal");
    snprintf(p->DeviceName, sizeof p->DeviceName, "\\\\.\\DISPLAY1");
    p->VendorId = 0x106B;   // Apple
    p->DeviceId = 0x0001;
    return D3D_OK;
}

UINT D3D9MDirect3D::GetAdapterModeCount(UINT Adapter, D3DFORMAT Format) {
    if (Adapter != 0 || (Format != D3DFMT_X8R8G8B8 && Format != D3DFMT_A8R8G8B8)) return 0;
    return (UINT)displayModes(true).size();
}

HRESULT D3D9MDirect3D::EnumAdapterModes(UINT Adapter, D3DFORMAT Format, UINT Mode, D3DDISPLAYMODE* p) {
    std::vector<D3DDISPLAYMODE> modes = displayModes(false);
    if (Adapter != 0 || !p || Mode >= modes.size()) return D3DERR_INVALIDCALL;
    if (Format != D3DFMT_X8R8G8B8 && Format != D3DFMT_A8R8G8B8) return D3DERR_NOTAVAILABLE;
    *p = modes[Mode];
    p->Format = Format;
    return D3D_OK;
}

HRESULT D3D9MDirect3D::GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE* p) {
    if (Adapter != 0 || !p) return D3DERR_INVALIDCALL;
    UINT w = (UINT)CGDisplayPixelsWide(CGMainDisplayID()), h = (UINT)CGDisplayPixelsHigh(CGMainDisplayID());
    *p = {w ? w : 1920, h ? h : 1080, 60, D3DFMT_X8R8G8B8};
    return D3D_OK;
}

HRESULT D3D9MDirect3D::CheckDeviceType(UINT Adapter, D3DDEVTYPE t, D3DFORMAT, D3DFORMAT bb, D3D9M_BOOL) {
    if (Adapter != 0 || !offeredDeviceType(t)) return D3DERR_NOTAVAILABLE;
    return (bb == D3DFMT_X8R8G8B8 || bb == D3DFMT_A8R8G8B8 || bb == D3DFMT_UNKNOWN) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

HRESULT D3D9MDirect3D::CheckDeviceFormat(UINT Adapter, D3DDEVTYPE t, D3DFORMAT, DWORD usage, D3DRESOURCETYPE rtype,
                                         D3DFORMAT fmt) {
    if (Adapter != 0 || !offeredDeviceType(t)) return D3DERR_NOTAVAILABLE;
    const FormatInfo* fi = formatInfo(fmt);
    if (!fi) return D3DERR_NOTAVAILABLE;
    if (rtype == D3DRTYPE_VOLUMETEXTURE || rtype == D3DRTYPE_VOLUME) return D3DERR_NOTAVAILABLE;
    // D3D9 hardware (NVIDIA/AMD/Intel drivers, wined3d) does not expose 24-bit R8G8B8 for device
    // resources.  render_a relies on it: its FORMAT_LIGHTMAP pick tries R8G8B8 first and fills it
    // with a byte copy of the R,G,B lightmap data (pixelformat.cpp GenericCopy), which only the
    // X8R8G8B8 fallback (Convert24to32: R,G,B -> B,G,R,X) stores in D3D order.  Creating R8G8B8
    // resources stays possible (D3DX / SYSTEMMEM / SCRATCH, converted on upload).
    if (fmt == D3DFMT_R8G8B8) return D3DERR_NOTAVAILABLE;
    if ((usage & D3DUSAGE_DEPTHSTENCIL) && !fi->depth) return D3DERR_NOTAVAILABLE;
    // Depth formats D3D9 hardware does not offer (R1): render_a's default ZBitDepth 32 /
    // StencilBitDepth 0 asks for D32 first and must fall back to D24S8 like on Windows, which gives
    // it a stencil buffer (m_bHasStencilBuffer: stencil cleared with the Z buffer every frame).
    if ((usage & D3DUSAGE_DEPTHSTENCIL) && isUnofferedDepthFormat(fmt)) return D3DERR_NOTAVAILABLE;
    if (!(usage & D3DUSAGE_DEPTHSTENCIL) && fi->depth && rtype != D3DRTYPE_SURFACE) return D3DERR_NOTAVAILABLE;
    if ((usage & D3DUSAGE_RENDERTARGET) && !fi->renderable) return D3DERR_NOTAVAILABLE;
    if ((usage & D3DUSAGE_QUERY_SRGBREAD) || (usage & D3DUSAGE_QUERY_SRGBWRITE) || (usage & D3DUSAGE_QUERY_VERTEXTEXTURE))
        return D3DERR_NOTAVAILABLE;
    if ((usage & D3DUSAGE_AUTOGENMIPMAP) && fi->blockBytes) return D3DOK_NOAUTOGEN;
    return D3D_OK;
}

HRESULT D3D9MDirect3D::CheckDeviceMultiSampleType(UINT Adapter, D3DDEVTYPE t, D3DFORMAT, D3D9M_BOOL,
                                                  D3DMULTISAMPLE_TYPE ms, DWORD* q) {
    if (q) *q = 1;
    // MSAA is not implemented by the layer: only D3DMULTISAMPLE_NONE is reported.
    return (Adapter == 0 && offeredDeviceType(t) && ms == D3DMULTISAMPLE_NONE) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

HRESULT D3D9MDirect3D::CheckDepthStencilMatch(UINT Adapter, D3DDEVTYPE t, D3DFORMAT, D3DFORMAT, D3DFORMAT ds) {
    const FormatInfo* fi = formatInfo(ds);
    return (Adapter == 0 && offeredDeviceType(t) && fi && fi->depth && !isUnofferedDepthFormat(ds)) ? D3D_OK
                                                                                                    : D3DERR_NOTAVAILABLE;
}

HRESULT D3D9MDirect3D::GetDeviceCaps(UINT Adapter, D3DDEVTYPE t, D3DCAPS9* c) {
    if (Adapter != 0 || !c) return D3DERR_INVALIDCALL;
    if (!offeredDeviceType(t)) return D3DERR_NOTAVAILABLE;
    D3D9MFillCaps(c);
    c->DeviceType = t;
    return D3D_OK;
}

HRESULT D3D9MDirect3D::CreateDevice(UINT Adapter, D3DDEVTYPE t, HWND hFocus, DWORD flags, D3DPRESENT_PARAMETERS* pp,
                                    D3D9MDevice** out) {
    if (Adapter != 0 || !pp || !out) return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL) return D3DERR_NOTAVAILABLE;   // no reference rasterizer (see offeredDeviceType)
    D3D9MCreateParams cp;
    cp.pp = *pp;
    if (!cp.pp.hDeviceWindow) cp.pp.hDeviceWindow = hFocus;
    cp.metalLayer = g_presentationLayer;
    cp.behaviorFlags = flags;
    HRESULT hr = D3D9MCreateDevice(&cp, out);
    if (SUCCEEDED(hr)) {
        // D3D fills in defaulted back buffer parameters.
        D3D9MSurface* bb = nullptr;
        (*out)->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
        D3DSURFACE_DESC d;
        bb->GetDesc(&d);
        bb->Release();
        pp->BackBufferWidth = d.Width;
        pp->BackBufferHeight = d.Height;
        pp->BackBufferFormat = d.Format;
        if (!pp->BackBufferCount) pp->BackBufferCount = 1;
    }
    return hr;
}
