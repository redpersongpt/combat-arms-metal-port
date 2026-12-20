/*
 * atlstr_shim.h - minimal ATL CStringT (CStringA / CStringW / CString) for the port.
 *
 * Why not LIBS/MFCStub's CString: it is char-only, has no GetString()/wide variant, and its
 * Format() relies on passing CString objects through `...` (MSVC bit-copies the single
 * pointer member; clang rejects non-trivial objects in varargs). This version:
 *   - stores a std::basic_string<C> (wide flavour uses the 16-bit wstring, see wstring16.cpp)
 *   - implements the ATL subset used by LIBS/ButeMgr plus the common rest of the API
 *   - Format()/AppendFormat() are variadic templates that turn CString arguments into
 *     `const C*` before forwarding to the MSVC-semantics formatter (compat/wcrt16).
 *   - narrow<->wide conversions use UTF-8 (ATL would use the ANSI code page).
 * GetBuffer(n)/ReleaseBuffer(len) behave like ATL: the buffer is writable, ReleaseBuffer(-1)
 * re-measures with strlen/wcslen.
 *
 * Not implemented (add when needed): LoadString (always fails), resource-ID Format overloads,
 * BSTR/AllocSysString, locale-aware Collate (falls back to Compare).
 */
#ifndef LTCOMPAT_ATLSTR_SHIM_H
#define LTCOMPAT_ATLSTR_SHIM_H

#include "ltcompat.h"

#include <algorithm>
#include <string>
#include <type_traits>
#include <utility>
#include <stdarg.h>

namespace ATL {

template <typename C> class CStringT;

namespace ltc_str {
/* character helpers per character type */
template <typename C> struct ch;
template <> struct ch<char> {
    static size_t len(const char *s) { return strlen(s); }
    static int cmp(const char *a, const char *b) { return strcmp(a, b); }
    static int icmp(const char *a, const char *b) { return _stricmp(a, b); }
    static char lower(char c) { return (char)tolower((unsigned char)c); }
    static char upper(char c) { return (char)toupper((unsigned char)c); }
    static bool space(char c) { return isspace((unsigned char)c) != 0; }
    static size_t vformat(char *out, size_t cap, const char *fmt, va_list ap) { return ltc_vformat_a(out, cap, fmt, ap); }
};
template <> struct ch<wchar_t> {
    static size_t len(const wchar_t *s) { return wcslen(s); }
    static int cmp(const wchar_t *a, const wchar_t *b) { return wcscmp(a, b); }
    static int icmp(const wchar_t *a, const wchar_t *b) { return _wcsicmp(a, b); }
    static wchar_t lower(wchar_t c) { return (wchar_t)towlower((wint_t)(unsigned short)c); }
    static wchar_t upper(wchar_t c) { return (wchar_t)towupper((wint_t)(unsigned short)c); }
    static bool space(wchar_t c) { return iswspace((wint_t)(unsigned short)c) != 0; }
    static size_t vformat(wchar_t *out, size_t cap, const wchar_t *fmt, va_list ap) { return ltc_vformat_w(out, cap, fmt, ap); }
};

inline std::string to_narrow(const wchar_t *s)
{
    std::string r;
    if (!s) return r;
    size_t n = ltc_utf16_to_utf8(NULL, 0, s, (size_t)-1);
    r.resize(n);
    ltc_utf16_to_utf8(&r[0], n + 1, s, (size_t)-1);
    return r;
}
inline std::wstring to_wide(const char *s)
{
    std::wstring r;
    if (!s) return r;
    size_t n = ltc_utf8_to_utf16(NULL, 0, s, (size_t)-1);
    r.resize(n);
    ltc_utf8_to_utf16(&r[0], n + 1, s, (size_t)-1);
    return r;
}

/* Format argument adapter: CString -> const C*, everything else unchanged. */
template <typename T> inline T &&fmt_arg(T &&v) { return std::forward<T>(v); }
template <typename C> inline const C *fmt_arg(const CStringT<C> &s) { return s.GetString(); }
template <typename C> inline const C *fmt_arg(CStringT<C> &s) { return s.GetString(); }
template <typename C> inline const C *fmt_arg(CStringT<C> &&s) { return s.GetString(); } /* temp lives until the call ends */
} // namespace ltc_str

template <typename C>
class CStringT {
public:
    typedef C XCHAR;
    typedef C *PXSTR;
    typedef const C *PCXSTR;
    typedef typename std::conditional<sizeof(C) == 1, wchar_t, char>::type YCHAR;
    typedef const YCHAR *PCYSTR;

    /* ---- construction ---- */
    CStringT() {}
    CStringT(const CStringT &o) : m_s(o.m_s) {}
    CStringT(CStringT &&o) noexcept : m_s(std::move(o.m_s)) {}
    CStringT(PCXSTR s) { if (s) m_s = s; }
    CStringT(PCXSTR s, int n) { if (s && n > 0) m_s.assign(s, (size_t)n); }
    CStringT(PCYSTR s) { assign_other(s); }
    CStringT(const unsigned char *s) : CStringT(reinterpret_cast<const char *>(s)) {}
    CStringT(C c, int n = 1) { if (n > 0) m_s.assign((size_t)n, c); }
    CStringT(const std::basic_string<C> &s) : m_s(s) {}
    template <typename D, typename = typename std::enable_if<!std::is_same<D, C>::value>::type>
    CStringT(const CStringT<D> &o) { assign_other(o.GetString()); }

    CStringT &operator=(const CStringT &o) { m_s = o.m_s; return *this; }
    CStringT &operator=(CStringT &&o) noexcept { m_s = std::move(o.m_s); return *this; }
    CStringT &operator=(PCXSTR s) { if (s) m_s = s; else m_s.clear(); return *this; }
    CStringT &operator=(PCYSTR s) { assign_other(s); return *this; }
    CStringT &operator=(const unsigned char *s) { return *this = reinterpret_cast<const char *>(s); }
    CStringT &operator=(C c) { m_s.assign(1, c); return *this; }
    template <typename D, typename = typename std::enable_if<!std::is_same<D, C>::value>::type>
    CStringT &operator=(const CStringT<D> &o) { assign_other(o.GetString()); return *this; }

    /* ---- access ---- */
    int GetLength() const { return (int)m_s.size(); }
    bool IsEmpty() const { return m_s.empty(); }
    void Empty() { m_s.clear(); }
    PCXSTR GetString() const { return m_s.c_str(); }
    operator PCXSTR() const { return m_s.c_str(); }
    C GetAt(int i) const { return m_s[(size_t)i]; }
    void SetAt(int i, C c) { m_s[(size_t)i] = c; }
    C operator[](int i) const { return m_s[(size_t)i]; }
    const std::basic_string<C> &str() const { return m_s; }

    /* ATL GetBuffer: writable buffer of at least n characters (+terminator). */
    PXSTR GetBuffer() { return &m_s[0]; }
    PXSTR GetBuffer(int n) { if (n > (int)m_s.size()) m_s.resize((size_t)n); return &m_s[0]; }
    PXSTR GetBufferSetLength(int n) { m_s.resize((size_t)(n < 0 ? 0 : n)); return &m_s[0]; }
    void ReleaseBuffer(int n = -1)
    {
        if (n < 0) n = (int)ltc_str::ch<C>::len(m_s.c_str());
        m_s.resize((size_t)n);
    }
    void ReleaseBufferSetLength(int n) { ReleaseBuffer(n); }
    void Preallocate(int n) { m_s.reserve((size_t)n); }
    void FreeExtra() { m_s.shrink_to_fit(); }
    void Truncate(int n) { if (n < (int)m_s.size()) m_s.resize((size_t)n); }

    /* ---- concatenation ---- */
    CStringT &operator+=(const CStringT &o) { m_s += o.m_s; return *this; }
    CStringT &operator+=(PCXSTR s) { if (s) m_s += s; return *this; }
    CStringT &operator+=(PCYSTR s) { return *this += CStringT(s); }
    CStringT &operator+=(C c) { m_s += c; return *this; }
    void Append(PCXSTR s) { if (s) m_s += s; }
    void Append(PCXSTR s, int n) { if (s && n > 0) m_s.append(s, (size_t)n); }
    void Append(const CStringT &o) { m_s += o.m_s; }
    void AppendChar(C c) { m_s += c; }

    /* ---- comparison ---- */
    int Compare(PCXSTR s) const { return ltc_str::ch<C>::cmp(GetString(), s ? s : empty_str()); }
    int CompareNoCase(PCXSTR s) const { return ltc_str::ch<C>::icmp(GetString(), s ? s : empty_str()); }
    int Collate(PCXSTR s) const { return Compare(s); }
    int CollateNoCase(PCXSTR s) const { return CompareNoCase(s); }

    /* ---- searching ---- */
    int Find(C c, int start = 0) const
    {
        size_t p = m_s.find(c, (size_t)(start < 0 ? 0 : start));
        return p == std::basic_string<C>::npos ? -1 : (int)p;
    }
    int Find(PCXSTR s, int start = 0) const
    {
        if (start > (int)m_s.size()) return -1;
        size_t p = m_s.find(s, (size_t)(start < 0 ? 0 : start));
        return p == std::basic_string<C>::npos ? -1 : (int)p;
    }
    int ReverseFind(C c) const
    {
        size_t p = m_s.rfind(c);
        return p == std::basic_string<C>::npos ? -1 : (int)p;
    }
    int FindOneOf(PCXSTR set) const
    {
        size_t p = m_s.find_first_of(set);
        return p == std::basic_string<C>::npos ? -1 : (int)p;
    }

    /* ---- extraction ---- */
    CStringT Mid(int first) const { return Mid(first, GetLength() - first); }
    CStringT Mid(int first, int count) const
    {
        if (first < 0) first = 0;
        if (count < 0) count = 0;
        if (first >= GetLength()) return CStringT();
        return CStringT(m_s.substr((size_t)first, (size_t)count));
    }
    CStringT Left(int n) const { return Mid(0, n); }
    CStringT Right(int n) const
    {
        if (n < 0) n = 0;
        if (n >= GetLength()) return *this;
        return CStringT(m_s.substr(m_s.size() - (size_t)n));
    }
    CStringT SpanIncluding(PCXSTR set) const
    {
        size_t p = m_s.find_first_not_of(set);
        return Left(p == std::basic_string<C>::npos ? GetLength() : (int)p);
    }
    CStringT SpanExcluding(PCXSTR set) const
    {
        size_t p = m_s.find_first_of(set);
        return Left(p == std::basic_string<C>::npos ? GetLength() : (int)p);
    }
    CStringT Tokenize(PCXSTR delims, int &start) const
    {
        if (start < 0 || start >= GetLength()) { start = -1; return CStringT(); }
        size_t b = m_s.find_first_not_of(delims, (size_t)start);
        if (b == std::basic_string<C>::npos) { start = -1; return CStringT(); }
        size_t e = m_s.find_first_of(delims, b);
        if (e == std::basic_string<C>::npos) e = m_s.size();
        start = (int)e + 1;
        return CStringT(m_s.substr(b, e - b));
    }

    /* ---- modification ---- */
    CStringT &MakeUpper() { for (auto &c : m_s) c = ltc_str::ch<C>::upper(c); return *this; }
    CStringT &MakeLower() { for (auto &c : m_s) c = ltc_str::ch<C>::lower(c); return *this; }
    CStringT &MakeReverse() { std::reverse(m_s.begin(), m_s.end()); return *this; }
    CStringT &TrimLeft()
    {
        size_t i = 0;
        while (i < m_s.size() && ltc_str::ch<C>::space(m_s[i])) ++i;
        m_s.erase(0, i);
        return *this;
    }
    CStringT &TrimRight()
    {
        size_t n = m_s.size();
        while (n > 0 && ltc_str::ch<C>::space(m_s[n - 1])) --n;
        m_s.resize(n);
        return *this;
    }
    CStringT &Trim() { TrimRight(); return TrimLeft(); }
    CStringT &TrimLeft(C c) { size_t i = 0; while (i < m_s.size() && m_s[i] == c) ++i; m_s.erase(0, i); return *this; }
    CStringT &TrimRight(C c) { size_t n = m_s.size(); while (n > 0 && m_s[n - 1] == c) --n; m_s.resize(n); return *this; }
    CStringT &Trim(C c) { TrimRight(c); return TrimLeft(c); }
    CStringT &TrimLeft(PCXSTR set) { size_t i = m_s.find_first_not_of(set); m_s.erase(0, i == std::basic_string<C>::npos ? m_s.size() : i); return *this; }
    CStringT &TrimRight(PCXSTR set) { size_t i = m_s.find_last_not_of(set); m_s.resize(i == std::basic_string<C>::npos ? 0 : i + 1); return *this; }
    CStringT &Trim(PCXSTR set) { TrimRight(set); return TrimLeft(set); }
    int Replace(C from, C to)
    {
        int n = 0;
        for (auto &c : m_s) if (c == from) { c = to; ++n; }
        return n;
    }
    int Replace(PCXSTR from, PCXSTR to)
    {
        size_t fl = from ? ltc_str::ch<C>::len(from) : 0;
        if (!fl) return 0;
        std::basic_string<C> t = to ? to : empty_str();
        int n = 0;
        for (size_t p = m_s.find(from); p != std::basic_string<C>::npos; p = m_s.find(from, p + t.size())) {
            m_s.replace(p, fl, t);
            ++n;
        }
        return n;
    }
    int Remove(C c)
    {
        size_t before = m_s.size();
        m_s.erase(std::remove(m_s.begin(), m_s.end(), c), m_s.end());
        return (int)(before - m_s.size());
    }
    int Insert(int i, C c) { if (i < 0) i = 0; if (i > GetLength()) i = GetLength(); m_s.insert((size_t)i, 1, c); return GetLength(); }
    int Insert(int i, PCXSTR s) { if (i < 0) i = 0; if (i > GetLength()) i = GetLength(); if (s) m_s.insert((size_t)i, s); return GetLength(); }
    int Delete(int i, int n = 1)
    {
        if (i < 0) i = 0;
        if (i < GetLength() && n > 0) m_s.erase((size_t)i, (size_t)n);
        return GetLength();
    }

    /* ---- formatting (MSVC semantics, see wcrt16.h) ---- */
    void FormatV(PCXSTR fmt, va_list ap)
    {
        va_list cp;
        va_copy(cp, ap);
        size_t n = ltc_str::ch<C>::vformat(NULL, 0, fmt, cp);
        va_end(cp);
        std::basic_string<C> r(n, C(0));
        ltc_str::ch<C>::vformat(&r[0], n, fmt, ap);
        m_s.swap(r);
    }
    void AppendFormatV(PCXSTR fmt, va_list ap)
    {
        CStringT t;
        t.FormatV(fmt, ap);
        m_s += t.m_s;
    }
    template <typename... A> void Format(PCXSTR fmt, A &&...args) { FormatC(fmt, ltc_str::fmt_arg(std::forward<A>(args))...); }
    template <typename... A> void AppendFormat(PCXSTR fmt, A &&...args) { AppendFormatC(fmt, ltc_str::fmt_arg(std::forward<A>(args))...); }

    bool LoadString(unsigned int) { return false; } /* no string tables on macOS */

private:
    std::basic_string<C> m_s;

    static PCXSTR empty_str() { static const C z[1] = { C(0) }; return z; }
    void FormatC(PCXSTR fmt, ...)
    {
        va_list ap;
        va_start(ap, fmt);
        FormatV(fmt, ap);
        va_end(ap);
    }
    void AppendFormatC(PCXSTR fmt, ...)
    {
        va_list ap;
        va_start(ap, fmt);
        AppendFormatV(fmt, ap);
        va_end(ap);
    }
    void assign_other(const char *s)
    {
        if constexpr (sizeof(C) == 1) { m_s = s ? s : ""; }
        else { m_s = ltc_str::to_wide(s); }
    }
    void assign_other(const wchar_t *s)
    {
        if constexpr (sizeof(C) == 2) { m_s = s ? s : L""; }
        else { m_s = ltc_str::to_narrow(s); }
    }
};

/* ---- free operators ---- */
template <typename C> inline CStringT<C> operator+(const CStringT<C> &a, const CStringT<C> &b) { CStringT<C> r(a); r += b; return r; }
template <typename C> inline CStringT<C> operator+(const CStringT<C> &a, const C *b) { CStringT<C> r(a); r += b; return r; }
template <typename C> inline CStringT<C> operator+(const C *a, const CStringT<C> &b) { CStringT<C> r(a); r += b; return r; }
template <typename C> inline CStringT<C> operator+(const CStringT<C> &a, C b) { CStringT<C> r(a); r += b; return r; }
template <typename C> inline CStringT<C> operator+(C a, const CStringT<C> &b) { CStringT<C> r(a); r += b; return r; }

template <typename C> inline bool operator==(const CStringT<C> &a, const CStringT<C> &b) { return a.str() == b.str(); }
template <typename C> inline bool operator==(const CStringT<C> &a, const C *b) { return a.Compare(b) == 0; }
template <typename C> inline bool operator==(const C *a, const CStringT<C> &b) { return b.Compare(a) == 0; }
template <typename C> inline bool operator!=(const CStringT<C> &a, const CStringT<C> &b) { return !(a == b); }
template <typename C> inline bool operator!=(const CStringT<C> &a, const C *b) { return !(a == b); }
template <typename C> inline bool operator!=(const C *a, const CStringT<C> &b) { return !(a == b); }
template <typename C> inline bool operator<(const CStringT<C> &a, const CStringT<C> &b) { return a.str() < b.str(); }
template <typename C> inline bool operator>(const CStringT<C> &a, const CStringT<C> &b) { return b.str() < a.str(); }
template <typename C> inline bool operator<=(const CStringT<C> &a, const CStringT<C> &b) { return !(b < a); }
template <typename C> inline bool operator>=(const CStringT<C> &a, const CStringT<C> &b) { return !(a < b); }

typedef CStringT<char>    CAtlStringA;
typedef CStringT<wchar_t> CAtlStringW;
#if defined(_UNICODE) || defined(UNICODE)
typedef CAtlStringW CAtlString;
#else
typedef CAtlStringA CAtlString;
#endif
typedef CAtlStringA CStringA;
typedef CAtlStringW CStringW;
typedef CAtlString  CString;

} // namespace ATL

#ifndef _ATL_NO_AUTOMATIC_NAMESPACE
using ATL::CStringA;
using ATL::CStringW;
using ATL::CString;
#endif

/* std::hash so CStrings can key unordered containers */
namespace std {
template <typename C> struct hash<ATL::CStringT<C> > {
    size_t operator()(const ATL::CStringT<C> &s) const { return std::hash<std::basic_string<C> >()(s.str()); }
};
}

#endif /* LTCOMPAT_ATLSTR_SHIM_H */
