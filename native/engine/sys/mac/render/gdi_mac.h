// sys/mac/render/gdi_mac.h - the GDI text subset of the engine on CoreText (gdi_coretext.cpp).
//
// Included by render_mac.h, i.e. force-included into every engine TU of the ENGINE_RENDERER=d3d
// build. The engine's own text code - ui/src/cuivectorfont.cpp (CUIFont glyph pages for the game's
// ILTFontManager fonts) and kernel/src/sys/win/{system_font,text_mgr,dib_dc_mgr,font_res_mgr,
// string_texture_mgr}.cpp (ILTTextureString) - renders glyphs with GDI into a DIB section and
// copies the bits into a texture. Those files compile unchanged: the macros below route their GDI
// calls (declared as failing stubs in native/compat/win32_user.h) to a memory-DC implementation
// whose fonts are CoreText fonts and whose TextOut rasterises with CoreGraphics into the DIB bits.
//
// Supported: memory DCs (CreateCompatibleDC/DeleteDC/SelectObject/DeleteObject/GetStockObject),
// 16 (X1R5G5B5) / 24 / 32-bit DIB sections (top-down and bottom-up), fonts (CreateFont /
// CreateFontIndirect A/W: LOGFONT height, width, weight, italic, underline, strikeout, quality,
// charset, face name; private fonts via AddFontResource(Ex)), text colour, background colour +
// mode, TextOut A/W, GetTextExtentPoint32 A/W, GetTextMetrics A/W, GetGlyphOutline (GGO_METRICS),
// GetCharABCWidths, SetTextCharacterExtra, FillRect, Rectangle, GdiFlush, GetTextFace, and the
// TextOut bounding box of Begin/EndPath + PathToRegion + GetRgnBox.
// Metrics, sizes and advances follow GDI's TrueType rules (see gdi_coretext.cpp).
#ifndef LTMAC_GDI_MAC_H
#define LTMAC_GDI_MAC_H

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CLR_INVALID
#define CLR_INVALID 0xFFFFFFFF
#endif
#ifndef NULLREGION
#define ERROR_REGION 0
#define NULLREGION   1
#define SIMPLEREGION 2
#endif
#ifndef BLACK_BRUSH
#define WHITE_BRUSH  0
#define BLACK_BRUSH  4
#define NULL_BRUSH   5
#define SYSTEM_FONT  13
#define DEFAULT_GUI_FONT 17
#endif

HDC      ltmac_CreateCompatibleDC(HDC dc);
BOOL     ltmac_DeleteDC(HDC dc);
HGDIOBJ  ltmac_SelectObject(HDC dc, HGDIOBJ obj);
BOOL     ltmac_DeleteObject(HGDIOBJ obj);
HGDIOBJ  ltmac_GetStockObject(int i);
HBITMAP  ltmac_CreateDIBSection(HDC dc, const BITMAPINFO *bmi, UINT usage, void **bits, HANDLE section, DWORD offset);
HFONT    ltmac_CreateFontIndirectA(const LOGFONTA *lf);
HFONT    ltmac_CreateFontIndirectW(const LOGFONTW *lf);
HFONT    ltmac_CreateFontA(int h, int w, int esc, int orient, int weight, DWORD italic, DWORD underline, DWORD strike,
                           DWORD charset, DWORD outprec, DWORD clipprec, DWORD quality, DWORD pitch, const char *face);
HFONT    ltmac_CreateFontW(int h, int w, int esc, int orient, int weight, DWORD italic, DWORD underline, DWORD strike,
                           DWORD charset, DWORD outprec, DWORD clipprec, DWORD quality, DWORD pitch, const wchar_t *face);
int      ltmac_AddFontResourceA(const char *file);
int      ltmac_AddFontResourceExA(const char *file, DWORD fl, void *res);
BOOL     ltmac_RemoveFontResourceA(const char *file);
BOOL     ltmac_RemoveFontResourceExA(const char *file, DWORD fl, void *res);
COLORREF ltmac_SetTextColor(HDC dc, COLORREF c);
COLORREF ltmac_SetBkColor(HDC dc, COLORREF c);
int      ltmac_SetBkMode(HDC dc, int mode);
BOOL     ltmac_TextOutA(HDC dc, int x, int y, const char *s, int n);
BOOL     ltmac_TextOutW(HDC dc, int x, int y, const wchar_t *s, int n);
BOOL     ltmac_GetTextExtentPoint32A(HDC dc, const char *s, int n, SIZE *sz);
BOOL     ltmac_GetTextExtentPoint32W(HDC dc, const wchar_t *s, int n, SIZE *sz);
BOOL     ltmac_GetTextMetricsA(HDC dc, TEXTMETRICA *tm);
BOOL     ltmac_GetTextMetricsW(HDC dc, TEXTMETRICW *tm);
DWORD    ltmac_GetGlyphOutlineA(HDC dc, UINT ch, UINT fmt, GLYPHMETRICS *gm, DWORD size, void *buf, const MAT2 *mat);
DWORD    ltmac_GetGlyphOutlineW(HDC dc, UINT ch, UINT fmt, GLYPHMETRICS *gm, DWORD size, void *buf, const MAT2 *mat);
BOOL     ltmac_GetCharABCWidthsA(HDC dc, UINT first, UINT last, ABC *abc);
BOOL     ltmac_GetCharABCWidthsW(HDC dc, UINT first, UINT last, ABC *abc);
int      ltmac_FillRect(HDC dc, const RECT *rc, HBRUSH br);
BOOL     ltmac_Rectangle(HDC dc, int l, int t, int r, int b);
BOOL     ltmac_GdiFlush(void);
int      ltmac_GetTextFaceA(HDC dc, int n, char *name);
int      ltmac_SetMapMode(HDC dc, int mode);
BOOL     ltmac_SetRect(RECT *rc, int l, int t, int r, int b);
// paths: only "the bounding box of TextOut between BeginPath/EndPath" (DIB_DC_Mgr::GetTextPathDims)
BOOL     ltmac_BeginPath(HDC dc);
BOOL     ltmac_EndPath(HDC dc);
HRGN     ltmac_PathToRegion(HDC dc);
int      ltmac_GetRgnBox(HRGN rgn, RECT *rc);
int      ltmac_SetTextCharacterExtra(HDC dc, int extra);
int      ltmac_GetTextCharacterExtra(HDC dc);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
// FillRect is also a member name in the engine (ILTClient::FillRect, FormatMgr::FillRect): an
// overload instead of a macro.
static inline int FillRect(HDC dc, const RECT *rc, HBRUSH br) { return ltmac_FillRect(dc, rc, br); }
#endif

#define CreateCompatibleDC   ltmac_CreateCompatibleDC
#define DeleteDC             ltmac_DeleteDC
#define SelectObject         ltmac_SelectObject
#define DeleteObject         ltmac_DeleteObject
#define GetStockObject       ltmac_GetStockObject
#define CreateDIBSection     ltmac_CreateDIBSection
#define CreateFontIndirectA  ltmac_CreateFontIndirectA
#define CreateFontIndirectW  ltmac_CreateFontIndirectW
#define CreateFontA          ltmac_CreateFontA
#define CreateFontW          ltmac_CreateFontW
#define AddFontResourceA     ltmac_AddFontResourceA
#define AddFontResourceExA   ltmac_AddFontResourceExA
#define RemoveFontResourceA  ltmac_RemoveFontResourceA
#define RemoveFontResourceExA ltmac_RemoveFontResourceExA
#define SetTextColor         ltmac_SetTextColor
#define SetBkColor           ltmac_SetBkColor
#define SetBkMode            ltmac_SetBkMode
#define TextOutA             ltmac_TextOutA
#define TextOutW             ltmac_TextOutW
#define GetTextExtentPoint32A ltmac_GetTextExtentPoint32A
#define GetTextExtentPoint32W ltmac_GetTextExtentPoint32W
#define GetTextMetricsA      ltmac_GetTextMetricsA
#define GetTextMetricsW      ltmac_GetTextMetricsW
#define GetGlyphOutlineA     ltmac_GetGlyphOutlineA
#define GetGlyphOutlineW     ltmac_GetGlyphOutlineW
#define GetCharABCWidthsA    ltmac_GetCharABCWidthsA
#define GetCharABCWidthsW    ltmac_GetCharABCWidthsW
#define Rectangle            ltmac_Rectangle
#define GdiFlush             ltmac_GdiFlush
#define GetTextFaceA         ltmac_GetTextFaceA
#define SetMapMode           ltmac_SetMapMode
#define SetRect              ltmac_SetRect
#define BeginPath            ltmac_BeginPath
#define EndPath              ltmac_EndPath
#define PathToRegion         ltmac_PathToRegion
#define GetRgnBox            ltmac_GetRgnBox
#define SetTextCharacterExtra ltmac_SetTextCharacterExtra
#define GetTextCharacterExtra ltmac_GetTextCharacterExtra

#endif
