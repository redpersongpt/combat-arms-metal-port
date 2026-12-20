#pragma once
#include "native_tag.h"
#include "AIHuman.h"
#include "AITarget.h"
#include <map>
#include <cmath>
// Local competitive knife bots get a reaction window and commit to a swing direction.
// No random hit dice: a player who leaves the stab cone really dodges the attack.
namespace NativeBotMelee {
struct State {
    HOBJECT target = NULL;
    LTVector observed = LTVector(0,0,0), aim = LTVector(0,0,1);
    float sampleAt = -1, attackAt = -10, nextAttack = 0, lastHit = -100;
    bool consumed = false;
};
inline std::map<CAIObject*, State>& States() { static std::map<CAIObject*, State> s; return s; }
inline bool Enabled(CAIObject* ai) {
    return ai && (NativeTagEnabled() || NativeBotOmaEnabled()) && ai->IsBotMode()
        && ai->GetNumWeapons() && ai->GetCurrentWeaponType() == kAIWeap_Melee;
}
inline LTVector Perceived(CAIObject* ai, HOBJECT target, const LTVector& actual) {
    State& s = States()[ai];
    const float now = g_pLTServer->GetTime();
    if (s.target != target || s.sampleAt < 0 || now < s.sampleAt - 1) {
        // a new target: a fresh look at it; a swing under way and the pause after it go on
        const float attackAt = s.attackAt, nextAttack = s.nextAttack, lastHit = s.lastHit;
        const LTVector aim = s.aim;
        s = State(); s.target = target; s.observed = actual;
        s.sampleAt = now + .20f; s.nextAttack = std::max(nextAttack, now + .25f);
        s.attackAt = attackAt; s.aim = aim; s.lastHit = lastHit;
    } else if (now >= s.sampleAt) {
        s.observed = actual;
        s.sampleAt = now + .18f + .025f * (ai->GetBotID() % 4);
    }
    return s.observed;
}
// (native port: the whole stab, 0.78 s - the body turned toward the target in its last part, and the
// knife swept sideways like a left click's slash)
inline bool Committed(CAIObject* ai) {
    return Enabled(ai) && g_pLTServer->GetTime() < States()[ai].attackAt + .78f;
}
// (native port) the stab's animation still playing (UKRFiS2: 0.8 s, its FIRE key at 0.38 s)
inline bool Swinging(CAIObject* ai) {
    if (!Enabled(ai)) return false;
    std::map<CAIObject*, State>::iterator it = States().find(ai);
    return it != States().end() && g_pLTServer->GetTime() < it->second.attackAt + .78f;
}
inline bool Attack(CAIObject* ai) {
    if (!Enabled(ai)) return true;
    State& s = States()[ai];
    const float now = g_pLTServer->GetTime();
    if (now < s.attackAt + .78f) return true;
    if (!ai->HasTarget() || now < s.nextAttack) return false;
    LTVector p; g_pLTServer->GetObjectPos(ai->GetTarget()->GetObject(), &p);
    p = Perceived(ai, ai->GetTarget()->GetObject(), p);
    LTVector d = p - ai->GetPosition(); d.y = 0;
    if (d.MagSqr() < 1 || d.Mag() > ai->GetCurWeaponAttackRangeMax()) return false;
    d.Normalize();
    LTRotation rot; g_pLTServer->GetObjectRotation(ai->m_hObject, &rot);
    LTVector f = rot.Forward(); f.y = 0; f.Normalize();
    if (d.Dot(f) < .90f || now < s.nextAttack) return false;
    // (native port) not a metronome: each bot's pause after a stab varies a little
    s.aim = f; s.attackAt = now; s.nextAttack = now + 1.05f + .1f * (ai->GetBotID() % 3) + .25f * (float)(std::rand() % 100) / 100.f;
    s.consumed = false;
    if (std::getenv("CA_AUTOTEST_OUT"))
        g_pLTServer->CPrint("native melee commit: bot=%d t=%.3f dir=%.3f,%.3f", ai->GetBotID(), now, f.x, f.z);
    return true;
}
inline bool Hit(CAIObject* ai, HOBJECT target, const LTVector& from, const LTVector& to) {
    if (!Enabled(ai)) return true;
    State& s = States()[ai];
    const float age = g_pLTServer->GetTime() - s.attackAt;
    if (!ai->HasTarget() || !ai->GetTarget()->IsVisibleFromEye()) return false;
    if (s.target != target || s.consumed || age < .10f || age > .75f) return false;
    s.consumed = true;
    LTVector d = to - from; d.y = 0;
    if (d.MagSqr() < 1) return false;
    d.Normalize();
    if (d.Dot(s.aim) < .8660254f) return false; // 60 degree total cone; side/back stabs miss.
    s.lastHit = g_pLTServer->GetTime();
    return true;
}
}
