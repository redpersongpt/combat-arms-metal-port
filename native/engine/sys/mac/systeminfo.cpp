// sys/mac/systeminfo.cpp - kernel/src/sys/win/systeminfo.cpp.
#include "bdefs.h"
#include "systeminfo.h"

#include <sys/sysctl.h>

uint32 CSystemInfo::GetProcessorCount()
{
	int n = 1;
	size_t len = sizeof(n);
	if (sysctlbyname("hw.logicalcpu", &n, &len, NULL, 0) != 0 || n < 1)
		n = 1;
	return (uint32)n;
}
