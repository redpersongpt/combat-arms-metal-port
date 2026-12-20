/*
 * msvc_ver.h - per-library force-include that defines _MSC_VER for code whose only usable
 * branch is the MSVC one (e.g. `#if _MSC_VER >= 1300` in ButeMgr/CryptMgr).
 *
 * _MSC_VER must not be visible to libc++/SDK headers (they switch to MSVC-ABI code paths), so
 * every standard header those libraries use is included *first*; their include guards then
 * keep them from being re-read after the macro exists. Add headers here if a library using
 * this file includes a new one.
 */
#ifndef LTCOMPAT_MSVC_VER_H
#define LTCOMPAT_MSVC_VER_H

#include "ltcompat.h"

#ifdef __cplusplus
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iosfwd>
#include <iostream>
#include <istream>
#include <map>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <strstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#endif
#include <float.h>
#include <limits.h>
#include <stdarg.h>

/* C++ only: in C the MSVC branches select MS intrinsics (e.g. TwoFish's _lrotl rotations),
 * which we do not want to depend on; the portable C fallbacks are used instead. */
#ifdef __cplusplus
#define _MSC_VER 1600 /* Visual C++ 2010, what the project files target */
#endif

#endif /* LTCOMPAT_MSVC_VER_H */
