// test_msvc_crt - MSVC CRT semantics of the compat layer (PLAN_1TO1.md 2.6, WP-CRT acceptance).
//
//   test_msvc_crt <game dir> <game module dir>
//
// <game dir> is the game install (Game/CLIENTFX.rez, Game/Etc/CartList.txt); <game module dir>
// holds Object.dylib/CShell.dylib/ClientFx.dylib (when it is given, missing modules fail the TLV
// and unload checks; without it, build/game is tried and missing modules are skipped).
// The path checks also run on a case-sensitive APFS image made with hdiutil (skipped if hdiutil
// fails or LTC_TEST_NO_HDIUTIL is set) and with the case-sensitive lookup forced by a test hook.
// Compiled like game code: ltcompat.h is force-included, so sprintf/sscanf are the MSVC wrappers.
#include "ltcompat.h"

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdio.h>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <vector>

typedef uint32_t uint32; /* LithTech's names (ltbasetypes.h) */
typedef int32_t int32;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)
#define CHECK_A(buf, lit) do { ++g_checks; if (strcmp((buf), (lit)) != 0) { \
    printf("  FAIL %s:%d: got \"%s\" want \"%s\"\n", __FILE__, __LINE__, (buf), (lit)); ++g_fail; } } while (0)
#define CHECK_W(buf, lit) do { ++g_checks; if (wcscmp((buf), (lit)) != 0) { char a_[512], b_[512]; \
    ltc_utf16_to_utf8(a_, sizeof a_, (buf), (size_t)-1); ltc_utf16_to_utf8(b_, sizeof b_, (lit), (size_t)-1); \
    printf("  FAIL %s:%d: got L\"%s\" want L\"%s\"\n", __FILE__, __LINE__, a_, b_); ++g_fail; } } while (0)

/* Is the code at `fn` inside this executable (compat), not libSystem? */
static bool in_this_image(const void *fn)
{
    Dl_info a, b;
    if (!dladdr(fn, &a) || !dladdr((const void *)&in_this_image, &b)) return false;
    return a.dli_fbase == b.dli_fbase;
}

static std::string g_game, g_modules;
static bool g_modules_explicit = false; /* the module directory was given on the command line */

/* ---- 1/2: narrow printf/scanf (B2, done on main; verified here) --------------------------------- */
static void test_narrow_stdio()
{
    struct { char tag[64]; uint32 v; uint32 canary; } g;
    memset(&g, 0, sizeof(g));
    g.canary = 0xC0FFEE42u;
    CHECK(sscanf("Groups: 443", "%s %lu", g.tag, &g.v) == 2);
    CHECK_A(g.tag, "Groups:");
    CHECK(g.v == 443 && g.canary == 0xC0FFEE42u);

    struct { int32 v; uint32 canary; } l = { 0, 0xA5A5A5A5u };
    CHECK(sscanf("-77", "%ld", &l.v) == 1 && l.v == -77 && l.canary == 0xA5A5A5A5u);
    struct { uint32 v; uint32 canary; } x = { 0, 0x5A5A5A5Au };
    CHECK(sscanf("ff00ff00", "%lx", &x.v) == 1 && x.v == 0xFF00FF00u && x.canary == 0x5A5A5A5Au);
    long long ll = 0;
    CHECK(sscanf("1099511627776", "%I64d", &ll) == 1 && ll == (1LL << 40));
    double d = 0;
    CHECK(sscanf("2.5", "%lf", &d) == 1 && d == 2.5);

    char buf[64];
    sprintf(buf, "%I64d", 1LL << 40);
    CHECK_A(buf, "1099511627776");
    sprintf(buf, "%ld|%lu|%lx", (long)-5, (unsigned long)7, (unsigned long)0xABCD);
    CHECK_A(buf, "-5|7|abcd");
    sprintf(buf, "%S", L"wide");
    CHECK_A(buf, "wide");
}

/* The text .fxf inside CLIENTFX.rez (offset 82449), read the way CClientFXDB::ReadTextFile does:
 * one line per call, sscanf(line, "%s %lu", tag, &uint32) etc. Every uint32 target sits in front
 * of a canary; every tag must be the one the reader expects (the stream stays in sync). */
struct FxStream {
    std::vector<char> data;
    size_t pos = 0;
    bool line(char *szLine) { /* ReadTextFile: read <= 2048 bytes, cut at '\n', advance strlen */
        memset(szLine, 0, 2048);
        size_t n = data.size() - pos < 2048 ? data.size() - pos : 2048;
        memcpy(szLine, data.data() + pos, n);
        strtok(szLine, "\n");
        pos += strlen(szLine);
        return n > 0;
    }
};
static int g_fx_badtag = 0;
static void fx_expect(const char *tag, const char *want)
{
    if (strcmp(tag, want) != 0 && g_fx_badtag++ < 5) printf("  fxf: tag \"%s\", expected \"%s\"\n", tag, want);
}
struct U32 { uint32 v; uint32 canary; };
static bool fx_u32(FxStream &s, const char *want, U32 &u)
{
    char szLine[2048], tag[64] = {0};
    u.v = 0xDEADBEEF;
    u.canary = 0x600DF00Du;
    s.line(szLine);
    int n = sscanf(szLine, "%s %lu", tag, &u.v);
    fx_expect(tag, want);
    return n == 2 && u.canary == 0x600DF00Du;
}
static void fx_any(FxStream &s, const char *want, const char *fmt)
{
    char szLine[2048], tag[64] = {0}, a[2048];
    float f[5];
    s.line(szLine);
    if (!strcmp(fmt, "%s %s")) sscanf(szLine, fmt, tag, a);
    else if (!strcmp(fmt, "%s %i")) { int i; sscanf(szLine, fmt, tag, &i); }
    else sscanf(szLine, fmt, tag, &f[0], &f[1], &f[2], &f[3], &f[4]);
    if (want) fx_expect(tag, want);
}
static void test_clientfx_text()
{
    std::string path = g_game + "/Game/CLIENTFX.rez";
    FILE *fp = fopen(path.c_str(), "rb");
    CHECK(fp != NULL);
    if (!fp) return;
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    FxStream s;
    if (size > 82449) {
        s.data.resize((size_t)(size - 82449));
        fseek(fp, 82449, SEEK_SET);
        CHECK(fread(s.data.data(), 1, s.data.size(), fp) == s.data.size());
    }
    fclose(fp);

    U32 groups;
    CHECK(fx_u32(s, "Groups:", groups));
    CHECK(groups.v == 443);
    uint32 parsed = 0, keys = 0, props = 0;
    bool ok = true;
    for (uint32 g = 0; g < groups.v && g < 443 && ok; ++g) {
        U32 nfx, phase;
        fx_any(s, "GroupName:", "%s %s");
        ok = fx_u32(s, "FxInGroup:", nfx) && fx_u32(s, "Phase:", phase) && nfx.v < 1000;
        for (uint32 k = 0; ok && k < nfx.v; ++k) {
            U32 id, linkid, repeat, dummy, nprops;
            fx_any(s, "FxName:", "%s %s");
            ok &= fx_u32(s, "FxID:", id);
            fx_any(s, "Linked:", "%s %i");
            ok &= fx_u32(s, "LinkID:", linkid);
            fx_any(s, "LinkNode:", "%s %s");
            fx_any(s, "StartTime:", "%s %f");
            fx_any(s, "EndTime:", "%s %f");
            ok &= fx_u32(s, "Repeat:", repeat);
            ok &= fx_u32(s, "TrackID:", dummy);
            fx_any(s, "MinScale:", "%s %f");
            fx_any(s, "MaxScale:", "%s %f");
            ok &= fx_u32(s, "Properties:", nprops) && nprops.v <= 512;
            for (uint32 p = 0; ok && p < nprops.v; ++p) {
                char szLine[2048], tag[64] = {0};
                int type = -1;
                fx_any(s, "PropName:", "%s %s");
                s.line(szLine);
                sscanf(szLine, "%s %i", tag, &type);
                fx_expect(tag, "Type:");
                switch (type) {
                case 0: s.line(szLine); break;                       /* STRING: ReadTextStringValue */
                case 1: fx_any(s, "INTEGER:", "%s %i"); break;
                case 2: fx_any(s, "FLOAT:", "%s %f"); break;
                case 3: fx_any(s, "COMBO:", "%s %s"); break;
                case 4: fx_any(s, "VECTOR:", "%s %f %f %f"); break;
                case 5: fx_any(s, "VECTOR4:", "%s %f %f %f %f"); break;
                case 6: fx_any(s, "CLRKEY:", "%s %f %f %f %f %f"); break;
                case 7: fx_any(s, "PATH:", "%s %s"); break;
                default: break;                                       /* ENUM: nothing is read */
                }
                ++props;
            }
            ++keys;
        }
        if (ok) ++parsed;
    }
    printf("  CLIENTFX.rez@82449: %u/%u groups, %u keys, %u properties, %d tag mismatches\n",
           parsed, groups.v, keys, props, g_fx_badtag);
    CHECK(ok && parsed == 443);
    CHECK(g_fx_badtag == 0);
}

/* ---- 3: swscanf / vswscanf (B15) ------------------------------------------------------------ */
static int vsw(const wchar_t *in, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vswscanf(in, fmt, ap);
    va_end(ap);
    return r;
}
static int sw_s(const wchar_t *in, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = ltc_vswscanf_s(in, fmt, ap);
    va_end(ap);
    return r;
}
static void test_swscanf()
{
    int (*volatile p_swscanf)(const wchar_t *, const wchar_t *, ...) = swscanf;
    CHECK(in_this_image((const void *)p_swscanf));

    unsigned int c = 0;
    CHECK(swscanf(L"^0xFF00FF00^", L"^%x^", &c) == 1 && c == 0xFF00FF00u);
    c = 0;
    CHECK(swscanf(L"0xFF00FF00", L"%x", &c) == 1 && c == 0xFF00FF00u);  /* UITextControl/GUITextCtrl */
    struct { uint32 v; uint32 canary; } lu = { 0, 0x11223344u };
    CHECK(swscanf(L"4000000000", L"%lu", &lu.v) == 1 && lu.v == 4000000000u && lu.canary == 0x11223344u);
    int a[4] = {0};
    CHECK(swscanf(L"192.168.0.17", L"%d.%d.%d.%d", &a[0], &a[1], &a[2], &a[3]) == 4);
    CHECK(a[0] == 192 && a[1] == 168 && a[2] == 0 && a[3] == 17);
    int mem = 0;
    CHECK(vsw(L"  512 MB", L"%d", &mem) == 1 && mem == 512);          /* common_init.cpp */
    long long big = 0;
    CHECK(swscanf(L"-1099511627776", L"%I64d", &big) == 1 && big == -(1LL << 40));
    short sh = 0;
    CHECK(swscanf(L"-12", L"%hd", &sh) == 1 && sh == -12);
    float f = 0;
    double d = 0;
    CHECK(swscanf(L"1.5 -2.25", L"%f %lf", &f, &d) == 2 && f == 1.5f && d == -2.25);

    wchar_t w[16];
    char n[16];
    CHECK(swscanf(L"  Jogador rest", L"%s", w) == 1);                  /* %s = wchar_t* (MSVC wide) */
    CHECK_W(w, L"Jogador");
    CHECK(swscanf(L"Jogador rest", L"%S", n) == 1);                    /* %S = char* */
    CHECK_A(n, "Jogador");
    CHECK(swscanf(L"abc", L"%2s", w) == 1);
    CHECK_W(w, L"ab");
    CHECK(swscanf(L"\x00c7" L"a", L"%hs", n) == 1);                     /* narrow targets are UTF-8 */
    CHECK_A(n, "\xc3\x87" "a");
    wchar_t ch[3] = {0, 0, 0};
    CHECK(swscanf(L"xy", L"%c", ch) == 1 && ch[0] == L'x' && ch[1] == 0);
    CHECK(swscanf(L"xyz", L"%2c", ch) == 1 && ch[0] == L'x' && ch[1] == L'y');
    CHECK(swscanf(L"key=val;rest", L"%[a-z]=%[^;]", w, w + 8) == 2);
    CHECK_W(w, L"key");
    CHECK_W(w + 8, L"val");
    int pos = -1, v = 0;
    CHECK(swscanf(L"42 tail", L"%d%n", &v, &pos) == 1 && v == 42 && pos == 2);
    CHECK(swscanf(L"10 20", L"%*d %d", &v) == 1 && v == 20);
    CHECK(swscanf(L"50%", L"%d%%", &v) == 1 && v == 50);
    /* return values (MSVC): EOF only if the input ended before anything matched */
    CHECK(swscanf(L"", L"%d", &v) == EOF);
    CHECK(swscanf(L"   ", L"%d", &v) == EOF);
    CHECK(swscanf(L"abc", L"%d", &v) == 0);
    CHECK(swscanf(L"abc", L"abc%d", &v) == 0);
    CHECK(swscanf(L"12 x", L"%d %d", &v, &a[0]) == 1);
    CHECK(swscanf(L"(0up0n2x(h@n92 123", L"(0up0n2x(h@n92 %d", &v) == 1 && v == 123); /* InvenCouponCtrl */

    /* swscanf_s: buffer sizes follow %s %c %[ */
    wchar_t small[4];
    CHECK(sw_s(L"abc", L"%s", small, 4u) == 1);
    CHECK_W(small, L"abc");
    small[0] = L'Q';
    CHECK(sw_s(L"abcd", L"%s", small, 4u) == 0 && small[0] == 0);       /* too small: empty, fails */
    unsigned g[4] = {0};
    CHECK(sw_s(L"0A0B0C0D-0102", L"%08X-%02X%02X", &g[0], &g[1], &g[2]) == 3);
    CHECK(g[0] == 0x0A0B0C0D && g[1] == 1 && g[2] == 2);
}

/* ---- 4: FormatMessageW (B16) ------------------------------------------------------------------ */
static DWORD fmw(DWORD flags, const wchar_t *fmt, wchar_t *buf, DWORD size, ...)
{
    va_list ap;
    va_start(ap, size);
    DWORD r = FormatMessageW(flags | FORMAT_MESSAGE_FROM_STRING, fmt, 0, 0, buf, size, &ap);
    va_end(ap);
    return r;
}
/* FROM_SYSTEM (CA_DebugMgrJSONWriter.cpp GetExceptionDescFromNTDLL): the compat stand-in text
 * "error N" must be terminated even when the stack below it holds garbage */
static __attribute__((noinline)) void dirty_stack(void)
{
    volatile wchar_t junk[4096];
    for (int i = 0; i < 4096; ++i) junk[i] = (i % 97 == 96) ? L'%' : L'Z';
}
static __attribute__((noinline)) void formatmessage_from_system(void)
{
    const DWORD fl = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_FROM_HMODULE;
    wchar_t *p = NULL;
    SetLastError(0);
    DWORD n = FormatMessageW(fl, NULL, 5, 0, (wchar_t *)&p, 0, NULL);
    CHECK(n == 7 && p != NULL);
    if (p) { CHECK_W(p, L"error 5"); LocalFree(p); }
    wchar_t b[64];
    wmemset(b, L'#', 64);
    CHECK(FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, 4294967295u, 0, b, 64, NULL) == 16);
    CHECK_W(b, L"error 4294967295");
    char *a = NULL;
    n = ltc_format_message_a(fl, NULL, 1813, 0, (char *)&a, 0, NULL);
    CHECK(n == 10 && a != NULL);
    if (a) { CHECK_A(a, "error 1813"); LocalFree(a); }
}
static void test_formatmessage()
{
    dirty_stack();
    formatmessage_from_system();
    wchar_t b[256];
    CHECK(fmw(0, L"%1 entered", b, 256, L"Jogador") == 15);
    CHECK_W(b, L"Jogador entered");
    CHECK(fmw(0, L"%2 killed %1", b, 256, L"Alpha", L"Bravo") > 0);
    CHECK_W(b, L"Bravo killed Alpha");
    CHECK(fmw(0, L"%1!d! kills, %2!s!: %3!S!", b, 256, 12, L"wide", "narrow") > 0);
    CHECK_W(b, L"12 kills, wide: narrow");
    CHECK(fmw(0, L"[%1!5d!] [%2!-4s!] [%3!04X!] [%4!lu!]", b, 256, 42, L"ab", 0xBEEF, 7u) > 0);
    CHECK_W(b, L"[   42] [ab  ] [BEEF] [7]");
    CHECK(fmw(0, L"%1!*s!|%2", b, 256, 6, L"pad", L"next") > 0);       /* '*' width (va_list quirk) */
    CHECK_W(b, L"   pad|next");
    CHECK(fmw(0, L"100%% done%nline2\nline3%0 ignored", b, 256) > 0);
    CHECK_W(b, L"100% done\r\nline2\r\nline3");
    CHECK(fmw(0, L"a%rb%tc%.%!", b, 256) > 0);
    CHECK_W(b, L"a\rb\tc.!");
    CHECK(fmw(FORMAT_MESSAGE_IGNORE_INSERTS, L"%1 and %2!d! %%", b, 256) > 0);
    CHECK_W(b, L"%1 and %2!d! %%");
    CHECK(fmw(0, L"%10/%11", b, 256, L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"ten", L"eleven") > 0);
    CHECK_W(b, L"ten/eleven");
    CHECK(fmw(0, L"null: %1", b, 256, (const wchar_t *)NULL) > 0);
    CHECK_W(b, L"null: (null)");

    /* a too small buffer fails and is left untouched */
    wchar_t s[8];
    wmemset(s, L'#', 8);
    SetLastError(0);
    CHECK(fmw(0, L"%1 entered", s, 8, L"Jogador") == 0);
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER && s[0] == L'#');
    /* a lone trailing '%' is invalid */
    SetLastError(0);
    CHECK(fmw(0, L"50%", b, 256) == 0 && GetLastError() == ERROR_INVALID_PARAMETER);

    /* DWORD_PTR argument array */
    DWORD_PTR argv[3] = { (DWORD_PTR)L"Echo", (DWORD_PTR)3, (DWORD_PTR)L"Delta" };
    CHECK(FormatMessageW(FORMAT_MESSAGE_FROM_STRING | FORMAT_MESSAGE_ARGUMENT_ARRAY, L"%3/%1 x%2!d!", 0, 0, b, 256,
                         (va_list *)argv) > 0);
    CHECK_W(b, L"Delta/Echo x3");

    /* ALLOCATE_BUFFER: LocalAlloc'ed, freed with LocalFree */
    wchar_t *p = NULL;
    CHECK(fmw(FORMAT_MESSAGE_ALLOCATE_BUFFER, L"%1 joined", (wchar_t *)&p, 0, L"Charlie") == 14);
    CHECK(p != NULL);
    if (p) { CHECK_W(p, L"Charlie joined"); LocalFree(p); }

    /* the FormatMessageA engine (for win32_user.cpp): s = char*, S = wchar_t*, UTF-8 out */
    char nb[128];
    DWORD_PTR av[2] = { (DWORD_PTR)"Jogador", (DWORD_PTR)L"\x00c7" L"a" };
    CHECK(ltc_format_message_a(FORMAT_MESSAGE_FROM_STRING | FORMAT_MESSAGE_ARGUMENT_ARRAY, "%1 entered %2!S!", 0, 0,
                               nb, sizeof(nb), (va_list *)av) > 0);
    CHECK_A(nb, "Jogador entered \xc3\x87" "a");
}

/* ---- 5/7: clock, tick counts --------------------------------------------------------------------- */
static void test_time()
{
    CHECK(CLOCKS_PER_SEC == 1000);
    CHECK(in_this_image((const void *)&clock));
    /* wall time, not CPU time: a sleeping thread's clock() advances by the time slept */
    uint64_t w0 = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    clock_t c0 = clock();
    Sleep(500);
    clock_t dc = clock() - c0;
    long wall = (long)((clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) - w0) / 1000000ull);
    printf("  clock() across Sleep(500): %ld ms (wall %ld ms)\n", (long)dc, wall);
    CHECK(dc >= 480 && (long)dc <= wall + 2 && (long)dc >= wall - 2);
    CHECK(wall > 520 || dc <= 520); /* +-20 unless the machine overslept the Sleep itself */

    /* GetTickCount counts sleep like Windows: it follows the continuous (sleep-inclusive) clock */
    uint64_t cont = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) / 1000000ull;
    ULONGLONG t64 = GetTickCount64();
    long long diff = (long long)t64 - (long long)cont;
    CHECK(diff >= -20 && diff <= 20);
    CHECK((DWORD)t64 - GetTickCount() <= 20u || GetTickCount() - (DWORD)t64 <= 20u);
    CHECK(timeGetTime() - GetTickCount() <= 2u);
}

/* ---- 6: rand / srand --------------------------------------------------------------------------------- */
static void *rand_thread(void *out)
{
    int *r = (int *)out;
    r[0] = rand();     /* a new thread starts from seed 1 (MSVC _initptd) */
    srand(7);          /* and its seed does not leak into other threads */
    r[1] = rand();
    return NULL;
}
static void test_rand()
{
    CHECK(RAND_MAX == 0x7FFF);
    CHECK(in_this_image((const void *)&rand) && in_this_image((const void *)&srand));
    srand(1);
    int r[5];
    for (int i = 0; i < 5; ++i) r[i] = rand();
    printf("  srand(1): %d %d %d %d %d\n", r[0], r[1], r[2], r[3], r[4]);
    CHECK(r[0] == 41 && r[1] == 18467 && r[2] == 6334 && r[3] == 26500 && r[4] == 19169);
    srand(12345);
    int seq = rand();
    int t[2] = {0, 0};
    pthread_t th;
    pthread_create(&th, NULL, rand_thread, t);
    pthread_join(th, NULL);
    CHECK(t[0] == 41);
    srand(7);
    CHECK(t[1] == rand());
    srand(12345);
    CHECK(rand() == seq);
    for (int i = 0; i < 1000; ++i) { int v = rand(); if (v < 0 || v > RAND_MAX) { CHECK(!"rand out of range"); break; } }
}

/* std::random_shuffle = VC9's: ::rand() (so srand seeds it) and iter_swap(next, first + r % index).
 * Expected permutations computed from VC9 <algorithm> with the MSVC generator. */
static int g_rs_calls[8], g_rs_ncalls = 0;
static int rs_func(int n) /* deterministic generator; records the arguments */
{
    if (g_rs_ncalls < 8) g_rs_calls[g_rs_ncalls] = n;
    ++g_rs_ncalls;
    return 7 * n + 3;
}
static int rs_rand_mod(int n) { return rand() % n; } /* the shape of ObjectSpawnPoint.cpp's Random() */
static bool rs_is(const std::vector<int> &v, const int *want, size_t n)
{
    if (v.size() != n) return false;
    for (size_t i = 0; i < n; ++i) if (v[i] != want[i]) return false;
    return true;
}
static void test_random_shuffle()
{
    std::vector<int> v;
    auto shuffled = [&](unsigned seed) {
        v.clear();
        for (int i = 0; i < 8; ++i) v.push_back(i);
        srand(seed);
        std::random_shuffle(v.begin(), v.end()); /* QuarantineMissionMgr.cpp / CooperativeMissionMgr.cpp */
    };
    static const int w1[8] = {4, 1, 6, 2, 0, 5, 7, 3};
    static const int w12345[8] = {4, 0, 5, 3, 6, 7, 2, 1};
    static const int w999[8] = {7, 3, 0, 4, 6, 5, 2, 1};
    shuffled(1);
    printf("  random_shuffle(8) after srand(1): %d %d %d %d %d %d %d %d\n", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    CHECK(rs_is(v, w1, 8));
    CHECK(rand() == 29358);                       /* exactly 7 rand() calls were consumed */
    shuffled(12345);
    CHECK(rs_is(v, w12345, 8));
    shuffled(999);
    CHECK(rs_is(v, w999, 8));
    /* more than RAND_MAX elements: indices >= 32768 draw two 15-bit chunks */
    std::vector<int> big(40000);
    for (int i = 0; i < 40000; ++i) big[i] = i;
    srand(1);
    std::random_shuffle(big.begin(), big.end());
    long long sum = 0;
    for (int i = 0; i < 40000; ++i) sum += (long long)i * big[i];
    CHECK(big[0] == 37063 && big[1] == 11857 && big[2] == 34858 && big[3] == 23420 && big[4] == 13979);
    CHECK(big[39997] == 23542 && big[39998] == 12493 && big[39999] == 18148 && sum % 1000003 == 86186);
    /* 3 arguments: func(index) % index for index = 2..n (ObjectSpawnPoint.cpp passes a function) */
    std::vector<int> d;
    for (int i = 0; i < 6; ++i) d.push_back(i);
    std::random_shuffle(d.begin(), d.end(), rs_func);
    static const int wd[6] = {2, 1, 0, 5, 3, 4};
    CHECK(rs_is(d, wd, 6));
    CHECK(g_rs_ncalls == 5 && g_rs_calls[0] == 2 && g_rs_calls[1] == 3 && g_rs_calls[4] == 6);
    for (int i = 0; i < 8; ++i) v[i] = i;
    srand(1);
    std::random_shuffle(v.begin(), v.end(), rs_rand_mod); /* rand() % n, then % index: same as above */
    CHECK(rs_is(v, w1, 8));
    /* unqualified (using namespace std) and empty ranges */
    {
        using namespace std;
        for (int i = 0; i < 8; ++i) v[i] = i;
        srand(1);
        random_shuffle(v.begin(), v.end());
        CHECK(rs_is(v, w1, 8));
        srand(1);
        random_shuffle(v.begin(), v.begin());
        random_shuffle(v.begin(), v.begin(), rs_func);
        CHECK(rand() == 41 && g_rs_ncalls == 5);
    }
}

/* ---- 8: NULL paths -------------------------------------------------------------------------------- */
/* stderr of fn() (the [compat] invalid parameter lines) */
static std::string stderr_of(void (*fn)(void))
{
    fflush(stderr);
    const char *td = getenv("TMPDIR");
    std::string tp = std::string(td && *td ? td : "/tmp") + "/ltc_stderr_XXXXXX";
    std::vector<char> t(tp.begin(), tp.end());
    t.push_back(0);
    int fd = mkstemp(t.data());
    if (fd < 0) return "<mkstemp failed>";
    int saved = dup(2);
    dup2(fd, 2);
    fn();
    fflush(stderr);
    dup2(saved, 2);
    close(saved);
    std::string out;
    char b[512];
    ssize_t n;
    lseek(fd, 0, SEEK_SET);
    while ((n = read(fd, b, sizeof(b))) > 0) out.append(b, (size_t)n);
    close(fd);
    unlink(t.data());
    return out;
}
static int g_null_rc[4];
static void null_crt_calls(void)
{
    errno = 0;
    g_null_rc[0] = fopen(NULL, "rb") == NULL && errno == EINVAL;
    errno = 0;
    g_null_rc[1] = remove(NULL) == -1 && errno == EINVAL;
    errno = 0;
    g_null_rc[2] = rename(NULL, "x") == -1 && errno == EINVAL && rename("x", NULL) == -1;
    errno = 0;
    g_null_rc[3] = _unlink(NULL) == -1 && errno == EINVAL;
}
static void test_null_paths()
{
    SetLastError(0);
    CHECK(SetFileAttributesA(NULL, FILE_ATTRIBUTE_NORMAL) == FALSE && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(0);
    CHECK(GetFileAttributesA(NULL) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(0);
    CHECK(DeleteFileA(NULL) == FALSE && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(0);
    CHECK(CreateDirectoryA(NULL, NULL) == FALSE && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(0);
    CHECK(RemoveDirectoryA(NULL) == FALSE && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(0);
    CHECK(SetCurrentDirectoryA(NULL) == FALSE && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(0);
    CHECK(CopyFileA(NULL, "x", FALSE) == FALSE && MoveFileA("x", NULL) == FALSE && GetLastError() == ERROR_INVALID_PARAMETER);
    WIN32_FIND_DATAA fd;
    SetLastError(0);
    CHECK(FindFirstFileA(NULL, &fd) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER);
    WIN32_FIND_DATAW fdw;
    SetLastError(0);
    CHECK(FindFirstFileW(NULL, &fdw) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(GetFullPathNameA(NULL, 0, NULL, NULL) == 0);
    SetLastError(0);
    CHECK(LoadLibraryA(NULL) == NULL && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(0);
    CHECK(LoadLibraryW(NULL) == NULL && GetLastError() == ERROR_INVALID_PARAMETER);
    /* the CRT functions report like crt_compat.cpp's: one [compat] line each, EINVAL */
    std::string err = stderr_of(null_crt_calls);
    CHECK(g_null_rc[0] && g_null_rc[1] && g_null_rc[2] && g_null_rc[3]);
    CHECK(err.find("[compat] fopen: null argument") != std::string::npos);
    CHECK(err.find("[compat] remove: null argument") != std::string::npos);
    CHECK(err.find("[compat] rename: null argument") != std::string::npos);
    CHECK(err.find("[compat] _unlink: null path") != std::string::npos);
    fprintf(stderr, "  (the [compat] lines below are expected: MSVC raises invalid parameter)\n");
    errno = 0;
    CHECK(_access(NULL, 0) == -1 && errno == EINVAL);
    CHECK(_mkdir(NULL) == -1 && _rmdir(NULL) == -1 && _chdir(NULL) == -1);
    struct _finddata_t fi;
    CHECK(_findfirst(NULL, &fi) == -1);
    FILE *fp = (FILE *)1;
    CHECK(fopen_s(&fp, NULL, "rb") == EINVAL && fp == NULL);
    char dir[16];
    _splitpath(NULL, NULL, dir, NULL, NULL);
}

/* ---- 9: ltc_resolve_path + fopen/remove/rename ------------------------------------------------- */
static std::string resolved(const char *in, int forWrite = 0)
{
    char out[PATH_MAX];
    return ltc_resolve_path(in, out, sizeof(out), forWrite) == 0 ? std::string(out) : std::string("<error>");
}
static void touch(const char *p, const char *text)
{
    FILE *f = fopen(p, "wb");
    if (f) { fputs(text, f); fclose(f); }
}
static void raw_touch(const char *p, const char *text) /* no path resolution */
{
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { write(fd, text, strlen(text)); close(fd); }
}
static std::string slurp(const char *p)
{
    std::string s;
    FILE *f = fopen(p, "rb");
    if (!f) return "<missing>";
    char b[256];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
    fclose(f);
    return s;
}
extern "C" void ltc_hostpath_simulate_case_sensitive(int on); /* hostpath.cpp test hook */

static std::string make_temp_dir(const char *name)
{
    const char *tdir = getenv("TMPDIR");
    std::string t = tdir && *tdir ? tdir : "/tmp";
    while (t.size() > 1 && t.back() == '/') t.pop_back();
    t += "/";
    t += name;
    std::vector<char> v(t.begin(), t.end());
    v.push_back(0);
    return mkdtemp(v.data()) ? std::string(v.data()) : std::string();
}
static int count_entries(const char *dir)
{
    int n = 0;
    if (DIR *d = opendir(dir)) {
        while (struct dirent *e = readdir(d)) if (e->d_name[0] != '.') ++n;
        closedir(d);
    }
    return n;
}
/* exact and case-insensitive lookups and MSVC remove/rename/MoveFile in a fresh tree under root.
 * realCS: root is on a case-sensitive volume (names differing by case are separate entries). */
static void scratch_tree(const char *root, const char *label, bool realCS)
{
    printf("  scratch tree (%s): %s\n", label, root);
    int fail0 = g_fail;
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd)) || chdir(root) != 0) { CHECK(!"chdir to the scratch tree"); return; }
    mkdir("Sub", 0755);
    mkdir("Sub/Deep Dir", 0755);
    touch("Sub/File.TXT", "one");
    CHECK(resolved("sub\\file.txt") == "Sub/File.TXT");
    CHECK(resolved("Sub\\File.TXT") == "Sub/File.TXT");
    CHECK(resolved("SUB\\deep dir\\..\\FILE.txt") == "Sub/Deep Dir/../File.TXT");
    CHECK(resolved(".\\sub\\\\file.txt") == "./Sub/File.TXT");
    CHECK(resolved("sub\\missing\\file.txt") == "Sub/missing/file.txt");
    std::string abs = std::string(root) + "\\SUB\\File.txt";
    CHECK(resolved(abs.c_str()) == std::string(root) + "/Sub/File.TXT");
    char tiny[4];
    CHECK(ltc_resolve_path("sub\\file.txt", tiny, sizeof(tiny), 0) == -1);
    CHECK(ltc_resolve_path(NULL, tiny, sizeof(tiny), 0) == -1);

    CHECK(slurp("SUB\\file.txt") == "one");
    touch("sub\\FILE.txt", "two");                                            /* overwrites File.TXT */
    CHECK(slurp("Sub/File.TXT") == "two");
    touch("sub\\New.txt", "new");                                             /* new name as given */
    CHECK(access("Sub/New.txt", F_OK) == 0);
    if (realCS) {
        /* nothing was created under another spelling ("sub/", "Sub/FILE.txt") */
        CHECK(access("sub", F_OK) != 0 && count_entries(".") == 1 && count_entries("Sub") == 3);
        /* case variants (made with open(2): fopen would reuse the first one, as on Windows):
         * the exact name wins, otherwise the strcmp-smallest variant */
        raw_touch("Sub/b.txt", "lower");
        raw_touch("Sub/B.txt", "upper");
        CHECK(count_entries("Sub") == 5);
        touch("sub\\B.TXT", "upper");                                         /* reuses B.txt */
        CHECK(count_entries("Sub") == 5);
        CHECK(resolved("Sub\\b.txt") == "Sub/b.txt" && resolved("SUB\\B.txt") == "Sub/B.txt");
        CHECK(resolved("sub\\b.TXT") == "Sub/B.txt");
        CHECK(slurp("sub\\b.txt") == "lower" && slurp("sub\\b.TXT") == "upper");
        CHECK(remove("Sub\\b.txt") == 0 && remove("Sub\\B.txt") == 0);
    }

    errno = 0;
    CHECK(rename("sub\\new.txt", "SUB\\file.txt") == -1 && errno == EEXIST); /* never replaces */
    CHECK(slurp("Sub/File.TXT") == "two");
    SetLastError(0);
    CHECK(MoveFileA("sub\\new.txt", "SUB\\file.txt") == FALSE && GetLastError() == ERROR_ALREADY_EXISTS);
    SetLastError(0);
    CHECK(MoveFileA("sub\\absent.txt", "sub\\x.txt") == FALSE && GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(rename("sub\\new.txt", "sub\\Renamed.txt") == 0 && access("Sub/Renamed.txt", F_OK) == 0);
    CHECK(rename("sub\\renamed.txt", "sub\\RENAMED.TXT") == 0);              /* case-only rename */
    CHECK(resolved("sub\\renamed.txt") == "Sub/RENAMED.TXT");
    if (realCS) CHECK(access("Sub/Renamed.txt", F_OK) != 0);
    errno = 0;
    CHECK(remove("SUB\\DEEP DIR") == -1 && errno == EACCES);                 /* files only */
    errno = 0;
    CHECK(_unlink("sub\\deep dir") == -1 && errno == EACCES);                /* MSVC _unlink = remove */
    CHECK(remove("sub\\renamed.txt") == 0 && access("Sub/RENAMED.TXT", F_OK) != 0);
    CHECK(MoveFileA("sub\\file.txt", "Sub\\Moved.txt") == TRUE && access("Sub/Moved.txt", F_OK) == 0);
    CHECK(CopyFileA("sub\\moved.txt", "SUB\\copy.txt", TRUE) == TRUE && slurp("Sub/copy.txt") == "two");
    CHECK(DeleteFileA("sub\\COPY.TXT") == TRUE && _unlink("sub\\moved.TXT") == 0);
    CHECK(RemoveDirectoryA("sub\\deep dir") == TRUE && RemoveDirectoryA("SUB") == TRUE);
    CHECK(count_entries(".") == 0);
    chdir(cwd);
    if (g_fail != fail0) printf("  (failures above: scratch tree %s)\n", label);
}

static void test_paths()
{
    char cwd[PATH_MAX];
    CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
    CHECK(in_this_image((const void *)&fopen) && in_this_image((const void *)&rename));

    /* the game directory */
    if (chdir(g_game.c_str()) == 0) {
        std::string r = resolved("Game\\ETC\\cartlist.txt");
        printf("  ltc_resolve_path(\"Game\\\\ETC\\\\cartlist.txt\") = %s\n", r.c_str());
        CHECK(r == "Game/Etc/CartList.txt");
        CHECK(resolved("game\\etc\\") == "Game/Etc/");
        CHECK(resolved("PROFILES\\PLAYER.TXT") == "Profiles/player.txt");
        CHECK(resolved("Game\\Etc\\NoSuchDir\\new.txt", 1) == "Game/Etc/NoSuchDir/new.txt");
        FILE *f = fopen("GAME\\etc\\CARTLIST.TXT", "rb");                  /* fopen resolves too */
        CHECK(f != NULL);
        if (f) fclose(f);
        CHECK(GetFileAttributesA("game\\ETC") == FILE_ATTRIBUTE_DIRECTORY);
        CHECK(_access("game\\Etc\\cartlist.txt", 0) == 0);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA("game\\etc\\Cart*.txt", &fd);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE) { CHECK_A(fd.cFileName, "CartList.txt"); FindClose(h); }
    } else {
        printf("  FAIL: cannot chdir to the game directory %s\n", g_game.c_str());
        ++g_fail;
    }

    chdir(cwd);

    /* a scratch tree on the default volume, the same tree with the case-sensitive lookup path
     * forced, and (when hdiutil can make one) a real case-sensitive APFS volume */
    std::string tmp = make_temp_dir("ltc_hostpath_XXXXXX");
    CHECK(!tmp.empty());
    if (!tmp.empty()) {
        scratch_tree(tmp.c_str(), "default volume", false);
        ltc_hostpath_simulate_case_sensitive(1);
        scratch_tree(tmp.c_str(), "simulated case-sensitive", false);
        ltc_hostpath_simulate_case_sensitive(0);
        rmdir(tmp.c_str());
    }
    if (getenv("LTC_TEST_NO_HDIUTIL")) {
        printf("  SKIP case-sensitive APFS image (LTC_TEST_NO_HDIUTIL)\n");
    } else if (!(tmp = make_temp_dir("ltc_cs_XXXXXX")).empty()) {
        std::string img = tmp + "/cs.sparseimage", mnt = tmp + "/mnt";
        mkdir(mnt.c_str(), 0755);
        std::string cmd = "hdiutil create -quiet -size 4m -fs 'Case-sensitive APFS' -type SPARSE -volname LtcCaseTest '" +
                          img + "' >/dev/null 2>&1 && hdiutil attach -quiet -nobrowse -noautoopen -mountpoint '" + mnt +
                          "' '" + img + "' >/dev/null 2>&1";
        if (system(cmd.c_str()) == 0 && pathconf(mnt.c_str(), _PC_CASE_SENSITIVE) == 1)
            scratch_tree(mnt.c_str(), "case-sensitive APFS image", true);
        else
            printf("  SKIP case-sensitive APFS image (hdiutil create/attach failed)\n");
        system(("hdiutil detach -quiet -force '" + mnt + "' >/dev/null 2>&1").c_str());
        unlink(img.c_str());
        rmdir(mnt.c_str());
        rmdir(tmp.c_str());
    }
}

/* ---- per-thread state without __thread (B28) ------------------------------------------------- */
static void *lasterror_thread(void *out)
{
    DWORD *r = (DWORD *)out;
    r[0] = GetLastError();                         /* a fresh thread starts at 0 */
    SetLastError(99);
    r[1] = GetLastError();
    r[2] = _controlfp(0, 0) & _MCW_PC;             /* MSVC default precision per thread */
    return NULL;
}
static uint32_t macho_flags(const char *path, bool *ok)
{
    struct mach_header_64 h;
    memset(&h, 0, sizeof(h));
    int fd = open(path, O_RDONLY);
    *ok = fd >= 0 && read(fd, &h, sizeof(h)) == (ssize_t)sizeof(h) && h.magic == MH_MAGIC_64;
    if (fd >= 0) close(fd);
    return h.flags;
}
static void test_tls_and_unload()
{
    SetLastError(1234);
    _controlfp(_PC_24, _MCW_PC);
    DWORD r[3] = {7, 7, 7};
    pthread_t th;
    pthread_create(&th, NULL, lasterror_thread, r);
    pthread_join(th, NULL);
    CHECK(r[0] == 0 && r[1] == 99 && r[2] == _PC_53);
    CHECK(GetLastError() == 1234);
    CHECK((_controlfp(0, 0) & _MCW_PC) == _PC_24);
    _controlfp(_PC_53, _MCW_PC);

    bool ok;
    const char *mods[] = { "Object.dylib", "CShell.dylib", "ClientFx.dylib" };
    for (const char *m : mods) {
        std::string p = g_modules + "/" + m;
        uint32_t fl = macho_flags(p.c_str(), &ok);
        if (!ok && g_modules_explicit) { /* make test passes the directory: the checks must run */
            printf("  FAIL %s is not built (run make game first)\n", p.c_str());
            ++g_checks;
            ++g_fail;
            continue;
        }
        if (!ok) { printf("  SKIP %s (not built)\n", p.c_str()); continue; }
        printf("  %s: MH_HAS_TLV_DESCRIPTORS %s\n", m, (fl & MH_HAS_TLV_DESCRIPTORS) ? "SET" : "clear");
        CHECK(!(fl & MH_HAS_TLV_DESCRIPTORS));
    }
    /* Object.dylib must be unloadable (a second match reloads fresh module state) */
    std::string obj = g_modules + "/Object.dylib";
    macho_flags(obj.c_str(), &ok);
    if (ok) {
        void *h = dlopen(obj.c_str(), RTLD_NOW | RTLD_LOCAL);
        CHECK(h != NULL);
        if (!h) printf("  dlopen: %s\n", dlerror());
        if (h) {
            CHECK(dlsym(h, "ObjectDLLSetup") != NULL);
            CHECK(dlclose(h) == 0);
            void *again = dlopen(obj.c_str(), RTLD_NOW | RTLD_NOLOAD);
            printf("  Object.dylib after dlclose: %s\n", again ? "still loaded" : "unloaded");
            CHECK(again == NULL);
            if (again) dlclose(again);
        }
        /* std::random_shuffle in the game is VC9's (::rand), not libc++'s own generator */
        std::string cmd = "nm -m '" + obj + "' 2>/dev/null | /usr/bin/grep -c -e __rs_get -e __rs_default";
        int n = -1;
        if (FILE *pp = popen(cmd.c_str(), "r")) {
            if (fscanf(pp, "%d", &n) != 1) n = -1;
            pclose(pp);
        }
        printf("  Object.dylib libc++ random_shuffle generator imports: %d\n", n);
        CHECK(n == 0);
    }
}

int main(int argc, char **argv)
{
    g_game = argc > 1 ? argv[1] : "../MacPort/Client";
    g_modules = argc > 2 ? argv[2] : "build/game";
    g_modules_explicit = argc > 2;
    if (!g_modules.empty() && g_modules[0] != '/') { /* relative to the starting directory */
        char cwd[PATH_MAX];
        if (getcwd(cwd, sizeof(cwd))) g_modules = std::string(cwd) + "/" + g_modules;
    }
    printf("test_msvc_crt: game %s, modules %s\n", g_game.c_str(), g_modules.c_str());
    test_narrow_stdio();
    test_clientfx_text();
    test_swscanf();
    test_formatmessage();
    test_time();
    test_rand();
    test_random_shuffle();
    test_null_paths();
    test_paths();
    test_tls_and_unload();
    printf("test_msvc_crt: %d checks, %d failed\n", g_checks, g_fail);
    if (g_fail) return 1;
    printf("test_msvc_crt: OK\n");
    return 0;
}
