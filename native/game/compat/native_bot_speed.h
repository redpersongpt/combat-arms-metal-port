#pragma once
// native port: the ground speed of the local bots (One Man Army / TAG), the player's own rules.
//
// The player (ClientShellDLL CMoveMgr::GetMaxVelMag, CCBAMoveMgr::CalculateMovementPenalty):
//   walk    WalkVel 70 (the Walk key, COMMAND_ID_RUN against the run lock)
//   run     FRunVel / BRunVel / SRunVel 285 (forward, back, sideways: the same)
//   sprint  run x FigureType DashSpeed x (1 + the head's, goggles', vest's and backpack's DashSpeed)
//           only with the forward key held, running, not crouched, not on a ladder, and only while
//           the SP bar has at least 1 point (CMoveMgr::UpdateNormalControlFlags)
// each times (1 - penalty), penalty = the gear's MovePenalty (vest model, head piece, goggles,
// backpack, FigureType Weight - FigureType Speed) + the weapon in hand's MovePenalty (+ a stun),
// clamped to -1..1. The SP bar (CCharModelInfoMgr::SetCharacter, CHUDXMLHealth::CalsStamina):
// FigureType MaxStamina x (1 + the head's, goggles', vest's and backpack's MaxStamina), FigureType
// DashGauge points per second off while sprinting, FigureType GaugeRec points per second back while
// not; with the sprint key held on an empty bar nothing comes back (SP_STOP).
//
// The bots' gear is the same data: CAIObject::RefreshGearSpeed already sums the dash multiplier
// (m_fGearDashSpeed) and the gear's MovePenalty (m_fGearMovePenalty), and CAIObject::GetSpeed applies
// (1 - gear - weapon - stun), the player's formula. What differed: the AI template's RunSpeed and
// WalkSpeed instead of the player's 285 / 70, and a sprint that was always on (no SP bar). Here:
//   - Outfit() (RefreshGearSpeed): the bot's run / walk speeds become the player's, its SP bar is
//     the one a player in that gear has, full;
//   - Gait() (the native navigation's ground step, CAIMovement for the shipped AI's own movement):
//     walk when the AI walks (its state asked for a walking movement), else run; sprint like a
//     player holding Shift: only forward, not while attacking, with SP left, and only when it is
//     worth it: chasing a target that is far (from kSprintFrom; held down to kSprintTo) or getting
//     away (the distance grew by kAwayGrow within kAwayTime), or a jump ahead that needs more than
//     the run speed. A bar run empty is let go of (a player lets go of Shift) until it is back to
//     kSprintAgain of its size, so the bar refills as the player's does;
//   - LowerBody() (CAIObject::UpdateAnimation): the lower body plays the gait the bot really moves
//     with (walk, run, the sprint animation), never another one;
//   - FlightCap(): a take-off never leaves the floor faster than the bot moved on it.
// No other factor is applied.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include "AI.h"
#include "AITarget.h"
#include "ModelButeMgr.h"
#include "AttachButeMgr.h"
#include "native_tag.h"
#include "native_bot_trace.h"

namespace NativeBotSpeed {

const float kWalkVel = 70.f;     // CMoveMgr WalkVel
const float kRunVel = 285.f;     // CMoveMgr FRunVel / BRunVel / SRunVel
const float kSprintFrom = 320.f;   // chasing: sprint from this far (the knife's reach is about 60)
const float kSprintTo = 180.f;     // ... and keep sprinting down to this
const float kAwayGrow = 24.f;      // the target got this much farther ...
const float kAwayTime = .5f;       // ... within this: it runs away, sprint after it (beyond kSprintTo)
const float kSprintAgain = .3f;    // share of the SP bar back before an emptied bar is used again

struct State {
    bool known = false;
    float dashMul = 1.f, maxSP = 0.f, sp = 0.f, dec = 0.f, rec = 0.f;
    float last = -1.f;              // server time of the last stamina update
    int gait = -1;                  // CAnimationSet::Movement it moves with (eWalking / eRunning / eDash)
    float gaitTime = -100.f;        // when Gait() last ran for it
    bool exhausted = false;         // the bar ran empty: no sprint until kSprintAgain of it is back
    float awayDist = -1.f, awayTime = -1.f;   // target distance kept for "getting away"
    float speed = 0.f;              // the ground speed of the last Gait()
};
inline std::map<const CAIObject*, State>& States() { static std::map<const CAIObject*, State> s; return s; }

inline bool Applies(CAIObject* ai) {
    return ai && (NativeTagEnabled() || NativeBotOmaEnabled()) && ai->IsBotMode();
}
inline bool Tracing() { return NativeBotTrace::File() != NULL || std::getenv("CA_AUTOTEST_OUT") != NULL; }
inline const char* GaitName(int gait) {
    return gait == CAnimationSet::eDash ? "sprint" : gait == CAnimationSet::eRunning ? "run" : gait == CAnimationSet::eWalking ? "walk" : "-";
}

// CAIObject::RefreshGearSpeed of a local bot (its gear is known): the player's run and walk speeds,
// the SP bar of a player in that gear (full). runVel / walkVel: the bot's CCharacter m_fRunVel /
// m_fWalkVel; dashMul: m_fGearDashSpeed; gearPenalty: m_fGearMovePenalty (for the log).
inline void Outfit(CAIObject* ai, float& runVel, float& walkVel, float dashMul, float gearPenalty, ModelFigureType figure,
                   HeadPieceId head, int goggle, int backpack, ModelId model) {
    if (!Applies(ai)) return;
    State& s = States()[ai];
    const float templateRun = runVel, templateWalk = walkVel;
    runVel = kRunVel;
    walkVel = kWalkVel;
    float increase = 1.f + g_pModelButeMgr->GetModelMaxStamina(model, -1);
    if (head != eHeadPieceIdInvalid) increase += g_pModelButeMgr->GetHeadMaxStamina(head);
    if (goggle != -1) increase += g_pAttachButeMgr->GetGoggleMaxStamina(goggle);
    if (backpack != -1) increase += g_pAttachButeMgr->GetBackPackMaxStamina(backpack);
    s = State();
    s.known = true;
    s.dashMul = dashMul;
    s.maxSP = (float)(int)(g_pModelButeMgr->GetFigureTypeValiableMaxStamina(figure) * increase);   // an int, as the player's
    s.sp = s.maxSP;
    s.dec = (float)g_pModelButeMgr->GetFigureTypeVariableDashGauge(figure);
    s.rec = (float)g_pModelButeMgr->GetFigureTypeVariableGaugeRec(figure);
    if (Tracing())
        std::printf("native bot speed: bot=%d gear speed=%.1f (penalty %.3f) dash x%.3f (figure %.3f) template run=%.0f walk=%.0f"
                    " -> player run=%.0f walk=%.0f; SP %.0f (figure %d x %.3f), -%.0f/s sprinting, +%.0f/s otherwise\n",
                    ai->GetBotID(), -100.f * gearPenalty, gearPenalty, dashMul, g_pModelButeMgr->GetFigureTypeValiableDashSpeed(figure),
                    templateRun, templateWalk, runVel, walkVel, s.maxSP, g_pModelButeMgr->GetFigureTypeValiableMaxStamina(figure),
                    increase, s.dec, s.rec);
    std::fflush(stdout);
}

// the SP bar up to now: down while it sprinted, back up otherwise
inline void Stamina(State& s, float now) {
    if (s.last < 0.f || now < s.last) { s.last = now; return; }
    const float dt = std::min(now - s.last, .25f);   // (a long gap is not a long sprint)
    s.last = now;
    if (s.gait == CAnimationSet::eDash) s.sp = std::max(0.f, s.sp - s.dec * dt);
    else s.sp = std::min(s.maxSP, s.sp + s.rec * dt);
}

// the ground speed of the last Gait() (the bot the navigation updates now)
inline float& Current() { static float speed = 0.f; return speed; }

// Sets the bot's speed for this update (CAIObject Walk / Run / Dash) and returns its ground speed
// (CAIObject::GetSpeed: the gear, weapon and stun penalties). forward: it moves the way it faces;
// chaseDist: the distance to the target it chases (< 0: none); need: the horizontal speed the next
// jump of its way needs (0: none).
inline float Gait(CAIObject* ai, bool forward, float chaseDist, float need) {
    State& s = States()[ai];
    const float now = g_pLTServer->GetTime();
    Stamina(s, now);
    const int previous = s.gait;
    const CAnimationSet::Movement asked = ai->GetMovement();
    int gait;
    if (asked == CAnimationSet::eWalking || asked == CAnimationSet::eLooseWalking || asked == CAnimationSet::eNoneWeaponWalking) {
        ai->Walk();
        gait = CAnimationSet::eWalking;
    } else {
        ai->Run();
        const float run = ai->GetSpeed();
        bool away = false;
        if (chaseDist >= 0.f) {
            away = chaseDist > (previous == CAnimationSet::eDash ? kSprintTo : kSprintFrom);
            if (s.awayTime < 0.f || now - s.awayTime > kAwayTime || chaseDist < s.awayDist) { s.awayDist = chaseDist; s.awayTime = now; }
            else if (chaseDist > s.awayDist + kAwayGrow && chaseDist > kSprintTo) away = true;
        } else s.awayTime = -1.f;
        const CAnimationSet::Posture posture = ai->GetPosture();
        const bool attacking = CAnimationSet::IsFireAnimation(posture) || posture == CAnimationSet::eAltFire;
        if (s.sp < 1.f) s.exhausted = true;
        if (s.exhausted && s.sp >= kSprintAgain * s.maxSP) s.exhausted = false;
        const bool want = s.known && forward && !attacking && (away || need > run + 1.f);
        if (want && !s.exhausted && s.sp >= 1.f) {
            ai->Dash();
            gait = CAnimationSet::eDash;
        } else gait = CAnimationSet::eRunning;
    }
    s.gait = gait;
    s.gaitTime = now;
    s.speed = ai->GetSpeed();
    Current() = s.speed;
    if (gait != previous && Tracing())
        std::printf("native bot speed: %.2f bot=%d %s %.0f/s SP %.0f/%.0f target %.0f need %.0f\n", now, ai->GetBotID(),
                    GaitName(gait), s.speed, s.sp, s.maxSP, chaseDist, need);
    return s.speed;
}

// The shipped AI's own movement (CAIMovement::UpdateConstantVelocity, a running or sprinting
// movement): the same rules, chasing the AI's target.
inline void Gait(CAIObject* ai) {
    float dist = -1.f;
    if (ai->HasTarget() && ai->GetTarget()->GetObject()) {
        LTVector target, pos;
        g_pLTServer->GetObjectPos(ai->GetTarget()->GetObject(), &target);
        g_pLTServer->GetObjectPos(ai->m_hObject, &pos);
        dist = (target - pos).Mag();
    }
    Gait(ai, true, dist, 0.f);
}

// the lower body's movement: the gait it really moves with (the AI state's otherwise)
inline CAnimationSet::Movement LowerBody(CAIObject* ai, CAnimationSet::Movement movement) {
    if (!Applies(ai)) return movement;
    std::map<const CAIObject*, State>::iterator found = States().find(ai);
    if (found == States().end() || found->second.gait < 0 || g_pLTServer->GetTime() - found->second.gaitTime > .3f) return movement;
    if (movement == CAnimationSet::eJumping) return movement;
    return (CAnimationSet::Movement)found->second.gait;
}

// the fastest a take-off of that bot may fly: its ground speed (a player jumps with the speed he runs)
inline float FlightCap(float cap) { return Current() > 1.f ? std::min(cap, Current()) : cap; }
}
