// tests/gdi_measure.cs - GDI text metrics of the requests tests/test_gdi_text.cpp checks, measured
// with the real gdi32 (Windows) or Wine's (WP-TEXT, PLAN_1TO1.md 2.12 / WP-REF): P/Invoke, no SDK
// needed. Prints tmHeight/Ascent/Descent/InternalLeading/ExternalLeading/AveCharWidth/MaxCharWidth/
// Weight, the selected face and its 'head' revision, GetTextExtentPoint32W of the test strings, and
// (GGO lines) the GetGlyphOutlineW black boxes of characters 33-126, GGO_METRICS and GGO_BITMAP.
//
//   build:  csc /nologo /platform:x86 /out:gdi_measure.exe gdi_measure.cs
//           (Windows: any .NET Framework csc.exe; Wine: the wine-mono one, e.g.
//            WINEPREFIX=<scratch prefix> wine 'C:\windows\Microsoft.NET\Framework\v4.0.30319\csc.exe' ...)
//   run:    gdi_measure.exe <Akzidenz_hs.ttf> <Akzidenz_hs_lt.ttf> [<GULIM.TTC>]
//           (the font files of Game/FONTS.rez, e.g. MacPort/tools/rez.py extract; they are added with
//            AddFontResourceEx(FR_PRIVATE) like FontResMgr::Install does; the Gulim lines need the
//            third one - its embedded bitmaps, test_gdi_text testEmbeddedBitmaps)
//
// Output under Wine 11.18 (MacPort/vendor/devel-11.18, wine-mono 11.3): tests/reference/
// gdi_measure_wine-11.18.txt (what tests/test_gdi_text.cpp quotes). On Windows the output is the
// reference the test's values should match: keep it next to it (gdi_measure_windows-<ver>.txt).
using System;
using System.Runtime.InteropServices;
using System.Text;

class M
{
    [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
    [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] static extern IntPtr CreateFontW(int h, int w, int esc, int orient, int weight,
        uint italic, uint underline, uint strike, uint charset, uint outprec, uint clipprec, uint quality, uint pitch, string face);
    [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc, IntPtr obj);
    [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr obj);
    [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] static extern int AddFontResourceExW(string file, uint fl, IntPtr res);
    [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] static extern bool GetTextExtentPoint32W(IntPtr dc, string s, int n, out SIZE sz);
    [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] static extern int GetTextFaceW(IntPtr dc, int n, StringBuilder name);
    [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] static extern bool GetTextMetricsW(IntPtr dc, out TEXTMETRICW tm);
    [DllImport("gdi32.dll")] static extern uint GetFontData(IntPtr dc, uint table, uint offset, byte[] buf, uint len);
    [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] static extern uint GetGlyphOutlineW(IntPtr dc, uint ch, uint fmt,
        out GLYPHMETRICS gm, uint cb, IntPtr buf, ref MAT2 mat);
    [DllImport("gdi32.dll")] static extern IntPtr GetStockObject(int i);

    [StructLayout(LayoutKind.Sequential)] struct SIZE { public int cx, cy; }
    [StructLayout(LayoutKind.Sequential)] struct GLYPHMETRICS
    {
        public uint gmBlackBoxX, gmBlackBoxY;
        public int gmptGlyphOriginX, gmptGlyphOriginY;
        public short gmCellIncX, gmCellIncY;
    }
    [StructLayout(LayoutKind.Sequential)] struct MAT2 { public int eM11, eM12, eM21, eM22; }   // FIXED = value << 16 | fract
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] struct TEXTMETRICW
    {
        public int tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth, tmMaxCharWidth,
            tmWeight, tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
        public char tmFirstChar, tmLastChar, tmDefaultChar, tmBreakChar;
        public byte tmItalic, tmUnderlined, tmStruckOut, tmPitchAndFamily, tmCharSet;
    }

    static IntPtr dc;

    static void Measure(string face, int h, int w, int weight, uint quality, params string[] texts)
    {
        IntPtr f = CreateFontW(h, w, 0, 0, weight, 0, 0, 0, 1 /*DEFAULT_CHARSET*/, 0, 0, quality, 0, face);
        IntPtr old = SelectObject(dc, f);
        TEXTMETRICW tm;
        GetTextMetricsW(dc, out tm);
        StringBuilder name = new StringBuilder(64);
        GetTextFaceW(dc, 64, name);
        byte[] head = new byte[8];
        GetFontData(dc, 0x64616568 /*'head'*/, 4, head, 4);
        double rev = ((head[0] << 24) | (head[1] << 16) | (head[2] << 8) | head[3]) / 65536.0;
        Console.Write("{0} h {1} w {2} wt {3} q {4} -> '{5}' rev {6:F3}: height {7} ascent {8} descent {9} intlead {10} extlead {11} ave {12} max {13} weight {14}",
            face, h, w, weight, quality, name, rev, tm.tmHeight, tm.tmAscent, tm.tmDescent, tm.tmInternalLeading, tm.tmExternalLeading,
            tm.tmAveCharWidth, tm.tmMaxCharWidth, tm.tmWeight);
        foreach (string s in texts)
        {
            SIZE sz;
            GetTextExtentPoint32W(dc, s, s.Length, out sz);
            Console.Write(" | '{0}' {1}x{2}", s, sz.cx, sz.cy);
        }
        Console.WriteLine();
        SelectObject(dc, old);
        DeleteObject(f);
    }

    // the metrics of a stock font (SYSTEM_FONT 13, DEFAULT_GUI_FONT 17), as Measure prints them
    static void Stock(int id, string name)
    {
        IntPtr old = SelectObject(dc, GetStockObject(id));
        TEXTMETRICW tm;
        GetTextMetricsW(dc, out tm);
        StringBuilder face = new StringBuilder(64);
        GetTextFaceW(dc, 64, face);
        Console.WriteLine("{0} -> '{1}': height {2} ascent {3} descent {4} intlead {5} extlead {6} ave {7} max {8} weight {9}",
            name, face, tm.tmHeight, tm.tmAscent, tm.tmDescent, tm.tmInternalLeading, tm.tmExternalLeading,
            tm.tmAveCharWidth, tm.tmMaxCharWidth, tm.tmWeight);
        SelectObject(dc, old);
    }

    // black boxes of characters 33-126 (or the given ones, printed as U+XXXX): per format the sum of
    // gmBlackBoxX and every box as char:width,height,originX,originY[,advance]
    static void Glyphs(string face, int h, int w, int weight, uint italic, uint quality, params uint[] chars)
    {
        IntPtr f = CreateFontW(h, w, 0, 0, weight, italic, 0, 0, 1 /*DEFAULT_CHARSET*/, 0, 0, quality, 0, face);
        IntPtr old = SelectObject(dc, f);
        MAT2 ident = new MAT2();
        ident.eM11 = 1 << 16;
        ident.eM22 = 1 << 16;
        bool list = chars.Length > 0;
        if (!list)
        {
            chars = new uint[94];
            for (uint c = 33; c <= 126; ++c) chars[c - 33] = c;
        }
        foreach (uint fmt in new uint[] { 0 /*GGO_METRICS*/, 1 /*GGO_BITMAP*/ })
        {
            StringBuilder sb = new StringBuilder();
            int sum = 0;
            foreach (uint c in chars)
            {
                string name = list ? string.Format("U+{0:X4}", c) : ((char)c).ToString();
                GLYPHMETRICS gm;
                uint r = GetGlyphOutlineW(dc, c, fmt, out gm, 0, IntPtr.Zero, ref ident);
                if (r == 0xFFFFFFFF) { sb.AppendFormat(" {0}:err", name); continue; }
                sum += (int)gm.gmBlackBoxX;
                if (list)
                    sb.AppendFormat(" {0}:{1},{2},{3},{4},{5}", name, gm.gmBlackBoxX, gm.gmBlackBoxY, gm.gmptGlyphOriginX,
                        gm.gmptGlyphOriginY, gm.gmCellIncX);
                else
                    sb.AppendFormat(" {0}:{1},{2},{3},{4}", name, gm.gmBlackBoxX, gm.gmBlackBoxY, gm.gmptGlyphOriginX, gm.gmptGlyphOriginY);
            }
            Console.WriteLine("GGO {0} h {1} w {2} wt {3} it {4} q {5} {6}: sum {7} |{8}", face, h, w, weight, italic, quality,
                fmt == 0 ? "METRICS" : "BITMAP", sum, sb);
        }
        SelectObject(dc, old);
        DeleteObject(f);
    }

    static void Main(string[] args)
    {
        foreach (string a in args)
            Console.WriteLine("AddFontResourceEx {0}: {1}", a, AddFontResourceExW(a, 0x10, IntPtr.Zero));
        dc = CreateCompatibleDC(IntPtr.Zero);
        string enter = "Enter your account and password to log in to Combat Arms";
        Measure("TAHOMA", 14, 0, 700, 4, "Create Room", "Waiting for players...");
        Measure("TAHOMA", 16, 0, 700, 4, "LOGIN", "Cabin Fever", "Fireteam");
        Measure("TAHOMA", 18, 0, 700, 4);
        Measure("TAHOMA", 14, 0, 400, 4);
        Measure("Tahoma", -11, 0, 400, 4);
        Measure("Tahoma", -13, 0, 400, 4);
        Measure("Arial", 18, 0, 400, 4, "AVATAR");
        Measure("Arial", -13, 0, 400, 4);
        Measure("Arial", -12, 0, 400, 4);
        Measure("AKZIDENZ_HS_BOLD", 13, 0, 400, 4, enter, "User Name", "Find Password");
        Measure("AKZIDENZ_HS_BOLD", 11, 0, 400, 4);
        Measure("AKZIDENZ_HS_BOLD", 22, 0, 400, 4);
        Measure("AKZIDENZ_HS_LIGHT", 14, 0, 400, 4);
        Measure("AKZIDENZ_HS_BOLD", 14, 0, 400, 4, enter, "User Name", "Find Password", "LOGIN");
        Measure("AKZIDENZ_HS_BOLD", 14, 13, 400, 4, enter, "User Name", "Find Password", "LOGIN");
        Measure("AKZIDENZ_HS_BOLD", 13, 12, 400, 4, enter, "User Name", "Find Password", "LOGIN");
        Measure("AKZIDENZ_HS_BOLD", 14, 14, 400, 4, enter);
        Measure("TAHOMA", 16, 9, 700, 4, enter);
        Measure("NoSuchFontAnywhere", 16, 0, 400, 4);
        // lfWidth = the natural tmAveCharWidth (GUIEditCtrl::SetFont): the same font as lfWidth 0
        Measure("TAHOMA", 16, 7, 700, 4, "LOGIN", "Cabin Fever", "Fireteam");
        Measure("TAHOMA", 14, 6, 700, 4, "Create Room", "Waiting for players...");
        Measure("Arial", 18, 7, 400, 4, "AVATAR");
        Measure("AKZIDENZ_HS_BOLD", 13, 10, 400, 4, enter);
        // black boxes (test_gdi_text testBlackBox)
        Glyphs("Tahoma", 14, 0, 400, 0, 4);
        Glyphs("Tahoma", -11, 0, 400, 0, 4);
        Glyphs("TAHOMA", 16, 0, 700, 0, 4);
        Glyphs("TAHOMA", 16, 0, 700, 1, 4);
        Glyphs("Arial", 18, 0, 400, 0, 0);
        Glyphs("Arial", -24, 0, 400, 0, 4);
        Glyphs("AKZIDENZ_HS_BOLD", 13, 0, 400, 0, 4);
        // stock fonts (test_gdi_text testStockFonts)
        Stock(13, "SYSTEM_FONT");
        Stock(17, "DEFAULT_GUI_FONT");
        // embedded bitmaps: GULIM.TTC strikes at ppem 11-25 (test_gdi_text testEmbeddedBitmaps)
        if (args.Length > 2)
        {
            string wait = "Waiting for players... AVATAR";
            Measure("Gulim", -12, 0, 400, 4, wait, "LOGIN");
            Measure("Gulim", 12, 0, 400, 4, wait);
            Measure("Gulim", -16, 0, 400, 4, wait);
            Measure("Gulim", -22, 0, 400, 4, "A", "\uAC00");
            Measure("Gulim", -26, 0, 400, 4, "AVATAR");
            Measure("Gulim", -12, 12, 400, 4, "AVATAR");
            Glyphs("Gulim", -12, 0, 400, 0, 4);
            Glyphs("Gulim", -12, 0, 400, 0, 4, 0x41, 0x67, 0xAC00, 0x21D2);
            Glyphs("Gulim", -12, 0, 700, 0, 4, 0x41, 0x67, 0xAC00, 0x21D2);
            Glyphs("Gulim", -12, 0, 400, 1, 4, 0x41, 0x67, 0xAC00, 0x21D2);
            Glyphs("Gulim", -22, 0, 400, 0, 4, 0x41, 0xAC00);
        }
    }
}
