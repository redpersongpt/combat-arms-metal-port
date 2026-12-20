#pragma once
#include "hostpath.h"
#include <cstdio>
// The MSVC-compatible rename() deliberately refuses to replace an existing file.
// Resolve through the game data root, then use macOS atomic replacement for saved settings.
inline bool NativeProfileReplace(const char* from, const char* to) {
    char source[4096], destination[4096];
    return ltc_resolve_path(from,source,sizeof(source),0)==0
        && ltc_resolve_path(to,destination,sizeof(destination),1)==0
        && ::renamex_np(source,destination,0)==0;
}
