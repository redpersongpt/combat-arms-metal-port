// latency_bench.mm - how long a frame's input takes to reach the screen through d3d9metal's
// presentation (development; make latency, then build/latency_bench [frames] [cpu-ms]).
//
// A small window that does not take focus, a device presenting to its CAMetalLayer with vsync, and
// a loop of frames like the game's: the "input" is read at the frame's start (where the engine
// pumps its events), then about cpu-ms of work and a few draws, then Present. The present trace
// (D3D9M_PRESENT_TRACE) gives the time each frame reached the screen; the latency of a frame is
// that time minus its start. Run with D3D9M_LOW_LATENCY=0 and 1 to compare the two pacings.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "d3d9m.h"
#include "d3d9m_names.h"

@interface BenchMetalView : NSView
@end
@implementation BenchMetalView
- (CALayer*)makeBackingLayer { return [CAMetalLayer layer]; }
@end

static void pump() {
    @autoreleasepool {
        NSEvent* ev;
        while ((ev = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES]))
            [NSApp sendEvent:ev];
    }
}

int main(int argc, char** argv) {
    const int frames = argc > 1 ? atoi(argv[1]) : 400;
    const double cpuMs = argc > 2 ? atof(argv[2]) : 1.5;
    const char* trace = getenv("D3D9M_PRESENT_TRACE");
    if (!trace || !*trace) { fprintf(stderr, "set D3D9M_PRESENT_TRACE=<file.csv>\n"); return 2; }
    // BENCH_SIZE=WxH: the window and back buffer (default 320x200)
    int benchW = 320, benchH = 200;
    if (const char* sz = getenv("BENCH_SIZE")) sscanf(sz, "%dx%d", &benchW, &benchH);
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];   // (no focus taken)
    NSWindow* win = [[NSWindow alloc] initWithContentRect:NSMakeRect(40, 40, benchW, benchH)
                                                styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    win.title = @"d3d9metal latency";
    // BENCH_VIEWS=game: the game's views (window_mac.mm): a black layer-backed container holding a
    // layer-backed view whose backing layer is the CAMetalLayer; else a layer-hosting content view.
    // BENCH_OPAQUE=1: the CAMetalLayer opaque.
    CAMetalLayer* layer = nil;
    const char* views = getenv("BENCH_VIEWS");
    if (views && !strcmp(views, "game")) {
        NSView* container = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, benchW, benchH)];
        container.wantsLayer = YES;
        container.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
        BenchMetalView* mv = [[BenchMetalView alloc] initWithFrame:container.bounds];
        mv.wantsLayer = YES;
        mv.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
        [container addSubview:mv];
        win.contentView = container;
        layer = (CAMetalLayer*)mv.layer;
    } else {
        NSView* view = win.contentView;
        view.wantsLayer = YES;
        layer = [CAMetalLayer layer];
        view.layer = layer;
    }
    if (getenv("BENCH_OPAQUE") && !strcmp(getenv("BENCH_OPAQUE"), "1")) layer.opaque = YES;
    layer.drawableSize = CGSizeMake(benchW, benchH);
    [win orderFrontRegardless];
    pump();
    D3D9MSetPresentationLayer((__bridge void*)layer);
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp = {};
    pp.BackBufferWidth = benchW;
    pp.BackBufferHeight = benchH;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    // (argument 3 "immediate": vsync off, as the game asks for)
    const bool immediate = argc > 3 && !strcmp(argv[3], "immediate");
    pp.PresentationInterval = immediate ? D3DPRESENT_INTERVAL_IMMEDIATE : D3DPRESENT_INTERVAL_ONE;
    IDirect3DDevice9* dev = nullptr;
    if (FAILED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev)) || !dev) {
        fprintf(stderr, "CreateDevice failed\n");
        return 1;
    }
    std::vector<double> start(frames);
    for (int i = 0; i < frames; i++) {
        pump();
        start[i] = CACurrentMediaTime();   // the frame's input
        const double until = start[i] + cpuMs / 1000.0;
        volatile double x = 0;
        while (CACurrentMediaTime() < until) x += 1.0;
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000 | (uint32_t)((i * 7) & 0xFF), 1.0f, 0);
        dev->Present(nullptr, nullptr, nullptr, nullptr);
    }
    dev->Flush(true);
    const double end = CACurrentMediaTime() + 0.5;
    while (CACurrentMediaTime() < end) pump();
    dev->Release();   // (closes the trace)
    d3d->Release();
    // the trace: frame, submitted_s, presented_s, ...
    FILE* f = fopen(trace, "r");
    if (!f) return 1;
    char line[256];
    std::vector<double> lat, sub, shown;
    fgets(line, sizeof line, f);
    while (fgets(line, sizeof line, f)) {
        unsigned long long fr;
        double submitted, presented;
        if (sscanf(line, "%llu,%lf,%lf", &fr, &submitted, &presented) != 3) continue;
        if (fr < 60 || fr >= (unsigned long long)frames || presented <= 0) continue;   // (the first second warms up)
        lat.push_back((presented - start[fr]) * 1000.0);
        shown.push_back(presented);
        sub.push_back((presented - submitted) * 1000.0);
    }
    fclose(f);
    if (lat.empty()) { fprintf(stderr, "no presented frames\n"); return 1; }
    // missed vsyncs: a frame shown more than a refresh and a half after the one before
    std::vector<double> gaps;
    for (size_t i = 1; i < shown.size(); i++) gaps.push_back(shown[i] - shown[i - 1]);
    std::vector<double> sortedGaps = gaps;
    std::sort(sortedGaps.begin(), sortedGaps.end());
    const double refresh = sortedGaps.empty() ? 0 : sortedGaps[sortedGaps.size() / 2];
    int missed = 0;
    for (double g : gaps) missed += g > 1.5 * refresh;
    std::sort(lat.begin(), lat.end());
    std::sort(sub.begin(), sub.end());
    auto pct = [](const std::vector<double>& v, double p) { return v[(size_t)std::min<double>(v.size() - 1, p / 100.0 * v.size())]; };
    const double fps = (frames - 60) / (start[frames - 1] - start[60]);
    printf("latency_bench: %s, low latency %s, %zu frames on screen, %.1f fps: input to screen median %.1f ms, p90 %.1f, max %.1f; "
           "Present to screen median %.1f ms; missed vsyncs %d (refresh %.2f ms)\n", immediate ? "vsync off" : "vsync on", getenv("D3D9M_LOW_LATENCY") && !strcmp(getenv("D3D9M_LOW_LATENCY"), "0") ? "off" : "on",
           lat.size(), fps, pct(lat, 50), pct(lat, 90), lat.back(), pct(sub, 50), missed, refresh * 1000.0);
    return 0;
}
