// sys/mac/window_mac.mm - Cocoa window layer of the ENGINE_RENDERER=d3d build (see window_mac.h).
//
// The engine's HWND is a pointer to an LTMacWindow. A visible window is an NSWindow whose content
// view is backed by a CAMetalLayer; render_a's d3d_Init (patched common_init.cpp) calls
// ltmac_PrepareRenderWindow, which sizes the window and hands the layer to d3d9metal
// (D3D9MSetPresentationLayer) right before IDirect3D9::CreateDevice. An offscreen window has no
// NSWindow: d3d9metal then presents into its offscreen front buffer (automated runs).
//
// Events: ltmac_PumpEvents drains the NSApplication queue (the engine owns the main loop, like
// WinMain's PeekMessage loop) and forwards keyboard / mouse / focus / size / close events to the
// ltmac_ev_* callbacks (app/user32_mac.cpp turns them into Win32 messages and DirectInput data).
// Key events are not passed on to AppKit (no beeps, no menu shortcuts except the ones handled
// here: Cmd+Q close, Cmd+Enter / Cmd+F / Option+Enter fullscreen toggle, Cmd+M minimize). With a
// keyboard layout selected, key downs are translated by user32 like TranslateMessage (dead keys
// included); with an input method (IME) they go through the text input system (NSTextInputContext
// of the content view, which is an NSTextInputClient), the committed text becomes WM_CHAR. Raw
// (unaccelerated) mouse motion for DirectInput comes from GameController's GCMouse.
//
// Threads: AppKit is only used on the main thread; see window_mac.h for what other threads get.
// Windows are created and destroyed on the main thread; other threads (and blocks they queue on
// the main queue) only reach a window through the registry of live windows (g_winLock), so a
// destroyed window is detected instead of being used after it was freed.
//
// Objective-C++ with ARC; no engine headers (ltcompat.h's BOOL clashes with Objective-C).
#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <ImageIO/ImageIO.h>
#import <CoreServices/CoreServices.h>
#import <Carbon/Carbon.h>   // kVK_* key codes, TIS / UCKeyTranslate (HIToolbox)
#import <GameController/GameController.h>

#include <pthread.h>
#include <time.h>
#include <atomic>
#include <mutex>
#include <unordered_set>
#include <vector>

#include "window_mac.h"
#include "image_mac.h"
#include "render/arrow_cur.h"

// native port: frameworks of this file that the shared link line (mk/engine.mk ENGINE_FRAMEWORKS)
// does not carry - Carbon (TIS keyboard layouts), GameController (GCMouse raw motion) - are
// requested by the object file itself (LC_LINKER_OPTION; the archive member is force_loaded).
__asm__(".linker_option \"-framework\", \"Carbon\"\n"
        ".linker_option \"-framework\", \"GameController\"");

void D3D9MSetPresentationLayer(void* caMetalLayer);   // native/d3d9metal (d3d9m.h)

struct LTMacWindow {
    NSWindow* window = nil;
    NSView* container = nil;       // the window's content view (black): holds the game view
    NSView* view = nil;            // the game view (CAMetalLayer), placed by applyWindowed / applyFullscreen
    CAMetalLayer* layer = nil;
    int width = 0, height = 0;     // logical size (back buffer)
    bool visible = false;          // created as a visible window (ltmac_CreateMainWindow visible == 1)
    bool closed = false;
    bool fullscreen = false;
    NSRect windowedFrame = NSZeroRect;
    // state for other threads (window_mac.h): refreshed on the main thread, guarded by g_winLock
    NSRect frameCache = NSZeroRect, contentCache = NSZeroRect;   // top-left origin
    bool visibleCache = false, miniCache = false, fullscreenCache = false;
    int widthCache = 0, heightCache = 0;
};

// live windows (created, not yet destroyed) and their caches; windows are only created and
// destroyed on the main thread, so main-thread code may use a window it found here after
// unlocking, other threads only while holding the lock
static std::mutex g_winLock;
static std::unordered_set<LTMacWindow*> g_liveWindows;
static bool isLiveLocked(LTMacWindow* w) { return w && g_liveWindows.count(w) != 0; }
static bool isLive(LTMacWindow* w) {
    std::lock_guard<std::mutex> g(g_winLock);
    return isLiveLocked(w);
}

static bool g_quitRequested = false;
static LTMacWindow* g_mainWindow = nullptr;
static int g_simActive = -1;       // ltmac_SimulateActivate
static int g_lastActive = -1;
static std::atomic<bool> g_mouseLocked{false};
static unsigned g_buttonsDown = 0; // mouse buttons pressed inside the content (implicit capture)
static std::atomic<unsigned long> g_offMainCalls{0};
static std::atomic<unsigned long> g_appKitOffMain{0};
static std::atomic<double> g_cacheMouseX{0.0}, g_cacheMouseY{0.0};
static std::atomic<double> g_primaryHeight{0.0};
// An offscreen main window (-offscreen: automated runs, possibly several at once while the user works
// on the Mac) never touches the system cursor and does not read the physical mouse: no warp, no
// CGAssociateMouseAndMouseCursorPosition lock, no NSCursor hide, no GCMouse motion, and the cursor
// position is the one of the last (synthetic) mouse event. Set once the first main window exists.
static std::atomic<bool> g_offscreenMain{false};

static inline bool isMain() { return pthread_main_np() != 0; }
static inline void noteOffMain() { g_offMainCalls.fetch_add(1, std::memory_order_relaxed); }
// placed in the AppKit branches of the functions other threads may call (window_mac.h): counts any
// such branch that runs off the main thread (a broken guard); the test requires 0
static inline void appKitUse() {
    if (!isMain()) g_appKitOffMain.fetch_add(1, std::memory_order_relaxed);
}

unsigned long ltmac_OffMainThreadCalls(void) { return g_offMainCalls.load(); }
unsigned long ltmac_AppKitOffMainCalls(void) { return g_appKitOffMain.load(); }

// windowed mode (R12): like the engine's WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX window
static const NSWindowStyleMask kWindowedStyle =
    NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable;

unsigned long ltmac_WindowedStyleMask(void) { return (unsigned long)kWindowedStyle; }

static void applyWindowChrome(NSWindow* win) {
    NSWindowCollectionBehavior cb = win.collectionBehavior;
    cb &= ~(NSWindowCollectionBehaviorFullScreenPrimary | NSWindowCollectionBehaviorFullScreenAuxiliary);
    win.collectionBehavior = cb | NSWindowCollectionBehaviorFullScreenNone;
    [[win standardWindowButton:NSWindowZoomButton] setEnabled:NO];
}

// ---- forward declarations -----------------------------------------------------------------------
static void updateWindowCache(LTMacWindow* w);
static void updateLayerScaling(LTMacWindow* w);
static void refreshKeyboardLayout(void);
static void setupRawMouse(void);
static void drainRawMouse(LTMacWindow* w);
static NSCursor* g_currentCursor = nil;   // ltmac_SetCursor: kept in effect over the content view

@interface LTMacWindowDelegate : NSObject <NSWindowDelegate>
@property(nonatomic, assign) LTMacWindow* owner;
@end
@implementation LTMacWindowDelegate
- (BOOL)windowShouldClose:(NSWindow*)sender {
    if (self.owner) {
        self.owner->closed = true;
        ltmac_ev_Close(self.owner);
    }
    g_quitRequested = true;
    return NO;   // the engine destroys the window when it shuts down (WM_CLOSE -> WM_EXITGAME)
}
- (void)windowDidResize:(NSNotification*)n {
    if (!self.owner) return;
    updateWindowCache(self.owner);
    ltmac_ev_Size(self.owner, 0);
}
- (void)windowDidMove:(NSNotification*)n { if (self.owner) updateWindowCache(self.owner); }
// another screen (backing scale): the drawable stays the back buffer, the filter follows the scale
- (void)windowDidChangeBackingProperties:(NSNotification*)n {
    if (!self.owner) return;
    updateLayerScaling(self.owner);
    updateWindowCache(self.owner);
}
- (void)windowDidMiniaturize:(NSNotification*)n {
    if (!self.owner) return;
    updateWindowCache(self.owner);
    ltmac_ev_Size(self.owner, 1);
}
- (void)windowDidDeminiaturize:(NSNotification*)n {
    if (!self.owner) return;
    updateWindowCache(self.owner);
    ltmac_ev_Size(self.owner, 0);
}
@end

// ---- text input (NSTextInputClient) -----------------------------------------------------------------
// Key downs of an input method (sendKeyDown) are handed to the view's NSTextInputContext; the text
// it commits during that call is collected and reported with the key (ltmac_ev_Key,
// LTMAC_KEYTEXT_INPUT); text committed outside a key event (an IME finishing on its own, a
// candidate picked with the mouse) is reported as text without a key.
static NSMutableString* g_insertedText = nil;   // non-nil while a key event is being interpreted
static NSString* g_markedText = nil;            // current composition of an input method
static LTMacWindow* g_textOwner = nullptr;      // window whose events are being interpreted

static NSString* plainString(id s) {
    return [s isKindOfClass:[NSAttributedString class]] ? [(NSAttributedString*)s string] : (NSString*)s;
}

// A plain borderless NSWindow cannot become key after losing focus. Fullscreen uses a
// borderless style, so preserve keyboard/mouse focus eligibility across mode changes and Alt-Tab.
@interface LTMacGameWindow : NSWindow
@end
@implementation LTMacGameWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

// Content view: layer-hosting view with a CAMetalLayer; also the text input client. Keys never
// reach its keyDown: (the pump consumes them); the overrides keep AppKit quiet if one does.
@interface LTMacMetalView : NSView <NSTextInputClient>
@end
@implementation LTMacMetalView
- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        NSTrackingArea* ta = [[NSTrackingArea alloc]
            initWithRect:NSZeroRect
                 options:NSTrackingCursorUpdate | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                   owner:self
                userInfo:nil];
        [self addTrackingArea:ta];
    }
    return self;
}
- (BOOL)wantsUpdateLayer { return YES; }
- (CALayer*)makeBackingLayer { return [CAMetalLayer layer]; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
- (void)keyDown:(NSEvent*)event { (void)event; }
- (void)keyUp:(NSEvent*)event { (void)event; }
// the cursor set by the engine (IDC_CA_ARROW) stays in effect over the content (R10)
- (void)resetCursorRects {
    if (g_currentCursor) [self addCursorRect:self.bounds cursor:g_currentCursor];
}
- (void)cursorUpdate:(NSEvent*)event {
    if (g_currentCursor) [g_currentCursor set];
    else [super cursorUpdate:event];
}
// NSTextInputClient
- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
    NSString* s = plainString(string);
    g_markedText = nil;
    if (!s.length) return;
    if (g_insertedText) {
        [g_insertedText appendString:s];
    } else if (g_mainWindow) {
        // committed outside a key event: text without a key
        unsigned short buf[64];
        NSUInteger n = MIN((NSUInteger)64, s.length);
        [s getCharacters:buf range:NSMakeRange(0, n)];
        ltmac_ev_Key(g_textOwner ? g_textOwner : g_mainWindow, -1, 0, 0, 0, buf, (int)n, LTMAC_KEYTEXT_INPUT);
    }
}
- (void)doCommandBySelector:(SEL)selector { (void)selector; }   // keys without text: user32 maps them
- (void)setMarkedText:(id)string selectedRange:(NSRange)sel replacementRange:(NSRange)rep {
    NSString* s = plainString(string);
    g_markedText = s.length ? [s copy] : nil;
}
- (void)unmarkText { g_markedText = nil; }
- (NSRange)selectedRange { return NSMakeRange(g_markedText ? g_markedText.length : 0, 0); }
- (NSRange)markedRange { return g_markedText ? NSMakeRange(0, g_markedText.length) : NSMakeRange(NSNotFound, 0); }
- (BOOL)hasMarkedText { return g_markedText.length > 0; }
- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actual {
    return nil;
}
- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText { return @[]; }
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual {
    // candidate windows: near the bottom-left of the game window's content
    if (self.window) return [self.window convertRectToScreen:[self convertRect:NSMakeRect(8, 8, 1, 16) toView:nil]];
    return NSMakeRect(0, 0, 1, 16);
}
- (NSUInteger)characterIndexForPoint:(NSPoint)point { return NSNotFound; }
@end

static NSMutableArray* g_delegates;   // keeps window delegates alive (NSWindow.delegate is weak)
static LTMacMetalView* g_offscreenTextView = nil;   // text input client without a window

static void ensureApp() {
    static bool done = false;
    if (done) return;
    done = true;
    // no accent popup when a key is held: a held key repeats, like Windows (registration domain
    // only, nothing is written to the user's defaults)
    [[NSUserDefaults standardUserDefaults] registerDefaults:@{@"ApplePressAndHoldEnabled" : @NO}];
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [NSApp finishLaunching];
    g_delegates = [NSMutableArray array];
    refreshKeyboardLayout();
    // the keyboard layout cache follows input source changes
    [[NSDistributedNotificationCenter defaultCenter]
        addObserverForName:(__bridge NSString*)kTISNotifySelectedKeyboardInputSourceChanged
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* n) { refreshKeyboardLayout(); }];
    [[NSNotificationCenter defaultCenter] addObserverForName:NSTextInputContextKeyboardSelectionDidChangeNotification
                                                      object:nil
                                                       queue:[NSOperationQueue mainQueue]
                                                  usingBlock:^(NSNotification* n) { refreshKeyboardLayout(); }];
    setupRawMouse();
}

void ltmac_EnsureApplication(void) {
    @autoreleasepool { ensureApp(); }
}

static CGFloat primaryScreenHeight() {
    if (!isMain()) return g_primaryHeight.load();
    appKitUse();
    NSArray<NSScreen*>* screens = [NSScreen screens];
    CGFloat h = screens.count ? screens[0].frame.size.height : 0.0;
    g_primaryHeight.store(h);
    return h;
}

// Cocoa global rect (bottom-left origin) -> top-left origin
static NSRect toTopLeft(NSRect r) {
    r.origin.y = primaryScreenHeight() - (r.origin.y + r.size.height);
    return r;
}

// ---- presentation: where the back buffer is shown (Retina, fullscreen, aspect) ------------------------
// The back buffer (width x height pixels: the engine's render mode) is the layer's drawable at
// exactly that size; the game view showing it is placed in the window's (black) content view:
//  - windowed: width x height points when that fits the screen's visible frame - one back buffer
//    pixel per point, so the game covers the same share of the desktop as Engine.exe's window at
//    the same resolution on Windows (on a Retina screen a pixel is 2x2 physical pixels, the size
//    Windows' DPI scaling gives the DPI-unaware Engine.exe; not smaller); else width/scale x
//    height/scale points - one back buffer pixel per physical pixel (the Retina pixel modes, e.g.
//    2560x1600 -> 1280x800 points) when that fits and is not much smaller than the largest fit;
//    else the largest size that fits (aspect kept; e.g. 1728x1080 or 1920x1200 on a 1728x1117
//    point desktop, where one pixel per physical pixel would halve the window).
//  - fullscreen: a borderless black window over the whole screen; the back buffer is fitted into
//    it with its aspect ratio kept (letterbox / pillarbox, like a monitor scaling a D3D9 fullscreen
//    mode with "keep aspect ratio") - into the area below the camera housing (safeAreaInsets) unless
//    the mode has the full screen's own aspect (the modes that include the notch rows, 3456x2234 /
//    1728x1117, then cover the whole panel 1:1). The desktop mode is never changed: every mode of a
//    Retina panel is scaled by the compositor anyway, so the picture is the one a mode switch gives.
// The layer is magnified with nearest filtering when a back buffer pixel covers a whole number of
// physical pixels (sharp UI text, as the panel would show the mode), linear otherwise.
static CGFloat backingScale(LTMacWindow* w) {
    NSScreen* s = (w && w->window && w->window.screen) ? w->window.screen : [NSScreen mainScreen];
    CGFloat k = s ? s.backingScaleFactor : 1.0;
    return k > 0 ? k : 1.0;
}

static NSScreen* windowScreen(LTMacWindow* w) {
    NSScreen* s = w->window.screen ?: [NSScreen mainScreen];
    return s ?: [NSScreen screens].firstObject;
}

// windowed content size in points (see above)
static NSSize windowedContentSize(LTMacWindow* w) {
    const double W = w->width, H = w->height;
    NSScreen* screen = windowScreen(w);
    if (!screen) return NSMakeSize(W, H);
    const CGFloat k = backingScale(w);
    const NSSize vis = [NSWindow contentRectForFrameRect:screen.visibleFrame styleMask:kWindowedStyle].size;
    if (W <= vis.width && H <= vis.height) return NSMakeSize(W, H);
    const double f = MIN(vis.width / W, vis.height / H);   // the largest fit (points per pixel)
    if (W / k <= vis.width && H / k <= vis.height && 1.0 / k >= 0.7 * f) return NSMakeSize(W / k, H / k);
    return NSMakeSize(floor(W * f * k) / k, floor(H * f * k) / k);
}

// fullscreen: the game view's rect in the screen-sized window (bottom-left origin, points)
static NSRect fullscreenViewRect(LTMacWindow* w, NSScreen* screen) {
    const double W = w->width, H = w->height;
    const NSSize full = screen.frame.size;
    NSRect area = NSMakeRect(0, 0, full.width, full.height);
    if (@available(macOS 12.0, *)) {
        const NSEdgeInsets in = screen.safeAreaInsets;
        const double aspect = W / H, fullAspect = full.width / full.height;
        if (fabs(aspect / fullAspect - 1.0) > 0.005)
            area = NSMakeRect(in.left, in.bottom, full.width - in.left - in.right, full.height - in.top - in.bottom);
    }
    const CGFloat k = screen.backingScaleFactor > 0 ? screen.backingScaleFactor : 1.0;
    const double f = MIN(area.size.width / W, area.size.height / H);
    // whole physical pixels: size and origin
    const double cw = round(W * f * k) / k, ch = round(H * f * k) / k;
    const double x = area.origin.x + floor((area.size.width - cw) / 2 * k) / k;
    const double y = area.origin.y + floor((area.size.height - ch) / 2 * k) / k;
    return NSMakeRect(x, y, cw, ch);
}

// magnification filter and drawable size for the game view's current size
static void updateLayerScaling(LTMacWindow* w) {
    if (!w || !w->layer || !w->view) return;
    const CGFloat k = backingScale(w);
    w->layer.contentsScale = k;
    if (w->width > 0 && w->height > 0) {
        w->layer.drawableSize = CGSizeMake(w->width, w->height);
        const double fx = w->view.frame.size.width * k / w->width, fy = w->view.frame.size.height * k / w->height;
        const bool whole = fabs(fx - fy) < 1e-6 && fx >= 1.0 - 1e-6 && fabs(fx - round(fx)) < 1e-6;
        w->layer.magnificationFilter = whole ? kCAFilterNearest : kCAFilterLinear;
        w->layer.minificationFilter = kCAFilterLinear;
    }
}

// the game view's rect on the screen (bottom-left origin)
static NSRect viewScreenRect(LTMacWindow* w) {
    return [w->window convertRectToScreen:[w->view convertRect:w->view.bounds toView:nil]];
}

static void updateWindowCache(LTMacWindow* w) {
    if (!w || !isMain()) return;
    NSRect f, c;
    bool vis, mini;
    if (w->window) {
        appKitUse();
        f = toTopLeft(w->window.frame);
        c = toTopLeft(viewScreenRect(w));
        vis = w->window.visible;
        mini = w->window.miniaturized;
    } else {
        f = c = NSMakeRect(0, 0, w->width, w->height);
        vis = !w->closed;
        mini = false;
    }
    std::lock_guard<std::mutex> g(g_winLock);
    w->frameCache = f;
    w->contentCache = c;
    w->visibleCache = vis;
    w->miniCache = mini;
    w->fullscreenCache = w->fullscreen;
    w->widthCache = w->width;
    w->heightCache = w->height;
}

static void runOnMain(void (^block)(void)) {
    if (isMain()) block();
    else {
        noteOffMain();
        dispatch_async(dispatch_get_main_queue(), block);
    }
}

void* ltmac_CreateMainWindow(const char* title, int width, int height, int visible) {
    @autoreleasepool {
        LTMacWindow* w = new LTMacWindow;
        w->width = width > 0 ? width : 1280;
        w->height = height > 0 ? height : 800;
        w->visible = visible == 1;
        {
            std::lock_guard<std::mutex> g(g_winLock);
            g_liveWindows.insert(w);
        }
        if (!g_mainWindow) {
            g_mainWindow = w;
            g_offscreenMain = visible == 0;
        }
        if (!visible) {
            updateWindowCache(w);
            return w;
        }

        ensureApp();
        NSRect rc = NSMakeRect(0, 0, w->width, w->height);
        w->window = [[LTMacGameWindow alloc] initWithContentRect:rc
                                                styleMask:kWindowedStyle
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
        w->window.releasedWhenClosed = NO;
        w->window.title = [NSString stringWithUTF8String:title ? title : "Combat Arms"];
        w->window.acceptsMouseMovedEvents = YES;
        applyWindowChrome(w->window);
        LTMacWindowDelegate* del = [LTMacWindowDelegate new];
        del.owner = w;
        [g_delegates addObject:del];
        w->window.delegate = del;

        // black content view (letterbox bars in fullscreen) holding the game view
        w->window.backgroundColor = NSColor.blackColor;
        NSView* container = [[NSView alloc] initWithFrame:rc];
        container.wantsLayer = YES;
        container.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
        w->container = container;
        LTMacMetalView* view = [[LTMacMetalView alloc] initWithFrame:rc];
        view.wantsLayer = YES;
        view.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
        w->view = view;
        w->layer = (CAMetalLayer*)view.layer;
        w->layer.device = MTLCreateSystemDefaultDevice();
        w->layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        [container addSubview:view];
        w->window.contentView = container;
        // the windowed size of the mode (presentation, above)
        const NSSize cs = windowedContentSize(w);
        [w->window setContentSize:cs];
        view.frame = container.bounds;
        updateLayerScaling(w);
        [w->window center];
        [w->window makeFirstResponder:view];
        if (visible == 1) {
            [w->window makeKeyAndOrderFront:nil];
            [NSApp activateIgnoringOtherApps:YES];
        }
        updateWindowCache(w);
        ltmac_PumpEvents();
        return w;
    }
}

// (main thread, like every AppKit call here)
void ltmac_DestroyMainWindow(void* hwnd) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    {
        // from now on other threads and queued blocks see the window as gone
        std::lock_guard<std::mutex> g(g_winLock);
        if (!isLiveLocked(w)) return;
        g_liveWindows.erase(w);
    }
    @autoreleasepool {
        if (g_mouseLocked) ltmac_SetMouseLocked(0);
        if (w->window) {
            if ([w->window.delegate isKindOfClass:[LTMacWindowDelegate class]])
                ((LTMacWindowDelegate*)w->window.delegate).owner = nullptr;
            w->window.delegate = nil;
            [w->window orderOut:nil];
            [w->window close];
        }
        w->layer = nil;
        w->view = nil;
        w->container = nil;
        w->window = nil;
    }
    if (g_textOwner == w) g_textOwner = nullptr;
    if (g_mainWindow == w) g_mainWindow = nullptr;
    delete w;
}

static void applyWindowed(LTMacWindow* w) {
    const bool fromFullscreen = w->fullscreen;
    w->window.styleMask = kWindowedStyle;
    w->window.level = NSNormalWindowLevel;
    applyWindowChrome(w->window);   // (the title bar buttons are recreated with the style)
    const NSSize cs = windowedContentSize(w);
    const NSRect saved = w->windowedFrame;
    if (!NSIsEmptyRect(saved) &&
        NSEqualSizes([w->window contentRectForFrameRect:saved].size, cs)) [w->window setFrame:saved display:YES];
    else {
        // The engine's mode is in pixels of the back buffer; the content size in points follows the
        // presentation rules above (one back buffer pixel per point when it fits). The top-left
        // corner stays; the frame is kept on the screen.
        const NSRect old = w->window.frame;
        [w->window setContentSize:cs];
        NSRect fr = w->window.frame;
        fr.origin.y = NSMaxY(old) - fr.size.height;
        if (NSScreen* screen = windowScreen(w)) fr = [w->window constrainFrameRect:fr toScreen:screen];
        [w->window setFrame:fr display:YES];
        if (fromFullscreen) [w->window center];   // (no windowed position of this size to go back to)
    }
    w->view.frame = w->container.bounds;
    updateLayerScaling(w);
    w->fullscreen = false;
    updateWindowCache(w);
}

static void applyFullscreen(LTMacWindow* w) {
    // A borderless black window covering the screen, the game view aspect-fitted in it
    // (presentation, above); the desktop mode is never changed.
    if (!w->fullscreen) w->windowedFrame = w->window.frame;
    NSScreen* screen = windowScreen(w);
    w->window.styleMask = NSWindowStyleMaskBorderless;
    w->window.level = NSMainMenuWindowLevel + 1;
    [w->window setFrame:screen.frame display:YES];
    w->view.frame = fullscreenViewRect(w, screen);
    updateLayerScaling(w);
    if (w->visible) [w->window makeKeyAndOrderFront:nil];   // (a never-shown test window stays hidden)
    w->fullscreen = true;
    updateWindowCache(w);
}

void ltmac_PrepareRenderWindow(void* hwnd, int width, int height, int windowed) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!w) {
        D3D9MSetPresentationLayer(nullptr);
        return;
    }
    @autoreleasepool {
        bool sizeChanged = w->width != width || w->height != height;
        w->width = width;
        w->height = height;
        if (w->window) {
            if (sizeChanged) w->windowedFrame = NSZeroRect;
            if (windowed) applyWindowed(w);
            else applyFullscreen(w);
            ltmac_PumpEvents();
        }
        updateWindowCache(w);
        D3D9MSetPresentationLayer((__bridge void*)w->layer);   // nil = offscreen
    }
}

void ltmac_ToggleFullscreen(void* hwnd) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!w || !w->window) return;
    @autoreleasepool {
        if (w->fullscreen) applyWindowed(w);
        else applyFullscreen(w);
    }
    ltmac_ev_Size(w, 0);
}

int ltmac_IsFullscreen(void* hwnd) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!isMain()) {
        noteOffMain();
        std::lock_guard<std::mutex> g(g_winLock);
        return isLiveLocked(w) && w->fullscreenCache;
    }
    return w && w->fullscreen;
}

int ltmac_GetWindowStyleInfo(void* hwnd, unsigned long* styleMask, int* zoomButtonEnabled,
                             unsigned long* collectionBehavior) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!w || !w->window || !isMain()) return 0;
    NSButton* zoom = [w->window standardWindowButton:NSWindowZoomButton];
    if (styleMask) *styleMask = (unsigned long)w->window.styleMask;
    if (zoomButtonEnabled) *zoomButtonEnabled = zoom && zoom.enabled ? 1 : 0;
    if (collectionBehavior) *collectionBehavior = (unsigned long)w->window.collectionBehavior;
    return 1;
}

int ltmac_ActivateWindowForTest(void* hwnd) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!w || !w->window || !isMain()) return 0;
    [w->window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    return 1;
}

int ltmac_CanWindowBecomeKey(void* hwnd) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    return w && w->window && isMain() && w->window.canBecomeKeyWindow;
}

int ltmac_GetPresentationInfo(void* hwnd, double* rect, double* drawable, double* backingScale_,
                               int* nearest) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!w || !w->window || !w->layer || !isMain()) return 0;
    @autoreleasepool {
        const NSRect r = toTopLeft(viewScreenRect(w));
        if (rect) {
            rect[0] = r.origin.x;
            rect[1] = r.origin.y;
            rect[2] = r.size.width;
            rect[3] = r.size.height;
        }
        if (drawable) {
            drawable[0] = w->layer.drawableSize.width;
            drawable[1] = w->layer.drawableSize.height;
        }
        if (backingScale_) *backingScale_ = w->layer.contentsScale;
        if (nearest) *nearest = [w->layer.magnificationFilter isEqualToString:kCAFilterNearest] ? 1 : 0;
    }
    return 1;
}

void ltmac_GetScreenAreas(double* frame, double* safe) {
    @autoreleasepool {
        NSScreen* s = [NSScreen mainScreen] ?: [NSScreen screens].firstObject;
        NSRect f = s ? toTopLeft(s.frame) : NSZeroRect, a = f;
        if (s) {
            if (@available(macOS 12.0, *)) {
                const NSEdgeInsets in = s.safeAreaInsets;
                a = NSMakeRect(f.origin.x + in.left, f.origin.y + in.top, f.size.width - in.left - in.right,
                               f.size.height - in.top - in.bottom);
            }
        }
        if (frame) { frame[0] = f.origin.x; frame[1] = f.origin.y; frame[2] = f.size.width; frame[3] = f.size.height; }
        if (safe) { safe[0] = a.origin.x; safe[1] = a.origin.y; safe[2] = a.size.width; safe[3] = a.size.height; }
    }
}

void* ltmac_GetMetalLayer(void* hwnd) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    return w ? (__bridge void*)w->layer : nullptr;
}

int ltmac_IsWindowVisible(void* hwnd) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!isMain()) {
        noteOffMain();
        std::lock_guard<std::mutex> g(g_winLock);
        return isLiveLocked(w) && w->visibleCache;   // (offscreen: "visible" until closed)
    }
    if (!w) return 0;
    if (!w->window) return !w->closed;   // offscreen: "visible" until closed
    appKitUse();
    return w->window.visible;
}

int ltmac_IsWindowMinimized(void* hwnd) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!isMain()) {
        noteOffMain();
        std::lock_guard<std::mutex> g(g_winLock);
        return isLiveLocked(w) && w->miniCache;
    }
    if (!w || !w->window) return 0;
    appKitUse();
    return w->window.miniaturized;
}

// The setters below may be called from any thread: the work is queued on the main queue, where
// the window is looked up again (it may have been destroyed in the meantime).
void ltmac_ShowWindowMode(void* hwnd, int mode) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!w) return;
    runOnMain(^{
        @autoreleasepool {
            if (!isLive(w) || !w->window) return;
            switch (mode) {
                case 0: [w->window orderOut:nil]; break;
                case 1: [w->window makeKeyAndOrderFront:nil]; break;
                case 2: [w->window miniaturize:nil]; break;
                case 3: [w->window deminiaturize:nil]; [w->window makeKeyAndOrderFront:nil]; break;
            }
            updateWindowCache(w);
        }
    });
}

void ltmac_SetWindowTitle(void* hwnd, const char* utf8) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!w || !utf8) return;
    NSString* s = [NSString stringWithUTF8String:utf8];
    if (!s) s = [[NSString alloc] initWithBytes:utf8 length:strlen(utf8) encoding:NSISOLatin1StringEncoding];
    if (!s) return;
    runOnMain(^{
        if (isLive(w) && w->window) w->window.title = s;
    });
}

void ltmac_GetWindowLogicalSize(void* hwnd, int* width, int* height) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    int wd = 0, ht = 0;
    if (!isMain()) {
        std::lock_guard<std::mutex> g(g_winLock);
        if (isLiveLocked(w)) {
            wd = w->widthCache;
            ht = w->heightCache;
        }
    } else if (w) {
        wd = w->width;
        ht = w->height;
    }
    if (width) *width = wd;
    if (height) *height = ht;
}

static void putRect(NSRect r, double* x, double* y, double* wd, double* ht) {
    if (x) *x = r.origin.x;
    if (y) *y = r.origin.y;
    if (wd) *wd = r.size.width;
    if (ht) *ht = r.size.height;
}

void ltmac_GetWindowFrame(void* hwnd, double* x, double* y, double* wd, double* ht) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    NSRect r = NSZeroRect;
    if (!isMain()) {
        noteOffMain();
        std::lock_guard<std::mutex> g(g_winLock);
        if (isLiveLocked(w)) r = w->frameCache;   // (offscreen: 0,0,width,height)
    } else if (w && w->window) {
        appKitUse();
        r = toTopLeft(w->window.frame);
    } else if (w) r = NSMakeRect(0, 0, w->width, w->height);
    putRect(r, x, y, wd, ht);
}

void ltmac_GetContentRect(void* hwnd, double* x, double* y, double* wd, double* ht) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    NSRect r = NSZeroRect;
    if (!isMain()) {
        noteOffMain();
        std::lock_guard<std::mutex> g(g_winLock);
        if (isLiveLocked(w)) r = w->contentCache;   // (offscreen: 0,0,width,height)
    } else if (w && w->window) {
        appKitUse();
        r = toTopLeft(viewScreenRect(w));   // the game view (fullscreen: the fitted rect)
    } else if (w) r = NSMakeRect(0, 0, w->width, w->height);
    putRect(r, x, y, wd, ht);
}

void ltmac_SetWindowFramePos(void* hwnd, double x, double y) {
    LTMacWindow* w = (LTMacWindow*)hwnd;
    if (!w) return;
    runOnMain(^{
        @autoreleasepool {
            if (!isLive(w) || !w->window || w->fullscreen) return;
            [w->window setFrameTopLeftPoint:NSMakePoint(x, primaryScreenHeight() - y)];
            updateWindowCache(w);
        }
    });
}

void ltmac_GetMainDisplaySize(int* width, int* height) {
    CGDirectDisplayID d = CGMainDisplayID();
    size_t w = CGDisplayPixelsWide(d), h = CGDisplayPixelsHigh(d);
    if (width) *width = (int)w;
    if (height) *height = (int)h;
}

void ltmac_GetMainScreenPoints(int* width, int* height) {
    CGRect b = CGDisplayBounds(CGMainDisplayID());
    if (width) *width = (int)b.size.width;
    if (height) *height = (int)b.size.height;
}

int ltmac_IsAppActive(void) {
    if (g_simActive >= 0) return g_simActive;
    // offscreen without an application: always "active"; an offscreen main window stays "active"
    // once synthetic events (-autotest) have created the application, which is in the background
    if (!NSApp || g_offscreenMain) return 1;
    if (!isMain()) {
        noteOffMain();
        return g_lastActive != 0;
    }
    appKitUse();
    return NSApp.isActive ? 1 : 0;
}

// ---- mouse cursor ----------------------------------------------------------------------------------
void ltmac_GetCachedMouseScreenPos(double* x, double* y) {
    if (x) *x = g_cacheMouseX.load(std::memory_order_relaxed);
    if (y) *y = g_cacheMouseY.load(std::memory_order_relaxed);
}

void ltmac_SetCachedMouseScreenPos(double x, double y) {
    g_cacheMouseX.store(x, std::memory_order_relaxed);
    g_cacheMouseY.store(y, std::memory_order_relaxed);
}

void ltmac_GetMouseScreenPos(double* x, double* y) {
    if (!isMain() || g_offscreenMain) {
        if (!isMain()) noteOffMain();
        ltmac_GetCachedMouseScreenPos(x, y);
        return;
    }
    appKitUse();
    NSPoint p = [NSEvent mouseLocation];
    double sx = p.x, sy = primaryScreenHeight() - p.y;
    if (!g_mouseLocked) ltmac_SetCachedMouseScreenPos(sx, sy);   // (locked: user32's virtual cursor)
    if (x) *x = sx;
    if (y) *y = sy;
}

void ltmac_WarpMouse(double x, double y) {
    if (!g_offscreenMain) {
        CGWarpMouseCursorPosition(CGPointMake(x, y));
        // a warp suppresses local mouse events for a while unless the association is re-applied
        CGAssociateMouseAndMouseCursorPosition(g_mouseLocked ? false : true);
    }
    ltmac_SetCachedMouseScreenPos(x, y);
}

void ltmac_SetMouseLocked(int locked) {
    if ((locked != 0) == g_mouseLocked) return;
    g_mouseLocked = locked != 0;
    if (!g_offscreenMain) CGAssociateMouseAndMouseCursorPosition(g_mouseLocked ? false : true);
}

// ---- raw mouse (GCMouse) -----------------------------------------------------------------------------
static std::mutex g_rawLock;
static double g_rawX = 0, g_rawY = 0;      // accumulated device counts, y down
static std::atomic<int> g_rawMice{0};
static std::atomic<int> g_rawOverride{-1};
static std::atomic<uint64_t> g_rawLastNs{0};   // time of the last raw motion (CLOCK_UPTIME_RAW)
static dispatch_queue_t g_rawQueue;
static const uint64_t kRawRecentNs = 100ull * 1000 * 1000;

static void rawAdd(double dx, double dy) {
    if (dx == 0.0 && dy == 0.0) return;
    std::lock_guard<std::mutex> g(g_rawLock);
    g_rawX += dx;
    g_rawY += dy;
    g_rawLastNs.store(clock_gettime_nsec_np(CLOCK_UPTIME_RAW), std::memory_order_relaxed);
}

static void attachMouse(GCMouse* m) {   // (macOS 11+; the deployment target is 13)
    m.handlerQueue = g_rawQueue;
    // GCMouseInput reports raw device counts, y up
    m.mouseInput.mouseMovedHandler = ^(GCMouseInput* input, float deltaX, float deltaY) {
        rawAdd(deltaX, -deltaY);
    };
}

static void countMice() { g_rawMice = (int)GCMouse.mice.count; }

static void setupRawMouse(void) {
    g_rawQueue = dispatch_queue_create("ltmac.rawmouse", DISPATCH_QUEUE_SERIAL);
    for (GCMouse* m in GCMouse.mice) attachMouse(m);
    countMice();
    NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
    [nc addObserverForName:GCMouseDidConnectNotification
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* n) {
                    if ([n.object isKindOfClass:[GCMouse class]]) attachMouse((GCMouse*)n.object);
                    countMice();
                }];
    [nc addObserverForName:GCMouseDidDisconnectNotification
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification* n) { countMice(); }];
}

int ltmac_RawMouseAvailable(void) {
    int o = g_rawOverride.load();
    return o >= 0 ? o : (g_rawMice.load() > 0 && !g_offscreenMain ? 1 : 0);
}

int ltmac_RawMouseRecent(void) {
    if (!ltmac_RawMouseAvailable()) return 0;
    const uint64_t last = g_rawLastNs.load(std::memory_order_relaxed);
    return last && clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - last < kRawRecentNs ? 1 : 0;
}

void ltmac_InjectRawMouse(double dx, double dy) { rawAdd(dx, dy); }
void ltmac_SetRawMouseOverride(int mode) { g_rawOverride = mode < 0 ? -1 : (mode ? 1 : 0); }

// every pump: the raw motion since the last one, and whether the raw source is moving (user32
// then drops or releases the NSEvent motion it held back for DirectInput)
static void drainRawMouse(LTMacWindow* w) {
    int ix, iy;
    {
        std::lock_guard<std::mutex> g(g_rawLock);
        ix = (int)g_rawX;
        iy = (int)g_rawY;
        g_rawX -= ix;
        g_rawY -= iy;
    }
    if (!w) return;
    const bool avail = ltmac_RawMouseAvailable() != 0;
    ltmac_ev_RawMouse(w, avail ? ix : 0, avail ? iy : 0, avail ? ltmac_RawMouseRecent() : 0);
}

// ---- keyboard layout ------------------------------------------------------------------------------------
static std::mutex g_layoutLock;
static CFDataRef g_layoutData = nullptr;       // 'uchr' of the current keyboard layout
static CFDataRef g_layoutOverride = nullptr;   // tests (ltmac_SetKeyboardLayoutOverride)
static UInt32 g_kbdType = 0;
static std::atomic<int> g_inputMethod{0};           // the current input source is an input method
static std::atomic<int> g_inputMethodOverride{-1};  // tests

static void refreshKeyboardLayout(void) {
    if (!isMain()) return;
    // a plain keyboard layout (TISTypeKeyboardLayout: its dead keys are translated by user32 like
    // TranslateMessage) or an input method (input mode / method: the text input system)
    int im = 0;
    if (TISInputSourceRef cur = TISCopyCurrentKeyboardInputSource()) {
        CFStringRef type = (CFStringRef)TISGetInputSourceProperty(cur, kTISPropertyInputSourceType);
        im = type && !CFEqual(type, kTISTypeKeyboardLayout) ? 1 : 0;
        CFRelease(cur);
    }
    g_inputMethod = im;
    CFDataRef data = nullptr;
    TISInputSourceRef src = TISCopyCurrentKeyboardLayoutInputSource();
    if (src) {
        data = (CFDataRef)TISGetInputSourceProperty(src, kTISPropertyUnicodeKeyLayoutData);
        if (data) CFRetain(data);
        CFRelease(src);
    }
    if (!data) {   // e.g. an input method without its own layout
        src = TISCopyCurrentASCIICapableKeyboardLayoutInputSource();
        if (src) {
            data = (CFDataRef)TISGetInputSourceProperty(src, kTISPropertyUnicodeKeyLayoutData);
            if (data) CFRetain(data);
            CFRelease(src);
        }
    }
    UInt32 kbd = LMGetKbdType();
    CFDataRef old;
    {
        std::lock_guard<std::mutex> g(g_layoutLock);
        old = g_layoutData;
        g_layoutData = data;
        g_kbdType = kbd;
    }
    if (old) CFRelease(old);
}

int ltmac_InputMethodActive(void) {
    const int o = g_inputMethodOverride.load();
    return o >= 0 ? o : g_inputMethod.load();
}

void ltmac_SetInputMethodOverride(int mode) { g_inputMethodOverride = mode < 0 ? -1 : (mode ? 1 : 0); }

int ltmac_SetKeyboardLayoutOverride(const char* inputSourceID) {
    CFDataRef data = nullptr;
    if (inputSourceID) {
        @autoreleasepool {
            NSDictionary* props = @{(__bridge NSString*)kTISPropertyInputSourceID : @(inputSourceID)};
            CFArrayRef list = TISCreateInputSourceList((__bridge CFDictionaryRef)props, true);
            if (list && CFArrayGetCount(list) > 0) {
                TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(list, 0);
                data = (CFDataRef)TISGetInputSourceProperty(s, kTISPropertyUnicodeKeyLayoutData);
                if (data) CFRetain(data);
            }
            if (list) CFRelease(list);
        }
        if (!data) return 0;
    }
    CFDataRef old;
    {
        std::lock_guard<std::mutex> g(g_layoutLock);
        old = g_layoutOverride;
        g_layoutOverride = data;
    }
    if (old) CFRelease(old);
    return 1;
}

int ltmac_KeyTranslate(int keyCode, unsigned modifiers, unsigned* deadKeyState, int noDeadKeys,
                       unsigned short* out, int max) {
    if (keyCode < 0 || keyCode > 0x7F || !out || max <= 0) return 0;
    bool needRefresh;
    {
        std::lock_guard<std::mutex> g(g_layoutLock);
        needRefresh = !g_layoutData && !g_layoutOverride;
    }
    if (needRefresh) refreshKeyboardLayout();   // (main thread only)
    std::lock_guard<std::mutex> g(g_layoutLock);
    CFDataRef data = g_layoutOverride ? g_layoutOverride : g_layoutData;
    if (!data) return -1;
    UInt32 dead = deadKeyState ? *deadKeyState : 0;
    UniCharCount len = 0;
    OSStatus st = UCKeyTranslate((const UCKeyboardLayout*)CFDataGetBytePtr(data), (UInt16)keyCode,
                                 kUCKeyActionDown, modifiers & 0xFF, g_kbdType ? g_kbdType : LMGetKbdType(),
                                 noDeadKeys ? kUCKeyTranslateNoDeadKeysMask : 0, &dead, (UniCharCount)max,
                                 &len, (UniChar*)out);
    if (st != noErr) return 0;
    if (deadKeyState) *deadKeyState = dead;
    return (int)len;
}

int ltmac_CapsLockState(void) {
    return (CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState) & kCGEventFlagMaskAlphaShift) ? 1 : 0;
}

// ---- text input ----------------------------------------------------------------------------------------
static LTMacMetalView* textViewFor(LTMacWindow* w) {
    if (w && w->view && [w->view isKindOfClass:[LTMacMetalView class]]) return (LTMacMetalView*)w->view;
    if (!NSApp) return nil;
    if (!g_offscreenTextView) g_offscreenTextView = [[LTMacMetalView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
    return g_offscreenTextView;
}

int ltmac_HasMarkedText(void) { return g_markedText.length > 0 ? 1 : 0; }

void ltmac_DiscardMarkedText(void) {
    if (!isMain()) return;
    @autoreleasepool {
        LTMacMetalView* v = textViewFor(g_mainWindow);
        if (v && g_markedText) [v.inputContext discardMarkedText];
        g_markedText = nil;
    }
}

// ---- clipboard -----------------------------------------------------------------------------------------
static NSPasteboard* g_privatePasteboard = nil;
static NSPasteboard* pasteboard() { return g_privatePasteboard ? g_privatePasteboard : [NSPasteboard generalPasteboard]; }

void ltmac_UsePrivatePasteboard(const char* name) {
    @autoreleasepool {
        if (g_privatePasteboard) [g_privatePasteboard releaseGlobally];
        g_privatePasteboard = name ? [NSPasteboard pasteboardWithName:@(name)] : nil;
    }
}

void ltmac_PasteboardClear(void) {
    @autoreleasepool { [pasteboard() clearContents]; }
}

int ltmac_PasteboardSetText(const unsigned short* utf16, int n) {
    if (!utf16 || n < 0) return 0;
    @autoreleasepool {
        NSString* s = [NSString stringWithCharacters:(const unichar*)utf16 length:(NSUInteger)n];
        NSPasteboard* pb = pasteboard();
        [pb clearContents];
        return [pb setString:s forType:NSPasteboardTypeString] ? 1 : 0;
    }
}

int ltmac_PasteboardGetText(unsigned short** utf16) {
    if (utf16) *utf16 = nullptr;
    @autoreleasepool {
        NSString* s = [pasteboard() stringForType:NSPasteboardTypeString];
        if (!s) return -1;
        NSUInteger n = s.length;
        unsigned short* buf = (unsigned short*)malloc((n + 1) * sizeof(unsigned short));
        if (!buf) return -1;
        [s getCharacters:(unichar*)buf range:NSMakeRange(0, n)];
        buf[n] = 0;
        if (utf16) *utf16 = buf;
        else free(buf);
        return (int)n;
    }
}

int ltmac_PasteboardHasText(void) {
    @autoreleasepool {
        return [pasteboard() availableTypeFromArray:@[ NSPasteboardTypeString ]] != nil ? 1 : 0;
    }
}

// ---- events ----------------------------------------------------------------------------------------
static LTMacWindow* windowFor(NSEvent* ev) {
    LTMacWindow* w = g_mainWindow;
    if (ev.window && w && ev.window != w->window) return nullptr;   // some other window (none here)
    return w;
}

// content point (top-left origin) of a mouse event
static NSPoint contentPoint(LTMacWindow* w, NSEvent* ev) {
    if (ev.window && w->window && ev.window == w->window) {
        NSPoint p = [w->view convertPoint:ev.locationInWindow fromView:nil];
        return NSMakePoint(p.x, w->view.bounds.size.height - p.y);
    }
    NSPoint s = ev.window ? [ev.window convertPointToScreen:ev.locationInWindow] : ev.locationInWindow;
    double cx, cy;
    ltmac_GetContentRect(w, &cx, &cy, nullptr, nullptr);
    return NSMakePoint(s.x - cx, (primaryScreenHeight() - s.y) - cy);
}

// screen point (top-left origin) of a mouse event
static NSPoint screenPoint(NSEvent* ev) {
    NSPoint s = ev.window ? [ev.window convertPointToScreen:ev.locationInWindow] : ev.locationInWindow;
    return NSMakePoint(s.x, primaryScreenHeight() - s.y);
}

static void sendKeyDown(NSEvent* ev, LTMacWindow* w) {
    const bool repeat = ev.ARepeat;
    const NSEventModifierFlags mods = ev.modifierFlags;
    const bool cmd = (mods & NSEventModifierFlagCommand) != 0;
    const bool ctrlOnly = (mods & NSEventModifierFlagControl) && !(mods & (NSEventModifierFlagOption | NSEventModifierFlagCommand));
    const bool marked = g_markedText.length > 0;
    // An input method, or a composition in progress, gets the key through the text input system;
    // with a keyboard layout user32 translates it like TranslateMessage (dead keys: WM_DEADCHAR,
    // the real VK, the accent + Return/Esc/... characters when the dead key does not combine).
    // Command shortcuts never reach the text input system, Ctrl combinations only while composing
    // (their text is discarded anyway, and no Cocoa key binding state - e.g. Ctrl+Q's quoted insert
    // - builds up).
    LTMacMetalView* tv = (!cmd && (marked || (ltmac_InputMethodActive() && !ctrlOnly))) ? textViewFor(w) : nil;
    NSTextInputContext* ctx = tv.inputContext;
    unsigned short buf[64];
    int n = 0;
    if (ctx) {
        // the text input system: input methods
        if ([NSTextInputContext currentInputContext] != ctx) [ctx activate];
        const bool wasMarked = g_markedText.length > 0;
        g_insertedText = [NSMutableString string];
        g_textOwner = w;
        [ctx handleEvent:ev];
        NSString* text = g_insertedText;
        g_insertedText = nil;
        const bool isMarked = g_markedText.length > 0;
        n = (int)MIN((NSUInteger)64, text.length);
        if (n) [text getCharacters:buf range:NSMakeRange(0, n)];
        ltmac_ev_Key(w, ev.keyCode, 0, repeat ? 1 : 0, (unsigned long)mods, buf, n,
                     LTMAC_KEYTEXT_INPUT | ((wasMarked || isMarked) ? LTMAC_KEYTEXT_COMPOSING : 0));
        return;
    }
    // a keyboard layout: user32 translates the key (the event's characters only serve as a fallback
    // when there is no layout data)
    NSString* chars = ev.characters;
    n = (int)MIN((NSUInteger)64, chars.length);
    if (n) [chars getCharacters:buf range:NSMakeRange(0, n)];
    ltmac_ev_Key(w, ev.keyCode, 0, repeat ? 1 : 0, (unsigned long)mods, buf, n, LTMAC_KEYTEXT_LAYOUT);
}

static bool handleKey(NSEvent* ev, LTMacWindow* w) {
    const NSEventModifierFlags mods = ev.modifierFlags;
    if (ev.type == NSEventTypeKeyDown) {
        // window-system shortcuts
        const bool cmd = (mods & NSEventModifierFlagCommand) != 0;
        const bool opt = (mods & NSEventModifierFlagOption) != 0;
        const unsigned short kc = ev.keyCode;
        if (cmd && kc == kVK_ANSI_Q) {
            g_quitRequested = true;
            ltmac_ev_Close(w);
            return true;
        }
        if (!ev.ARepeat && ((cmd && (kc == kVK_Return || kc == kVK_ANSI_F)) || (opt && kc == kVK_Return))) {
            ltmac_ToggleFullscreen(w);
            return true;
        }
        // Option+Tab (the Windows Alt+Tab habit; Windows never passes Alt+Tab to the game either):
        // hide the game so the previously active app comes to the front.
        if (opt && !cmd && kc == kVK_Tab && NSApp) {
            [NSApp hide:nil];
            return true;
        }
        if (cmd && kc == kVK_ANSI_M && w->window) {
            [w->window miniaturize:nil];
            return true;
        }
        sendKeyDown(ev, w);
    } else if (ev.type == NSEventTypeKeyUp) {
        ltmac_ev_Key(w, ev.keyCode, 1, 0, (unsigned long)mods, nullptr, 0, 0);
    } else {
        // modifier changes go to the input method too (some switch modes with them)
        LTMacMetalView* tv = textViewFor(w);
        if (tv && tv.inputContext && g_markedText) [tv.inputContext handleEvent:ev];
        ltmac_ev_Key(w, ev.keyCode, 2, 0, (unsigned long)mods, nullptr, 0, 0);
    }
    return true;
}

static void handleMouse(NSEvent* ev, LTMacWindow* w) {
    NSPoint p = contentPoint(w, ev);
    double cw = w->width, ch = w->height;
    if (w->window) ltmac_GetContentRect(w, nullptr, nullptr, &cw, &ch);
    const bool inside = p.x >= 0 && p.y >= 0 && p.x < cw && p.y < ch;
    const unsigned long mods = (unsigned long)ev.modifierFlags;
    if (!g_mouseLocked) {
        NSPoint s = screenPoint(ev);
        ltmac_SetCachedMouseScreenPos(s.x, s.y);
    }
    int button = 0;
    switch (ev.type) {
        case NSEventTypeLeftMouseDown: case NSEventTypeLeftMouseUp: case NSEventTypeLeftMouseDragged: button = 0; break;
        case NSEventTypeRightMouseDown: case NSEventTypeRightMouseUp: case NSEventTypeRightMouseDragged: button = 1; break;
        default: button = (int)ev.buttonNumber; break;   // 2 = middle, 3.. extra buttons
    }
    switch (ev.type) {
        case NSEventTypeLeftMouseDown: case NSEventTypeRightMouseDown: case NSEventTypeOtherMouseDown:
            if (inside || g_mouseLocked) {
                g_buttonsDown |= 1u << button;
                ltmac_ev_Mouse(w, 1, button, p.x, p.y, 0, 0, 0, (int)ev.clickCount, mods);
            }
            break;
        case NSEventTypeLeftMouseUp: case NSEventTypeRightMouseUp: case NSEventTypeOtherMouseUp:
            if (g_buttonsDown & (1u << button)) {
                g_buttonsDown &= ~(1u << button);
                ltmac_ev_Mouse(w, 2, button, p.x, p.y, 0, 0, 0, (int)ev.clickCount, mods);
            }
            break;
        case NSEventTypeMouseMoved: case NSEventTypeLeftMouseDragged: case NSEventTypeRightMouseDragged:
        case NSEventTypeOtherMouseDragged:
            if (inside || g_mouseLocked || g_buttonsDown)
                ltmac_ev_Mouse(w, 0, 0, p.x, p.y, ev.deltaX, ev.deltaY, 0, 0, mods);
            break;
        case NSEventTypeScrollWheel: {
            if (!(inside || g_mouseLocked)) break;
            // WHEEL_DELTA units in the device's direction (Windows: wheel forward = +120 per notch,
            // whatever the "natural scrolling" preference): a wheel reports lines (120 each), a
            // trackpad points (1 each; user32 sends whole notches only)
            double d = ev.scrollingDeltaY;
            if (ev.directionInvertedFromDevice) d = -d;
            const double units = ev.hasPreciseScrollingDeltas ? d : d * 120.0;
            if (units != 0.0) ltmac_ev_Mouse(w, 3, 0, p.x, p.y, 0, 0, units, 0, mods);
            break;
        }
        default: break;
    }
}

static void checkActivation(LTMacWindow* w) {
    int active = ltmac_IsAppActive();
    static const bool tracePresentation = getenv("D3D9M_PRESENT_TRACE") != nullptr;
    static unsigned lastPresentationState = ~0u;
    if (tracePresentation && w && w->window) {
        const bool shown = (w->window.occlusionState & NSWindowOcclusionStateVisible) != 0;
        const unsigned state = (active ? 1 : 0) | (w->window.isKeyWindow ? 2 : 0) |
            (w->window.canBecomeKeyWindow ? 4 : 0) | (w->window.isVisible ? 8 : 0) |
            (shown ? 16 : 0) | (w->fullscreen ? 32 : 0);
        if (state != lastPresentationState) {
            printf("windowprof: active=%d key=%d can-key=%d visible=%d onscreen=%d fullscreen=%d mode=%dx%d\n",
                   active, (int)w->window.isKeyWindow, (int)w->window.canBecomeKeyWindow,
                   (int)w->window.isVisible, (int)shown, (int)w->fullscreen, w->width, w->height);
            lastPresentationState = state;
        }
    }
    if (w && w->window && !w->window.isKeyWindow && g_simActive < 0) active = 0;
    if (active != g_lastActive) {
        g_lastActive = active;
        if (!active) {
            g_buttonsDown = 0;
            if (g_mouseLocked) ltmac_SetMouseLocked(0);
            ltmac_DiscardMarkedText();   // (WM_KILLFOCUS)
            // Cmd+Tab away from fullscreen: the borderless window sits above the menu bar level, so
            // it would stay in front of the app switched to. Drop it to the normal level and behind
            // the other apps (Windows minimizes a fullscreen game on Alt+Tab).
            if (w && w->window && w->fullscreen) {
                w->window.level = NSNormalWindowLevel;
                [w->window orderBack:nil];
            }
        } else if (NSApp) {
            refreshKeyboardLayout();
            if (w && w->window && w->fullscreen) {
                w->window.level = NSMainMenuWindowLevel + 1;
                if (w->visible) [w->window makeKeyAndOrderFront:nil];
            }
        }
        if (w) ltmac_ev_Activate(w, active);
    }
}

int ltmac_PumpEvents(void) {
    if (!NSApp) {
        checkActivation(g_mainWindow);
        return !g_quitRequested;
    }
    @autoreleasepool {
        for (;;) {
            NSEvent* ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                             untilDate:[NSDate distantPast]
                                                inMode:NSDefaultRunLoopMode
                                               dequeue:YES];
            if (!ev) break;
            LTMacWindow* w = windowFor(ev);
            switch (ev.type) {
                case NSEventTypeKeyDown: case NSEventTypeKeyUp: case NSEventTypeFlagsChanged:
                    if (w) {
                        handleKey(ev, w);
                        continue;   // not passed to AppKit
                    }
                    break;
                case NSEventTypeLeftMouseDown: case NSEventTypeLeftMouseUp: case NSEventTypeRightMouseDown:
                case NSEventTypeRightMouseUp: case NSEventTypeOtherMouseDown: case NSEventTypeOtherMouseUp:
                case NSEventTypeMouseMoved: case NSEventTypeLeftMouseDragged: case NSEventTypeRightMouseDragged:
                case NSEventTypeOtherMouseDragged: case NSEventTypeScrollWheel:
                    if (w) handleMouse(ev, w);
                    if (!ev.window) continue;   // synthetic / window-less: nothing for AppKit
                    break;
                default: break;
            }
            [NSApp sendEvent:ev];
        }
        [NSApp updateWindows];
        // state for other threads (B10)
        primaryScreenHeight();
        if (g_mainWindow) updateWindowCache(g_mainWindow);
        if (!g_mouseLocked && !g_offscreenMain) {
            NSPoint p = [NSEvent mouseLocation];
            ltmac_SetCachedMouseScreenPos(p.x, primaryScreenHeight() - p.y);
        }
    }
    drainRawMouse(g_mainWindow);
    checkActivation(g_mainWindow);
    return !g_quitRequested;
}

// ---- synthetic events (tests) ------------------------------------------------------------------------
static bool isModifierKey(int kc) {
    switch (kc) {
        case kVK_Shift: case kVK_RightShift: case kVK_Control: case kVK_RightControl: case kVK_Option:
        case kVK_RightOption: case kVK_Command: case kVK_RightCommand: case kVK_CapsLock: case kVK_Function:
            return true;
        default: return false;
    }
}

void ltmac_PostSyntheticKey(int keyCode, int down, const char* utf8Text, unsigned long modifiers) {
    @autoreleasepool {
        ensureApp();
        CGEventRef cg = CGEventCreateKeyboardEvent(nullptr, (CGKeyCode)keyCode, down ? true : false);
        if (!cg) return;
        if (isModifierKey(keyCode)) CGEventSetType(cg, kCGEventFlagsChanged);
        CGEventSetFlags(cg, (CGEventFlags)modifiers);
        if (utf8Text && *utf8Text) {
            NSString* s = [NSString stringWithUTF8String:utf8Text];
            UniChar buf[32];
            NSUInteger n = MIN((NSUInteger)32, s.length);
            [s getCharacters:buf range:NSMakeRange(0, n)];
            CGEventKeyboardSetUnicodeString(cg, n, buf);
        }
        NSEvent* ev = [NSEvent eventWithCGEvent:cg];
        CFRelease(cg);
        if (ev) [NSApp postEvent:ev atStart:NO];
    }
}

void ltmac_PostSyntheticMouse(int kind, int button, double contentX, double contentY, int dx, int dy, double wheel) {
    @autoreleasepool {
        ensureApp();
        double cx = 0, cy = 0;
        if (g_mainWindow) ltmac_GetContentRect(g_mainWindow, &cx, &cy, nullptr, nullptr);
        CGPoint pos = CGPointMake(cx + contentX, cy + contentY);   // CG global = top-left points
        CGEventRef cg = nullptr;
        if (kind == 3 || kind == 4) {
            cg = CGEventCreateScrollWheelEvent(nullptr, kind == 4 ? kCGScrollEventUnitPixel : kCGScrollEventUnitLine,
                                               1, (int32_t)wheel);
            if (cg) CGEventSetLocation(cg, pos);
        } else {
            CGEventType t;
            CGMouseButton b = button == 0 ? kCGMouseButtonLeft : button == 1 ? kCGMouseButtonRight : kCGMouseButtonCenter;
            if (kind == 1) t = button == 0 ? kCGEventLeftMouseDown : button == 1 ? kCGEventRightMouseDown : kCGEventOtherMouseDown;
            else if (kind == 2) t = button == 0 ? kCGEventLeftMouseUp : button == 1 ? kCGEventRightMouseUp : kCGEventOtherMouseUp;
            else t = kCGEventMouseMoved;
            cg = CGEventCreateMouseEvent(nullptr, t, pos, b);
            if (cg && kind == 0) {
                CGEventSetIntegerValueField(cg, kCGMouseEventDeltaX, dx);
                CGEventSetIntegerValueField(cg, kCGMouseEventDeltaY, dy);
            }
            if (cg && button >= 2) CGEventSetIntegerValueField(cg, kCGMouseEventButtonNumber, button);
        }
        if (!cg) return;
        NSEvent* ev = [NSEvent eventWithCGEvent:cg];
        CFRelease(cg);
        if (ev) [NSApp postEvent:ev atStart:NO];
    }
}

void ltmac_SimulateActivate(int active) {
    g_simActive = active < 0 ? -1 : (active ? 1 : 0);
}

// ---- image_mac.h ---------------------------------------------------------------------------------
int ltmac_WritePNG(const char* path, const void* bgra, int width, int height, int pitch, int keepAlpha) {
    @autoreleasepool {
        if (!path || !bgra || width <= 0 || height <= 0) return 0;
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGBitmapInfo info = kCGBitmapByteOrder32Little |
                            (keepAlpha ? kCGImageAlphaFirst : kCGImageAlphaNoneSkipFirst);
        CGDataProviderRef dp = CGDataProviderCreateWithData(nullptr, bgra, (size_t)pitch * height, nullptr);
        CGImageRef img = CGImageCreate(width, height, 8, 32, pitch, cs, info, dp, nullptr, false,
                                       kCGRenderingIntentDefault);
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        CGImageDestinationRef dst =
            CGImageDestinationCreateWithURL((__bridge CFURLRef)url, kUTTypePNG, 1, nullptr);
        bool ok = false;
        if (dst && img) {
            CGImageDestinationAddImage(dst, img, nullptr);
            ok = CGImageDestinationFinalize(dst);
        }
        if (dst) CFRelease(dst);
        if (img) CGImageRelease(img);
        CGDataProviderRelease(dp);
        CGColorSpaceRelease(cs);
        return ok ? 1 : 0;
    }
}

int ltmac_ReadImageBGRA(const char* path, unsigned char** bgra, int* width, int* height) {
    @autoreleasepool {
        if (!path || !bgra || !width || !height) return 0;
        *bgra = nullptr;
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
        CGImageRef img = src ? CGImageSourceCreateImageAtIndex(src, 0, nullptr) : nullptr;
        if (src) CFRelease(src);
        if (!img) return 0;
        const size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
        unsigned char* buf = w && h ? (unsigned char*)calloc(w * h, 4) : nullptr;
        // the same sRGB space and BGRA layout as ltmac_WritePNG: no color conversion on the way back
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef ctx = buf ? CGBitmapContextCreate(buf, w, h, 8, w * 4, cs,
                                                       kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst)
                               : nullptr;
        CGColorSpaceRelease(cs);
        if (ctx) {
            CGContextSetBlendMode(ctx, kCGBlendModeCopy);
            CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), img);
            CGContextRelease(ctx);
        }
        CGImageRelease(img);
        if (!ctx) {
            free(buf);
            return 0;
        }
        *bgra = buf;
        *width = (int)w;
        *height = (int)h;
        return 1;
    }
}

// ---- cursor (cursor_mac.h / user32 ShowCursor) ---------------------------------------------------
static std::atomic<int> g_cursorCounter{0};   // Win32 ShowCursor display counter (>= 0: visible)
static bool g_cursorHidden = false;           // (main thread)

extern "C" {
void* ltmac_LoadCursorImage(const char* name);
void* ltmac_SetCursor(void* cursor);
}

static void applyCursorVisibility() {
    const bool hide = g_cursorCounter.load() < 0;
    if (NSApp && hide != g_cursorHidden && !g_offscreenMain) {
        if (hide) [NSCursor hide];
        else [NSCursor unhide];
        g_cursorHidden = hide;
    }
}

int ltmac_ShowCursor(int show) {
    int c = (g_cursorCounter += show ? 1 : -1);
    runOnMain(^{ applyCursorVisibility(); });
    return c;
}

int ltmac_GetCursorCounter(void) { return g_cursorCounter.load(); }

// Windows .cur / .ico (first image) -> top-down RGBA, straight alpha
int ltmac_DecodeCursorFile(const void* data, int size, unsigned char* rgba, int maxPixels, int* w, int* h,
                           int* hotX, int* hotY) {
    const unsigned char* d = (const unsigned char*)data;
    auto u16 = [&](int o) { return (unsigned)(d[o] | (d[o + 1] << 8)); };
    auto u32 = [&](int o) { return (unsigned)(d[o] | (d[o + 1] << 8) | (d[o + 2] << 16) | ((unsigned)d[o + 3] << 24)); };
    if (!d || size < 22 || u16(0) != 0 || (u16(2) != 1 && u16(2) != 2) || u16(4) < 1) return 0;
    const bool isCursor = u16(2) == 2;
    const int hx = isCursor ? (int)u16(10) : 0, hy = isCursor ? (int)u16(12) : 0;
    const unsigned bytes = u32(14), off = u32(18);
    if (off + 40 > (unsigned)size || off + bytes > (unsigned)size) return 0;
    const unsigned char* bi = d + off;
    if (u32(off) < 40) return 0;   // BITMAPINFOHEADER (PNG images are not supported)
    const int width = (int)u32(off + 4), height2 = (int)u32(off + 8);
    const int bpp = (int)u16(off + 14);
    const unsigned compression = u32(off + 16);
    unsigned clrUsed = u32(off + 32);
    const int height = height2 / 2;
    if (width <= 0 || height <= 0 || width > 256 || height > 256 || compression != 0) return 0;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) return 0;
    if (width * height > maxPixels || !rgba) return 0;
    const unsigned char* pal = bi + u32(off);
    if (bpp <= 8 && !clrUsed) clrUsed = 1u << bpp;
    const unsigned char* xorBits = pal + (bpp <= 8 ? clrUsed * 4 : 0);
    const int xorStride = ((width * bpp + 31) / 32) * 4;
    const unsigned char* andBits = xorBits + (size_t)xorStride * height;
    const int andStride = ((width + 31) / 32) * 4;
    if ((size_t)(andBits - d) + (size_t)andStride * height > (size_t)size) return 0;
    bool anyAlpha = false;
    if (bpp == 32)
        for (int y = 0; y < height && !anyAlpha; ++y)
            for (int x = 0; x < width; ++x)
                if (xorBits[y * xorStride + x * 4 + 3]) { anyAlpha = true; break; }
    for (int y = 0; y < height; ++y) {
        const int row = height - 1 - y;   // bottom-up
        const unsigned char* xr = xorBits + (size_t)row * xorStride;
        const unsigned char* ar = andBits + (size_t)row * andStride;
        for (int x = 0; x < width; ++x) {
            unsigned b, g, r, a;
            if (bpp == 24) { b = xr[x * 3]; g = xr[x * 3 + 1]; r = xr[x * 3 + 2]; a = 255; }
            else if (bpp == 32) { b = xr[x * 4]; g = xr[x * 4 + 1]; r = xr[x * 4 + 2]; a = anyAlpha ? xr[x * 4 + 3] : 255; }
            else {
                unsigned idx = bpp == 8 ? xr[x] : bpp == 4 ? (xr[x / 2] >> (x & 1 ? 0 : 4)) & 15 : (xr[x / 8] >> (7 - x % 8)) & 1;
                if (idx >= clrUsed) idx = 0;
                b = pal[idx * 4]; g = pal[idx * 4 + 1]; r = pal[idx * 4 + 2]; a = 255;
            }
            const bool andBit = (ar[x / 8] >> (7 - x % 8)) & 1;
            if (!anyAlpha && andBit) {
                // AND 1: transparent; with a non-black XOR value Windows inverts the screen, which a
                // Cocoa cursor cannot do: drawn opaque black (arrow.cur has no such pixel)
                if (r | g | b) { r = g = b = 0; a = 255; }
                else { r = g = b = 0; a = 0; }
            }
            unsigned char* o = rgba + ((size_t)y * width + x) * 4;
            o[0] = (unsigned char)r; o[1] = (unsigned char)g; o[2] = (unsigned char)b; o[3] = (unsigned char)a;
        }
    }
    if (w) *w = width;
    if (h) *h = height;
    if (hotX) *hotX = hx;
    if (hotY) *hotY = hy;
    return 1;
}

static NSBitmapImageRep* makeRep(const unsigned char* rgba, int w, int h, int scale) {
    NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                    pixelsWide:w * scale
                                                                    pixelsHigh:h * scale
                                                                 bitsPerSample:8
                                                               samplesPerPixel:4
                                                                      hasAlpha:YES
                                                                      isPlanar:NO
                                                                colorSpaceName:NSDeviceRGBColorSpace
                                                                  bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                                                                   bytesPerRow:w * scale * 4
                                                                  bitsPerPixel:32];
    unsigned char* dst = rep.bitmapData;
    for (int y = 0; y < h * scale; ++y)
        for (int x = 0; x < w * scale; ++x)
            memcpy(dst + ((size_t)y * w * scale + x) * 4, rgba + ((size_t)(y / scale) * w + x / scale) * 4, 4);
    rep.size = NSMakeSize(w, h);   // points: one cursor pixel per point (like the DPI-unaware game)
    return rep;
}

static NSCursor* g_caArrowCursor = nil;   // IDC_CA_ARROW (arrow.cur), created once

static NSCursor* caArrowCursor() {
    if (g_caArrowCursor) return g_caArrowCursor;
    std::vector<unsigned char> rgba(256 * 256 * 4);
    int w = 0, h = 0, hx = 0, hy = 0;
    if (!ltmac_DecodeCursorFile(kLTMacArrowCur, (int)sizeof(kLTMacArrowCur), rgba.data(), 256 * 256, &w, &h, &hx, &hy))
        return [NSCursor arrowCursor];
    NSImage* img = [[NSImage alloc] initWithSize:NSMakeSize(w, h)];
    [img addRepresentation:makeRep(rgba.data(), w, h, 1)];
    [img addRepresentation:makeRep(rgba.data(), w, h, 2)];   // Retina: hard pixel edges like the original
    g_caArrowCursor = [[NSCursor alloc] initWithImage:img hotSpot:NSMakePoint(hx, hy)];
    return g_caArrowCursor;
}

static char g_offscreenCursor;   // handle used without an NSApplication (offscreen runs)

void* ltmac_LoadCursorImage(const char* name) {
    if (!NSApp || !isMain()) return &g_offscreenCursor;
    // retained for the lifetime of the process (cursors are never freed by the engine on macOS)
    NSCursor* c = (uintptr_t)name == 154 /* IDC_CA_ARROW */ ? caArrowCursor() : [NSCursor arrowCursor];
    return c ? (__bridge_retained void*)c : (void*)&g_offscreenCursor;
}

void* ltmac_SetCursor(void* cursor) {
    static std::atomic<void*> current{nullptr};
    void* prev = current.exchange(cursor);
    if (cursor && cursor != &g_offscreenCursor && NSApp) {
        const bool changed = cursor != prev;
        runOnMain(^{
            g_currentCursor = (__bridge NSCursor*)cursor;
            [g_currentCursor set];
            LTMacWindow* w = g_mainWindow;
            if (changed && w && w->window && w->view) [w->window invalidateCursorRectsForView:w->view];
        });
    }
    return prev;
}

int ltmac_GetCursorImageRGBA(void* cursor, unsigned char* rgba, int maxPixels, int* w, int* h, double* hotX,
                             double* hotY) {
    if (!cursor || cursor == &g_offscreenCursor || !NSApp || !isMain()) return 0;
    @autoreleasepool {
        NSCursor* c = (__bridge NSCursor*)cursor;
        NSImage* img = c.image;
        NSBitmapImageRep* rep = nil;
        for (NSImageRep* r in img.representations)
            if ([r isKindOfClass:[NSBitmapImageRep class]] && r.pixelsWide == (NSInteger)img.size.width) {
                rep = (NSBitmapImageRep*)r;
                break;
            }
        if (!rep || rep.bitsPerPixel != 32 || rep.isPlanar) return 0;
        const int pw = (int)rep.pixelsWide, ph = (int)rep.pixelsHigh;
        if (pw * ph > maxPixels || !rgba) return 0;
        const bool premul = !(rep.bitmapFormat & NSBitmapFormatAlphaNonpremultiplied);
        for (int y = 0; y < ph; ++y) {
            const unsigned char* src = rep.bitmapData + (size_t)y * rep.bytesPerRow;
            for (int x = 0; x < pw; ++x) {
                unsigned char* o = rgba + ((size_t)y * pw + x) * 4;
                memcpy(o, src + x * 4, 4);
                if (premul && o[3] && o[3] < 255)
                    for (int k = 0; k < 3; ++k) o[k] = (unsigned char)MIN(255, o[k] * 255 / o[3]);
            }
        }
        if (w) *w = pw;
        if (h) *h = ph;
        if (hotX) *hotX = c.hotSpot.x;
        if (hotY) *hotY = c.hotSpot.y;
        return 1;
    }
}
