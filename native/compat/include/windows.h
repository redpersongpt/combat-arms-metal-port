/* compat shim for <windows.h>: everything lives in ltcompat.h (extend there).
 * The macros below are the windef.h ones that are too generic to force-include everywhere. */
#pragma once
#include "../ltcompat.h"
#ifndef far
#define far
#endif
#ifndef near
#define near
#endif
#ifndef IN
#define IN
#endif
#ifndef OUT
#define OUT
#endif
#ifndef OPTIONAL
#define OPTIONAL
#endif
