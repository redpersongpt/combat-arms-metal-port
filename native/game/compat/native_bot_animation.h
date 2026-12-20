#pragma once
// (native port) A local bot's animations through the player's own animation logic (user 2026-11-02:
// the characters' animations must be exactly the player's, nothing re-created, a bot like an extra
// player). PlayerAnimationUpdater is what picks a player's animations on the server
// (PlayerServerAnimationUpdater, what the other players see of him) from his keys, his jumps and
// landings, his fire buttons and the hits he takes. Here it drives the bot's own animator from the
// same inputs:
//   - keys: what the bot's body does (NativeBotNavigation::BodyOf: the run it wants, not where a wall
//     let it go) and its gait (native_bot_speed.h: walk, run, sprint);
//   - jumps, falls and landings as CMoveMgr reports a player's (MS_JUMPED / MS_FALLING / MS_LANDED);
//   - with the knife: the stab under way (NativeBotMelee::Swinging) is the button held (right, or
//     left for a slash), a hit taken (CAIObject::HandleDamage) as CCBAPlayerObj::HandleDamage reports
//     a player's.
// The lower body is always the player's logic. The upper body of a bot with a gun keeps the AI's own
// posture logic: its shots come from its fire animation's keys, timed by that logic (a stream of
// shots, the fire it keeps up while it flinches). The bot's animator keeps its own animation rates
// and has no crouch layer (a player's crouch reaches the clients through his state packets only),
// so a crouch jump is no crouch key here: it plays the plain jump.
// CA_BOT_AI_ANIMATION=1: the AI's own animation choices (the old way, for comparison).
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include "PlayerAnimationUpdater.h"
#include "SharedMovement.h"
#include "Weapon.h"
#include "native_tag.h"
#include "native_bot_navigation.h"
#include "native_bot_melee.h"
#include "native_bot_speed.h"

namespace NativeBotAnimation {

class Updater : public PlayerAnimationUpdater {
public:
    explicit Updater(CAIObject* ai) : PlayerAnimationUpdater(*ai->GetAnimatorPlayer()), m_ai(ai) {}
    uint32 flags = 0;         // the keys and buttons of this frame (BC_CFLG_*)
    bool dash = false;        // sprinting
    bool airborne = false;    // the body was in the air last frame, and its take-offs then
    int leaps = 0;

private:
    CAIObject* m_ai;
    virtual uint16 GetCurrentWeaponID() const {
        CWeapon* weapon = m_ai->GetNativeCurrentWeapon();
        return weapon ? weapon->GetWeaponId() : WMGR_INVALID_ID;
    }
    virtual MovementContext GetMovementContext() const {
        MovementContext context = {};
        context.bDash = dash;
        context.eContainerCode = m_ai->GetContainerCode();
        return context;
    }
    virtual uint32 GetControlFlags() const { return flags; }
    virtual int GetCurrentAmmoCount() const { return m_ai->GetNativeCurrentWeapon() ? m_ai->GetCurrentAmmoInClip() : 0; }
    virtual bool HasLastDamage() const { return m_ai->HasLastDamage(); }
    virtual bool IsDeadOrFrozen() const { return m_ai->IsDead() || m_ai->GetDestructible()->IsFrozen(); }
    virtual bool IsAllowInput() const { return true; }
    virtual bool IsEnable() const { return true; }
    virtual bool IsNoDamagePlayer() const { return !m_ai->GetDestructible()->GetCanDamage(); }
    virtual bool IsWeaponReloading() const { return false; }   // (the knife; a gun keeps the AI's posture)
    virtual bool CanFinishWeaponReloading() const { return true; }
    virtual int GetAmmoInClip() const { return GetCurrentAmmoCount(); }
    virtual AnimRateParameters GetAnimRateParameters() const { AnimRateParameters none = {}; return none; }
    virtual float GetCrouchRate() const { return 0.f; }
};

inline std::map<CAIObject*, std::unique_ptr<Updater> >& Updaters() {
    static std::map<CAIObject*, std::unique_ptr<Updater> > updaters;
    return updaters;
}
inline void Forget(CAIObject* ai) { Updaters().erase(ai); }

// a local bot whose body the navigation drives (its keys are known), alive, with an animator
inline bool Applies(CAIObject* ai) {
    static const bool aiOwn = std::getenv("CA_BOT_AI_ANIMATION") && !std::strcmp(std::getenv("CA_BOT_AI_ANIMATION"), "1");
    return !aiOwn && ai && (NativeTagEnabled() || NativeBotOmaEnabled()) && ai->IsBotMode() && !ai->IsDead()
        && ai->GetAnimatorPlayer() && NativeBotNavigation::Driven(ai);
}
// the upper body by the player's logic too: the knife in hand
inline bool Upper(CAIObject* ai) { return NativeBotMelee::Enabled(ai); }

// a hit taken (CAIObject::HandleDamage): the player's flinch
inline void Damaged(CAIObject* ai) {
    std::map<CAIObject*, std::unique_ptr<Updater> >::iterator found = Updaters().find(ai);
    if (found != Updaters().end() && found->second) found->second->OnNotify_WeaponStatus(WS_HIT);
}

// The player's animation logic for this bot this frame (CAIObject::UpdateAnimation, after the AI's
// UpdatePosture): the posture, movement and direction it gives the bot's animator. forward / right:
// the way the bot faces; upper: Upper(ai) (else the AI's posture and weapon stay).
inline void Update(CAIObject* ai, LTVector forward, LTVector right, bool upper) {
    std::unique_ptr<Updater>& slot = Updaters()[ai];
    if (!slot) slot.reset(new Updater(ai));
    Updater& u = *slot;
    NativeBotNavigation::BodyState body;
    const bool known = NativeBotNavigation::BodyOf(ai, body);
    // jumps, falls and landings, as CMoveMgr tells the server of a player's
    if (known) {
        if (body.airborne && !u.airborne) u.OnNotify_MotionStatus(body.leaps != u.leaps ? MS_JUMPED : MS_FALLING);
        else if (!body.airborne && u.airborne) u.OnNotify_MotionStatus(MS_LANDED);
        u.airborne = body.airborne;
        u.leaps = body.leaps;
    }
    // the keys: run unless it walks, the sprint, and the way it runs against the way it faces (eight
    // sectors, as the movement keys give them)
    uint32 flags = 0;
    const CAnimationSet::Movement gait = NativeBotSpeed::LowerBody(ai, CAnimationSet::eRunning);
    if (gait != CAnimationSet::eWalking) flags |= BC_CFLG_RUN;
    forward.y = right.y = 0.f;
    if (known && body.keys && forward.MagSqr() > .0001f && right.MagSqr() > .0001f) {
        forward.Normalize();
        right.Normalize();
        const float f = body.runDir.Dot(forward), r = body.runDir.Dot(right), k = .3827f;   // sin 22.5
        if (f > k) flags |= BC_CFLG_FORWARD;
        else if (f < -k) flags |= BC_CFLG_REVERSE;
        if (r > k) flags |= BC_CFLG_STRAFE_RIGHT;
        else if (r < -k) flags |= BC_CFLG_STRAFE_LEFT;
        if (flags & (BC_CFLG_FORWARD | BC_CFLG_REVERSE | BC_CFLG_STRAFE_LEFT | BC_CFLG_STRAFE_RIGHT)) flags |= BC_CFLG_MOVING;
    }
    // the sprint: forward only, as a player's (there is no sprint animation any other way)
    u.dash = gait == CAnimationSet::eDash
        && (flags & (BC_CFLG_FORWARD | BC_CFLG_REVERSE | BC_CFLG_STRAFE_LEFT | BC_CFLG_STRAFE_RIGHT)) == BC_CFLG_FORWARD;
    if (u.dash) flags |= BC_CFLG_DASH;
    // the knife's button: held for the stab under way
    if (upper && NativeBotMelee::Swinging(ai))
        flags |= ai->GetPosture() == CAnimationSet::eFire ? BC_CFLG_FIRING : BC_CFLG_ALT_FIRING;
    u.flags = flags;
    CAnimatorPlayer* animator = ai->GetAnimatorPlayer();
    const CAnimationSet::Posture posture = animator->GetPosture();
    const CAnimationSet::Weapon weapon = animator->GetWeapon();
    const CAnimationSet::LowerAniType lower = animator->GetLowerAniType();
    u.UpdateCommands();
    if (!upper) {
        animator->SetPosture(posture);
        animator->SetWeapon(weapon);
        animator->SetLowerAniType(lower);
    }
}
}
