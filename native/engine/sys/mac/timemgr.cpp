// sys/mac/timemgr.cpp - kernel/src/sys/win/timemgr.cpp (engine time since start-up).
#include "bdefs.h"
#include "timemgr.h"

static uint32 g_TimeBase = timeGetTime();

float time_GetTime()
{
	return (float)(timeGetTime() - g_TimeBase) * (1.0f / 1000.0f);
}

uint32 time_GetMSTime()
{
	return timeGetTime() - g_TimeBase;
}
