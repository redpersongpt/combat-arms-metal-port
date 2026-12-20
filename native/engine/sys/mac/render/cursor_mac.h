// sys/mac/render/cursor_mac.h - force-included into kernel/src/sys/win/lt_cursor_impl.cpp (ILTCursor)
// in the ENGINE_RENDERER=d3d build: its user32 cursor calls go to NSCursor (window_mac.mm).
//   ShowCursor   - Win32 display counter semantics ([NSCursor hide]/[NSCursor unhide] when it
//                  crosses zero)
//   LoadImage    - IMAGE_CURSOR only. MAKEINTRESOURCE(IDC_CA_ARROW) - the engine's cursor
//                  resource (Engine.rc: res\arrow.cur, 32x32, 24 bpp + AND mask, hot spot 0,0),
//                  which the game's CursorMgr loads with LoadCursorBitmapResource(NULL) - is the
//                  original arrow.cur (render/arrow_cur.h) as an NSCursor; any other name gives the
//                  system arrow.
//   SetCursor    - [NSCursor set]; the cursor stays in effect over the window content (cursor
//                  rect + cursorUpdate:, so AppKit does not put its own arrow back)
// (lt_cursor_impl.cpp's own CLTCursor::SetCursor member and ILTCursor::SetCursor are renamed
// consistently in this one translation unit; virtual dispatch is by slot, so callers elsewhere
// are unaffected.)
#ifndef LTMAC_CURSOR_MAC_H
#define LTMAC_CURSOR_MAC_H

#ifdef __cplusplus
extern "C" {
#endif
int   ltmac_ShowCursor(int show);
void *ltmac_LoadCursorImage(const char *name);
void *ltmac_SetCursor(void *cursor);
#ifdef __cplusplus
}
#endif

#ifndef IDC_CA_ARROW
#define IDC_CA_ARROW 154   // ENGINE/runtime/winbuild/Engine/resource.h (Engine.rc cursor resource)
#endif
#ifndef IMAGE_CURSOR
#define IMAGE_BITMAP 0
#define IMAGE_ICON   1
#define IMAGE_CURSOR 2
#define LR_DEFAULTCOLOR 0x0000
#define LR_LOADFROMFILE 0x0010
#endif

#ifdef __cplusplus
static inline int ltmac_ShowCursor_(BOOL b) { return ltmac_ShowCursor(b ? 1 : 0); }
static inline HANDLE ltmac_LoadImage_(HINSTANCE, const char *name, UINT, int, int, UINT)
{
	return (HANDLE)ltmac_LoadCursorImage(name);
}
static inline HCURSOR ltmac_SetCursor_(HCURSOR c) { return (HCURSOR)ltmac_SetCursor((void *)c); }
#define ShowCursor ltmac_ShowCursor_
#define LoadImage  ltmac_LoadImage_
#define SetCursor  ltmac_SetCursor_
#endif

#endif
