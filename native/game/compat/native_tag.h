#pragma once
#include <cstdlib>
// Local TAG training is opt-in per match, selected through the One Man Army entry.
// The local client and Object module share this process, not their C++ globals.
inline bool NativeTagEnabled() {
    const char* value = std::getenv("CA_NATIVE_TAG");
    return value && value[0] == '1' && value[1] == '\0';
}
inline bool NativeBotOmaEnabled() {
    const char* value = std::getenv("CA_NATIVE_BOT_OMA");
    return value && value[0] == '1' && value[1] == '\0';
}
inline int NativeBotWeaponRule() {
    const char* value = std::getenv("CA_NATIVE_BOT_WEAPON_RULE");
    return value ? std::atoi(value) : 0;
}

// Per-match local training adjustment. Shared by the CShell translation units.
inline float& NativeTrainingSpeedAdjustment() {
    static float adjustment = 0.f;
    return adjustment;
}

inline bool& NativeLocalTrainingEnabled() {
    static bool enabled = false;
    return enabled;
}
