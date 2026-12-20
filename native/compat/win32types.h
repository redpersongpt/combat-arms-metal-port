/*
 * win32types.h - Win32 base types/macros for compiling LithTech/Combat Arms on macOS.
 *
 * Rules
 *   - LP64-safe: DWORD/ULONG/LONG are 32-bit (uint32_t/int32_t), exactly like Win64 (LLP64).
 *     Pointer-sized integers are INT_PTR/UINT_PTR/LONG_PTR/DWORD_PTR (= intptr_t/uintptr_t).
 *   - wchar_t is 16-bit (the whole port builds with -fshort-wchar); WCHAR == wchar_t.
 *   - Many LithTech headers guard their own typedefs with `#ifndef DWORD` etc. (lithtypes.h,
 *     dprintf.cpp). Windows defines these as typedefs, so the guards never fire there and the
 *     duplicate typedef is identical. Here a duplicate `typedef unsigned long DWORD` would be a
 *     *different* (64-bit) type, so every guarded name is also defined as a self-referential
 *     macro (`#define DWORD DWORD`) which makes those `#ifndef` blocks skip.
 *   - Works from C and C++.
 *
 * Extend this file when new code needs more types; keep OS *functions* in crt_compat.h.
 */
#ifndef LTCOMPAT_WIN32TYPES_H
#define LTCOMPAT_WIN32TYPES_H

#include <stddef.h>
#include <stdint.h>
#include <limits.h>

/* ---- marker so ported code can test `#ifdef LTCOMPAT` ------------------------------------ */
#ifndef LTCOMPAT
#define LTCOMPAT 1
#endif

/* ---- calling conventions / storage keywords ---------------------------------------------- */
/* (clang with -fms-extensions accepts __int64, __forceinline, __declspec(align/noinline/...);
 *  the rest are mapped to nothing here.) */
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __cdecl
#define __cdecl
#endif
#ifndef __fastcall
#define __fastcall
#endif
#ifndef __thiscall
#define __thiscall
#endif
#define _stdcall
#define _cdecl
#define _fastcall
#define WINAPI
#define WINAPIV
#define APIENTRY
#define CALLBACK
#define PASCAL
#define STDMETHODCALLTYPE
#define FAR
#define NEAR
#define CONST const
/* far/near/IN/OUT/OPTIONAL are only defined by compat/include/windows.h: this header is
 * force-included before system headers, where such names can be ordinary identifiers. */
#ifndef _inline
#define _inline inline
#endif
#ifndef __forceinline
#define __forceinline inline __attribute__((always_inline))
#endif
#ifndef __w64
#define __w64
#endif
/* -fms-extensions makes __int8..__int64 keywords; without it, provide macros */
#if defined(__is_identifier)
#  if __is_identifier(__int64)
#    define __int8  char
#    define __int16 short
#    define __int32 int
#    define __int64 long long
#  endif
#endif
#define DECLSPEC_NOVTABLE
#define DECLSPEC_SELECTANY __attribute__((weak))
#define DECLSPEC_ALIGN(x) __attribute__((aligned(x)))

/* ---- integer types ---------------------------------------------------------------------- */
typedef unsigned char       BYTE;      /* guarded by name in lithtypes.h */
typedef unsigned short      WORD;
typedef uint32_t            DWORD;
typedef int                 BOOL;
typedef unsigned char       BOOLEAN;
typedef unsigned char       UCHAR;
typedef unsigned short      USHORT;
typedef unsigned int        UINT;
typedef int32_t             LONG;
typedef uint32_t            ULONG;
typedef int                 INT;
typedef short               SHORT;
typedef char                CHAR;
typedef wchar_t             WCHAR;     /* 16-bit with -fshort-wchar */
typedef float               FLOAT;
typedef double              DOUBLE;
typedef signed char         INT8;
typedef unsigned char       UINT8;
typedef short               INT16;
typedef unsigned short      UINT16;
typedef int32_t             INT32;
typedef uint32_t            UINT32;
typedef int64_t             INT64;
typedef uint64_t            UINT64;
typedef int64_t             LONGLONG;
typedef uint64_t            ULONGLONG;
typedef uint64_t            DWORD64;
typedef uint64_t            QWORD;
typedef uint32_t            DWORD32;
typedef intptr_t            INT_PTR;
typedef uintptr_t           UINT_PTR;
typedef intptr_t            LONG_PTR;
typedef uintptr_t           ULONG_PTR;
typedef uintptr_t           DWORD_PTR;
typedef size_t              SIZE_T;
typedef intptr_t            SSIZE_T;
typedef UINT_PTR            WPARAM;
typedef LONG_PTR            LPARAM;
typedef LONG_PTR            LRESULT;
typedef int32_t             HRESULT;
typedef WORD                ATOM;
typedef DWORD               COLORREF;
typedef DWORD               LCID;
typedef WORD                LANGID;

#define BYTE   BYTE
#define WORD   WORD
#define DWORD  DWORD
#define BOOL   BOOL
#define UINT8  UINT8
#define UINT16 UINT16
#define UINT32 UINT32
#define INT8   INT8
#define INT16  INT16
#define INT32  INT32
#define BOOLEAN BOOLEAN

/* ---- pointer types ---------------------------------------------------------------------- */
typedef void               *PVOID, *LPVOID;
typedef const void         *LPCVOID;
typedef BYTE               *PBYTE, *LPBYTE;
typedef WORD               *PWORD, *LPWORD;
typedef DWORD              *PDWORD, *LPDWORD;
typedef BOOL               *PBOOL, *LPBOOL;
typedef LONG               *PLONG, *LPLONG;
typedef ULONG              *PULONG;
typedef UINT               *PUINT, *LPUINT;
typedef INT                *PINT, *LPINT;
typedef char               *PSTR, *LPSTR, *PCHAR;
typedef const char         *PCSTR, *LPCSTR;
typedef WCHAR              *PWSTR, *LPWSTR, *PWCHAR;
typedef const WCHAR        *PCWSTR, *LPCWSTR;

/* TCHAR: the client projects are built MultiByte (TCHAR == char). Define _UNICODE to switch. */
#if defined(_UNICODE) || defined(UNICODE)
typedef WCHAR TCHAR, *LPTSTR, *PTSTR;
typedef const WCHAR *LPCTSTR, *PCTSTR;
#else
typedef char TCHAR, *LPTSTR, *PTSTR;
typedef const char *LPCTSTR, *PCTSTR;
#endif
#ifndef _TCHAR_DEFINED
#define _TCHAR_DEFINED
#endif

/* ---- handles (opaque pointers; never truncate them to 32 bits) --------------------------- */
#define LTCOMPAT_DECLARE_HANDLE(name) struct name##__ { int unused; }; typedef struct name##__ *name
typedef void *HANDLE;
typedef HANDLE *PHANDLE, *LPHANDLE;
LTCOMPAT_DECLARE_HANDLE(HWND);
LTCOMPAT_DECLARE_HANDLE(HINSTANCE);
LTCOMPAT_DECLARE_HANDLE(HDC);
LTCOMPAT_DECLARE_HANDLE(HGLRC);
LTCOMPAT_DECLARE_HANDLE(HMENU);
LTCOMPAT_DECLARE_HANDLE(HICON);
LTCOMPAT_DECLARE_HANDLE(HBITMAP);
LTCOMPAT_DECLARE_HANDLE(HFONT);
LTCOMPAT_DECLARE_HANDLE(HBRUSH);
LTCOMPAT_DECLARE_HANDLE(HPEN);
LTCOMPAT_DECLARE_HANDLE(HRGN);
LTCOMPAT_DECLARE_HANDLE(HKEY);
LTCOMPAT_DECLARE_HANDLE(HMONITOR);
LTCOMPAT_DECLARE_HANDLE(HIMC);
typedef HICON HCURSOR;
typedef HANDLE HGLOBAL, HLOCAL, HGDIOBJ;
typedef HINSTANCE HMODULE;
typedef HKEY *PHKEY;
typedef int (*FARPROC)(void);
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)

/* ---- constants / helpers ---------------------------------------------------------------- */
#ifndef TRUE
#define TRUE  1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef NULL
#  ifdef __cplusplus
#    define NULL 0
#  else
#    define NULL ((void*)0)
#  endif
#endif
#ifndef MAX_PATH
#define MAX_PATH 260
#endif
#define _MAX_PATH  260
#define _MAX_DRIVE 3
#define _MAX_DIR   256
#define _MAX_FNAME 256
#define _MAX_EXT   256

#define S_OK           ((HRESULT)0)
#define S_FALSE        ((HRESULT)1)
#define E_FAIL         ((HRESULT)0x80004005)
#define E_NOTIMPL      ((HRESULT)0x80004001)
#define E_OUTOFMEMORY  ((HRESULT)0x8007000E)
#define E_INVALIDARG   ((HRESULT)0x80070057)
#define E_POINTER      ((HRESULT)0x80004003)
#define SUCCEEDED(hr)  (((HRESULT)(hr)) >= 0)
#define FAILED(hr)     (((HRESULT)(hr)) < 0)

#define MAKEWORD(a, b)   ((WORD)(((BYTE)((DWORD_PTR)(a) & 0xff)) | ((WORD)((BYTE)((DWORD_PTR)(b) & 0xff))) << 8))
#define MAKELONG(a, b)   ((LONG)(((WORD)((DWORD_PTR)(a) & 0xffff)) | ((DWORD)((WORD)((DWORD_PTR)(b) & 0xffff))) << 16))
#define LOWORD(l)        ((WORD)((DWORD_PTR)(l) & 0xffff))
#define HIWORD(l)        ((WORD)(((DWORD_PTR)(l) >> 16) & 0xffff))
#define LOBYTE(w)        ((BYTE)((DWORD_PTR)(w) & 0xff))
#define HIBYTE(w)        ((BYTE)(((DWORD_PTR)(w) >> 8) & 0xff))
#define MAKEWPARAM(l, h) ((WPARAM)(DWORD)MAKELONG(l, h))
#define MAKELPARAM(l, h) ((LPARAM)(DWORD)MAKELONG(l, h))
#define MAKELRESULT(l, h) ((LRESULT)(DWORD)MAKELONG(l, h))
#define RGB(r, g, b)     ((COLORREF)(((BYTE)(r) | ((WORD)((BYTE)(g)) << 8)) | (((DWORD)(BYTE)(b)) << 16)))
#define GetRValue(rgb)   (LOBYTE(rgb))
#define GetGValue(rgb)   (LOBYTE(((WORD)(rgb)) >> 8))
#define GetBValue(rgb)   (LOBYTE((rgb) >> 16))

#define UNREFERENCED_PARAMETER(P) ((void)(P))

#ifndef _countof
#  ifdef __cplusplus
     template <typename T, size_t N> char (*ltcompat_countof_helper(T (&)[N]))[N];
#    define _countof(a) (sizeof(*ltcompat_countof_helper(a)))
#  else
#    define _countof(a) (sizeof(a) / sizeof((a)[0]))
#  endif
#endif
#ifndef ARRAYSIZE
#define ARRAYSIZE(a) _countof(a)
#endif

/* MSVC's min/max macros (windows.h without NOMINMAX). Only in C, or in C++ when the code asks
 * for them; in C++ the macros would break <algorithm>, so ltcompat::min/max templates are
 * provided by crt_compat.h instead. */
#if !defined(__cplusplus) && !defined(NOMINMAX)
#  ifndef min
#    define min(a, b) (((a) < (b)) ? (a) : (b))
#  endif
#  ifndef max
#    define max(a, b) (((a) > (b)) ? (a) : (b))
#  endif
#endif
#define __min(a, b) (((a) < (b)) ? (a) : (b))
#define __max(a, b) (((a) > (b)) ? (a) : (b))

/* ---- structs ---------------------------------------------------------------------------- */
typedef struct tagRECT  { LONG left, top, right, bottom; } RECT, *PRECT, *LPRECT;
typedef const RECT *LPCRECT;
typedef struct tagPOINT { LONG x, y; } POINT, *PPOINT, *LPPOINT;
typedef struct tagSIZE  { LONG cx, cy; } SIZE, *PSIZE, *LPSIZE;
typedef struct tagPOINTS { SHORT x, y; } POINTS;

typedef struct _GUID {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} GUID, IID, CLSID;
typedef const GUID *REFGUID_PTR;
#ifdef __cplusplus
typedef const GUID &REFGUID;
typedef const IID  &REFIID;
typedef const CLSID &REFCLSID;
inline bool operator==(const GUID &a, const GUID &b)
{
    return a.Data1 == b.Data1 && a.Data2 == b.Data2 && a.Data3 == b.Data3 &&
           __builtin_memcmp(a.Data4, b.Data4, 8) == 0;
}
inline bool operator!=(const GUID &a, const GUID &b) { return !(a == b); }
#else
typedef const GUID *REFGUID;
typedef const IID  *REFIID;
#endif

typedef union _LARGE_INTEGER {
    struct { DWORD LowPart; LONG HighPart; };
    struct { DWORD LowPart; LONG HighPart; } u;
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;

typedef union _ULARGE_INTEGER {
    struct { DWORD LowPart; DWORD HighPart; };
    struct { DWORD LowPart; DWORD HighPart; } u;
    ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;

typedef struct _FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; } FILETIME, *PFILETIME, *LPFILETIME;

typedef struct _SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;

#endif /* LTCOMPAT_WIN32TYPES_H */
