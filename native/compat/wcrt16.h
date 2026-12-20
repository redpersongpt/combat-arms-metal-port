/*
 * wcrt16.h - 16-bit wchar_t C runtime for the native macOS port.
 *
 * THE WCHAR DECISION
 *   Everything in the port is compiled with -fshort-wchar, so wchar_t is 2 bytes (UTF-16 code
 *   units) exactly like on Windows. This keeps WCHAR fields in network packets, save files and
 *   resource formats byte-compatible and lets L"..." literals keep working unchanged.
 *
 *   macOS libSystem's wide functions (wcslen, swprintf, wcstol, mbstowcs, ...) assume a 4-byte
 *   wchar_t. wcrt16.c therefore defines functions *with the same names*; because our static
 *   libraries are linked before libSystem, every reference inside our images binds to the 16-bit
 *   versions (verified by tests/test_wcrt16.cpp with dladdr()).
 *
 *   libc++.dylib also contains 4-byte explicit instantiations of std::basic_string<wchar_t>;
 *   compat/wstring16.cpp re-instantiates it with 2-byte wchar_t inside our images (see there).
 *   Wide iostreams / std::locale wide facets / std::to_wstring live only in the dylib and are
 *   NOT usable - use the functions below instead.
 *
 * MSVC printf semantics (both the wide and the narrow MSVC-style entry points):
 *   wide format  : %s %c = wchar_t string/char, %S %C = narrow;   %hs/%hc narrow, %ls/%lc/%ws wide
 *   narrow format: %s %c = char string/char,    %S %C = wide;     same h/l/w overrides
 *   %ld/%lu/%lx read a 32-bit value (MSVC `long`), %I64d/%lld 64-bit, %Id/%zd pointer-sized.
 *   Narrow<->wide conversion uses UTF-8.
 *
 * swscanf/vswscanf follow MSVC's wide scanf on 2-byte input: %s %c %[ store wchar_t (%S %C, %hs
 * %hc store char, UTF-8), %ld/%lu/%lx store 32 bits, %I64d/%lld 64 bits, %f float, %lf/%Lf double.
 * FormatMessageW is native UTF-16 (%1..%99 inserts, %n!fmt!, %0 %n %r %t %%, ARGUMENT_ARRAY,
 * ALLOCATE_BUFFER, IGNORE_INSERTS; the default insert type s is a wchar_t string).
 *
 * Functions that are declared by the SDK but are not 16-bit safe and not implemented here are
 * re-declared with diagnose_if at the bottom, so any use in our code warns
 * (-Wuser-defined-warnings) while uses inside system headers stay silent.
 */
#ifndef LTCOMPAT_WCRT16_H
#define LTCOMPAT_WCRT16_H

#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <wctype.h>
/* Apple's <_wchar.h> `#pragma GCC poison`s every wide function in *C* translation units built
 * with -fshort-wchar, so C code only gets the MSVC extensions below (none of the C sources
 * compiled so far use wide strings). wcrt16.cpp defines LTCOMPAT_WCRT16_IMPL and declares the
 * ISO prototypes itself to avoid clashing with libc++'s const-correct overloads. */
#if defined(__cplusplus) && !defined(LTCOMPAT_WCRT16_IMPL)
#include <wchar.h>
#endif

#ifdef __cplusplus
static_assert(sizeof(wchar_t) == 2, "the port must be built with -fshort-wchar");
#else
_Static_assert(sizeof(wchar_t) == 2, "the port must be built with -fshort-wchar");
#endif

#ifndef _TRUNCATE
#define _TRUNCATE ((size_t)-1)
#endif
#ifndef _ERRNO_T_DEFINED
#define _ERRNO_T_DEFINED
typedef int errno_t;
#endif
#ifndef STRUNCATE
#define STRUNCATE 80   /* MSVC errno value returned by the *_s functions on _TRUNCATE */
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- ISO names, re-implemented for 16-bit wchar_t (override libSystem) ------------------- */
/* (prototypes come from <wchar.h>; listed here for documentation)
 * wcslen wcsnlen wcscpy wcsncpy wcscat wcsncat wcscmp wcsncmp wcschr wcsrchr wcsstr wcspbrk
 * wcsspn wcscspn wcstok wcsdup wcstol wcstoul wcstoll wcstoull wcstod wcstof
 * wmemcpy wmemmove wmemset wmemcmp wmemchr swprintf vswprintf wprintf fwprintf vwprintf
 * vfwprintf swscanf vswscanf mbstowcs wcstombs mbtowc wctomb
 * towlower/towupper/isw* take wint_t (32-bit) and are fine as provided by libSystem. */

/* ---- MSVC extensions ---------------------------------------------------------------------- */
int      _wcsicmp(const wchar_t *a, const wchar_t *b);
int      _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n);
int      wcsicmp(const wchar_t *a, const wchar_t *b);
int      wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *_wcsdup(const wchar_t *s);
wchar_t *_wcslwr(wchar_t *s);
wchar_t *_wcsupr(wchar_t *s);
wchar_t *_wcsrev(wchar_t *s);
wchar_t *_wcsset(wchar_t *s, wchar_t c);
int      _wtoi(const wchar_t *s);
long     _wtol(const wchar_t *s);
long long _wtoi64(const wchar_t *s);
double   _wtof(const wchar_t *s);
wchar_t *_itow(int value, wchar_t *buf, int radix);
wchar_t *_ltow(long value, wchar_t *buf, int radix);
wchar_t *_ultow(unsigned long value, wchar_t *buf, int radix);
wchar_t *_i64tow(long long value, wchar_t *buf, int radix);
wchar_t *_ui64tow(unsigned long long value, wchar_t *buf, int radix);

int _snwprintf(wchar_t *buf, size_t count, const wchar_t *fmt, ...);
int _vsnwprintf(wchar_t *buf, size_t count, const wchar_t *fmt, va_list ap);
int _scwprintf(const wchar_t *fmt, ...);
int _vscwprintf(const wchar_t *fmt, va_list ap);

/* secure variants (MSVC semantics; on overflow: empty string + message on stderr) */
errno_t wcscpy_s(wchar_t *dst, size_t size, const wchar_t *src);
errno_t wcsncpy_s(wchar_t *dst, size_t size, const wchar_t *src, size_t count);
errno_t wcscat_s(wchar_t *dst, size_t size, const wchar_t *src);
errno_t wcsncat_s(wchar_t *dst, size_t size, const wchar_t *src, size_t count);
errno_t _wcslwr_s(wchar_t *s, size_t size);
errno_t _wcsupr_s(wchar_t *s, size_t size);
errno_t _itow_s(int value, wchar_t *buf, size_t size, int radix);
int swprintf_s(wchar_t *buf, size_t size, const wchar_t *fmt, ...);
int vswprintf_s(wchar_t *buf, size_t size, const wchar_t *fmt, va_list ap);
int _snwprintf_s(wchar_t *buf, size_t size, size_t count, const wchar_t *fmt, ...);
int _vsnwprintf_s(wchar_t *buf, size_t size, size_t count, const wchar_t *fmt, va_list ap);

/* ---- port helpers (not MSVC) ------------------------------------------------------------- */
/* UTF-8 -> UTF-16. Writes at most dstcount units incl. terminator (dst may be NULL to measure).
 * Returns number of units needed excluding terminator. Invalid bytes map to U+FFFD. */
size_t ltc_utf8_to_utf16(wchar_t *dst, size_t dstcount, const char *src, size_t srclen /* (size_t)-1 = NUL terminated */);
/* UTF-16 -> UTF-8. Same conventions (bytes). Unpaired surrogates map to U+FFFD. */
size_t ltc_utf16_to_utf8(char *dst, size_t dstcount, const wchar_t *src, size_t srclen);

/* The MSVC-semantics formatter shared by the wide and narrow entry points.
 * Writes at most `cap` units (no terminator is added) and returns the full length that the
 * output would have (like C99 vsnprintf). */
size_t ltc_vformat_w(wchar_t *out, size_t cap, const wchar_t *fmt, va_list ap);
size_t ltc_vformat_a(char *out, size_t cap, const char *fmt, va_list ap);

/* MSVC vswscanf_s (each %s %c %[ target is followed by an unsigned buffer size in elements).
 * The wide scanner behind swscanf/vswscanf; swscanf_s (compat/win32_shell.cpp) can use it. */
int ltc_vswscanf_s(const wchar_t *input, const wchar_t *fmt, va_list ap);

/* Win32 FormatMessageW (implemented in wcrt16.cpp; also declared in win32_shell.h). */
unsigned int FormatMessageW(unsigned int flags, const void *source, unsigned int msgId, unsigned int langId,
                            wchar_t *buf, unsigned int size, va_list *args);
/* The same engine with FormatMessageA conventions (narrow format, default insert type s = char*,
 * UTF-8 output, sizes in bytes) for compat/win32_user.cpp's FormatMessageA to adopt. */
unsigned int ltc_format_message_a(unsigned int flags, const void *source, unsigned int msgId, unsigned int langId,
                                  char *buf, unsigned int size, va_list *args);

#ifdef __cplusplus
} /* extern "C" */
#endif

#if defined(__cplusplus) && !defined(LTCOMPAT_WCRT16_IMPL)
/* ---- C++ overloads that MSVC provides ---------------------------------------------------- */
/* Legacy non-ISO swprintf without a count (MSVC keeps it for C++). Unbounded like sprintf. */
inline int swprintf(wchar_t *buf, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf(buf, (size_t)-1 / sizeof(wchar_t) / 2, fmt, ap);
    va_end(ap);
    return n;
}
inline int vswprintf(wchar_t *buf, const wchar_t *fmt, va_list ap)
{
    return _vsnwprintf(buf, (size_t)-1 / sizeof(wchar_t) / 2, fmt, ap);
}
/* Legacy 2-argument wcstok (not thread safe, like the old MSVC CRT). */
inline wchar_t *wcstok(wchar_t *s, const wchar_t *delim)
{
    static wchar_t *ctx;
    return ::wcstok(s, delim, &ctx);
}

template <size_t N> inline errno_t wcscpy_s(wchar_t (&dst)[N], const wchar_t *src) { return wcscpy_s(dst, N, src); }
template <size_t N> inline errno_t wcsncpy_s(wchar_t (&dst)[N], const wchar_t *src, size_t count) { return wcsncpy_s(dst, N, src, count); }
template <size_t N> inline errno_t wcscat_s(wchar_t (&dst)[N], const wchar_t *src) { return wcscat_s(dst, N, src); }
template <size_t N> inline errno_t wcsncat_s(wchar_t (&dst)[N], const wchar_t *src, size_t count) { return wcsncat_s(dst, N, src, count); }
template <size_t N> inline errno_t _wcslwr_s(wchar_t (&s)[N]) { return _wcslwr_s(s, N); }
template <size_t N> inline errno_t _wcsupr_s(wchar_t (&s)[N]) { return _wcsupr_s(s, N); }
template <size_t N> inline errno_t _itow_s(int v, wchar_t (&buf)[N], int radix) { return _itow_s(v, buf, N, radix); }
template <size_t N> inline int swprintf_s(wchar_t (&buf)[N], const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vswprintf_s(buf, N, fmt, ap);
    va_end(ap);
    return n;
}
template <size_t N> inline int vswprintf_s(wchar_t (&buf)[N], const wchar_t *fmt, va_list ap) { return vswprintf_s(buf, N, fmt, ap); }
template <size_t N> inline int _snwprintf_s(wchar_t (&buf)[N], size_t count, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf_s(buf, N, count, fmt, ap);
    va_end(ap);
    return n;
}
template <size_t N> inline int _vsnwprintf_s(wchar_t (&buf)[N], size_t count, const wchar_t *fmt, va_list ap) { return _vsnwprintf_s(buf, N, count, fmt, ap); }
#endif /* __cplusplus */

/* ---- not 16-bit safe and not implemented yet (C++ only; C has Apple's poison) -------------- */
#if defined(__cplusplus) && !defined(LTCOMPAT_WCRT16_IMPL)
#define LTC_W16_UNSAFE __attribute__((diagnose_if(1, "libSystem version assumes 4-byte wchar_t; not implemented in compat/wcrt16 yet", "warning")))
extern "C" {
/* swscanf / vswscanf are implemented (wcrt16.cpp, B15) */
LTC_W16_UNSAFE int fwscanf(FILE *__restrict, const wchar_t *__restrict, ...);
LTC_W16_UNSAFE int wscanf(const wchar_t *__restrict, ...);
LTC_W16_UNSAFE int fputws(const wchar_t *__restrict, FILE *__restrict);
LTC_W16_UNSAFE wchar_t *fgetws(wchar_t *__restrict, int, FILE *__restrict);
LTC_W16_UNSAFE int wcscoll(const wchar_t *, const wchar_t *);
LTC_W16_UNSAFE size_t wcsxfrm(wchar_t *__restrict, const wchar_t *__restrict, size_t);
LTC_W16_UNSAFE size_t wcsftime(wchar_t *__restrict, size_t, const wchar_t *__restrict, const struct tm *__restrict);
LTC_W16_UNSAFE size_t mbrtowc(wchar_t *__restrict, const char *__restrict, size_t, mbstate_t *__restrict);
LTC_W16_UNSAFE size_t wcrtomb(char *__restrict, wchar_t, mbstate_t *__restrict);
LTC_W16_UNSAFE size_t mbsrtowcs(wchar_t *__restrict, const char **__restrict, size_t, mbstate_t *__restrict);
LTC_W16_UNSAFE size_t wcsrtombs(char *__restrict, const wchar_t **__restrict, size_t, mbstate_t *__restrict);
LTC_W16_UNSAFE int wcswidth(const wchar_t *, size_t);
}
#endif

#endif /* LTCOMPAT_WCRT16_H */
