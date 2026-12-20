/*
 * msvc_stdio.h - MSVC (32-bit) semantics for the narrow printf/scanf family in original code.
 *
 * Included last by ltcompat.h. The original sources were written for MSVC 2008, where
 *   - 'long' is 32-bit, so "%ld"/"%lu"/"%lx" read/write 32-bit integers. Natively long is 64-bit:
 *     sscanf("%lu", &uint32) writes 8 bytes (heap/stack corruption) and printf("%ld", int) reads
 *     the undefined upper half of the 8-byte vararg slot.
 *   - "%S" / "%ls" / "%lc" in a narrow format are wide (2-byte wchar_t here, 4-byte in libc).
 *   - "%I64d" / "%I32d" / "%Id" length prefixes exist.
 * printf-style calls are routed to the MSVC formatter (ltc_vformat_a, compat/wcrt16.cpp) and
 * scanf-style calls get their format rewritten (compat/crt_compat.cpp). Port code that wants
 * the native libc behaviour defines LTCOMPAT_NO_MSVC_STDIO before ltcompat.h.
 */
#ifndef LTCOMPAT_MSVC_STDIO_H
#define LTCOMPAT_MSVC_STDIO_H
#ifndef LTCOMPAT_NO_MSVC_STDIO

#include <stdio.h>
#include <stdarg.h>
#include <stddef.h>
#ifdef __cplusplus
#include <cstdio> /* its using-declarations must see the real names first */
extern "C" {
#endif
int ltc_msvc_sprintf(char *buf, const char *fmt, ...);
int ltc_msvc_vsprintf(char *buf, const char *fmt, va_list ap);
int ltc_msvc_snprintf(char *buf, size_t n, const char *fmt, ...);   /* C99 snprintf contract */
int ltc_msvc_vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
int ltc_msvc_printf(const char *fmt, ...);
int ltc_msvc_vprintf(const char *fmt, va_list ap);
int ltc_msvc_fprintf(FILE *f, const char *fmt, ...);
int ltc_msvc_vfprintf(FILE *f, const char *fmt, va_list ap);
int ltc_msvc_sscanf(const char *str, const char *fmt, ...);
int ltc_msvc_vsscanf(const char *str, const char *fmt, va_list ap);
int ltc_msvc_fscanf(FILE *f, const char *fmt, ...);
int ltc_msvc_vfscanf(FILE *f, const char *fmt, va_list ap);
#ifdef __cplusplus
}
namespace std { /* std::sprintf etc. in original code expand to std::ltc_msvc_* */
using ::ltc_msvc_sprintf; using ::ltc_msvc_vsprintf; using ::ltc_msvc_snprintf; using ::ltc_msvc_vsnprintf;
using ::ltc_msvc_printf; using ::ltc_msvc_vprintf; using ::ltc_msvc_fprintf; using ::ltc_msvc_vfprintf;
using ::ltc_msvc_sscanf; using ::ltc_msvc_vsscanf; using ::ltc_msvc_fscanf; using ::ltc_msvc_vfscanf;
}
#endif

/* macOS <stdio.h> may define these as fortify macros */
#undef sprintf
#undef vsprintf
#undef snprintf
#undef vsnprintf
#undef printf
#undef vprintf
#undef fprintf
#undef vfprintf
#undef sscanf
#undef vsscanf
#undef fscanf
#undef vfscanf
#define sprintf   ltc_msvc_sprintf
#define vsprintf  ltc_msvc_vsprintf
#define snprintf  ltc_msvc_snprintf
#define vsnprintf ltc_msvc_vsnprintf
#define printf    ltc_msvc_printf
#define vprintf   ltc_msvc_vprintf
#define fprintf   ltc_msvc_fprintf
#define vfprintf  ltc_msvc_vfprintf
#define sscanf    ltc_msvc_sscanf
#define vsscanf   ltc_msvc_vsscanf
#define fscanf    ltc_msvc_fscanf
#define vfscanf   ltc_msvc_vfscanf

#endif /* LTCOMPAT_NO_MSVC_STDIO */
#endif /* LTCOMPAT_MSVC_STDIO_H */
