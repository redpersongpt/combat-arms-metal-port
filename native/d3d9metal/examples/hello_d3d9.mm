// hello_d3d9.mm - smallest program on d3d9metal: plain Direct3D 9 code drawing one triangle.
//
//   build/hello_d3d9              opens a window and draws until it is closed
//   build/hello_d3d9 --png out.png  draws one frame offscreen and saves it (no window)
//
// The only d3d9metal specific call is D3D9MSetPresentationLayer: a Cocoa view has no HWND, so
// the CAMetalLayer to present into is handed over before IDirect3D9::CreateDevice. Passing
// nullptr (or never calling it) gives an offscreen device.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cstdio>
#include <cstring>

#include "d3d9m_names.h"   // IDirect3D9, IDirect3DDevice9, ... (what <d3d9.h> gives on Windows)
#include "d3d9m_d3dx.h"    // D3DX subset (here: D3DXSaveSurfaceToFileA)

@interface MetalView : NSView
@end
@implementation MetalView
- (BOOL)wantsUpdateLayer { return YES; }
- (CALayer*)makeBackingLayer { return [CAMetalLayer layer]; }
@end

struct Vertex {
    float x, y, z, rhw;
    DWORD color;
};

static void drawFrame(IDirect3DDevice9* dev, float w, float h) {
    const Vertex tri[3] = {
        {w * 0.50f, h * 0.15f, 0.5f, 1.0f, 0xFFE8743B},
        {w * 0.85f, h * 0.85f, 0.5f, 1.0f, 0xFF3BA7E8},
        {w * 0.15f, h * 0.85f, 0.5f, 1.0f, 0xFF7BE83B},
    };
    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF15181D, 1.0f, 0);
    dev->BeginScene();
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri, sizeof(Vertex));
    dev->EndScene();
    dev->Present(nullptr, nullptr, nullptr, nullptr);
}

static IDirect3DDevice9* createDevice(UINT w, UINT h) {
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d) return nullptr;
    D3DPRESENT_PARAMETERS pp = {};
    pp.BackBufferWidth = w;
    pp.BackBufferHeight = h;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    IDirect3DDevice9* dev = nullptr;
    HRESULT hr = d3d->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
    d3d->Release();
    return SUCCEEDED(hr) ? dev : nullptr;
}

static int runOffscreen(const char* png) {
    const UINT w = 640, h = 400;
    D3D9MSetPresentationLayer(nullptr);
    IDirect3DDevice9* dev = createDevice(w, h);
    if (!dev) {
        fprintf(stderr, "CreateDevice failed\n");
        return 1;
    }
    drawFrame(dev, (float)w, (float)h);
    IDirect3DSurface9* sys = nullptr;
    dev->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr);
    HRESULT hr = sys ? dev->GetFrontBufferData(0, sys) : E_FAIL;
    if (SUCCEEDED(hr)) hr = D3DXSaveSurfaceToFileA(png, D3DXIFF_PNG, sys, nullptr, nullptr);
    if (sys) sys->Release();
    dev->Release();
    if (FAILED(hr)) {
        fprintf(stderr, "could not save %s\n", png);
        return 1;
    }
    printf("wrote %s (%ux%u)\n", png, w, h);
    return 0;
}

static int runWindow() {
    const UINT w = 800, h = 500;
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    NSWindow* win = [[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, w, h)
                                                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    win.title = @"hello_d3d9";
    MetalView* view = [[MetalView alloc] initWithFrame:NSMakeRect(0, 0, w, h)];
    view.wantsLayer = YES;
    win.contentView = view;
    [win makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];

    CAMetalLayer* layer = (CAMetalLayer*)view.layer;
    layer.drawableSize = CGSizeMake(w, h);
    D3D9MSetPresentationLayer((__bridge void*)layer);
    IDirect3DDevice9* dev = createDevice(w, h);
    if (!dev) {
        fprintf(stderr, "CreateDevice failed\n");
        return 1;
    }
    while (win.isVisible) {
        @autoreleasepool {
            NSEvent* ev;
            while ((ev = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES]))
                [NSApp sendEvent:ev];
            drawFrame(dev, (float)w, (float)h);
        }
    }
    dev->Release();
    return 0;
}

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc == 3 && !strcmp(argv[1], "--png")) return runOffscreen(argv[2]);
        if (argc != 1) {
            fprintf(stderr, "usage: %s [--png out.png]\n", argv[0]);
            return 2;
        }
        return runWindow();
    }
}
