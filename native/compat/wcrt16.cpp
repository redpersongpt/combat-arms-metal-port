/*
 * wcrt16.cpp - 16-bit wchar_t runtime (see wcrt16.h for the rationale).
 *
 * MUST be compiled with -fshort-wchar -fno-builtin: the functions below carry the libSystem
 * names (wcslen, swprintf, ...) and the optimizer would otherwise turn their loops back into
 * calls to themselves.
 *
 * Written in C++ (but every function has C linkage) because Apple's <wchar.h> poisons the wide
 * function names in C translation units built with -fshort-wchar. <wchar.h> is deliberately not
 * included; the ISO prototypes are declared below.
 */
#define LTCOMPAT_WCRT16_IMPL 1
#include "wcrt16.h"
#include "crt_compat.h" /* SetLastError, ERROR_* (FormatMessageW) */

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern "C" {

size_t wcslen(const wchar_t *s);
size_t wcsnlen(const wchar_t *s, size_t max);
wchar_t *wcscpy(wchar_t *dst, const wchar_t *src);
wchar_t *wcsncpy(wchar_t *dst, const wchar_t *src, size_t n);
wchar_t *wcscat(wchar_t *dst, const wchar_t *src);
wchar_t *wcsncat(wchar_t *dst, const wchar_t *src, size_t n);
int wcscmp(const wchar_t *a, const wchar_t *b);
int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *wcschr(const wchar_t *s, wchar_t c);
wchar_t *wcsrchr(const wchar_t *s, wchar_t c);
wchar_t *wcsstr(const wchar_t *hay, const wchar_t *needle);
size_t wcsspn(const wchar_t *s, const wchar_t *set);
size_t wcscspn(const wchar_t *s, const wchar_t *set);
wchar_t *wcspbrk(const wchar_t *s, const wchar_t *set);
wchar_t *wcstok(wchar_t *s, const wchar_t *delim, wchar_t **ctx);
wchar_t *wcsdup(const wchar_t *s);
wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n);
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n);
wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n);
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n);
long wcstol(const wchar_t *s, wchar_t **end, int base);
unsigned long wcstoul(const wchar_t *s, wchar_t **end, int base);
long long wcstoll(const wchar_t *s, wchar_t **end, int base);
unsigned long long wcstoull(const wchar_t *s, wchar_t **end, int base);
double wcstod(const wchar_t *s, wchar_t **end);
float wcstof(const wchar_t *s, wchar_t **end);
int swprintf(wchar_t *buf, size_t count, const wchar_t *fmt, ...);
int vswprintf(wchar_t *buf, size_t count, const wchar_t *fmt, va_list ap);
int wprintf(const wchar_t *fmt, ...);
int vwprintf(const wchar_t *fmt, va_list ap);
int fwprintf(FILE *fp, const wchar_t *fmt, ...);
int vfwprintf(FILE *fp, const wchar_t *fmt, va_list ap);

/* ========================================================================================== */
/* string primitives                                                                          */
/* ========================================================================================== */

size_t wcslen(const wchar_t *s)
{
    const wchar_t *p = s;
    while (*p) ++p;
    return (size_t)(p - s);
}

size_t wcsnlen(const wchar_t *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n]) ++n;
    return n;
}

wchar_t *wcscpy(wchar_t *dst, const wchar_t *src)
{
    wchar_t *d = dst;
    while ((*d++ = *src++) != 0) {}
    return dst;
}

wchar_t *wcsncpy(wchar_t *dst, const wchar_t *src, size_t n)
{
    size_t i = 0;
    for (; i < n && src[i]; ++i) dst[i] = src[i];
    for (; i < n; ++i) dst[i] = 0;
    return dst;
}

wchar_t *wcscat(wchar_t *dst, const wchar_t *src)
{
    wcscpy(dst + wcslen(dst), src);
    return dst;
}

wchar_t *wcsncat(wchar_t *dst, const wchar_t *src, size_t n)
{
    wchar_t *d = dst + wcslen(dst);
    size_t i = 0;
    for (; i < n && src[i]; ++i) d[i] = src[i];
    d[i] = 0;
    return dst;
}

int wcscmp(const wchar_t *a, const wchar_t *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return (int)(unsigned short)*a - (int)(unsigned short)*b;
}

int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n; --n, ++a, ++b) {
        if (*a != *b) return (int)(unsigned short)*a - (int)(unsigned short)*b;
        if (!*a) return 0;
    }
    return 0;
}

static inline unsigned ltc_wlower(wchar_t c)
{
    /* MSVC _wcsicmp in the "C" locale folds ASCII only; towlower() handles more but stays
     * deterministic for the BMP. */
    return (unsigned)towlower((wint_t)(unsigned short)c);
}

int _wcsicmp(const wchar_t *a, const wchar_t *b)
{
    unsigned ca, cb;
    do {
        ca = ltc_wlower(*a++);
        cb = ltc_wlower(*b++);
    } while (ca && ca == cb);
    return (int)ca - (int)cb;
}

int _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n; --n) {
        unsigned ca = ltc_wlower(*a++), cb = ltc_wlower(*b++);
        if (ca != cb) return (int)ca - (int)cb;
        if (!ca) return 0;
    }
    return 0;
}

int wcsicmp(const wchar_t *a, const wchar_t *b) { return _wcsicmp(a, b); }
int wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n) { return _wcsnicmp(a, b, n); }

wchar_t *wcschr(const wchar_t *s, wchar_t c)
{
    for (;; ++s) {
        if (*s == c) return (wchar_t *)s;
        if (!*s) return NULL;
    }
}

wchar_t *wcsrchr(const wchar_t *s, wchar_t c)
{
    const wchar_t *last = NULL;
    for (;; ++s) {
        if (*s == c) last = s;
        if (!*s) return (wchar_t *)last;
    }
}

wchar_t *wcsstr(const wchar_t *hay, const wchar_t *needle)
{
    size_t n = wcslen(needle);
    if (!n) return (wchar_t *)hay;
    for (; *hay; ++hay)
        if (*hay == *needle && wcsncmp(hay, needle, n) == 0) return (wchar_t *)hay;
    return NULL;
}

size_t wcsspn(const wchar_t *s, const wchar_t *set)
{
    size_t n = 0;
    while (s[n] && wcschr(set, s[n])) ++n;
    return n;
}

size_t wcscspn(const wchar_t *s, const wchar_t *set)
{
    size_t n = 0;
    while (s[n] && !wcschr(set, s[n])) ++n;
    return n;
}

wchar_t *wcspbrk(const wchar_t *s, const wchar_t *set)
{
    for (; *s; ++s)
        if (wcschr(set, *s)) return (wchar_t *)s;
    return NULL;
}

wchar_t *wcstok(wchar_t *s, const wchar_t *delim, wchar_t **ctx)
{
    if (!s) s = *ctx;
    if (!s) return NULL;
    s += wcsspn(s, delim);
    if (!*s) { *ctx = NULL; return NULL; }
    wchar_t *end = s + wcscspn(s, delim);
    if (*end) { *end = 0; *ctx = end + 1; }
    else *ctx = NULL;
    return s;
}

wchar_t *wcsdup(const wchar_t *s)
{
    size_t n = (wcslen(s) + 1) * sizeof(wchar_t);
    wchar_t *d = (wchar_t *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}
wchar_t *_wcsdup(const wchar_t *s) { return wcsdup(s); }

wchar_t *_wcslwr(wchar_t *s)
{
    for (wchar_t *p = s; *p; ++p) *p = (wchar_t)towlower((wint_t)(unsigned short)*p);
    return s;
}

wchar_t *_wcsupr(wchar_t *s)
{
    for (wchar_t *p = s; *p; ++p) *p = (wchar_t)towupper((wint_t)(unsigned short)*p);
    return s;
}

wchar_t *_wcsrev(wchar_t *s)
{
    size_t n = wcslen(s);
    for (size_t i = 0; i < n / 2; ++i) { wchar_t t = s[i]; s[i] = s[n - 1 - i]; s[n - 1 - i] = t; }
    return s;
}

wchar_t *_wcsset(wchar_t *s, wchar_t c)
{
    for (wchar_t *p = s; *p; ++p) *p = c;
    return s;
}

/* ---- wmem* ---------------------------------------------------------------------------------- */
wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n) { memcpy(d, s, n * sizeof(wchar_t)); return d; }
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n) { memmove(d, s, n * sizeof(wchar_t)); return d; }
wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n) { for (size_t i = 0; i < n; ++i) d[i] = c; return d; }
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        if (s[i] == c) return (wchar_t *)(s + i);
    return NULL;
}

/* ========================================================================================== */
/* number conversion: narrow the ASCII prefix and use the narrow C library                   */
/* ========================================================================================== */

#define LTC_NUMBUF 128

/* Copies the leading whitespace-skipped ASCII run of s into buf. Returns the number of wide
 * units skipped as leading whitespace in *skipped. */
static void ltc_narrow_num(const wchar_t *s, char *buf, size_t *skipped)
{
    size_t i = 0, k = 0;
    while (s[i] && iswspace((wint_t)(unsigned short)s[i])) ++i;
    *skipped = i;
    while (s[i] && (unsigned short)s[i] < 128 && k < LTC_NUMBUF - 1) buf[k++] = (char)s[i++];
    buf[k] = 0;
}

#define LTC_WSTRTO(name, type, call)                                                  \
    type name(const wchar_t *s, wchar_t **end, int base)                              \
    {                                                                                 \
        char buf[LTC_NUMBUF], *e;                                                     \
        size_t skip;                                                                  \
        ltc_narrow_num(s, buf, &skip);                                                \
        type v = call(buf, &e, base);                                                 \
        if (end) *end = (e == buf) ? (wchar_t *)s : (wchar_t *)(s + skip + (e - buf)); \
        return v;                                                                     \
    }
LTC_WSTRTO(wcstol, long, strtol)
LTC_WSTRTO(wcstoul, unsigned long, strtoul)
LTC_WSTRTO(wcstoll, long long, strtoll)
LTC_WSTRTO(wcstoull, unsigned long long, strtoull)

double wcstod(const wchar_t *s, wchar_t **end)
{
    char buf[LTC_NUMBUF], *e;
    size_t skip;
    ltc_narrow_num(s, buf, &skip);
    double v = strtod(buf, &e);
    if (end) *end = (e == buf) ? (wchar_t *)s : (wchar_t *)(s + skip + (e - buf));
    return v;
}

float wcstof(const wchar_t *s, wchar_t **end) { return (float)wcstod(s, end); }

int _wtoi(const wchar_t *s) { return (int)wcstol(s, NULL, 10); }
long _wtol(const wchar_t *s) { return wcstol(s, NULL, 10); }
long long _wtoi64(const wchar_t *s) { return wcstoll(s, NULL, 10); }
double _wtof(const wchar_t *s) { return wcstod(s, NULL); }

static wchar_t *ltc_utow(unsigned long long v, int neg, wchar_t *buf, int radix)
{
    wchar_t tmp[72];
    int n = 0;
    if (radix < 2 || radix > 36) radix = 10;
    do {
        int d = (int)(v % (unsigned)radix);
        tmp[n++] = (wchar_t)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned)radix;
    } while (v);
    wchar_t *p = buf;
    if (neg) *p++ = '-';
    while (n) *p++ = tmp[--n];
    *p = 0;
    return buf;
}

/* MSVC: negative values are only signed in radix 10; other radices print the two's complement */
wchar_t *_itow(int v, wchar_t *buf, int radix)
{
    if (radix == 10 && v < 0) return ltc_utow(0ull - (unsigned long long)(long long)v, 1, buf, 10);
    return ltc_utow((unsigned)v, 0, buf, radix);
}
wchar_t *_ltow(long v, wchar_t *buf, int radix) { return _itow((int)v, buf, radix); }
wchar_t *_ultow(unsigned long v, wchar_t *buf, int radix) { return ltc_utow((uint32_t)v, 0, buf, radix); }
wchar_t *_i64tow(long long v, wchar_t *buf, int radix)
{
    if (radix == 10 && v < 0) return ltc_utow(0ull - (unsigned long long)v, 1, buf, 10);
    return ltc_utow((unsigned long long)v, 0, buf, radix);
}
wchar_t *_ui64tow(unsigned long long v, wchar_t *buf, int radix) { return ltc_utow(v, 0, buf, radix); }

/* ========================================================================================== */
/* UTF-8 <-> UTF-16                                                                           */
/* ========================================================================================== */

/* Decodes one code point from UTF-8; returns bytes consumed (>=1). Invalid -> U+FFFD. */
static size_t ltc_utf8_decode(const unsigned char *s, size_t len, uint32_t *cp)
{
    unsigned c = s[0];
    if (c < 0x80) { *cp = c; return 1; }
    size_t need;
    uint32_t v, min;
    if ((c & 0xE0) == 0xC0) { need = 1; v = c & 0x1F; min = 0x80; }
    else if ((c & 0xF0) == 0xE0) { need = 2; v = c & 0x0F; min = 0x800; }
    else if ((c & 0xF8) == 0xF0) { need = 3; v = c & 0x07; min = 0x10000; }
    else { *cp = 0xFFFD; return 1; }
    if (need >= len) { *cp = 0xFFFD; return 1; }
    for (size_t i = 1; i <= need; ++i) {
        if ((s[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        v = (v << 6) | (s[i] & 0x3F);
    }
    if (v < min || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) v = 0xFFFD;
    *cp = v;
    return need + 1;
}

size_t ltc_utf8_to_utf16(wchar_t *dst, size_t dstcount, const char *src, size_t srclen)
{
    const unsigned char *s = (const unsigned char *)src;
    if (srclen == (size_t)-1) srclen = strlen(src);
    size_t i = 0, n = 0, written = 0;
    int full = 0;
    while (i < srclen) {
        uint32_t cp;
        wchar_t u[2];
        size_t k = 1;
        i += ltc_utf8_decode(s + i, srclen - i, &cp);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            u[0] = (wchar_t)(0xD800 + (cp >> 10));
            u[1] = (wchar_t)(0xDC00 + (cp & 0x3FF));
            k = 2;
        } else {
            u[0] = (wchar_t)cp;
        }
        if (dst && !full) {
            if (n + k < dstcount) { dst[n] = u[0]; if (k == 2) dst[n + 1] = u[1]; written = n + k; }
            else full = 1;
        }
        n += k;
    }
    if (dst && dstcount) dst[written] = 0;
    return n;
}

/* encodes cp into out (>= 4 bytes), returns length */
static size_t ltc_utf8_encode(uint32_t cp, char *out)
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F)); return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* decodes one code point from UTF-16, returns units consumed */
static size_t ltc_utf16_decode(const wchar_t *s, size_t len, uint32_t *cp)
{
    unsigned c = (unsigned short)s[0];
    if (c >= 0xD800 && c <= 0xDBFF && len > 1) {
        unsigned d = (unsigned short)s[1];
        if (d >= 0xDC00 && d <= 0xDFFF) { *cp = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); return 2; }
    }
    *cp = (c >= 0xD800 && c <= 0xDFFF) ? 0xFFFD : c;
    return 1;
}

size_t ltc_utf16_to_utf8(char *dst, size_t dstcount, const wchar_t *src, size_t srclen)
{
    if (srclen == (size_t)-1) srclen = wcslen(src);
    size_t i = 0, n = 0, written = 0;
    int full = 0; /* once a code point did not fit, stop writing (never split a sequence) */
    while (i < srclen) {
        uint32_t cp;
        char enc[4];
        i += ltc_utf16_decode(src + i, srclen - i, &cp);
        size_t k = ltc_utf8_encode(cp, enc);
        if (dst && !full) {
            if (n + k < dstcount) { memcpy(dst + n, enc, k); written = n + k; }
            else full = 1;
        }
        n += k;
    }
    if (dst && dstcount) dst[written] = 0;
    return n;
}

/* mbstowcs/wcstombs: the port's multibyte encoding is UTF-8 */
size_t mbstowcs(wchar_t *dst, const char *src, size_t n)
{
    if (!dst) return ltc_utf8_to_utf16(NULL, 0, src, (size_t)-1);
    size_t need = ltc_utf8_to_utf16(NULL, 0, src, (size_t)-1);
    if (need < n) { ltc_utf8_to_utf16(dst, n, src, (size_t)-1); return need; }
    /* not enough room: fill n units, no terminator (C semantics) */
    wchar_t *tmp = (wchar_t *)malloc((need + 1) * sizeof(wchar_t));
    if (!tmp) return (size_t)-1;
    ltc_utf8_to_utf16(tmp, need + 1, src, (size_t)-1);
    memcpy(dst, tmp, n * sizeof(wchar_t));
    free(tmp);
    return n;
}

size_t wcstombs(char *dst, const wchar_t *src, size_t n)
{
    size_t need = ltc_utf16_to_utf8(NULL, 0, src, (size_t)-1);
    if (!dst) return need;
    if (need < n) { ltc_utf16_to_utf8(dst, n, src, (size_t)-1); return need; }
    char *tmp = (char *)malloc(need + 1);
    if (!tmp) return (size_t)-1;
    ltc_utf16_to_utf8(tmp, need + 1, src, (size_t)-1);
    memcpy(dst, tmp, n);
    free(tmp);
    return n;
}

int mbtowc(wchar_t *dst, const char *s, size_t n)
{
    if (!s) return 0;
    if (!n) return -1;
    if (!*s) { if (dst) *dst = 0; return 0; }
    uint32_t cp;
    size_t used = ltc_utf8_decode((const unsigned char *)s, n, &cp);
    if (dst) *dst = (wchar_t)(cp > 0xFFFF ? 0xFFFD : cp);
    return (int)used;
}

int wctomb(char *s, wchar_t wc)
{
    if (!s) return 0;
    uint32_t cp = (unsigned short)wc;
    if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
    return (int)ltc_utf8_encode(cp, s);
}

/* ========================================================================================== */
/* MSVC-semantics formatter                                                                   */
/* ========================================================================================== */

typedef struct {
    int      wide;     /* output units are wchar_t (1) or char (0) */
    void    *buf;
    size_t   cap;      /* units that may be written */
    size_t   len;      /* units produced so far (may exceed cap) */
} ltc_sink;

static void sink_unit(ltc_sink *k, unsigned u)
{
    if (k->len < k->cap) {
        if (k->wide) ((wchar_t *)k->buf)[k->len] = (wchar_t)u;
        else ((char *)k->buf)[k->len] = (char)u;
    }
    k->len++;
}

static void sink_pad(ltc_sink *k, size_t n, unsigned c) { while (n--) sink_unit(k, c); }

/* emits an ASCII/UTF-8 narrow run into the sink (decoding UTF-8 when the sink is wide) */
static void sink_narrow(ltc_sink *k, const char *s, size_t n)
{
    if (!k->wide) { for (size_t i = 0; i < n; ++i) sink_unit(k, (unsigned char)s[i]); return; }
    size_t i = 0;
    while (i < n) {
        uint32_t cp;
        i += ltc_utf8_decode((const unsigned char *)s + i, n - i, &cp);
        if (cp >= 0x10000) { cp -= 0x10000; sink_unit(k, 0xD800 + (cp >> 10)); sink_unit(k, 0xDC00 + (cp & 0x3FF)); }
        else sink_unit(k, cp);
    }
}

/* emits a UTF-16 run into the sink (encoding UTF-8 when the sink is narrow) */
static void sink_wide(ltc_sink *k, const wchar_t *s, size_t n)
{
    if (k->wide) { for (size_t i = 0; i < n; ++i) sink_unit(k, (unsigned short)s[i]); return; }
    size_t i = 0;
    while (i < n) {
        uint32_t cp; char enc[4];
        i += ltc_utf16_decode(s + i, n - i, &cp);
        size_t m = ltc_utf8_encode(cp, enc);
        for (size_t j = 0; j < m; ++j) sink_unit(k, (unsigned char)enc[j]);
    }
}

/* number of output units a narrow (UTF-8) run produces in this sink */
static size_t units_of_narrow(const ltc_sink *k, const char *s, size_t n)
{
    return k->wide ? ltc_utf8_to_utf16(NULL, 0, s, n) : n;
}
static size_t units_of_wide(const ltc_sink *k, const wchar_t *s, size_t n)
{
    return k->wide ? n : ltc_utf16_to_utf8(NULL, 0, s, n);
}

/* format-string reader abstraction (format is narrow or wide) */
typedef struct { const void *p; int wide; } ltc_fmt;
static unsigned fmt_peek(const ltc_fmt *f) { return f->wide ? (unsigned short)*(const wchar_t *)f->p : (unsigned char)*(const char *)f->p; }
static void fmt_next(ltc_fmt *f) { f->p = f->wide ? (const void *)((const wchar_t *)f->p + 1) : (const void *)((const char *)f->p + 1); }

enum { LEN_NONE, LEN_HH, LEN_H, LEN_L32, LEN_LL, LEN_SIZE, LEN_LD, LEN_WIDE };

static void ltc_vformat(ltc_sink *k, ltc_fmt f, va_list ap)
{
    for (;;) {
        unsigned c = fmt_peek(&f);
        if (!c) break;
        fmt_next(&f);
        if (c != '%') {
            sink_unit(k, c); /* literal text is copied unit by unit */
            continue;
        }

        /* ---- parse the conversion spec ---- */
        char flags[8]; int nflags = 0;
        int width = -1, prec = -1, left = 0;
        for (;;) {
            c = fmt_peek(&f);
            if (c == '-' || c == '+' || c == ' ' || c == '#' || c == '0') {
                if (nflags < 7) flags[nflags++] = (char)c;
                if (c == '-') left = 1;
                fmt_next(&f);
            } else break;
        }
        flags[nflags] = 0;
        if (fmt_peek(&f) == '*') {
            fmt_next(&f);
            width = va_arg(ap, int);
            if (width < 0) { left = 1; width = -width; }
        } else {
            while ((c = fmt_peek(&f)) >= '0' && c <= '9') { width = (width < 0 ? 0 : width) * 10 + (int)(c - '0'); fmt_next(&f); }
        }
        if (fmt_peek(&f) == '.') {
            fmt_next(&f);
            prec = 0;
            if (fmt_peek(&f) == '*') { fmt_next(&f); prec = va_arg(ap, int); if (prec < 0) prec = -1; }
            else while ((c = fmt_peek(&f)) >= '0' && c <= '9') { prec = prec * 10 + (int)(c - '0'); fmt_next(&f); }
        }
        int len = LEN_NONE;
        c = fmt_peek(&f);
        if (c == 'h') { fmt_next(&f); len = LEN_H; if (fmt_peek(&f) == 'h') { fmt_next(&f); len = LEN_HH; } }
        else if (c == 'l') { fmt_next(&f); len = LEN_L32; if (fmt_peek(&f) == 'l') { fmt_next(&f); len = LEN_LL; } }
        else if (c == 'w') { fmt_next(&f); len = LEN_WIDE; }
        else if (c == 'L') { fmt_next(&f); len = LEN_LD; }
        else if (c == 'q' || c == 'j') { fmt_next(&f); len = LEN_LL; }
        else if (c == 'z' || c == 't') { fmt_next(&f); len = LEN_SIZE; }
        else if (c == 'I') {
            fmt_next(&f);
            unsigned c1 = fmt_peek(&f);
            if (c1 == '6') { fmt_next(&f); if (fmt_peek(&f) == '4') fmt_next(&f); len = LEN_LL; }
            else if (c1 == '3') { fmt_next(&f); if (fmt_peek(&f) == '2') fmt_next(&f); len = LEN_NONE; }
            else len = LEN_SIZE;
        }
        unsigned conv = fmt_peek(&f);
        if (!conv) break;
        fmt_next(&f);

        switch (conv) {
        case '%':
            sink_unit(k, '%');
            break;

        case 'c': case 'C': {
            /* which char type is the argument? */
            int argwide = (conv == 'c') ? f.wide : !f.wide;
            if (len == LEN_H || len == LEN_HH) argwide = 0;
            else if (len == LEN_L32 || len == LEN_WIDE) argwide = 1;
            int v = va_arg(ap, int);
            wchar_t w = (wchar_t)v;
            size_t units = argwide ? units_of_wide(k, &w, 1) : 1;
            if (!left && width > (int)units) sink_pad(k, (size_t)width - units, ' ');
            if (argwide) sink_wide(k, &w, 1);
            else sink_unit(k, (unsigned char)v); /* narrow char: byte value (Latin-1 in a wide sink) */
            if (left && width > (int)units) sink_pad(k, (size_t)width - units, ' ');
            break;
        }

        case 's': case 'S': case 'Z': {
            int argwide = (conv == 's') ? f.wide : !f.wide;
            if (len == LEN_H || len == LEN_HH) argwide = 0;
            else if (len == LEN_L32 || len == LEN_WIDE) argwide = 1;
            if (conv == 'Z') { /* ANSI_STRING/UNICODE_STRING - not supported, print pointer */
                void *p = va_arg(ap, void *); (void)p;
                sink_narrow(k, "(Z?)", 4);
                break;
            }
            size_t units, n;
            if (argwide) {
                const wchar_t *s = va_arg(ap, const wchar_t *);
                if (!s) s = L"(null)";
                n = prec >= 0 ? wcsnlen(s, (size_t)prec) : wcslen(s);
                units = units_of_wide(k, s, n);
                if (!left && width > (int)units) sink_pad(k, (size_t)width - units, ' ');
                sink_wide(k, s, n);
            } else {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                n = prec >= 0 ? strnlen(s, (size_t)prec) : strlen(s);
                units = units_of_narrow(k, s, n);
                if (!left && width > (int)units) sink_pad(k, (size_t)width - units, ' ');
                sink_narrow(k, s, n);
            }
            if (left && width > (int)units) sink_pad(k, (size_t)width - units, ' ');
            break;
        }

        case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': case 'p':
        case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': case 'a': case 'A': {
            /* rebuild a narrow spec with explicit width/precision and let vsnprintf do it */
            char spec[32], tmp[512], *out = tmp;
            int sl = 0;
            spec[sl++] = '%';
            for (int i = 0; flags[i]; ++i) spec[sl++] = flags[i];
            if (width >= 0) sl += snprintf(spec + sl, sizeof(spec) - (size_t)sl, "%d", width);
            if (prec >= 0) sl += snprintf(spec + sl, sizeof(spec) - (size_t)sl, ".%d", prec);
            int n;
            if (conv == 'p') {
                void *p = va_arg(ap, void *);
                /* MSVC x64 prints %p as 16 upper-case hex digits without 0x */
                spec[sl++] = '0'; spec[sl++] = '1'; spec[sl++] = '6';
                spec[sl++] = 'l'; spec[sl++] = 'l'; spec[sl++] = 'X'; spec[sl] = 0;
                n = snprintf(tmp, sizeof(tmp), "%016llX", (unsigned long long)(uintptr_t)p);
            } else if (conv == 'd' || conv == 'i') {
                long long v;
                switch (len) {
                case LEN_HH: v = (signed char)va_arg(ap, int); break;
                case LEN_H:  v = (short)va_arg(ap, int); break;
                case LEN_LL: v = va_arg(ap, long long); break;
                case LEN_SIZE: v = (long long)va_arg(ap, intptr_t); break;
                default:     v = (int)va_arg(ap, int); break; /* incl. %ld: MSVC long is 32-bit */
                }
                spec[sl++] = 'l'; spec[sl++] = 'l'; spec[sl++] = (char)conv; spec[sl] = 0;
                n = snprintf(tmp, sizeof(tmp), spec, v);
                if (n >= (int)sizeof(tmp)) { out = (char *)malloc((size_t)n + 1); if (out) snprintf(out, (size_t)n + 1, spec, v); }
            } else if (conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X') {
                unsigned long long v;
                switch (len) {
                case LEN_HH: v = (unsigned char)va_arg(ap, unsigned); break;
                case LEN_H:  v = (unsigned short)va_arg(ap, unsigned); break;
                case LEN_LL: v = va_arg(ap, unsigned long long); break;
                case LEN_SIZE: v = (unsigned long long)va_arg(ap, uintptr_t); break;
                default:     v = va_arg(ap, unsigned); break;
                }
                spec[sl++] = 'l'; spec[sl++] = 'l'; spec[sl++] = (char)conv; spec[sl] = 0;
                n = snprintf(tmp, sizeof(tmp), spec, v);
                if (n >= (int)sizeof(tmp)) { out = (char *)malloc((size_t)n + 1); if (out) snprintf(out, (size_t)n + 1, spec, v); }
            } else {
                double v = va_arg(ap, double); /* long double == double on arm64 macOS */
                spec[sl++] = (char)conv; spec[sl] = 0;
                n = snprintf(tmp, sizeof(tmp), spec, v);
                if (n >= (int)sizeof(tmp)) { out = (char *)malloc((size_t)n + 1); if (out) snprintf(out, (size_t)n + 1, spec, v); }
            }
            if (n > 0 && out) sink_narrow(k, out, (size_t)n);
            if (out && out != tmp) free(out);
            break;
        }

        case 'n': {
            void *p = va_arg(ap, void *); /* %n is disabled in the MSVC CRT by default too */
            (void)p;
            break;
        }

        default:
            /* unknown conversion: print it literally (MSVC would raise invalid parameter) */
            sink_unit(k, '%');
            sink_unit(k, conv);
            break;
        }
    }
}

size_t ltc_vformat_w(wchar_t *out, size_t cap, const wchar_t *fmt, va_list ap)
{
    ltc_sink k = { 1, (void *)out, out ? cap : 0, 0 };
    ltc_fmt f = { fmt, 1 };
    va_list cp;
    va_copy(cp, ap);
    ltc_vformat(&k, f, cp);
    va_end(cp);
    return k.len;
}

size_t ltc_vformat_a(char *out, size_t cap, const char *fmt, va_list ap)
{
    ltc_sink k = { 0, (void *)out, out ? cap : 0, 0 };
    ltc_fmt f = { fmt, 0 };
    va_list cp;
    va_copy(cp, ap);
    ltc_vformat(&k, f, cp);
    va_end(cp);
    return k.len;
}

/* ---- wide printf family ----------------------------------------------------------------- */

static void ltc_invalid(const char *fn, const char *what)
{
    fprintf(stderr, "[compat] %s: %s (MSVC would raise the invalid parameter handler)\n", fn, what);
}

/* ISO: count includes the terminator; returns -1 if the output does not fit. */
int vswprintf(wchar_t *buf, size_t count, const wchar_t *fmt, va_list ap)
{
    if (!buf || !count) return -1;
    size_t n = ltc_vformat_w(buf, count - 1, fmt, ap);
    buf[n < count ? n : count - 1] = 0;
    return n < count ? (int)n : -1;
}

int swprintf(wchar_t *buf, size_t count, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vswprintf(buf, count, fmt, ap);
    va_end(ap);
    return n;
}

/* MSVC _snwprintf: no terminator when the output fills `count` exactly; -1 when truncated. */
int _vsnwprintf(wchar_t *buf, size_t count, const wchar_t *fmt, va_list ap)
{
    size_t n = ltc_vformat_w(buf, count, fmt, ap);
    if (n < count) { buf[n] = 0; return (int)n; }
    if (n == count) return (int)n;
    return -1;
}

int _snwprintf(wchar_t *buf, size_t count, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf(buf, count, fmt, ap);
    va_end(ap);
    return n;
}

int _vscwprintf(const wchar_t *fmt, va_list ap) { return (int)ltc_vformat_w(NULL, 0, fmt, ap); }
int _scwprintf(const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vscwprintf(fmt, ap);
    va_end(ap);
    return n;
}

int vswprintf_s(wchar_t *buf, size_t size, const wchar_t *fmt, va_list ap)
{
    if (!buf || !size || !fmt) { ltc_invalid("vswprintf_s", "null buffer/format"); return -1; }
    size_t n = ltc_vformat_w(buf, size - 1, fmt, ap);
    if (n >= size) { buf[0] = 0; ltc_invalid("vswprintf_s", "buffer too small"); return -1; }
    buf[n] = 0;
    return (int)n;
}

int swprintf_s(wchar_t *buf, size_t size, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vswprintf_s(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int _vsnwprintf_s(wchar_t *buf, size_t size, size_t count, const wchar_t *fmt, va_list ap)
{
    if (!buf || !size || !fmt) { ltc_invalid("_vsnwprintf_s", "null buffer/format"); return -1; }
    size_t limit = (count == _TRUNCATE || count >= size) ? size - 1 : count;
    size_t n = ltc_vformat_w(buf, limit, fmt, ap);
    if (n <= limit) { buf[n] = 0; return (int)n; }
    if (count == _TRUNCATE || count < size) { buf[limit] = 0; return -1; }
    buf[0] = 0;
    ltc_invalid("_vsnwprintf_s", "buffer too small");
    return -1;
}

int _snwprintf_s(wchar_t *buf, size_t size, size_t count, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf_s(buf, size, count, fmt, ap);
    va_end(ap);
    return n;
}

/* wprintf & co write UTF-8 */
int vfwprintf(FILE *fp, const wchar_t *fmt, va_list ap)
{
    char small[1024], *p = small;
    size_t n = 0;
    {
        /* format to UTF-16, then convert */
        wchar_t wsmall[1024], *w = wsmall;
        size_t wn = ltc_vformat_w(wsmall, 1024, fmt, ap);
        if (wn >= 1024) {
            w = (wchar_t *)malloc((wn + 1) * sizeof(wchar_t));
            if (!w) return -1;
            ltc_vformat_w(w, wn + 1, fmt, ap);
        }
        n = ltc_utf16_to_utf8(NULL, 0, w, wn);
        if (n >= sizeof(small)) p = (char *)malloc(n + 1);
        if (p) ltc_utf16_to_utf8(p, n + 1, w, wn);
        if (w != wsmall) free(w);
    }
    if (!p) return -1;
    fwrite(p, 1, n, fp);
    if (p != small) free(p);
    return (int)n;
}
int fwprintf(FILE *fp, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfwprintf(fp, fmt, ap);
    va_end(ap);
    return n;
}
int vwprintf(const wchar_t *fmt, va_list ap) { return vfwprintf(stdout, fmt, ap); }
int wprintf(const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfwprintf(stdout, fmt, ap);
    va_end(ap);
    return n;
}

/* ---- secure string functions ------------------------------------------------------------ */

errno_t wcscpy_s(wchar_t *dst, size_t size, const wchar_t *src)
{
    if (!dst || !size) { ltc_invalid("wcscpy_s", "null/empty destination"); return EINVAL; }
    if (!src) { dst[0] = 0; ltc_invalid("wcscpy_s", "null source"); return EINVAL; }
    size_t n = wcslen(src);
    if (n >= size) { dst[0] = 0; ltc_invalid("wcscpy_s", "buffer too small"); return ERANGE; }
    wmemcpy(dst, src, n + 1);
    return 0;
}

errno_t wcsncpy_s(wchar_t *dst, size_t size, const wchar_t *src, size_t count)
{
    if (!dst || !size) { ltc_invalid("wcsncpy_s", "null/empty destination"); return EINVAL; }
    if (!src) { dst[0] = 0; if (count == 0) return 0; ltc_invalid("wcsncpy_s", "null source"); return EINVAL; }
    size_t n = wcsnlen(src, count == _TRUNCATE ? size : count);
    if (count == _TRUNCATE) {
        if (n >= size) { wmemcpy(dst, src, size - 1); dst[size - 1] = 0; return STRUNCATE; }
    } else if (n >= size) {
        dst[0] = 0; ltc_invalid("wcsncpy_s", "buffer too small"); return ERANGE;
    }
    wmemcpy(dst, src, n);
    dst[n] = 0;
    return 0;
}

errno_t wcscat_s(wchar_t *dst, size_t size, const wchar_t *src)
{
    if (!dst || !size) { ltc_invalid("wcscat_s", "null/empty destination"); return EINVAL; }
    size_t d = wcsnlen(dst, size);
    if (d == size) { dst[0] = 0; ltc_invalid("wcscat_s", "destination not terminated"); return EINVAL; }
    if (!src) { dst[0] = 0; ltc_invalid("wcscat_s", "null source"); return EINVAL; }
    size_t n = wcslen(src);
    if (d + n >= size) { dst[0] = 0; ltc_invalid("wcscat_s", "buffer too small"); return ERANGE; }
    wmemcpy(dst + d, src, n + 1);
    return 0;
}

errno_t wcsncat_s(wchar_t *dst, size_t size, const wchar_t *src, size_t count)
{
    if (!dst || !size) { ltc_invalid("wcsncat_s", "null/empty destination"); return EINVAL; }
    size_t d = wcsnlen(dst, size);
    if (d == size) { dst[0] = 0; ltc_invalid("wcsncat_s", "destination not terminated"); return EINVAL; }
    if (!src) { if (count == 0) return 0; dst[0] = 0; ltc_invalid("wcsncat_s", "null source"); return EINVAL; }
    size_t n = wcsnlen(src, count == _TRUNCATE ? size : count);
    if (d + n >= size) {
        if (count == _TRUNCATE) { wmemcpy(dst + d, src, size - 1 - d); dst[size - 1] = 0; return STRUNCATE; }
        dst[0] = 0; ltc_invalid("wcsncat_s", "buffer too small"); return ERANGE;
    }
    wmemcpy(dst + d, src, n);
    dst[d + n] = 0;
    return 0;
}

errno_t _wcslwr_s(wchar_t *s, size_t size)
{
    if (!s || wcsnlen(s, size) == size) { ltc_invalid("_wcslwr_s", "bad string"); return EINVAL; }
    _wcslwr(s);
    return 0;
}

errno_t _wcsupr_s(wchar_t *s, size_t size)
{
    if (!s || wcsnlen(s, size) == size) { ltc_invalid("_wcsupr_s", "bad string"); return EINVAL; }
    _wcsupr(s);
    return 0;
}

errno_t _itow_s(int value, wchar_t *buf, size_t size, int radix)
{
    wchar_t tmp[40];
    _itow(value, tmp, radix);
    return wcscpy_s(buf, size, tmp);
}

} /* extern "C" */

/* ========================================================================================== */
/* wide scanf: MSVC _winput semantics on 2-byte input (native port, B15)                      */
/* ========================================================================================== */
/* libSystem's swscanf reads 4-byte wchar_t: "^0xFF00FF00^" color codes (UITextControl.cpp,
 * GUITextCtrl.cpp) and the render device memory query (common_init.cpp) parsed garbage. */
namespace {

enum { SL_NONE, SL_HH, SL_H, SL_L32, SL_LL, SL_PTR, SL_LD };

inline bool w_space(unsigned c) { return c == ' ' || (c >= '\t' && c <= '\r') || (c > 127 && iswspace((wint_t)c)); }

/* %[ scanset (MSVC accepts a-z ranges, in either order) */
bool in_scanset(const wchar_t *set, size_t n, unsigned c)
{
    for (size_t i = 0; i < n;) {
        unsigned a = (unsigned short)set[i];
        if (i + 2 < n && set[i + 1] == '-') {
            unsigned b = (unsigned short)set[i + 2];
            if ((a <= b && c >= a && c <= b) || (a > b && c >= b && c <= a)) return true;
            i += 3;
        } else {
            if (c == a) return true;
            ++i;
        }
    }
    return false;
}

void store_int(void *p, int len, unsigned long long v)
{
    switch (len) {
    case SL_HH:  *(signed char *)p = (signed char)v; break;
    case SL_H:   *(short *)p = (short)v; break;
    case SL_LL:  *(long long *)p = (long long)v; break;
    case SL_PTR: *(intptr_t *)p = (intptr_t)v; break;
    default:     *(int *)p = (int)(unsigned)v; break; /* incl. %ld: MSVC long is 32-bit */
    }
}

/* The scanner. Return value like MSVC: the number of assigned fields; EOF when the input ended
 * before anything (a literal or a conversion) matched. */
int ltc_vwscan(const wchar_t *input, const wchar_t *fmt, va_list ap, int secure)
{
    const wchar_t *s = input, *f = fmt;
    int assigned = 0;
    bool matched = false;
#define LTC_INPUT_FAILURE() return (assigned || matched) ? assigned : EOF
    while (*f) {
        unsigned fc = (unsigned short)*f;
        if (w_space(fc)) { /* white space in the format matches any amount of input white space */
            while (*f && w_space((unsigned short)*f)) ++f;
            while (*s && w_space((unsigned short)*s)) ++s;
            continue;
        }
        if (fc != '%' || f[1] == '%') { /* literal ("%%" is a literal '%', no white-space skip) */
            if (fc == '%') ++f;
            if (!*s) LTC_INPUT_FAILURE();
            if (*s != *f) return assigned;
            ++s; ++f;
            matched = true;
            continue;
        }
        ++f;
        bool suppress = false;
        if (*f == '*') { suppress = true; ++f; }
        size_t width = 0;
        while (*f >= '0' && *f <= '9') { if (width < 100000000) width = width * 10 + (size_t)(*f - '0'); ++f; }
        int len = SL_NONE, charsize = 0; /* charsize: +1 wide, -1 narrow, 0 = conversion default */
        for (;;) {
            unsigned c = (unsigned short)*f;
            if (c == 'h') { ++f; if (*f == 'h') { ++f; len = SL_HH; } else len = SL_H; charsize = -1; }
            else if (c == 'l') { ++f; if (*f == 'l') { ++f; len = SL_LL; } else { len = SL_L32; charsize = 1; } }
            else if (c == 'w') { ++f; charsize = 1; }
            else if (c == 'L') { ++f; len = SL_LD; }
            else if (c == 'q' || c == 'j') { ++f; len = SL_LL; }
            else if (c == 'z' || c == 't') { ++f; len = SL_PTR; }
            else if (c == 'I') {
                if (f[1] == '6' && f[2] == '4') { f += 3; len = SL_LL; }
                else if (f[1] == '3' && f[2] == '2') { f += 3; len = SL_NONE; }
                else { ++f; len = SL_PTR; }
            }
            else if (c == 'F' || c == 'N') ++f; /* far/near pointer prefixes: ignored */
            else break;
        }
        unsigned conv = (unsigned short)*f;
        if (!conv) break;
        ++f;

        switch (conv) {
        case 'n':
            if (!suppress) store_int(va_arg(ap, void *), len, (unsigned long long)(s - input));
            break;

        case 'c': case 'C': case 's': case 'S': case '[': {
            bool wide = conv == 'c' || conv == 's' || conv == '['; /* the wide functions' default */
            if (charsize > 0) wide = true;
            else if (charsize < 0) wide = false;
            const wchar_t *set = NULL;
            size_t setlen = 0;
            bool negate = false;
            if (conv == '[') {
                if (*f == '^') { negate = true; ++f; }
                set = f;
                if (*f == ']') ++f; /* a leading ']' is part of the set */
                while (*f && *f != ']') ++f;
                setlen = (size_t)(f - set);
                if (*f == ']') ++f;
            }
            void *dst = suppress ? NULL : va_arg(ap, void *);
            size_t cap = (size_t)-1;
            if (secure && !suppress) cap = va_arg(ap, unsigned);
            bool term = conv != 'c' && conv != 'C';
            if (conv == 's' || conv == 'S')
                while (*s && w_space((unsigned short)*s)) ++s;
            if (!*s) LTC_INPUT_FAILURE();
            size_t maxn = width ? width : term ? (size_t)-1 : 1;
            size_t got = 0, out = 0;
            bool overflow = false;
            while (got < maxn && *s) {
                unsigned c = (unsigned short)*s;
                if ((conv == 's' || conv == 'S') && w_space(c)) break;
                if (conv == '[' && in_scanset(set, setlen, c) == negate) break;
                if (dst && !overflow) {
                    if (wide) {
                        if (out + 1 + (term ? 1 : 0) > cap) overflow = true;
                        else ((wchar_t *)dst)[out++] = (wchar_t)c;
                    } else {
                        char enc[4];
                        size_t k;
                        if (!term) { enc[0] = (char)(c < 0x80 ? c : '?'); k = 1; }  /* %C: one byte */
                        else k = ltc_utf8_encode((c >= 0xD800 && c <= 0xDFFF) ? 0xFFFD : c, enc); /* %S: UTF-8 */
                        if (out + k + (term ? 1 : 0) > cap) overflow = true;
                        else { memcpy((char *)dst + out, enc, k); out += k; }
                    }
                }
                ++s;
                ++got;
            }
            if (overflow) { /* *_s: buffer too small -> empty string, conversion fails */
                if (cap) { if (wide) ((wchar_t *)dst)[0] = 0; else ((char *)dst)[0] = 0; }
                return assigned;
            }
            if (got == 0) return assigned;          /* %[ matched nothing */
            if (!term && got < maxn) LTC_INPUT_FAILURE(); /* %Nc ran out of input */
            if (dst && term) { if (wide) ((wchar_t *)dst)[out] = 0; else ((char *)dst)[out] = 0; }
            if (!suppress) ++assigned;
            matched = true;
            break;
        }

        case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': case 'p':
        case 'e': case 'E': case 'f': case 'g': case 'G': case 'a': case 'A': {
            while (*s && w_space((unsigned short)*s)) ++s;
            if (!*s) LTC_INPUT_FAILURE();
            /* numbers are ASCII: narrow the field (at most `width` units) and let strto* parse */
            char buf[128], *end;
            size_t maxn = width && width < sizeof(buf) - 1 ? width : sizeof(buf) - 1, k = 0;
            while (k < maxn && s[k] && (unsigned short)s[k] < 128) { buf[k] = (char)s[k]; ++k; }
            buf[k] = 0;
            if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X' || conv == 'p') {
                int base = (conv == 'd' || conv == 'u') ? 10 : conv == 'o' ? 8 : conv == 'i' ? 0 : 16;
                /* strtoull also takes a sign; values wrap to the target size like MSVC's */
                unsigned long long v = strtoull(buf, &end, base);
                if (end == buf) return assigned;
                if (!suppress) { store_int(va_arg(ap, void *), conv == 'p' ? SL_PTR : len, v); ++assigned; }
            } else {
                double v = strtod(buf, &end);
                if (end == buf) return assigned;
                if (!suppress) {
                    void *p = va_arg(ap, void *);
                    if (len == SL_L32 || len == SL_LL || len == SL_LD) *(double *)p = v; /* long double == double */
                    else *(float *)p = (float)v;
                    ++assigned;
                }
            }
            s += end - buf;
            matched = true;
            break;
        }

        default: /* unknown conversion (MSVC: invalid parameter) */
            return assigned;
        }
    }
#undef LTC_INPUT_FAILURE
    return assigned;
}

} /* namespace */

extern "C" {

int vswscanf(const wchar_t *__restrict input, const wchar_t *__restrict fmt, va_list ap);
int swscanf(const wchar_t *__restrict input, const wchar_t *__restrict fmt, ...);

int vswscanf(const wchar_t *__restrict input, const wchar_t *__restrict fmt, va_list ap)
{
    if (!input || !fmt) { ltc_invalid("vswscanf", "null input/format"); errno = EINVAL; return EOF; }
    va_list cp;
    va_copy(cp, ap);
    int r = ltc_vwscan(input, fmt, cp, 0);
    va_end(cp);
    return r;
}

int swscanf(const wchar_t *__restrict input, const wchar_t *__restrict fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vswscanf(input, fmt, ap);
    va_end(ap);
    return r;
}

int ltc_vswscanf_s(const wchar_t *input, const wchar_t *fmt, va_list ap)
{
    if (!input || !fmt) { ltc_invalid("swscanf_s", "null input/format"); errno = EINVAL; return EOF; }
    va_list cp;
    va_copy(cp, ap);
    int r = ltc_vwscan(input, fmt, cp, 1);
    va_end(cp);
    return r;
}

} /* extern "C" */

/* ========================================================================================== */
/* FormatMessageW: native UTF-16 (native port, B16)                                           */
/* ========================================================================================== */
/* The previous version narrowed the format and ran FormatMessageA, which printed the wchar_t*
 * inserts as char* (player names showed their first letter only). Behaviour follows Windows
 * (as pinned down by Wine's FormatMessage conformance tests): inserts %1..%99 with optional
 * !printf-spec!, '*' width/precision consuming arguments, %0 (end, no newline), %n (CRLF),
 * %r, %t, any other %x -> x; a lone trailing '%' is an error; bare CR, LF and CRLF in the
 * message become CRLF (a space with FORMAT_MESSAGE_MAX_WIDTH_MASK); IGNORE_INSERTS copies
 * inserts and escapes through; a too small buffer fails with ERROR_INSUFFICIENT_BUFFER and is
 * left untouched. */
namespace {

const unsigned kFmAllocateBuffer = 0x00000100, kFmIgnoreInserts = 0x00000200, kFmFromString = 0x00000400,
               kFmFromSystem = 0x00001000, kFmArgumentArray = 0x00002000, kFmMaxWidthMask = 0x000000FF;

struct FmArgs {
    va_list *list;             /* va_list variant: arguments fetched in order, pointer-sized */
    const uintptr_t *array;    /* FORMAT_MESSAGE_ARGUMENT_ARRAY: DWORD_PTR[] */
    uintptr_t cache[99];
    int last;
};

uintptr_t fm_arg(FmArgs *a, int nr)
{
    if (nr == -1) nr = a->last + 1;
    if (nr < 1) nr = 1;
    if (nr > 99) nr = 99;
    if (a->list)
        while (nr > a->last) a->cache[a->last++] = va_arg(*a->list, uintptr_t);
    if (nr > a->last) a->last = nr;
    return a->list ? a->cache[nr - 1] : a->array[nr - 1];
}

struct FmOut {
    wchar_t *p;
    size_t n, cap;
    bool oom;
    unsigned width;            /* flags & FORMAT_MESSAGE_MAX_WIDTH_MASK */
    size_t space, w;           /* line wrapping state (width 1..254) */
    bool hasspace, inspace;
};

bool fm_reserve(FmOut *o, size_t extra)
{
    if (o->oom) return false;
    if (o->n + extra <= o->cap) return true;
    size_t nc = o->cap ? o->cap * 2 : 256;
    while (nc < o->n + extra) nc *= 2;
    wchar_t *np = (wchar_t *)realloc(o->p, nc * sizeof(wchar_t));
    if (!np) { o->oom = true; return false; }
    o->p = np;
    o->cap = nc;
    return true;
}

/* one output character, with Windows' word wrapping when 0 < width < 255 */
void fm_add(FmOut *o, unsigned c)
{
    if (!fm_reserve(o, 3)) return; /* +2: a CRLF may be inserted in the middle of a word */
    o->p[o->n++] = (wchar_t)c;
    if (!o->width || o->width == kFmMaxWidthMask) return;
    switch (c) {
    case '\r': case '\n': o->hasspace = false; o->inspace = false; o->w = 0; break;
    case ' ': if (!o->inspace) { o->space = o->n - 1; o->hasspace = true; } o->inspace = true; o->w++; break;
    default: o->inspace = false; o->w++; break;
    }
    if (o->w == o->width) {
        size_t notspace;
        if (o->hasspace) { notspace = o->space; while (notspace != o->n && o->p[notspace] == ' ') ++notspace; }
        else notspace = o->space = o->n;
        o->w = o->n - notspace;
        memmove(o->p + o->space + 2, o->p + notspace, o->w * sizeof(wchar_t));
        o->p[o->space] = '\r';
        o->p[o->space + 1] = '\n';
        o->n = o->space + 2 + o->w;
        o->hasspace = false;
        o->inspace = false;
    }
}

size_t fm_fmt1(wchar_t *buf, size_t cap, const wchar_t *spec, ...)
{
    va_list ap;
    va_start(ap, spec);
    size_t n = ltc_vformat_w(buf, cap, spec, ap);
    va_end(ap);
    return n;
}

/* formats one insert value with its (rewritten) printf spec; T is the type the spec reads */
template <typename T> void fm_emit(FmOut *o, const wchar_t *spec, T v)
{
    wchar_t small[512];
    size_t n = fm_fmt1(small, 512, spec, v);
    const wchar_t *src = small;
    wchar_t *big = NULL;
    if (n > 512) {
        big = (wchar_t *)malloc(n * sizeof(wchar_t));
        if (!big) { o->oom = true; return; }
        fm_fmt1(big, n, spec, v);
        src = big;
    }
    for (size_t i = 0; i < n; ++i) fm_add(o, (unsigned short)src[i]);
    free(big);
}

void fm_put_narrow(FmOut *o, const char *s)
{
    size_t i = 0, n = strlen(s);
    while (i < n) {
        uint32_t cp;
        i += ltc_utf8_decode((const unsigned char *)s + i, n - i, &cp);
        if (cp >= 0x10000) { cp -= 0x10000; fm_add(o, 0xD800 + (cp >> 10)); fm_add(o, 0xDC00 + (cp & 0x3FF)); }
        else fm_add(o, cp);
    }
}

/* %n or %n!spec! at f (just past the number); returns the position after the insert */
const wchar_t *fm_insert(FmOut *o, bool unicode, int insert, const wchar_t *f, FmArgs *args)
{
    if (*f != '!') { /* plain insert: a string (wchar_t* for W, char* for A) */
        uintptr_t arg = fm_arg(args, insert);
        if (!arg) { fm_put_narrow(o, "(null)"); return f; }
        if (unicode) for (const wchar_t *s = (const wchar_t *)arg; *s; ++s) fm_add(o, (unsigned short)*s);
        else fm_put_narrow(o, (const char *)arg);
        return f;
    }
    ++f;
    wchar_t spec[64];
    size_t sl = 0;
    const size_t kMax = 64 - 8;
    spec[sl++] = '%';
    while ((*f == '0' || *f == '+' || *f == '-' || *f == ' ' || *f == '*' || *f == '#') && sl < kMax) {
        if (*f == '*') { /* width from the argument list; the value then comes from the next one */
            unsigned v = (unsigned)fm_arg(args, insert);
            sl += fm_fmt1(spec + sl, kMax - sl, L"%u", v < 0x7FFF ? v : 0x7FFF);
            insert = -1;
            ++f;
        } else {
            spec[sl++] = *f++;
        }
    }
    while (*f >= '0' && *f <= '9' && sl < kMax) spec[sl++] = *f++;
    if (*f == '.' && sl < kMax) {
        spec[sl++] = *f++;
        if (*f == '*') {
            unsigned v = (unsigned)fm_arg(args, insert);
            sl += fm_fmt1(spec + sl, kMax - sl, L"%u", v < 0x7FFF ? v : 0x7FFF);
            insert = -1;
            ++f;
        } else {
            while (*f >= '0' && *f <= '9' && sl < kMax) spec[sl++] = *f++;
        }
    }
    if (sl > kMax) sl = kMax;
    /* Windows bug (kept by Wine): with a va_list, '*' re-reads the slot it consumed */
    if (insert == -1 && args->list) args->last--;
    uintptr_t arg = fm_arg(args, insert);

    enum { K_NSTR, K_NCHR, K_WSTR, K_WCHR, K_OTHER } kind;
    if ((f[0] == 'h' && (f[1] == 's' || f[1] == 'S')) || (unicode && f[0] == 'S') || (!unicode && f[0] == 's')) kind = K_NSTR;
    else if ((f[0] == 'h' && (f[1] == 'c' || f[1] == 'C')) || (unicode && f[0] == 'C') || (!unicode && f[0] == 'c')) kind = K_NCHR;
    else if ((f[0] == 'l' && (f[1] == 's' || f[1] == 'S')) || (f[0] == 'w' && f[1] == 's') || (!unicode && f[0] == 'S') || (unicode && f[0] == 's')) kind = K_WSTR;
    else if ((f[0] == 'l' && (f[1] == 'c' || f[1] == 'C')) || (f[0] == 'w' && f[1] == 'c') || (!unicode && f[0] == 'C') || (unicode && f[0] == 'c')) kind = K_WCHR;
    else kind = K_OTHER;

    switch (kind) {
    case K_NSTR: spec[sl++] = 'h'; spec[sl++] = 's'; spec[sl] = 0; fm_emit(o, spec, (const char *)arg); break;
    case K_WSTR: spec[sl++] = 'l'; spec[sl++] = 's'; spec[sl] = 0; fm_emit(o, spec, (const wchar_t *)arg); break;
    case K_NCHR: spec[sl++] = 'h'; spec[sl++] = 'c'; spec[sl] = 0; fm_emit(o, spec, (int)(unsigned char)arg); break;
    case K_WCHR: spec[sl++] = 'l'; spec[sl++] = 'c'; spec[sl] = 0; fm_emit(o, spec, (int)(unsigned short)arg); break;
    case K_OTHER: {
        size_t start = sl;
        while (*f && *f != '!' && sl < 63) spec[sl++] = *f++;
        spec[sl] = 0;
        wchar_t conv = sl > start ? spec[sl - 1] : 0;
        bool is64 = false, isptr = false;
        for (size_t i = start; i + 1 < sl; ++i) {
            if (spec[i] == 'I' && spec[i + 1] == '6') is64 = true;
            else if (spec[i] == 'l' && spec[i + 1] == 'l') is64 = true;
            else if (spec[i] == 'q' || spec[i] == 'j') is64 = true;
            else if (spec[i] == 'z' || spec[i] == 't' || (spec[i] == 'I' && spec[i + 1] != '6' && spec[i + 1] != '3')) isptr = true;
        }
        if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X') {
            if (is64) fm_emit(o, spec, (long long)arg);
            else if (isptr) fm_emit(o, spec, (intptr_t)arg);
            else fm_emit(o, spec, (int)(unsigned)arg);       /* 32-bit, like the Win32 DWORD_PTR slot */
        } else if (conv == 'p') {
            fm_emit(o, spec, (const void *)arg);
        } else if (conv == 'e' || conv == 'E' || conv == 'f' || conv == 'g' || conv == 'G' || conv == 'a' || conv == 'A') {
            fm_emit(o, spec, 0.0);                             /* FormatMessage has no floating point */
        } else {
            fm_emit(o, spec, (const void *)arg);
        }
        break;
    }
    }
    while (*f && *f != '!') ++f;
    if (*f == '!') ++f;
    return f;
}

/* Formats `fmt`; returns a malloc'ed, NUL-terminated buffer (length in *outlen) or NULL with *err. */
wchar_t *fm_format(const wchar_t *fmt, unsigned flags, FmArgs *args, bool unicode, size_t *outlen, unsigned *err)
{
    FmOut o;
    memset(&o, 0, sizeof(o));
    o.width = flags & kFmMaxWidthMask;
    const bool ignore = (flags & kFmIgnoreInserts) != 0;
    const wchar_t *f = fmt;
    bool eos = false;
    while (*f && !eos && !o.oom) {
        if (*f != '%') {
            unsigned ch = (unsigned short)*f++;
            if (ch == '\r' || ch == '\n') {
                if (ch == '\r' && *f == '\n') ++f;
                if (o.width) fm_add(&o, ' ');
                else { fm_add(&o, '\r'); fm_add(&o, '\n'); }
            } else {
                fm_add(&o, ch);
            }
            continue;
        }
        ++f;
        unsigned c = (unsigned short)*f;
        if (c >= '1' && c <= '9') {
            if (ignore) { fm_add(&o, '%'); fm_add(&o, (unsigned short)*f++); continue; }
            if (!args->list && !args->array) { free(o.p); *err = ERROR_INVALID_PARAMETER; return NULL; }
            int nr = (int)(c - '0');
            ++f;
            if (*f >= '0' && *f <= '9') { nr = nr * 10 + (int)(*f - '0'); ++f; }
            f = fm_insert(&o, unicode, nr, f, args);
            continue;
        }
        switch (c) {
        case 'n': fm_add(&o, '\r'); fm_add(&o, '\n'); ++f; break;
        case 'r': fm_add(&o, '\r'); ++f; break;
        case 't': fm_add(&o, '\t'); ++f; break;
        case '0': eos = true; ++f; break;
        case 0: free(o.p); *err = ERROR_INVALID_PARAMETER; return NULL;
        default:
            if (ignore) fm_add(&o, '%');
            fm_add(&o, c);
            ++f;
            break;
        }
    }
    if (!fm_reserve(&o, 1)) { free(o.p); *err = 8 /* ERROR_NOT_ENOUGH_MEMORY */; return NULL; }
    o.p[o.n] = 0;
    *outlen = o.n;
    return o.p;
}

/* The message text for flags/source/msgId (FROM_STRING, or the compat stand-in for the system
 * message table, which matches FormatMessageA). NULL with *err when there is none. */
const wchar_t *fm_source(unsigned flags, const void *source, unsigned msgId, wchar_t *sysbuf, size_t syscap, unsigned *err)
{
    if (flags & kFmFromString) {
        if (!source) *err = ERROR_INVALID_PARAMETER;
        return (const wchar_t *)source;
    }
    if (flags & kFmFromSystem) {
        /* ltc_vformat_w adds no terminator: end the text at the formatted length */
        size_t k = fm_fmt1(sysbuf, syscap - 1, L"error %u", msgId);
        sysbuf[k < syscap - 1 ? k : syscap - 1] = 0;
        return sysbuf;
    }
    *err = 1813; /* ERROR_RESOURCE_TYPE_NOT_FOUND: there are no message tables (FROM_HMODULE) */
    return NULL;
}

} /* namespace */

extern "C" {

unsigned int FormatMessageW(unsigned int flags, const void *source, unsigned int msgId, unsigned int langId,
                            wchar_t *buf, unsigned int size, va_list *args)
{
    (void)langId;
    unsigned err = 0;
    wchar_t sysbuf[64];
    const wchar_t *fmt = fm_source(flags, source, msgId, sysbuf, 64, &err);
    if (!fmt || !buf) { SetLastError(err ? err : ERROR_INVALID_PARAMETER); return 0; }
    if (flags & kFmFromSystem && !(flags & kFmFromString)) flags |= kFmIgnoreInserts;
    FmArgs a;
    memset(&a, 0, sizeof(a));
    if (args) {
        if (flags & kFmArgumentArray) a.array = (const uintptr_t *)args;
        else a.list = args;
    }
    size_t len = 0;
    wchar_t *out = fm_format(fmt, flags, &a, true, &len, &err);
    if (!out) { SetLastError(err); return 0; }
    if (flags & kFmAllocateBuffer) {
        /* LocalAlloc(LMEM_ZEROINIT, max(nSize, len + 1)); compat LocalFree is free() */
        size_t n = len + 1 > size ? len + 1 : size;
        wchar_t *p = (wchar_t *)calloc(n, sizeof(wchar_t));
        if (!p) { free(out); SetLastError(8); return 0; }
        memcpy(p, out, (len + 1) * sizeof(wchar_t));
        *(wchar_t **)buf = p;
    } else {
        if (size < len + 1) { free(out); SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
        memcpy(buf, out, (len + 1) * sizeof(wchar_t));
    }
    free(out);
    return (unsigned int)len;
}

unsigned int ltc_format_message_a(unsigned int flags, const void *source, unsigned int msgId, unsigned int langId,
                                  char *buf, unsigned int size, va_list *args)
{
    (void)langId;
    unsigned err = 0;
    wchar_t sysbuf[64];
    wchar_t *wsrc = NULL;
    if ((flags & kFmFromString) && source) { /* narrow message -> UTF-16 for the engine */
        size_t n = ltc_utf8_to_utf16(NULL, 0, (const char *)source, (size_t)-1);
        wsrc = (wchar_t *)malloc((n + 1) * sizeof(wchar_t));
        if (!wsrc) { SetLastError(8); return 0; }
        ltc_utf8_to_utf16(wsrc, n + 1, (const char *)source, (size_t)-1);
        source = wsrc;
    }
    const wchar_t *fmt = fm_source(flags, source, msgId, sysbuf, 64, &err);
    if (!fmt || !buf) { free(wsrc); SetLastError(err ? err : ERROR_INVALID_PARAMETER); return 0; }
    if (flags & kFmFromSystem && !(flags & kFmFromString)) flags |= kFmIgnoreInserts;
    FmArgs a;
    memset(&a, 0, sizeof(a));
    if (args) {
        if (flags & kFmArgumentArray) a.array = (const uintptr_t *)args;
        else a.list = args;
    }
    size_t wlen = 0;
    wchar_t *out = fm_format(fmt, flags, &a, false, &wlen, &err);
    free(wsrc);
    if (!out) { SetLastError(err); return 0; }
    size_t len = ltc_utf16_to_utf8(NULL, 0, out, wlen);
    char *res = NULL;
    if (flags & kFmAllocateBuffer) {
        size_t n = len + 1 > size ? len + 1 : size;
        res = (char *)calloc(n, 1);
        if (!res) { free(out); SetLastError(8); return 0; }
        ltc_utf16_to_utf8(res, len + 1, out, wlen);
        *(char **)buf = res;
    } else {
        if (size < len + 1) { free(out); SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
        ltc_utf16_to_utf8(buf, len + 1, out, wlen);
    }
    free(out);
    return (unsigned int)len;
}

} /* extern "C" */
