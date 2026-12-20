/* compat shim for <strsafe.h>: the StringCch* subset (narrow + wide), MSVC semantics
 * (always NUL terminated; STRSAFE_E_INSUFFICIENT_BUFFER on truncation). */
#pragma once
#include "../ltcompat.h"
#include <stdarg.h>

#define STRSAFE_E_INSUFFICIENT_BUFFER ((HRESULT)0x8007007A)
#define STRSAFE_E_INVALID_PARAMETER   ((HRESULT)0x80070057)

static inline HRESULT StringCchCopyA(char *d, size_t n, const char *s)
{
    if (!d || n == 0) return STRSAFE_E_INVALID_PARAMETER;
    size_t i = 0;
    for (; i + 1 < n && s[i]; ++i) d[i] = s[i];
    d[i] = 0;
    return s[i] ? STRSAFE_E_INSUFFICIENT_BUFFER : S_OK;
}
static inline HRESULT StringCchCopyW(wchar_t *d, size_t n, const wchar_t *s)
{
    if (!d || n == 0) return STRSAFE_E_INVALID_PARAMETER;
    size_t i = 0;
    for (; i + 1 < n && s[i]; ++i) d[i] = s[i];
    d[i] = 0;
    return s[i] ? STRSAFE_E_INSUFFICIENT_BUFFER : S_OK;
}
static inline HRESULT StringCchCatA(char *d, size_t n, const char *s)
{
    if (!d || n == 0) return STRSAFE_E_INVALID_PARAMETER;
    size_t l = strnlen(d, n);
    if (l >= n) return STRSAFE_E_INVALID_PARAMETER;
    return StringCchCopyA(d + l, n - l, s);
}
static inline HRESULT StringCchCatW(wchar_t *d, size_t n, const wchar_t *s)
{
    if (!d || n == 0) return STRSAFE_E_INVALID_PARAMETER;
    size_t l = 0;
    while (l < n && d[l]) ++l;
    if (l >= n) return STRSAFE_E_INVALID_PARAMETER;
    return StringCchCopyW(d + l, n - l, s);
}
static inline HRESULT StringCchVPrintfA(char *d, size_t n, const char *fmt, va_list ap)
{
    if (!d || n == 0) return STRSAFE_E_INVALID_PARAMETER;
    int r = _vsnprintf(d, n, fmt, ap);
    if (r < 0 || (size_t)r >= n) { d[n - 1] = 0; return STRSAFE_E_INSUFFICIENT_BUFFER; }
    return S_OK;
}
static inline HRESULT StringCchPrintfA(char *d, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    HRESULT h = StringCchVPrintfA(d, n, fmt, ap);
    va_end(ap);
    return h;
}
static inline HRESULT StringCchVPrintfW(wchar_t *d, size_t n, const wchar_t *fmt, va_list ap)
{
    if (!d || n == 0) return STRSAFE_E_INVALID_PARAMETER;
    int r = _vsnwprintf(d, n, fmt, ap);
    if (r < 0 || (size_t)r >= n) { d[n - 1] = 0; return STRSAFE_E_INSUFFICIENT_BUFFER; }
    return S_OK;
}
static inline HRESULT StringCchPrintfW(wchar_t *d, size_t n, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    HRESULT h = StringCchVPrintfW(d, n, fmt, ap);
    va_end(ap);
    return h;
}
static inline HRESULT StringCchLengthA(const char *s, size_t max, size_t *len)
{
    if (!s) return STRSAFE_E_INVALID_PARAMETER;
    size_t l = strnlen(s, max);
    if (len) *len = l;
    return l < max ? S_OK : STRSAFE_E_INVALID_PARAMETER;
}
static inline HRESULT StringCchLengthW(const wchar_t *s, size_t max, size_t *len)
{
    if (!s) return STRSAFE_E_INVALID_PARAMETER;
    size_t l = 0;
    while (l < max && s[l]) ++l;
    if (len) *len = l;
    return l < max ? S_OK : STRSAFE_E_INVALID_PARAMETER;
}

/* StringCb*: byte counts. The *Ex variants: STRSAFE_IGNORE_NULLS treats a NULL source as "";
 * end pointer / remaining count are reported; other flags are accepted and ignored. */
#define STRSAFEAPI static inline HRESULT
#define STRSAFE_IGNORE_NULLS         0x00000100
#define STRSAFE_FILL_BEHIND_NULL     0x00000200
#define STRSAFE_FILL_ON_FAILURE      0x00000400
#define STRSAFE_NULL_ON_FAILURE      0x00000800
#define STRSAFE_NO_TRUNCATION        0x00001000
static inline HRESULT StringCbCopyA(char *d, size_t cb, const char *s) { return StringCchCopyA(d, cb, s ? s : ""); }
static inline HRESULT StringCbCopyW(wchar_t *d, size_t cb, const wchar_t *s) { return StringCchCopyW(d, cb / sizeof(wchar_t), s ? s : L""); }
static inline HRESULT StringCbCatA(char *d, size_t cb, const char *s) { return StringCchCatA(d, cb, s ? s : ""); }
static inline HRESULT StringCbCatW(wchar_t *d, size_t cb, const wchar_t *s) { return StringCchCatW(d, cb / sizeof(wchar_t), s ? s : L""); }
static inline HRESULT StringCbCopyExA(char *d, size_t cb, const char *s, char **end, size_t *rem, DWORD flags)
{
    (void)flags;
    HRESULT r = StringCchCopyA(d, cb, s ? s : "");
    size_t l = d ? strlen(d) : 0;
    if (end) *end = d ? d + l : d;
    if (rem) *rem = cb > l ? cb - l : 0;
    return r;
}
static inline HRESULT StringCbCopyExW(wchar_t *d, size_t cb, const wchar_t *s, wchar_t **end, size_t *rem, DWORD flags)
{
    (void)flags;
    size_t n = cb / sizeof(wchar_t);
    HRESULT r = StringCchCopyW(d, n, s ? s : L"");
    size_t l = 0;
    while (d && d[l]) ++l;
    if (end) *end = d ? d + l : d;
    if (rem) *rem = (n > l ? n - l : 0) * sizeof(wchar_t);
    return r;
}
static inline HRESULT StringCchCopyNA(char *d, size_t n, const char *s, size_t cch)
{
    if (!d || n == 0) return STRSAFE_E_INVALID_PARAMETER;
    size_t i = 0;
    for (; i + 1 < n && i < cch && s && s[i]; ++i) d[i] = s[i];
    d[i] = 0;
    return (s && i < cch && s[i]) ? STRSAFE_E_INSUFFICIENT_BUFFER : S_OK;
}
static inline HRESULT StringCchCopyNW(wchar_t *d, size_t n, const wchar_t *s, size_t cch)
{
    if (!d || n == 0) return STRSAFE_E_INVALID_PARAMETER;
    size_t i = 0;
    for (; i + 1 < n && i < cch && s && s[i]; ++i) d[i] = s[i];
    d[i] = 0;
    return (s && i < cch && s[i]) ? STRSAFE_E_INSUFFICIENT_BUFFER : S_OK;
}
static inline HRESULT StringCchCopyExA(char *d, size_t n, const char *s, char **end, size_t *rem, DWORD flags)
{
    HRESULT r = StringCbCopyExA(d, n, s, end, rem, flags);
    return r;
}
static inline HRESULT StringCchCopyExW(wchar_t *d, size_t n, const wchar_t *s, wchar_t **end, size_t *rem, DWORD flags)
{
    HRESULT r = StringCbCopyExW(d, n * sizeof(wchar_t), s, end, rem, flags);
    if (rem) *rem /= sizeof(wchar_t);
    return r;
}
static inline HRESULT StringCbPrintfA(char *d, size_t cb, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    HRESULT r = StringCchVPrintfA(d, cb, fmt, ap);
    va_end(ap);
    return r;
}
static inline HRESULT StringCbPrintfW(wchar_t *d, size_t cb, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    HRESULT r = StringCchVPrintfW(d, cb / sizeof(wchar_t), fmt, ap);
    va_end(ap);
    return r;
}

#ifdef UNICODE
#define StringCbCopy   StringCbCopyW
#define StringCbCopyEx StringCbCopyExW
#define StringCchCopyEx StringCchCopyExW
#define StringCbCat    StringCbCatW
#define StringCbPrintf StringCbPrintfW
#define StringCchCopyN StringCchCopyNW
#define StringCchPrintf StringCchPrintfW
#define StringCchLength StringCchLengthW
#else
#define StringCbCopy   StringCbCopyA
#define StringCbCopyEx StringCbCopyExA
#define StringCchCopyEx StringCchCopyExA
#define StringCbCat    StringCbCatA
#define StringCbPrintf StringCbPrintfA
#define StringCchCopyN StringCchCopyNA
#endif
#ifdef UNICODE
#define StringCchCopy StringCchCopyW
#define StringCchCat  StringCchCatW
#else
#define StringCchCopy   StringCchCopyA
#define StringCchCat    StringCchCatA
#define StringCchPrintf StringCchPrintfA
#define StringCchLength StringCchLengthA
#endif
