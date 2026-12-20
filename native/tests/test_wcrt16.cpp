// test_wcrt16 - the compat layer: 16-bit wchar_t runtime, MSVC printf semantics, secure CRT,
// CString, hash_map, CRT/Win32 helpers.
#include "ltcompat.h"
#include <atlstr.h>
#include <atltypes.h>
#include <hash_map>
#include <tchar.h>

#include <dlfcn.h>
#include <stdio.h>
#include <string>

static int g_fail = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)
#define CHECK_W(buf, lit) do { ++g_checks; if (wcscmp((buf), (lit)) != 0) { char a_[512], b_[512]; \
    wcstombs(a_, (buf), sizeof a_); wcstombs(b_, (lit), sizeof b_); \
    printf("  FAIL %s:%d: got L\"%s\" want L\"%s\"\n", __FILE__, __LINE__, a_, b_); ++g_fail; } } while (0)
#define CHECK_A(buf, lit) do { ++g_checks; if (strcmp((buf), (lit)) != 0) { \
    printf("  FAIL %s:%d: got \"%s\" want \"%s\"\n", __FILE__, __LINE__, (buf), (lit)); ++g_fail; } } while (0)

/* Is the code at `fn` inside this executable (not libSystem)? */
static bool in_this_image(const void *fn)
{
    Dl_info a, b;
    if (!dladdr(fn, &a) || !dladdr((const void *)&in_this_image, &b)) return false;
    return a.dli_fbase == b.dli_fbase;
}

static void test_basics()
{
    CHECK(sizeof(wchar_t) == 2);
    CHECK(sizeof(WCHAR) == 2);
    CHECK(sizeof(DWORD) == 4 && sizeof(LONG) == 4 && sizeof(ULONG) == 4);
    CHECK(sizeof(UINT_PTR) == sizeof(void *) && sizeof(LPARAM) == 8 && sizeof(HWND) == 8);
    CHECK(sizeof(RECT) == 16 && sizeof(POINT) == 8 && sizeof(GUID) == 16 && sizeof(LARGE_INTEGER) == 8);

    /* call through volatile pointers so nothing is constant-folded */
    size_t (*volatile p_wcslen)(const wchar_t *) = wcslen;
    int (*volatile p_swprintf)(wchar_t *, size_t, const wchar_t *, ...) = swprintf;
    CHECK(p_wcslen(L"abc") == 3);
    CHECK(p_wcslen(L"") == 0);
    CHECK(in_this_image((const void *)p_wcslen));      /* our 16-bit wcslen, not libSystem's */
    CHECK(in_this_image((const void *)p_swprintf));
    CHECK(in_this_image((const void *)&wcstol));
    CHECK(in_this_image((const void *)&mbstowcs));
}

static void test_strings()
{
    wchar_t b[64];
    CHECK(wcscpy(b, L"Hello") == b);
    CHECK_W(b, L"Hello");
    wcscat(b, L", World");
    CHECK_W(b, L"Hello, World");
    CHECK(wcslen(b) == 12);
    CHECK(wcscmp(L"abc", L"abd") < 0 && wcscmp(L"b", L"a") > 0 && wcscmp(L"x", L"x") == 0);
    CHECK(wcsncmp(L"abcX", L"abcY", 3) == 0);
    CHECK(_wcsicmp(L"HeLLo", L"hello") == 0 && _wcsnicmp(L"ABCd", L"abcE", 3) == 0);
    CHECK(wcschr(b, L'W') == b + 7 && wcsrchr(b, L'l') == b + 10 && wcschr(b, L'z') == NULL);
    CHECK(wcsstr(b, L"World") == b + 7 && wcsstr(b, L"xyz") == NULL);
    CHECK(wcsspn(L"aabbc", L"ab") == 4 && wcscspn(L"abc,def", L",") == 3);
    wchar_t t[] = L"a b,,c";
    wchar_t *ctx = NULL;
    CHECK_W(wcstok(t, L" ,", &ctx), L"a");
    CHECK_W(wcstok(NULL, L" ,", &ctx), L"b");
    CHECK_W(wcstok(NULL, L" ,", &ctx), L"c");
    CHECK(wcstok(NULL, L" ,", &ctx) == NULL);
    wcsncpy(b, L"xy", 5);
    CHECK(b[0] == 'x' && b[2] == 0 && b[4] == 0);
    wchar_t m[8];
    wmemset(m, L'Q', 8);
    CHECK(m[7] == L'Q');
    wmemcpy(m, L"1234", 4);
    CHECK(wmemcmp(m, L"1234QQQQ", 8) == 0);
    wmemmove(m + 1, m, 4);
    CHECK(wmemcmp(m, L"11234QQQ", 8) == 0);
    wchar_t up[] = L"MiXeD";
    CHECK_W(_wcslwr(up), L"mixed");
    CHECK_W(_wcsupr(up), L"MIXED");
    wchar_t *d = _wcsdup(L"dup");
    CHECK_W(d, L"dup");
    free(d);

    /* numbers */
    wchar_t *end;
    CHECK(wcstol(L"  -1234xyz", &end, 10) == -1234 && *end == L'x');
    CHECK(wcstoul(L"ff", NULL, 16) == 255);
    CHECK(wcstod(L"3.5e2", &end) == 350.0 && *end == 0);
    CHECK(_wtoi(L"42") == 42 && _wtof(L"0.25") == 0.25);
    CHECK_W(_itow(-17, b, 10), L"-17");
    CHECK_W(_itow(255, b, 16), L"ff");

    /* UTF-8 <-> UTF-16 (Korean: U+D55C U+AE00, plus a surrogate pair U+1F600) */
    const char *u8 = "A\xED\x95\x9C\xEA\xB8\x80\xF0\x9F\x98\x80";
    CHECK(mbstowcs(NULL, u8, 0) == 5);
    CHECK(mbstowcs(b, u8, 64) == 5);
    CHECK(b[0] == L'A' && b[1] == 0xD55C && b[2] == 0xAE00 && b[3] == 0xD83D && b[4] == 0xDE00 && b[5] == 0);
    char nb[64];
    CHECK(wcstombs(nb, b, sizeof nb) == strlen(u8));
    CHECK_A(nb, u8);

    /* std::wstring must use our 2-byte instantiation (compat/wstring16.cpp) */
    std::wstring ws(L"hello");
    for (int i = 0; i < 20; ++i) ws += L" world";          /* forces heap growth */
    ws.append(L"!", 1);
    CHECK(ws.size() == 5 + 20 * 6 + 1);
    CHECK(wcslen(ws.c_str()) == ws.size());
    CHECK(ws.find(L"!") == ws.size() - 1);
    CHECK(ws.rfind(L"world") == ws.size() - 6);
    CHECK(ws.substr(0, 5) == L"hello");
    ws.replace(0, 5, L"HELLO");
    CHECK(ws.compare(0, 5, L"HELLO") == 0);
    std::wstring w2 = ws;
    w2.insert(0, L">>");
    CHECK(w2[0] == L'>' && w2.size() == ws.size() + 2);
}

static void test_wide_printf()
{
    wchar_t b[128];
    /* MSVC semantics: %s = wide in a wide format, %S = narrow */
    CHECK(swprintf(b, 128, L"%s|%S|%d", L"wide", "narrow", 42) == 14);
    CHECK_W(b, L"wide|narrow|42");
    CHECK(swprintf(b, 128, L"[%ls][%hs][%c][%C][%%]", L"ls", "hs", L'w', 'n') > 0);
    CHECK_W(b, L"[ls][hs][w][n][%]");
    swprintf(b, 128, L"[%5s][%-5s][%.2s][%*d]", L"ab", L"ab", L"abcdef", 4, 7);
    CHECK_W(b, L"[   ab][ab   ][ab][   7]");
    swprintf(b, 128, L"%5.2f|%x|%X|%08X|%I64d|%lld|%u|%+d", 3.14159, 255, 255, 0xBEEF, -9000000000LL, 123LL, 4000000000u, 5);
    CHECK_W(b, L" 3.14|ff|FF|0000BEEF|-9000000000|123|4000000000|+5");
    swprintf(b, 128, L"%ld|%lu|%hd|%hhu", (long)-5, (unsigned long)7, (short)-3, (unsigned char)200);
    CHECK_W(b, L"-5|7|-3|200");
    swprintf(b, 128, L"%S", "\xED\x95\x9C");                 /* UTF-8 narrow -> UTF-16 */
    CHECK(b[0] == 0xD55C && b[1] == 0);
    CHECK(swprintf(b, 128, L"%s", (const wchar_t *)NULL) == 6);  /* "(null)" */

    /* legacy MSVC 2-argument swprintf (C++ overload) */
    CHECK(swprintf(b, L"%d-%s", 1, L"x") == 3);
    CHECK_W(b, L"1-x");

    /* ISO swprintf: -1 on overflow */
    wchar_t s[4];
    CHECK(swprintf(s, 4, L"%s", L"abcdef") == -1);
    CHECK(s[3] == 0);
    /* _snwprintf: exact fit -> no terminator; overflow -> -1 */
    wmemset(s, L'#', 4);
    CHECK(_snwprintf(s, 4, L"abcd") == 4 && s[3] == L'd');
    CHECK(_snwprintf(s, 4, L"abcdef") == -1);
    CHECK(_snwprintf(s, 4, L"ab") == 2 && s[2] == 0);
    CHECK(_scwprintf(L"%d", 12345) == 5);

    /* secure variants */
    wchar_t sb[8];
    CHECK(swprintf_s(sb, L"%d", 1234567) == 7);              /* template overload, fits */
    CHECK_W(sb, L"1234567");
    CHECK(swprintf_s(sb, 8, L"%d", 12345678) == -1 && sb[0] == 0);  /* too small -> empty */
    CHECK(_snwprintf_s(sb, 8, _TRUNCATE, L"%s", L"truncate me") == -1);
    CHECK_W(sb, L"truncat");
    CHECK(_snwprintf_s(sb, _TRUNCATE, L"%s", L"ok") == 2);
    CHECK_W(sb, L"ok");
    CHECK(wcscpy_s(sb, L"1234567") == 0);
    CHECK_W(sb, L"1234567");
    CHECK(wcscpy_s(sb, L"12345678") == ERANGE && sb[0] == 0);
    CHECK(wcsncpy_s(sb, L"abcdefghij", _TRUNCATE) == STRUNCATE);
    CHECK_W(sb, L"abcdefg");
    CHECK(wcsncpy_s(sb, L"abcdefghij", 3) == 0);
    CHECK_W(sb, L"abc");
    CHECK(wcscat_s(sb, L"defg") == 0);
    CHECK_W(sb, L"abcdefg");
    CHECK(wcscat_s(sb, L"h") == ERANGE && sb[0] == 0);
}

static void test_narrow_crt()
{
    char b[64];
    /* MSVC narrow printf: %S = wide string */
    CHECK(sprintf_s(b, "%s/%S/%I64u", "a", L"wide", 18446744073709551615ULL) > 0);
    CHECK_A(b, "a/wide/18446744073709551615");
    char s[4];
    memset(s, '#', 4);
    CHECK(_snprintf(s, 4, "abcd") == 4 && s[3] == 'd');     /* no terminator on exact fit */
    CHECK(_snprintf(s, 4, "abcdef") == -1);
    CHECK(_snprintf_s(s, _TRUNCATE, "%s", "abcdef") == -1);
    CHECK_A(s, "abc");
    CHECK(strcpy_s(b, "copy") == 0);
    CHECK_A(b, "copy");
    CHECK(strncpy_s(s, "abcdef", _TRUNCATE) == STRUNCATE);
    CHECK_A(s, "abc");
    CHECK(strcat_s(b, " + cat") == 0);
    CHECK_A(b, "copy + cat");
    CHECK(_stricmp("ABC", "abc") == 0 && _strnicmp("ABx", "aby", 2) == 0);
    strcpy(b, "MiXeD");
    CHECK_A(_strlwr(b), "mixed");
    CHECK_A(_strupr(b), "MIXED");
    CHECK_A(_itoa(-42, b, 10), "-42");
    CHECK_A(_ultoa(0xDEADBEEF, b, 16), "deadbeef");

    char word[8];
    int n = 0;
    CHECK(sscanf_s("hello_world 77", "%s %d", word, (unsigned)sizeof(word), &n) == 1);
    CHECK_A(word, "hello_w");                                /* buffer size became a field width */
    CHECK(n == 0);                                           /* "orld" is not a number */
    CHECK(sscanf_s("abc 77", "%s %d", word, (unsigned)sizeof(word), &n) == 2 && n == 77);

    char drive[8], dir[256], fname[256], ext[256];
    _splitpath("C:\\Game\\Profiles\\player.txt", drive, dir, fname, ext);
    CHECK_A(drive, "C:");
    CHECK_A(dir, "\\Game\\Profiles\\");
    CHECK_A(fname, "player");
    CHECK_A(ext, ".txt");
    char full[512];
    _makepath(full, NULL, "dir/sub", "file", "dat");
    CHECK_A(full, "dir/sub/file.dat");
    CHECK(_fullpath(full, "/a/b/../c/./d", sizeof full) != NULL);
    CHECK_A(full, "/a/c/d");

    /* _findfirst with DOS semantics: "*.*" matches files without a dot too, case-insensitive */
    struct _finddata_t fd;
    intptr_t h = _findfirst("compat\\*.H", &fd);
    CHECK(h != -1);
    int found = 0, wcrt = 0;
    if (h != -1) {
        do { ++found; if (!strcmp(fd.name, "wcrt16.h")) wcrt = 1; } while (_findnext(h, &fd) == 0);
        _findclose(h);
    }
    CHECK(found >= 5 && wcrt);
    CHECK(_access("compat/wcrt16.h", 0) == 0 && _access("compat/nope.h", 0) == -1);
    CHECK(GetFileAttributesA("compat") & FILE_ATTRIBUTE_DIRECTORY);
}

static void test_win32()
{
    CHECK(MAKELONG(0x1234, 0xABCD) == (LONG)0xABCD1234 && LOWORD(0xABCD1234) == 0x1234 && HIWORD(0xABCD1234) == 0xABCD);
    CHECK(RGB(1, 2, 3) == 0x030201);
    int arr[7];
    CHECK(_countof(arr) == 7);

    LARGE_INTEGER f, c0, c1;
    CHECK(QueryPerformanceFrequency(&f) && f.QuadPart > 1000000);
    QueryPerformanceCounter(&c0);
    DWORD t0 = GetTickCount();
    Sleep(20);
    QueryPerformanceCounter(&c1);
    DWORD dt = GetTickCount() - t0;
    double ms = (double)(c1.QuadPart - c0.QuadPart) * 1000.0 / (double)f.QuadPart;
    CHECK(dt >= 15 && dt < 500);
    CHECK(ms >= 15.0 && ms < 500.0);

    CRITICAL_SECTION cs;
    InitializeCriticalSection(&cs);
    EnterCriticalSection(&cs);
    EnterCriticalSection(&cs);           /* recursive like Win32 */
    CHECK(TryEnterCriticalSection(&cs));
    LeaveCriticalSection(&cs);
    LeaveCriticalSection(&cs);
    LeaveCriticalSection(&cs);
    DeleteCriticalSection(&cs);

    volatile LONG v = 5;
    CHECK(InterlockedIncrement(&v) == 6 && InterlockedDecrement(&v) == 5);
    CHECK(InterlockedExchange(&v, 9) == 5 && v == 9);
    CHECK(InterlockedCompareExchange(&v, 1, 9) == 9 && v == 1);
    CHECK(InterlockedExchangeAdd(&v, 10) == 1 && v == 11);

    SetLastError(1234);
    CHECK(GetLastError() == 1234);
    CHECK(MessageBoxA(NULL, "message box goes to stderr (expected)", "test_wcrt16", MB_YESNO) == IDYES);
}

/* MSVC hash_compare-style traits: one functor that hashes and orders */
struct NoCaseTraits {
    enum { bucket_size = 4, min_buckets = 8 };
    size_t operator()(const char *k) const { size_t h = 0; for (; *k; ++k) h = h * 13 + (size_t)toupper(*k); return h; }
    bool operator()(const char *a, const char *b) const { return _stricmp(a, b) < 0; }
};

static void test_atl_and_containers()
{
    CString s("Hello");
    s += ", ";
    s += CString("World");
    CHECK(s.GetLength() == 12);
    CHECK(s == "Hello, World");
    CHECK(s.Find("World") == 7 && s.Find('o') == 4 && s.ReverseFind('o') == 8);
    CHECK(s.Mid(7) == "World" && s.Left(5) == "Hello" && s.Right(3) == "rld");
    CString f;
    f.Format("%s=%d (%s)", s, 42, CString("cs"));            /* CString through Format */
    CHECK(f == "Hello, World=42 (cs)");
    f.AppendFormat("+%S", L"w");
    CHECK(f == "Hello, World=42 (cs)+w");
    CString u = s;
    u.MakeUpper();
    CHECK(u == "HELLO, WORLD" && s.CompareNoCase(u) == 0);
    CHECK(u.Replace("L", "_") == 3 && u == "HE__O, WOR_D");
    CString tr("  pad  ");
    CHECK(tr.Trim() == "pad");
    char *buf = s.GetBuffer(64);
    strcpy(buf, "raw");
    s.ReleaseBuffer();
    CHECK(s.GetLength() == 3 && s == "raw");
    CStringW w("\xED\x95\x9C");                               /* narrow (UTF-8) -> wide */
    CHECK(w.GetLength() == 1 && w[0] == 0xD55C);
    CStringA back(w);
    CHECK(back == "\xED\x95\x9C");
    CStringW wf;
    wf.Format(L"%s-%d", w, 7);
    CHECK(wf.GetLength() == 3 && wf[2] == L'7');

    CRect r(10, 20, 110, 70);
    CHECK(r.Width() == 100 && r.Height() == 50 && r.PtInRect(CPoint(50, 50)) && !r.PtInRect(CPoint(5, 5)));

    stdext::hash_map<const char *, int, NoCaseTraits> m;
    m["Alpha"] = 1;
    m["beta"] = 2;
    CHECK(m.find("ALPHA") != m.end() && m.find("ALPHA")->second == 1);
    CHECK(m.find("Beta")->second == 2 && m.find("gamma") == m.end());
    stdext::hash_map<int, int> plain;
    plain[3] = 4;
    CHECK(plain[3] == 4);

    TCHAR tb[16];
    _tcscpy(tb, _T("tchar"));
    CHECK(_tcslen(tb) == 5);
}

int main()
{
    printf("test_wcrt16\n");
    test_basics();
    test_strings();
    test_wide_printf();
    test_narrow_crt();
    test_win32();
    test_atl_and_containers();
    if (g_fail) { printf("test_wcrt16: %d of %d checks FAILED\n", g_fail, g_checks); return 1; }
    printf("test_wcrt16: OK (%d checks)\n", g_checks);
    return 0;
}
