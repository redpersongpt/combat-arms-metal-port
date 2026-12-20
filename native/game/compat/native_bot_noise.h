#pragma once
// native port: what the local bots (One Man Army / TAG) can hear. CAIStimulusMgr::RegisterStimulus
// reports every shot (kStim_EnemyWeaponFireSound) with the weapon's own fire sound radius (its
// FireSoundRadius, a silencer's SilencedFireRadius); native_bot_brain.h adds running footsteps. The
// bots read the list in native_bot_brain.h (Think). Only the last few seconds are kept.
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "ltbasedefs.h"

namespace NativeBotNoise {
enum Kind { kShot = 0, kSteps = 1 };
struct Noise { HOBJECT source; LTVector pos; float time, radius; int kind; };
inline std::vector<Noise>& List() { static std::vector<Noise> list; return list; }
inline void Add(HOBJECT source, const LTVector& pos, float time, float radius, int kind) {
    std::vector<Noise>& list = List();
    // the same source a moment ago at about the same place: one noise (an automatic weapon fires
    // every frame)
    for (size_t i = list.size(); i-- > 0 && i + 8 >= list.size();) {
        Noise& n = list[i];
        if (n.source == source && n.kind == kind && time - n.time < .2f && (n.pos - pos).MagSqr() < 64.f * 64.f) {
            n.time = time; n.pos = pos; if (radius > n.radius) n.radius = radius;
            return;
        }
    }
    size_t keep = 0;
    while (keep < list.size() && (time - list[keep].time > 3.f || list[keep].time > time)) ++keep;
    if (keep) list.erase(list.begin(), list.begin() + keep);
    if (list.size() > 256) list.erase(list.begin(), list.begin() + 64);
    Noise n = { source, pos, time, radius, kind };
    list.push_back(n);
    static int logged = 0;
    if (kind == kShot && logged < 8 && std::getenv("CA_AUTOTEST_OUT")) {
        ++logged;
        std::printf("native bot noise: shot at (%.0f %.0f %.0f), heard within %.0f\n", pos.x, pos.y, pos.z, radius);
        std::fflush(stdout);
    }
}
}
