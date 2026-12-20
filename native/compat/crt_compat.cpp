/*
 * crt_compat.cpp - implementation of crt_compat.h (all functions have C linkage).
 * Compiled with -fno-builtin (several functions shadow names the optimizer knows).
 */
#include "crt_compat.h"
#include "hostpath.h"

#include <dirent.h>
#include <fnmatch.h>
#include <limits.h>
#include <mach/mach_time.h>
#include <malloc/malloc.h>
#include <sys/time.h>

extern "C" {

/* ========================================================================================== */
/* per-thread CRT state (native port, B28: pthread keys instead of __thread, see crt_compat.h) */
/* ========================================================================================== */
static pthread_key_t  g_ltc_keys[LTC_TLS_COUNT];
static pthread_once_t g_ltc_keys_once = PTHREAD_ONCE_INIT;
static int            g_ltc_keys_state;                     /* 0 none, 1 live, 2 image torn down */
static uintptr_t      g_ltc_tls_fallback[LTC_TLS_COUNT];    /* no keys (exhausted / teardown) */

static void ltc_keys_create(void)
{
    int i;
    for (i = 0; i < LTC_TLS_COUNT; ++i)
        if (pthread_key_create(&g_ltc_keys[i], NULL) != 0) break; /* no destructor: values are scalars */
    if (i < LTC_TLS_COUNT) { /* out of keys: fall back to process-wide slots */
        while (i-- > 0) pthread_key_delete(g_ltc_keys[i]);
        return;
    }
    __atomic_store_n(&g_ltc_keys_state, 1, __ATOMIC_RELEASE);
}

static inline int ltc_keys_live(void)
{
    int s = __atomic_load_n(&g_ltc_keys_state, __ATOMIC_ACQUIRE);
    if (s == 0) {
        pthread_once(&g_ltc_keys_once, ltc_keys_create);
        s = __atomic_load_n(&g_ltc_keys_state, __ATOMIC_ACQUIRE);
    }
    return s == 1;
}

uintptr_t ltc_tls_get(int slot)
{
    return ltc_keys_live() ? (uintptr_t)pthread_getspecific(g_ltc_keys[slot]) : g_ltc_tls_fallback[slot];
}

void ltc_tls_set(int slot, uintptr_t v)
{
    if (ltc_keys_live()) pthread_setspecific(g_ltc_keys[slot], (const void *)v);
    else g_ltc_tls_fallback[slot] = v;
}

/* Runs when this image is unloaded (dlclose) or at exit. macOS clears the slot in every thread
 * on pthread_key_delete, so a key reused later never sees our stale values. */
__attribute__((destructor)) static void ltc_keys_delete(void)
{
    if (__atomic_exchange_n(&g_ltc_keys_state, 2, __ATOMIC_ACQ_REL) == 1)
        for (int i = 0; i < LTC_TLS_COUNT; ++i) pthread_key_delete(g_ltc_keys[i]);
}

/* ========================================================================================== */
/* MSVC rand / srand / clock (crt_compat.h)                                                   */
/* ========================================================================================== */
/* native port: defined under the libc names so all calls in our images bind here (ltcompat
 * comes before libSystem on every link line); hidden so no other image can bind to them. */
__attribute__((visibility("hidden"))) void srand(unsigned seed)
{
    ltc_tls_set(LTC_TLS_RAND, (uintptr_t)(uint32_t)seed | ((uintptr_t)1 << 32));
}

__attribute__((visibility("hidden"))) int rand(void)
{
    uintptr_t v = ltc_tls_get(LTC_TLS_RAND);
    uint32_t hold = v ? (uint32_t)v : 1u;          /* MSVC _initptd: _holdrand = 1 */
    hold = hold * 214013u + 2531011u;
    ltc_tls_set(LTC_TLS_RAND, (uintptr_t)hold | ((uintptr_t)1 << 32));
    return (int)((hold >> 16) & 0x7FFF);
}

/* nanoseconds since boot, including sleep (Windows tick count / interrupt time semantics) */
static uint64_t ltc_continuous_ns(void)
{
    static mach_timebase_info_data_t tb; /* idempotent racy init is harmless */
    if (!tb.denom) {
        mach_timebase_info_data_t t;
        mach_timebase_info(&t);
        tb.numer = t.numer;
        __atomic_store_n(&tb.denom, t.denom, __ATOMIC_RELEASE);
    }
    return (uint64_t)(((__uint128_t)mach_continuous_time() * tb.numer) / __atomic_load_n(&tb.denom, __ATOMIC_ACQUIRE));
}

/* MSVC 2008 clock(): (now - time at CRT init) in ms. The CRT initializer (__inittime) runs per
 * module with the static CRT, so each image measures from its own start; the constructor below
 * is the equivalent (lazy init covers calls from earlier constructors). Monotonic instead of
 * the system time (GetSystemTimeAsFileTime) MSVC used, so clock changes do not make it jump. */
static uint64_t g_ltc_clock_start;
__attribute__((constructor)) static void ltc_clock_init(void)
{
    uint64_t zero = 0;
    __atomic_compare_exchange_n(&g_ltc_clock_start, &zero, ltc_continuous_ns(), 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

__attribute__((visibility("hidden"))) clock_t clock(void)
{
    if (!__atomic_load_n(&g_ltc_clock_start, __ATOMIC_ACQUIRE)) ltc_clock_init();
    return (clock_t)((ltc_continuous_ns() - __atomic_load_n(&g_ltc_clock_start, __ATOMIC_ACQUIRE)) / 1000000ull);
}

/* ========================================================================================== */
/* strings & numbers                                                                          */
/* ========================================================================================== */
int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
int _strnicmp(const char *a, const char *b, size_t n) { return strncasecmp(a, b, n); }
int _strcmpi(const char *a, const char *b) { return strcasecmp(a, b); }
int stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
int strnicmp(const char *a, const char *b, size_t n) { return strncasecmp(a, b, n); }
int strcmpi(const char *a, const char *b) { return strcasecmp(a, b); }
char *_strdup(const char *s) { return strdup(s); }

char *_strupr(char *s)
{
    for (char *p = s; *p; ++p) *p = (char)toupper((unsigned char)*p);
    return s;
}
char *_strlwr(char *s)
{
    for (char *p = s; *p; ++p) *p = (char)tolower((unsigned char)*p);
    return s;
}
char *strupr(char *s) { return _strupr(s); }
char *strlwr(char *s) { return _strlwr(s); }
char *_strrev(char *s)
{
    size_t n = strlen(s);
    for (size_t i = 0; i < n / 2; ++i) { char t = s[i]; s[i] = s[n - 1 - i]; s[n - 1 - i] = t; }
    return s;
}

static char *ltc_utoa(unsigned long long v, int neg, char *buf, int radix)
{
    char tmp[72];
    int n = 0;
    if (radix < 2 || radix > 36) radix = 10;
    do {
        int d = (int)(v % (unsigned)radix);
        tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned)radix;
    } while (v);
    char *p = buf;
    if (neg) *p++ = '-';
    while (n) *p++ = tmp[--n];
    *p = 0;
    return buf;
}
char *_itoa(int v, char *buf, int radix)
{
    if (radix == 10 && v < 0) return ltc_utoa(0ull - (unsigned long long)(long long)v, 1, buf, 10);
    return ltc_utoa((unsigned)v, 0, buf, radix);
}
char *itoa(int v, char *buf, int radix) { return _itoa(v, buf, radix); }
char *_ltoa(long v, char *buf, int radix) { return _itoa((int)v, buf, radix); }
char *_ultoa(unsigned long v, char *buf, int radix) { return ltc_utoa((uint32_t)v, 0, buf, radix); }
char *_i64toa(long long v, char *buf, int radix)
{
    if (radix == 10 && v < 0) return ltc_utoa(0ull - (unsigned long long)v, 1, buf, 10);
    return ltc_utoa((unsigned long long)v, 0, buf, radix);
}
char *_ui64toa(unsigned long long v, char *buf, int radix) { return ltc_utoa(v, 0, buf, radix); }

/* ========================================================================================== */
/* MSVC printf                                                                                */
/* ========================================================================================== */
static void ltc_invalid(const char *fn, const char *what)
{
    fprintf(stderr, "[compat] %s: %s (MSVC would raise the invalid parameter handler)\n", fn, what);
}

int _vsnprintf(char *buf, size_t count, const char *fmt, va_list ap)
{
    size_t n = ltc_vformat_a(buf, count, fmt, ap);
    if (n < count) { buf[n] = 0; return (int)n; }
    if (n == count) return (int)n;
    return -1;
}
int _snprintf(char *buf, size_t count, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf(buf, count, fmt, ap);
    va_end(ap);
    return n;
}
int _vscprintf(const char *fmt, va_list ap) { return (int)ltc_vformat_a(NULL, 0, fmt, ap); }
int _scprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vscprintf(fmt, ap);
    va_end(ap);
    return n;
}

int vsprintf_s(char *buf, size_t size, const char *fmt, va_list ap)
{
    if (!buf || !size || !fmt) { ltc_invalid("vsprintf_s", "null buffer/format"); return -1; }
    size_t n = ltc_vformat_a(buf, size - 1, fmt, ap);
    if (n >= size) { buf[0] = 0; ltc_invalid("vsprintf_s", "buffer too small"); return -1; }
    buf[n] = 0;
    return (int)n;
}
int sprintf_s(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsprintf_s(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
int _vsnprintf_s(char *buf, size_t size, size_t count, const char *fmt, va_list ap)
{
    if (!buf || !size || !fmt) { ltc_invalid("_vsnprintf_s", "null buffer/format"); return -1; }
    size_t limit = (count == _TRUNCATE || count >= size) ? size - 1 : count;
    size_t n = ltc_vformat_a(buf, limit, fmt, ap);
    if (n <= limit) { buf[n] = 0; return (int)n; }
    if (count == _TRUNCATE || count < size) { buf[limit] = 0; return -1; }
    buf[0] = 0;
    ltc_invalid("_vsnprintf_s", "buffer too small");
    return -1;
}
int _snprintf_s(char *buf, size_t size, size_t count, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf_s(buf, size, count, fmt, ap);
    va_end(ap);
    return n;
}

errno_t strcpy_s(char *dst, size_t size, const char *src)
{
    if (!dst || !size) { ltc_invalid("strcpy_s", "null/empty destination"); return EINVAL; }
    if (!src) { dst[0] = 0; ltc_invalid("strcpy_s", "null source"); return EINVAL; }
    size_t n = strlen(src);
    if (n >= size) { dst[0] = 0; ltc_invalid("strcpy_s", "buffer too small"); return ERANGE; }
    memcpy(dst, src, n + 1);
    return 0;
}
errno_t strncpy_s(char *dst, size_t size, const char *src, size_t count)
{
    if (!dst || !size) { ltc_invalid("strncpy_s", "null/empty destination"); return EINVAL; }
    if (!src) { dst[0] = 0; if (count == 0) return 0; ltc_invalid("strncpy_s", "null source"); return EINVAL; }
    size_t n = strnlen(src, count == _TRUNCATE ? size : count);
    if (count == _TRUNCATE) {
        if (n >= size) { memcpy(dst, src, size - 1); dst[size - 1] = 0; return STRUNCATE; }
    } else if (n >= size) {
        dst[0] = 0; ltc_invalid("strncpy_s", "buffer too small"); return ERANGE;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
    return 0;
}
errno_t strcat_s(char *dst, size_t size, const char *src)
{
    if (!dst || !size) { ltc_invalid("strcat_s", "null/empty destination"); return EINVAL; }
    size_t d = strnlen(dst, size);
    if (d == size) { dst[0] = 0; ltc_invalid("strcat_s", "destination not terminated"); return EINVAL; }
    if (!src) { dst[0] = 0; ltc_invalid("strcat_s", "null source"); return EINVAL; }
    size_t n = strlen(src);
    if (d + n >= size) { dst[0] = 0; ltc_invalid("strcat_s", "buffer too small"); return ERANGE; }
    memcpy(dst + d, src, n + 1);
    return 0;
}
errno_t strncat_s(char *dst, size_t size, const char *src, size_t count)
{
    if (!dst || !size) { ltc_invalid("strncat_s", "null/empty destination"); return EINVAL; }
    size_t d = strnlen(dst, size);
    if (d == size) { dst[0] = 0; ltc_invalid("strncat_s", "destination not terminated"); return EINVAL; }
    if (!src) { if (count == 0) return 0; dst[0] = 0; ltc_invalid("strncat_s", "null source"); return EINVAL; }
    size_t n = strnlen(src, count == _TRUNCATE ? size : count);
    if (d + n >= size) {
        if (count == _TRUNCATE) { memcpy(dst + d, src, size - 1 - d); dst[size - 1] = 0; return STRUNCATE; }
        dst[0] = 0; ltc_invalid("strncat_s", "buffer too small"); return ERANGE;
    }
    memcpy(dst + d, src, n);
    dst[d + n] = 0;
    return 0;
}
errno_t _strlwr_s(char *s, size_t size)
{
    if (!s || strnlen(s, size) == size) { ltc_invalid("_strlwr_s", "bad string"); return EINVAL; }
    _strlwr(s);
    return 0;
}
errno_t _strupr_s(char *s, size_t size)
{
    if (!s || strnlen(s, size) == size) { ltc_invalid("_strupr_s", "bad string"); return EINVAL; }
    _strupr(s);
    return 0;
}
errno_t _itoa_s(int v, char *buf, size_t size, int radix)
{
    char tmp[40];
    _itoa(v, tmp, radix);
    return strcpy_s(buf, size, tmp);
}

/* sscanf_s: rewrite the format so plain vsscanf can run it. Every argument of scanf is a
 * pointer, so the pointers are collected (dropping the buffer-size arguments that follow
 * %s/%c/%[) and passed as a fixed-size list. Sizes are turned into field widths so the
 * buffers stay protected. */
#define LTC_SCANF_MAX_ARGS 32
/* Rewrites an MSVC scanf format for the native libc and collects the target pointers.
 * secure: sscanf_s rules (%s %c %[ take an extra unsigned buffer size, turned into a width).
 * MSVC length rules: %l on integer conversions is 32-bit (dropped), %I64 -> ll, %I32 -> none,
 * %I -> z, %L on floats is double (long double == double in MSVC) -> l. */
static char *ltc_scanf_prepare(const char *fmt, va_list *ap, int secure, void **args, int *pnargs)
{
    size_t flen = strlen(fmt);
    char *nf = (char *)malloc(flen * 2 + 64);
    int nargs = 0;
    if (!nf) return NULL;
    char *o = nf;
    const char *p = fmt;
    while (*p) {
        if (*p != '%') { *o++ = *p++; continue; }
        *o++ = *p++;
        if (*p == '%') { *o++ = *p++; continue; }
        int suppress = 0;
        if (*p == '*') { suppress = 1; *o++ = *p++; }
        int haswidth = 0;
        while (*p >= '0' && *p <= '9') { haswidth = 1; *o++ = *p++; }
        /* length modifiers */
        char lenmod[4] = {0};
        int ln = 0;
        while (*p && strchr("hlLqjztI", *p) && ln < 3) {
            if (*p == 'I' && p[1] == '6' && p[2] == '4') { lenmod[ln++] = 'l'; lenmod[ln++] = 'l'; p += 3; continue; }
            if (*p == 'I' && p[1] == '3' && p[2] == '2') { p += 3; continue; }
            if (*p == 'I') { lenmod[ln++] = 'z'; p++; continue; }
            lenmod[ln++] = *p++;
        }
        char conv = *p ? *p++ : 0;
        int needsize = secure && (conv == 's' || conv == 'c' || conv == '[' || conv == 'S' || conv == 'C');
        unsigned size = 0;
        void *ptr = NULL;
        if (!suppress) {
            ptr = va_arg(*ap, void *);
            if (needsize) size = va_arg(*ap, unsigned);
            if (nargs < LTC_SCANF_MAX_ARGS) args[nargs++] = ptr;
        }
        if (needsize && !suppress && !haswidth && size > 0) {
            unsigned w = (conv == 'c' || conv == 'C') ? 1 : size - 1;
            o += snprintf(o, 16, "%u", w);
        }
        /* %ld in MSVC is 32-bit */
        if (ln == 1 && lenmod[0] == 'l' && conv && strchr("diouxXn", conv)) { ln = 0; lenmod[0] = 0; }
        /* %Lf in MSVC is a double */
        if (ln == 1 && lenmod[0] == 'L' && conv && strchr("eEfgGaA", conv)) lenmod[0] = 'l';
        for (int i = 0; i < ln; ++i) *o++ = lenmod[i];
        if (conv == 'S') conv = 's'; /* wide scanning not supported: read narrow */
        if (conv == 'C') conv = 'c';
        if (conv) *o++ = conv;
        if (conv == '[') { /* copy the scanset */
            if (*p == '^') *o++ = *p++;
            if (*p == ']') *o++ = *p++;
            while (*p && *p != ']') *o++ = *p++;
            if (*p) *o++ = *p++;
        }
    }
    *o = 0;
    *pnargs = nargs;
    return nf;
}
#define LTC_SCANF_ARGS(a) a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], \
    a[12], a[13], a[14], a[15], a[16], a[17], a[18], a[19], a[20], a[21], a[22], a[23], a[24], a[25], \
    a[26], a[27], a[28], a[29], a[30], a[31]

int vsscanf_s(const char *str, const char *fmt, va_list ap)
{
    void *args[LTC_SCANF_MAX_ARGS] = {0};
    int nargs = 0;
    va_list aq;
    va_copy(aq, ap);
    char *nf = ltc_scanf_prepare(fmt, &aq, 1, args, &nargs);
    va_end(aq);
    if (!nf) return -1;
    int r = sscanf(str, nf, LTC_SCANF_ARGS(args));
    free(nf);
    return r;
}
int sscanf_s(const char *str, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsscanf_s(str, fmt, ap);
    va_end(ap);
    return n;
}

/* ---- msvc_stdio.h: plain narrow printf/scanf with MSVC 32-bit semantics ---- */
int ltc_msvc_vsprintf(char *buf, const char *fmt, va_list ap)
{
    size_t n = ltc_vformat_a(buf, (size_t)INT_MAX, fmt, ap);
    buf[n] = 0;
    return (int)n;
}
int ltc_msvc_sprintf(char *buf, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = ltc_msvc_vsprintf(buf, fmt, ap);
    va_end(ap);
    return n;
}
int ltc_msvc_vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap)
{
    if (!buf || !cap) return (int)ltc_vformat_a(NULL, 0, fmt, ap);
    size_t n = ltc_vformat_a(buf, cap - 1, fmt, ap);
    buf[n < cap - 1 ? n : cap - 1] = 0;
    return (int)n;
}
int ltc_msvc_snprintf(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = ltc_msvc_vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return n;
}
int ltc_msvc_vfprintf(FILE *f, const char *fmt, va_list ap)
{
    char small[1024];
    va_list aq;
    va_copy(aq, ap);
    size_t n = ltc_vformat_a(small, sizeof(small) - 1, fmt, aq);
    va_end(aq);
    if (n < sizeof(small)) { fwrite(small, 1, n, f); return (int)n; }
    char *big = (char *)malloc(n + 1);
    if (!big) return -1;
    ltc_vformat_a(big, n, fmt, ap);
    fwrite(big, 1, n, f);
    free(big);
    return (int)n;
}
int ltc_msvc_fprintf(FILE *f, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = ltc_msvc_vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}
int ltc_msvc_vprintf(const char *fmt, va_list ap) { return ltc_msvc_vfprintf(stdout, fmt, ap); }
int ltc_msvc_printf(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = ltc_msvc_vfprintf(stdout, fmt, ap);
    va_end(ap);
    return n;
}
int ltc_msvc_vsscanf(const char *str, const char *fmt, va_list ap)
{
    void *args[LTC_SCANF_MAX_ARGS] = {0};
    int nargs = 0;
    va_list aq;
    va_copy(aq, ap);
    char *nf = ltc_scanf_prepare(fmt, &aq, 0, args, &nargs);
    va_end(aq);
    if (!nf) return -1;
    int r = sscanf(str, nf, LTC_SCANF_ARGS(args));
    free(nf);
    return r;
}
int ltc_msvc_sscanf(const char *str, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = ltc_msvc_vsscanf(str, fmt, ap);
    va_end(ap);
    return n;
}
int ltc_msvc_vfscanf(FILE *f, const char *fmt, va_list ap)
{
    void *args[LTC_SCANF_MAX_ARGS] = {0};
    int nargs = 0;
    va_list aq;
    va_copy(aq, ap);
    char *nf = ltc_scanf_prepare(fmt, &aq, 0, args, &nargs);
    va_end(aq);
    if (!nf) return -1;
    int r = fscanf(f, nf, LTC_SCANF_ARGS(args));
    free(nf);
    return r;
}
int ltc_msvc_fscanf(FILE *f, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = ltc_msvc_vfscanf(f, fmt, ap);
    va_end(ap);
    return n;
}

/* ========================================================================================== */
/* files & paths                                                                              */
/* ========================================================================================== */
/* native port: was a __thread variable (TLV descriptors keep the image from unloading, B28) */
DWORD GetLastError(void) { return (DWORD)ltc_tls_get(LTC_TLS_LASTERROR); }
void SetLastError(DWORD e) { ltc_tls_set(LTC_TLS_LASTERROR, (uintptr_t)e); }

static DWORD ltc_errno_to_win32(int e)
{
    switch (e) {
    case 0: return ERROR_SUCCESS;
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EACCES: case EPERM: return ERROR_ACCESS_DENIED;
    case EEXIST: return ERROR_ALREADY_EXISTS;
    default: return 0x1F; /* ERROR_GEN_FAILURE */
    }
}

/* copies `in` into `out` replacing '\' with '/' (lexical only, for paths that need not exist) */
static void ltc_slashes(char *out, size_t cap, const char *in)
{
    size_t i = 0;
    for (; in[i] && i + 1 < cap; ++i) out[i] = in[i] == '\\' ? '/' : in[i];
    out[i] = 0;
}

/* native port: Windows path -> host path (separators + case-insensitive lookup, hostpath.h).
 * Returns 0 with errno set when the path is NULL or too long. */
static int ltc_hostpath(char *out, size_t cap, const char *in, int forWrite)
{
    if (!in) { errno = EINVAL; return 0; }
    if (ltc_resolve_path(in, out, cap, forWrite) != 0) { errno = ENAMETOOLONG; return 0; }
    return 1;
}

/* MSVC CRT functions validate their path argument (invalid parameter -> EINVAL, -1) */
#define LTC_CRT_PATH(fn, p, out, forWrite)                                              \
    do {                                                                                \
        if (!(p)) { ltc_invalid(fn, "null path"); errno = EINVAL; return -1; }         \
        if (!ltc_hostpath((out), sizeof(out), (p), (forWrite))) return -1;             \
    } while (0)
/* Win32 API path argument: NULL -> FALSE/ERROR_INVALID_PARAMETER (native port, WP-CRT 8) */
#define LTC_API_PATH(p, out, forWrite, failval)                                         \
    do {                                                                                \
        if (!(p)) { SetLastError(ERROR_INVALID_PARAMETER); return (failval); }          \
        if (!ltc_hostpath((out), sizeof(out), (p), (forWrite))) { SetLastError(ERROR_PATH_NOT_FOUND); return (failval); } \
    } while (0)

/* fopen itself is wrapped in hostpath.cpp (path resolution for every caller in the image) */
errno_t fopen_s(FILE **fp, const char *name, const char *mode)
{
    if (!fp || !name || !mode) { if (fp) *fp = NULL; ltc_invalid("fopen_s", "null argument"); return EINVAL; }
    *fp = fopen(name, mode);
    return *fp ? 0 : errno;
}

FILE *_wfopen(const wchar_t *name, const wchar_t *mode)
{
    if (!name || !mode) { ltc_invalid("_wfopen", "null argument"); errno = EINVAL; return NULL; }
    char n[PATH_MAX * 3], m[32];
    ltc_utf16_to_utf8(n, sizeof(n), name, (size_t)-1);
    ltc_utf16_to_utf8(m, sizeof(m), mode, (size_t)-1);
    return fopen(n, m);
}
errno_t _wfopen_s(FILE **fp, const wchar_t *name, const wchar_t *mode)
{
    if (!fp || !name || !mode) { if (fp) *fp = NULL; ltc_invalid("_wfopen_s", "null argument"); return EINVAL; }
    *fp = _wfopen(name, mode);
    return *fp ? 0 : errno;
}
int vfprintf_s(FILE *f, const char *fmt, va_list ap)
{
    va_list ap2;
    va_copy(ap2, ap);
    size_t n = ltc_vformat_a(NULL, 0, fmt, ap2);
    va_end(ap2);
    char stackbuf[1024];
    char *buf = n < sizeof(stackbuf) ? stackbuf : (char *)malloc(n + 1);
    if (!buf) return -1;
    ltc_vformat_a(buf, n, fmt, ap);
    buf[n] = 0;
    size_t w = fwrite(buf, 1, n, f);
    if (buf != stackbuf) free(buf);
    return (int)w;
}
int fprintf_s(FILE *f, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf_s(f, fmt, ap);
    va_end(ap);
    return n;
}
int printf_s(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf_s(stdout, fmt, ap);
    va_end(ap);
    return n;
}

void _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext)
{
    const char *p = path;
    if (!path) { ltc_invalid("_splitpath", "null path"); errno = EINVAL; return; }
    if (drive) drive[0] = 0;
    if (p[0] && p[1] == ':') {
        if (drive) { drive[0] = p[0]; drive[1] = ':'; drive[2] = 0; }
        p += 2;
    }
    const char *lastsep = NULL, *lastdot = NULL;
    for (const char *q = p; *q; ++q) {
        if (*q == '/' || *q == '\\') lastsep = q;
        else if (*q == '.') lastdot = q;
    }
    const char *base = lastsep ? lastsep + 1 : p;
    if (lastdot && lastdot < base) lastdot = NULL;
    if (dir) {
        size_t n = (size_t)(base - p);
        if (n > _MAX_DIR - 1) n = _MAX_DIR - 1;
        memcpy(dir, p, n);
        dir[n] = 0;
    }
    const char *bend = lastdot ? lastdot : base + strlen(base);
    if (fname) {
        size_t n = (size_t)(bend - base);
        if (n > _MAX_FNAME - 1) n = _MAX_FNAME - 1;
        memcpy(fname, base, n);
        fname[n] = 0;
    }
    if (ext) {
        if (lastdot) { strncpy(ext, lastdot, _MAX_EXT - 1); ext[_MAX_EXT - 1] = 0; }
        else ext[0] = 0;
    }
}

void _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext)
{
    if (!path) { ltc_invalid("_makepath", "null path"); errno = EINVAL; return; }
    path[0] = 0;
    if (drive && *drive) { strncat(path, drive, 1); strcat(path, ":"); }
    if (dir && *dir) {
        strcat(path, dir);
        size_t n = strlen(path);
        if (path[n - 1] != '/' && path[n - 1] != '\\') strcat(path, "/");
    }
    if (fname) strcat(path, fname);
    if (ext && *ext) {
        if (*ext != '.') strcat(path, ".");
        strcat(path, ext);
    }
}

char *_fullpath(char *abs, const char *rel, size_t maxlen)
{
    char in[PATH_MAX], out[PATH_MAX];
    ltc_slashes(in, sizeof(in), rel && *rel ? rel : ".");
    if (in[0] != '/') {
        char cwd[PATH_MAX];
        if (!getcwd(cwd, sizeof(cwd))) return NULL;
        snprintf(out, sizeof(out), "%s/%s", cwd, in);
    } else {
        snprintf(out, sizeof(out), "%s", in);
    }
    /* normalize "." and ".." lexically (the file need not exist, unlike realpath) */
    char norm[PATH_MAX];
    size_t n = 0;
    const char *s = out;
    while (*s) {
        while (*s == '/') ++s;
        if (!*s) break;
        const char *e = strchr(s, '/');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        if (len == 1 && s[0] == '.') { /* skip */ }
        else if (len == 2 && s[0] == '.' && s[1] == '.') {
            while (n > 0 && norm[n - 1] != '/') --n;
            if (n > 0) --n;
        } else {
            if (n + 1 + len >= sizeof(norm)) return NULL;
            norm[n++] = '/';
            memcpy(norm + n, s, len);
            n += len;
        }
        s += len;
    }
    if (n == 0) norm[n++] = '/';
    norm[n] = 0;
    if (!abs) return strdup(norm);
    if (n >= maxlen) return NULL;
    memcpy(abs, norm, n + 1);
    return abs;
}

int _access(const char *path, int mode)
{
    char p[PATH_MAX];
    LTC_CRT_PATH("_access", path, p, 0);
    int m = F_OK;
    if (mode & 2) m |= W_OK;
    if (mode & 4) m |= R_OK;
    return access(p, m);
}
int _mkdir(const char *path)
{
    char p[PATH_MAX];
    LTC_CRT_PATH("_mkdir", path, p, 1);
    return mkdir(p, 0755);
}
int _rmdir(const char *path)
{
    char p[PATH_MAX];
    LTC_CRT_PATH("_rmdir", path, p, 0);
    return rmdir(p);
}
/* MSVC _unlink is remove() (DeleteFile + _dosmaperr): EACCES for a directory, not macOS EPERM */
int _unlink(const char *path)
{
    if (!path) { ltc_invalid("_unlink", "null path"); errno = EINVAL; return -1; }
    return remove(path); /* compat remove (hostpath.cpp): resolves the path */
}
char *_getcwd(char *buf, int size) { return getcwd(buf, (size_t)size); }
int _chdir(const char *path)
{
    char p[PATH_MAX];
    LTC_CRT_PATH("_chdir", path, p, 0);
    return chdir(p);
}

/* ---- _findfirst ---- */
typedef struct {
    DIR  *dir;
    char  dirpath[PATH_MAX];
    char  pattern[256];
} ltc_find;

static int ltc_find_fill(ltc_find *f, struct _finddata_t *info)
{
    struct dirent *de;
    while ((de = readdir(f->dir)) != NULL) {
        if (fnmatch(f->pattern, de->d_name, FNM_CASEFOLD) != 0) continue;
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", f->dirpath, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        memset(info, 0, sizeof(*info));
        info->attrib = S_ISDIR(st.st_mode) ? _A_SUBDIR : _A_ARCH;
        if (!(st.st_mode & S_IWUSR)) info->attrib |= _A_RDONLY;
        if (de->d_name[0] == '.' && strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) info->attrib |= _A_HIDDEN;
        info->time_create = st.st_birthtimespec.tv_sec;
        info->time_access = st.st_atimespec.tv_sec;
        info->time_write = st.st_mtimespec.tv_sec;
        info->size = (uint32_t)st.st_size;
        strncpy(info->name, de->d_name, sizeof(info->name) - 1);
        return 1;
    }
    return 0;
}

intptr_t _findfirst(const char *spec, struct _finddata_t *info)
{
    if (!spec || !info) { ltc_invalid("_findfirst", "null argument"); errno = EINVAL; return -1; }
    char p[PATH_MAX];
    ltc_slashes(p, sizeof(p), spec);
    ltc_find *f = (ltc_find *)calloc(1, sizeof(ltc_find));
    if (!f) return -1;
    char *slash = strrchr(p, '/');
    if (slash) {
        *slash = 0;
        /* the directory part is a real path (case-insensitive lookup); the pattern is matched
         * case-insensitively by ltc_find_fill */
        if (slash == p || ltc_resolve_path(p, f->dirpath, sizeof(f->dirpath), 0) != 0)
            snprintf(f->dirpath, sizeof(f->dirpath), "%s", slash == p ? "/" : p);
        snprintf(f->pattern, sizeof(f->pattern), "%s", slash + 1);
    } else {
        snprintf(f->dirpath, sizeof(f->dirpath), ".");
        snprintf(f->pattern, sizeof(f->pattern), "%s", p);
    }
    if (!strcmp(f->pattern, "*.*") || !f->pattern[0]) strcpy(f->pattern, "*"); /* DOS semantics */
    f->dir = opendir(f->dirpath);
    if (!f->dir) { SetLastError(ltc_errno_to_win32(errno)); free(f); errno = ENOENT; return -1; }
    if (!ltc_find_fill(f, info)) { closedir(f->dir); free(f); errno = ENOENT; return -1; }
    return (intptr_t)f;
}

int _findnext(intptr_t h, struct _finddata_t *info)
{
    if (h == -1 || !h) { errno = EINVAL; return -1; }
    if (!ltc_find_fill((ltc_find *)h, info)) { errno = ENOENT; return -1; }
    return 0;
}

int _findclose(intptr_t h)
{
    if (h == -1 || !h) return -1;
    ltc_find *f = (ltc_find *)h;
    closedir(f->dir);
    free(f);
    return 0;
}

DWORD GetFileAttributesA(const char *path)
{
    char p[PATH_MAX];
    LTC_API_PATH(path, p, 0, INVALID_FILE_ATTRIBUTES);
    struct stat st;
    if (stat(p, &st) != 0) { SetLastError(ltc_errno_to_win32(errno)); return INVALID_FILE_ATTRIBUTES; }
    DWORD a = 0;
    if (S_ISDIR(st.st_mode)) a |= FILE_ATTRIBUTE_DIRECTORY;
    if (!(st.st_mode & S_IWUSR)) a |= FILE_ATTRIBUTE_READONLY;
    return a ? a : FILE_ATTRIBUTE_NORMAL;
}

BOOL SetFileAttributesA(const char *path, DWORD attrs)
{
    char p[PATH_MAX];
    LTC_API_PATH(path, p, 0, FALSE);
    struct stat st;
    if (stat(p, &st) != 0) { SetLastError(ltc_errno_to_win32(errno)); return FALSE; }
    mode_t m = st.st_mode & 07777;
    if (attrs & FILE_ATTRIBUTE_READONLY) m &= (mode_t)~(S_IWUSR | S_IWGRP | S_IWOTH);
    else m |= S_IWUSR;
    if (chmod(p, m) != 0) { SetLastError(ltc_errno_to_win32(errno)); return FALSE; }
    return TRUE;
}

DWORD GetFullPathNameA(const char *path, DWORD size, char *buf, char **filepart)
{
    char tmp[PATH_MAX];
    if (!path) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (!_fullpath(tmp, path, sizeof(tmp))) return 0;
    DWORD n = (DWORD)strlen(tmp);
    if (!buf || n + 1 > size) return n + 1;
    memcpy(buf, tmp, n + 1);
    if (filepart) { char *s = strrchr(buf, '/'); *filepart = s ? s + 1 : buf; }
    return n;
}

BOOL DeleteFileA(const char *path)
{
    char p[PATH_MAX];
    LTC_API_PATH(path, p, 0, FALSE);
    if (unlink(p) != 0) { SetLastError(ltc_errno_to_win32(errno)); return FALSE; }
    return TRUE;
}

BOOL CreateDirectoryA(const char *path, void *secattr)
{
    (void)secattr;
    char p[PATH_MAX];
    LTC_API_PATH(path, p, 1, FALSE);
    if (mkdir(p, 0755) != 0) { SetLastError(ltc_errno_to_win32(errno)); return FALSE; }
    return TRUE;
}

/* ========================================================================================== */
/* time                                                                                       */
/* ========================================================================================== */
/* native port: Windows tick counts keep running while the machine sleeps (CLOCK_UPTIME_RAW
 * does not); mach_continuous_time does, like the Windows interrupt time. */
DWORD GetTickCount(void) { return (DWORD)(ltc_continuous_ns() / 1000000ull); }
ULONGLONG GetTickCount64(void) { return ltc_continuous_ns() / 1000000ull; }
DWORD timeGetTime(void) { return GetTickCount(); }

BOOL QueryPerformanceCounter(LARGE_INTEGER *c)
{
    c->QuadPart = (LONGLONG)mach_absolute_time();
    return TRUE;
}
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f)
{
    static LONGLONG freq;
    if (!freq) {
        mach_timebase_info_data_t tb;
        mach_timebase_info(&tb);
        /* ticks * numer / denom = ns  =>  ticks per second = 1e9 * denom / numer */
        freq = (LONGLONG)(1000000000ull * tb.denom / tb.numer);
    }
    f->QuadPart = freq;
    return TRUE;
}

void Sleep(DWORD ms)
{
    if (ms == 0) { sched_yield(); return; }
    struct timespec ts = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
}

static void ltc_fill_systime(SYSTEMTIME *st, int local)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    time_t t = tv.tv_sec;
    struct tm tmv;
    if (local) localtime_r(&t, &tmv); else gmtime_r(&t, &tmv);
    st->wYear = (WORD)(tmv.tm_year + 1900);
    st->wMonth = (WORD)(tmv.tm_mon + 1);
    st->wDayOfWeek = (WORD)tmv.tm_wday;
    st->wDay = (WORD)tmv.tm_mday;
    st->wHour = (WORD)tmv.tm_hour;
    st->wMinute = (WORD)tmv.tm_min;
    st->wSecond = (WORD)tmv.tm_sec;
    st->wMilliseconds = (WORD)(tv.tv_usec / 1000);
}
void GetLocalTime(SYSTEMTIME *st) { ltc_fill_systime(st, 1); }
void GetSystemTime(SYSTEMTIME *st) { ltc_fill_systime(st, 0); }

/* ========================================================================================== */
/* threads                                                                                    */
/* ========================================================================================== */
void InitializeCriticalSection(CRITICAL_SECTION *cs)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&cs->mutex, &a);
    pthread_mutexattr_destroy(&a);
    cs->initialized = 1;
}
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *cs, DWORD spin)
{
    (void)spin;
    InitializeCriticalSection(cs);
    return TRUE;
}
void EnterCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_lock(&cs->mutex); }
BOOL TryEnterCriticalSection(CRITICAL_SECTION *cs) { return pthread_mutex_trylock(&cs->mutex) == 0; }
void LeaveCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_unlock(&cs->mutex); }
void DeleteCriticalSection(CRITICAL_SECTION *cs)
{
    if (cs->initialized) pthread_mutex_destroy(&cs->mutex);
    cs->initialized = 0;
}
DWORD GetCurrentThreadId(void)
{
    uint64_t tid = 0;
    pthread_threadid_np(NULL, &tid);
    return (DWORD)tid;
}
DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }

/* ========================================================================================== */
/* debug / errors                                                                             */
/* ========================================================================================== */
void _ReadBarrier(void) { __atomic_signal_fence(__ATOMIC_SEQ_CST); }
void _WriteBarrier(void) { __atomic_signal_fence(__ATOMIC_SEQ_CST); }

errno_t memcpy_s(void *dst, size_t dstsize, const void *src, size_t n)
{
    if (n == 0) return 0;
    if (!dst || !src || dstsize < n) {
        if (dst && dstsize) memset(dst, 0, dstsize);
        ltc_invalid("memcpy_s", "buffer too small");
        return dst && src ? ERANGE : EINVAL;
    }
    memcpy(dst, src, n);
    return 0;
}
errno_t memmove_s(void *dst, size_t dstsize, const void *src, size_t n)
{
    if (n == 0) return 0;
    if (!dst || !src || dstsize < n) { ltc_invalid("memmove_s", "buffer too small"); return dst && src ? ERANGE : EINVAL; }
    memmove(dst, src, n);
    return 0;
}

void OutputDebugStringA(const char *s)
{
    if (!s) return;
    fputs(s, stderr);
}
void OutputDebugStringW(const wchar_t *s)
{
    if (!s) return;
    size_t n = ltc_utf16_to_utf8(NULL, 0, s, (size_t)-1);
    char *b = (char *)malloc(n + 1);
    if (!b) return;
    ltc_utf16_to_utf8(b, n + 1, s, (size_t)-1);
    fputs(b, stderr);
    free(b);
}

int MessageBoxA(HWND wnd, const char *text, const char *caption, UINT type)
{
    (void)wnd;
    fprintf(stderr, "[MessageBox] %s: %s\n", caption ? caption : "", text ? text : "");
    UINT kind = type & 0x0F;
    if (kind == MB_YESNO || kind == 3 /* MB_YESNOCANCEL */) return IDYES;
    return IDOK;
}
int MessageBoxW(HWND wnd, const wchar_t *text, const wchar_t *caption, UINT type)
{
    char t[2048], c[256];
    ltc_utf16_to_utf8(t, sizeof(t), text ? text : L"", (size_t)-1);
    ltc_utf16_to_utf8(c, sizeof(c), caption ? caption : L"", (size_t)-1);
    return MessageBoxA(wnd, t, c, type);
}

/* ========================================================================================== */
/* memory                                                                                     */
/* ========================================================================================== */
void *_aligned_malloc(size_t size, size_t align)
{
    void *p = NULL;
    if (align < sizeof(void *)) align = sizeof(void *);
    if (posix_memalign(&p, align, size ? size : 1) != 0) return NULL;
    return p;
}
void _aligned_free(void *p) { free(p); }
size_t _msize(void *p) { return malloc_size(p); }

} /* extern "C" */
