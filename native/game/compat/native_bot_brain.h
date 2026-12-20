#pragma once
// native port: the mind of the local bots (One Man Army / TAG). native_bot_navigation.h asks Think()
// every update what the bot wants (whom, where, how); the navigation finds the way and moves the body,
// the shipped AI keeps its senses, aiming, firing and animation sets.
//  - no omniscience: a bot knows where its target is only while it sees it (its own sight test - eyes,
//    a field of view, walls - or the shipped AI's, acted on after a reaction time of its own), when it
//    hears it (a shot within the weapon's own fire sound radius, the one the shipped AI hears, smaller
//    with a silencer; running footsteps nearby; walking and crouching are silent), when it is hurt by
//    it, and in TAG (the bots hunt as one team) when a team mate saw it a moment ago. Without news it
//    goes where it last knew the target to be, searches around there, then roams. TAG only: after a
//    long silence the team gets a vague hint of the player's area (a radar sweep), so the hunt goes on.
//  - attack turns: only a few bots press one target at a time (by difficulty, at most the roster);
//    the others keep a ring around it (each at its own bearing), strafe and feint while they wait,
//    and a bot that pressed for long without a hit gives its turn away.
//  - knife footwork: a zig-zag on the way in, circling and side-steps within reach, a step back after
//    its stab, a hop now and then.
//  - gunners: the first shots after a new sighting are hurried (the shipped AI's accuracy modifier),
//    they turn on whoever shoots them, they keep a distance of their own and jumpy ones hop while they
//    strafe.
//  - every bot has its own temper (reaction, aggression, footwork, jumpiness) from its bot id; the
//    room's difficulty (Normal / Hard / Extreme, CA_NATIVE_BOT_LEVEL) shifts them.
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <vector>
#include "AIHuman.h"
#include "AITarget.h"
#include "AIUtils.h"
#include "PlayerObj.h"
#include "native_tag.h"
#include "native_bot_noise.h"
#include "native_bot_melee.h"

namespace NativeBotBrain {

// The room's difficulty: BotLevel of the waiting room (0 Normal, 1 Hard, 2 Extreme), set by
// CBAConnectionMgr when the match starts. Hard when unknown.
inline int Level() {
    const char* value = std::getenv("CA_NATIVE_BOT_LEVEL");
    const int level = value && value[0] ? std::atoi(value) : 1;
    return level < 0 ? 0 : level > 2 ? 2 : level;
}
inline bool Logging() { return std::getenv("CA_AUTOTEST_OUT") != NULL; }
inline void Log(const char* format, ...) {
    if (!Logging()) return;
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    std::printf("native bot brain: %.2f %s\n", g_pLTServer->GetTime(), text);
    std::fflush(stdout);
}
inline float Rand01() { return (float)(std::rand() % 10000) / 10000.f; }
inline float Clamp01(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }
inline float FlatDist(const LTVector& a, const LTVector& b) { return std::sqrt((a.x-b.x)*(a.x-b.x) + (a.z-b.z)*(a.z-b.z)); }

// ---- temper ---------------------------------------------------------------------------------------
struct Traits {
    float reaction = .25f;   // s from the first sight to acting on it
    float aggression = .5f;  // 0..1: how near it waits for its turn, how long it presses, backs off less
    float footwork = .5f;    // 0..1: how much it moves in a fight
    float jumpiness = .05f;  // hops per second while it closes in or fights
    float radio = 1.f;       // s until it acts on what a team mate saw (TAG)
};
inline float Hash01(unsigned x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return (float)(x & 0xffffff) / 16777216.f;
}
inline Traits TraitsOf(int botID) {
    static const unsigned salt = (unsigned)std::time(NULL) * 2246822519u;   // another temper each run
    const unsigned s = (unsigned)botID * 2654435761u ^ salt;
    const int level = Level();
    const float reaction[3] = { .34f, .25f, .17f };
    Traits t;
    t.reaction = reaction[level] + (Hash01(s + 1) - .5f) * .12f;
    t.aggression = Clamp01(.2f + .6f * Hash01(s + 2) + .1f * level);
    t.footwork = Clamp01(.3f + .5f * Hash01(s + 3) + .1f * level);
    t.jumpiness = Hash01(s + 4) < .4f ? .12f + .3f * Hash01(s + 5) : .03f;   // some are hoppers
    t.radio = 1.3f - .3f * level + .4f * Hash01(s + 6);
    return t;
}

// ---- what the bots know ---------------------------------------------------------------------------
enum How { kNever = 0, kSeen, kHeard, kHurt, kTeam, kHunch };
inline const char* HowName(int how) {
    static const char* names[] = { "-", "seen", "heard", "hurt", "team", "hunch" };
    return how >= 0 && how <= kHunch ? names[how] : "?";
}
// What a bot wants this update (navigation: Step)
enum Act { kRoam = 0, kHunt, kSearch, kEngage, kOrbit, kOrbitHold, kFight, kGunHold };
inline const char* ActName(int act) {
    static const char* names[] = { "roam", "hunt", "search", "engage", "orbit", "orbit-hold", "fight", "gun-hold" };
    return act >= 0 && act <= kGunHold ? names[act] : "?";
}

struct Mind {
    bool init = false;
    Traits t;
    HOBJECT target = NULL;
    // sight: raw (what it would see now), acknowledged after the reaction time
    float rawSince = -1.f, lastRaw = -100.f, nextLook = 0.f, lastSeen = -100.f;
    bool raw = false, sees = false;
    // memory of the target
    LTVector known, knownVel;
    float knownAt = -100.f;
    int knownHow = kNever;
    float noiseCursor = -1.f;
    // search around the last known place
    bool searching = false;
    int searchLeft = 0;
    LTVector searchPoint;
    float searchUntil = 0.f, lookUntil = 0.f, nextLookAround = 0.f;
    LTVector lookAt;
    // attack turn (melee)
    bool slot = false;
    float slotSince = 0.f, slotCool = 0.f;
    float ringAngle = 0.f, nextRing = 0.f, ringRadius = 220.f;
    LTVector ringPoint;
    bool ringSet = false;
    // up on the box / container / walkway the target stands on, or on its way up (others count it)
    bool perch = false;
    // where a running target is about to be (Ahead), worked out now and then
    LTVector ahead;
    float aheadAt = -100.f;
    // footwork
    float side = 1.f, nextFlip = 0.f, backUntil = 0.f, nextHop = 0.f, nextFeint = 0.f, feintUntil = 0.f;
    float zig = 1.f, nextZig = 0.f, lastStab = -10.f, lastHitSeen = -10.f;
    // gunners: who hurt it
    HOBJECT attacker = NULL;
    float attackedAt = -100.f, nextScan = 0.f, nextSwitch = 0.f;
    float lastEvent = -100.f;
    int act = -1;
};
inline std::map<const CAIObject*, Mind>& Minds() { static std::map<const CAIObject*, Mind> minds; return minds; }
inline void Forget(const CAIObject* ai) { Minds().erase(ai); }

// What the hunting team (TAG) knows of one target: the last sighting any bot made, the last hint
struct Team {
    LTVector pos = LTVector(0.f, 0.f, 0.f), hunchPos = LTVector(0.f, 0.f, 0.f);
    float time = -100.f, hunchAt = -100.f, nextHunch = 0.f;
    float since = -100.f;   // when the current run of sightings began (a call goes out a moment after it)
};
inline std::map<HOBJECT, Team>& Teams() { static std::map<HOBJECT, Team> teams; return teams; }
// How a target moves (its velocity for the search, a running player's footsteps) and where its feet
// were over the last half minute (a bot that saw it turn a corner follows the way it went)
struct Track {
    LTVector pos, vel;
    float time = -1.f, nextStep = 0.f;
    std::vector<std::pair<float, LTVector>> feet;   // (time, feet), every 0.1 s
};
inline std::map<HOBJECT, Track>& Tracks() { static std::map<HOBJECT, Track> tracks; return tracks; }
// The target's feet at time t (from its history; its last known feet when t is past it)
inline bool FeetAt(HOBJECT h, float t, LTVector& out) {
    std::map<HOBJECT, Track>::iterator it = Tracks().find(h);
    if (it == Tracks().end() || it->second.feet.empty()) return false;
    const std::vector<std::pair<float, LTVector>>& f = it->second.feet;
    if (t >= f.back().first) { out = f.back().second; return true; }
    if (t < f.front().first) return false;
    size_t lo = 0, hi = f.size() - 1;
    while (hi - lo > 1) { const size_t mid = (lo + hi) / 2; (f[mid].first <= t ? lo : hi) = mid; }
    out = f[lo].second;
    return true;
}

// (native port) what a body bumps into, as the player's does: the world, world models and solid props
// (models with FLAG_SOLID: crates, barrels, vehicles placed as models); not characters (the bots are
// not solid to each other), nor anything as small as a grenade
inline bool BodyFilterFn(HOBJECT h, void*) {
    if (IsMainWorld(h)) return true;
    const uint32 type = GetObjectType(h);
    if (type == OT_WORLDMODEL) return true;
    if (type != OT_MODEL || IsCharacter(h)) return false;
    uint32 flags = 0;
    g_pCommonLT->GetObjectFlags(h, OFT_Flags, flags);
    if (!(flags & FLAG_SOLID)) return false;
    LTVector dims;
    g_pPhysicsLT->GetObjectDims(h, &dims);
    return dims.x >= 8.f || dims.z >= 8.f;
}

inline LTVector FeetOf(HOBJECT h) {
    LTVector p, d;
    g_pLTServer->GetObjectPos(h, &p);
    g_pPhysicsLT->GetObjectDims(h, &d);
    p.y -= d.y;
    return p;
}
inline bool Alive(HOBJECT h) {
    if (!h || !IsCharacter(h)) return false;
    CCharacter* c = dynamic_cast<CCharacter*>(g_pLTServer->HandleToObject(h));
    return c && !c->IsDead() && (!IsPlayer(h) || c->GetTeam() != TEAM_OBSERVER);
}
// a straight line through the world (walls, floors, world models; characters do not block)
inline bool Clear(const LTVector& from, const LTVector& to) {
    IntersectQuery query;
    IntersectInfo hit;
    query.m_From = from; query.m_To = to;
    query.m_Flags = INTERSECT_OBJECTS | IGNORE_NONSOLID | INTERSECT_HPOLY;
    query.m_FilterFn = BodyFilterFn;
    query.m_pUserData = NULL;
    return !g_pLTServer->IntersectSegment(&query, &hit);
}

// a target's motion; a running player is heard (CA: walking and crouching are silent)
inline void TrackOf(HOBJECT h, float now) {
    if (Tracks().size() > 64) Tracks().clear();
    Track& t = Tracks()[h];
    LTVector p;
    g_pLTServer->GetObjectPos(h, &p);
    if (t.time < 0.f || now < t.time || now - t.time > 1.f) {
        t.pos = p; t.vel = LTVector(0.f, 0.f, 0.f); t.time = now; t.feet.clear();
        return;
    }
    const float dt = now - t.time;
    if (dt < .1f) return;
    LTVector dims;
    g_pPhysicsLT->GetObjectDims(h, &dims);
    t.feet.push_back(std::make_pair(now, LTVector(p.x, p.y - dims.y, p.z)));
    if (t.feet.size() > 360) t.feet.erase(t.feet.begin(), t.feet.begin() + 60);
    const LTVector v = (p - t.pos) * (1.f / dt);
    t.vel = t.vel * .4f + v * .6f;
    t.pos = p; t.time = now;
    const float flat = std::sqrt(t.vel.x * t.vel.x + t.vel.z * t.vel.z);
    if (IsPlayer(h) && flat > 180.f && std::fabs(t.vel.y) < 150.f && now >= t.nextStep) {
        t.nextStep = now + .35f;
        NativeBotNoise::Add(h, p, now, flat > 330.f ? 700.f : 500.f, NativeBotNoise::kSteps);
    }
}

// the bot's own eyes: a field of view of about 140 degrees (anything within 220 is noticed), walls
inline bool Look(CAIObject* ai, Mind& m, HOBJECT target, float now) {
    // (development: CA_BOT_XRAY=1 under the autotest - the navigation tests measure the way, not the senses)
    static const bool xray = std::getenv("CA_BOT_XRAY") && std::getenv("CA_AUTOTEST_OUT");
    if (xray) return m.raw = true;
    if (now < m.nextLook) return m.raw;
    m.nextLook = now + .15f;
    LTVector tp, td;
    g_pLTServer->GetObjectPos(target, &tp);
    g_pPhysicsLT->GetObjectDims(target, &td);
    const LTVector eye = ai->GetEyePosition();
    LTVector to = tp - eye;
    const float dist = to.Mag();
    bool ok = dist < 4000.f;
    if (ok && dist > 220.f) {
        LTRotation rot;
        g_pLTServer->GetObjectRotation(ai->m_hObject, &rot);
        LTVector f = rot.Forward();
        f.y = 0.f; to.y = 0.f;
        if (f.MagSqr() > .0001f && to.MagSqr() > .0001f) { f.Normalize(); to.Normalize(); ok = f.Dot(to) > .34f; }
    }
    if (ok) ok = Clear(eye, tp + LTVector(0.f, td.y * .6f, 0.f)) || Clear(eye, tp);
    m.raw = ok;
    return ok;
}

inline void Know(Mind& m, const LTVector& feet, const LTVector& vel, float when, int how) {
    m.known = feet; m.knownVel = vel; m.knownAt = when; m.knownHow = how;
    m.searching = false;
}
inline void Event(CAIObject* ai, Mind& m, const char* what) {
    Log("bot=%d %s (knows %s %.1f s ago, at %.0f %.0f %.0f)", ai->GetBotID(), what, HowName(m.knownHow),
        g_pLTServer->GetTime() - m.knownAt, m.known.x, m.known.y, m.known.z);
}
inline void Retarget(CAIObject* ai, Mind& m, HOBJECT target) {
    if (m.target == target) return;
    m.target = target;
    m.rawSince = -1.f; m.lastRaw = -100.f; m.raw = false; m.sees = false; m.nextLook = 0.f;
    m.knownAt = -100.f; m.knownHow = kNever; m.searching = false; m.slot = false;
    m.ringSet = false;
}

// CAIHuman::HandleDamage: who hurt it
inline void Damaged(CAIObject* ai, HOBJECT damager) {
    if (!ai || !damager || damager == ai->m_hObject || !IsCharacter(damager)) return;
    if (!(NativeTagEnabled() || NativeBotOmaEnabled()) || !ai->IsBotMode()) return;
    Mind& m = Minds()[ai];
    const float now = g_pLTServer->GetTime();
    m.attacker = damager;
    m.attackedAt = now;
    if (damager == m.target) {
        Know(m, FeetOf(damager), Tracks()[damager].vel, now, kHurt);
        // startled: it acts on the next sight at once
        if (m.rawSince >= 0.f) m.rawSince = std::min(m.rawSince, now - m.t.reaction);
    }
}

// ---- attack turns -----------------------------------------------------------------------------------
inline int Turns(int bots) {
    const int base[3] = { 2, 3, 4 };
    return std::max(1, std::min(bots, base[Level()]));
}
// holders and hunters of a target other than this bot
inline void Count(const CAIObject* self, HOBJECT target, int& holders, int& hunters) {
    holders = hunters = 0;
    for (std::map<const CAIObject*, Mind>::iterator it = Minds().begin(); it != Minds().end(); ++it) {
        if (it->first == self || it->second.target != target) continue;
        CAIObject* other = const_cast<CAIObject*>(it->first);
        if (other->IsDead()) continue;
        ++hunters;
        if (it->second.slot) ++holders;
    }
}
inline void Release(CAIObject* ai, Mind& m, float now, const char* why) {
    if (!m.slot) return;
    m.slot = false;
    m.slotCool = now + 1.2f + 1.6f * Rand01();
    Log("bot=%d gives its turn away (%s) after %.1f s", ai->GetBotID(), why, now - m.slotSince);
}
inline void Turn(CAIObject* ai, Mind& m, float dist, bool climbing, float now) {
    const NativeBotMelee::State& st = NativeBotMelee::States()[ai];
    if (m.slot) {
        const float longest = 4.5f + 4.f * m.t.aggression;
        // (native port) on its way up to a target on a box or a container: no hit to be had yet, its
        // time for one starts when it is up there (it keeps its turn instead of going back down)
        if (climbing) m.slotSince = std::max(m.slotSince, now - 1.5f);
        if (dist > 750.f) Release(ai, m, now, "too far");
        else if (now - m.slotSince > longest && now - st.lastHit > 2.5f) Release(ai, m, now, "no hit");
        return;
    }
    if (now < m.slotCool || dist > 650.f) return;
    int holders, hunters;
    Count(ai, m.target, holders, hunters);
    if (holders >= Turns(hunters + 1)) return;
    // the last free turn goes to the nearest waiting bot that sees the target
    if (holders + 1 >= Turns(hunters + 1)) {
        LTVector tfeet = FeetOf(m.target);
        for (std::map<const CAIObject*, Mind>::iterator it = Minds().begin(); it != Minds().end(); ++it) {
            const Mind& o = it->second;
            if (it->first == ai || o.target != m.target || o.slot || !o.sees || now < o.slotCool) continue;
            CAIObject* other = const_cast<CAIObject*>(it->first);
            if (other->IsDead()) continue;
            if (FlatDist(other->GetPosition(), tfeet) + 80.f < dist) return;
        }
    }
    m.slot = true;
    m.slotSince = now;
    Log("bot=%d takes its turn at %.0f (%d of %d pressing)", ai->GetBotID(), dist, holders + 1, Turns(hunters + 1));
}

// a floor under (x, z) (p.y becomes its height) and, when `sight`, an open line from the target's chest
// to that point's chest
inline bool RingPointOk(const LTVector& tfeet, LTVector& p, float height, bool sight = true) {
    IntersectQuery query;
    IntersectInfo hit;
    // (down to the floor around a container or a box the target stands on: they wait below it)
    query.m_From = LTVector(p.x, tfeet.y + 60.f, p.z); query.m_To = LTVector(p.x, tfeet.y - 400.f, p.z);
    query.m_Flags = INTERSECT_OBJECTS | IGNORE_NONSOLID | INTERSECT_HPOLY;
    query.m_FilterFn = BodyFilterFn;
    query.m_pUserData = NULL;
    if (!g_pLTServer->IntersectSegment(&query, &hit) || hit.m_Plane.m_Normal.y < .65f) return false;
    p.y = hit.m_Point.y;
    return !sight || Clear(LTVector(tfeet.x, tfeet.y + height, tfeet.z), LTVector(p.x, p.y + height, p.z));
}
// The point of the ring this bot waits on: its own bearing, away from the others' bearings. (native
// port) `run`: the way a running target runs (unit, flat; zero when it does not): the bearing drifts to
// the side ahead of it on the bot's side, so the waiting bots get in front of it, not in its wake.
inline LTVector RingPoint(CAIObject* ai, Mind& m, const LTVector& tfeet, const LTVector& feet, float height, float now,
                          const LTVector& run = LTVector(0.f, 0.f, 0.f)) {
    if (!m.ringSet || now >= m.nextRing) {
        m.nextRing = now + .4f;
        const float bearing = std::atan2(feet.z - tfeet.z, feet.x - tfeet.x);
        if (!m.ringSet) { m.ringAngle = bearing; m.ringRadius = 170.f + 130.f * (1.f - m.t.aggression); m.ringSet = true; }
        // drift with the footwork side, keep away from the bearings of the other bots near the target
        float push = .25f * m.side * m.t.footwork;
        for (std::map<const CAIObject*, Mind>::iterator it = Minds().begin(); it != Minds().end(); ++it) {
            if (it->first == ai || it->second.target != m.target) continue;
            CAIObject* other = const_cast<CAIObject*>(it->first);
            if (other->IsDead()) continue;
            const LTVector op = other->GetPosition();
            if (FlatDist(op, tfeet) > 500.f) continue;
            float diff = std::atan2(op.z - tfeet.z, op.x - tfeet.x) - m.ringAngle;
            while (diff > 3.14159265f) diff -= 6.2831853f;
            while (diff < -3.14159265f) diff += 6.2831853f;
            if (std::fabs(diff) < .9f) push -= (diff >= 0.f ? 1.f : -1.f) * (.9f - std::fabs(diff)) * .6f;
        }
        if (run.MagSqr() > .5f) {
            const float heading = std::atan2(run.z, run.x);
            float rel = m.ringAngle - heading;
            while (rel > 3.14159265f) rel -= 6.2831853f;
            while (rel < -3.14159265f) rel += 6.2831853f;
            const float want = (rel >= 0.f ? 1.f : -1.f) * (.7f + .5f * (1.f - m.t.aggression));   // 40..70 degrees off its way
            push += std::max(-.6f, std::min(.6f, want - rel));
        }
        m.ringAngle += std::max(-.6f, std::min(.6f, push));
        // a point with a floor that sees the target; else turn round the ring, else come nearer
        // points that see the target first, then any with a floor (behind a crate, round a corner)
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < 4; ++i) {
                const float angle = m.ringAngle + (i == 0 ? 0.f : (i & 1 ? .55f : -.55f) * ((i + 1) / 2));
                LTVector p(tfeet.x + std::cos(angle) * m.ringRadius, tfeet.y, tfeet.z + std::sin(angle) * m.ringRadius);
                if (RingPointOk(tfeet, p, height, pass == 0)) { m.ringAngle = angle; m.ringPoint = p; return p; }
            }
        m.ringRadius = std::max(120.f, m.ringRadius * .8f);
        // none of them: a step back from the target where it stands (never left at its side)
        LTVector away(feet.x - tfeet.x, 0.f, feet.z - tfeet.z);
        const float d = away.Mag();
        m.ringPoint = d > 1.f && d < 150.f ? feet + away * ((150.f - d) / d) : feet;
    }
    return m.ringPoint;
}

// (native port) Where a running target is about to be: its feet `lead` seconds ahead the way it runs,
// when that point has a floor on its level in its sight (else where it is). Worked out every 0.2 s.
inline LTVector Ahead(Mind& m, const LTVector& tfeet, const LTVector& vel, float lead, float height, float now) {
    if (now - m.aheadAt < .2f) return m.ahead;
    m.aheadAt = now;
    m.ahead = tfeet;
    // (a wall or a ledge ahead of it: a shorter look ahead)
    for (float f = 1.f; f > .2f; f -= .35f) {
        LTVector p(tfeet.x + vel.x * lead * f, tfeet.y, tfeet.z + vel.z * lead * f);
        if (RingPointOk(tfeet, p, height) && std::fabs(p.y - tfeet.y) < 24.f) { m.ahead = p; break; }
    }
    return m.ahead;
}
// (native port) Others of this target up on its box / container with it, or on their way up there
inline int PerchCount(const CAIObject* self, HOBJECT target) {
    int n = 0;
    for (std::map<const CAIObject*, Mind>::iterator it = Minds().begin(); it != Minds().end(); ++it) {
        if (it->first == self || it->second.target != target) continue;
        if (const_cast<CAIObject*>(it->first)->IsDead()) continue;
        if (it->second.perch || it->second.slot) ++n;
    }
    return n;
}

// Which way round the target this bot should go to keep away from the bearings of the other bots
// close to it (within `within` of the target): > 0 to a larger bearing, < 0 to a smaller one, 0 alone.
inline float Spread(CAIObject* ai, const Mind& m, const LTVector& tfeet, const LTVector& feet, float within) {
    const float mine = std::atan2(feet.z - tfeet.z, feet.x - tfeet.x);
    float push = 0.f;
    for (std::map<const CAIObject*, Mind>::iterator it = Minds().begin(); it != Minds().end(); ++it) {
        if (it->first == ai || it->second.target != m.target) continue;
        CAIObject* other = const_cast<CAIObject*>(it->first);
        if (other->IsDead()) continue;
        const LTVector op = other->GetPosition();
        if (FlatDist(op, tfeet) > within) continue;
        float diff = std::atan2(op.z - tfeet.z, op.x - tfeet.x) - mine;
        while (diff > 3.14159265f) diff -= 6.2831853f;
        while (diff < -3.14159265f) diff += 6.2831853f;
        if (std::fabs(diff) < 1.1f) push -= (diff >= 0.f ? 1.f : -1.f) * (1.1f - std::fabs(diff));
    }
    return push;
}

// ---- the decision ---------------------------------------------------------------------------------
struct Intent {
    int act = kRoam;
    bool sees = false;
    LTVector targetPos;         // the target's object position to face / aim at (perceived)
    bool haveGoal = false;
    LTVector goal;              // feet position to go to (the navigation finds the way)
    bool face = false;          // face the target (else the way it moves)
    bool stepOn = false;        // footwork: a short step this way (unit, flat), no route
    LTVector step;
    LTVector zig;               // on a straight run in: a lateral offset to steer with
    bool hop = false;
    float speedScale = 1.f;
    float chaseDist = -1.f;     // for the sprint (native_bot_speed.h)
    // follow the target's own way (its footprints and jumps, native_bot_navigation.h TrailRoute) up to
    // this time: now while it sees the target, a moment past its last sighting when it lost it
    float trailUntil = -1.f;
    HOBJECT trailOf = NULL;
    const char* note = "";
};

// The navigation's step on the footwork side was blocked (a wall, a ledge): the other side next time
inline void StepBlocked(CAIObject* ai) {
    std::map<const CAIObject*, Mind>::iterator it = Minds().find(ai);
    if (it == Minds().end()) return;
    it->second.side = -it->second.side;
    it->second.zig = -it->second.zig;
    it->second.nextFlip = g_pLTServer->GetTime() + .3f;
    it->second.backUntil = 0.f;
}

// The navigation cannot get to its point of the ring: farther round the ring, a little nearer
inline void RingBlocked(CAIObject* ai) {
    std::map<const CAIObject*, Mind>::iterator it = Minds().find(ai);
    if (it == Minds().end()) return;
    Mind& m = it->second;
    m.ringAngle += 1.05f * m.side;
    m.ringRadius = std::max(120.f, m.ringRadius * .85f);
    m.nextRing = 0.f;
}
// The navigation cannot get to the target it presses (a roof, a box it cannot climb): another may try
inline void Unreachable(CAIObject* ai) {
    std::map<const CAIObject*, Mind>::iterator it = Minds().find(ai);
    if (it == Minds().end() || !it->second.slot) return;
    const float now = g_pLTServer->GetTime();
    Release(ai, it->second, now, "cannot reach");
    it->second.slotCool = now + 4.f;
}

// OMA: a visible enemy other than the current target (nearest three, a sight line each), or NULL
inline HOBJECT ScanEnemies(CAIObject* ai, Mind& m, float now) {
    if (now < m.nextScan) return NULL;
    m.nextScan = now + .5f;
    const LTVector pos = ai->GetPosition();
    std::vector<std::pair<float, HOBJECT>> candidates;
    for (CPlayerObj* player : CPlayerObj::GetPlayerObjList())
        if (player && player->m_hObject != m.target && Alive(player->m_hObject)) {
            LTVector p; g_pLTServer->GetObjectPos(player->m_hObject, &p);
            candidates.push_back(std::make_pair((p - pos).MagSqr(), player->m_hObject));
        }
    for (CAIObject* other : CAIObject::GetAIList())
        if (other != ai && other->m_hObject != m.target && !other->IsDead() && other->IsBotMode())
            candidates.push_back(std::make_pair((other->GetPosition() - pos).MagSqr(), other->m_hObject));
    std::sort(candidates.begin(), candidates.end());
    LTRotation rot;
    g_pLTServer->GetObjectRotation(ai->m_hObject, &rot);
    LTVector f = rot.Forward(); f.y = 0.f;
    if (f.MagSqr() > .0001f) f.Normalize();
    for (size_t i = 0; i < candidates.size() && i < 3; ++i) {
        if (candidates[i].first > 3000.f * 3000.f) break;
        LTVector p; g_pLTServer->GetObjectPos(candidates[i].second, &p);
        LTVector to = p - pos; to.y = 0.f;
        if (candidates[i].first > 220.f * 220.f && to.MagSqr() > .0001f) { to.Normalize(); if (f.Dot(to) < .34f) continue; }
        if (Clear(ai->GetEyePosition(), p)) return candidates[i].second;
    }
    return NULL;
}

// One update of a local bot's mind. target: the navigation's pick (the AI's own target, else the
// nearest enemy) or NULL; pos / feet: the bot's object and feet positions; melee: it fights with the
// knife; range: its weapon's attack range. Returns the target it goes after (NULL: none) and fills in.
inline CCharacter* Think(CAIHuman* ai, CCharacter* target, const LTVector& pos, const LTVector& feet, const LTVector& dims,
                         bool melee, float range, float now, Intent& in) {
    Mind& m = Minds()[ai];
    // (development, once per run under the autotest) the solid props the bodies now bump into
    static bool listed = false;
    if (!listed && Logging()) {
        listed = true;
        int count = 0;
        for (HOBJECT h = g_pLTServer->GetNextObject(LTNULL); h; h = g_pLTServer->GetNextObject(h)) {
            if (IsMainWorld(h) || GetObjectType(h) != OT_MODEL || !BodyFilterFn(h, NULL)) continue;
            LTVector p, d;
            g_pLTServer->GetObjectPos(h, &p);
            g_pPhysicsLT->GetObjectDims(h, &d);
            char cls[64] = "?";
            g_pLTServer->GetClassName(g_pLTServer->GetObjectClass(h), cls, sizeof(cls));
            if (count++ < 40) Log("solid prop %s at (%.0f %.0f %.0f) half size (%.0f %.0f %.0f)", cls, p.x, p.y, p.z, d.x, d.y, d.z);
        }
        Log("%d solid props in the world", count);
        // (CA_BOT_DUMP_OBJECTS=1: every object bigger than a crate but the characters, for what the
        // player bumps into and the bodies do not)
        if (std::getenv("CA_BOT_DUMP_OBJECTS")) {
            for (HOBJECT h = g_pLTServer->GetNextObject(LTNULL); h; h = g_pLTServer->GetNextObject(h)) {
                if (IsMainWorld(h) || IsCharacter(h)) continue;
                LTVector p, d;
                g_pLTServer->GetObjectPos(h, &p);
                g_pPhysicsLT->GetObjectDims(h, &d);
                if (d.x < 12.f && d.z < 12.f) continue;
                uint32 f1 = 0, f2 = 0, uf = 0;
                g_pCommonLT->GetObjectFlags(h, OFT_Flags, f1);
                g_pCommonLT->GetObjectFlags(h, OFT_Flags2, f2);
                g_pCommonLT->GetObjectFlags(h, OFT_User, uf);
                char cls[64] = "?", name[64] = "";
                g_pLTServer->GetClassName(g_pLTServer->GetObjectClass(h), cls, sizeof(cls));
                g_pLTServer->GetObjectName(h, name, sizeof(name));
                Log("object %s '%s' type %u at (%.0f %.0f %.0f) half (%.0f %.0f %.0f) flags 0x%08x flags2 0x%08x user 0x%08x",
                    cls, name, GetObjectType(h), p.x, p.y, p.z, d.x, d.y, d.z, f1, f2, uf);
            }
        }
    }
    if (!m.init) {
        m.init = true;
        m.t = TraitsOf(ai->GetBotID());
        m.side = (ai->GetBotID() & 1) ? 1.f : -1.f;
        m.noiseCursor = now;
        Log("bot=%d temper: reaction %.2f s, aggression %.2f, footwork %.2f, jumps %.2f/s, radio %.2f s (level %d)",
            ai->GetBotID(), m.t.reaction, m.t.aggression, m.t.footwork, m.t.jumpiness, m.t.radio, Level());
    }
    if (m.lastEvent > now + 1.f) { m = Mind(); m.init = true; m.t = TraitsOf(ai->GetBotID()); }   // a new world
    const bool oma = NativeBotOmaEnabled() && !NativeTagEnabled();

    // OMA: whoever shot it a moment ago, or an enemy in plain sight while its target is not
    if (oma && now >= m.nextSwitch) {
        HOBJECT other = NULL;
        if (m.attacker && m.attacker != (target ? target->m_hObject : NULL) && now - m.attackedAt < 1.5f && Alive(m.attacker)
            && (!m.sees || (FeetOf(m.attacker) - feet).MagSqr() < (target ? (FeetOf(target->m_hObject) - feet).MagSqr() : 1e30f)))
            other = m.attacker;
        else if (!m.sees && now - m.knownAt > 2.5f)
            other = ScanEnemies(ai, m, now);
        if (other) {
            m.nextSwitch = now + 1.5f;
            ai->Target(other);
            target = dynamic_cast<CCharacter*>(g_pLTServer->HandleToObject(other));
            Retarget(ai, m, other);
            Know(m, FeetOf(other), LTVector(0.f, 0.f, 0.f), now, other == m.attacker ? kHurt : kSeen);
            m.rawSince = now - m.t.reaction;   // it already looks that way / was startled
            Event(ai, m, other == m.attacker ? "turns on its attacker" : "turns on an enemy in sight");
        }
    }
    if (!target) { Retarget(ai, m, NULL); in.act = kRoam; in.note = "roam"; m.act = in.act; return NULL; }
    if (m.target != target->m_hObject) Retarget(ai, m, target->m_hObject);
    const HOBJECT th = target->m_hObject;
    TrackOf(th, now);
    const Track& track = Tracks()[th];

    LTVector tpos, tdims;
    g_pLTServer->GetObjectPos(th, &tpos);
    g_pPhysicsLT->GetObjectDims(th, &tdims);
    const LTVector tfeet(tpos.x, tpos.y - tdims.y, tpos.z);

    // sight: what it sees now (its eyes or the shipped AI's senses), acted on after its reaction time;
    // a short break in the line (a pillar, a body) does not make it lose the target
    const bool shipped = ai->HasTarget() && ai->GetTarget()->GetObject() == th && ai->GetTarget()->IsVisibleFromEye();
    const bool raw = Look(ai, m, th, now) || shipped;
    if (raw) {
        if (m.rawSince < 0.f || now - m.lastRaw > .35f) m.rawSince = now;
        m.lastRaw = now;
    }
    const bool acknowledged = raw && now - m.rawSince >= m.t.reaction;
    const bool wasSeeing = m.sees;
    m.sees = acknowledged || (m.sees && now - m.lastRaw < .3f);
    if (m.sees) {
        if (!wasSeeing) {
            // a new sighting: the first shots are hurried (the shipped accuracy modifier: from about a
            // fifth of the bot's accuracy back to all of it)
            if (!melee && now - m.lastSeen > 1.5f) ai->SetAccuracyModifier(-.8f + .15f * Level(), .5f + 2.f * m.t.reaction);
        }
        const int before = m.knownHow;
        const float age = now - m.knownAt;
        Know(m, tfeet, track.vel, now, kSeen);
        if (!wasSeeing) {
            m.lastEvent = now;
            Log("bot=%d sees its target at %.0f (it knew: %s %.1f s ago)", ai->GetBotID(), FlatDist(tfeet, feet), HowName(before), age);
        }
        m.lastSeen = now;
    } else if (wasSeeing) {
        m.lastEvent = now;
        Event(ai, m, "lost sight");
    }

    // hearing: shots within their radius, running steps nearby (a little off with the distance)
    for (const NativeBotNoise::Noise& n : NativeBotNoise::List()) {
        if (n.time <= m.noiseCursor || n.time > now || n.source == ai->m_hObject) continue;
        const float d = (n.pos - pos).Mag();
        if (d > n.radius || n.source != th || m.sees || n.time <= m.knownAt) continue;
        const float off = d * .06f * Rand01(), angle = 6.2831853f * Rand01();
        Know(m, tfeet + LTVector(std::cos(angle) * off, 0.f, std::sin(angle) * off), track.vel, n.time, kHeard);
        if (now - m.lastEvent > 1.f) { m.lastEvent = now; Event(ai, m, n.kind == NativeBotNoise::kShot ? "hears a shot" : "hears steps"); }
    }
    m.noiseCursor = now;

    // TAG: the team shares its sightings (each bot hears it on the radio after a moment); after a long
    // silence a hint of the player's area
    if (NativeTagEnabled()) {
        if (Teams().size() > 16) Teams().clear();
        const float quiet[3] = { 13.f, 10.f, 7.f };
        std::map<HOBJECT, Team>::iterator found = Teams().find(th);
        if (found == Teams().end() || found->second.time > now + 1.f) {
            // a new hunt: the first hint of the player's area a few seconds in (the bots spread first)
            Team fresh;
            fresh.nextHunch = now + 4.f;
            Teams()[th] = fresh;
        }
        Team& team = Teams()[th];
        if (m.sees) {
            if (now - team.time > 1.f) team.since = now;
            team.pos = tfeet; team.time = now;
        } else if (team.time > m.knownAt + .5f && now - team.since >= m.t.radio) {
            // a team mate sees him: the call reaches this bot a moment after the sighting began, then
            // keeps it up to date while the sighting lasts
            Know(m, team.pos, LTVector(0.f, 0.f, 0.f), team.time, kTeam);
            if (now - m.lastEvent > 1.f) { m.lastEvent = now; Event(ai, m, "hears a team mate's call"); }
        }
        if (now >= team.nextHunch && now - team.time > quiet[Level()]) {
            // where the player stood a few seconds ago (a place one can walk to, near him, not on him)
            const float ago = 2.5f + 2.5f * Rand01();
            if (!FeetAt(th, now - ago, team.hunchPos)) team.hunchPos = tfeet;
            team.hunchAt = now;
            team.nextHunch = now + quiet[Level()];
            Log("team hint of the player's area (%.0f off, where he was %.1f s ago)", FlatDist(team.hunchPos, tfeet), ago);
        }
        if (!m.sees && team.hunchAt > m.knownAt && now - team.hunchAt >= m.t.radio)
            Know(m, team.hunchPos, LTVector(0.f, 0.f, 0.f), team.hunchAt, kHunch);
    }

    in.sees = m.sees;
    in.targetPos = tpos;
    in.trailOf = th;
    if (m.sees) in.trailUntil = now;
    if (melee && m.sees && FlatDist(tpos, pos) < 250.f) in.targetPos = NativeBotMelee::Perceived(ai, th, tpos);
    const float dist = FlatDist(m.sees ? tfeet : m.known, feet);
    const float dy = std::fabs((m.sees ? tfeet.y : m.known.y) - feet.y);

    // the footwork's side flips now and then
    if (now >= m.nextFlip) {
        m.nextFlip = now + .45f + (1.2f - .7f * m.t.footwork) * Rand01();
        if (Rand01() < .65f) m.side = -m.side;
    }
    if (now >= m.nextZig) { m.nextZig = now + .35f + .35f * Rand01(); m.zig = -m.zig; }
    const LTVector to = dist > 1.f ? LTVector((m.sees ? tfeet.x : m.known.x) - feet.x, 0.f, (m.sees ? tfeet.z : m.known.z) - feet.z) * (1.f / dist)
                                   : LTVector(1.f, 0.f, 0.f);
    const LTVector perp(-to.z, 0.f, to.x);

    // (native port) how fast the target runs (flat): a running one is led and cut off
    const LTVector tvel = Tracks()[th].vel;
    const float tspeed = std::sqrt(tvel.x * tvel.x + tvel.z * tvel.z);
    m.perch = false;
    if (m.sees) {
        m.searching = false;
        if (melee) {
            const float reach = range > 1.f ? range * .8f : 60.f;
            const float hold = 40.f + dims.x;
            const bool level = dy < 36.f;
            Turn(ai, m, dist, !level && dist < 500.f, now);
            const bool backing = now < m.backUntil && dist < 170.f;   // (its step back after a stab goes on)
            const float out = m.act == kFight ? 30.f : 6.f;   // (a fight it is in ends a little farther out)
            if (m.slot && level && ((dist < hold + out && (tpos - pos).Mag() < reach + out) || backing)) {
                // within reach: circle, side-step, back off after a stab, hop now and then
                in.act = kFight;
                in.face = true;
                const NativeBotMelee::State& st = NativeBotMelee::States()[ai];
                if (st.attackAt > m.lastStab) {
                    m.lastStab = st.attackAt;
                    if (Rand01() > m.t.aggression * .8f) m.backUntil = st.attackAt + .65f + .2f + .3f * Rand01();
                }
                // (the side away from another bot at the target: they come at it from different sides)
                const float spread = Spread(ai, m, tfeet, feet, 160.f);
                if (std::fabs(spread) > .15f) m.side = spread > 0.f ? -1.f : 1.f;   // (+perp turns to a smaller bearing)
                const float radial = dist > hold - 4.f ? .6f : dist < hold - 22.f ? -.7f : 0.f;
                LTVector step = now < m.backUntil ? -to : perp * m.side + to * radial;
                if (step.MagSqr() > .0001f) {
                    step.Normalize();
                    in.step = step; in.stepOn = m.t.footwork > .15f;
                    in.speedScale = now < m.backUntil ? .8f : .55f + .35f * m.t.footwork;
                }
                in.note = now < m.backUntil ? "hold:back" : "hold:dance";
            } else if (m.slot) {
                // its turn: in, on a zig-zag when the way is straight
                in.act = kEngage;
                in.haveGoal = true; in.goal = tfeet;
                in.face = false;
                in.chaseDist = dist;
                m.perch = !level;
                // (native port) a target running away: at where it is about to be (the farther, the more
                // ahead), not at its back where an equal runner never catches up
                if (tspeed > 150.f && dist > 140.f && level)
                    in.goal = Ahead(m, tfeet, tvel, std::min(.9f, dist / 320.f), dims.y, now);
                if (dist > 80.f && dist < 340.f && level) {
                    in.zig = perp * (m.zig * (25.f + 45.f * m.t.footwork));
                    // another bot already on this side: in from another side (a flank), to its reach
                    const float spread = Spread(ai, m, tfeet, feet, 200.f);
                    if (std::fabs(spread) > .2f) {
                        const float angle = std::atan2(feet.z - tfeet.z, feet.x - tfeet.x) + std::max(-1.f, std::min(1.f, spread)) * .9f;
                        in.goal = tfeet + LTVector(std::cos(angle), 0.f, std::sin(angle)) * (hold - 10.f);
                        in.zig = LTVector(0.f, 0.f, 0.f);
                    }
                }
                in.note = "chase:engage";
            } else {
                // waiting for its turn: on its point of the ring, facing the target, strafing, a feint now and then
                // (native port) round where a running target is about to be: they cut it off ahead
                const bool running = tspeed > 180.f && level;
                const LTVector center = running ? Ahead(m, tfeet, tvel, .8f, dims.y, now) : tfeet;
                const LTVector ring = RingPoint(ai, m, center, feet, dims.y, now,
                                                running ? LTVector(tvel.x / tspeed, 0.f, tvel.z / tspeed) : LTVector(0.f, 0.f, 0.f));
                const float off = FlatDist(ring, feet);
                // (native port) the target up on a box, a container, a walkway (the ring's floor is lower):
                // up after it as a player would and wait on its level near it; when enough are up there or
                // on their way, the rest wait at the foot (where it has to come down)
                const bool perched = ring.y < tfeet.y - 36.f;
                const int room = 3 + 2 * Level();
                in.face = true;
                if (perched && (level ? dist > 110.f : PerchCount(ai, m.target) < room)) {
                    m.perch = true;
                    in.act = kEngage;
                    in.haveGoal = true; in.goal = tfeet;
                    in.face = dist < 200.f;
                    in.chaseDist = dist;
                    in.note = level ? "orbit:perch" : "orbit:climb";
                } else if (perched && level) {
                    m.perch = true;
                    in.act = kOrbitHold;
                    if (now >= m.nextFeint) {
                        m.nextFeint = now + 2.f + 3.f * Rand01() - 1.f * m.t.aggression;
                        if (Rand01() < .5f + .4f * m.t.aggression) m.feintUntil = now + .3f + .2f * Rand01();
                    }
                    LTVector step = now < m.feintUntil ? to : perp * m.side;
                    if (dist < 70.f && now >= m.feintUntil) step += -to * .6f;
                    step.y = 0.f;
                    if (step.MagSqr() > .0001f) { step.Normalize(); in.step = step; in.stepOn = true; }
                    in.speedScale = now < m.feintUntil ? .9f : .35f + .3f * m.t.footwork;
                    in.note = now < m.feintUntil ? "hold:feint" : "hold:perch";
                } else if (off > (m.act == kOrbitHold ? 90.f : 56.f) && !(now < m.feintUntil)) {
                    in.act = kOrbit;
                    in.haveGoal = true; in.goal = ring;
                    in.speedScale = off > 200.f ? 1.f : .75f;
                    in.face = off < 160.f;   // (far off its point: it runs there facing the way, a player would)
                    in.note = "orbit:route";
                } else {
                    in.act = kOrbitHold;
                    if (now >= m.nextFeint) {
                        m.nextFeint = now + 2.f + 3.f * Rand01() - 1.f * m.t.aggression;
                        if (Rand01() < .5f + .4f * m.t.aggression) m.feintUntil = now + .3f + .2f * Rand01();
                    }
                    LTVector step = now < m.feintUntil ? to : perp * m.side;
                    if (off > 30.f && now >= m.feintUntil) step += (ring - feet) * (1.f / off);
                    step.y = 0.f;
                    if (step.MagSqr() > .0001f) { step.Normalize(); in.step = step; in.stepOn = true; }
                    in.speedScale = now < m.feintUntil ? .9f : .35f + .3f * m.t.footwork;
                    in.note = now < m.feintUntil ? "hold:feint" : "hold:orbit";
                }
            }
        } else {
            // gunners: hold at a distance of their own and strafe; else in toward the target, shooting
            const float hold = std::max(250.f, std::min(range * .6f, 650.f)) * (1.15f - .3f * m.t.aggression);
            if (dist < hold * (m.act == kGunHold ? 1.15f : 1.f)) {   // (it leaves its spot a little later than it took it)
                in.act = kGunHold;
                in.face = true;
                LTVector step = perp * m.side;
                if (dist < hold * .45f) step += -to * .7f;   // too close for a gun: back off a little
                step.Normalize();
                in.step = step;
                // strafes of half a second to a second and a half, pauses between them (steadier aim)
                if (now >= m.nextFeint) {
                    m.feintUntil = now + .5f + 1.f * m.t.footwork;
                    m.nextFeint = m.feintUntil + .3f + 1.2f * (1.f - m.t.footwork) * Rand01();
                }
                in.stepOn = m.t.footwork > .25f && now < m.feintUntil;
                in.speedScale = .8f;
                in.note = "hold:strafe";
            } else {
                in.act = kEngage;
                in.haveGoal = true; in.goal = tfeet;
                in.face = dist < range;
                in.chaseDist = dist;
                in.note = "chase:engage";
            }
        }
        // a hop now and then (hoppers more): on the way in and in a fight
        if (now >= m.nextHop) {
            m.nextHop = now + .5f;
            if ((in.act == kEngage && dist < 360.f) || in.act == kFight || in.act == kGunHold)
                in.hop = Rand01() < m.t.jumpiness * .5f;
        }
    } else {
        if (m.slot && now - m.lastSeen > 2.5f) Release(ai, m, now, "lost sight");
        const float age = now - m.knownAt;
        const float memory = 9.f + 3.f * Level();
        if (m.knownHow != kNever && age < memory && !m.searching) {
            // where it last knew the target to be (a little ahead of where it was going)
            in.act = kHunt;
            in.haveGoal = true;
            in.goal = m.known;
            // it saw where the target went: after it along that way for a moment (a player running
            // round a corner is followed round it), then the search
            const float pursue[3] = { 1.5f, 2.5f, 3.5f };
            LTVector went;
            if (m.knownHow == kSeen && m.lastSeen > now - memory && FeetAt(th, std::min(now, m.lastSeen + pursue[Level()]), went)) {
                in.goal = went;
                in.trailUntil = std::min(now, m.lastSeen + pursue[Level()]);
            } else if (m.knownHow == kHeard || m.knownHow == kHurt) {
                const float lead = std::min(1.2f, age);
                LTVector ahead = m.known + LTVector(m.knownVel.x, 0.f, m.knownVel.z) * lead;
                if (FlatDist(ahead, m.known) > 300.f) ahead = m.known + (ahead - m.known) * (300.f / FlatDist(ahead, m.known));
                in.goal = ahead;
            }
            in.chaseDist = dist;
            in.note = m.knownHow == kHunch ? "chase:hint" : m.knownHow == kTeam ? "chase:team" : "chase:lastknown";
            // (native port) on that place's level: a place up on a box is not reached from below it
            if (FlatDist(in.goal, feet) < 72.f && std::fabs(in.goal.y - feet.y) < 36.f) {
                // there and nothing: search around
                m.known = in.goal;
                m.searching = true;
                m.searchLeft = 2 + (int)(2.f * Rand01());
                m.searchUntil = now;
                m.searchPoint = feet;
                Event(ai, m, "searches");
            }
        }
        if (m.searching) {
            if (now >= m.searchUntil || FlatDist(m.searchPoint, feet) < 56.f) {
                if (m.searchLeft-- <= 0 || age > memory + 10.f) { m.searching = false; m.knownHow = kNever; }
                else {
                    const float angle = 6.2831853f * Rand01(), r = 180.f + 220.f * Rand01();
                    LTVector heading(m.knownVel.x, 0.f, m.knownVel.z);
                    if (heading.MagSqr() > 400.f && Rand01() < .6f) heading.Normalize(); else heading = LTVector(std::cos(angle), 0.f, std::sin(angle));
                    m.searchPoint = m.known + heading * r;
                    m.searchUntil = now + 3.5f + 2.f * Rand01();
                    m.lookUntil = 0.f;
                }
            }
            if (m.searching) {
                in.act = kSearch;
                in.haveGoal = true; in.goal = m.searchPoint;
                in.speedScale = .75f + .25f * m.t.aggression;
                in.note = "search:route";
            }
        }
        if (!m.searching && !(m.knownHow != kNever && age < memory)) {
            in.act = kRoam;
            in.note = "roam";
        }
    }
    if (in.act != m.act && (in.act == kFight || in.act == kOrbitHold || in.act == kSearch || in.act == kRoam || m.act == kFight)) {
        if (Logging() && now - m.lastEvent > .5f) { m.lastEvent = now; Log("bot=%d %s -> %s at %.0f", ai->GetBotID(), m.act >= 0 ? ActName(m.act) : "-", ActName(in.act), dist); }
    }
    m.act = in.act;
    return in.act == kRoam ? NULL : target;
}
}
