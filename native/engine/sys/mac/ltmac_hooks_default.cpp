// Weak defaults for engine/sys/mac/ltmac_hooks.h; owners override with strong definitions.
#include "ltmac_hooks.h"
#include <limits.h>
#include <mach-o/dyld.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define LTMAC_WEAK __attribute__((weak))

LTMAC_WEAK CWSInterface *ltmac_GetWSInterface() { return nullptr; }
LTMAC_WEAK void ltmac_LocaleKeyboardLayout(uintptr_t) {}

// The development data root (PLAN_1TO1.md 2.17: "today's GameDirectory"): $CA_GAME_DIR, $CA_GAME_ROOT,
// else MacPort/Client of this repository next to the executable's build tree
// (native/build/bin/CombatArms -> ../../../MacPort/Client); NULL keeps the current directory.
LTMAC_WEAK const char *ltmac_PrepareDataRoot(int, char **)
{
    const char *p = getenv("CA_GAME_DIR");
    if (p && *p)
        return p;
    p = getenv("CA_GAME_ROOT");
    if (p && *p)
        return p;
    static char s_root[PATH_MAX];
    char exe[PATH_MAX], real[PATH_MAX], cand[PATH_MAX + 32];
    uint32_t size = sizeof(exe);
    if (_NSGetExecutablePath(exe, &size) != 0 || !realpath(exe, real))
        return nullptr;
    char *slash = strrchr(real, '/');
    if (!slash)
        return nullptr;
    *slash = '\0';
    snprintf(cand, sizeof(cand), "%s/../../../MacPort/Client", real);
    struct stat st;
    if (realpath(cand, s_root) && stat(s_root, &st) == 0 && S_ISDIR(st.st_mode))
        return s_root;
    return nullptr;
}

LTMAC_WEAK void ltmac_ShowAlert(const char *title, const char *text)
{
    fprintf(stderr, "[alert] %s: %s\n", title ? title : "", text ? text : "");
}
LTMAC_WEAK void *ltmac_PoolPush(void) { return nullptr; }
LTMAC_WEAK void ltmac_PoolPop(void *) {}
