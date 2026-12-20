/*
 * ltcompat.h - force-included (-include) into every LithTech/Combat Arms translation unit.
 *
 * Pulls in the Windows base types, the MSVC CRT subset and the 16-bit wide runtime so that
 * sources compile without editing. Sources that `#include <windows.h>`, <tchar.h>, <io.h>, ...
 * get the shims in compat/include/ which simply include this file again.
 *
 * Global preprocessor policy (set in mk/config.mk):
 *   defined : _WINDOWS NDEBUG _CRT_SECURE_NO_WARNINGS LTCOMPAT (here)
 *   NOT defined : _WIN32 / WIN32 / _MSC_VER - libc++ and the SDK key off them. Code paths that
 *   need _MSC_VER (e.g. ButeMgr's VC7 branches) get it per library via compat/msvc_ver.h.
 */
#ifndef LTCOMPAT_H
#define LTCOMPAT_H

#include "win32types.h"
#include "wcrt16.h"
#include "crt_compat.h"
#include "win32_kernel.h"
#include "win32_user.h"
#include "win32_shell.h"
#include "hostpath.h"   /* ltc_resolve_path: Windows path -> host path (WP-CRT contract) */

#ifdef __cplusplus
#include <new>
#endif

#include "msvc_stdio.h" /* last: renames the narrow printf/scanf family */

#endif /* LTCOMPAT_H */
