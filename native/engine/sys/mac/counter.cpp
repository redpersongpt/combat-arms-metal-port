// sys/mac/counter.cpp - kernel/src/sys/win/counter.cpp on mach time (CLOCK_UPTIME_RAW, ns).
// The counter classes keep their Win32 layout (unsigned long m_Data[2]); the tick value is a
// 64-bit nanosecond count stored in m_Data[0]. cnt_NumTicksPerSecond() is 1e9.
#include "bdefs.h"
#include "counter.h"

#include <time.h>

static inline uint64 cnt_Now() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

unsigned long cnt_NumTicksPerSecond() { return 1000000000ul; }

CounterFinal::CounterFinal(unsigned long startMode)
{
	m_Data[0] = m_Data[1] = 0;
	if (startMode == CSTART_MICRO)
		StartMicro();
	else if (startMode == CSTART_MILLI)
		StartMS();
}

void CounterFinal::StartMS() { m_Data[0] = (unsigned long)cnt_Now(); }
unsigned long CounterFinal::EndMS() { return (unsigned long)((cnt_Now() - (uint64)m_Data[0]) / 1000000ull); }
unsigned long CounterFinal::CountMS() { return EndMS(); }

// "Micro" counters return raw ticks on Windows (LOCK_AT_MICROSECONDS is not defined there, so
// g_CountDiv == 1); callers divide by cnt_NumTicksPerSecond(). Same here, in nanoseconds.
void CounterFinal::StartMicro() { m_Data[0] = (unsigned long)cnt_Now(); }
unsigned long CounterFinal::EndMicro() { return (unsigned long)(cnt_Now() - (uint64)m_Data[0]); }
unsigned long CounterFinal::CountMicro() { return EndMicro(); }

void cnt_StartCounterFinal(CounterFinal &cCounter) { cCounter.StartMicro(); }
unsigned long cnt_EndCounterFinal(CounterFinal &cCounter) { return cCounter.EndMicro(); }

#ifndef _FINAL
// Same semantics as the Windows version (QPC ticks -> nanoseconds; m_*[0] hold 64-bit values).
float CountPercent::CalcPercent()
{
	uint64 in = m_TotalIn[0], out = m_TotalOut[0];
	if (out == 0)
		return 0.0f;
	int64 result = (int64)((in * 10000ull) / (in + out));
	return (float)result / 10000.0f;
}

void CountPercent::Clear()
{
	m_Finger[0] = m_Finger[1] = 0;
	m_TotalIn[0] = m_TotalIn[1] = 0;
	m_TotalOut[0] = m_TotalOut[1] = 0;
	m_iIn = 0;
}

uint CountPercent::In()
{
	if (m_iIn++)
		return 0;
	uint64 now = cnt_Now(), result = 0;
	if (m_Finger[0] != 0)
	{
		result = now - (uint64)m_Finger[0];
		m_TotalOut[0] += (unsigned long)result;
	}
	m_Finger[0] = (unsigned long)now;
	return (uint)result;
}

uint CountPercent::Out()
{
	if (--m_iIn)
		return 0;
	uint64 now = cnt_Now();
	uint64 result = now - (uint64)m_Finger[0];
	m_TotalIn[0] += (unsigned long)result;
	m_Finger[0] = (unsigned long)now;
	return (uint)result;
}
#endif
