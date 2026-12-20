/* compat shim for <atltrace.h>: ATL trace output is compiled out (as in an MSVC release build). */
#pragma once
#include "../ltcompat.h"
#ifndef ATLTRACE
#define ATLTRACE(...)  ((void)0)
#define ATLTRACE2(...) ((void)0)
#endif
