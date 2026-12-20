/*
 * game/compat/game_compat.h - force-included (after ltcompat.h and ltsdk_platform.h) into every
 * game module translation unit (ClientFx, Object, CShell and their libraries; mk/game.mk).
 * Game-only Windows/MSVC shims; generic ones belong in native/compat.
 *
 * _MSC_VER: the game code's only complete branches are the MSVC ones
 * (`#if _MSC_VER > 1300  stdext::hash_map ...`, `#pragma once` guards, ...). As in
 * compat/msvc_ver.h (used by ButeMgr/CryptMgr, whose headers the game includes - so both sides
 * see the same declarations), every standard header is included first and _MSC_VER is defined
 * afterwards, so libc++ and the macOS SDK never see it.
 */
#ifndef LTCOMPAT_GAME_COMPAT_H
#define LTCOMPAT_GAME_COMPAT_H

#include "game_pre.h"   /* every standard header, std::byte renamed (see there) */

#include "msvc_ver.h"   /* -> _MSC_VER 1600 (C++ only) */

/* MSVC headers (atlstr.h, windows.h with the default MBCS settings) make _T()/TCHAR visible
 * everywhere; the game relies on that. */
#include <tchar.h>

#endif /* LTCOMPAT_GAME_COMPAT_H */
