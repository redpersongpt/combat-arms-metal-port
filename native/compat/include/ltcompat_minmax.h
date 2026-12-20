/* Opt-in (-include ltcompat_minmax.h) for code that uses windows.h's unqualified min()/max().
 * Provided as templates (not macros) so <algorithm> keeps working. May be ambiguous with
 * std::min under `using namespace std;` - then qualify the call. */
#pragma once
#include "../crt_compat.h"
#ifdef __cplusplus
using ltcompat::min;
using ltcompat::max;
#endif
