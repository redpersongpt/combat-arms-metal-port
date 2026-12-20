/* compat shim for <atltime.h>: ATL CTime / CTimeSpan (local-time semantics like ATL: a FILETIME
 * is UTC and is converted to local time; GetDayOfWeek() is 1 = Sunday ... 7 = Saturday). */
#pragma once
#include "../ltcompat.h"
#include "atlstr.h"
#include <time.h>

class CTimeSpan
{
public:
    CTimeSpan() : m_span(0) {}
    CTimeSpan(int64_t t) : m_span(t) {}
    CTimeSpan(LONG days, int hours, int mins, int secs) : m_span(((int64_t)days * 24 * 3600) + hours * 3600 + mins * 60 + secs) {}
    LONGLONG GetDays() const { return m_span / (24 * 3600); }
    LONGLONG GetTotalHours() const { return m_span / 3600; }
    LONG GetHours() const { return (LONG)(GetTotalHours() - GetDays() * 24); }
    LONGLONG GetTotalMinutes() const { return m_span / 60; }
    LONG GetMinutes() const { return (LONG)(GetTotalMinutes() - GetTotalHours() * 60); }
    LONGLONG GetTotalSeconds() const { return m_span; }
    LONG GetSeconds() const { return (LONG)(GetTotalSeconds() - GetTotalMinutes() * 60); }
    int64_t GetTimeSpan() const { return m_span; }
    CTimeSpan operator+(CTimeSpan o) const { return CTimeSpan(m_span + o.m_span); }
    CTimeSpan operator-(CTimeSpan o) const { return CTimeSpan(m_span - o.m_span); }
    bool operator==(CTimeSpan o) const { return m_span == o.m_span; }
    bool operator!=(CTimeSpan o) const { return m_span != o.m_span; }
    bool operator<(CTimeSpan o) const { return m_span < o.m_span; }
    bool operator>(CTimeSpan o) const { return m_span > o.m_span; }
    bool operator<=(CTimeSpan o) const { return m_span <= o.m_span; }
    bool operator>=(CTimeSpan o) const { return m_span >= o.m_span; }
private:
    int64_t m_span;
};

class CTime
{
public:
    static CTime GetCurrentTime() { return CTime((int64_t)::time(NULL)); }
    CTime() : m_time(0) {}
    CTime(int64_t t) : m_time(t) {}
    CTime(int y, int mo, int d, int h, int mi, int s, int dst = -1)
    {
        struct tm tm;
        memset(&tm, 0, sizeof(tm));
        tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = d;
        tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = s; tm.tm_isdst = dst;
        m_time = (int64_t)mktime(&tm);
    }
    CTime(const SYSTEMTIME &st, int dst = -1)
    {
        *this = CTime(st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, dst);
    }
    CTime(const FILETIME &ft, int dst = -1)
    {
        FILETIME local;
        SYSTEMTIME st;
        FileTimeToLocalFileTime(&ft, &local);
        FileTimeToSystemTime(&local, &st);
        *this = CTime(st, dst);
    }
    int64_t GetTime() const { return m_time; }
    int GetYear() const { return lt().tm_year + 1900; }
    int GetMonth() const { return lt().tm_mon + 1; }
    int GetDay() const { return lt().tm_mday; }
    int GetHour() const { return lt().tm_hour; }
    int GetMinute() const { return lt().tm_min; }
    int GetSecond() const { return lt().tm_sec; }
    int GetDayOfWeek() const { return lt().tm_wday + 1; }
    ATL::CAtlStringA Format(const char *fmt) const
    {
        char buf[256];
        struct tm t = lt();
        strftime(buf, sizeof(buf), fmt, &t);
        return ATL::CAtlStringA(buf);
    }
    CTimeSpan operator-(CTime o) const { return CTimeSpan(m_time - o.m_time); }
    CTime operator+(CTimeSpan s) const { return CTime(m_time + s.GetTimeSpan()); }
    CTime operator-(CTimeSpan s) const { return CTime(m_time - s.GetTimeSpan()); }
    bool operator==(CTime o) const { return m_time == o.m_time; }
    bool operator!=(CTime o) const { return m_time != o.m_time; }
    bool operator<(CTime o) const { return m_time < o.m_time; }
    bool operator>(CTime o) const { return m_time > o.m_time; }
    bool operator<=(CTime o) const { return m_time <= o.m_time; }
    bool operator>=(CTime o) const { return m_time >= o.m_time; }
private:
    struct tm lt() const { time_t t = (time_t)m_time; struct tm r; localtime_r(&t, &r); return r; }
    int64_t m_time;
};
