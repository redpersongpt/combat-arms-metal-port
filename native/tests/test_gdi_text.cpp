// tests/test_gdi_text.cpp - WP-TEXT (PLAN_1TO1.md 2.12, R5 R9 R8 R6 R7 R11): the engine's GDI text
// subset on CoreText (engine/sys/mac/render/gdi_coretext.cpp) against Windows GDI reference values.
//
//   usage: test_gdi_text <game root> [<wine reference>]
//          (reads <game root>/Game/FONTS.rez - nothing is written there - and
//           tests/reference/gdi_measure_wine-11.18.txt)
//
// The fonts are the ones the Windows client renders with: Tahoma / Tahoma Bold / Arial are the
// Microsoft 5.01 builds macOS ships in /System/Library/Fonts/Supplemental (the Windows 7+ versions,
// same tables), Akzidenz_hs (SysFonts of Attributes\FontList.txt) and Gulim come from FONTS.rez and
// are installed with AddFontResourceEx(FR_PRIVATE) like FontResMgr::Install does.
//
// Where the expected numbers come from (no Windows machine is available; nothing below is read
// back from this implementation):
//  [plan]  PLAN_1TO1.md 2.12 acceptance table (WP-REF golden values, GDI/Wine).
//  [hdmx]  String widths at ppems that have an 'hdmx' record: the sum of the device advance widths
//          the font's hdmx table stores for the glyphs. hdmx is produced by Microsoft's hinting
//          rasterizer and is what GDI's GetTextExtentPoint32/TextOut advance by at those ppems
//          (OpenType spec, 'hdmx'). Computed offline from the font files with a table dump (cmap
//          format 4 + hdmx record of the ppem), e.g. Tahoma Bold ppem 13 (lfHeight 16):
//          L 7 + O 9 + G 8 + I 5 + N 8 = 37 (the [plan] value; the ppem-14 record would give 47);
//          Tahoma Bold ppem 12 (lfHeight 14) "Create Room": 8+5+7+7+6+7+4+9+8+8+11 = 80;
//          Arial ppem 16 (lfHeight 18) "AVATAR": 11+11+11+9+11+11 = 64.
//  [gdi]   GDI's documented TrueType rules (LOGFONT, TEXTMETRIC, OpenType OS/2 / VDMX / gasp):
//          lfHeight > 0 is the cell height: VDMX record (bCharSet != 0) with the largest
//          yMax - yMin <= height, else ppem = MulDiv(unitsPerEm, height, usWinAscent + usWinDescent);
//          lfHeight < 0 is the em height (ppem = -lfHeight); tmAscent / tmDescent = VDMX yMax / -yMin
//          or round(usWinAscent|usWinDescent * ppem / upem); tmHeight = tmAscent + tmDescent;
//          tmInternalLeading = tmHeight - ppem; tmAveCharWidth = round(xAvgCharWidth * ppem / upem);
//          lfWidth != 0 scales x so that tmAveCharWidth == lfWidth; ANTIALIASED_QUALITY renders grey
//          only where the gasp range of the ppem has GASP_DOGRAY. The same rules are what Wine's GDI
//          (dlls/win32u/freetype.c: load_VDMX, calc_ppem_for_height, get_text_metrics,
//          scale_font_metrics) implements and checks against Windows in gdi32/tests/font.c.
//          Values worked out by hand from the font tables, e.g. Akzidenz_hs_Bold (upem 1000,
//          win 927/250, xAvg 934) lfHeight 13: ppem = MulDiv(1000, 13, 1177) = 11, ascent
//          round(10.197) = 10, descent round(2.75) = 3, tmHeight 13, ave round(10.27) = 10.
//  [sbit]  Embedded bitmaps (testEmbeddedBitmaps): the 1 bpp glyph bitmaps, metrics and advances of
//          GULIM.TTC's EBLC / EBDT strikes, decoded offline with a separate table dump (Python:
//          cmap format 4 -> glyph, EBLC index subtable formats 2 / 3 -> EBDT image formats 2, 5 and
//          8 (composite)), e.g. ppem 12 'A' 7 x 10 at (1, 10), advance 8; "Waiting for players...
//          AVATAR" = 168 (rounded linear advances: 167). GDI draws and measures a glyph from its
//          embedded bitmap when the font has a strike for the ppem (that this holds with font
//          smoothing too is known Windows behaviour - MS Gothic / Gulim keep their bitmaps under
//          ClearType - not a measurement here).
//  [win]   Well known values Windows reports for its own UI fonts: Tahoma 8 pt (lfHeight -11):
//          tmHeight 13, tmAscent 11, tmDescent 2, tmAveCharWidth 5; Arial 10 pt (-13): tmHeight 16,
//          tmAscent 13, tmDescent 3, tmInternalLeading 3, tmExternalLeading 0, tmAveCharWidth 6.
//  [wine]  Cross-check: tests/gdi_measure.cs (the same requests through gdi32) under Wine 11.18;
//          its raw output, with how it was made, is tests/reference/gdi_measure_wine-11.18.txt and
//          testWineReference() reads it: every request there has the same tmHeight / tmAscent /
//          tmDescent / tmAveCharWidth / tmWeight / face here (29 requests, among them every row of
//          testMetrics() and the Gulim sizes). Wine's widths are NOT Windows': its FreeType backend ignores hdmx
//          (Tahoma Bold 16 "LOGIN" 43, "Cabin Fever" 79, "Fireteam" 59; Tahoma Bold 14 "Create
//          Room" 77, "Waiting for players..." 129; Arial 18 "AVATAR" 66 - the linearly scaled
//          advances, not the [plan]/[hdmx] 37 75 56 80 128 64) and autohints fonts without
//          instructions, rounding the advances up (Akzidenz_hs_Bold 14 "Enter your account and
//          password to log in to Combat Arms" 368, with lfWidth 13 466; GDI's rule: 340 / 403).
//          That is why the Wine screenshots (docs/screenshots/*.jpg) show wider UI text than the
//          native client. The file also has Wine's GGO_METRICS / GGO_BITMAP black boxes; its
//          hinted monochrome GGO_BITMAP boxes (Tahoma 14: 508, Tahoma Bold 16: 632 summed over
//          chars 33-126) are close to this implementation's bi-level boxes (509, 652). For Gulim
//          FreeType draws from the embedded bitmaps: its GGO_BITMAP boxes, origins and advances
//          (102 glyphs at -12, upright and simulated bold) are exactly this implementation's
//          (testWineSbits) - an independent decoder of the same EBLC / EBDT data. Its
//          GetTextExtentPoint uses the outline advances instead (167 where the bitmaps give 168).
//          Stock fonts: Wine's raster 'System' has the SYSTEM_FONT values of testStockFonts.
//
// Not covered (documented in gdi_coretext.cpp): TrueType hinting - glyph shapes are unhinted, so
// pixel-exact glyph bitmaps and GGO_METRICS black boxes may differ from Windows by a pixel; the
// tests check only properties that do not depend on the hinted outline, and that the black boxes
// are those of the pixels this implementation draws (testBlackBox).
#include "ltcompat.h"
#include "gdi_mac.h"
#include "rezmgr.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cmath>
#include <string>
#include <vector>

static int g_fail = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); ++g_checks; \
	if (_a != _b) { printf("  FAIL %s:%d: %s == %s (%lld != %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); ++g_fail; } } while (0)

// ---- helpers ------------------------------------------------------------------------------------
static HFONT font(const char *face, int height, int width = 0, int weight = FW_NORMAL, int quality = ANTIALIASED_QUALITY,
	int italic = 0, int charset = DEFAULT_CHARSET)
{
	// the SysFont LOGFONT (system_font.cpp fill_logfont_t): face upper-cased by the engine is the caller's job
	return CreateFontA(height, width, 0, 0, weight, italic, 0, 0, charset, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
		quality, DEFAULT_PITCH | FF_DONTCARE, face);
}

struct Dc
{
	HDC dc;
	HGDIOBJ oldFont = NULL;
	HFONT f = NULL;
	Dc() { dc = CreateCompatibleDC(NULL); }
	~Dc()
	{
		if (oldFont) SelectObject(dc, oldFont);
		if (f) DeleteObject(f);
		DeleteDC(dc);
	}
	void use(HFONT h)
	{
		HGDIOBJ prev = SelectObject(dc, h);
		if (!oldFont) oldFont = prev;
		if (f) DeleteObject(f);
		f = h;
	}
	TEXTMETRICA tm()
	{
		TEXTMETRICA t;
		memset(&t, 0, sizeof(t));
		CHECK(GetTextMetricsA(dc, &t));
		return t;
	}
	int cx(const char *s)
	{
		SIZE sz = { -1, -1 };
		CHECK(GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz));
		return (int)sz.cx;
	}
	int cxw(const wchar_t *s, int n)
	{
		SIZE sz = { -1, -1 };
		CHECK(GetTextExtentPoint32W(dc, s, n, &sz));
		return (int)sz.cx;
	}
	std::string face()
	{
		char name[64] = "";
		GetTextFaceA(dc, sizeof(name), name);
		return name;
	}
};

// 32 bpp top-down DIB selected into a DC; white text on black
struct Canvas
{
	Dc d;
	HBITMAP bmp = NULL;
	HGDIOBJ oldBmp = NULL;
	uint8_t *bits = NULL;
	int w, h;
	Canvas(int width, int height, int bpp = 32) : w(width), h(height)
	{
		BITMAPINFO bmi;
		memset(&bmi, 0, sizeof(bmi));
		bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		bmi.bmiHeader.biWidth = w;
		bmi.bmiHeader.biHeight = -h;
		bmi.bmiHeader.biPlanes = 1;
		bmi.bmiHeader.biBitCount = (WORD)bpp;
		bmi.bmiHeader.biCompression = BI_RGB;
		bmp = CreateDIBSection(d.dc, &bmi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
		CHECK(bmp != NULL && bits != NULL);
		oldBmp = SelectObject(d.dc, bmp);
		SetTextColor(d.dc, RGB(255, 255, 255));
		SetBkColor(d.dc, RGB(0, 0, 0));
		SetBkMode(d.dc, TRANSPARENT);
	}
	~Canvas()
	{
		if (oldBmp) SelectObject(d.dc, oldBmp);
		if (bmp) DeleteObject(bmp);
	}
	int pitch32() const { return w * 4; }
	uint8_t blue(int x, int y) const { return bits[(size_t)y * pitch32() + (size_t)x * 4]; }
	// ink rows / columns (blue channel != 0)
	bool inkBox(int &x0, int &y0, int &x1, int &y1) const
	{
		x0 = y0 = 1 << 30;
		x1 = y1 = -1;
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
				if (blue(x, y))
				{
					x0 = std::min(x0, x); x1 = std::max(x1, x);
					y0 = std::min(y0, y); y1 = std::max(y1, y);
				}
		return x1 >= 0;
	}
	// number of partially covered pixels (not 0, not 255)
	int greys() const
	{
		int n = 0;
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
			{
				uint8_t v = blue(x, y);
				if (v != 0 && v != 255) ++n;
			}
		return n;
	}
	// GDI_TEXT_DUMP=<dir>: the canvases as PGM files (blue channel) for looking at the glyphs
	void dump(const char *name) const
	{
		const char *dir = getenv("GDI_TEXT_DUMP");
		if (!dir || !*dir) return;
		std::string path = std::string(dir) + "/" + name + ".pgm";
		FILE *fp = fopen(path.c_str(), "wb");
		if (!fp) return;
		fprintf(fp, "P5\n%d %d\n255\n", w, h);
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x) fputc(blue(x, y), fp);
		fclose(fp);
	}
	int inked() const
	{
		int n = 0;
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
				if (blue(x, y)) ++n;
		return n;
	}
};

// a font file of FONTS.rez -> temporary file -> AddFontResourceEx(FR_PRIVATE), like FontResMgr::Install
// (GetOrCopyClientFile copies the .rez item to a temporary file); the copy is deleted right after,
// as FontResource's destructor would: the face must stay usable.
static bool installRezFont(CRezMgr &rez, const char *item, std::string *tmpOut = NULL)
{
	CRezItm *it = rez.GetRezFromDosPath(item);
	if (!it)
	{
		printf("  FAIL: %s not in FONTS.rez\n", item);
		++g_fail;
		return false;
	}
	std::vector<unsigned char> buf(it->GetSize());
	if (buf.empty() || !it->Get(buf.data()))
	{
		printf("  FAIL: cannot read %s\n", item);
		++g_fail;
		return false;
	}
	const char *tmpdir = getenv("TMPDIR");
	std::string base = strrchr(item, '\\') ? strrchr(item, '\\') + 1 : item;
	char path[1024];
	snprintf(path, sizeof(path), "%s/test_gdi_text_XXXXXX_%s", tmpdir && *tmpdir ? tmpdir : "/tmp", base.c_str());
	int fd = mkstemps(path, (int)base.size() + 1);
	if (fd < 0) { ++g_fail; return false; }
	bool ok = write(fd, buf.data(), buf.size()) == (ssize_t)buf.size();
	close(fd);
	int n = ok ? AddFontResourceExA(path, FR_PRIVATE, NULL) : 0;
	if (tmpOut) *tmpOut = path;
	unlink(path);
	CHECK(n >= 1);
	return n >= 1;
}

// ---- tests --------------------------------------------------------------------------------------

// R5 + R9: lfHeight -> cell / em height, ascent, descent, internal leading, average width
static void testMetrics()
{
	printf("metrics (R5, R9)\n");
	struct M { const char *face; int h, wt; int height, ascent, descent, intLead, ave; const char *src; };
	const M ms[] = {
		// [plan] Tahoma Bold 14/16 -> tmHeight 14/16 (ppem 12/13), tmAveCharWidth(14) 6; Tahoma's VDMX
		// group has bCharSet 0 and is not used: ppem = MulDiv(2048, h, 2049 + 423)
		{ "TAHOMA", 14, FW_BOLD, 14, 12, 2, 2, 6, "plan" },
		{ "TAHOMA", 16, FW_BOLD, 16, 13, 3, 3, 7, "plan/gdi" },
		{ "TAHOMA", 18, FW_BOLD, 18, 15, 3, 3, 8, "gdi" },          // ppem 15
		{ "TAHOMA", 14, FW_NORMAL, 14, 12, 2, 2, 5, "gdi" },
		{ "Tahoma", -11, FW_NORMAL, 13, 11, 2, 2, 5, "win" },       // Tahoma 8 pt
		{ "Tahoma", -13, FW_NORMAL, 16, 13, 3, 3, 6, "gdi" },       // Tahoma 10 pt
		// Arial: VDMX ratio 1:1 group; h 18 -> record ppem 16 (15 / -3); -13 -> record 13 (13 / -3)
		{ "Arial", 18, FW_NORMAL, 18, 15, 3, 2, 7, "plan/gdi" },
		{ "Arial", -13, FW_NORMAL, 16, 13, 3, 3, 6, "win" },        // Arial 10 pt
		{ "Arial", -12, FW_NORMAL, 15, 12, 3, 3, 5, "gdi" },        // VDMX record 12: 12 / -3
		// [plan] Akzidenz_hs 13 -> 13, 11 -> 10, tmAveCharWidth(13) 10 (no VDMX; upem 1000, win 927/250)
		{ "AKZIDENZ_HS_BOLD", 13, FW_NORMAL, 13, 10, 3, 2, 10, "plan" },
		// (-1: tmInternalLeading not checked where round(asc) + round(desc) - ppem and
		// round((winAscent + winDescent - upem) * ppem / upem) differ; nothing in the engine or game
		// reads it)
		{ "AKZIDENZ_HS_BOLD", 11, FW_NORMAL, 10, 8, 2, -1, 8, "plan" },
		{ "AKZIDENZ_HS_BOLD", 22, FW_NORMAL, 23, 18, 5, -1, 18, "gdi" },  // ppem 19
		{ "AKZIDENZ_HS_LIGHT", 14, FW_NORMAL, 14, 11, 3, 2, 11, "gdi" },  // ppem 12
	};
	for (const M &m : ms)
	{
		Dc d;
		d.use(font(m.face, m.h, 0, m.wt));
		TEXTMETRICA t = d.tm();
		printf("  %-18s h %3d wt %d: height %ld ascent %ld descent %ld intlead %ld ave %ld max %ld weight %ld (%s)\n",
			m.face, m.h, m.wt, (long)t.tmHeight, (long)t.tmAscent, (long)t.tmDescent, (long)t.tmInternalLeading,
			(long)t.tmAveCharWidth, (long)t.tmMaxCharWidth, (long)t.tmWeight, m.src);
		CHECK_EQ(t.tmHeight, m.height);
		CHECK_EQ(t.tmAscent, m.ascent);
		CHECK_EQ(t.tmDescent, m.descent);
		if (m.intLead >= 0) CHECK_EQ(t.tmInternalLeading, m.intLead);
		CHECK_EQ(t.tmAveCharWidth, m.ave);
		CHECK_EQ(t.tmHeight, t.tmAscent + t.tmDescent);
		SIZE sz;
		CHECK(GetTextExtentPoint32A(d.dc, "Ag", 2, &sz));
		CHECK_EQ(sz.cy, t.tmHeight);   // the extent height is the cell height
	}
	// [win] Arial 10 pt has no external leading; Tahoma's hhea lineGap is 0 too
	{
		Dc d;
		d.use(font("Arial", -13));
		CHECK_EQ(d.tm().tmExternalLeading, 0);
	}
	// the game's fonts are all flagged bold (usWeightClass 700): GDI selects them for FW_NORMAL
	// requests without simulating anything; Tahoma + FW_BOLD selects the real Tahoma Bold face
	{
		Dc d;
		d.use(font("AKZIDENZ_HS_LIGHT", 13));
		CHECK_EQ(d.tm().tmWeight, 700);
		d.use(font("TAHOMA", 16, 0, FW_BOLD));
		CHECK_EQ(d.tm().tmWeight, 700);
		CHECK_EQ(d.cx("LOGIN"), 37);    // a simulated bold would be 37 + 5
	}
}

// R6: advances = hdmx device widths at the ppem, integer pens, no kerning
static void testWidths()
{
	printf("widths (R6)\n");
	struct W { const char *face; int h, wt; const char *s; int cx; const char *src; };
	const W ws[] = {
		{ "TAHOMA", 16, FW_BOLD, "LOGIN", 37, "plan/hdmx" },
		{ "TAHOMA", 16, FW_BOLD, "Cabin Fever", 75, "plan/hdmx" },
		{ "TAHOMA", 16, FW_BOLD, "Fireteam", 56, "plan/hdmx" },
		{ "TAHOMA", 14, FW_BOLD, "Create Room", 80, "plan/hdmx" },
		{ "TAHOMA", 14, FW_BOLD, "Waiting for players...", 128, "plan/hdmx" },   // linear rounding: 129
		{ "Arial", 18, FW_NORMAL, "AVATAR", 64, "plan/hdmx" },                     // no kerning (AV, VA, TA)
	};
	for (const W &w : ws)
	{
		Dc d;
		d.use(font(w.face, w.h, 0, w.wt));
		int cx = d.cx(w.s);
		printf("  %-8s h %d wt %d %-24s %3d (expected %d, %s)\n", w.face, w.h, w.wt, w.s, cx, w.cx, w.src);
		CHECK_EQ(cx, w.cx);
		// GetCharABCWidths and GGO_METRICS advance by the same widths as the extent
		int abcSum = 0, incSum = 0;
		for (const char *p = w.s; *p; ++p)
		{
			ABC abc;
			CHECK(GetCharABCWidthsA(d.dc, (unsigned char)*p, (unsigned char)*p, &abc));
			abcSum += abc.abcA + (int)abc.abcB + abc.abcC;
			GLYPHMETRICS gm;
			MAT2 ident = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
			CHECK(GetGlyphOutlineA(d.dc, (unsigned char)*p, GGO_METRICS, &gm, 0, NULL, &ident) != GDI_ERROR);
			incSum += gm.gmCellIncX;
		}
		CHECK_EQ(abcSum, w.cx);
		CHECK_EQ(incSum, w.cx);
	}
	// SetTextCharacterExtra: after every character (text_mgr tmgr_SetFontExtraSpace)
	{
		Dc d;
		d.use(font("TAHOMA", 16, 0, FW_BOLD));
		CHECK_EQ(SetTextCharacterExtra(d.dc, 3), 0);
		CHECK_EQ(d.cx("LOGIN"), 37 + 5 * 3);
		CHECK_EQ(GetTextCharacterExtra(d.dc), 3);
		SetTextCharacterExtra(d.dc, 0);
		CHECK_EQ(d.cx("LOGIN"), 37);
	}
	// A and W agree; single bytes that are not UTF-8 are Windows-1252 (the BR client's ANSI code page)
	{
		Dc d;
		d.use(font("Arial", 18));
		const wchar_t eacute[] = { 0x00E9 }, euro[] = { 0x20AC };
		CHECK_EQ(d.cx("\xE9"), d.cxw(eacute, 1));
		CHECK_EQ(d.cx("\xC3\xA9"), d.cxw(eacute, 1));   // the port's CP_ACP is UTF-8
		CHECK_EQ(d.cx("\x80"), d.cxw(euro, 1));
		CHECK(d.cxw(euro, 1) > 0);
	}
}

// R8: lfWidth != 0 scales x: tmAveCharWidth = lfWidth, advances and outlines scaled alike
static void testWidthScale()
{
	printf("lfWidth (R8)\n");
	const char *s = "Enter your account and password to log in to Combat Arms";
	struct S { const char *face; int h, wt; };
	const S ss[] = { { "AKZIDENZ_HS_BOLD", 14, FW_NORMAL }, { "AKZIDENZ_HS_BOLD", 13, FW_NORMAL }, { "TAHOMA", 16, FW_BOLD } };
	for (const S &t : ss)
	{
		Dc d;
		d.use(font(t.face, t.h, 0, t.wt));
		const int ave = (int)d.tm().tmAveCharWidth;
		const int cx0 = d.cx(s);
		const int lfWidth = (int)floor(ave * 1.25 + 0.5);   // CUIScreen's 1280x800 scale (1.25 x, R8)
		Canvas c0(800, 40);
		c0.d.use(font(t.face, t.h, 0, t.wt));
		TextOutA(c0.d.dc, 0, 0, s, (int)strlen(s));
		Canvas c1(800, 40);
		c1.d.use(font(t.face, t.h, lfWidth, t.wt));
		TEXTMETRICA t1 = c1.d.tm();
		const int cx1 = c1.d.cx(s);
		TextOutA(c1.d.dc, 0, 0, s, (int)strlen(s));
		int a0, b0, a1, b1, x0, y0, x1, y1;
		CHECK(c0.inkBox(a0, b0, x0, y0));
		CHECK(c1.inkBox(a1, b1, x1, y1));
		const double want = (double)lfWidth / ave, got = (double)cx1 / cx0, ink = (double)(x1 - a1 + 1) / (x0 - a0 + 1);
		printf("  %-16s h %d: ave %d -> lfWidth %d: tmAveCharWidth %ld, extent %d -> %d (x%.3f, want x%.3f), ink x%.3f\n",
			t.face, t.h, ave, lfWidth, (long)t1.tmAveCharWidth, cx0, cx1, got, want, ink);
		CHECK_EQ(t1.tmAveCharWidth, lfWidth);
		CHECK_EQ(t1.tmHeight, d.tm().tmHeight);     // only x is scaled
		CHECK(fabs(got - want) < 0.03 * want);
		CHECK(fabs(ink - want) < 0.03 * want);
		CHECK_EQ(y1 - b1, y0 - b0);                  // same ink height
	}
	// lfWidth equal to the natural tmAveCharWidth is the scale lfWidth / ave = 1.0: the same font as
	// lfWidth 0, hdmx advances included. GUIEditCtrl::SetFont asks for exactly this
	// (SetCharSize(SysFont::width() = tmAveCharWidth, height)), and so does SetScale(1.0).
	{
		struct I { const char *face; int h, wt; const char *s; int cx; };
		const I is[] = {
			{ "TAHOMA", 16, FW_BOLD, "LOGIN", 37 },                    // [plan/hdmx]; linear: 43
			{ "TAHOMA", 16, FW_BOLD, "Cabin Fever", 75 },
			{ "TAHOMA", 14, FW_BOLD, "Waiting for players...", 128 },  // linear: 129
			{ "TAHOMA", 14, FW_BOLD, "Create Room", 80 },
			{ "Arial", 18, FW_NORMAL, "AVATAR", 64 },
			{ "AKZIDENZ_HS_BOLD", 13, FW_NORMAL, s, 316 },
		};
		for (const I &t : is)
		{
			Dc d0, d1;
			d0.use(font(t.face, t.h, 0, t.wt));
			TEXTMETRICA t0 = d0.tm();
			d1.use(font(t.face, t.h, (int)t0.tmAveCharWidth, t.wt));
			TEXTMETRICA t1 = d1.tm();
			const int cx0 = d0.cx(t.s), cx1 = d1.cx(t.s);
			printf("  %-16s h %d lfWidth %ld (= tmAveCharWidth): '%.24s' %d (lfWidth 0: %d, expected %d)\n", t.face, t.h,
				(long)t0.tmAveCharWidth, t.s, cx1, cx0, t.cx);
			CHECK_EQ(cx0, t.cx);
			CHECK_EQ(cx1, t.cx);
			CHECK_EQ(t1.tmAveCharWidth, t0.tmAveCharWidth);
			CHECK_EQ(t1.tmMaxCharWidth, t0.tmMaxCharWidth);
			CHECK_EQ(t1.tmHeight, t0.tmHeight);
			// and the same pixels
			Canvas c0(800, 40), c1(800, 40);
			c0.d.use(font(t.face, t.h, 0, t.wt));
			c1.d.use(font(t.face, t.h, (int)t0.tmAveCharWidth, t.wt));
			TextOutA(c0.d.dc, 0, 0, t.s, (int)strlen(t.s));
			TextOutA(c1.d.dc, 0, 0, t.s, (int)strlen(t.s));
			CHECK(memcmp(c0.bits, c1.bits, (size_t)c0.w * c0.h * 4) == 0);
		}
	}
	// [plan] "lfWidth = 1.25 x ave -> width ratio ~1.2"
	{
		Dc d;
		d.use(font("AKZIDENZ_HS_BOLD", 13));
		int cx0 = d.cx(s);
		d.use(font("AKZIDENZ_HS_BOLD", 13, 12));   // the UI's 'h=13 w=12' request at 1280x800
		double r = (double)d.cx(s) / cx0;
		printf("  Akzidenz 13 w 12: ratio %.3f\n", r);
		CHECK(r > 1.17 && r < 1.23);
	}
}

// R7: bi-level where the gasp range has no GASP_DOGRAY (Tahoma 9-16 ppem), grey elsewhere
static void testAntialias()
{
	printf("antialiasing (R7)\n");
	struct A { const char *face; int h, wt, q; bool grey; const char *why; };
	const A as[] = {
		{ "Tahoma", 14, FW_NORMAL, ANTIALIASED_QUALITY, false, "Tahoma ppem 12: gasp <=16 = GRIDFIT [plan]" },
		{ "TAHOMA", 16, FW_BOLD, ANTIALIASED_QUALITY, false, "Tahoma Bold ppem 13" },
		{ "Tahoma", -24, FW_NORMAL, ANTIALIASED_QUALITY, true, "Tahoma ppem 24: gasp GRIDFIT|DOGRAY" },
		{ "Tahoma", -24, FW_NORMAL, NONANTIALIASED_QUALITY, false, "NONANTIALIASED_QUALITY" },
		{ "Arial", 18, FW_NORMAL, DEFAULT_QUALITY, false, "Arial ppem 16: gasp <=17 = GRIDFIT" },
		{ "AKZIDENZ_HS_BOLD", 13, FW_NORMAL, ANTIALIASED_QUALITY, true, "Akzidenz gasp 0xB everywhere" },
	};
	for (const A &a : as)
	{
		Canvas c(400, 40);
		c.d.use(font(a.face, a.h, 0, a.wt, a.q));
		const char *s = "Waiting for players... AVATAR @%&";
		CHECK(TextOutA(c.d.dc, 2, 2, s, (int)strlen(s)));
		int grey = c.greys(), ink = c.inked();
		char name[64];
		snprintf(name, sizeof(name), "aa_%s_%d_%d_q%d", a.face, a.h, a.wt, a.q);
		c.dump(name);
		printf("  %-16s h %3d q %d: %4d inked, %4d grey (%s)\n", a.face, a.h, a.q, ink, grey, a.why);
		CHECK(ink > 100);
		if (a.grey) CHECK(grey > 0);
		else CHECK_EQ(grey, 0);
	}
}

// bi-level dropout control: thin strokes and small marks never vanish (TrueType scan conversion);
// a 1-pixel stem stays 1 pixel (pixel centres, not every touched pixel)
static void testBilevel()
{
	printf("bi-level scan conversion (R7)\n");
	int vanished = 0, tried = 0;
	for (int ppem = 6; ppem <= 13; ++ppem)
		for (const char *face : { "Tahoma", "Arial" })
			for (const char *ch : { "-", "=", "_", ".", ",", ":", "'", "i", "l", "e", "~", "^" })
			{
				Canvas c(40, 40);
				c.d.use(font(face, -ppem, 0, FW_NORMAL, NONANTIALIASED_QUALITY));
				CHECK(TextOutA(c.d.dc, 5, 5, ch, 1));
				++tried;
				if (!c.inked())
				{
					printf("  %s -%d '%s' draws nothing\n", face, ppem, ch);
					++vanished;
				}
			}
	printf("  %d glyphs at 6..13 ppem, %d without pixels\n", tried, vanished);
	CHECK_EQ(vanished, 0);
	// Tahoma 'l' at ppem 12: a stem of 1.1 px is one pixel column wide (CoreGraphics' aliased fill gave 2)
	Canvas c(40, 40);
	c.d.use(font("Tahoma", -12, 0, FW_NORMAL, NONANTIALIASED_QUALITY));
	CHECK(TextOutA(c.d.dc, 5, 5, "l", 1));
	int x0, y0, x1, y1;
	CHECK(c.inkBox(x0, y0, x1, y1));
	printf("  Tahoma -12 'l': ink %d x %d\n", x1 - x0 + 1, y1 - y0 + 1);
	CHECK_EQ(x1 - x0 + 1, 1);
}

// GGO_METRICS / GetCharABCWidths black boxes are the box of the pixels TextOut draws: CUIVectorFont
// lays its glyph page out with gmBlackBoxX (+ kCharSpacing) and copies gmBlackBoxX x gmBlackBoxY from
// TextOut at -gmptGlyphOrigin, so a box wider than the ink would widen proportional CUI text. Bi-level
// fonts: exactly the drawn ink; grey fonts: the ink lies inside the box, which is the outline's
// pixel box: an edge column or row is left empty where fewer than 2 of its 16 sub-pixels are set
// (GDI's grey levels, testUnhintedGrey), so the box is at most a pixel wider on a side.
static void testBlackBox()
{
	printf("black boxes (GGO_METRICS / ABC = TextOut ink)\n");
	struct K { const char *face; int h, wt, q, italic; bool bilevel; const char *why; };
	const K ks[] = {
		{ "Tahoma", 14, FW_NORMAL, ANTIALIASED_QUALITY, 0, true, "LAYOUT.TXT FontFace3, ppem 12" },
		{ "Tahoma", -11, FW_NORMAL, ANTIALIASED_QUALITY, 0, true, "Tahoma 8 pt" },
		{ "TAHOMA", 16, FW_BOLD, ANTIALIASED_QUALITY, 0, true, "Tahoma Bold ppem 13" },
		{ "TAHOMA", 16, FW_BOLD, ANTIALIASED_QUALITY, 1, true, "+ simulated italic" },
		{ "Arial", 18, FW_NORMAL, DEFAULT_QUALITY, 0, true, "Arial ppem 16" },
		{ "GULIM", 12, FW_BOLD, NONANTIALIASED_QUALITY, 0, true, "simulated bold" },
		{ "Arial", -24, FW_NORMAL, ANTIALIASED_QUALITY, 0, false, "grey" },
		{ "AKZIDENZ_HS_BOLD", 13, FW_NORMAL, ANTIALIASED_QUALITY, 0, false, "grey" },
	};
	MAT2 ident = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
	for (const K &k : ks)
	{
		int diff = 0, outside = 0, loose = 0, boxSum = 0, inkSum = 0, abcDiff = 0;
		for (int ch = 33; ch <= 126; ++ch)
		{
			Canvas c(80, 80);
			c.d.use(font(k.face, k.h, 0, k.wt, k.q, k.italic));
			const int asc = (int)c.d.tm().tmAscent;
			GLYPHMETRICS gm;
			CHECK(GetGlyphOutlineA(c.d.dc, (UINT)ch, GGO_METRICS, &gm, 0, NULL, &ident) != GDI_ERROR);
			ABC abc;
			CHECK(GetCharABCWidthsA(c.d.dc, (UINT)ch, (UINT)ch, &abc));
			if (abc.abcA != gm.gmptGlyphOrigin.x || abc.abcB != gm.gmBlackBoxX) ++abcDiff;
			const char s[2] = { (char)ch, 0 };
			const int X = 20, Y = 20;
			CHECK(TextOutA(c.d.dc, X, Y, s, 1));
			int x0, y0, x1, y1;
			if (!c.inkBox(x0, y0, x1, y1)) { ++diff; continue; }
			// the black box in device coordinates
			const int bl = X + gm.gmptGlyphOrigin.x, bt = Y + asc - gm.gmptGlyphOrigin.y;
			const int br = bl + (int)gm.gmBlackBoxX, bb = bt + (int)gm.gmBlackBoxY;
			boxSum += (int)gm.gmBlackBoxX;
			inkSum += x1 - x0 + 1;
			if (x0 != bl || y0 != bt || x1 + 1 != br || y1 + 1 != bb) ++diff;
			if (x0 < bl || y0 < bt || x1 >= br || y1 >= bb) ++outside;
			if (x0 - bl > 1 || y0 - bt > 1 || br - 1 - x1 > 1 || bb - 1 - y1 > 1) ++loose;
		}
		printf("  %-16s h %3d wt %d it %d: black box widths %d, ink widths %d, %d of 94 differ (%s)\n", k.face, k.h, k.wt,
			k.italic, boxSum, inkSum, diff, k.why);
		CHECK_EQ(abcDiff, 0);
		CHECK_EQ(outside, 0);
		if (k.bilevel) CHECK_EQ(diff, 0);
		else CHECK_EQ(loose, 0);   // grey: the outline box, at most a pixel wider on a side
	}
}

// TA_TOP | TA_LEFT: (x, y) is the top-left of the cell, the baseline is at y + tmAscent
static void testBaseline()
{
	printf("baseline / cell\n");
	struct B { const char *face; int h, wt; };
	const B bs[] = { { "TAHOMA", 16, FW_BOLD }, { "Arial", 18, FW_NORMAL }, { "AKZIDENZ_HS_BOLD", 13, FW_NORMAL } };
	for (const B &b : bs)
	{
		Canvas c(100, 60);
		c.d.use(font(b.face, b.h, 0, b.wt, NONANTIALIASED_QUALITY));
		TEXTMETRICA t = c.d.tm();
		CHECK(TextOutA(c.d.dc, 10, 20, "H", 1));
		int x0, y0, x1, y1;
		CHECK(c.inkBox(x0, y0, x1, y1));
		printf("  %-16s h %d: 'H' ink rows %d..%d, baseline row %ld\n", b.face, b.h, y0, y1, (long)(20 + t.tmAscent - 1));
		CHECK_EQ(y1, 20 + t.tmAscent - 1);           // sits on the baseline
		CHECK(y0 >= 20 + t.tmInternalLeading - 1);   // a capital stays inside the em box
		Canvas g(100, 60);
		g.d.use(font(b.face, b.h, 0, b.wt, NONANTIALIASED_QUALITY));
		CHECK(TextOutA(g.d.dc, 10, 20, "g", 1));
		CHECK(g.inkBox(x0, y0, x1, y1));
		printf("  %-16s h %d: 'g' ink rows %d..%d, cell rows 20..%ld\n", b.face, b.h, y0, y1, (long)(20 + t.tmHeight - 1));
		CHECK(y1 > 20 + t.tmAscent - 1 && y1 <= 20 + t.tmHeight - 1);   // descender inside the cell
	}
	// OPAQUE fills exactly the cell: extent x tmHeight
	{
		Canvas c(200, 40);
		c.d.use(font("TAHOMA", 16, 0, FW_BOLD));
		SetBkMode(c.d.dc, OPAQUE);
		SetBkColor(c.d.dc, RGB(0, 0, 255));
		SetTextColor(c.d.dc, RGB(0, 0, 0));
		CHECK(TextOutA(c.d.dc, 5, 7, "LOGIN", 5));
		int x0, y0, x1, y1;
		CHECK(c.inkBox(x0, y0, x1, y1));
		CHECK_EQ(x0, 5); CHECK_EQ(x1, 5 + 37 - 1); CHECK_EQ(y0, 7); CHECK_EQ(y1, 7 + 16 - 1);
	}
}

// R11, GDI level only: the GDI calls text_mgr.cpp's CreateSurfaceFromString path makes (16 bpp
// X1R5G5B5 DIB, BLACK_BRUSH + Rectangle clear, white OPAQUE text on black; tmgr_RasterizeText takes
// every non-zero 16-bit pixel as foreground), repeated here by hand. The engine's own text_mgr.cpp
// (tmgr_CreateFont -> ILTClient::CreateSurfaceFromString -> CisSurface) is checked by
// `make engine-window` (ca_engine_window's "textsurf" check: the surface against direct GDI).
static void testTextMgr()
{
	printf("text_mgr's GDI calls (R11; the real text_mgr path: engine-window 'textsurf')\n");
	HDC dc = CreateCompatibleDC(NULL);
	CHECK(dc != NULL);
	HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(BLACK_BRUSH));
	SetTextColor(dc, RGB(255, 255, 255));
	SetBkMode(dc, OPAQUE);
	SetBkColor(dc, RGB(0, 0, 0));
	// tmgr_CreateFont: CreateFont(height, width, ..., DEFAULT_QUALITY, DEFAULT_PITCH|FF_DONTCARE, name)
	HFONT f = CreateFontA(16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
		DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Arial");
	HGDIOBJ oldFont = SelectObject(dc, f);
	const char *s = "Frame 1234";
	SIZE sz;
	CHECK(GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz));
	// tmgr_SizeTextSurface
	int fullWidth = (int)sz.cx;
	if (fullWidth % 32) fullWidth += 32 - fullWidth % 32;
	BITMAPINFO bmi;
	memset(&bmi, 0, sizeof(bmi));
	bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bmi.bmiHeader.biWidth = fullWidth;
	bmi.bmiHeader.biHeight = -(int)sz.cy;
	bmi.bmiHeader.biBitCount = 16;
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biCompression = BI_RGB;
	uint16_t *bits = NULL;
	HBITMAP bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
	CHECK(bmp != NULL && bits != NULL);
	if (!bmp || !bits) return;
	HGDIOBJ oldBmp = SelectObject(dc, bmp);
	for (int i = 0; i < fullWidth * sz.cy; ++i) bits[i] = 0x1234;   // a previous string's pixels
	// tmgr_InternalDrawStringToSurface
	CHECK(Rectangle(dc, 0, 0, sz.cx, sz.cy));
	int dirty = 0;
	for (int y = 0; y < sz.cy; ++y)
		for (int x = 0; x < sz.cx; ++x)
			if (bits[y * fullWidth + x]) ++dirty;
	CHECK_EQ(dirty, 0);   // black brush interior + black pen border
	CHECK(TextOutA(dc, 0, 0, s, (int)strlen(s)));
	int fg = 0, white = 0, outside = 0;
	for (int y = 0; y < sz.cy; ++y)
		for (int x = 0; x < fullWidth; ++x)
		{
			uint16_t v = bits[y * fullWidth + x];
			if (x < sz.cx) { if (v) ++fg; if (v == 0x7FFF) ++white; }
			else if (v != 0x1234) ++outside;
		}
	printf("  Arial 16 '%s': %ldx%ld surface, %d foreground pixels (%d white 0x7FFF)\n", s, (long)sz.cx, (long)sz.cy, fg, white);
	CHECK(fg > 50);          // the bitmap CreateSurfaceFromString copies is not empty
	CHECK(white > 0);
	CHECK_EQ(outside, 0);    // nothing drawn beyond the extent
	SelectObject(dc, oldBmp);
	DeleteObject(bmp);
	SelectObject(dc, oldFont);
	DeleteObject(f);
	SelectObject(dc, oldBrush);
	DeleteDC(dc);
}

// face name mapping: case-insensitive names, substitutes, unknown -> Arial, private fonts by family /
// full name, HANGEUL_CHARSET -> Gulim, GDI font linking for characters the font lacks
static void testFaces()
{
	printf("face names\n");
	struct F { const char *req; int charset; const char *face; };
	const F fs[] = {
		{ "tahoma", DEFAULT_CHARSET, "Tahoma" },
		{ "AKZIDENZ_HS_BOLD", DEFAULT_CHARSET, "Akzidenz_hs_Bold" },
		{ "Akzidenz_hs_light", DEFAULT_CHARSET, "Akzidenz_hs_light" },
		{ "MS Shell Dlg 2", DEFAULT_CHARSET, "MS Shell Dlg 2" },   // a FontSubstitutes alias: GetTextFace reports it [wine]
		{ "NoSuchFontAnywhere", DEFAULT_CHARSET, "Arial" },
		{ "GULIM", DEFAULT_CHARSET, "Gulim" },
		{ "\xea\xb5\xb4\xeb\xa6\xbc", DEFAULT_CHARSET, "Gulim" },   // 굴림 (UTF-8: the port's CP_ACP)
		{ "NoSuchKoreanFont", HANGEUL_CHARSET, "Gulim" },
	};
	for (const F &f : fs)
	{
		Dc d;
		d.use(font(f.req, 16, 0, FW_NORMAL, ANTIALIASED_QUALITY, 0, f.charset));
		std::string got = d.face();
		printf("  '%s' charset %d -> '%s'\n", f.req, f.charset, got.c_str());
		CHECK(got == f.face);
	}
	// FontSubstitutes: "MS Shell Dlg 2" is Tahoma, "MS Shell Dlg" Microsoft Sans Serif (same metrics
	// and widths as asking for those faces)
	{
		const char *pairs[][2] = { { "MS Shell Dlg 2", "Tahoma" }, { "MS Shell Dlg", "Microsoft Sans Serif" } };
		for (auto &p : pairs)
		{
			Dc a, b;
			a.use(font(p[0], -11));
			b.use(font(p[1], -11));
			TEXTMETRICA ta = a.tm(), tb = b.tm();
			CHECK(a.face() == p[0]);
			CHECK(b.face() == p[1]);
			CHECK_EQ(ta.tmHeight, tb.tmHeight);
			CHECK_EQ(ta.tmAveCharWidth, tb.tmAveCharWidth);
			CHECK_EQ(ta.tmMaxCharWidth, tb.tmMaxCharWidth);
			CHECK_EQ(a.cx("Microsoft Sans Serif / Tahoma"), b.cx("Microsoft Sans Serif / Tahoma"));
		}
	}
	// GDI font linking: Hangul in Tahoma is drawn (from a fallback font), not as .notdef boxes
	{
		Canvas c(100, 40);
		c.d.use(font("Tahoma", -16));
		const wchar_t han[] = { 0xD55C, 0xAE00 };   // 한글
		CHECK(TextOutW(c.d.dc, 0, 0, han, 2));
		CHECK(c.inked() > 30);
		CHECK(c.d.cxw(han, 2) >= 2 * 10);
	}
}

// the italic SysFonts: DIB_DC_Mgr::GetTextPathDims measures TextOut between Begin/EndPath
static void testPath()
{
	printf("path box / italic\n");
	Canvas c(300, 40);
	c.d.use(font("TAHOMA", 16, 0, FW_BOLD, ANTIALIASED_QUALITY, 1));
	TEXTMETRICA t = c.d.tm();
	CHECK_EQ(t.tmItalic, 255);
	// simulated italic (no Tahoma italic face) keeps the upright advances
	CHECK_EQ(c.d.cx("LOGIN"), 37);
	CHECK(BeginPath(c.d.dc));
	CHECK(TextOutA(c.d.dc, 0, 0, "Fireteam", 8));
	CHECK(EndPath(c.d.dc));
	CHECK_EQ(c.inked(), 0);   // nothing is drawn while a path is open
	HRGN rgn = PathToRegion(c.d.dc);
	CHECK(rgn != NULL);
	RECT rc = { 0, 0, 0, 0 };
	CHECK_EQ(GetRgnBox(rgn, &rc), SIMPLEREGION);
	printf("  italic Tahoma Bold 16 'Fireteam' path box %ld,%ld - %ld,%ld (extent 56 x 16)\n",
		(long)rc.left, (long)rc.top, (long)rc.right, (long)rc.bottom);
	CHECK(rc.left >= -1 && rc.top >= 0 && rc.right > 50 && rc.right <= 56 + 4 && rc.bottom <= 16);
	DeleteObject(rgn);
	// the box is that of the pixels TextOut draws (bi-level at ppem 13)
	CHECK(TextOutA(c.d.dc, 0, 0, "Fireteam", 8));
	int x0, y0, x1, y1;
	CHECK(c.inkBox(x0, y0, x1, y1));
	CHECK_EQ(rc.left, x0); CHECK_EQ(rc.top, y0); CHECK_EQ(rc.right, x1 + 1); CHECK_EQ(rc.bottom, y1 + 1);
}

// Embedded bitmaps: GULIM.TTC (FONTS.rez) has 1 bpp EBLC / EBDT strikes at ppem 11-25 (22 and 23:
// glyphs 71-2362 only), no gasp and no hdmx. GDI draws such glyphs from the bitmap, bi-level
// whatever the quality, and measures them with the bitmap's metrics. [sbit] = the strike's bitmaps
// and metrics from a table dump of the file (see the header).
static void testEmbeddedBitmaps()
{
	printf("embedded bitmaps (Gulim EBLC / EBDT)\n");
	struct G { uint32_t ch; int w, h, ox, oy, adv; const char *fmt; const char *rows[12]; };
	const G gs[] = {
		{ 'A', 7, 10, 1, 10, 8, "image format 2", {
			"...#...", "...#...", "..#.#..", "..#.#..", ".#...#.", ".#...#.", ".#####.", "#.....#", "#.....#",
			"#.....#" } },
		{ 'g', 5, 9, 1, 7, 7, "image format 2", {
			".####", "#...#", "#...#", "#...#", "#...#", ".####", "....#", "#...#", ".###." } },
		{ 0xAC00, 12, 12, 0, 10, 12, "image format 8 (composite)", {   // 가
			".######..#..", "......#..#..", "......#..#..", "......#..#..", "......#..#..", ".....#...###",
			".....#...#..", "....#....#..", "...#.....#..", ".##......#..", ".........#..", "............" } },
		{ 0x21D2, 12, 12, 0, 10, 12, "image format 5", {   // ⇒
			"............", "............", "............", "........#...", ".........#..", ".##########.",
			"...........#", ".##########.", ".........#..", "........#...", "............", "............" } },
	};
	const MAT2 ident = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
	for (int bold = 0; bold < 2; ++bold)
		for (int quality : { ANTIALIASED_QUALITY, NONANTIALIASED_QUALITY })
			for (const G &g : gs)
			{
				// the simulated bold overstrikes the bitmap 1 px to the right: box and advance + 1
				Canvas c(40, 30);
				c.d.use(font("Gulim", -12, 0, bold ? FW_BOLD : FW_NORMAL, quality));
				const int extra = bold ? 1 : 0;
				GLYPHMETRICS gm;
				memset(&gm, 0, sizeof(gm));
				CHECK(GetGlyphOutlineW(c.d.dc, g.ch, GGO_METRICS, &gm, 0, NULL, &ident) != GDI_ERROR);
				CHECK_EQ(gm.gmBlackBoxX, g.w + extra);
				CHECK_EQ(gm.gmBlackBoxY, g.h);
				CHECK_EQ(gm.gmptGlyphOrigin.x, g.ox);
				CHECK_EQ(gm.gmptGlyphOrigin.y, g.oy);
				CHECK_EQ(gm.gmCellIncX, g.adv + extra);
				ABC abc;
				CHECK(GetCharABCWidthsW(c.d.dc, g.ch, g.ch, &abc));
				CHECK_EQ(abc.abcA, g.ox);
				CHECK_EQ(abc.abcB, g.w + extra);
				CHECK_EQ(abc.abcA + (int)abc.abcB + abc.abcC, g.adv + extra);
				const wchar_t s[1] = { (wchar_t)g.ch };
				CHECK_EQ(c.d.cxw(s, 1), g.adv + extra);
				const int x = 5, y = 5, asc = (int)c.d.tm().tmAscent;
				CHECK(TextOutW(c.d.dc, x, y, s, 1));
				int wrong = 0;
				for (int py = 0; py < c.h; ++py)
					for (int px = 0; px < c.w; ++px)
					{
						const int col = px - (x + g.ox), row = py - (y + asc - g.oy);
						bool want = false;
						if (row >= 0 && row < g.h)
							for (int k = 0; k <= extra; ++k)
								want = want || (col - k >= 0 && col - k < g.w && g.rows[row][col - k] == '#');
						if (want != (c.blue(px, py) == 255) || (c.blue(px, py) != 0 && c.blue(px, py) != 255)) ++wrong;
					}
				if (quality == ANTIALIASED_QUALITY)
					printf("  Gulim -12%s U+%04X (%s): box %ux%u origin %ld,%ld advance %d, %d pixels differ from the bitmap\n",
						bold ? " bold" : "", (unsigned)g.ch, g.fmt, gm.gmBlackBoxX, gm.gmBlackBoxY, (long)gm.gmptGlyphOrigin.x,
						(long)gm.gmptGlyphOrigin.y, (int)gm.gmCellIncX, wrong);
				CHECK_EQ(wrong, 0);
			}
	// string widths are the sums of the bitmap advances [sbit] (rounded linear advances: 167, 36,
	// 218, the outline widths without the strikes); the text is bi-level although ANTIALIASED
	{
		const char *s = "Waiting for players... AVATAR";
		Canvas c(260, 24);
		c.d.use(font("Gulim", -12));
		CHECK_EQ(c.d.cx(s), 168);
		CHECK_EQ(c.d.cx("LOGIN"), 37);
		CHECK(TextOutA(c.d.dc, 0, 0, s, (int)strlen(s)));
		printf("  Gulim -12 '%s': %d x %d, %d inked pixels, %d grey\n", s, c.d.cx(s), (int)c.d.tm().tmHeight,
			c.inked(), c.greys());
		CHECK(c.inked() > 300);
		CHECK_EQ(c.greys(), 0);
		c.d.use(font("Gulim", 12));   // cell height 12 = ppem 12 (winAscent + winDescent = upem)
		CHECK_EQ(c.d.cx(s), 168);
		c.d.use(font("Gulim", -16));
		CHECK_EQ(c.d.cx(s), 213);
	}
	// a strike without the glyph: ppem 22 has bitmaps for glyphs 71-2362 only - 'A' comes from the
	// bitmap (advance 13; outline 14), 가 from the outline (22, grey: Gulim has no gasp table)
	{
		Canvas c(80, 40);
		c.d.use(font("Gulim", -22));
		const wchar_t ga[1] = { 0xAC00 };
		CHECK_EQ(c.d.cx("A"), 13);
		CHECK_EQ(c.d.cxw(ga, 1), 22);
		CHECK(TextOutA(c.d.dc, 0, 0, "A", 1));
		CHECK(c.inked() > 20);
		CHECK_EQ(c.greys(), 0);
		CHECK(TextOutW(c.d.dc, 30, 0, ga, 1));
		CHECK(c.greys() > 10);
	}
	// no bitmaps: a ppem without a strike, lfWidth scaling and the simulated italic use the outline
	// (this port follows Wine, which loads transformed glyphs without embedded bitmaps)
	{
		struct N { int h, w, italic; const char *what; };
		const N ns[] = { { -26, 0, 0, "ppem 26, no strike" }, { -12, 12, 0, "lfWidth 12 (x 2)" },
			{ -12, 0, 1, "simulated italic" } };
		for (const N &n : ns)
		{
			Canvas c(80, 40);
			c.d.use(font("Gulim", n.h, n.w, FW_NORMAL, ANTIALIASED_QUALITY, n.italic));
			CHECK(TextOutA(c.d.dc, 0, 0, "AVATAR", 6));
			printf("  Gulim %d w %d it %d (%s): 'AVATAR' %d, %d grey pixels\n", n.h, n.w, n.italic, n.what,
				c.d.cx("AVATAR"), c.greys());
			CHECK(c.greys() > 10);
		}
	}
}

// SYSTEM_FONT (also every new DC's font) and DEFAULT_GUI_FONT. [win]/[wine]: the raster "System"
// font (VGASYS.FON) reports tmHeight 16, tmAscent 13, tmDescent 3, tmAveCharWidth 7, FW_BOLD; the
// TrueType stand-in matches those. DEFAULT_GUI_FONT is "MS Shell Dlg" 8 pt (lfHeight -11) ->
// FontSubstitutes -> Microsoft Sans Serif: tmHeight 13, tmAscent 11, tmDescent 2, tmAveCharWidth 5;
// GetTextFace reports "MS Shell Dlg".
static void testStockFonts()
{
	printf("stock fonts\n");
	Dc d;
	TEXTMETRICA t = d.tm();   // no font selected: the DC's initial font
	printf("  initial / SYSTEM_FONT: '%s' height %ld ascent %ld descent %ld ave %ld weight %ld\n", d.face().c_str(),
		(long)t.tmHeight, (long)t.tmAscent, (long)t.tmDescent, (long)t.tmAveCharWidth, (long)t.tmWeight);
	CHECK(d.face() == "System");
	CHECK_EQ(t.tmHeight, 16);
	CHECK_EQ(t.tmAscent, 13);
	CHECK_EQ(t.tmDescent, 3);
	CHECK_EQ(t.tmAveCharWidth, 7);
	CHECK_EQ(t.tmWeight, FW_BOLD);
	HGDIOBJ sys = GetStockObject(SYSTEM_FONT), gui = GetStockObject(DEFAULT_GUI_FONT);
	CHECK(sys != NULL && gui != NULL && sys != gui);
	CHECK(SelectObject(d.dc, gui) == sys);   // the initial font is SYSTEM_FONT
	t = d.tm();
	printf("  DEFAULT_GUI_FONT: '%s' height %ld ascent %ld descent %ld ave %ld weight %ld\n", d.face().c_str(),
		(long)t.tmHeight, (long)t.tmAscent, (long)t.tmDescent, (long)t.tmAveCharWidth, (long)t.tmWeight);
	CHECK(d.face() == "MS Shell Dlg");
	{
		Dc m;
		m.use(font("Microsoft Sans Serif", -11));
		CHECK_EQ(m.tm().tmMaxCharWidth, t.tmMaxCharWidth);
		CHECK_EQ(m.cx("Microsoft Sans Serif"), d.cx("Microsoft Sans Serif"));
	}
	CHECK_EQ(t.tmHeight, 13);
	CHECK_EQ(t.tmAscent, 11);
	CHECK_EQ(t.tmDescent, 2);
	CHECK_EQ(t.tmAveCharWidth, 5);
	CHECK_EQ(t.tmWeight, FW_NORMAL);
	CHECK(DeleteObject(gui));   // stock objects: a no-op
	CHECK(SelectObject(d.dc, sys) == gui);
	CHECK_EQ(d.tm().tmHeight, 16);
}

// [wine] FreeType (Wine's GDI) decodes Gulim's embedded bitmaps independently of this file: its
// GGO_BITMAP boxes, origins and advances of the glyphs drawn from the -12 strike (upright, also the
// simulated bold) are the black boxes / cell increments GGO_METRICS reports here. (Wine's own
// GGO_METRICS loads the outline: not compared.)
static void testWineSbits(const char *path)
{
	FILE *fp = fopen(path, "r");
	if (!fp) return;
	char line[8192];
	int glyphs = 0, same = 0;
	while (fgets(line, sizeof(line), fp))
	{
		int wt = 0;
		// upright -12 lines only (sscanf's literal text after %d is not checked by its count)
		if (sscanf(line, "GGO Gulim h -12 w 0 wt %d", &wt) != 1 || !strstr(line, " it 0 q 4 BITMAP: ")) continue;
		Dc d;
		d.use(font("Gulim", -12, 0, wt));
		const MAT2 ident = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
		for (char *tok = strtok(strchr(line, '|') + 1, " \r\n"); tok; tok = strtok(NULL, " \r\n"))
		{
			// "c:w,h,x,y" (chars 33-126) or "U+XXXX:w,h,x,y,advance"
			unsigned ch = 0;
			const char *v = NULL;
			if (tok[0] == 'U' && tok[1] == '+' && strchr(tok, ':'))
			{
				ch = (unsigned)strtoul(tok + 2, NULL, 16);
				v = strchr(tok, ':') + 1;
			}
			else if (tok[0] && tok[1] == ':')
			{
				ch = (unsigned char)tok[0];
				v = tok + 2;
			}
			if (!v) continue;
			int bw = 0, bh = 0, ox = 0, oy = 0, adv = -1;
			if (sscanf(v, "%d,%d,%d,%d,%d", &bw, &bh, &ox, &oy, &adv) < 4) continue;
			GLYPHMETRICS gm;
			memset(&gm, 0, sizeof(gm));
			CHECK(GetGlyphOutlineW(d.dc, ch, GGO_METRICS, &gm, 0, NULL, &ident) != GDI_ERROR);
			const bool ok = (int)gm.gmBlackBoxX == bw && (int)gm.gmBlackBoxY == bh && gm.gmptGlyphOrigin.x == ox &&
				gm.gmptGlyphOrigin.y == oy && (adv < 0 || gm.gmCellIncX == adv);
			if (!ok)
				printf("  FAIL Gulim -12 wt %d U+%04X: native %u,%u,%ld,%ld,%d, Wine (FreeType) %d,%d,%d,%d,%d\n", wt, ch,
					gm.gmBlackBoxX, gm.gmBlackBoxY, (long)gm.gmptGlyphOrigin.x, (long)gm.gmptGlyphOrigin.y,
					(int)gm.gmCellIncX, bw, bh, ox, oy, adv);
			CHECK(ok);
			++glyphs;
			if (ok) ++same;
		}
	}
	fclose(fp);
	printf("  Gulim -12 embedded bitmaps: %d of %d glyph boxes / origins / advances as FreeType's (Wine GGO_BITMAP)\n",
		same, glyphs);
	CHECK(glyphs >= 94 + 8);
}

// [wine] tests/reference/gdi_measure_wine-11.18.txt: every font request measured under Wine has
// the same cell metrics and average width here (the widths differ: see the file's header).
static void testWineReference(const char *path)
{
	printf("Wine 11.18 reference (%s)\n", path);
	FILE *fp = fopen(path, "r");
	CHECK(fp != NULL);
	if (!fp) return;
	char line[4096];
	int lines = 0, same = 0, info = 0;
	while (fgets(line, sizeof(line), fp))
	{
		char face[64], name[64];
		int h, w, wt, q, height, ascent, descent, intlead, extlead, ave, maxw, weight;
		double rev;
		if (sscanf(line, "%63s h %d w %d wt %d q %d -> '%63[^']' rev %lf: height %d ascent %d descent %d intlead %d extlead %d "
				"ave %d max %d weight %d", face, &h, &w, &wt, &q, name, &rev, &height, &ascent, &descent, &intlead, &extlead,
				&ave, &maxw, &weight) != 15)
			continue;
		++lines;
		Dc d;
		d.use(font(face, h, w, wt, q));
		TEXTMETRICA t = d.tm();
		const bool ok = t.tmHeight == height && t.tmAscent == ascent && t.tmDescent == descent && t.tmAveCharWidth == ave &&
			t.tmWeight == weight && d.face() == name;
		CHECK_EQ(t.tmHeight, height);
		CHECK_EQ(t.tmAscent, ascent);
		CHECK_EQ(t.tmDescent, descent);
		CHECK_EQ(t.tmAveCharWidth, ave);
		CHECK_EQ(t.tmWeight, weight);
		CHECK(d.face() == name);
		if (ok) ++same;
		// not asserted (nothing in the engine or game reads them): internal leading where the
		// rounding of the two GDI formulas differs, external leading, maximum width
		if (t.tmInternalLeading != intlead || t.tmExternalLeading != extlead || t.tmMaxCharWidth != maxw)
		{
			++info;
			printf("  (info) %s h %d w %d: intlead %ld/%d extlead %ld/%d max %ld/%d (native/Wine)\n", face, h, w,
				(long)t.tmInternalLeading, intlead, (long)t.tmExternalLeading, extlead, (long)t.tmMaxCharWidth, maxw);
		}
	}
	fclose(fp);
	printf("  %d requests: %d with Wine's height, ascent, descent, average width, weight and face\n", lines, same);
	CHECK(lines >= 20);
	CHECK_EQ(same, lines);
	testWineSbits(path);
}

// AddFontResource keeps the face data: the temporary copy may go; RemoveFontResource unregisters
static void testPrivateLifetime(CRezMgr &rez)
{
	printf("private font lifetime\n");
	std::string tmp;
	CHECK(installRezFont(rez, "FONTS\\OCRAEXT.TTF", &tmp));   // a second registration of another file
	Dc d;
	d.use(font("OCR A EXTENDED", 24));
	CHECK(d.face() == "OCR A Extended");
	int cx = d.cx("12345");
	CHECK(cx > 0);
	CHECK(RemoveFontResourceExA(tmp.c_str(), FR_PRIVATE, NULL));
	CHECK(!RemoveFontResourceExA(tmp.c_str(), FR_PRIVATE, NULL));
	CHECK_EQ(d.cx("12345"), cx);   // a font created before the removal keeps working
	Dc e;
	e.use(font("OCR A EXTENDED", 24));
	CHECK(e.face() == "Arial");    // new requests no longer find it

	// FontResMgr deletes its temporary copy right after AddFontResourceEx (font_res_mgr.cpp), so
	// GetTempFileName can hand the same name out again for the next font file: both stay added.
	// The same data added again under its path is reference-counted.
	const char *tmpdir = getenv("TMPDIR");
	const std::string path = std::string(tmpdir && *tmpdir ? tmpdir : "/tmp") + "/test_gdi_text_reuse.tmp";
	auto writeItem = [&](const char *item) {
		CRezItm *it = rez.GetRezFromDosPath(item);
		std::vector<unsigned char> buf(it ? it->GetSize() : 0);
		bool ok = !buf.empty() && it->Get(buf.data());
		FILE *fp = ok ? fopen(path.c_str(), "wb") : NULL;
		ok = fp && fwrite(buf.data(), 1, buf.size(), fp) == buf.size();
		if (fp) fclose(fp);
		CHECK(ok);
	};
	writeItem("FONTS\\LCD.TTF");
	CHECK_EQ(AddFontResourceExA(path.c_str(), FR_PRIVATE, NULL), 1);
	CHECK_EQ(AddFontResourceExA(path.c_str(), FR_PRIVATE, NULL), 1);   // same data: refs 2
	unlink(path.c_str());
	writeItem("FONTS\\AEASWFTE.TTF");
	CHECK_EQ(AddFontResourceExA(path.c_str(), FR_PRIVATE, NULL), 1);
	unlink(path.c_str());
	Dc l, a;
	l.use(font("LCD", 20));
	a.use(font("AERO", 20));
	printf("  temporary name reused: 'LCD' -> '%s', 'AERO' -> '%s'\n", l.face().c_str(), a.face().c_str());
	CHECK(l.face() == "LCD");
	CHECK(a.face() == "Aero");
	CHECK(RemoveFontResourceExA(path.c_str(), FR_PRIVATE, NULL));   // the file now under the name: Aero
	Dc a2;
	a2.use(font("AERO", 20));
	CHECK(a2.face() == "Arial");
	Dc l2;
	l2.use(font("LCD", 20));
	CHECK(l2.face() == "LCD");
}

// The fonts every visible UI text uses (FONTS package, LTMAC_GDI_TRACE=2 over login, lobby, shop,
// room, HUD, scoreboard and chat: only Akzidenz_hs_Bold / Akzidenz_hs_light / number_hs draw) have no
// TrueType instructions (no fpgm / prep / glyph programs), so Windows' rasteriser draws their
// outlines as they are: no grid fitting, no stem or height snapping (GDI has no autohinter; Wine's
// FreeType autohints them, the wider text of docs/screenshots). They are drawn grey
// (ANTIALIASED_QUALITY), and GDI's grey text is not linear coverage: the glyph's GGO_GRAY4 levels
// (0..16 of a 4 x 4 sub-pixel grid) go through a fixed intensity ramp, so partly covered pixels are
// drawn stronger than their coverage (UI text has about 11-23 % more alpha than linear
// antialiasing gives it) and level 1 is left out.
//  [wine-dib] Wine's dlls/win32u/dibdrv: the ramp {0, 0x4d, 0x68, 0x7c, 0x8c, 0x9a, 0xa7, 0xb2,
//         0xbd, 0xc7, 0xd0, 0xd9, 0xe1, 0xe9, 0xf0, 0xf8, 0xff} ("intensities of the 17 glyph
//         levels when drawn with text component of 0xff on a black bkgnd"), get_range and aa_color;
//         dlls/gdi32/tests/dib.c draw_text_2 checks on Windows (24 and 32 bpp, no broken / todo)
//         that ExtTextOut with ANTIALIASED_QUALITY is exactly GGO_GRAY4 drawn with them: red text
//         on black, and on an OPAQUE background RGB(128, 64, 32). Worked out by hand from them:
//         level 8 red on (128, 64, 32) = (255 - 127 * 66 / 255, 64 * 189 / 255, 32 * 189 / 255) =
//         (223, 47, 23).
//  [gdi]  area: the glyph outline at the ppem (x scaled by lfWidth / tmAveCharWidth), flattened and
//         integrated (shoelace) here, independently of the rasteriser; the levels of the glyph
//         drawn alone (white on black: pixel = ramp[level]) / 16 sample that area.
//  [font] Akzidenz_hs_Bold 'E' (glyf: yMin 0, yMax 706 of 1000) at lfHeight 14 (ppem 12): 8.472 px,
//         so 8 full rows and a top row covered 47 %: 2 of its 4 sub-pixel rows, level 8 = 0xbd
//         (linear coverage would be 120; Wine's autohinter makes it a 9th full row).
//  [hmtx] widths at the UI's sizes, from the hmtx advances offline (sum of round(adv * ppem / 1000 *
//         lfWidth / tmAveCharWidth)): login headline at 1280x800 (h 14 w 13) 403, at 1728x1117 (h 20
//         w 18) 544; "User Name" 73 / 100 (Wine: 466 and 83 at h 14 w 13).
static const uint8_t kRamp[17] = { 0, 0x4d, 0x68, 0x7c, 0x8c, 0x9a, 0xa7, 0xb2, 0xbd, 0xc7, 0xd0, 0xd9, 0xe1, 0xe9, 0xf0, 0xf8, 0xff };

// white on black: the GGO_GRAY4 level of a pixel value, -1 if it is no ramp value
static int rampLevel(uint8_t v)
{
	for (int l = 0; l < 17; ++l)
		if (kRamp[l] == v) return l;
	return -1;
}

static double pathArea(CGPathRef path)
{
	struct A
	{
		double sum = 0;
		CGPoint start = CGPointZero, cur = CGPointZero;
		void seg(CGPoint b) { sum += cur.x * b.y - b.x * cur.y; cur = b; }
	};
	__block A a;
	CGPathApplyWithBlock(path, ^(const CGPathElement *e) {
		switch (e->type)
		{
		case kCGPathElementMoveToPoint: a.start = a.cur = e->points[0]; break;
		case kCGPathElementAddLineToPoint: a.seg(e->points[0]); break;
		case kCGPathElementAddQuadCurveToPoint:
		case kCGPathElementAddCurveToPoint:
		{
			const bool cubic = e->type == kCGPathElementAddCurveToPoint;
			const CGPoint p0 = a.cur, p1 = e->points[0], p2 = e->points[1], p3 = cubic ? e->points[2] : p2;
			for (int i = 1; i <= 256; ++i)
			{
				const double s = i / 256.0, u = 1 - s;
				CGPoint q;
				if (cubic)
				{
					q.x = u * u * u * p0.x + 3 * u * u * s * p1.x + 3 * u * s * s * p2.x + s * s * s * p3.x;
					q.y = u * u * u * p0.y + 3 * u * u * s * p1.y + 3 * u * s * s * p2.y + s * s * s * p3.y;
				}
				else
				{
					q.x = u * u * p0.x + 2 * u * s * p1.x + s * s * p2.x;
					q.y = u * u * p0.y + 2 * u * s * p1.y + s * s * p2.y;
				}
				a.seg(q);
			}
			break;
		}
		case kCGPathElementCloseSubpath: a.seg(a.start); break;
		}
	});
	return fabs(a.sum) / 2;
}

static void testUnhintedGrey(CRezMgr &rez)
{
	printf("unhinted grey fonts (the UI's Akzidenz_hs / number_hs)\n");
	installRezFont(rez, "FONTS\\NUMBER.TTF");
	struct G { const char *item, *face; int h, w; const char *chars; };
	const G gs[] = {
		{ "FONTS\\AKZIDENZ_HS.TTF", "AKZIDENZ_HS_BOLD", 14, 13, "EUoasmgW" },     // login, 1280x800
		{ "FONTS\\AKZIDENZ_HS.TTF", "AKZIDENZ_HS_BOLD", 20, 18, "EUoasmgW" },     // login, 1728x1117
		{ "FONTS\\AKZIDENZ_HS.TTF", "AKZIDENZ_HS_BOLD", 13, 0, "EUoasmgW" },
		{ "FONTS\\AKZIDENZ_HS_LT.TTF", "AKZIDENZ_HS_LIGHT", 13, 12, "EUoasmgW" }, // list headers, 1280x800
		{ "FONTS\\NUMBER.TTF", "NUMBER_HS", 28, 0, "0123456789" },                // HUD HP / AP
	};
	for (const G &g : gs)
	{
		CRezItm *it = rez.GetRezFromDosPath(g.item);
		std::vector<unsigned char> buf(it ? it->GetSize() : 0);
		if (buf.empty() || !it->Get(buf.data())) { CHECK(!"font item"); continue; }
		CFDataRef data = CFDataCreate(NULL, buf.data(), (CFIndex)buf.size());
		CGDataProviderRef prov = CGDataProviderCreateWithCFData(data);
		CGFontRef cg = CGFontCreateWithDataProvider(prov);
		Dc d;
		d.use(font(g.face, g.h, g.w));
		const TEXTMETRICA tm = d.tm();
		Dc n;
		n.use(font(g.face, g.h, 0));
		const int ave0 = (int)n.tm().tmAveCharWidth;
		const int ppem = (int)(tm.tmHeight - tm.tmInternalLeading);
		const double xs = g.w ? (double)g.w / ave0 : 1.0;
		CTFontRef ct = CTFontCreateWithGraphicsFont(cg, (CGFloat)ppem, NULL, NULL);
		double worst = 0, sumCov = 0, sumArea = 0, sumAlpha = 0;
		int offRamp = 0, level1 = 0;
		for (const char *c = g.chars; *c; ++c)
		{
			UniChar u = (UniChar)*c;
			CGGlyph gl = 0;
			CHECK(CTFontGetGlyphsForCharacters(ct, &u, &gl, 1));
			const CGAffineTransform t = CGAffineTransformMakeScale(xs, 1.0);
			CGPathRef path = CTFontCreatePathForGlyph(ct, gl, &t);
			const double area = path ? pathArea(path) : 0;
			if (path) CGPathRelease(path);
			Canvas cv(120, 120);
			cv.d.use(font(g.face, g.h, g.w));
			CHECK(TextOutA(cv.d.dc, 20, 20, c, 1));
			double cov = 0;
			for (int y = 0; y < cv.h; ++y)
				for (int x = 0; x < cv.w; ++x)
				{
					const uint8_t v = cv.blue(x, y);
					const int l = rampLevel(v);
					if (l < 0) { ++offRamp; continue; }
					if (l == 1) ++level1;
					cov += l / 16.0;
					sumAlpha += v / 255.0;
				}
			sumCov += cov;
			sumArea += area;
			worst = std::max(worst, fabs(cov - area) / area);
		}
		printf("  %-17s h %2d w %2d (ppem %d, x %.3f): levels / 16 %.1f px^2 of outline area %.1f (%+.2f %%, worst glyph "
			"%.2f %%), alpha %.1f (%+.1f %% over the area), %d pixels off the ramp, %d at level 1\n", g.face, g.h, g.w, ppem,
			xs, sumCov, sumArea, 100.0 * (sumCov - sumArea) / sumArea, 100.0 * worst, sumAlpha,
			100.0 * (sumAlpha - sumArea) / sumArea, offRamp, level1);
		CHECK_EQ(offRamp, 0);   // every pixel is ramp[level]
		CHECK_EQ(level1, 0);    // level 1 is not drawn
		// point samples, not the area: an edge counts 0, 1/4 .. 1 of a pixel, so a font whose edges
		// sit just past the sub-pixel centres at a size comes out a little heavier (number_hs ppem 24:
		// its '1' has edges at x .400 and y .384 -> 2 of 4 sub-pixels, +2.8 %)
		CHECK(fabs(sumCov - sumArea) < 0.035 * sumArea);
		CHECK(worst < 0.05);
		CHECK(sumAlpha > 1.08 * sumArea);   // the ramp draws partly covered pixels stronger
		CFRelease(ct);
		CGFontRelease(cg);
		CGDataProviderRelease(prov);
		CFRelease(data);
	}

	// no vertical snapping: Akzidenz_hs_Bold 'E' at lfHeight 14 (ascent 11, ppem 12) from y 4: baseline
	// at row 15, the cap 8.472 px above it: rows 7..14 full, row 6 at 2 of 4 sub-pixel rows = level 8
	{
		Canvas cv(60, 40);
		cv.d.use(font("AKZIDENZ_HS_BOLD", 14, 13));
		CHECK(TextOutA(cv.d.dc, 4, 4, "E", 1));
		int x0, y0, x1, y1;
		CHECK(cv.inkBox(x0, y0, x1, y1));
		int top = 0, below = 0;
		for (int x = 0; x < cv.w; ++x)
		{
			top = std::max(top, (int)cv.blue(x, 6));
			below = std::max(below, (int)cv.blue(x, 7));
		}
		printf("  Akzidenz_hs_Bold h 14 'E': ink rows %d..%d, top row %d / 255 (level 8 = 0xbd = 189; linear 47 %% = 120), "
			"next row %d\n", y0, y1, top, below);
		CHECK_EQ(y0, 6);
		CHECK_EQ(y1, 14);
		CHECK_EQ(top, 0xbd);
		CHECK_EQ(below, 255);
	}

	// GDI's blending with a colour on a background ([wine-dib], the Windows-checked case): red on an
	// OPAQUE RGB(128, 64, 32); the E's top row (level 8) is (223, 47, 23), its full rows red, and
	// every other pixel of the cell is the background or one of GDI's levels 2..15 between the two
	{
		Canvas cv(60, 40);
		cv.d.use(font("AKZIDENZ_HS_BOLD", 14, 13));
		SetTextColor(cv.d.dc, RGB(255, 0, 0));
		SetBkColor(cv.d.dc, RGB(128, 64, 32));
		SetBkMode(cv.d.dc, OPAQUE);
		CHECK(TextOutA(cv.d.dc, 4, 4, "E", 1));
		auto px = [&](int x, int y) { const uint8_t *p = cv.bits + (size_t)y * cv.pitch32() + (size_t)x * 4; return RGB(p[2], p[1], p[0]); };
		auto comp = [](int dst, int text, int level) {   // [wine-dib] get_range + aa_color
			const int lo = kRamp[level] * text / 255, hi = kRamp[16 - level] + (255 - kRamp[16 - level]) * text / 255;
			if (dst == text) return dst;
			if (dst > text) return text + (dst - text) * (hi - text) / (255 - text);
			return text - (text - dst) * (text - lo) / text;
		};
		int topRed = 0, full = 0, offLevel = 0;
		COLORREF topPx = 0;
		const int cellW = cv.d.cx("E");
		for (int y = 4; y < 4 + 14; ++y)
			for (int x = 4; x < 4 + cellW; ++x)
			{
				const COLORREF c = px(x, y);
				if (y == 6 && GetRValue(c) > topRed) { topRed = GetRValue(c); topPx = c; }
				if (c == RGB(255, 0, 0)) { ++full; continue; }
				bool found = c == RGB(128, 64, 32);
				for (int l = 2; l <= 15 && !found; ++l) found = c == RGB(comp(128, 255, l), comp(64, 0, l), comp(32, 0, l));
				if (!found) ++offLevel;
			}
		printf("  red on (128, 64, 32): top row (%d, %d, %d) (expected 223, 47, 23), %d full pixels, %d pixels off GDI's levels\n",
			GetRValue(topPx), GetGValue(topPx), GetBValue(topPx), full, offLevel);
		CHECK(topPx == RGB(223, 47, 23));
		CHECK(full > 30);
		CHECK_EQ(offLevel, 0);
	}

	// no gasp table (Akzidenz_hs_light, number_hs): grey at every size, as GDI's default
	for (const char *face : { "AKZIDENZ_HS_LIGHT", "NUMBER_HS" })
	{
		Canvas cv(300, 40);
		cv.d.use(font(face, 13, 12));
		CHECK(TextOutA(cv.d.dc, 2, 2, "Status 0123", 11));
		printf("  %s h 13 w 12: %d grey of %d inked pixels\n", face, cv.greys(), cv.inked());
		CHECK(cv.greys() > cv.inked() / 3);
	}

	// widths at the UI's sizes ([hmtx])
	struct W { int h, w; const char *s; int cx; };
	const W ws[] = {
		{ 14, 13, "Enter your account and password to log in to Combat Arms", 403 },
		{ 20, 18, "Enter your account and password to log in to Combat Arms", 544 },
		{ 14, 13, "User Name", 73 },
		{ 20, 18, "User Name", 100 },
	};
	for (const W &w : ws)
	{
		Dc d;
		d.use(font("AKZIDENZ_HS_BOLD", w.h, w.w));
		const int cx = d.cx(w.s);
		printf("  Akzidenz_hs_Bold h %d w %d '%.24s': %d (expected %d)\n", w.h, w.w, w.s, cx, w.cx);
		CHECK_EQ(cx, w.cx);
	}
}

int main(int argc, char **argv)
{
	const char *root = argc > 1 ? argv[1] : "../MacPort/Client";
	const char *wineRef = argc > 2 ? argv[2] : "tests/reference/gdi_measure_wine-11.18.txt";
	std::string rezPath = std::string(root) + "/Game/FONTS.rez";
	printf("test_gdi_text: %s\n", rezPath.c_str());
	CRezMgr rez;
	if (!rez.Open(rezPath.c_str(), TRUE, FALSE))
	{
		printf("  FAIL: cannot open %s\n", rezPath.c_str());
		return 1;
	}
	rez.SetDirSeparators("\\/");   // as de_file.cpp does ('_' is a separator by default)
	installRezFont(rez, "FONTS\\AKZIDENZ_HS.TTF");
	installRezFont(rez, "FONTS\\AKZIDENZ_HS_LT.TTF");
	installRezFont(rez, "FONTS\\GULIM.TTC");

	testMetrics();
	testWidths();
	testWidthScale();
	testAntialias();
	testBilevel();
	testBlackBox();
	testBaseline();
	testTextMgr();
	testFaces();
	testPath();
	testEmbeddedBitmaps();
	testStockFonts();
	testWineReference(wineRef);
	testUnhintedGrey(rez);
	testPrivateLifetime(rez);

	if (g_fail)
	{
		printf("test_gdi_text: %d of %d checks FAILED\n", g_fail, g_checks);
		return 1;
	}
	printf("test_gdi_text: all %d checks passed\n", g_checks);
	return 0;
}
