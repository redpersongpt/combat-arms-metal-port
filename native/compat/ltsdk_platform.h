/*
 * ltsdk_platform.h - force-included for code that uses the LithTech SDK headers
 * (ENGINE/sdk/inc). Those headers select their platform layer with `#ifdef _WIN32` /
 * `#ifdef __LINUX`; we define neither (see ltcompat.h), so the pieces they would have picked
 * are provided here instead:
 *   - ltsysoptim.h  -> sys/win/winoptim.h (ltsqrtf & co. are plain libm calls)
 *   - MODULE_EXPORT / MODULE_IMPORT (ltbasedefs.h)
 */
#ifndef LTCOMPAT_LTSDK_PLATFORM_H
#define LTCOMPAT_LTSDK_PLATFORM_H

#include "ltcompat.h"

#define MODULE_EXPORT __attribute__((visibility("default")))
#define MODULE_IMPORT

#ifdef __cplusplus
#include <math.h>
#include "sys/win/winoptim.h"   /* found via -I ENGINE/sdk/inc */
#endif

#endif /* LTCOMPAT_LTSDK_PLATFORM_H */
