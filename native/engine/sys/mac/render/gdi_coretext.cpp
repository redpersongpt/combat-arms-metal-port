// sys/mac/render/gdi_coretext.cpp - the GDI text subset of gdi_mac.h (WP-TEXT, PLAN_1TO1.md 2.12).
//
// The engine renders all UI text with GDI into DIB sections - cuivectorfont.cpp (CUIFont glyph
// pages), system_font.cpp + string_texture_mgr.cpp (ISysFont string textures, the XML UI) and
// text_mgr.cpp (ILTClient::CreateSurfaceFromString) - and the game lays its UI out with GDI's
// numbers (tmHeight, tmAveCharWidth, GetTextExtentPoint32, GGO_METRICS black boxes). So this file
// takes every metric from the font tables with GDI's TrueType rules and uses CoreText/CoreGraphics
// only for the cmap lookup and the outline rasterisation:
//
//  - size (lfHeight): < 0 = em height (ppem); > 0 = cell height: the VDMX table (groups with
//    bCharSet != 0 for the 1:1 ratio; Tahoma's group has bCharSet 0 and is ignored, as by Windows
//    and Wine) gives the largest ppem whose yMax - yMin <= height, otherwise
//    ppem = MulDiv(upem, height, usWinAscent + usWinDescent); 0 = cell height 16.          [R5]
//  - tmAscent / tmDescent = VDMX yMax / -yMin, otherwise usWinAscent / usWinDescent scaled with
//    FreeType's 16.16 arithmetic and rounded (no ceil); tmHeight = their sum; internal and
//    external leading by GDI's formulas.
//  - tmAveCharWidth = OS/2 xAvgCharWidth scaled and rounded; tmMaxCharWidth from the head bbox [R9]
//  - lfWidth != 0: horizontal scale lfWidth / natural tmAveCharWidth for outlines and advances,
//    tmAveCharWidth = lfWidth (the UI's SetScreenScale asks for 1.25 x at 1280x800); lfWidth equal
//    to the natural tmAveCharWidth is scale 1.0, the same font as lfWidth 0 (GUIEditCtrl asks for
//    SysFont::width()).                                                                    [R8]
//  - advances: the embedded bitmap's advance (below), else hdmx device widths when the table has
//    the ppem (and no horizontal scale), else the rounded linear advance; integer pen positions,
//    no kerning, no ligatures,
//    SetTextCharacterExtra after every character; GGO_METRICS and GetCharABCWidths use the same
//    advances.                                                                             [R6]
//  - antialiasing: ANTIALIASED / DEFAULT / CLEARTYPE quality is grey only where the gasp range of
//    the ppem has GASP_DOGRAY (Tahoma 9-16 ppem is bi-level on Windows: coverage 0 or 255);
//    NONANTIALIASED is always bi-level. Bi-level glyphs use the TrueType scan converter's rule
//    (pixel centre inside the outline + dropout control), not CoreGraphics' aliased fill, which
//    sets every touched pixel (stems and descenders a pixel too wide/long); each glyph is scan
//    converted once into a cached bitmap that TextOut copies (GDI's glyph cache), and its box is
//    the GGO_METRICS / ABC black box, so measured and drawn ink agree. Grey glyphs are GDI's
//    GGO_GRAY4 levels (the outline scan converted at 4 x 4 the resolution, 0..16 sub-pixels per
//    pixel) blended through GDI's intensity ramp, not linearly: white on black, half the
//    sub-pixels give 0xbd (74 %), a quarter 0x8c (55 %), level 1 nothing (glyphGrey,
//    greyPixel); the black box is then the outline's pixel box.                         [R7]
//  - embedded bitmaps (EBLC / EBDT, 1 bpp): at a ppem the font has a strike for, its glyphs are
//    drawn from the bitmaps, bi-level whatever the quality, with the bitmaps' advances and boxes
//    (GULIM.TTC: Gulim / Dotum at ppem 11-25); not with lfWidth scaling or the simulated italic.
//  - style: lfWeight / lfItalic pick the closest face of the family (TAHOMA + FW_BOLD -> Tahoma
//    Bold). GDI's simulations when no such face exists: bold (lfWeight > 550 on a non-bold face) =
//    the glyph drawn twice 1 px apart with the advance + 1; italic = a 0.25 shear.
//  - face names, case-insensitive (SysFont upper-cases them): the GDI names (name table IDs 1, 4
//    and 6, every platform and language) of the fonts added with AddFontResource(Ex), then the
//    installed families, full and PostScript names; Windows' FontSubstitutes; an unknown name gets
//    Arial (the font mapper's choice for DEFAULT_CHARSET / FF_DONTCARE), HANGEUL_CHARSET and the
//    Korean GDI faces get Gulim (the game's GULIM.TTC when registered) or Apple SD Gothic Neo.
//    Characters beyond Latin-1 that the font lacks are drawn with CoreText's fallback font for
//    them (GDI font linking); missing Latin-1 characters use the font's .notdef glyph.
//  - DIB sections: 16 bpp BI_RGB (X1R5G5B5, text_mgr.cpp), 24 and 32 bpp, top-down or bottom-up;
//    FillRect, and Rectangle with the selected brush and the default 1 px black pen.        [R11]
//  - underline / strikeout lines from the post / OS/2 tables; the TextOut-in-a-path box
//    (DIB_DC_Mgr::GetTextPathDims, italic SysFonts) is the union of the glyphs' black boxes.
//
// Not reproduced: TrueType hinting. It only concerns fonts with instructions (Tahoma, Arial, Century
// Gothic, LCD, OCR A, Aero): the fonts of every text the UI and HUD draw (Akzidenz_hs_Bold,
// Akzidenz_hs_light, number_hs; LTMAC_GDI_TRACE=2 over login, lobby, shop, room, HUD, scoreboard and
// chat) have none, and Windows draws them unhinted too (GDI has no autohinter: their outlines are not
// grid fitted, stems and heights not snapped; Wine's FreeType autohints them, so the Wine screenshots
// show text 8-16 % wider than Windows'). Their weight and their partly covered top and edge rows
// come from GDI's grey ramp, which Wine has too (a 47 % covered row is drawn at 74 %). For the
// hinted ones, outlines are rasterised unhinted, so bi-level glyph shapes and
// GGO_METRICS black boxes (always those of the pixels this file draws) can differ from Windows' by
// a pixel; sizes, ascent/descent and advance widths come from the tables and match (embedded
// bitmaps and hdmx at the ppems that have them, otherwise the advance rounded to the nearest pixel
// - Windows has no autohinter: fonts without instructions such as Akzidenz_hs keep their linear
// advances; a hinted font without hdmx can have instructed advances that differ). Raster fonts
// (.fon) do not exist: SYSTEM_FONT is a TrueType stand-in (stockFont). Private font files are
// loaded into memory, so the engine may delete its temporary copies (GetOrCopyClientFile) after
// AddFontResource.
// Characters >= U+0100 that the font lacks come from CoreText's fallback for every face; Windows
// links fonts only for the faces in its SystemLink list (other faces draw the default glyph).
//
// Tested by tests/test_gdi_text.cpp (make test) against Windows GDI values and Wine's
// (tests/reference/gdi_measure_wine-11.18.txt); text_mgr.cpp's CreateSurfaceFromString on it by
// make engine-window ('textsurf').
//
// Coordinates follow GDI's default text alignment (TA_TOP | TA_LEFT): (x, y) is the top-left of
// the character cell, the baseline is at y + tmAscent.
//
// LTMAC_GDI_TRACE=1 prints every font creation (requested LOGFONT with charset and pitch -> face,
// hinted or not, ppem, metrics, grey or bi-level), =2 also the first strings each font draws (which
// font a screen's text comes from; tests/autotest/e2e/run.sh fonts / fontshd).
#include "ltcompat.h"
#include "gdi_mac.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>
#include <CoreGraphics/CoreGraphics.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// ================================================================================================
// small helpers
// ================================================================================================
std::recursive_mutex &gdiLock()
{
	static std::recursive_mutex *m = new std::recursive_mutex;   // never destroyed (exit-time users)
	return *m;
}

// LTMAC_GDI_TRACE: 1 = font creation, 2 = also the first strings each font draws
int traceLevel()
{
	static int level = -1;
	if (level < 0)
	{
		const char *e = getenv("LTMAC_GDI_TRACE");
		level = (e && *e && *e != '0') ? std::max(1, atoi(e)) : 0;
	}
	return level;
}
bool traceOn() { return traceLevel() > 0; }

std::string lower(std::string s)
{
	for (char &c : s)
		if ((unsigned char)c < 0x80) c = (char)tolower((unsigned char)c);
	return s;
}

std::string cfToUtf8(CFStringRef s)
{
	if (!s) return std::string();
	CFIndex len = CFStringGetLength(s);
	CFIndex max = CFStringGetMaximumSizeForEncoding(len, kCFStringEncodingUTF8) + 1;
	std::vector<char> buf((size_t)max);
	if (CFStringGetCString(s, buf.data(), max, kCFStringEncodingUTF8)) return buf.data();
	return std::string();
}

CFStringRef utf8ToCF(const std::string &s)
{
	return CFStringCreateWithCString(kCFAllocatorDefault, s.c_str(), kCFStringEncodingUTF8);
}

std::string utf16ToUtf8(const uint16_t *s, size_t n)
{
	CFStringRef cf = CFStringCreateWithCharacters(kCFAllocatorDefault, (const UniChar *)s, (CFIndex)n);
	std::string out = cfToUtf8(cf);
	if (cf) CFRelease(cf);
	return out;
}

// Code page conversion of the A functions: the port's CP_ACP is UTF-8 (compat); a byte string that
// is not valid UTF-8 (single bytes >= 0x80 from CUIVectorFont's character loop, CP1252 data) is
// taken as Windows-1252 (the Brazilian client's ANSI code page).
const uint16_t kCp1252High[32] = {
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178 };

bool validUtf8(const unsigned char *s, int n)
{
	for (int i = 0; i < n;)
	{
		unsigned char c = s[i];
		int k = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
		if (k < 0 || (k == 1 && c < 0xC2) || (k > 0 && i + k >= n)) return false;
		for (int j = 1; j <= k; ++j)
			if ((s[i + j] & 0xC0) != 0x80) return false;
		i += k + 1;
	}
	return true;
}

std::wstring ansiToWide(const char *s, int n)
{
	if (!s) return std::wstring();
	if (n < 0) n = (int)strlen(s);
	std::wstring out;
	const unsigned char *u = (const unsigned char *)s;
	if (validUtf8(u, n))
	{
		int need = MultiByteToWideChar(CP_ACP, 0, s, n, NULL, 0);
		if (need > 0)
		{
			out.resize((size_t)need);
			MultiByteToWideChar(CP_ACP, 0, s, n, &out[0], need);
		}
		return out;
	}
	out.resize((size_t)n);
	for (int i = 0; i < n; ++i)
		out[(size_t)i] = (wchar_t)(u[i] >= 0x80 && u[i] < 0xA0 ? kCp1252High[u[i] - 0x80] : u[i]);
	return out;
}

uint32_t ansiCharToCode(UINT ch)
{
	ch &= 0xFFFF;
	if (ch >= 0x80 && ch < 0xA0) return kCp1252High[ch - 0x80];
	return ch;
}

inline uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
inline int16_t bes16(const uint8_t *p) { return (int16_t)be16(p); }
inline uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

// FreeType's fixed-point arithmetic (Wine's GDI computes the text metrics with it)
inline int64_t ftDivFix(int64_t a, int64_t b)   // a / b in 16.16, rounded
{
	if (b == 0) return 0x7FFFFFFF;
	bool neg = (a < 0) != (b < 0);
	int64_t q = ((llabs(a) << 16) + llabs(b) / 2) / llabs(b);
	return neg ? -q : q;
}
inline int64_t ftMulFix(int64_t a, int64_t b)   // a * b / 65536, rounded
{
	bool neg = (a < 0) != (b < 0);
	int64_t p = (llabs(a) * llabs(b) + 0x8000) >> 16;
	return neg ? -p : p;
}
inline int ftRound26_6(int64_t v) { return (int)((v + 32) >> 6); }   // 26.6 -> pixels, rounded (floor((v+32)/64))
inline int mulDiv(int a, int b, int c)   // Win32 MulDiv: rounded half away from zero
{
	if (c == 0) return -1;
	int64_t p = (int64_t)a * b;
	bool neg = (p < 0) != (c < 0);
	int64_t q = (llabs(p) + llabs((int64_t)c) / 2) / llabs((int64_t)c);
	return (int)(neg ? -q : q);
}

// ================================================================================================
// font faces: the tables GDI's metric code reads
// ================================================================================================
struct VdmxRec { uint16_t ppem; int16_t yMax, yMin; };

// Embedded bitmaps: the EBLC / EBDT tables (shared by the faces of a collection, which point at the
// same table data) and their bi-level strikes.
struct SbitTables
{
	CFDataRef eblc = nullptr, ebdt = nullptr;
	const uint8_t *lc = nullptr, *dt = nullptr;
	size_t nlc = 0, ndt = 0;
	~SbitTables()
	{
		if (eblc) CFRelease(eblc);
		if (ebdt) CFRelease(ebdt);
	}
};
struct SbitStrike { int ppem; uint32_t isa, nIsa; uint16_t first, last; };

struct Face
{
	CTFontDescriptorRef desc = nullptr;   // retained; private fonts: backed by the file's data in memory
	bool privateFont = false;
	std::string file;                      // private fonts: the path given to AddFontResource
	std::string displayFamily;             // GDI family name (name ID 1) for GetTextFace
	std::string psName;
	std::vector<std::string> families;     // lower-case name ID 1, every platform / language
	std::vector<std::string> fullNames;    // lower-case name IDs 4 and 6
	int upem = 2048;
	uint16_t headFlags = 0;
	int16_t bbox[4] = { 0, 0, 0, 0 };
	int16_t hAsc = 0, hDesc = 0, hGap = 0;
	uint16_t numHMetrics = 0, numGlyphs = 0;
	bool hasOS2 = false;
	uint16_t os2Version = 0;
	int16_t xAvg = 0;
	uint16_t weightClass = 400, fsSelection = 0, winAsc = 0, winDesc = 0, firstChar = 0x20, lastChar = 0xFFFF;
	int16_t strikeSize = 0, strikePos = 0;
	int16_t ulPos = 0, ulThick = 0;
	std::vector<uint16_t> hmtx;
	std::map<int, std::vector<uint8_t>> hdmx;   // ppem -> device widths
	bool hasVdmx = false;
	uint8_t vdmxStart = 0, vdmxEnd = 0;
	std::vector<VdmxRec> vdmx;
	bool hasGasp = false;
	std::vector<std::pair<uint16_t, uint16_t>> gasp;   // (rangeMaxPPEM, flags)
	bool bold = false, italic = false;
	bool hinted = false;   // TrueType instructions (fpgm / prep): the font is hinted on Windows
	// EBLC + EBDT present; read by loadSbits on the first font that could use them
	bool hasSbits = false, sbitsLoaded = false;
	std::shared_ptr<SbitTables> sbit;
	std::vector<SbitStrike> strikes;   // 1 bpp, horizontal metrics, ppemX == ppemY

	~Face() { if (desc) CFRelease(desc); }

	int advanceUnits(CGGlyph g) const
	{
		if (hmtx.empty()) return upem / 2;
		return hmtx[std::min<size_t>(g, hmtx.size() - 1)];
	}
	uint16_t gaspFlags(int ppem) const
	{
		for (auto &r : gasp)
			if (ppem <= r.first) return r.second;
		return gasp.empty() ? 0 : gasp.back().second;
	}
};
typedef std::shared_ptr<Face> FacePtr;

std::vector<uint8_t> copyTable(CTFontRef f, CTFontTableTag tag)
{
	std::vector<uint8_t> out;
	CFDataRef d = CTFontCopyTable(f, tag, kCTFontTableOptionNoOptions);
	if (d)
	{
		out.assign(CFDataGetBytePtr(d), CFDataGetBytePtr(d) + CFDataGetLength(d));
		CFRelease(d);
	}
	return out;
}

void addUnique(std::vector<std::string> &v, const std::string &s)
{
	if (!s.empty() && std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}

void parseNames(Face &face, const std::vector<uint8_t> &t)
{
	if (t.size() < 6) return;
	uint16_t count = be16(&t[2]), strOff = be16(&t[4]);
	std::string winFamilyEn, anyFamily;
	for (uint16_t i = 0; i < count; ++i)
	{
		size_t r = 6 + 12 * (size_t)i;
		if (r + 12 > t.size()) break;
		uint16_t pid = be16(&t[r]), eid = be16(&t[r + 2]), lid = be16(&t[r + 4]), nid = be16(&t[r + 6]);
		uint16_t len = be16(&t[r + 8]), off = be16(&t[r + 10]);
		if (nid != 1 && nid != 4 && nid != 6) continue;
		size_t p = (size_t)strOff + off;
		if (p + len > t.size()) continue;
		std::string s;
		if (pid == 0 || pid == 3)
		{
			std::vector<uint16_t> w(len / 2);
			for (size_t k = 0; k < w.size(); ++k) w[k] = be16(&t[p + 2 * k]);
			s = utf16ToUtf8(w.data(), w.size());
		}
		else if (pid == 1 && eid == 0)
		{
			for (uint16_t k = 0; k < len; ++k)
			{
				unsigned char c = t[p + k];
				if (c < 0x80) s += (char)c;
				else { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }   // approximate
			}
		}
		else continue;
		if (s.empty()) continue;
		if (nid == 1)
		{
			addUnique(face.families, lower(s));
			if (pid == 3 && lid == 0x409 && winFamilyEn.empty()) winFamilyEn = s;
			if (anyFamily.empty()) anyFamily = s;
		}
		else
			addUnique(face.fullNames, lower(s));
	}
	face.displayFamily = !winFamilyEn.empty() ? winFamilyEn : anyFamily;
}

// Build the GDI view of a face from its tables. 'f' is any size of the face.
FacePtr makeFace(CTFontRef f, CTFontDescriptorRef desc, bool priv, const std::string &file)
{
	FacePtr face = std::make_shared<Face>();
	face->desc = desc;
	CFRetain(desc);
	face->privateFont = priv;
	face->file = file;
	CFStringRef ps = CTFontCopyPostScriptName(f);
	face->psName = cfToUtf8(ps);
	if (ps) CFRelease(ps);

	std::vector<uint8_t> t = copyTable(f, kCTFontTableHead);
	if (t.size() >= 54)
	{
		face->headFlags = be16(&t[16]);
		face->upem = be16(&t[18]) ? be16(&t[18]) : 2048;
		for (int i = 0; i < 4; ++i) face->bbox[i] = bes16(&t[36 + 2 * i]);
	}
	else
		face->upem = (int)CTFontGetUnitsPerEm(f);
	t = copyTable(f, kCTFontTableMaxp);
	if (t.size() >= 6) face->numGlyphs = be16(&t[4]);
	else face->numGlyphs = (uint16_t)CTFontGetGlyphCount(f);
	t = copyTable(f, kCTFontTableHhea);
	if (t.size() >= 36)
	{
		face->hAsc = bes16(&t[4]);
		face->hDesc = bes16(&t[6]);
		face->hGap = bes16(&t[8]);
		face->numHMetrics = be16(&t[34]);
	}
	t = copyTable(f, kCTFontTableHmtx);
	if (face->numHMetrics && t.size() >= 4u * face->numHMetrics)
	{
		face->hmtx.resize(face->numHMetrics);
		for (uint16_t i = 0; i < face->numHMetrics; ++i) face->hmtx[i] = be16(&t[4 * (size_t)i]);
	}
	t = copyTable(f, kCTFontTableOS2);
	if (t.size() >= 78)
	{
		face->hasOS2 = true;
		face->os2Version = be16(&t[0]);
		face->xAvg = bes16(&t[2]);
		face->weightClass = be16(&t[4]);
		face->strikeSize = bes16(&t[26]);
		face->strikePos = bes16(&t[28]);
		face->fsSelection = be16(&t[62]);
		face->firstChar = be16(&t[64]);
		face->lastChar = be16(&t[66]);
		face->winAsc = be16(&t[74]);
		face->winDesc = be16(&t[76]);
	}
	t = copyTable(f, kCTFontTablePost);
	if (t.size() >= 12)
	{
		face->ulPos = bes16(&t[8]);
		face->ulThick = bes16(&t[10]);
	}
	t = copyTable(f, kCTFontTableHdmx);
	if (t.size() >= 8)
	{
		int16_t n = bes16(&t[2]);
		uint32_t sz = be32(&t[4]);
		for (int i = 0; i < n; ++i)
		{
			size_t r = 8 + (size_t)sz * i;
			if (r + 2 + face->numGlyphs > t.size()) break;
			face->hdmx[t[r]] = std::vector<uint8_t>(t.begin() + (long)r + 2, t.begin() + (long)r + 2 + face->numGlyphs);
		}
	}
	t = copyTable(f, kCTFontTableVDMX);
	if (t.size() >= 6)
	{
		// the group for a 1:1 device: like Wine's load_VDMX (and Windows), ratio records with
		// bCharSet 0 are skipped (Tahoma's only record is such a one -> linear scaling)
		uint16_t numRatios = be16(&t[4]);
		int group = -1;
		for (uint16_t i = 0; i < numRatios && 6 + 4 * (size_t)i + 4 <= t.size(); ++i)
		{
			const uint8_t *r = &t[6 + 4 * (size_t)i];
			if (!r[0]) continue;
			if ((r[1] == 0 && r[2] == 0 && r[3] == 0) || (r[1] == 1 && r[2] <= 1 && 1 <= r[3]))
			{
				size_t po = 6 + 4 * (size_t)numRatios + 2 * (size_t)i;
				if (po + 2 <= t.size()) group = be16(&t[po]);
				break;
			}
		}
		if (group >= 0 && (size_t)group + 4 <= t.size())
		{
			uint16_t recs = be16(&t[group]);
			face->vdmxStart = t[group + 2];
			face->vdmxEnd = t[group + 3];
			for (uint16_t i = 0; i < recs; ++i)
			{
				size_t r = (size_t)group + 4 + 6 * (size_t)i;
				if (r + 6 > t.size()) break;
				face->vdmx.push_back({ be16(&t[r]), bes16(&t[r + 2]), bes16(&t[r + 4]) });
			}
			face->hasVdmx = !face->vdmx.empty();
		}
	}
	t = copyTable(f, kCTFontTableGasp);
	if (t.size() >= 4)
	{
		face->hasGasp = true;
		uint16_t n = be16(&t[2]);
		for (uint16_t i = 0; i < n && 4 + 4 * (size_t)i + 4 <= t.size(); ++i)
			face->gasp.push_back({ be16(&t[4 + 4 * (size_t)i]), be16(&t[6 + 4 * (size_t)i]) });
	}
	if (CFArrayRef tags = CTFontCopyAvailableTables(f, kCTFontTableOptionNoOptions))
	{
		bool lc = false, dt = false;
		for (CFIndex i = 0; i < CFArrayGetCount(tags); ++i)
		{
			CTFontTableTag tag = (CTFontTableTag)(uintptr_t)CFArrayGetValueAtIndex(tags, i);
			lc = lc || tag == kCTFontTableEBLC;
			dt = dt || tag == kCTFontTableEBDT;
			face->hinted = face->hinted || tag == kCTFontTableFpgm || tag == kCTFontTablePrep;
		}
		face->hasSbits = lc && dt;
		CFRelease(tags);
	}
	parseNames(*face, copyTable(f, kCTFontTableName));
	if (face->displayFamily.empty())
	{
		CFStringRef fam = CTFontCopyFamilyName(f);
		face->displayFamily = cfToUtf8(fam);
		if (fam) CFRelease(fam);
		addUnique(face->families, lower(face->displayFamily));
	}
	addUnique(face->fullNames, lower(face->psName));
	CTFontSymbolicTraits st = CTFontGetSymbolicTraits(f);
	face->bold = face->hasOS2 ? ((face->fsSelection & 0x20) != 0 || face->weightClass >= 600) : (st & kCTFontBoldTrait) != 0;
	face->italic = face->hasOS2 ? ((face->fsSelection & 0x01) != 0) : (st & kCTFontItalicTrait) != 0;
	if (!face->hasOS2 && (st & kCTFontBoldTrait)) face->weightClass = 700;
	return face;
}

// ---- embedded bitmaps (EBLC / EBDT) ------------------------------------------------------------
// GDI draws a TrueType glyph from the font's embedded bitmap when the font has a strike for the
// ppem (and the glyph is in it) instead of rasterising the outline, whatever lfQuality asks for:
// Gulim / Dotum / Batang (GULIM.TTC in FONTS.rez: 1 bpp strikes at ppem 11-25, no gasp, no hdmx)
// look the same crisp way on Windows with and without font smoothing. Advance widths and
// GGO_METRICS / ABC boxes are then the bitmap's metrics. Only plain requests use them: a horizontal
// scale (lfWidth) or the simulated italic transform the outline (as in Wine, which drops embedded
// bitmaps for any transformed glyph); the simulated bold overstrikes the bitmap 1 px to the right
// (advance + 1), like GDI's bold simulation of bitmap glyphs.

// the tables, shared with the faces of the same collection (Gulim, GulimChe, Dotum, DotumChe: one
// 6 MB EBDT); every strike that GDI can use
void loadSbits(Face &face, CTFontRef ct)
{
	face.sbitsLoaded = true;
	static auto *loaded = new std::vector<std::weak_ptr<SbitTables>>;   // never destroyed
	std::shared_ptr<SbitTables> t = std::make_shared<SbitTables>();
	t->eblc = CTFontCopyTable(ct, kCTFontTableEBLC, kCTFontTableOptionNoOptions);
	t->ebdt = CTFontCopyTable(ct, kCTFontTableEBDT, kCTFontTableOptionNoOptions);
	if (!t->eblc || !t->ebdt) return;
	t->lc = CFDataGetBytePtr(t->eblc);
	t->nlc = (size_t)CFDataGetLength(t->eblc);
	t->dt = CFDataGetBytePtr(t->ebdt);
	t->ndt = (size_t)CFDataGetLength(t->ebdt);
	bool shared = false;
	for (auto it = loaded->begin(); it != loaded->end() && !shared;)
	{
		std::shared_ptr<SbitTables> o = it->lock();
		if (!o) { it = loaded->erase(it); continue; }
		if (o->nlc == t->nlc && o->ndt == t->ndt && !memcmp(o->lc, t->lc, t->nlc) && !memcmp(o->dt, t->dt, t->ndt))
		{
			t = o;   // the copy just made is released
			shared = true;
		}
		++it;
	}
	if (!shared) loaded->push_back(t);
	const uint8_t *lc = t->lc;
	if (t->nlc < 8) return;
	const uint32_t numSizes = be32(lc + 4);
	for (uint32_t i = 0; i < numSizes; ++i)
	{
		const size_t r = 8 + 48 * (size_t)i;
		if (r + 48 > t->nlc) break;
		const uint8_t ppemX = lc[r + 44], ppemY = lc[r + 45], depth = lc[r + 46], flags = lc[r + 47];
		// bi-level, square, horizontal metrics (flags bit 0; a strike flagged vertical-only has
		// small metrics that are vertical ones)
		if (depth != 1 || ppemX != ppemY || ppemX == 0 || ((flags & 0x03) == 0x02)) continue;
		SbitStrike s;
		s.ppem = ppemX;
		s.isa = be32(lc + r);
		s.nIsa = be32(lc + r + 8);
		s.first = be16(lc + r + 40);
		s.last = be16(lc + r + 42);
		if (s.isa >= t->nlc) continue;
		face.strikes.push_back(s);
	}
	if (!face.strikes.empty()) face.sbit = t;
}

// where glyph 'gid' of strike 's' is in EBDT: image format, offset, length; index formats 2 and 5
// carry the metrics of image format 5 (bigMetrics)
bool sbitLocate(const SbitTables &t, const SbitStrike &s, uint16_t gid, uint16_t &imageFormat, size_t &off, size_t &len,
	const uint8_t *&bigMetrics)
{
	if (gid < s.first || gid > s.last) return false;
	const uint8_t *lc = t.lc;
	const size_t n = t.nlc;
	for (uint32_t k = 0; k < s.nIsa; ++k)
	{
		const size_t e = (size_t)s.isa + 8 * (size_t)k;
		if (e + 8 > n) return false;
		const uint16_t fg = be16(lc + e), lg = be16(lc + e + 2);
		if (gid < fg || gid > lg) continue;
		const size_t h = (size_t)s.isa + be32(lc + e + 4);
		if (h + 8 > n) return false;
		const uint16_t indexFormat = be16(lc + h);
		imageFormat = be16(lc + h + 2);
		const size_t base = be32(lc + h + 4);
		const uint32_t i = (uint32_t)(gid - fg);
		bigMetrics = nullptr;
		switch (indexFormat)
		{
		case 1:   // uint32 offsets[]
		{
			const size_t p = h + 8 + 4 * (size_t)i;
			if (p + 8 > n) return false;
			const uint32_t a = be32(lc + p), b = be32(lc + p + 4);
			if (b <= a) return false;   // no bitmap for this glyph
			off = base + a; len = b - a;
			break;
		}
		case 3:   // uint16 offsets[]
		{
			const size_t p = h + 8 + 2 * (size_t)i;
			if (p + 4 > n) return false;
			const uint16_t a = be16(lc + p), b = be16(lc + p + 2);
			if (b <= a) return false;
			off = base + a; len = (size_t)(b - a);
			break;
		}
		case 2:   // constant image size + bigMetrics
		{
			if (h + 20 > n) return false;
			const uint32_t size = be32(lc + h + 8);
			bigMetrics = lc + h + 12;
			off = base + (size_t)size * i; len = size;
			break;
		}
		case 4:   // sparse (glyph, offset) pairs
		{
			if (h + 12 > n) return false;
			const uint32_t num = be32(lc + h + 8);
			bool found = false;
			for (uint32_t j = 0; j < num && !found; ++j)
			{
				const size_t p = h + 12 + 4 * (size_t)j;
				if (p + 8 > n) return false;
				if (be16(lc + p) != gid) continue;
				const uint16_t a = be16(lc + p + 2), b = be16(lc + p + 6);
				if (b <= a) return false;
				off = base + a; len = (size_t)(b - a);
				found = true;
			}
			if (!found) return false;
			break;
		}
		case 5:   // sparse glyph list, constant image size + bigMetrics
		{
			if (h + 24 > n) return false;
			const uint32_t size = be32(lc + h + 8);
			bigMetrics = lc + h + 12;
			const uint32_t num = be32(lc + h + 20);
			bool found = false;
			for (uint32_t j = 0; j < num && !found; ++j)
			{
				const size_t p = h + 24 + 2 * (size_t)j;
				if (p + 2 > n) return false;
				if (be16(lc + p) != gid) continue;
				off = base + (size_t)size * j; len = size;
				found = true;
			}
			if (!found) return false;
			break;
		}
		default:
			return false;
		}
		return len > 0 && off <= t.ndt && len <= t.ndt - off;
	}
	return false;
}

struct SbitImage
{
	int w = 0, h = 0, bx = 0, by = 0, adv = 0;   // horizontal metrics: bearings from pen / baseline (y up)
	std::vector<uint8_t> bits;                   // w x h, rows top-down, 0 / 1
};

// one glyph of a strike (image formats 1, 2, 5, 6, 7 and the composites 8, 9)
bool readSbit(const SbitTables &t, const SbitStrike &s, uint16_t gid, SbitImage &img, int depth = 0)
{
	uint16_t fmt = 0;
	size_t off = 0, len = 0;
	const uint8_t *big = nullptr;
	if (depth > 4 || !sbitLocate(t, s, gid, fmt, off, len, big)) return false;
	const uint8_t *p = t.dt + off, *end = p + len;
	auto metrics = [&](const uint8_t *m) {   // small and big metrics start alike (height, width, hori)
		img.h = m[0];
		img.w = m[1];
		img.bx = (int8_t)m[2];
		img.by = (int8_t)m[3];
		img.adv = m[4];
	};
	const uint8_t *data = nullptr;
	bool byteAligned = false, composite = false;
	switch (fmt)
	{
	case 1: if (len < 5) return false; metrics(p); data = p + 5; byteAligned = true; break;
	case 2: if (len < 5) return false; metrics(p); data = p + 5; break;
	case 5: if (!big) return false; metrics(big); data = p; break;
	case 6: if (len < 8) return false; metrics(p); data = p + 8; byteAligned = true; break;
	case 7: if (len < 8) return false; metrics(p); data = p + 8; break;
	case 8: if (len < 8) return false; metrics(p); data = p + 6; composite = true; break;    // + pad byte
	case 9: if (len < 10) return false; metrics(p); data = p + 8; composite = true; break;
	default: return false;
	}
	img.bits.assign((size_t)img.w * img.h, 0);
	if (composite)
	{
		// components: (glyph, x, y of its top-left in this bitmap); their own bearings do not count
		const uint16_t nc = be16(data);
		const uint8_t *c = data + 2;
		if (c + 4 * (size_t)nc > end) return false;
		for (uint16_t k = 0; k < nc; ++k, c += 4)
		{
			SbitImage sub;
			if (!readSbit(t, s, be16(c), sub, depth + 1)) continue;
			const int ox = (int8_t)c[2], oy = (int8_t)c[3];
			for (int r = 0; r < sub.h; ++r)
				for (int col = 0; col < sub.w; ++col)
				{
					const int x = ox + col, y = oy + r;
					if (sub.bits[(size_t)r * sub.w + col] && x >= 0 && y >= 0 && x < img.w && y < img.h)
						img.bits[(size_t)y * img.w + x] = 1;
				}
		}
		return true;
	}
	const size_t rowBits = byteAligned ? (((size_t)img.w + 7) & ~(size_t)7) : (size_t)img.w;
	if ((rowBits * img.h + 7) / 8 > (size_t)(end - data)) return false;
	for (int r = 0; r < img.h; ++r)
		for (int col = 0; col < img.w; ++col)
		{
			const size_t bit = (size_t)r * rowBits + (size_t)col;
			img.bits[(size_t)r * img.w + col] = (uint8_t)((data[bit >> 3] >> (7 - (bit & 7))) & 1);
		}
	return true;
}

// ---- registries ------------------------------------------------------------------------------
struct PrivateFile
{
	int refs = 0;
	std::vector<FacePtr> faces;
	size_t size = 0;
	uint64_t hash = 0;   // FNV-1a of the file's bytes: the same path added again with other data
};
// path -> the file added under it
std::map<std::string, PrivateFile> &privateFiles() { static auto *m = new std::map<std::string, PrivateFile>; return *m; }
// files whose path was added again with different data (still added: their fonts stay selectable)
std::vector<PrivateFile> &replacedFiles() { static auto *v = new std::vector<PrivateFile>; return *v; }

// every added file: privateFiles() and replacedFiles()
template <class F> void forEachPrivateFile(F &&fn)
{
	for (auto &pf : privateFiles())
		if (pf.second.refs > 0) fn(pf.second);
	for (auto &pf : replacedFiles())
		if (pf.refs > 0) fn(pf);
}
std::map<std::string, FacePtr> &systemFaceCache() { static auto *m = new std::map<std::string, FacePtr>; return *m; }

FacePtr systemFace(CTFontDescriptorRef d)
{
	CTFontRef f = CTFontCreateWithFontDescriptor(d, 12.0, NULL);
	if (!f) return nullptr;
	CFStringRef ps = CTFontCopyPostScriptName(f);
	std::string key = cfToUtf8(ps);
	if (ps) CFRelease(ps);
	auto &cache = systemFaceCache();
	auto it = cache.find(key);
	FacePtr face;
	if (it != cache.end())
		face = it->second;
	else
	{
		CTFontDescriptorRef fd = CTFontCopyFontDescriptor(f);
		face = makeFace(f, fd ? fd : d, false, std::string());
		if (fd) CFRelease(fd);
		cache[key] = face;
	}
	CFRelease(f);
	return face;
}

// installed family names, lower-case -> CoreText family name
const std::map<std::string, std::string> &systemFamilies()
{
	static std::map<std::string, std::string> *m = nullptr;
	if (!m)
	{
		m = new std::map<std::string, std::string>;
		CFArrayRef fams = CTFontManagerCopyAvailableFontFamilyNames();
		if (fams)
		{
			for (CFIndex i = 0; i < CFArrayGetCount(fams); ++i)
			{
				std::string s = cfToUtf8((CFStringRef)CFArrayGetValueAtIndex(fams, i));
				(*m)[lower(s)] = s;
			}
			CFRelease(fams);
		}
	}
	return *m;
}

std::vector<FacePtr> systemFamilyFaces(const std::string &key)
{
	std::vector<FacePtr> out;
	auto &fams = systemFamilies();
	auto it = fams.find(key);
	if (it == fams.end()) return out;
	CFStringRef name = utf8ToCF(it->second);
	const void *keys[] = { kCTFontFamilyNameAttribute };
	const void *vals[] = { name };
	CFDictionaryRef attrs = CFDictionaryCreate(NULL, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CTFontDescriptorRef d = CTFontDescriptorCreateWithAttributes(attrs);
	CFArrayRef list = CTFontDescriptorCreateMatchingFontDescriptors(d, NULL);
	if (list)
	{
		for (CFIndex i = 0; i < CFArrayGetCount(list); ++i)
		{
			FacePtr f = systemFace((CTFontDescriptorRef)CFArrayGetValueAtIndex(list, i));
			if (f && std::find(out.begin(), out.end(), f) == out.end()) out.push_back(f);
		}
		CFRelease(list);
	}
	CFRelease(d);
	CFRelease(attrs);
	CFRelease(name);
	return out;
}

// full / PostScript name of an installed font (CoreText's own lookup), verified case-insensitively
FacePtr systemFaceByName(const std::string &name, const std::string &key)
{
	CFStringRef cf = utf8ToCF(name);
	if (!cf) return nullptr;
	CTFontRef f = CTFontCreateWithName(cf, 12.0, NULL);
	CFRelease(cf);
	if (!f) return nullptr;
	CFStringRef full = CTFontCopyFullName(f), ps = CTFontCopyPostScriptName(f);
	bool ok = lower(cfToUtf8(full)) == key || lower(cfToUtf8(ps)) == key;
	if (full) CFRelease(full);
	if (ps) CFRelease(ps);
	FacePtr face;
	if (ok)
	{
		CTFontDescriptorRef d = CTFontCopyFontDescriptor(f);
		if (d)
		{
			face = systemFace(d);
			CFRelease(d);
		}
	}
	CFRelease(f);
	return face;
}

// The faces a GDI face name selects: a whole family (style chosen later) or one exact face.
std::vector<FacePtr> lookupName(const std::string &name)
{
	std::vector<FacePtr> out;
	std::string key = lower(name);
	if (key.empty()) return out;
	// 1. fonts added with AddFontResource(Ex): GDI family names, then full / PostScript names
	forEachPrivateFile([&](PrivateFile &pf) {
		for (auto &f : pf.faces)
			if (std::find(f->families.begin(), f->families.end(), key) != f->families.end()) out.push_back(f);
	});
	if (!out.empty()) return out;
	forEachPrivateFile([&](PrivateFile &pf) {
		for (auto &f : pf.faces)
			if (out.empty() && std::find(f->fullNames.begin(), f->fullNames.end(), key) != f->fullNames.end())
				out.push_back(f);
	});
	if (!out.empty()) return out;
	// 2. installed families, then full / PostScript names
	out = systemFamilyFaces(key);
	if (!out.empty()) return out;
	if (FacePtr f = systemFaceByName(name, key)) out.push_back(f);
	return out;
}

bool isKoreanFaceName(const std::string &key)
{
	static const char *const names[] = { "gulim", "gulimche", "dotum", "dotumche", "batang", "batangche", "gungsuh",
		"gungsuhche", "malgun gothic", "\xea\xb5\xb4\xeb\xa6\xbc" /* 굴림 */, "\xeb\x8f\x8b\xec\x9b\x80" /* 돋움 */,
		"\xeb\xb0\x94\xed\x83\x95" /* 바탕 */, "\xea\xb6\x81\xec\x84\x9c" /* 궁서 */ };
	for (const char *n : names)
		if (key == n) return true;
	return false;
}

// Windows' HKLM\...\FontSubstitutes entries that matter here (+ the mac stand-ins: the raster
// fonts MS Sans Serif / MS Serif do not exist here).
struct Subst { const char *from, *to; };
const Subst *substitute(const std::string &key)
{
	static const Subst subs[] = {
		{ "MS Shell Dlg", "Microsoft Sans Serif" }, { "MS Shell Dlg 2", "Tahoma" }, { "Helv", "MS Sans Serif" },
		{ "Helvetica", "Arial" }, { "Times", "Times New Roman" }, { "Tms Rmn", "MS Serif" },
		{ "MS Sans Serif", "Microsoft Sans Serif" }, { "Courier", "Courier New" } };
	for (const Subst &s : subs)
		if (key == lower(s.from)) return &s;
	return nullptr;
}

struct Resolved
{
	std::vector<FacePtr> faces;
	std::string how;     // trace: "private", "system", "substitute", "fallback"
	std::string alias;   // substitutes: the FontSubstitutes name, which GetTextFace reports
};

Resolved resolveFaces(const std::string &name, int charset)
{
	Resolved r;
	std::string key = lower(name);
	r.faces = lookupName(name);
	if (!r.faces.empty()) { r.how = r.faces[0]->privateFont ? "private" : "system"; return r; }
	if (const Subst *s = substitute(key))
	{
		r.faces = lookupName(s->to);
		if (r.faces.empty())
			if (const Subst *s2 = substitute(lower(s->to))) r.faces = lookupName(s2->to);   // Helv -> MS Sans Serif -> ...
		if (r.faces.empty() && !strcmp(s->to, "Microsoft Sans Serif")) r.faces = lookupName("Tahoma");
		if (!r.faces.empty())
		{
			r.how = "substitute";
			r.alias = s->from;
			return r;
		}
	}
	r.how = "fallback";
	if (charset == HANGEUL_CHARSET || isKoreanFaceName(key))
	{
		r.faces = lookupName("Gulim");
		if (r.faces.empty()) r.faces = lookupName("Apple SD Gothic Neo");
		if (!r.faces.empty()) return r;
	}
	r.faces = lookupName("Arial");
	if (r.faces.empty()) r.faces = lookupName("Helvetica");
	return r;
}

// GDI picks the face of the family nearest to the requested weight and slant.
FacePtr pickFace(const std::vector<FacePtr> &faces, int weight, bool italic)
{
	FacePtr best;
	int bestScore = 0;
	for (auto &f : faces)
	{
		int score = std::abs((int)f->weightClass - weight) + (f->italic != italic ? 10000 : 0);
		if (!best || score < bestScore || (score == bestScore && f->weightClass < best->weightClass))
		{
			best = f;
			bestScore = score;
		}
	}
	return best;
}

// ================================================================================================
// GDI objects
// ================================================================================================
enum Kind { KIND_DC = 1, KIND_BITMAP, KIND_FONT, KIND_BRUSH, KIND_REGION };
const uint32_t kMagic = 0x4C544744;   // 'LTGD'

struct GdiObj
{
	uint32_t magic = kMagic;
	Kind kind;
	bool stock = false;
	explicit GdiObj(Kind k) : kind(k) {}
	virtual ~GdiObj() { magic = 0; }
};

struct Bitmap : GdiObj
{
	int w = 1, h = 1, bpp = 32, pitch = 4;
	bool topDown = true;
	uint8_t *bits = nullptr;
	Bitmap() : GdiObj(KIND_BITMAP) {}
	~Bitmap() override { free(bits); }
};

struct Glyph
{
	CTFontRef font = nullptr;   // not retained: the Font's ct or one of its fallbacks
	CGGlyph glyph = 0;
	int advance = 0;            // pixels, without charExtra
	bool ink = false;           // outline not empty
	int x0 = 0, x1 = 0, y0 = 0, y1 = 0;   // pixel box of the outline (y up, relative to pen/baseline)
	CGPathRef path = nullptr;   // in pixels, y up, origin at pen/baseline (retained)
	// The black box: the pixels TextOut sets (GGO_METRICS / ABC widths / the path box). Bi-level
	// fonts: the box of the glyph's scan-converted pixels, which are kept in mask (mw x mh, rows
	// top-down from by1); grey fonts: the outline box x0..y1. Filled on first use (glyphBlackBox).
	bool boxed = false;
	bool black = false;         // the glyph sets pixels
	int bx0 = 0, bx1 = 0, by0 = 0, by1 = 0;
	int mw = 0, mh = 0;
	std::vector<uint8_t> mask;
	// grey fonts: the glyph's GGO_GRAY4 levels (0..16) over the outline box x0..x1 x y0..y1, rows
	// top-down from y1; filled on first use (glyphGrey)
	bool greyed = false;
	std::vector<uint8_t> levels;
	// drawn from the font's embedded bitmap (Font::strike): mask / black box / advance are the
	// bitmap's, set by glyphInfo; x0..y1 and path stay the outline's (BeginPath text uses outlines)
	bool sbit = false;
};

struct Font : GdiObj
{
	LOGFONTW lf;
	std::string requestedFace;
	std::string alias;          // GetTextFace of a FontSubstitutes name: that name (as GDI, Wine)
	FacePtr face;
	CTFontRef ct = nullptr;
	int ppem = 12;
	double xScale = 1.0;        // lfWidth
	double shear = 0.0;         // simulated italic
	bool fakeBold = false, fakeItalic = false;
	bool antialias = true;
	bool useHdmx = true;
	int strike = -1;            // face->strikes index of the embedded bitmaps used at this size
	int serial = 0;             // trace: creation number
	int traced = 0;             // trace level 2: strings logged so far
	int ascent = 0, descent = 0, height = 0, internalLeading = 0, externalLeading = 0;
	int aveCharWidth = 0, maxCharWidth = 0;
	int ulPos = 0, ulThick = 1, stPos = 0, stThick = 1;
	std::unordered_map<uint32_t, Glyph> glyphs;
	std::vector<CTFontRef> fallbacks;

	Font() : GdiObj(KIND_FONT) { memset(&lf, 0, sizeof(lf)); }
	~Font() override
	{
		for (auto &g : glyphs)
			if (g.second.path) CGPathRelease(g.second.path);
		for (CTFontRef f : fallbacks) CFRelease(f);
		if (ct) CFRelease(ct);
	}
};

struct Brush : GdiObj
{
	COLORREF color = 0;
	bool null = false;
	Brush() : GdiObj(KIND_BRUSH) {}
};

struct Region : GdiObj
{
	RECT box;
	Region() : GdiObj(KIND_REGION) { memset(&box, 0, sizeof(box)); }
};

struct DC : GdiObj
{
	Bitmap *bmp;
	Font *font;
	Brush *brush;
	COLORREF text = 0, bk = 0xFFFFFF;
	int bkMode = OPAQUE;
	int charExtra = 0;
	int mapMode = MM_TEXT;
	bool inPath = false, pathValid = false;
	RECT pathBox;   // ink box of the TextOut glyphs drawn while a path was open
	DC();
};

Bitmap *stockBitmap()
{
	static Bitmap *b = [] {
		Bitmap *x = new Bitmap;
		x->stock = true;
		x->bits = (uint8_t *)calloc(1, 4);
		return x;
	}();
	return b;
}

Brush *stockBrush(int i)
{
	static Brush *white = nullptr, *black = nullptr, *nul = nullptr;
	if (!white)
	{
		white = new Brush; white->stock = true; white->color = 0xFFFFFF;
		black = new Brush; black->stock = true; black->color = 0;
		nul = new Brush; nul->stock = true; nul->null = true;
	}
	return i == WHITE_BRUSH ? white : i == BLACK_BRUSH ? black : nul;
}

Font *makeFont(const LOGFONTW &lf);
Glyph &glyphInfo(Font *f, uint32_t cp);
void glyphBlackBox(Font *f, Glyph &g);
void glyphGrey(Font *f, Glyph &g);

Font *makeStockFont(int height, int width, int weight, const char *face)
{
	LOGFONTW lf;
	memset(&lf, 0, sizeof(lf));
	lf.lfHeight = height;
	lf.lfWidth = width;
	lf.lfWeight = weight;
	for (int i = 0; face[i] && i < LF_FACESIZE - 1; ++i) lf.lfFaceName[i] = (WCHAR)face[i];
	Font *x = makeFont(lf);
	x->stock = true;
	return x;
}

// SYSTEM_FONT, also every new DC's font. On Windows it is the raster font "System" (VGASYS.FON:
// tmHeight 16 = ascent 13 + descent 3, tmAveCharWidth 7, bold); raster fonts do not exist here, so
// this is a TrueType stand-in: GetObject(SYSTEM_FONT)'s LOGFONT (height 16, width 7, FW_BOLD,
// "System"), which the face mapper gives Arial (Bold) with the same height, ascent, descent and
// average width; GetTextFace reports "System". Nothing in the engine or the game draws or measures
// with it (every DC gets a font selected first).
Font *stockFont()
{
	static Font *f = [] {
		Font *x = makeStockFont(16, 7, FW_BOLD, "System");
		x->alias = "System";
		return x;
	}();
	return f;
}

// DEFAULT_GUI_FONT: "MS Shell Dlg" 8 pt (lfHeight -11 at 96 dpi), which FontSubstitutes maps to
// Microsoft Sans Serif (Tahoma is "MS Shell Dlg 2"); resolveFaces applies the same substitution.
Font *guiFont()
{
	static Font *f = makeStockFont(-11, 0, FW_NORMAL, "MS Shell Dlg");
	return f;
}

DC::DC() : GdiObj(KIND_DC), bmp(stockBitmap()), font(nullptr), brush(stockBrush(WHITE_BRUSH)) {}

template <class T> T *as(void *h, Kind k)
{
	GdiObj *o = (GdiObj *)h;
	if (!o || o->magic != kMagic || o->kind != k) return nullptr;
	return static_cast<T *>(o);
}

DC *asDC(HDC h) { return as<DC>((void *)h, KIND_DC); }

Font *dcFont(DC *dc) { return dc && dc->font ? dc->font : stockFont(); }

// glyph of a code point in a font; 0 if missing
CGGlyph glyphFor(CTFontRef f, uint32_t cp)
{
	UniChar u[2];
	CGGlyph g[2] = { 0, 0 };
	CFIndex n = 1;
	if (cp >= 0x10000)
	{
		cp -= 0x10000;
		u[0] = (UniChar)(0xD800 + (cp >> 10));
		u[1] = (UniChar)(0xDC00 + (cp & 0x3FF));
		n = 2;
	}
	else
		u[0] = (UniChar)cp;
	if (!CTFontGetGlyphsForCharacters(f, u, g, n)) return 0;
	return g[0];
}

// ================================================================================================
// font creation: GDI's size, metrics and style rules
// ================================================================================================
// lfHeight -> ppem (+ VDMX yMax/yMin when a record applies); Wine's load_VDMX + calc_ppem_for_height
int selectPpem(const Face &f, int height, int *vdmxMax, int *vdmxMin)
{
	*vdmxMax = *vdmxMin = INT32_MIN;
	if (height == 0) height = 16;
	if (f.hasVdmx)
	{
		if (height > 0)
		{
			for (size_t i = 0; i < f.vdmx.size(); ++i)
			{
				const VdmxRec &r = f.vdmx[i];
				int h = r.yMax - r.yMin;
				if (h == height)
				{
					*vdmxMax = r.yMax; *vdmxMin = r.yMin;
					return r.ppem;
				}
				if (h > height)
				{
					if (i == 0) break;
					const VdmxRec &p = f.vdmx[i - 1];
					*vdmxMax = p.yMax; *vdmxMin = p.yMin;
					return p.ppem;
				}
			}
		}
		else
		{
			int ppem = -height;
			if (ppem >= f.vdmxStart && ppem <= f.vdmxEnd)
				for (const VdmxRec &r : f.vdmx)
				{
					if (r.ppem > ppem) break;
					if (r.ppem == ppem)
					{
						*vdmxMax = r.yMax; *vdmxMin = r.yMin;
						return ppem;
					}
				}
		}
	}
	if (height < 0) return std::min(-height, 16384);
	int den = (int)f.winAsc + (int)f.winDesc;
	if (den == 0) den = f.hAsc - f.hDesc;
	int ppem = mulDiv(f.upem, height, den > 0 ? den : f.upem);
	return std::max(1, std::min(ppem, 16384));
}

CTFontRef createSizedFont(const Face &face, int ppem)
{
	return CTFontCreateWithFontDescriptor(face.desc, (CGFloat)ppem, NULL);
}

Font *makeFont(const LOGFONTW &lf)
{
	Font *font = new Font;
	font->lf = lf;
	int n = 0;
	while (n < LF_FACESIZE && lf.lfFaceName[n]) ++n;
	font->requestedFace = utf16ToUtf8((const uint16_t *)lf.lfFaceName, (size_t)n);

	std::lock_guard<std::recursive_mutex> g(gdiLock());
	Resolved res = resolveFaces(font->requestedFace, lf.lfCharSet);
	int weight = lf.lfWeight ? (int)lf.lfWeight : FW_NORMAL;
	FacePtr face = pickFace(res.faces, weight, lf.lfItalic != 0);
	if (!face)
	{
		if (traceOn()) fprintf(stderr, "gdi: CreateFont '%s': no font\n", font->requestedFace.c_str());
		return font;   // ct == NULL: TextOut / metrics fail like a broken font
	}
	font->face = face;
	font->alias = res.alias;
	font->fakeBold = weight > 550 && !face->bold;
	font->fakeItalic = lf.lfItalic && !face->italic;
	font->shear = font->fakeItalic ? 0.25 : 0.0;

	int vMax, vMin;
	font->ppem = selectPpem(*face, (int)lf.lfHeight, &vMax, &vMin);
	const int64_t scale = ftDivFix((int64_t)font->ppem << 6, face->upem);   // FreeType y_scale (= x_scale)
	int winAsc = face->winAsc, winDesc = face->winDesc;
	if (!face->hasOS2 || winAsc + winDesc == 0)
	{
		winAsc = face->hAsc;
		winDesc = -face->hDesc;
	}
	if (vMax != INT32_MIN)
	{
		font->ascent = vMax;
		font->descent = -vMin;
		font->internalLeading = font->ascent + font->descent - font->ppem;
	}
	else
	{
		font->ascent = ftRound26_6(ftMulFix(winAsc, scale));
		font->descent = ftRound26_6(ftMulFix(winDesc, scale));
		font->internalLeading = ftRound26_6(ftMulFix(winAsc + winDesc - face->upem, scale));
	}
	font->height = font->ascent + font->descent;
	font->externalLeading = std::max(0, ftRound26_6(ftMulFix(face->hGap - ((winAsc + winDesc) - (face->hAsc - face->hDesc)), scale)));
	font->ct = createSizedFont(*face, font->ppem);
	int ave = face->hasOS2 && face->xAvg > 0 ? ftRound26_6(ftMulFix(face->xAvg, scale)) : 0;
	if (ave <= 0 && font->ct)
		ave = ftRound26_6(ftMulFix(face->advanceUnits(glyphFor(font->ct, 'x')), scale));   // no OS/2 average
	ave = std::max(1, ave);
	int maxw = std::max(1, ftRound26_6(ftMulFix(face->bbox[2] - face->bbox[0], scale)));
	if (lf.lfWidth != 0)
	{
		// lfWidth = wanted average character width: scale x by it over the natural average. An
		// lfWidth equal to the natural average (GUIEditCtrl::SetFont / SetScale(1.0) ask for
		// SysFont::width()) is no horizontal scale: same font, hdmx advances included.
		font->xScale = (double)std::abs((int)lf.lfWidth) / (double)ave;
		font->useHdmx = font->xScale == 1.0;
		ave = (int)floor(ave * font->xScale + 0.5);
		maxw = (int)floor(maxw * font->xScale + 0.5);
	}
	font->aveCharWidth = ave;
	font->maxCharWidth = maxw;
	// a simulated italic shears the hinted outline; the advances stay the upright ones (hdmx too)
	// underline / strikeout (GDI's otmsUnderscore*, otmsStrikeout*)
	font->ulPos = ftRound26_6(ftMulFix(face->ulPos, scale));
	font->ulThick = std::max(1, ftRound26_6(ftMulFix(face->ulThick, scale)));
	font->stPos = face->strikePos ? ftRound26_6(ftMulFix(face->strikePos, scale)) : font->ascent / 3;
	font->stThick = std::max(1, face->strikeSize ? ftRound26_6(ftMulFix(face->strikeSize, scale)) : font->ulThick);

	// antialiasing: GDI's grey rasteriser follows the gasp table (GASP_DOGRAY = 2)
	if (lf.lfQuality == NONANTIALIASED_QUALITY)
		font->antialias = false;
	else
		font->antialias = !face->hasGasp || (face->gaspFlags(font->ppem) & 0x2) != 0;
	// embedded bitmaps at this size (bi-level whatever the quality; see loadSbits)
	if (face->hasSbits && font->ct && font->xScale == 1.0 && !font->fakeItalic && !lf.lfEscapement && !lf.lfOrientation)
	{
		if (!face->sbitsLoaded) loadSbits(*face, font->ct);
		for (size_t i = 0; i < face->strikes.size(); ++i)
			if (face->strikes[i].ppem == font->ppem) font->strike = (int)i;
	}
	// native port: the printable ASCII glyphs now, as TextOut would make them (metrics, outline, the
	// bi-level mask or the grey levels): the first string a font drew in a match (a score, a message)
	// built its glyphs and read the face's tables in that frame, up to 20 ms
	const double warmStart = traceOn() ? CFAbsoluteTimeGetCurrent() : 0.0;
	if (font->ct)
		for (uint32_t cp = 0x20; cp < 0x7F; ++cp)
		{
			Glyph &g = glyphInfo(font, cp);
			glyphBlackBox(font, g);
			if (font->antialias && font->strike < 0) glyphGrey(font, g);
		}
	if (traceOn())
		fprintf(stderr, "gdi: font glyphs 0x20..0x7E made in %.2f ms\n", (CFAbsoluteTimeGetCurrent() - warmStart) * 1000.0);

	if (traceOn())
	{
		static int serials = 0;
		font->serial = ++serials;
		// the requested name as the code units the game passed (a CP949 name read as UTF-8 is not text)
		std::string req;
		for (int i = 0; i < n; ++i)
		{
			const unsigned u = (uint16_t)lf.lfFaceName[i];
			char b[8];
			if (u >= 0x20 && u < 0x7F) { b[0] = (char)u; b[1] = 0; }
			else snprintf(b, sizeof(b), "\\u%04X", u);
			req += b;
		}
		fprintf(stderr, "gdi: CreateFont #%d '%s' h=%d w=%d wt=%d it=%d q=%d cs=%d pf=0x%02X -> %s '%s' (%s%s%s) ppem %d "
			"asc %d desc %d ave %d max %d%s%s%s%s%s%s\n", font->serial, req.c_str(), (int)lf.lfHeight, (int)lf.lfWidth,
			(int)lf.lfWeight, lf.lfItalic, lf.lfQuality, lf.lfCharSet, lf.lfPitchAndFamily, res.how.c_str(),
			face->displayFamily.c_str(), face->psName.c_str(), face->hinted ? ", hinted" : "",
			face->hasGasp ? "" : ", no gasp", font->ppem, font->ascent, font->descent, font->aveCharWidth,
			font->maxCharWidth, font->antialias ? " aa" : " bilevel", font->strike >= 0 ? " sbit" : "",
			font->fakeBold ? " fake-bold" : "", font->fakeItalic ? " fake-italic" : "", vMax != INT32_MIN ? " vdmx" : "",
			font->xScale != 1.0 ? " xscale" : "");
	}
	return font;
}

// ================================================================================================
// glyphs
// ================================================================================================
bool needsFontLinking(uint32_t cp) { return cp >= 0x100; }

Glyph &glyphInfo(Font *f, uint32_t cp)
{
	auto it = f->glyphs.find(cp);
	if (it != f->glyphs.end()) return it->second;
	Glyph gi;
	gi.font = f->ct;
	gi.glyph = glyphFor(f->ct, cp);
	bool linked = false;
	if (!gi.glyph && needsFontLinking(cp))
	{
		// GDI font linking: CoreText's fallback font for the character, at the same size
		UniChar u[2];
		CFIndex n = 1;
		if (cp >= 0x10000)
		{
			u[0] = (UniChar)(0xD800 + ((cp - 0x10000) >> 10));
			u[1] = (UniChar)(0xDC00 + ((cp - 0x10000) & 0x3FF));
			n = 2;
		}
		else
			u[0] = (UniChar)cp;
		CFStringRef s = CFStringCreateWithCharacters(NULL, u, n);
		CTFontRef fb = CTFontCreateForString(f->ct, s, CFRangeMake(0, n));
		CFRelease(s);
		if (fb)
		{
			CGGlyph g = glyphFor(fb, cp);
			if (g && !CFEqual(fb, f->ct))
			{
				f->fallbacks.push_back(fb);
				gi.font = fb;
				gi.glyph = g;
				linked = true;
			}
			else
				CFRelease(fb);
		}
	}
	// advance: hdmx / rounded linear advance of the face; linked glyphs: their font's advance
	if (linked)
	{
		CGSize adv = CGSizeZero;
		CTFontGetAdvancesForGlyphs(gi.font, kCTFontOrientationHorizontal, &gi.glyph, &adv, 1);
		gi.advance = (int)floor(adv.width * f->xScale + 0.5);
	}
	else
	{
		const Face &face = *f->face;
		auto h = f->useHdmx ? face.hdmx.find(f->ppem) : face.hdmx.end();
		if (h != face.hdmx.end() && gi.glyph < h->second.size())
			gi.advance = h->second[gi.glyph];
		else if (f->xScale == 1.0)
			gi.advance = ftRound26_6(ftMulFix(face.advanceUnits(gi.glyph), ftDivFix((int64_t)f->ppem << 6, face.upem)));
		else
			gi.advance = (int)floor((double)face.advanceUnits(gi.glyph) * f->ppem / face.upem * f->xScale + 0.5);
	}
	if (f->fakeBold) gi.advance += 1;
	// outline in pixels (y up), with lfWidth scaling and the italic shear
	CGAffineTransform xf = CGAffineTransformMake(f->xScale, 0, f->shear, 1, 0, 0);
	gi.path = CTFontCreatePathForGlyph(gi.font, gi.glyph, &xf);
	if (gi.path && !CGPathIsEmpty(gi.path))
	{
		CGRect r = CGPathGetPathBoundingBox(gi.path);
		if (!CGRectIsEmpty(r) && r.size.width > 0 && r.size.height > 0)
		{
			gi.ink = true;
			gi.x0 = (int)floor(r.origin.x);
			gi.x1 = (int)ceil(r.origin.x + r.size.width);
			gi.y0 = (int)floor(r.origin.y);
			gi.y1 = (int)ceil(r.origin.y + r.size.height);
			if (gi.x1 <= gi.x0) gi.x1 = gi.x0 + 1;
			if (gi.y1 <= gi.y0) gi.y1 = gi.y0 + 1;
			if (f->fakeBold) gi.x1 += 1;
		}
	}
	// the embedded bitmap of the glyph, when the font uses a strike and the glyph is in it
	SbitImage sb;
	if (!linked && f->strike >= 0 && f->face->sbit &&
		readSbit(*f->face->sbit, f->face->strikes[(size_t)f->strike], gi.glyph, sb))
	{
		gi.sbit = true;
		gi.boxed = true;
		gi.advance = sb.adv + (f->fakeBold ? 1 : 0);
		gi.black = sb.w > 0 && sb.h > 0;
		if (gi.black)
		{
			gi.mw = sb.w + (f->fakeBold ? 1 : 0);
			gi.mh = sb.h;
			gi.bx0 = sb.bx; gi.bx1 = sb.bx + gi.mw;
			gi.by1 = sb.by; gi.by0 = sb.by - sb.h;
			gi.mask.assign((size_t)gi.mw * gi.mh, 0);
			for (int r = 0; r < sb.h; ++r)
				for (int c = 0; c < sb.w; ++c)
					if (sb.bits[(size_t)r * sb.w + c])
					{
						gi.mask[(size_t)r * gi.mw + c] = 255;
						if (f->fakeBold) gi.mask[(size_t)r * gi.mw + c + 1] = 255;   // overstrike 1 px right
					}
		}
	}
	return f->glyphs.emplace(cp, gi).first->second;
}

// UTF-16 -> code points (one per character as GDI counts them: a surrogate pair is one glyph)
std::vector<uint32_t> codePoints(const wchar_t *s, int n)
{
	std::vector<uint32_t> out;
	out.reserve((size_t)n);
	for (int i = 0; i < n; ++i)
	{
		uint32_t c = (uint16_t)s[i];
		if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && (uint16_t)s[i + 1] >= 0xDC00 && (uint16_t)s[i + 1] < 0xE000)
		{
			c = 0x10000 + ((c - 0xD800) << 10) + ((uint16_t)s[i + 1] - 0xDC00);
			++i;
		}
		out.push_back(c);
	}
	return out;
}

struct Placed { Glyph *g; int pen; };

// glyph positions of a string from x; returns the extent (advances + character extra)
int layout(Font *f, int charExtra, const wchar_t *s, int n, int x, std::vector<Placed> *out)
{
	int pen = x;
	for (uint32_t cp : codePoints(s, n))
	{
		Glyph &g = glyphInfo(f, cp);
		if (out) out->push_back({ &g, pen });
		pen += g.advance + charExtra;
	}
	return pen - x;
}

// ================================================================================================
// pixels
// ================================================================================================
void readPixel(const Bitmap *b, const uint8_t *p, uint8_t &r, uint8_t &g, uint8_t &bl)
{
	if (b->bpp == 16)
	{
		uint16_t v = (uint16_t)(p[0] | (p[1] << 8));
		uint8_t r5 = (v >> 10) & 31, g5 = (v >> 5) & 31, b5 = v & 31;
		r = (uint8_t)((r5 << 3) | (r5 >> 2));
		g = (uint8_t)((g5 << 3) | (g5 >> 2));
		bl = (uint8_t)((b5 << 3) | (b5 >> 2));
	}
	else
	{
		bl = p[0]; g = p[1]; r = p[2];
	}
}

void writePixel(const Bitmap *b, uint8_t *p, uint8_t r, uint8_t g, uint8_t bl)
{
	if (b->bpp == 16)
	{
		uint16_t v = (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (bl >> 3));   // X1R5G5B5
		p[0] = (uint8_t)(v & 0xFF);
		p[1] = (uint8_t)(v >> 8);
	}
	else
	{
		p[0] = bl; p[1] = g; p[2] = r;
	}
}

void putPixel(Bitmap *b, int x, int y, COLORREF c, int a /* 0..255 */)
{
	if (x < 0 || y < 0 || x >= b->w || y >= b->h || a <= 0) return;
	int row = b->topDown ? y : (b->h - 1 - y);
	uint8_t *p = b->bits + (size_t)row * b->pitch + (size_t)x * (b->bpp / 8);
	uint8_t r = GetRValue(c), g = GetGValue(c), bl = GetBValue(c);
	if (a >= 255)
	{
		writePixel(b, p, r, g, bl);
		return;
	}
	uint8_t dr, dg, db;
	readPixel(b, p, dr, dg, db);
	writePixel(b, p, (uint8_t)((dr * (255 - a) + r * a + 127) / 255), (uint8_t)((dg * (255 - a) + g * a + 127) / 255),
		(uint8_t)((db * (255 - a) + bl * a + 127) / 255));
}

// ---- grey text: GDI's ANTIALIASED_QUALITY blending ---------------------------------------------
// GDI does not blend a grey glyph's coverage linearly. TextOut draws the glyph's GGO_GRAY4 levels
// (0..16, glyphGrey): level <= 1 leaves the pixel, 16 sets the text colour, and a level in between
// moves every colour component from the destination towards the text through a fixed intensity ramp:
// white text on black gives ramp[level] (level 8, half the sub-pixels, is 0xbd = 74 %, not 50 %).
// The ramp and the arithmetic are Wine's dibdrv (win32u/dibdrv/graphics.c get_range,
// primitives.c aa_color, draw_glyph_*); Wine's gdi32/tests/dib.c draw_text_2 checks on Windows, at
// 24 and 32 bpp, that ExtTextOut with ANTIALIASED_QUALITY gives exactly GetGlyphOutline(GGO_GRAY4)
// drawn this way (no broken / todo). The engine draws its text white on black and takes a colour
// channel as the alpha (string_texture_mgr.cpp, cuivectorfont.cpp), so the ramp is the text's alpha.
// 16 bpp DIBs (text_mgr.cpp) use the same arithmetic, as Wine's draw_glyph_555 (the Windows test
// leaves 16 bpp out).
const uint8_t kGreyRamp[17] = { 0, 0x4d, 0x68, 0x7c, 0x8c, 0x9a, 0xa7, 0xb2, 0xbd, 0xc7, 0xd0, 0xd9, 0xe1, 0xe9, 0xf0, 0xf8, 0xff };

struct GreyRange { uint8_t lo[3], hi[3]; };   // per component r, g, b

// the 17 levels' component ranges for a text colour (get_aa_ranges)
void greyRanges(COLORREF text, GreyRange out[17])
{
	const int comp[3] = { GetRValue(text), GetGValue(text), GetBValue(text) };
	for (int level = 0; level < 17; ++level)
		for (int i = 0; i < 3; ++i)
		{
			out[level].lo[i] = (uint8_t)(kGreyRamp[level] * comp[i] / 0xff);
			out[level].hi[i] = (uint8_t)(kGreyRamp[16 - level] + (0xff - kGreyRamp[16 - level]) * comp[i] / 0xff);
		}
}

// one component (aa_color)
uint8_t greyComponent(int dst, int text, int lo, int hi)
{
	if (dst == text) return (uint8_t)dst;
	if (dst > text) return (uint8_t)(text + (dst - text) * (hi - text) / (0xff - text));
	return (uint8_t)(text - (text - dst) * (text - lo) / text);
}

// a pixel of a grey glyph at level 2..15; text: the text colour as the DIB stores it (16 bpp: the
// 5-bit components widened back to 8 bits, as GDI's pixel_to_colorref)
void greyPixel(Bitmap *b, int x, int y, COLORREF text, const GreyRange &rg)
{
	if (x < 0 || y < 0 || x >= b->w || y >= b->h) return;
	int row = b->topDown ? y : (b->h - 1 - y);
	uint8_t *p = b->bits + (size_t)row * b->pitch + (size_t)x * (b->bpp / 8);
	uint8_t dr, dg, db;
	readPixel(b, p, dr, dg, db);
	writePixel(b, p, greyComponent(dr, GetRValue(text), rg.lo[0], rg.hi[0]), greyComponent(dg, GetGValue(text), rg.lo[1], rg.hi[1]),
		greyComponent(db, GetBValue(text), rg.lo[2], rg.hi[2]));
}

void fillSolid(Bitmap *b, int l, int t, int r, int bot, COLORREF c)
{
	l = std::max(l, 0); t = std::max(t, 0);
	r = std::min(r, b->w); bot = std::min(bot, b->h);
	for (int y = t; y < bot; ++y)
		for (int x = l; x < r; ++x)
			putPixel(b, x, y, c, 255);
}

// ---- bi-level scan conversion -----------------------------------------------------------------
// The TrueType rasterizer's rule for bi-level glyphs: a pixel is set when its centre lies inside
// the outline (non-zero winding, centres on the outline count as inside), plus dropout control: a
// span between two outline crossings of a row or column that contains no pixel centre sets the
// pixel nearest to its middle (thin strokes do not vanish; SCANTYPE 4 'smart' rule without the stub
// test). CoreGraphics' own aliased fill sets every pixel the shape touches instead, which makes
// every stem and the descenders a pixel wider/longer than GDI draws them.
struct ScanEdge { double x0, y0, x1, y1; };

struct Flattener
{
	std::vector<ScanEdge> *edges;
	CGAffineTransform t;
	CGPoint start = CGPointZero, cur = CGPointZero;
	bool open = false;

	void line(CGPoint a, CGPoint b)
	{
		if (a.x != b.x || a.y != b.y) edges->push_back({ a.x, a.y, b.x, b.y });
	}
	void close()
	{
		if (open) line(cur, start);
		open = false;
	}
	void element(const CGPathElement *e)
	{
		auto P = [&](int i) { return CGPointApplyAffineTransform(e->points[i], t); };
		switch (e->type)
		{
		case kCGPathElementMoveToPoint:
			close();
			start = cur = P(0);
			open = true;
			break;
		case kCGPathElementAddLineToPoint:
		{
			CGPoint p = P(0);
			line(cur, p);
			cur = p;
			break;
		}
		case kCGPathElementAddQuadCurveToPoint:
		case kCGPathElementAddCurveToPoint:
		{
			const bool cubic = e->type == kCGPathElementAddCurveToPoint;
			CGPoint p0 = cur, p1 = P(0), p2 = P(1), p3 = cubic ? P(2) : p2;
			double len = hypot(p1.x - p0.x, p1.y - p0.y) + hypot(p2.x - p1.x, p2.y - p1.y) +
				(cubic ? hypot(p3.x - p2.x, p3.y - p2.y) : 0.0);
			int n = std::max(1, std::min(64, (int)ceil(len * 4.0)));   // segments of <= 1/4 px
			CGPoint prev = p0;
			for (int i = 1; i <= n; ++i)
			{
				double s = (double)i / n, u = 1.0 - s;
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
				line(prev, q);
				prev = q;
			}
			cur = cubic ? p3 : p2;
			break;
		}
		case kCGPathElementCloseSubpath:
			close();
			cur = start;
			break;
		}
	}
	static void apply(void *info, const CGPathElement *e) { static_cast<Flattener *>(info)->element(e); }
};

// The edges that cross each scan line (row centres for rows, column centres for columns), so a
// line only looks at its own edges: [line] -> edge indices.
void bucketEdges(const std::vector<ScanEdge> &edges, bool rows, int lines, std::vector<std::vector<uint32_t>> &buckets)
{
	buckets.assign((size_t)lines, std::vector<uint32_t>());
	for (size_t i = 0; i < edges.size(); ++i)
	{
		const ScanEdge &e = edges[i];
		const double a0 = rows ? e.y0 : e.x0, a1 = rows ? e.y1 : e.x1;
		if (a0 == a1) continue;
		const double lo = std::min(a0, a1), hi = std::max(a0, a1);
		// lines whose centre l + 0.5 lies in [lo, hi): half-open, a shared vertex counts once
		const int first = std::max(0, (int)ceil(lo - 0.5)), last = std::min(lines - 1, (int)ceil(hi - 0.5) - 1);
		for (int l = first; l <= last; ++l) buckets[(size_t)l].push_back((uint32_t)i);
	}
}

// crossings of the line coord = c (rows: y, columns: x) with its edges, as (position, winding) pairs
void crossings(const std::vector<ScanEdge> &edges, const std::vector<uint32_t> &which, bool rows, double c,
	std::vector<std::pair<double, int>> &out)
{
	out.clear();
	for (uint32_t i : which)
	{
		const ScanEdge &e = edges[i];
		const double a0 = rows ? e.y0 : e.x0, a1 = rows ? e.y1 : e.x1;   // across the scan line
		const double b0 = rows ? e.x0 : e.y0, b1 = rows ? e.x1 : e.y1;   // along it
		out.push_back({ b0 + (c - a0) * (b1 - b0) / (a1 - a0), a1 > a0 ? 1 : -1 });
	}
	std::sort(out.begin(), out.end());
}

// edges in buffer pixel coordinates (x right, y down; pixel (c, r) covers [c, c+1) x [r, r+1));
// dropout = false: only the pixel-centre rule (the 4 x 4 sub-pixels of glyphGrey)
void scanConvert(const std::vector<ScanEdge> &edges, int W, int H, std::vector<uint8_t> &cov, bool dropout = true)
{
	std::vector<std::pair<double, int>> xs;
	std::vector<std::vector<uint32_t>> buckets;
	auto spans = [&](bool rows, int line, auto &&set) {
		if (buckets[(size_t)line].empty()) return;
		crossings(edges, buckets[(size_t)line], rows, line + 0.5, xs);
		int wind = 0;
		double from = 0;
		for (auto &x : xs)
		{
			const int before = wind;
			wind += x.second;
			if (before == 0 && wind != 0) from = x.first;
			else if (before != 0 && wind == 0) set(line, from, x.first);
		}
	};
	// rows: every pixel whose centre is inside; dropouts set the middle pixel
	bucketEdges(edges, true, H, buckets);
	for (int r = 0; r < H; ++r)
		spans(true, r, [&](int row, double a, double b) {
			int c0 = (int)ceil(a - 0.5), c1 = (int)floor(b - 0.5);
			if (c0 > c1)
			{
				if (!dropout) return;
				c0 = c1 = (int)floor((a + b) * 0.5);
			}
			for (int c = std::max(c0, 0); c <= std::min(c1, W - 1); ++c) cov[(size_t)row * W + c] = 255;
		});
	if (!dropout) return;
	// columns: only the dropouts (horizontal strokes thinner than a pixel)
	bucketEdges(edges, false, W, buckets);
	for (int c = 0; c < W; ++c)
		spans(false, c, [&](int col, double a, double b) {
			if ((int)ceil(a - 0.5) <= (int)floor(b - 0.5)) return;
			int r = (int)floor((a + b) * 0.5);
			if (r >= 0 && r < H) cov[(size_t)r * W + col] = 255;
		});
}

// The black box of a glyph (Glyph::bx0..by1), on first use. Bi-level fonts: the glyph is scan
// converted on its own, as GDI rasterises every glyph into its glyph cache and TextOut copies those
// bitmaps; the box of the set pixels is what GGO_METRICS / ABC widths report and the pixels are what
// TextOut draws, so the two always agree (the outline's floor/ceil box is up to a pixel wider on each
// side: the pixel-centre rule leaves partly covered edge pixels empty). Grey fonts: CoreGraphics'
// coverage reaches every pixel the outline touches, so the black box is the outline box.
void glyphBlackBox(Font *f, Glyph &g)
{
	if (g.boxed) return;
	g.boxed = true;
	g.black = false;
	if (!g.ink) return;
	if (f->antialias)
	{
		g.black = true;
		g.bx0 = g.x0; g.bx1 = g.x1; g.by0 = g.y0; g.by1 = g.y1;
		return;
	}
	// glyph (gx, gy up) -> buffer (gx - x0, y1 - gy) over the outline box (x1 includes the bold pixel)
	const int W = g.x1 - g.x0, H = g.y1 - g.y0;
	std::vector<ScanEdge> edges;
	for (int k = 0; k < (f->fakeBold ? 2 : 1); ++k)
	{
		Flattener fl;
		fl.edges = &edges;
		fl.t = CGAffineTransformMake(1, 0, 0, -1, (CGFloat)(k - g.x0), (CGFloat)g.y1);
		CGPathApply(g.path, &fl, &Flattener::apply);
		fl.close();
	}
	std::vector<uint8_t> cov((size_t)W * H, 0);
	scanConvert(edges, W, H, cov);
	int c0 = W, c1 = -1, r0 = H, r1 = -1;
	for (int r = 0; r < H; ++r)
		for (int c = 0; c < W; ++c)
			if (cov[(size_t)r * W + c])
			{
				c0 = std::min(c0, c); c1 = std::max(c1, c);
				r0 = std::min(r0, r); r1 = std::max(r1, r);
			}
	if (c1 < 0) return;   // no pixel at this size: drawn and measured like a blank glyph
	g.black = true;
	g.bx0 = g.x0 + c0; g.bx1 = g.x0 + c1 + 1;
	g.by1 = g.y1 - r0; g.by0 = g.y1 - r1 - 1;
	g.mw = c1 - c0 + 1; g.mh = r1 - r0 + 1;
	g.mask.resize((size_t)g.mw * g.mh);
	for (int r = 0; r < g.mh; ++r)
		memcpy(&g.mask[(size_t)r * g.mw], &cov[(size_t)(r0 + r) * W + c0], (size_t)g.mw);
}

// A grey glyph's GGO_GRAY4_BITMAP, the levels TextOut blends with GDI's ramp (greyPixel), on first
// use. GDI's rasteriser makes them by scan converting the outline at 4 x 4 the resolution and
// counting the set sub-pixels of each pixel: level 0..16 (GGO_GRAY2 / 4 / 8 have n * n + 1 levels).
// The sub-pixels follow the pixel-centre rule without dropout control (no sub-pixel stroke of the
// UI's sizes is that thin). Pen positions are whole pixels, so the levels are the glyph's own and
// are kept with it, as in GDI's glyph cache. A simulated bold is the outline twice, 1 px apart.
void glyphGrey(Font *f, Glyph &g)
{
	if (g.greyed) return;
	g.greyed = true;
	if (!g.ink || !g.path) return;
	const int W = g.x1 - g.x0, H = g.y1 - g.y0, S = 4;
	std::vector<ScanEdge> edges;
	for (int k = 0; k < (f->fakeBold ? 2 : 1); ++k)
	{
		Flattener fl;
		fl.edges = &edges;
		// glyph (gx, gy up) -> sub-pixels (S * (gx - x0), S * (y1 - gy))
		fl.t = CGAffineTransformMake(S, 0, 0, -S, (CGFloat)(S * (k - g.x0)), (CGFloat)(S * g.y1));
		CGPathApply(g.path, &fl, &Flattener::apply);
		fl.close();
	}
	std::vector<uint8_t> sub((size_t)W * S * H * S, 0);
	scanConvert(edges, W * S, H * S, sub, false);
	g.levels.assign((size_t)W * H, 0);
	for (int r = 0; r < H * S; ++r)
		for (int c = 0; c < W * S; ++c)
			if (sub[(size_t)r * W * S + c]) ++g.levels[(size_t)(r / S) * W + c / S];
}

BOOL textOut(HDC hdc, int x, int y, const wchar_t *s, int n)
{
	DC *dc = asDC(hdc);
	if (!dc || !s || n < 0) return FALSE;
	Font *f = dcFont(dc);
	if (!f->ct) return FALSE;
	if (n == 0) return TRUE;
	std::lock_guard<std::recursive_mutex> lk(gdiLock());
	if (traceLevel() >= 2 && f->traced < 6 && !dc->inPath)
	{
		++f->traced;
		std::vector<uint16_t> u(s, s + n);
		fprintf(stderr, "gdi: TextOut #%d '%s'\n", f->serial, utf16ToUtf8(u.data(), u.size()).c_str());
	}
	std::vector<Placed> glyphs;
	const int extent = layout(f, dc->charExtra, s, n, x, &glyphs);
	const int baseline = y + f->ascent;

	if (dc->inPath)
	{
		// the region of the glyph outlines (DIB_DC_Mgr::GetTextPathDims takes right / bottom): the
		// black boxes, i.e. the pixels TextOut would set; a path has the outlines also where TextOut
		// draws an embedded bitmap, so such glyphs get the box their outline would have
		for (const Placed &p : glyphs)
		{
			Glyph outline;
			Glyph *g = p.g;
			if (g->sbit)
			{
				outline = *g;   // (path not owned: Font::glyphs releases it)
				outline.sbit = outline.boxed = false;
				outline.mask.clear();
				g = &outline;
			}
			glyphBlackBox(f, *g);
			if (!g->black) continue;
			RECT rc = { p.pen + g->bx0, baseline - g->by1, p.pen + g->bx1, baseline - g->by0 };
			if (!dc->pathValid) dc->pathBox = rc;
			else
			{
				dc->pathBox.left = std::min(dc->pathBox.left, rc.left);
				dc->pathBox.top = std::min(dc->pathBox.top, rc.top);
				dc->pathBox.right = std::max(dc->pathBox.right, rc.right);
				dc->pathBox.bottom = std::max(dc->pathBox.bottom, rc.bottom);
			}
			dc->pathValid = true;
		}
		return TRUE;
	}

	Bitmap *b = dc->bmp;
	if (dc->bkMode == OPAQUE)
		fillSolid(b, x, y, x + extent, y + f->height, dc->bk);

	// a bi-level glyph bitmap (scan converted or embedded) at the glyph's integer position
	auto copyMask = [&](const Placed &p) {
		const Glyph &g = *p.g;
		if (!g.black) return;
		const int ox = p.pen + g.bx0, oy = baseline - g.by1;
		if (ox >= b->w || oy >= b->h || ox + g.mw <= 0 || oy + g.mh <= 0) return;
		for (int r = 0; r < g.mh; ++r)
			for (int c = 0; c < g.mw; ++c)
				if (g.mask[(size_t)r * g.mw + c]) putPixel(b, ox + c, oy + r, dc->text, 255);
	};
	if (!f->antialias)
	{
		// bi-level: every glyph's own scan-converted pixels (glyphBlackBox) or embedded bitmap
		for (const Placed &p : glyphs)
		{
			glyphBlackBox(f, *p.g);
			copyMask(p);
		}
	}
	else
	{
		// grey: GDI's ANTIALIASED_QUALITY text, one glyph after the other: the glyph's GGO_GRAY4
		// levels (glyphGrey) through GDI's intensity ramp (greyPixel); glyphs from an embedded bitmap
		// are copied bi-level
		COLORREF text = dc->text;
		if (b->bpp == 16)
		{
			const int r5 = GetRValue(text) >> 3, g5 = GetGValue(text) >> 3, b5 = GetBValue(text) >> 3;
			text = RGB((r5 << 3) | (r5 >> 2), (g5 << 3) | (g5 >> 2), (b5 << 3) | (b5 >> 2));
		}
		GreyRange ranges[17];
		greyRanges(text, ranges);
		for (const Placed &p : glyphs)
		{
			if (p.g->sbit)
			{
				copyMask(p);
				continue;
			}
			glyphGrey(f, *p.g);
			const Glyph &g = *p.g;
			if (g.levels.empty()) continue;
			const int W = g.x1 - g.x0, H = g.y1 - g.y0, ox = p.pen + g.x0, oy = baseline - g.y1;
			if (ox >= b->w || oy >= b->h || ox + W <= 0 || oy + H <= 0) continue;
			for (int r = 0; r < H; ++r)
				for (int c = 0; c < W; ++c)
				{
					const int level = g.levels[(size_t)r * W + c];
					if (level <= 1) continue;
					if (level >= 16) putPixel(b, ox + c, oy + r, text, 255);
					else greyPixel(b, ox + c, oy + r, text, ranges[level]);
				}
		}
	}
	if (f->lf.lfUnderline)
	{
		int top = baseline - f->ulPos - f->ulThick / 2;
		fillSolid(b, x, top, x + extent, top + f->ulThick, dc->text);
	}
	if (f->lf.lfStrikeOut)
	{
		int top = baseline - f->stPos - f->stThick / 2;
		fillSolid(b, x, top, x + extent, top + f->stThick, dc->text);
	}
	return TRUE;
}

BOOL textExtent(HDC hdc, const wchar_t *s, int n, SIZE *sz)
{
	DC *dc = asDC(hdc);
	Font *f = dcFont(dc);
	if (!sz || !s || !f->ct) return FALSE;
	std::lock_guard<std::recursive_mutex> lk(gdiLock());
	sz->cx = n > 0 ? layout(f, dc ? dc->charExtra : 0, s, n, 0, NULL) : 0;
	sz->cy = f->height;
	return TRUE;
}

template <class TM> void fillMetrics(Font *f, TM *tm)
{
	memset(tm, 0, sizeof(*tm));
	tm->tmHeight = f->height;
	tm->tmAscent = f->ascent;
	tm->tmDescent = f->descent;
	tm->tmInternalLeading = f->internalLeading;
	tm->tmExternalLeading = f->externalLeading;
	tm->tmAveCharWidth = f->aveCharWidth;
	tm->tmMaxCharWidth = f->maxCharWidth;
	tm->tmWeight = f->face ? (f->fakeBold ? FW_BOLD : f->face->weightClass) : FW_NORMAL;
	tm->tmOverhang = 0;
	tm->tmDigitizedAspectX = tm->tmDigitizedAspectY = 96;
	tm->tmItalic = (f->lf.lfItalic || (f->face && f->face->italic)) ? 255 : 0;
	tm->tmUnderlined = f->lf.lfUnderline ? 255 : 0;
	tm->tmStruckOut = f->lf.lfStrikeOut ? 255 : 0;
	// TMPF_FIXED_PITCH (set = variable pitch) | TMPF_VECTOR | TMPF_TRUETYPE
	tm->tmPitchAndFamily = 0x07 | (f->lf.lfPitchAndFamily & 0xF0);
	tm->tmCharSet = f->lf.lfCharSet == DEFAULT_CHARSET ? ANSI_CHARSET : f->lf.lfCharSet;
}

// GDI's character range fields (Windows reports e.g. Arial: first 0x1e, default 0x1f, break 0x20)
void charRange(Font *f, unsigned &first, unsigned &last, unsigned &def, unsigned &brk)
{
	unsigned fc = f->face && f->face->hasOS2 ? f->face->firstChar : 0x20;
	unsigned lc = f->face && f->face->hasOS2 ? f->face->lastChar : 0xFFFF;
	first = fc >= 2 ? fc - 2 : 0;
	def = first + 1;
	brk = fc > 0x20 ? fc : 0x20;
	last = lc;
}

// GGO_METRICS / ABC widths of one character: GDI uses the font's default glyph for characters the
// font lacks (no font linking in GetGlyphOutline); this port shares TextOut's glyph choice.
void glyphMetrics(Font *f, uint32_t cp, GLYPHMETRICS *gm, ABC *abc)
{
	Glyph &g = glyphInfo(f, cp);
	glyphBlackBox(f, g);
	int x0 = 0, x1 = 1, y1 = 0, y0 = 0;
	if (g.black)
	{
		x0 = g.bx0; x1 = g.bx1; y0 = g.by0; y1 = g.by1;
	}
	else
	{
		y0 = -1;   // blank glyph: a 1 x 1 black box at the origin (GDI, Wine)
	}
	if (gm)
	{
		gm->gmBlackBoxX = (UINT)(x1 - x0);
		gm->gmBlackBoxY = (UINT)(y1 - y0);
		gm->gmptGlyphOrigin.x = x0;
		gm->gmptGlyphOrigin.y = g.black ? y1 : 0;
		gm->gmCellIncX = (short)g.advance;
		gm->gmCellIncY = 0;
	}
	if (abc)
	{
		abc->abcA = x0;
		abc->abcB = (UINT)(x1 - x0);
		abc->abcC = g.advance - x0 - (x1 - x0);
	}
}

} // namespace

// =================================================================================================
extern "C" {

HDC ltmac_CreateCompatibleDC(HDC) { return (HDC)(GdiObj *)new DC; }

BOOL ltmac_DeleteDC(HDC h)
{
	DC *dc = asDC(h);
	if (!dc) return FALSE;
	delete dc;
	return TRUE;
}

HGDIOBJ ltmac_SelectObject(HDC h, HGDIOBJ obj)
{
	DC *dc = asDC(h);
	GdiObj *o = (GdiObj *)obj;
	if (!dc || !o || o->magic != kMagic) return NULL;
	GdiObj *prev = nullptr;
	switch (o->kind)
	{
	case KIND_BITMAP: prev = dc->bmp; dc->bmp = static_cast<Bitmap *>(o); break;
	case KIND_FONT:   prev = dcFont(dc); dc->font = static_cast<Font *>(o); break;
	case KIND_BRUSH:  prev = dc->brush; dc->brush = static_cast<Brush *>(o); break;
	default: return NULL;
	}
	return (HGDIOBJ)prev;
}

BOOL ltmac_DeleteObject(HGDIOBJ h)
{
	GdiObj *o = (GdiObj *)h;
	if (!o || o->magic != kMagic || o->kind == KIND_DC) return FALSE;
	if (o->stock) return TRUE;
	std::lock_guard<std::recursive_mutex> lk(gdiLock());
	delete o;
	return TRUE;
}

HGDIOBJ ltmac_GetStockObject(int i)
{
	if (i == WHITE_BRUSH || i == BLACK_BRUSH || i == NULL_BRUSH) return (HGDIOBJ)(GdiObj *)stockBrush(i);
	if (i == SYSTEM_FONT || i == DEFAULT_GUI_FONT)
	{
		std::lock_guard<std::recursive_mutex> lk(gdiLock());
		return (HGDIOBJ)(GdiObj *)(i == SYSTEM_FONT ? stockFont() : guiFont());
	}
	return NULL;
}

HBITMAP ltmac_CreateDIBSection(HDC, const BITMAPINFO *bmi, UINT, void **bits, HANDLE, DWORD)
{
	if (bits) *bits = NULL;
	if (!bmi) return NULL;
	const BITMAPINFOHEADER &h = bmi->bmiHeader;
	if ((h.biBitCount != 16 && h.biBitCount != 24 && h.biBitCount != 32) || h.biWidth <= 0 || h.biHeight == 0)
		return NULL;
	if (h.biCompression != BI_RGB) return NULL;   // 16 bpp BI_RGB = X1R5G5B5
	Bitmap *b = new Bitmap;
	b->w = h.biWidth;
	b->h = h.biHeight < 0 ? -h.biHeight : h.biHeight;
	b->topDown = h.biHeight < 0;
	b->bpp = h.biBitCount;
	b->pitch = ((b->w * b->bpp / 8) + 3) & ~3;
	b->bits = (uint8_t *)calloc((size_t)b->pitch * b->h, 1);
	if (bits) *bits = b->bits;
	return (HBITMAP)(GdiObj *)b;
}

HFONT ltmac_CreateFontIndirectW(const LOGFONTW *lf)
{
	if (!lf) return NULL;
	return (HFONT)(GdiObj *)makeFont(*lf);
}

HFONT ltmac_CreateFontIndirectA(const LOGFONTA *lfa)
{
	if (!lfa) return NULL;
	LOGFONTW lf;
	memcpy(&lf, lfa, offsetof(LOGFONTA, lfFaceName));
	memset(lf.lfFaceName, 0, sizeof(lf.lfFaceName));
	std::wstring face = ansiToWide(lfa->lfFaceName, (int)strnlen(lfa->lfFaceName, LF_FACESIZE));
	for (size_t i = 0; i < face.size() && i < LF_FACESIZE - 1; ++i) lf.lfFaceName[i] = face[i];
	return ltmac_CreateFontIndirectW(&lf);
}

HFONT ltmac_CreateFontW(int h, int w, int esc, int orient, int weight, DWORD italic, DWORD underline, DWORD strike,
	DWORD charset, DWORD outprec, DWORD clipprec, DWORD quality, DWORD pitch, const wchar_t *face)
{
	LOGFONTW lf;
	memset(&lf, 0, sizeof(lf));
	lf.lfHeight = h; lf.lfWidth = w; lf.lfEscapement = esc; lf.lfOrientation = orient; lf.lfWeight = weight;
	lf.lfItalic = (BYTE)italic; lf.lfUnderline = (BYTE)underline; lf.lfStrikeOut = (BYTE)strike;
	lf.lfCharSet = (BYTE)charset; lf.lfOutPrecision = (BYTE)outprec; lf.lfClipPrecision = (BYTE)clipprec;
	lf.lfQuality = (BYTE)quality; lf.lfPitchAndFamily = (BYTE)pitch;
	for (int i = 0; face && face[i] && i < LF_FACESIZE - 1; ++i) lf.lfFaceName[i] = face[i];
	return ltmac_CreateFontIndirectW(&lf);
}

HFONT ltmac_CreateFontA(int h, int w, int esc, int orient, int weight, DWORD italic, DWORD underline, DWORD strike,
	DWORD charset, DWORD outprec, DWORD clipprec, DWORD quality, DWORD pitch, const char *face)
{
	std::wstring wf = face ? ansiToWide(face, -1) : std::wstring();
	return ltmac_CreateFontW(h, w, esc, orient, weight, italic, underline, strike, charset, outprec, clipprec,
		quality, pitch, wf.c_str());
}

// Private fonts: the file is read into memory (FontResMgr deletes its temporary copy of a .rez item
// right after: font_res_mgr.cpp), every face of a collection is registered. GDI reference-counts
// additions of the same file. A path added again with different data - a deleted temporary copy's
// name that GetTempFileName handed out again - is another file: it is added as such, and the earlier
// one stays added (its fonts selectable) without a path. (On Windows an added file is in use and can
// be neither deleted nor replaced, so a path always names the same data there.)
int ltmac_AddFontResourceExA(const char *file, DWORD, void *)
{
	if (!file || !*file) return 0;
	std::string path(file);
	std::replace(path.begin(), path.end(), '\\', '/');
	std::vector<uint8_t> bytes;
	if (FILE *fp = fopen(path.c_str(), "rb"))
	{
		fseek(fp, 0, SEEK_END);
		long len = ftell(fp);
		fseek(fp, 0, SEEK_SET);
		if (len > 0)
		{
			bytes.resize((size_t)len);
			if (fread(bytes.data(), 1, (size_t)len, fp) != (size_t)len) bytes.clear();
		}
		fclose(fp);
	}
	uint64_t hash = 0xcbf29ce484222325ull;   // FNV-1a
	for (uint8_t b : bytes) hash = (hash ^ b) * 0x100000001b3ull;
	std::lock_guard<std::recursive_mutex> lk(gdiLock());
	auto it = privateFiles().find(path);
	if (it != privateFiles().end() && it->second.refs > 0)
	{
		// the same file again (or one that is gone since: the path still names the added font)
		if (bytes.empty() || (it->second.size == bytes.size() && it->second.hash == hash))
		{
			++it->second.refs;
			return (int)it->second.faces.size();
		}
		replacedFiles().push_back(std::move(it->second));
		privateFiles().erase(it);
	}
	if (bytes.empty()) return 0;
	PrivateFile pf;
	pf.size = bytes.size();
	pf.hash = hash;
	CFDataRef data = CFDataCreate(NULL, bytes.data(), (CFIndex)bytes.size());
	CFArrayRef descs = data ? CTFontManagerCreateFontDescriptorsFromData(data) : nullptr;
	if (data) CFRelease(data);
	if (descs)
	{
		for (CFIndex i = 0; i < CFArrayGetCount(descs); ++i)
		{
			CTFontDescriptorRef d = (CTFontDescriptorRef)CFArrayGetValueAtIndex(descs, i);
			CTFontRef f = CTFontCreateWithFontDescriptor(d, 12.0, NULL);
			if (!f) continue;
			pf.faces.push_back(makeFace(f, d, true, path));
			CFRelease(f);
		}
		CFRelease(descs);
	}
	if (pf.faces.empty())
	{
		if (traceOn()) fprintf(stderr, "gdi: AddFontResource '%s': not a font\n", file);
		return 0;
	}
	pf.refs = 1;
	if (traceOn())
		for (auto &f : pf.faces)
			fprintf(stderr, "gdi: AddFontResource '%s': '%s' (%s) weight %d%s\n", file, f->displayFamily.c_str(),
				f->psName.c_str(), f->weightClass, f->italic ? " italic" : "");
	const int n = (int)pf.faces.size();
	privateFiles()[path] = std::move(pf);
	return n;
}

int ltmac_AddFontResourceA(const char *file) { return ltmac_AddFontResourceExA(file, 0, NULL); }

// Fonts already created from a removed file keep working (their face data stays referenced).
BOOL ltmac_RemoveFontResourceExA(const char *file, DWORD, void *)
{
	if (!file) return FALSE;
	std::string path(file);
	std::replace(path.begin(), path.end(), '\\', '/');
	std::lock_guard<std::recursive_mutex> lk(gdiLock());
	auto it = privateFiles().find(path);
	if (it == privateFiles().end() || it->second.refs <= 0) return FALSE;
	if (--it->second.refs == 0) privateFiles().erase(it);
	return TRUE;
}

BOOL ltmac_RemoveFontResourceA(const char *file) { return ltmac_RemoveFontResourceExA(file, 0, NULL); }

COLORREF ltmac_SetTextColor(HDC h, COLORREF c)
{
	DC *dc = asDC(h);
	if (!dc) return CLR_INVALID;
	COLORREF p = dc->text;
	dc->text = c;
	return p;
}

COLORREF ltmac_SetBkColor(HDC h, COLORREF c)
{
	DC *dc = asDC(h);
	if (!dc) return CLR_INVALID;
	COLORREF p = dc->bk;
	dc->bk = c;
	return p;
}

int ltmac_SetBkMode(HDC h, int mode)
{
	DC *dc = asDC(h);
	if (!dc) return 0;
	int p = dc->bkMode;
	dc->bkMode = mode;
	return p;
}

BOOL ltmac_TextOutW(HDC dc, int x, int y, const wchar_t *s, int n) { return textOut(dc, x, y, s, n); }

BOOL ltmac_TextOutA(HDC dc, int x, int y, const char *s, int n)
{
	if (!s) return FALSE;
	std::wstring w = ansiToWide(s, n);
	return textOut(dc, x, y, w.c_str(), (int)w.size());
}

BOOL ltmac_GetTextExtentPoint32W(HDC dc, const wchar_t *s, int n, SIZE *sz) { return textExtent(dc, s, n, sz); }

BOOL ltmac_GetTextExtentPoint32A(HDC dc, const char *s, int n, SIZE *sz)
{
	if (!s) return FALSE;
	std::wstring w = ansiToWide(s, n);
	return textExtent(dc, w.c_str(), (int)w.size(), sz);
}

BOOL ltmac_GetTextMetricsW(HDC h, TEXTMETRICW *tm)
{
	if (!tm) return FALSE;
	Font *f = dcFont(asDC(h));
	if (!f->ct) return FALSE;
	fillMetrics(f, tm);
	unsigned first, last, def, brk;
	charRange(f, first, last, def, brk);
	tm->tmFirstChar = (WCHAR)first;
	tm->tmLastChar = (WCHAR)last;
	tm->tmDefaultChar = (WCHAR)def;
	tm->tmBreakChar = (WCHAR)brk;
	return TRUE;
}

BOOL ltmac_GetTextMetricsA(HDC h, TEXTMETRICA *tm)
{
	if (!tm) return FALSE;
	Font *f = dcFont(asDC(h));
	if (!f->ct) return FALSE;
	fillMetrics(f, tm);
	unsigned first, last, def, brk;
	charRange(f, first, last, def, brk);
	tm->tmFirstChar = (BYTE)std::min(first, 0xFFu);
	tm->tmLastChar = (BYTE)std::min(last, 0xFFu);
	tm->tmDefaultChar = (BYTE)std::min(def, 0xFFu);
	tm->tmBreakChar = (BYTE)std::min(brk, 0xFFu);
	return TRUE;
}

DWORD ltmac_GetGlyphOutlineW(HDC h, UINT ch, UINT fmt, GLYPHMETRICS *gm, DWORD, void *, const MAT2 *)
{
	if (fmt != GGO_METRICS || !gm) return GDI_ERROR;   // glyph bitmaps: the engine uses TextOut instead
	Font *f = dcFont(asDC(h));
	if (!f->ct) return GDI_ERROR;
	std::lock_guard<std::recursive_mutex> lk(gdiLock());
	glyphMetrics(f, ch & 0xFFFF, gm, NULL);
	return 0;
}

DWORD ltmac_GetGlyphOutlineA(HDC h, UINT ch, UINT fmt, GLYPHMETRICS *gm, DWORD size, void *buf, const MAT2 *mat)
{
	// a single-byte character code of the ANSI code page (Windows-1252)
	return ltmac_GetGlyphOutlineW(h, ansiCharToCode(ch), fmt, gm, size, buf, mat);
}

BOOL ltmac_GetCharABCWidthsW(HDC h, UINT first, UINT last, ABC *abc)
{
	if (!abc || last < first) return FALSE;
	Font *f = dcFont(asDC(h));
	if (!f->ct) return FALSE;
	std::lock_guard<std::recursive_mutex> lk(gdiLock());
	for (UINT c = first; c <= last; ++c, ++abc)
		glyphMetrics(f, c, NULL, abc);
	return TRUE;
}

BOOL ltmac_GetCharABCWidthsA(HDC h, UINT first, UINT last, ABC *abc)
{
	if (!abc || last < first) return FALSE;
	for (UINT c = first; c <= last; ++c, ++abc)
		if (!ltmac_GetCharABCWidthsW(h, ansiCharToCode(c), ansiCharToCode(c), abc)) return FALSE;
	return TRUE;
}

int ltmac_FillRect(HDC h, const RECT *rc, HBRUSH hbr)
{
	DC *dc = asDC(h);
	Brush *br = as<Brush>((void *)hbr, KIND_BRUSH);
	if (!dc || !rc || !br) return 0;
	if (br->null) return 1;
	fillSolid(dc->bmp, rc->left, rc->top, rc->right, rc->bottom, br->color);
	return 1;
}

// Rectangle: outline with the DC's pen (the default 1 px BLACK_PEN; pens are not selectable here),
// interior with the selected brush; right and bottom edges excluded (GDI's inclusive-exclusive box).
BOOL ltmac_Rectangle(HDC h, int l, int t, int r, int b)
{
	DC *dc = asDC(h);
	if (!dc) return FALSE;
	if (r < l) std::swap(l, r);
	if (b < t) std::swap(t, b);
	if (r - l < 1 || b - t < 1) return TRUE;
	if (dc->brush && !dc->brush->null)
		fillSolid(dc->bmp, l + 1, t + 1, r - 1, b - 1, dc->brush->color);
	fillSolid(dc->bmp, l, t, r, t + 1, 0);
	fillSolid(dc->bmp, l, b - 1, r, b, 0);
	fillSolid(dc->bmp, l, t, l + 1, b, 0);
	fillSolid(dc->bmp, r - 1, t, r, b, 0);
	return TRUE;
}

BOOL ltmac_GdiFlush(void) { return TRUE; }

int ltmac_GetTextFaceA(HDC h, int n, char *name)
{
	Font *f = dcFont(asDC(h));
	std::string face = !f->alias.empty() ? f->alias : f->face ? f->face->displayFamily : f->requestedFace;
	if (!name || n <= 0) return (int)face.size() + 1;
	strlcpy(name, face.c_str(), (size_t)n);
	return (int)strlen(name) + 1;
}

int ltmac_SetMapMode(HDC h, int mode)
{
	DC *dc = asDC(h);
	if (!dc) return 0;
	int p = dc->mapMode;
	dc->mapMode = mode;   // only MM_TEXT is used (and supported)
	return p;
}

BOOL ltmac_SetRect(RECT *rc, int l, int t, int r, int b)
{
	if (!rc) return FALSE;
	rc->left = l; rc->top = t; rc->right = r; rc->bottom = b;
	return TRUE;
}

BOOL ltmac_BeginPath(HDC h)
{
	DC *dc = asDC(h);
	if (!dc) return FALSE;
	dc->inPath = true;
	dc->pathValid = false;
	return TRUE;
}

BOOL ltmac_EndPath(HDC h)
{
	DC *dc = asDC(h);
	if (!dc) return FALSE;
	dc->inPath = false;
	return TRUE;
}

HRGN ltmac_PathToRegion(HDC h)
{
	DC *dc = asDC(h);
	if (!dc || !dc->pathValid) return NULL;
	Region *r = new Region;
	r->box = dc->pathBox;
	dc->pathValid = false;
	return (HRGN)(GdiObj *)r;
}

int ltmac_GetRgnBox(HRGN h, RECT *rc)
{
	Region *r = as<Region>((void *)h, KIND_REGION);
	if (!rc) return ERROR_REGION;
	if (!r)
	{
		memset(rc, 0, sizeof(*rc));
		return NULLREGION;
	}
	*rc = r->box;
	return (rc->right > rc->left && rc->bottom > rc->top) ? SIMPLEREGION : NULLREGION;
}

int ltmac_SetTextCharacterExtra(HDC h, int extra)
{
	DC *dc = asDC(h);
	if (!dc) return (int)0x80000000;
	int p = dc->charExtra;
	dc->charExtra = extra;
	return p;
}

int ltmac_GetTextCharacterExtra(HDC h)
{
	DC *dc = asDC(h);
	return dc ? dc->charExtra : (int)0x80000000;
}

} // extern "C"
