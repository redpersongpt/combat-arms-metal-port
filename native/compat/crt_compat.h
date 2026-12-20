/*
 * crt_compat.h - MSVC CRT + small kernel32/user32 subset on top of POSIX/macOS.
 *
 * Sections: strings & numbers | MSVC printf/scanf (_s variants) | files & paths |
 *           time | threads (CRITICAL_SECTION, Interlocked*) | debug/error | memory | min/max
 *
 * Semantics follow MSVC where they differ from POSIX (e.g. _snprintf does not terminate on
 * exact fit, %S in narrow formats is a wide string, *_s functions empty the destination and
 * report to stderr instead of calling the invalid parameter handler).
 *
 * Usable from C and C++. Implementation: crt_compat.cpp. Grow it as new code needs more.
 */
#ifndef LTCOMPAT_CRT_COMPAT_H
#define LTCOMPAT_CRT_COMPAT_H

#include "win32types.h"
#include "wcrt16.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <alloca.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================================== */
/* strings & numbers                                                                          */
/* ========================================================================================== */
int   _stricmp(const char *a, const char *b);
int   _strnicmp(const char *a, const char *b, size_t n);
int   _strcmpi(const char *a, const char *b);
int   stricmp(const char *a, const char *b);
int   strnicmp(const char *a, const char *b, size_t n);
int   strcmpi(const char *a, const char *b);
#define _mbsicmp(a, b) _stricmp((const char *)(a), (const char *)(b))
char *_strdup(const char *s);
char *_strupr(char *s);
char *_strlwr(char *s);
char *strupr(char *s);
char *strlwr(char *s);
char *_strrev(char *s);
char *_itoa(int value, char *buf, int radix);
char *_ltoa(long value, char *buf, int radix);   /* value treated as 32-bit (MSVC long) */
char *_ultoa(unsigned long value, char *buf, int radix);
char *_i64toa(long long value, char *buf, int radix);
char *_ui64toa(unsigned long long value, char *buf, int radix);
char *itoa(int value, char *buf, int radix);
#define _atoi64(s)            atoll(s)
#define _strtoi64(s, e, b)    strtoll((s), (e), (b))
#define _strtoui64(s, e, b)   strtoull((s), (e), (b))

/* rand/srand: the MSVC CRT generator (native port: libSystem's rand() is a different generator
 * with RAND_MAX 0x7fffffff; game code scales rand() by RAND_MAX and seeds it, so both the
 * sequence and the range must be MSVC's). holdrand = holdrand * 214013 + 2531011,
 * result (holdrand >> 16) & 0x7FFF. The state is per thread (MSVC _tiddata, initial seed 1)
 * and, because ltcompat is linked statically into every image, per module like /MT.
 * Implemented in crt_compat.cpp under the libc names, so every call in our images binds to it. */
#undef  RAND_MAX
#define RAND_MAX 0x7FFF

/* clock(): MSVC returns wall time in milliseconds since the module's CRT started
 * (native port: libSystem's clock() is process CPU time in microseconds). */
#undef  CLOCKS_PER_SEC
#define CLOCKS_PER_SEC 1000   /* MSVC's definition (usable in #if) */

/* ========================================================================================== */
/* MSVC printf / scanf                                                                        */
/* ========================================================================================== */
int _vsnprintf(char *buf, size_t count, const char *fmt, va_list ap); /* no NUL on exact fit, -1 on overflow */
int _snprintf(char *buf, size_t count, const char *fmt, ...);
int _vscprintf(const char *fmt, va_list ap);
int _scprintf(const char *fmt, ...);

errno_t strcpy_s(char *dst, size_t size, const char *src);
errno_t strncpy_s(char *dst, size_t size, const char *src, size_t count); /* count may be _TRUNCATE */
errno_t strcat_s(char *dst, size_t size, const char *src);
errno_t strncat_s(char *dst, size_t size, const char *src, size_t count);
errno_t _strlwr_s(char *s, size_t size);
errno_t _strupr_s(char *s, size_t size);
errno_t _itoa_s(int value, char *buf, size_t size, int radix);
int sprintf_s(char *buf, size_t size, const char *fmt, ...);
int vsprintf_s(char *buf, size_t size, const char *fmt, va_list ap);
int _snprintf_s(char *buf, size_t size, size_t count, const char *fmt, ...);
int _vsnprintf_s(char *buf, size_t size, size_t count, const char *fmt, va_list ap);
/* sscanf_s: %s %c %[ take an extra (unsigned) buffer size argument, like MSVC. */
int sscanf_s(const char *str, const char *fmt, ...);
int vsscanf_s(const char *str, const char *fmt, va_list ap);

/* ========================================================================================== */
/* files & paths  (Windows paths: '\' separators and case-insensitive names are resolved with  */
/* ltc_resolve_path, compat/hostpath.h; NULL paths fail like MSVC instead of crashing)         */
/* ========================================================================================== */
errno_t fopen_s(FILE **fp, const char *name, const char *mode);
errno_t _wfopen_s(FILE **fp, const wchar_t *name, const wchar_t *mode);
FILE   *_wfopen(const wchar_t *name, const wchar_t *mode);
int     fprintf_s(FILE *f, const char *fmt, ...);
int     vfprintf_s(FILE *f, const char *fmt, va_list ap);
int     printf_s(const char *fmt, ...);
void  _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext);
void  _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext);
char *_fullpath(char *abs, const char *rel, size_t maxlen);
int   _access(const char *path, int mode);
int   _mkdir(const char *path);
int   _rmdir(const char *path);
int   _unlink(const char *path);
char *_getcwd(char *buf, int size);
int   _chdir(const char *path);
#define _fileno fileno
#define _S_IFMT   S_IFMT
#define _S_IFDIR  S_IFDIR
#define _S_IFREG  S_IFREG
#define _S_IREAD  S_IRUSR
#define _S_IWRITE S_IWUSR
#define _S_IEXEC  S_IXUSR
#define _stat     stat      /* struct _stat and _stat() */
#define _fstat    fstat
#define _O_RDONLY O_RDONLY
#define _O_BINARY 0
#define O_BINARY  0
#define _stricoll _stricmp

/* _findfirst family (dirent + case-insensitive fnmatch; "*.*" matches everything) */
#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_SUBDIR 0x10
#define _A_ARCH   0x20
struct _finddata_t {
    unsigned attrib;
    time_t   time_create;
    time_t   time_access;
    time_t   time_write;
    uint32_t size;          /* _fsize_t is 32-bit in MSVC */
    char     name[260];
};
intptr_t _findfirst(const char *filespec, struct _finddata_t *info);
int      _findnext(intptr_t handle, struct _finddata_t *info);
int      _findclose(intptr_t handle);

/* Win32 file attribute subset */
#define FILE_ATTRIBUTE_READONLY  0x01
#define FILE_ATTRIBUTE_HIDDEN    0x02
#define FILE_ATTRIBUTE_SYSTEM    0x04
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_ARCHIVE   0x20
#define FILE_ATTRIBUTE_NORMAL    0x80
#define INVALID_FILE_ATTRIBUTES  ((DWORD)-1)
DWORD GetFileAttributesA(const char *path);
BOOL  SetFileAttributesA(const char *path, DWORD attrs);
DWORD GetFullPathNameA(const char *path, DWORD size, char *buf, char **filepart);
BOOL  DeleteFileA(const char *path);
BOOL  CreateDirectoryA(const char *path, void *secattr);
#ifndef UNICODE
#define GetFileAttributes GetFileAttributesA
#define SetFileAttributes SetFileAttributesA
#define GetFullPathName   GetFullPathNameA
#define DeleteFile        DeleteFileA
#define CreateDirectory   CreateDirectoryA
#endif

/* ========================================================================================== */
/* time                                                                                       */
/* ========================================================================================== */
/* GetTickCount/timeGetTime: milliseconds since boot including sleep (mach_continuous_time),
 * like Windows; QueryPerformanceCounter: mach_absolute_time. */
DWORD     GetTickCount(void);
ULONGLONG GetTickCount64(void);
DWORD     timeGetTime(void);
BOOL      QueryPerformanceCounter(LARGE_INTEGER *count);
BOOL      QueryPerformanceFrequency(LARGE_INTEGER *freq);
void      Sleep(DWORD ms);
void      GetLocalTime(SYSTEMTIME *st);
void      GetSystemTime(SYSTEMTIME *st);
#define   timeBeginPeriod(x) (0)
#define   timeEndPeriod(x)   (0)

/* ========================================================================================== */
/* threads                                                                                    */
/* ========================================================================================== */
typedef struct _CRITICAL_SECTION {
    pthread_mutex_t mutex;   /* recursive, like Win32 */
    int             initialized;
} CRITICAL_SECTION, *LPCRITICAL_SECTION, *PCRITICAL_SECTION;
void InitializeCriticalSection(CRITICAL_SECTION *cs);
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *cs, DWORD spin);
void EnterCriticalSection(CRITICAL_SECTION *cs);
BOOL TryEnterCriticalSection(CRITICAL_SECTION *cs);
void LeaveCriticalSection(CRITICAL_SECTION *cs);
void DeleteCriticalSection(CRITICAL_SECTION *cs);
DWORD GetCurrentThreadId(void);
DWORD GetCurrentProcessId(void);

/* Interlocked*: full barriers, like MSVC. */
static inline LONG InterlockedIncrement(volatile LONG *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedDecrement(volatile LONG *p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedExchange(volatile LONG *p, LONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedExchangeAdd(volatile LONG *p, LONG v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
static inline LONG InterlockedCompareExchange(volatile LONG *p, LONG xchg, LONG cmp)
{
    __atomic_compare_exchange_n(p, &cmp, xchg, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return cmp; /* initial value */
}
static inline LONGLONG InterlockedIncrement64(volatile LONGLONG *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONGLONG InterlockedDecrement64(volatile LONGLONG *p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONGLONG InterlockedExchange64(volatile LONGLONG *p, LONGLONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static inline LONGLONG InterlockedExchangeAdd64(volatile LONGLONG *p, LONGLONG v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
static inline LONGLONG InterlockedCompareExchange64(volatile LONGLONG *p, LONGLONG xchg, LONGLONG cmp)
{
    __atomic_compare_exchange_n(p, &cmp, xchg, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return cmp;
}
static inline void *InterlockedExchangePointer(void *volatile *p, void *v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static inline void *InterlockedCompareExchangePointer(void *volatile *p, void *xchg, void *cmp)
{
    __atomic_compare_exchange_n(p, &cmp, xchg, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return cmp;
}
#define MemoryBarrier() __atomic_thread_fence(__ATOMIC_SEQ_CST)
/* MSVC compiler barriers (functions: callers may declare them themselves) */
void _ReadBarrier(void);
void _WriteBarrier(void);

/* ========================================================================================== */
/* debug / errors                                                                             */
/* ========================================================================================== */
void  OutputDebugStringA(const char *s);   /* -> stderr */
void  OutputDebugStringW(const wchar_t *s);
#ifdef UNICODE
#define OutputDebugString OutputDebugStringW
#else
#define OutputDebugString OutputDebugStringA
#endif
DWORD GetLastError(void);                  /* per-thread, set by the compat functions */
void  SetLastError(DWORD err);
#define ERROR_SUCCESS         0
#define ERROR_FILE_NOT_FOUND  2
#define ERROR_PATH_NOT_FOUND  3
#define ERROR_ACCESS_DENIED   5
#define ERROR_INVALID_HANDLE  6
#define ERROR_NO_MORE_FILES   18
#define ERROR_ALREADY_EXISTS  183
#ifndef ERROR_INVALID_PARAMETER
#define ERROR_INVALID_PARAMETER   87
#endif
#ifndef ERROR_INSUFFICIENT_BUFFER
#define ERROR_INSUFFICIENT_BUFFER 122
#endif

/* Port internals: per-thread CRT state without __thread (B28). Thread-local variables give an
 * image TLV descriptors and dyld never unloads such an image, so the game modules could not be
 * dlclose()d. Each image (ltcompat is linked statically into every module) owns pthread keys
 * for these slots, created lazily and deleted when the image is unloaded. A slot holds a
 * pointer-sized value; 0 means "never set on this thread". */
enum { LTC_TLS_LASTERROR, LTC_TLS_RAND, LTC_TLS_KTHREAD, LTC_TLS_FPCW, LTC_TLS_COUNT };
__attribute__((visibility("hidden"))) uintptr_t ltc_tls_get(int slot);
__attribute__((visibility("hidden"))) void      ltc_tls_set(int slot, uintptr_t value);

#define MB_OK              0x00
#define MB_OKCANCEL        0x01
#define MB_YESNO           0x04
#define MB_ICONERROR       0x10
#define MB_ICONSTOP        0x10
#define MB_ICONQUESTION    0x20
#define MB_ICONWARNING     0x30
#define MB_ICONEXCLAMATION 0x30
#define MB_ICONINFORMATION 0x40
#define MB_TOPMOST         0x40000
#define IDOK     1
#define IDCANCEL 2
#define IDYES    6
#define IDNO     7
int MessageBoxA(HWND wnd, const char *text, const char *caption, UINT type); /* stderr, returns IDOK/IDYES */
int MessageBoxW(HWND wnd, const wchar_t *text, const wchar_t *caption, UINT type);
#ifdef UNICODE
#define MessageBox MessageBoxW
#else
#define MessageBox MessageBoxA
#endif
#define __debugbreak() __builtin_debugtrap()
/* x86 intrinsics that have a direct arm64 meaning */
#if defined(__aarch64__) || defined(__arm64__)
static inline void _mm_pause(void) { __asm__ __volatile__("yield"); }
#endif
#define YieldProcessor() _mm_pause()
#define DebugBreak()   __builtin_debugtrap()

/* ========================================================================================== */
/* memory                                                                                     */
/* ========================================================================================== */
#define ZeroMemory(p, n)       memset((p), 0, (n))
static inline void *ltc_secure_zero(void *p, size_t n)
{
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--) *v++ = 0;
    return p;
}
#define SecureZeroMemory(p, n) ltc_secure_zero((p), (n))
#define FillMemory(p, n, v)    memset((p), (v), (n))
#define CopyMemory(d, s, n)    memcpy((d), (s), (n))
#define MoveMemory(d, s, n)    memmove((d), (s), (n))
#define _alloca alloca
errno_t memcpy_s(void *dst, size_t dstsize, const void *src, size_t n);
errno_t memmove_s(void *dst, size_t dstsize, const void *src, size_t n);
void  *_aligned_malloc(size_t size, size_t align);
void   _aligned_free(void *p);
size_t _msize(void *p);
#define _isnan(x)  isnan(x)
#define _finite(x) isfinite(x)

#ifdef __cplusplus
} /* extern "C" */

/* ---- C++ template overloads that MSVC provides ------------------------------------------- */
template <size_t N> inline errno_t strcpy_s(char (&d)[N], const char *s) { return strcpy_s(d, N, s); }
template <size_t N> inline errno_t strncpy_s(char (&d)[N], const char *s, size_t c) { return strncpy_s(d, N, s, c); }
template <size_t N> inline errno_t strcat_s(char (&d)[N], const char *s) { return strcat_s(d, N, s); }
template <size_t N> inline errno_t strncat_s(char (&d)[N], const char *s, size_t c) { return strncat_s(d, N, s, c); }
template <size_t N> inline errno_t _strlwr_s(char (&s)[N]) { return _strlwr_s(s, N); }
template <size_t N> inline errno_t _strupr_s(char (&s)[N]) { return _strupr_s(s, N); }
template <size_t N> inline errno_t _itoa_s(int v, char (&b)[N], int r) { return _itoa_s(v, b, N, r); }
template <size_t N> inline int vsprintf_s(char (&b)[N], const char *f, va_list ap) { return vsprintf_s(b, N, f, ap); }
template <size_t N> inline int sprintf_s(char (&b)[N], const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int n = vsprintf_s(b, N, f, ap);
    va_end(ap);
    return n;
}
template <size_t N> inline int _vsnprintf_s(char (&b)[N], size_t c, const char *f, va_list ap) { return _vsnprintf_s(b, N, c, f, ap); }
template <size_t N> inline int _snprintf_s(char (&b)[N], size_t c, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int n = _vsnprintf_s(b, N, c, f, ap);
    va_end(ap);
    return n;
}

/* min/max: windows.h macros would break <algorithm>; code that relies on the unqualified
 * macros can opt in with `-include ltcompat_minmax.h` (see compat/include/). */
/* MSVC `long` is 32-bit; LithTech code passes `long` counters to Interlocked*. On LP64 the
 * `long` versions operate on the full 64-bit variable (same results for 32-bit ranges). */
inline long InterlockedIncrement(volatile long *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline long InterlockedDecrement(volatile long *p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline long InterlockedExchange(volatile long *p, long v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
inline long InterlockedExchangeAdd(volatile long *p, long v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
inline long InterlockedCompareExchange(volatile long *p, long xchg, long cmp)
{
    __atomic_compare_exchange_n(p, &cmp, xchg, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return cmp;
}
inline unsigned InterlockedIncrement(volatile unsigned *p) { return __atomic_add_fetch(p, 1u, __ATOMIC_SEQ_CST); }
inline unsigned InterlockedDecrement(volatile unsigned *p) { return __atomic_sub_fetch(p, 1u, __ATOMIC_SEQ_CST); }

namespace ltcompat {
template <class A, class B> inline auto min(const A &a, const B &b) -> decltype(a < b ? a : b) { return b < a ? b : a; }
template <class A, class B> inline auto max(const A &a, const B &b) -> decltype(a < b ? b : a) { return a < b ? b : a; }
}

/* std::random_shuffle with MSVC 2008 (VC9 <algorithm>, toolset v90) semantics.
 * native port: libc++'s 2-argument form draws from its own generator inside libc++.dylib
 * (__rs_default), which srand() never seeds, so QuarantineMissionMgr's infected-host pick and
 * CooperativeMissionMgr's AI spawn points came out identical on every launch; its 3-argument form
 * walks the range differently, so the same random stream gives another permutation.
 * VC9: for (index = 2; ++next != last; ++index) iter_swap(next, first + rnd % index), with rnd
 * built from 15-bit ::rand() chunks (32-bit unsigned long arithmetic) or func(index) % index.
 * ::rand() is the module's MSVC generator (crt_compat.cpp). <algorithm> is included first so that
 * libc++'s own declarations keep their name; std::random_shuffle in game code then expands to
 * std::ltc_msvc_random_shuffle (same scheme as msvc_stdio.h). */
#include <algorithm>
#include <iterator>
template <class RanIt> inline void ltc_msvc_random_shuffle(RanIt first, RanIt last)
{
    typedef typename std::iterator_traits<RanIt>::difference_type Diff;
    if (first == last) return;
    const unsigned int kBits = 15, kMax = (1u << kBits) - 1; /* _RANDOM_BITS, _RANDOM_MAX */
    RanIt next = first;
    for (unsigned int index = 2; ++next != last; ++index) {
        unsigned int rm = kMax, rn = (unsigned int)::rand() & kMax;
        for (; rm < index && rm != ~0u; rm = rm << kBits | kMax)
            rn = rn << kBits | ((unsigned int)::rand() & kMax);
        std::iter_swap(next, first + Diff(rn % index));
    }
}
template <class RanIt, class Fn> inline void ltc_msvc_random_shuffle(RanIt first, RanIt last, Fn &&func)
{
    typedef typename std::iterator_traits<RanIt>::difference_type Diff;
    if (first == last) return;
    RanIt next = first;
    for (Diff index = 2; ++next != last; ++index)
        std::iter_swap(next, first + Diff(func(index) % index));
}
namespace std { using ::ltc_msvc_random_shuffle; }
#define random_shuffle ltc_msvc_random_shuffle
#endif /* __cplusplus */

/* <crtdbg.h> debug asserts: active only in _DEBUG builds, like the MSVC CRT */
#ifndef _ASSERT
#ifdef _DEBUG
#include <assert.h>
#define _ASSERT(e)  assert(e)
#define _ASSERTE(e) assert(e)
#else
#define _ASSERT(e)  ((void)0)
#define _ASSERTE(e) ((void)0)
#endif
#endif

#endif /* LTCOMPAT_CRT_COMPAT_H */
