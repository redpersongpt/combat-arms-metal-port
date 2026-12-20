// sys/mac/window_mac.h - the Cocoa window layer of the ENGINE_RENDERER=d3d build (window_mac.mm),
// as a plain C interface (the Objective-C++ side never sees the engine headers and vice versa).
//
// The engine's HWND (dsi_GetMainWindow, RenderStructInit::m_hWnd, render_a's g_hWnd) is the
// opaque handle returned by ltmac_CreateMainWindow. A window can be offscreen (no NSWindow; the
// d3d9metal device then renders into its offscreen front buffer) for automated runs.
//
// Coordinates: "screen" positions are global points with a top-left origin (like Windows screen
// coordinates); "content" positions are points relative to the top-left of the window content.
// Win32 client coordinates (back buffer pixels) are derived from them by app/user32_mac.cpp.
//
// Threads: AppKit is only ever used on the main thread. The query functions below
// (ltmac_GetMouseScreenPos, ltmac_GetContentRect, ltmac_GetWindowFrame, ltmac_IsWindowVisible,
// ltmac_IsWindowMinimized, ltmac_GetWindowLogicalSize, ltmac_IsFullscreen, ltmac_IsAppActive)
// answer from state cached on the main thread when they are called from another thread (e.g. a
// network thread posting messages); the few setters that need AppKit (title, show mode, frame
// position, cursor visibility / image) are forwarded to the main queue asynchronously. A window
// destroyed in the meantime (ltmac_DestroyMainWindow, main thread) is detected: queries answer as
// for no window, queued setters do nothing.
#ifndef LTMAC_WINDOW_MAC_H
#define LTMAC_WINDOW_MAC_H

#ifdef __cplusplus
extern "C" {
#endif

// ---- windows -------------------------------------------------------------------------------------
// Creates the main window: a titled NSWindow with a CAMetalLayer-backed view (visible == 1) or
// an offscreen window object (visible == 0). Initializes NSApplication for visible windows.
// visible == 2 (tests): an NSWindow is created but never shown or activated.
void *ltmac_CreateMainWindow(const char *title, int width, int height, int visible);
void ltmac_DestroyMainWindow(void *hwnd);
// NSApplication without a visible window (offscreen runs that still want Cocoa events, e.g. tests).
void ltmac_EnsureApplication(void);
// Called by render_a's d3d_Init (patched common_init.cpp) before the device is created: sizes the
// window for the mode - windowed: width x height points when that fits the visible frame (one back
// buffer pixel per point), else one pixel per physical pixel or the largest fit; fullscreen: a
// borderless black screen-sized window with the game view aspect-fitted in it (letterbox, below the
// camera housing) - sets the layer's drawableSize to width x height (nearest magnification when a
// pixel covers whole physical pixels) and hands the CAMetalLayer to d3d9metal
// (D3D9MSetPresentationLayer; NULL for an offscreen window). width x height become the window's
// logical (back buffer / Win32 client) size; the content rect (and so the Win32 client mapping) is
// the game view's rect.
void ltmac_PrepareRenderWindow(void *hwnd, int width, int height, int windowed);
// Toggle between the windowed size and the fullscreen window (Cmd+Enter / Alt+Enter); the back
// buffer keeps its size, the layer scales it (aspect kept).
void ltmac_ToggleFullscreen(void *hwnd);
int ltmac_IsFullscreen(void *hwnd);
// Presentation of a real window (tests; main thread): the game view's rect on the screen (x, y,
// w, h in points, top-left origin), the layer's drawableSize (w, h), its contentsScale and whether
// it magnifies with nearest filtering (a back buffer pixel = a whole number of physical pixels).
// Returns 0 for an offscreen window.
// Focus eligibility remains true in borderless fullscreen (main thread, native window only).
int ltmac_CanWindowBecomeKey(void *hwnd);
// Explicit development-test activation; normal gameplay never calls this.
int ltmac_ActivateWindowForTest(void *hwnd);
int ltmac_GetPresentationInfo(void *hwnd, double *rect, double *drawable, double *backingScale, int *nearest);
// Main screen frame and its area below the camera housing (safeAreaInsets), points, top-left origin.
void ltmac_GetScreenAreas(double *frame, double *safe);
// CAMetalLayer* of the window (NULL when offscreen).
void *ltmac_GetMetalLayer(void *hwnd);
int ltmac_IsWindowVisible(void *hwnd);
int ltmac_IsWindowMinimized(void *hwnd);
// 0 hide, 1 show (+activate), 2 minimize, 3 restore
void ltmac_ShowWindowMode(void *hwnd, int mode);
void ltmac_SetWindowTitle(void *hwnd, const char *utf8);
// Logical size (back buffer pixels; see ltmac_PrepareRenderWindow).
void ltmac_GetWindowLogicalSize(void *hwnd, int *width, int *height);
// Window frame and content rectangle in screen points (top-left origin).
void ltmac_GetWindowFrame(void *hwnd, double *x, double *y, double *w, double *h);
void ltmac_GetContentRect(void *hwnd, double *x, double *y, double *w, double *h);
void ltmac_SetWindowFramePos(void *hwnd, double x, double y);
// Windowed-mode window style (R12, like the engine's WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|
// WS_MINIMIZEBOX window): titled, closable, miniaturizable; not resizable, no zoom button, no
// macOS full screen. ltmac_WindowedStyleMask = the NSWindowStyleMask used; ltmac_GetWindowStyleInfo
// reports a real window's state (returns 0 for an offscreen window).
unsigned long ltmac_WindowedStyleMask(void);
int ltmac_GetWindowStyleInfo(void *hwnd, unsigned long *styleMask, int *zoomButtonEnabled,
                             unsigned long *collectionBehavior);
// Processes pending Cocoa events (forwarding them to the ltmac_ev_* callbacks below); returns 0
// once the window was closed / the app asked to quit (ca_engine_window).
int ltmac_PumpEvents(void);
// Main display size in pixels (points * backing scale); 0 if there is no display.
void ltmac_GetMainDisplaySize(int *width, int *height);
// Main display size in points.
void ltmac_GetMainScreenPoints(int *width, int *height);
int ltmac_IsAppActive(void);
// Number of calls into this layer from other threads that had to be answered from the cache or
// deferred to the main queue (diagnostics / tests; AppKit itself was not touched by them).
unsigned long ltmac_OffMainThreadCalls(void);
// Number of times one of the AppKit branches of the thread-safe functions above (window frame,
// visibility, [NSEvent mouseLocation], NSScreen, NSApp.isActive) ran off the main thread: must
// stay 0 (tests; the Main Thread Checker does not flag mouseLocation / NSScreen).
unsigned long ltmac_AppKitOffMainCalls(void);

// ---- mouse cursor --------------------------------------------------------------------------------
// Current cursor position (main thread: live; other threads: the cached value).
void ltmac_GetMouseScreenPos(double *x, double *y);
// The cursor position as of the last main-thread update (mouse events, event pumps, warps, the
// virtual cursor of the relative mouse mode). Lock-free; never touches AppKit (B10: MSG.pt of
// messages posted from any thread).
void ltmac_GetCachedMouseScreenPos(double *x, double *y);
void ltmac_SetCachedMouseScreenPos(double x, double y);
void ltmac_WarpMouse(double x, double y);
// Locked: the cursor stops moving (CGAssociateMouseAndMouseCursorPosition(false)); motion keeps
// arriving as deltas.
void ltmac_SetMouseLocked(int locked);
int ltmac_ShowCursor(int show);   // Win32 counter semantics (cursor_mac.h, user32 ShowCursor)
int ltmac_GetCursorCounter(void);
// Cursor images (cursor_mac.h): ltmac_LoadCursorImage(MAKEINTRESOURCE(IDC_CA_ARROW)) is the
// engine's arrow.cur (render/arrow_cur.h), any other name the system arrow. The cursor set with
// ltmac_SetCursor stays in effect over the window's content (cursor rect / cursorUpdate).
// Tests: the image of a cursor handle as 32-bit RGBA (straight alpha) and its hot spot; returns 0
// if the handle has no image (offscreen) or does not fit.
int ltmac_GetCursorImageRGBA(void *cursor, unsigned char *rgba, int maxPixels, int *w, int *h,
                             double *hotX, double *hotY);
// Windows .cur file (first image; 24/32 bpp BI_RGB + AND mask, or 1/4/8 bpp paletted) ->
// RGBA (straight alpha), top-down. Returns 0 if the data is not a supported cursor.
int ltmac_DecodeCursorFile(const void *data, int size, unsigned char *rgba, int maxPixels, int *w,
                           int *h, int *hotX, int *hotY);

// ---- raw mouse (B26) -----------------------------------------------------------------------------
// Unaccelerated mouse motion (GameController GCMouse, device counts like DirectInput's mickeys)
// for the DirectInput mouse; NSEvent deltas (accelerated) drive WM_MOUSEMOVE and the virtual
// cursor. Available once a GCMouse is connected; without one DirectInput uses the NSEvent deltas.
// The choice is made per motion, not per process: while a GCMouse reports motion (within the last
// 100 ms) its counts are DirectInput's motion and the NSEvent deltas are dropped; NSEvent motion
// that no GCMouse accompanies (a trackpad or tablet next to an external mouse) still reaches
// DirectInput, held back briefly (user32_mac.cpp) so that a GCMouse report arriving just after its
// NSEvent is not counted twice. Raw motion is accumulated on GameController's queue and delivered
// on the main thread by ltmac_PumpEvents (ltmac_ev_RawMouse, every pump).
int ltmac_RawMouseAvailable(void);
// raw motion was reported within the last 100 ms (0 if no raw source is available)
int ltmac_RawMouseRecent(void);
// tests: inject motion as if a GCMouse had reported it (dy down-positive, like NSEvent) and
// override availability (-1 automatic, 0 never, 1 a raw source is present).
void ltmac_InjectRawMouse(double dx, double dy);
void ltmac_SetRawMouseOverride(int mode);

// ---- keyboard ------------------------------------------------------------------------------------
// UCKeyTranslate with the current keyboard layout (its 'uchr' data is cached on the main thread
// at startup, on activation and when the input source changes, so this works from any thread).
// modifiers = Carbon modifier key state >> 8 (shiftKey 0x02, alphaLock 0x04, optionKey 0x08,
// controlKey 0x10); deadKeyState in/out; noDeadKeys: kUCKeyTranslateNoDeadKeysMask. Returns the
// number of UTF-16 units written, -1 if there is no layout.
int ltmac_KeyTranslate(int keyCode, unsigned modifiers, unsigned *deadKeyState, int noDeadKeys,
                       unsigned short *out, int max);
// tests: translate with the layout of an installed input source (e.g.
// "com.apple.keylayout.Brazilian-ABNT2") instead of the current one - ToUnicode and the key events
// of the keyboard-layout path alike; NULL = current again.
// Returns 0 if there is no such layout.
int ltmac_SetKeyboardLayoutOverride(const char *inputSourceID);
// Real Caps Lock state (HID system state; any thread).
int ltmac_CapsLockState(void);
// Key downs (window_mac.mm sendKeyDown): with a plain keyboard layout selected they are translated
// like Windows' TranslateMessage (user32_mac.cpp: UCKeyTranslate with the 'uchr' above, dead keys
// -> WM_DEADCHAR and composed WM_CHAR, the real VK); with an input method (IME) selected, or while
// it composes, they go through the text input system (NSTextInputClient on the content view, or on
// a window-less view when offscreen): marked text = an IME composition, the key is VK_PROCESSKEY.
// ltmac_InputMethodActive: the current input source is an input method (cached on the main thread
// with the layout); tests: ltmac_SetInputMethodOverride(-1 automatic, 0 keyboard layout, 1 input
// method).
int ltmac_InputMethodActive(void);
void ltmac_SetInputMethodOverride(int mode);
int ltmac_HasMarkedText(void);
void ltmac_DiscardMarkedText(void);

// ---- clipboard (NSPasteboard) --------------------------------------------------------------------
void ltmac_PasteboardClear(void);
int ltmac_PasteboardSetText(const unsigned short *utf16, int n);   // 1 on success
int ltmac_PasteboardGetText(unsigned short **utf16);   // malloc'd (caller frees), length, -1 none
int ltmac_PasteboardHasText(void);
// tests: use a private named pasteboard instead of the general one (the user's clipboard is left
// alone); NULL releases it and goes back to the general pasteboard.
void ltmac_UsePrivatePasteboard(const char *name);

// ---- event callbacks (implemented by app/user32_mac.cpp) -------------------------------------------
// key: kind 0 key down, 1 key up, 2 modifier change (flagsChanged); modifiers =
// NSEventModifierFlags. chars/nChars (key downs) and textFlags:
//   LTMAC_KEYTEXT_LAYOUT    a keyboard layout: user32 translates the key itself (TranslateMessage on
//                           UCKeyTranslate, dead key state shared with ToUnicode); chars = the
//                           event's characters, used only if there is no layout data
//   LTMAC_KEYTEXT_INPUT     chars = the text the input method committed for this key
//                           (NSTextInputClient insertText:; may be empty: a command key)
//   LTMAC_KEYTEXT_COMPOSING (with INPUT) marked text existed before or after the key (an IME
//                           composition): the key is VK_PROCESSKEY
//   (none)                  chars = the event's characters (no text input system available)
#define LTMAC_KEYTEXT_INPUT     1
#define LTMAC_KEYTEXT_COMPOSING 2
#define LTMAC_KEYTEXT_LAYOUT    4
void ltmac_ev_Key(void *hwnd, int keyCode, int kind, int isRepeat, unsigned long modifiers,
                  const unsigned short *chars, int nChars, int textFlags);
// mouse: kind 0 move, 1 button down, 2 button up, 3 wheel. (x, y) = content points (top-left
// origin), (dx, dy) = motion (points, y down; accelerated), wheel = WHEEL_DELTA units, up =
// positive in device direction (120 per line of a wheel, 1 per point of a trackpad), button 0
// left, 1 right, 2 middle, 3.. others. The cached cursor position is already updated.
void ltmac_ev_Mouse(void *hwnd, int kind, int button, double x, double y, double dx, double dy,
                    double wheel, int clickCount, unsigned long modifiers);
// end of every event pump: raw (unaccelerated) motion for DirectInput, whole device counts, y down
// (0, 0 when there is none); rawRecent = ltmac_RawMouseRecent()
void ltmac_ev_RawMouse(void *hwnd, int dx, int dy, int rawRecent);
void ltmac_ev_Activate(void *hwnd, int active);
void ltmac_ev_Size(void *hwnd, int minimized);
void ltmac_ev_Close(void *hwnd);

// ---- synthetic events (tests): posted to the Cocoa event queue, delivered by ltmac_PumpEvents ----
void ltmac_PostSyntheticKey(int keyCode, int down, const char *utf8Text, unsigned long modifiers);
// kind 0 move, 1 down, 2 up, 3 wheel (lines), 4 trackpad-style wheel (pixels, precise deltas)
void ltmac_PostSyntheticMouse(int kind, int button, double contentX, double contentY, int dx, int dy, double wheel);
void ltmac_SimulateActivate(int active);   // -1 = follow NSApp.isActive again

#ifdef __cplusplus
}
#endif

#endif
