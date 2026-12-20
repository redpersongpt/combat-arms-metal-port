#pragma once
// native port: locomotion of the local bots (One Man Army / TAG) on competitive worlds that ship
// without AI volumes (the shipped AI only walks inside volumes), of TAG's knife bots on every world
// (Junk Flea has volumes, but not on its containers and boxes) and of One Man Army bots on a world
// with volumes while their target is outside them (Takeover). The shipped AI keeps its senses,
// goals, weapons, aiming and animation sets; this layer decides where a bot goes and moves it:
//  - a walk graph shared by all bots: a 48-unit lattice whose nodes and edges are found lazily with
//    collision tests (floor under each 12-unit step: stairs and ramps up to kStepUp per step and a
//    walkable normal, ledges down to kMaxDrop; knee, waist and head lines clear of walls) and cached;
//  - jump links in that graph, planned with the player's own jump (CMoveMgr: take-off 330 units/s,
//    gravity 1100, so the feet rise 49.5 at most, 10 more with a crouch in the air): up onto a ledge
//    up to kJumpUpMax higher (kCrouchJumpMax crouched), across a gap to a floor within the flight of a
//    run; each one needs a landing that carries the whole body
//    box (centre and four corner probes on a walkable floor: no railings or pipes), head room above
//    the landing and the take-off and a clear arc; they cost more than walking (kJumpCost / kGapCost),
//    so a walk that is not much longer wins; a landing off the lattice is a node of its own;
//  - the player's trail: where he walks (crumbs, linked to each other and to the lattice) and every
//    jump he makes that gets him onto a ledge or over a gap (a proven link from his take-off to his
//    landing), so a bot follows him wherever he went;
//  - A* over it (incremental, a trace budget per frame, the nearest reachable node when the goal
//    cannot be reached), string pulling, a straight run when the goal is in plain reach;
//  - its own physics, the player's numbers: the bot stands on the floor (12-unit steps follow stairs
//    and ramps), walks off ledges (planned drops only, up to kMaxDrop), runs up to a jump link's
//    take-off and leaves the floor with the player's take-off speed, flies the player's arc with his
//    air control (300 units/s^2) toward the landing, falls with his gravity, lands on whatever its
//    box comes down on; a missed jump counts against its link (two misses and the planner drops it)
//    and the bot plans again from where it fell;
//  - targets: the AI's own, else the nearest enemy (OMA: everyone, TAG: the player); no enemy: roam;
//  - progress watch: no progress for 1.2 s (walking or waiting for a way) -> replan, side-step, then a hop;
//  - a bot inside a brush (spawned or pushed into it) is put on the nearest floor, never dropped through;
//  - the lower body follows what the bot really does (run / strafe / stand, the jump pose in the air,
//    CAIObject::UpdateAnimation).
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <queue>
#include <unordered_map>
#include <vector>
#include "AIUtils.h"
#include "AIHuman.h"
#include "AITarget.h"
#include "AIMovement.h"
#include "AIVolumeMgr.h"
#include "PlayerObj.h"
#include "native_tag.h"
#include "native_bot_trace.h"
#include "native_bot_speed.h"
#include "native_bot_melee.h"
#include "native_bot_brain.h"

namespace NativeBotNavigation {

const float kCell = 48.f;        // lattice spacing of the walk graph
const float kSubStep = 12.f;     // floor probes along a walk
const float kStepUp = 30.f;      // highest step (stair, kerb) walked up: the player's StairStepHeight 30
const float kStepDown = 30.f;    // a lower floor within this is followed (stairs, ramps); deeper is a fall
const float kMaxDrop = 400.f;    // deepest ledge the planner walks or jumps off on purpose: a player
                                 // chasing someone drops that far (CPlayerObj::UpdateFallDamage: none up
                                 // to 300, half his health at 500); deeper than kFallFree costs more
const float kFallFree = 300.f;
// The player's movement, as ClientShellDLL CMoveMgr moves the local player (the server sends only the
// friction): take-off speed JumpVel 330 (VariableJump 0 for the Male / Female figures), gravity 1100
// (DEFAULT_WORLD_GRAVITY, m_fGravity), run speed FRunVel / BRunVel / SRunVel 285 less the vest's move
// penalty, in the air BaseMoveAccel 3000 * InAirAccelMultiplier 0.1 = 300 units/s^2 and never faster
// than on the ground. The bots jump, fly and fall with the same numbers.
const float kJumpVel = 330.f;
const float kGravity = 1100.f;
const float kAirAccel = 300.f;
const float kJumpApex = kJumpVel * kJumpVel / (2.f * kGravity);   // 49.5: the feet's highest rise
const float kJumpUpMax = 44.f;   // highest ledge a plain jump goes onto (the body box has to get over
                                 // the edge before the arc comes down to it)
const float kCrouchLift = 10.f;  // a crouch in the air shrinks the box around its centre: half height 50
                                 // standing, 40 crouched, so the feet come up by 10 (CMoveMgr::UpdateCrouchDims)
const float kCrouchJumpMax = 56.f; // below the physical 59.5 apex; edge floors can sit 2 units below a box top
const float kAirSpeed = 256.f;   // flight speed a planned jump may need: the player's run (285 * 0.9)
const float kAirSpeedMax = 360.f; // fastest flight: the player's dash (285 * 1.4 * 0.9)
const float kGapDrop = 96.f;     // a gap jump lands at most this much lower than it took off
const float kJumpCost = 90.f;    // extra cost of a jump up (a walk up to two cells longer wins)
const float kGapCost = 120.f;    // extra cost of a jump over a gap
const float kTrailCost = 40.f;   // extra cost of a jump the player made
const float kMaxFall = 1600.f;
// (native port) the player's run, ClientShellDLL CMoveMgr: BaseMoveAccel / MaxAccel 3000, StartAccel 500
// rising AccelInc 6000 a second, the engine's motion friction DEFAULT_FRICTION 5 on the floor
// (v = a/k + (v0 - a/k) e^(-k t)), SlideToStopTime 0.1 s with no keys; after a jump the jump delay drops
// to 0.3 and comes back 1.2 a second (the take-off speed and the acceleration are scaled by it)
const float kRunAccel = 3000.f, kStartAccel = 500.f, kAccelInc = 6000.f, kRunFriction = 5.f, kSlideToStop = .1f;
const float kMinNormalY = .65f;  // walkable floor (about 49 degrees)
const int kTracesPerFrame = 1000; // collision tests the planner may spend per server frame (all bots)
const float kHeuristic = 1.5f;   // A* heuristic weight: a near-shortest route for far fewer expansions
const int kMaxExpand = 8000;     // nodes one search may close (big multi-level maps)
// (native port) the walk-only search (the first one) gives up early: a goal that needs a jump is found
// by the search with the jumps (it walks too) without first flooding every floor reachable on foot
// (thousands of nodes of collision tests on a cold graph: seconds of bots standing at a match start)
const int kWalkOnlyExpand = 2000;

// development log of jumps (only with the trace on, CA_BOT_TRACE=1): "native bot nav: ..." on stdout
inline void Log(const char* format, ...) {
    if (!NativeBotTrace::File()) return;
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    std::printf("native bot nav: %.2f %s\n", g_pLTServer->GetTime(), text);
    std::fflush(stdout);
}

// ---- collision tests ------------------------------------------------------------------------------
struct Budget { float frame = -1.f; int used = 0; };
inline Budget& Traces() { static Budget b; return b; }
inline void NewFrame() {
    const float now = g_pLTServer->GetTime();
    if (Traces().frame != now) { Traces().frame = now; Traces().used = 0; }
}
inline bool Afford(int n) { NewFrame(); return Traces().used + n <= kTracesPerFrame; }
inline bool Trace(const LTVector& from, const LTVector& to, IntersectInfo& hit) {
    ++Traces().used;
    IntersectQuery query;
    query.m_From = from; query.m_To = to;
    query.m_Flags = INTERSECT_OBJECTS | IGNORE_NONSOLID | INTERSECT_HPOLY;
    query.m_FilterFn = NativeBotBrain::BodyFilterFn;   // the world, world models and solid props, as the player
    query.m_pUserData = NULL;
    return g_pLTServer->IntersectSegment(&query, &hit) != 0;
}
inline bool Blocked(const LTVector& from, const LTVector& to) { IntersectInfo hit; return Trace(from, to, hit); }
// The first surface below (x, z) between y = top and y = bottom.
inline bool Floor(float x, float z, float top, float bottom, float& y, float& normalY) {
    IntersectInfo hit;
    if (!Trace(LTVector(x, top, z), LTVector(x, bottom, z), hit)) return false;
    y = hit.m_Point.y; normalY = hit.m_Plane.m_Normal.y;
    return true;
}
inline float Flat(const LTVector& a, const LTVector& b) { return std::sqrt((a.x-b.x)*(a.x-b.x) + (a.z-b.z)*(a.z-b.z)); }

// Body lines from a to b (feet positions; base = feet height of the line): knees, waist and head, each
// along the centre and, when wide, along both sides of the box (0.85 of its half width: a body moving
// along a wall still slides on it). True when one of them hits the world. (native port: the sides at
// every height, not the knees only - a centre line let a body's side into a container's corner, a
// tank's hull or a crate it passed, where the player's box stops; a bot that fell along a container
// stayed stuck in its wall)
inline bool BodyBlocked(const LTVector& a, const LTVector& b, float base, const LTVector& dims, bool wide) {
    LTVector d(b.x-a.x, 0.f, b.z-a.z);
    const float length = d.Mag();
    if (length < .01f) return false;
    d *= 1.f/length;
    const LTVector side(-d.z * dims.x * .85f, 0.f, d.x * dims.x * .85f);
    const float heights[3] = { base + kStepUp + 2.f, base + dims.y, base + 2.f*dims.y - 8.f };
    for (float h : heights) {
        const LTVector from(a.x, h, a.z), to(b.x, h, b.z);
        if (Blocked(from, to)) return true;
        if (wide && (Blocked(from + side, to + side) || Blocked(from - side, to - side))) return true;
    }
    return false;
}
// The same in the air: the toes too (a body in flight does not step up onto what it meets), the box's
// sides as well.
inline bool AirBlocked(const LTVector& a, const LTVector& b, const LTVector& dims) {
    LTVector d(b.x-a.x, 0.f, b.z-a.z);
    const float length = d.Mag();
    if (length < .01f) return false;
    d *= 1.f/length;
    const LTVector side(-d.z * dims.x * .85f, 0.f, d.x * dims.x * .85f);
    const float heights[3] = { a.y + 4.f, a.y + dims.y, a.y + 2.f*dims.y - 4.f };
    for (float h : heights) {
        const LTVector from(a.x, h, a.z), to(b.x, h, b.z);
        if (Blocked(from, to) || Blocked(from + side, to + side) || Blocked(from - side, to - side)) return true;
    }
    return false;
}
// (native port) Whether the body's box at feet p is in the world (a wall nearer its centre than 0.8 of
// its half width, seen from 48 units out, at waist and chest height): a body pushed or dropped there.
inline bool BoxInside(const LTVector& p, const LTVector& dims) {
    for (float h : { dims.y, dims.y * 1.7f })
        for (int k = 0; k < 8; ++k) {
            const float an = k * .7853982f;
            const LTVector c(p.x, p.y + h, p.z), out(c.x + std::cos(an) * 48.f, c.y, c.z + std::sin(an) * 48.f);
            IntersectInfo hit;
            if (Trace(out, c, hit) && Flat(hit.m_Point, c) < dims.x * .8f) return true;
        }
    return false;
}
// Room for the whole body box on a floor at about y around (x, z): the centre and four corner probes
// find a walkable floor within 6 (not a railing, a pipe or the very edge of a crate).
inline bool Supported(float x, float z, float y, const LTVector& dims) {
    const float r = dims.x * .8f;
    const float off[5][2] = { { 0.f, 0.f }, { r, r }, { -r, r }, { r, -r }, { -r, -r } };
    for (const auto& o : off) {
        float fy, n;
        if (!Floor(x + o[0], z + o[1], y + 6.f, y - 6.f, fy, n) || n < kMinNormalY) return false;
    }
    return true;
}

// The player's jump: when the feet are `h` above the take-off on the way up (-1: higher than the apex)
// and when they come down to `h` again (the flight time onto a floor h higher; h may be negative).
inline float RiseTime(float h) {
    const float disc = kJumpVel*kJumpVel - 2.f*kGravity*h;
    return disc < 0.f ? -1.f : (kJumpVel - std::sqrt(disc)) / kGravity;
}
inline float FlightTime(float h) {
    const float disc = kJumpVel*kJumpVel - 2.f*kGravity*h;
    return disc < 0.f ? -1.f : (kJumpVel + std::sqrt(disc)) / kGravity;
}

// (native port) Room for the body standing at feet position p above the step zone: nothing between
// the head and a step's height over the floor (a stair's slab overhead, a shelf, a pipe: the knee,
// waist and head lines of BodyBlocked can pass over and under a thin one). One test from the head down.
inline bool HeadRoom(const LTVector& p, const LTVector& dims) {
    return !Blocked(LTVector(p.x, p.y + 2.f * dims.y - 4.f, p.z), LTVector(p.x, p.y + kStepUp + 2.f, p.z));
}
// (native port) Room to step up from feet position p: the player physics lifts the whole box by the
// stair step before it moves on (StairStepPlayer, "wedged" otherwise), so under a walkway with less
// than that over the head a stair is no way up for the player's box (bots tried a covered stair one
// lane after another for 10 s). The centre and four points of the box's top.
inline bool StepRoom(const LTVector& p, const LTVector& dims) {
    const float top = p.y + 2.f * dims.y, r = dims.x * .7f;
    const float off[5][2] = { { 0.f, 0.f }, { r, r }, { -r, r }, { r, -r }, { -r, -r } };
    for (int i = 0; i < 5; ++i)
        if (Blocked(LTVector(p.x + off[i][0], top - 4.f, p.z + off[i][1]), LTVector(p.x + off[i][0], top + kStepUp + 1.f, p.z + off[i][1])))
            return false;
    return true;
}
inline bool EnginePhysics();
// Planning walk from the feet position a to the column (bx, bz). 0: blocked, 1: walk, 2: walk with a
// fall (a ledge deeper than kStepDown). b gets the feet position at the end.
enum { kWalkBlocked = 0, kWalkOk = 1, kWalkDrop = 2 };
inline int Walk(const LTVector& a, float bx, float bz, const LTVector& dims, float maxDrop, LTVector& b) {
    const float dx = bx - a.x, dz = bz - a.z;
    const float length = std::sqrt(dx*dx + dz*dz);
    const int steps = std::max(1, (int)std::ceil(length / kSubStep));
    float feet = a.y, normal = 1.f, y = 0.f;
    int result = kWalkOk;
    for (int k = 1; k <= steps; ++k) {
        const float f = (float)k / steps;
        if (!Floor(a.x + dx*f, a.z + dz*f, feet + kStepUp, feet - maxDrop - 1.f, y, normal)) return kWalkBlocked;
        if (normal < kMinNormalY) return kWalkBlocked;
        if (y < feet - kStepDown) result = kWalkDrop;
        if (y > feet + 4.f && EnginePhysics()) {
            const float g = (float)(k - 1) / steps;
            if (!StepRoom(LTVector(a.x + dx*g, feet, a.z + dz*g), dims)) return kWalkBlocked;
        }
        feet = y;
        // (native port) under a stair's slab or a shelf the body does not fit (each step, as GroundStep)
        if (!HeadRoom(LTVector(a.x + dx*f, feet, a.z + dz*f), dims)) return kWalkBlocked;
    }
    b = LTVector(bx, feet, bz);
    if (BodyBlocked(a, b, std::max(a.y, feet), dims, true)) return kWalkBlocked;
    return result;
}

// ---- the shared walk graph ------------------------------------------------------------------------
// eight directions in opposite pairs (d ^ 1 is the way back)
const int kDX[8] = { 1, -1, 0, 0, 1, -1, 1, -1 };
const int kDZ[8] = { 0, 0, 1, -1, 1, -1, -1, 1 };
// a link besides the eight lattice edges: a jump (planned or the player's) or a walk the player made
enum { kLinkUp = 1, kLinkGap = 2, kLinkTrailJump = 3, kLinkTrailWalk = 4 };
struct Link {
    int to;
    float cost;
    LTVector takeoff, land;   // feet positions: where the bot leaves the floor, where it comes down
    float speed;              // horizontal speed of the flight
    unsigned char kind, fails;
    bool crouch = false;      // a crouch jump (the feet lifted kCrouchLift in the air)
    int flight = -1;          // a jump of the player's trail: his recorded flight (Graph::flights)
};
// native port: a jump of the player as the server saw it, for the bots to copy: where his run-up began
// (0.3 s before he left the floor), his take-off point and velocity, when his box shrank (the crouch)
// and his feet in the air from the take-off to the landing (his air control and his crouch lift in them)
struct FlightSample { float t; LTVector feet; };
struct Flight {
    LTVector takeoff, runFrom, vel;
    float runSpeed = 0.f, crouchAt = -1.f, duration = 0.f;
    std::vector<FlightSample> samples;
    // the feet at time t of the flight (clamped to its ends)
    LTVector At(float t) const {
        if (samples.empty()) return takeoff;
        if (t <= samples.front().t) return samples.front().feet;
        for (size_t i = 1; i < samples.size(); ++i)
            if (t <= samples[i].t) {
                const FlightSample& a = samples[i - 1];
                const FlightSample& b = samples[i];
                const float f = b.t > a.t ? (t - a.t) / (b.t - a.t) : 1.f;
                return a.feet + (b.feet - a.feet) * f;
            }
        return samples.back().feet;
    }
    LTVector RunDir() const {
        LTVector d(takeoff.x - runFrom.x, 0.f, takeoff.z - runFrom.z);
        if (d.MagSqr() < 4.f) d = LTVector(vel.x, 0.f, vel.z);
        if (d.MagSqr() < .01f) return LTVector(0.f, 0.f, 0.f);
        return d * (1.f / d.Mag());
    }
};
struct GNode {
    LTVector p;
    int edge[8]; float cost[8];   // edge: -2 unknown, -1 none, else node
    std::vector<Link> links;
    bool linksKnown = false;      // the planned jumps were looked for
    unsigned char linksDone = 0;  // directions looked at so far
    bool free = false;            // off the lattice (a jump's landing, a crumb of the player's trail)
};
// what the graph knows of a player: on the floor or in the air, his last crumb, his take-off
struct PlayerTrail {
    HOBJECT h = NULL;
    bool grounded = true, jumping = false;
    LTVector feet, groundFeet, vel, takeoff, takeoffVel;
    float t = -1.f, airStart = 0.f;
    int crumb = -1;
    // (native port) his flight being recorded and his last half second on the floor (the run-up)
    float takeoffT = 0.f, standDims = 0.f, crouchAt = -1.f;
    std::vector<FlightSample> air, ground;
    // (native port) his footprints in order: each crumb he reached and when, a jump's landing with the
    // jump (its take-off crumb and link); a bot chasing him goes the same way (TrailRoute)
    struct Print { float t; int node; int from = -1, link = -1; };
    std::vector<Print> prints;
};
struct Graph {
    std::unordered_map<long long, int> index;
    std::vector<GNode> nodes;
    LTVector worldMin, worldMax;
    std::vector<PlayerTrail> trails;
    std::vector<Flight> flights;  // the player's recorded jumps (Link::flight)
    float observed = -1.f;
    int version = 0;              // grows with every link the player's trail adds
    int jumpLinks = 0, trailJumps = 0, crumbs = 0;
};
inline Graph& TheGraph() {
    static Graph graph;
    LTVector mn, mx;
    g_pLTServer->GetWorldBox(mn, mx);
    if (mn != graph.worldMin || mx != graph.worldMax) {   // another world: start over
        graph = Graph();
        graph.worldMin = mn; graph.worldMax = mx;
    }
    return graph;
}
inline long long Key(int ix, int iz, float y) {
    const long long iy = (long long)std::lround(y / 40.f);
    return ((long long)(ix + 0x100000) << 42) | ((long long)(iz + 0x100000) << 21) | (iy + 0x100000);
}
inline int AddNode(Graph& g, long long key, const LTVector& p, bool free) {
    GNode node;
    node.p = p;
    node.free = free;
    for (int d = 0; d < 8; ++d) { node.edge[d] = -2; node.cost[d] = 0.f; }
    g.nodes.push_back(node);
    g.index[key] = (int)g.nodes.size() - 1;
    return (int)g.nodes.size() - 1;
}
inline int NodeAt(Graph& g, int ix, int iz, float y) {
    const long long key = Key(ix, iz, y);
    auto found = g.index.find(key);
    if (found != g.index.end()) return found->second;
    return AddNode(g, key, LTVector(ix * kCell, y, iz * kCell), false);
}
// A node off the lattice at feet position p (a 12-unit grid of its own; a node already there is used).
inline int FreeNodeAt(Graph& g, const LTVector& p) {
    const long long key = Key((int)std::lround(p.x / 12.f), (int)std::lround(p.z / 12.f), p.y) | LLONG_MIN;
    auto found = g.index.find(key);
    if (found != g.index.end()) return found->second;
    return AddNode(g, key, p, true);
}
// The lattice column a node's edge d goes to: the next one in that direction, or for a node off the
// lattice the four corners of its cell and the four columns around the nearest one.
inline void Column(const GNode& node, int d, int& ix, int& iz) {
    if (!node.free) {
        ix = (int)std::lround(node.p.x / kCell) + kDX[d];
        iz = (int)std::lround(node.p.z / kCell) + kDZ[d];
        return;
    }
    if (d < 4) {
        ix = (int)std::floor(node.p.x / kCell) + (d & 1);
        iz = (int)std::floor(node.p.z / kCell) + (d >> 1);
        return;
    }
    ix = (int)std::lround(node.p.x / kCell) + kDX[d - 4];
    iz = (int)std::lround(node.p.z / kCell) + kDZ[d - 4];
}
// The neighbour of node n in direction d (-1 none, -3 not affordable this frame).
inline int Neighbor(Graph& g, int n, int d, const LTVector& dims) {
    if (g.nodes[n].edge[d] != -2) return g.nodes[n].edge[d];
    if (!Afford(16)) return -3;
    const LTVector p = g.nodes[n].p;
    const bool free = g.nodes[n].free;
    int ix, iz;
    Column(g.nodes[n], d, ix, iz);
    LTVector b;
    const int walk = Walk(p, ix * kCell, iz * kCell, dims, kMaxDrop, b);
    if (walk == kWalkBlocked || Flat(p, b) < 1.f) { g.nodes[n].edge[d] = -1; return -1; }
    const int m = NodeAt(g, ix, iz, b.y);
    const float rise = b.y - p.y;
    g.nodes[n].edge[d] = m;
    // (native port) a drop costs about what it takes (the fall is quick and the bot goes on moving the
    // way it went): no fear of heights, a little more only where the player would get hurt
    g.nodes[n].cost[d] = Flat(p, b) + (walk == kWalkDrop ? 12.f + std::max(0.f, -rise - kFallFree) * 1.5f : std::fabs(rise) * .5f);
    // a plain walk (no fall) between lattice columns goes both ways: the same floor probes and body lines
    const int back = d ^ 1;   // kDX / kDZ come in opposite pairs
    if (!free && walk == kWalkOk && std::fabs(rise) <= std::min(kStepUp, kStepDown) && g.nodes[m].edge[back] == -2) {
        g.nodes[m].edge[back] = n;
        g.nodes[m].cost[back] = g.nodes[n].cost[d];
    }
    return m;
}

// ---- planned jumps --------------------------------------------------------------------------------
inline bool Landing(LTVector& next, float fromY, const LTVector& dims, float airFrom, bool jumping, float level);
// The flight of a jump from `from` toward `land` at `speed`, with the physics the bot flies with
// (AirMove: the player's take-off speed, gravity and air control, the body held back by what it
// meets, a crouch lift, Landing), in 1/30 s steps. True when it comes down on the landing (within 20
// in height and 40 on the floor plane).
inline bool AirBlocked(const LTVector& a, const LTVector& b, const LTVector& dims);
inline bool SimulateJump(const LTVector& from, const LTVector& land, float speed, bool crouch, const LTVector& dims) {
    LTVector feet = from;
    LTVector dir(land.x - from.x, 0.f, land.z - from.z);
    const float distance = dir.Mag();
    if (distance < 1.f) return false;
    dir *= 1.f / distance;
    LTVector vel = dir * speed;
    float vy = kJumpVel, t = 0.f, lift = 0.f;
    const float dt = 1.f / 30.f;
    for (int i = 0; i < 60; ++i) {
        vy = std::max(vy - kGravity * dt, -kMaxFall);
        t += dt;
        LTVector to(land.x - feet.x, 0.f, land.z - feet.z);
        const float d = to.Mag();
        const LTVector want = d > 6.f ? to * (speed / d) : LTVector(0.f, 0.f, 0.f);
        LTVector dv(want.x - vel.x, 0.f, want.z - vel.z);
        const float m = dv.Mag(), most = kAirAccel * dt;
        if (m > most) dv *= most / m;
        vel += dv;
        LTVector h = vel * dt;
        if (h.MagSqr() > .0001f) {
            LTVector hd = h;
            hd *= 1.f / hd.Mag();
            if (AirBlocked(feet, feet + h + hd * (dims.x * .9f), dims)) h = LTVector(0.f, 0.f, 0.f);
        }
        LTVector next(feet.x + h.x, feet.y + vy * dt, feet.z + h.z);
        if (crouch && t > .1f && lift < kCrouchLift) {
            const float up = std::min(kCrouchLift - lift, kCrouchLift * 10.f * dt);
            next.y += up; lift += up;
        }
        if (vy > 0.f) {
            const float head = feet.y + 2.f * dims.y;
            if (Blocked(LTVector(next.x, head, next.z), LTVector(next.x, head + vy * dt + 2.f, next.z))) { vy = 0.f; next.y = feet.y; }
            feet = next;
            continue;
        }
        if (Landing(next, feet.y, dims, from.y, true, land.y))
            return std::fabs(next.y - land.y) < 20.f && Flat(next, land) < 40.f;
        feet = next;
        if (feet.y < from.y - kMaxDrop) return false;
    }
    return false;
}
// A jump from node n (feet p) along the unit direction dir up onto a ledge 30..kJumpUpMax higher, one
// or two cells ahead (column c, lattice column (cix, ciz) of a lattice node). True when one was added.
inline bool TryJumpUp(Graph& g, int n, int d, const LTVector& dims) {
    const LTVector p = g.nodes[n].p;
    const bool free = g.nodes[n].free;
    LTVector dir((float)kDX[d], 0.f, (float)kDZ[d]);
    const float stride = dir.Mag();
    dir *= 1.f / stride;
    const LTVector side(-dir.z, 0.f, dir.x);
    for (int k = 1; k <= 2; ++k) {
        const int cix = (int)std::lround(p.x / kCell) + kDX[d] * k, ciz = (int)std::lround(p.z / kCell) + kDZ[d] * k;
        const LTVector c = free ? p + dir * (kCell * stride * k) : LTVector(cix * kCell, p.y, ciz * kCell);
        float y, normal;
        if (!Floor(c.x, c.z, p.y + kCrouchJumpMax + 1.f, p.y + kStepUp - 3.f, y, normal) || normal < kMinNormalY) continue;
        const float rise = y - p.y;
        if (rise <= kStepUp - 2.f) return false;   // a step: the walk was blocked by something else
        const bool crouch = rise > kJumpUpMax;     // higher than a plain jump: a crouch jump
        const float lift = crouch ? kCrouchLift : 0.f;
        // the face of the ledge: the first probe on the way with its floor up there; before it a floor
        // to run on (no hole)
        const float span = Flat(p, c);
        float face = -1.f;
        bool hole = false;
        for (float s = 6.f; s < span; s += 6.f) {
            const LTVector q = p + dir * s;
            float fy, fn;
            if (!Floor(q.x, q.z, p.y + kCrouchJumpMax + 1.f, p.y - kStepDown, fy, fn)) { hole = true; break; }
            if (fy > p.y + kStepUp - 2.f) { face = s; break; }
        }
        if (hole) return false;
        if (face < 0.f) face = span;
        // the landing: room for the body box on the ledge, a little further in or aside when the
        // column is near its edge
        LTVector land(c.x, y, c.z);
        bool ok = Supported(land.x, land.z, y, dims);
        bool moved = false;
        // (native port: back toward the take-off too, for a small top such as a crate stacked on a crate)
        const LTVector shifts[8] = { dir * 12.f, dir * 24.f, side * 16.f, side * -16.f, dir * 12.f + side * 16.f, dir * 12.f - side * 16.f,
                                     dir * -12.f, dir * -24.f };
        for (int i = 0; i < 8 && !ok; ++i) {
            const LTVector q = c + shifts[i];
            float fy, fn;
            if (!Floor(q.x, q.z, y + 6.f, y - 6.f, fy, fn) || fn < kMinNormalY) continue;
            if (Supported(q.x, q.z, fy, dims)) { land = LTVector(q.x, fy, q.z); ok = moved = true; }
        }
        if (!ok || Flat(land, p) < 2.f * dims.x) continue;
        // room: over the landing, over the take-off for the head at the top of the jump, the box over
        // the edge (toes just above the ledge, waist), the head along the top of the arc
        if (Blocked(LTVector(land.x, land.y + 1.f, land.z), LTVector(land.x, land.y + 2.f*dims.y, land.z))) continue;
        if (Blocked(LTVector(p.x, p.y + 2.f*dims.y - 4.f, p.z), LTVector(p.x, p.y + 2.f*dims.y + kJumpApex, p.z))) continue;
        const LTVector edge = p + dir * std::max(0.f, face - dims.x);
        if (Blocked(LTVector(edge.x, land.y + 3.f, edge.z), LTVector(land.x, land.y + 3.f, land.z))) continue;
        if (Blocked(LTVector(edge.x, land.y + dims.y, edge.z), LTVector(land.x, land.y + dims.y, land.z))) continue;
        const float top = p.y + kJumpApex + 2.f*dims.y - 2.f;
        if (Blocked(LTVector(p.x, top, p.z), LTVector(land.x, top, land.z))) continue;
        // the take-off: a run-up such that the toes are above the edge when the box reaches the face;
        // with less room the bot leaves at the node, rises along the face and still has the rest of
        // the flight to get its box over the edge
        const float t1 = RiseTime(land.y - p.y + 3.f - lift), t2 = FlightTime(land.y - p.y - lift);
        if (t1 < 0.f || t2 < 0.f || kAirSpeed * (t2 - t1) < dims.x + 6.f) continue;
        const float lead = dims.x + kAirSpeed * t1;
        const LTVector takeoff = p + dir * std::max(0.f, face - lead);
        // the flight itself, as the bot will fly it (a lip, a beam, a wall the lines above missed)
        if (!SimulateJump(LTVector(takeoff.x, p.y, takeoff.z), land, kAirSpeed, crouch, dims)) continue;
        const int to = (!free && !moved) ? NodeAt(g, cix, ciz, land.y) : FreeNodeAt(g, land);
        if (to == n) continue;
        Link link;
        link.to = to; link.cost = Flat(p, land) + kJumpCost + rise + (crouch ? 30.f : 0.f);
        link.takeoff = LTVector(takeoff.x, p.y, takeoff.z); link.land = land;
        link.speed = kAirSpeed; link.kind = kLinkUp; link.fails = 0; link.crouch = crouch;
        g.nodes[n].links.push_back(link);
        ++g.jumpLinks;
        return true;
    }
    return false;
}
// A jump from node n along direction d over a gap (the floor ends within a cell, nothing within a step
// below) to a floor at most kJumpUpMax higher or kGapDrop lower that the flight of a run reaches.
inline bool TryGap(Graph& g, int n, int d, const LTVector& dims) {
    const LTVector p = g.nodes[n].p;
    LTVector dir((float)kDX[d], 0.f, (float)kDZ[d]);
    dir *= 1.f / dir.Mag();
    float edge = -1.f;
    for (float s = 8.f; s <= 56.f; s += 8.f) {
        const LTVector q = p + dir * s;
        float fy, fn;
        if (!Floor(q.x, q.z, p.y + kStepUp, p.y - kStepDown, fy, fn)) { edge = s; break; }
        if (fy > p.y + kStepUp - 2.f) return false;   // a ledge up, not a gap
    }
    if (edge < 0.f) return false;
    const LTVector takeoff = p + dir * std::max(0.f, edge - 8.f);
    if (edge > 8.f && BodyBlocked(p, takeoff, p.y, dims, true)) return false;
    // across: the first floor back within reach that stands a step above the gap's bottom (not the
    // floor below a ledge, which is a plain drop), then the landing a body width onto it
    const float reach = kAirSpeed * FlightTime(-kGapDrop) + dims.x;
    float across = -1.f, farY = 0.f, lowest = -1e30f;
    {
        const LTVector q = p + dir * edge;
        float fy, fn;
        if (Floor(q.x, q.z, p.y + kStepUp, p.y - 400.f, fy, fn)) lowest = fy;
    }
    for (float s = edge + 8.f; s <= edge + reach; s += 8.f) {
        const LTVector q = p + dir * s;
        float fy, fn;
        if (!Floor(q.x, q.z, p.y + kJumpUpMax + 1.f, p.y - 400.f, fy, fn)) { lowest = -1e30f; continue; }
        if (fy > p.y + kJumpUpMax) break;   // a wall on the far side
        if (fy >= p.y - kGapDrop && fy > lowest + kStepDown && fn >= kMinNormalY) { across = s; farY = fy; break; }
        lowest = std::min(lowest, fy);
    }
    if (across < 0.f) return false;
    LTVector land = p + dir * (across + dims.x + 4.f);
    float ly, ln;
    if (!Floor(land.x, land.z, farY + 6.f, farY - 6.f, ly, ln) || ln < kMinNormalY || !Supported(land.x, land.z, ly, dims)) return false;
    land.y = ly;
    const float rise = ly - p.y;
    const float tf = FlightTime(rise);
    if (tf <= 0.f || rise > kJumpUpMax) return false;
    const float distance = Flat(takeoff, land);
    const float speed = distance / tf;
    if (speed > kAirSpeed) return false;
    // the arc in six pieces: toes, waist and head clear; room over the landing
    LTVector last(takeoff.x, p.y, takeoff.z);
    for (int i = 1; i <= 6; ++i) {
        const float t = tf * i / 6.f;
        const LTVector at(takeoff.x + dir.x * speed * t, p.y + kJumpVel * t - .5f * kGravity * t * t, takeoff.z + dir.z * speed * t);
        if (Blocked(LTVector(last.x, last.y + 6.f, last.z), LTVector(at.x, at.y + 6.f, at.z))) return false;
        if (Blocked(LTVector(last.x, last.y + dims.y, last.z), LTVector(at.x, at.y + dims.y, at.z))) return false;
        if (Blocked(LTVector(last.x, last.y + 2.f*dims.y - 4.f, last.z), LTVector(at.x, at.y + 2.f*dims.y - 4.f, at.z))) return false;
        last = at;
    }
    if (Blocked(LTVector(land.x, land.y + 1.f, land.z), LTVector(land.x, land.y + 2.f*dims.y, land.z))) return false;
    if (!SimulateJump(LTVector(takeoff.x, p.y, takeoff.z), land, std::max(speed * 1.08f, 90.f), false, dims)) return false;
    const int to = FreeNodeAt(g, land);
    if (to == n) return false;
    Link link;
    link.to = to; link.cost = distance + kGapCost + std::max(0.f, rise);
    link.takeoff = LTVector(takeoff.x, p.y, takeoff.z); link.land = land;
    link.speed = std::max(speed * 1.08f, 90.f); link.kind = kLinkGap; link.fails = 0;
    g.nodes[n].links.push_back(link);
    ++g.jumpLinks;
    return true;
}
// (native port) A jump from node n along direction d down off its floor where the lattice walk is
// blocked: over a railing or a low wall at the edge of a walkway, a container or a roof, or off a
// ledge deeper than a walk takes, onto a floor up to kMaxDrop lower that the flight of the player's
// jump lands on (a player hops over the railing instead of going round by the stairs). 1: added,
// 0: none, -1: no trace budget left this frame for its flight (try again next frame).
inline int TryJumpDown(Graph& g, int n, int d, const LTVector& dims) {
    const LTVector p = g.nodes[n].p;
    LTVector dir((float)kDX[d], 0.f, (float)kDZ[d]);
    dir *= 1.f / dir.Mag();
    // the edge: the first probe that is not this floor (a railing's top, a drop)
    float edge = -1.f;
    for (float s = 8.f; s <= 56.f; s += 8.f) {
        const LTVector q = p + dir * s;
        float fy, fn;
        if (!Floor(q.x, q.z, p.y + kJumpApex, p.y - kStepDown, fy, fn) || fy > p.y + kStepUp - 2.f) { edge = s; break; }
    }
    if (edge < 0.f) return 0;
    // a wall (anything the toes cannot clear at the top of the arc) or a low ceiling: no jump
    const LTVector over = p + dir * (edge + 24.f);
    if (Blocked(LTVector(p.x, p.y + kJumpApex - 4.f, p.z), LTVector(over.x, p.y + kJumpApex - 4.f, over.z))) return 0;
    if (Blocked(LTVector(p.x, p.y + 2.f * dims.y + kJumpApex - 4.f, p.z), LTVector(over.x, p.y + 2.f * dims.y + kJumpApex - 4.f, over.z))) return 0;
    // the floor below past the edge (a body width onto it)
    float down = -1.f, ly = 0.f;
    for (float s = edge + 8.f; s <= edge + 96.f; s += 8.f) {
        const LTVector q = p + dir * s;
        float fy, fn;
        if (!Floor(q.x, q.z, p.y + kJumpApex - 6.f, p.y - kMaxDrop, fy, fn)) continue;
        if (fy > p.y - kStepDown - 6.f) continue;   // still the railing or this floor's rim
        if (fn < kMinNormalY) return 0;
        down = s; ly = fy;
        break;
    }
    if (down < 0.f) return 0;
    LTVector land = p + dir * (down + dims.x + 4.f);
    float fy, fn;
    if (!Floor(land.x, land.z, ly + kStepUp, ly - kStepDown, fy, fn) || fn < kMinNormalY || !Supported(land.x, land.z, fy, dims)) return 0;
    land.y = fy;
    if (Blocked(LTVector(land.x, land.y + 1.f, land.z), LTVector(land.x, land.y + 2.f*dims.y, land.z))) return 0;
    const LTVector takeoff = p + dir * std::max(0.f, edge - dims.x - 4.f);
    if (Flat(p, takeoff) > 8.f && BodyBlocked(p, LTVector(takeoff.x, p.y, takeoff.z), p.y, dims, true)) return 0;
    const LTVector from(takeoff.x, p.y, takeoff.z);
    // the flight the bot flies (a railing in the way while it rises holds it back until it is above
    // it): the speed that carries it there in the flight's time, else a run's
    if (!Afford(320)) return -1;
    const float tf = FlightTime(land.y - p.y);
    float speed = std::max(120.f, std::min(kAirSpeed, tf > 0.f ? Flat(from, land) / tf * 1.15f : kAirSpeed));
    if (!SimulateJump(from, land, speed, false, dims)) {
        if (speed >= kAirSpeed - 1.f || !SimulateJump(from, land, kAirSpeed, false, dims)) return 0;
        speed = kAirSpeed;
    }
    const int to = FreeNodeAt(g, land);
    if (to == n) return 0;
    Link link;
    link.to = to; link.cost = Flat(from, land) + 24.f + std::max(0.f, p.y - land.y - kFallFree) * 1.5f;
    link.takeoff = from; link.land = land;
    link.speed = speed; link.kind = kLinkGap; link.fails = 0;
    g.nodes[n].links.push_back(link);
    ++g.jumpLinks;
    return 1;
}
// The planned jumps of node n (its eight edges known): up where a lattice edge is blocked, over a gap
// where it is blocked or drops; for a node off the lattice every direction. One direction at a time
// within the frame's trace budget (a direction costs up to about 250 tests with the simulated flight); false: go on next frame.
inline bool FindLinks(Graph& g, int n, const LTVector& dims) {
    if (g.nodes[n].linksKnown) return true;
    const bool free = g.nodes[n].free;
    const LTVector p = g.nodes[n].p;
    for (int d = g.nodes[n].linksDone; d < 8; ++d) {
        bool up = free, gap = free;
        if (!free) {
            const int e = g.nodes[n].edge[d];
            up = e == -1;
            gap = e == -1 || (e >= 0 && g.nodes[e].p.y < p.y - kStepDown);
        }
        if (up || gap) {
            if (!Afford(260)) return false;
            bool made = up && TryJumpUp(g, n, d, dims);
            if (!made && gap) made = TryGap(g, n, d, dims);
            if (!made && up && TryJumpDown(g, n, d, dims) < 0) return false;   // (its flight next frame)
        }
        g.nodes[n].linksDone = (unsigned char)(d + 1);
    }
    g.nodes[n].linksKnown = true;
    return true;
}

// ---- the player's trail ---------------------------------------------------------------------------
// The lattice node next to feet position p that walks to it (the way from the lattice onto a crumb).
inline void LinkFromLattice(Graph& g, int crumb, const LTVector& dims) {
    const LTVector p = g.nodes[crumb].p;
    const int rx = (int)std::lround(p.x / kCell), rz = (int)std::lround(p.z / kCell);
    for (int i = 0; i < 2; ++i) {
        int ix = rx, iz = rz;
        if (i == 1) { ix = (int)std::floor(p.x / kCell); iz = (int)std::floor(p.z / kCell); if (ix == rx && iz == rz) ++ix; }
        float y, normal;
        if (!Floor(ix * kCell, iz * kCell, p.y + kStepUp, p.y - kStepDown, y, normal) || normal < kMinNormalY) continue;
        const int m = NodeAt(g, ix, iz, y);
        if (m == crumb) continue;
        LTVector b;
        const LTVector from = g.nodes[m].p;
        if (Walk(from, p.x, p.z, dims, kStepDown, b) != kWalkOk || std::fabs(b.y - p.y) > 12.f) continue;
        Link link;
        link.to = crumb; link.cost = Flat(from, p); link.takeoff = from; link.land = p; link.speed = 0.f;
        link.kind = kLinkTrailWalk; link.fails = 0;
        g.nodes[m].links.push_back(link);
        return;
    }
}
// (native port) returns the link's index in the from node (an existing one to the same node: that one)
inline int AddTrailLink(Graph& g, int from, int to, int kind, float speed) {
    if (from < 0 || to < 0 || from == to) return -1;
    for (size_t i = 0; i < g.nodes[from].links.size(); ++i) if (g.nodes[from].links[i].to == to) return (int)i;
    Link link;
    link.to = to;
    link.takeoff = g.nodes[from].p; link.land = g.nodes[to].p;
    const float rise = link.land.y - link.takeoff.y;
    link.cost = Flat(link.takeoff, link.land) + (kind == kLinkTrailJump ? kTrailCost + std::max(0.f, rise) : std::fabs(rise) * .5f);
    link.speed = speed; link.kind = (unsigned char)kind; link.fails = 0;
    g.nodes[from].links.push_back(link);
    return (int)g.nodes[from].links.size() - 1;
}
// A crumb where the player stands: a node off the lattice, linked from the previous one (he walked
// there; back as well when it is not a fall) and from the lattice next to it.
inline int AddCrumb(Graph& g, PlayerTrail& tr, const LTVector& feet, const LTVector& dims) {
    const int c = FreeNodeAt(g, feet);
    if (c == tr.crumb) return c;
    if (g.nodes[c].links.empty() && g.nodes[c].edge[0] == -2) { LinkFromLattice(g, c, dims); ++g.crumbs; }
    if (tr.crumb >= 0) {
        const LTVector a = g.nodes[tr.crumb].p, b = g.nodes[c].p;
        if (Flat(a, b) < 96.f && b.y > a.y - kStepDown && b.y < a.y + kStepUp) {
            AddTrailLink(g, tr.crumb, c, kLinkTrailWalk, 0.f);
            AddTrailLink(g, c, tr.crumb, kLinkTrailWalk, 0.f);
        }
    }
    tr.crumb = c;
    PlayerTrail::Print print;
    print.t = g_pLTServer->GetTime(); print.node = c;
    tr.prints.push_back(print);
    if (tr.prints.size() > 600 || (tr.prints.size() > 1 && print.t - tr.prints.front().t > 40.f))
        tr.prints.erase(tr.prints.begin(), tr.prints.begin() + std::max<size_t>(1, tr.prints.size() / 10));
    return c;
}
// The player's box resting on a floor (centre or a corner within 6 of the feet).
inline bool OnFloor(const LTVector& feet, const LTVector& dims) {
    const float r = dims.x * .8f;
    const float off[5][2] = { { 0.f, 0.f }, { r, r }, { -r, r }, { r, -r }, { -r, -r } };
    for (const auto& o : off) {
        float y, n;
        if (Floor(feet.x + o[0], feet.z + o[1], feet.y + 4.f, feet.y - 6.f, y, n)) return true;
    }
    return false;
}
// Once per server frame: where each player is, crumbs on his way, and each jump of his that gets him
// onto a ledge or over a gap becomes a link from his take-off to his landing (he proved it can be done).
inline void Observe(const LTVector& botDims) {
    Graph& g = TheGraph();
    const float now = g_pLTServer->GetTime();
    if (g.observed == now) return;
    g.observed = now;
    for (CPlayerObj* player : CPlayerObj::GetPlayerObjList()) {
        if (!player || player->IsDead() || player->GetTeam() == TEAM_OBSERVER) continue;
        PlayerTrail* tr = NULL;
        for (PlayerTrail& t : g.trails) if (t.h == player->m_hObject) tr = &t;
        if (!tr) { g.trails.push_back(PlayerTrail()); tr = &g.trails.back(); tr->h = player->m_hObject; }
        LTVector pos, dims;
        g_pLTServer->GetObjectPos(player->m_hObject, &pos);
        g_pPhysicsLT->GetObjectDims(player->m_hObject, &dims);
        const LTVector feet(pos.x, pos.y - dims.y, pos.z);
        const float dt = now - tr->t;
        if (tr->t < 0.f || dt <= 0.f || dt > .5f || Flat(feet, tr->feet) > 150.f || std::fabs(feet.y - tr->feet.y) > 150.f) {
            // the first look, or a teleport / respawn: a new trail from here
            tr->grounded = true; tr->jumping = false; tr->crumb = -1; tr->vel = LTVector(0.f, 0.f, 0.f);
            tr->ground.clear(); tr->air.clear();
        } else {
            tr->vel = tr->vel * .5f + (feet - tr->feet) * (.5f / dt);
        }
        bool grounded = OnFloor(feet, dims);
        // a jump still rising does not land (a corner brushing a lower step of the ledge on the way up)
        if (!tr->grounded && tr->jumping && tr->vel.y > 20.f) grounded = false;
        if (tr->grounded && !grounded) {
            tr->takeoff = tr->groundFeet; tr->takeoffVel = tr->vel; tr->airStart = now;
            tr->jumping = tr->vel.y > 120.f;
            // (native port) his flight from the last frame he stood on the floor
            tr->takeoffT = tr->t; tr->crouchAt = -1.f;
            tr->air.clear();
            tr->air.push_back(FlightSample{0.f, tr->groundFeet});
        }
        if (!grounded) {
            if (!tr->air.empty() && tr->air.size() < 400) tr->air.push_back(FlightSample{now - tr->takeoffT, feet});
            if (tr->crouchAt < 0.f && tr->standDims > 0.f && dims.y < tr->standDims - 3.f) tr->crouchAt = now - tr->takeoffT;
        }
        // (off the floor a moment before the jump, on the edge of a stair: rising fast soon after is the jump)
        if (!grounded && !tr->jumping && tr->vel.y > 150.f && now - tr->airStart < .25f) {
            tr->jumping = true;
            tr->takeoffVel = tr->vel;
        }
        if (!tr->grounded && grounded) {
            const float rise = feet.y - tr->takeoff.y, flat = Flat(feet, tr->takeoff);
            if (rise > 8.f || flat > 48.f)
                Log("player lands at (%.0f %.0f %.0f), %.0f above and %.0f from where he left the floor, %.2f s in the air%s", feet.x,
                    feet.y, feet.z, rise, flat, now - tr->airStart, tr->jumping ? ", a jump" : "");
            // (native port) a jump over a gap counts however short: the floor under the middle of his flight
            // more than a step below both its ends (a gap jump of 70 onto a shelving top 20 up was left out)
            bool overGap = false;
            if (tr->jumping && flat > 24.f && rise <= kJumpApex + kCrouchLift) {
                const LTVector mid = (tr->takeoff + feet) * .5f;
                const float top = std::min(tr->takeoff.y, feet.y);
                float my, mn;
                overGap = !Floor(mid.x, mid.z, top + 2.f, top - 400.f, my, mn) || my < top - kStepDown - 10.f;
            }
            if (tr->jumping && now - tr->airStart < 2.f && rise <= kJumpApex + kCrouchLift && (rise > kStepUp - 4.f || flat > 72.f || overGap)) {
                // his take-off and landing as crumbs, the jump between them
                const int from = tr->crumb >= 0 && Flat(g.nodes[tr->crumb].p, tr->takeoff) < 8.f ? tr->crumb : AddCrumb(g, *tr, tr->takeoff, botDims);
                tr->crumb = -1;
                const int to = AddCrumb(g, *tr, feet, botDims);
                const float speed = std::sqrt(tr->takeoffVel.x * tr->takeoffVel.x + tr->takeoffVel.z * tr->takeoffVel.z);
                const int index = AddTrailLink(g, from, to, kLinkTrailJump, std::min(std::max(speed, 60.f), kAirSpeedMax));
                ++g.trailJumps; ++g.version;
                // (his footprints: the landing came by this jump)
                if (index >= 0 && !tr->prints.empty() && tr->prints.back().node == to) { tr->prints.back().from = from; tr->prints.back().link = index; }
                // (native port) his flight, for the bots to copy: the run-up (where he was 0.3 s before
                // the take-off), the take-off velocity, the crouch, the feet in the air up to the landing
                if (index >= 0 && tr->air.size() >= 3) {
                    Flight f;
                    f.takeoff = tr->takeoff;
                    f.vel = LTVector(tr->takeoffVel.x, 0.f, tr->takeoffVel.z);
                    f.crouchAt = tr->crouchAt;
                    f.samples = tr->air;
                    f.samples.push_back(FlightSample{now - tr->takeoffT, feet});
                    f.duration = now - tr->takeoffT;
                    f.runFrom = tr->takeoff;
                    float runT = 0.f;
                    for (size_t i = tr->ground.size(); i-- > 0;) {
                        const FlightSample& s = tr->ground[i];
                        if (std::fabs(s.feet.y - tr->takeoff.y) > kStepUp) break;   // (the run-up on his take-off floor)
                        f.runFrom = s.feet; runT = tr->takeoffT - s.t;
                        if (runT >= .3f) break;
                    }
                    f.runSpeed = runT > .05f ? Flat(f.runFrom, f.takeoff) / runT : speed;
                    g.flights.push_back(f);
                    g.nodes[from].links[index].flight = (int)g.flights.size() - 1;
                    g.nodes[from].links[index].takeoff = f.takeoff;
                    g.nodes[from].links[index].fails = 0;   // (a newer flight of his: a fresh start)
                    Log("player flight %d: run-up from (%.0f %.0f %.0f) at %.0f/s, take-off (%.0f %.0f %.0f) at %.0f/s, crouch %s%.2f s, "
                        "%u samples over %.2f s", (int)g.flights.size() - 1, f.runFrom.x, f.runFrom.y, f.runFrom.z, f.runSpeed,
                        f.takeoff.x, f.takeoff.y, f.takeoff.z, speed, f.crouchAt < 0.f ? "none " : "at ", f.crouchAt < 0.f ? 0.f : f.crouchAt,
                        (unsigned)f.samples.size(), f.duration);
                    char text[400];
                    int used = 0;
                    for (size_t i = 0; i < f.samples.size() && used < (int)sizeof(text) - 40; ++i) {
                        const LTVector d = f.samples[i].feet - f.takeoff;
                        used += std::snprintf(text + used, sizeof(text) - used, " %.2f:%.0f,%.0f", f.samples[i].t,
                            std::sqrt(d.x * d.x + d.z * d.z), d.y);
                    }
                    Log("player flight %d (t: across, up):%s", (int)g.flights.size() - 1, text);
                }
                Log("player jump (%.0f %.0f %.0f) -> (%.0f %.0f %.0f): rise %.0f, %.0f across at %.0f/s, trail link %d -> %d",
                    tr->takeoff.x, tr->takeoff.y, tr->takeoff.z, feet.x, feet.y, feet.z, rise, flat, speed, from, to);
            }
            tr->crumb = -1;   // after a fall or a jump the walk goes on from the landing
            tr->jumping = false;
            tr->air.clear();
        }
        if (grounded) {
            // (native port) the last half second on the floor: the run-up of his next jump
            tr->ground.push_back(FlightSample{now, feet});
            while (!tr->ground.empty() && now - tr->ground.front().t > .6f) tr->ground.erase(tr->ground.begin());
            if (dims.y > tr->standDims) tr->standDims = dims.y;
            tr->groundFeet = feet;
            if (tr->crumb < 0 || Flat(feet, g.nodes[tr->crumb].p) > 40.f || std::fabs(feet.y - g.nodes[tr->crumb].p.y) > 20.f)
                AddCrumb(g, *tr, feet, botDims);
        }
        tr->grounded = grounded; tr->feet = feet; tr->t = now;
    }
}

// ---- per bot --------------------------------------------------------------------------------------
struct Rec { float g; int parent; bool closed; int via; };   // via: the parent's link, -1 a lattice edge
struct Search {
    bool active = false;
    LTVector goal;
    std::unordered_map<int, Rec> recs;
    std::priority_queue<std::pair<float, int>> open;
    int start = -1, best = -1, found = -1, expanded = 0;
    float bestH = 1e30f;
    bool exact = false, limit = false;   // limit: gave up after kMaxExpand nodes (else: all reachable seen)
    bool jumps = false;   // planned jumps too (a walk-only search first; this one when walking does not get there)
    float startedAt = 0.f;
};
// a point of the route (its node); a jump's landing carries its link (the node it starts from and
// its index)
struct Waypoint { LTVector p; int node = -1, from = -1, link = -1; };
enum Mode { kIdle, kChase, kHold, kRoam, kUnstick };
struct Agent {
    // physics
    bool airborne = false;
    // the body lines last found clear: from clearFrom along clearDir for clearLen, at floor clearBase
    LTVector clearFrom, clearDir;
    float clearLen = 0.f, clearBase = 0.f;
    float nextInsideCheck = 0.f;   // (BoxInside, now and then)
    HOBJECT self = NULL;           // the bot's own object (not one of the bodies it bumps into)
    bool bodyHeld = false;         // the jump in the air was held back by another body (not the link's fault)
    // the player's run (CMoveMgr): the body's velocity on the floor, the acceleration ramp, the run's
    // direction last frame, and the jump delay (the player's bunny-hop penalty, 0.3 .. 1)
    LTVector groundVel, lastRunDir;
    float accelRamp = 0.f, jumpDelay = 1.f;
    bool running = false;
    bool crouched = false;         // the box is the player's crouched one (half height 40, a crouch jump)
    float onHeadTime = 0.f;        // how long it has stood on another character's head
    LTVector offHeadDir;           // the way off that head its body really moves (EngineExit), until
    float offHeadUntil = 0.f;
    float underTime = 0.f;         // how long another character has stood on its head
    float nextClimb = 0.f;         // (ClimbAhead, at most this often)
    LTVector climbMissAt;          // where a ClimbAhead jump was missed, and when (not again there soon)
    float climbMissTime = -100.f;
    bool climbing = false;         // the jump in the air is a ClimbAhead one
    float vy = 0.f, airTime = 0.f, airFrom = 0.f;
    int hops = 0;               // reactive hops at one spot (two, then no more there)
    LTVector hopPos;
    LTVector airVel, lastGround;
    bool grounded = false;
    // a jump of a link in progress: the landing it aims at, the flight speed, the link; a crouch jump
    // lifts the feet by kCrouchLift once in the air (lift: how much so far)
    bool jumping = false, crouchJump = false;
    LTVector jumpLand;
    float jumpSpeed = 0.f, approachSince = -1.f, lift = 0.f;
    int jumpFrom = -1, jumpLink = -1, jumps = 0, missed = 0;
    int leaps = 0;              // (native port) its take-offs (LeaveFloor: a jump, a hop), for the animation
    bool slowJump = false;      // (native port) it took off slower than the link needs (stunned, slowed): no miss counted
    // (native port) a jump of the player's trail flown as he flew it: his recorded flight (Graph::flights),
    // the bot's offset from his take-off (taken out over the flight); the run-up to his take-off along
    // his own run (approach: the point behind the take-off it runs from, for the link approachFor)
    int replay = -1;
    LTVector replayOffset;
    LTVector approach;
    bool approaching = false;
    long long approachFor = -1;
    // (native port) way out of a spot it cannot walk from: when it last looked, how far
    float nextExit = 0.f, exitRadius = 0.f;
    int boxedIn = 0;
    float lastWhy = -100.f;     // (trace) the last "replans" line
    // plan
    std::vector<Waypoint> route;
    size_t waypoint = 0;
    LTVector routeGoal;
    float routeTime = -100.f, nextPlan = 0.f, nextDirect = 0.f, nextSkip = 0.f;
    bool direct = false, routePartial = false;
    bool trailRoute = false;    // (native port) the route is the player's own way (TrailRoute)
    bool joining = false;       // (native port) the route goes to the nearest point of his way (TrailJoin)
    LTVector partialFor;        // the goal its last search could not reach, and when
    float partialAt = -100.f;
    int routeVersion = 0;
    Search search;
    int lastNode = -1;
    LTVector lastNodeFrom;
    // behaviour
    Mode mode = kIdle;
    LTVector roamGoal;
    bool hasRoam = false;
    float roamUntil = 0.f, nextTargetPick = 0.f;
    float strafeUntil = 0.f, nextStrafe = 0.f;
    LTVector strafeDir;
    float giveUpUntil = 0.f;    // the target cannot be reached from here: roam for a while
    float nextGreedy = 0.f;     // no route yet (searching): a plain step toward the goal when free
    bool greedyOk = false;
    LTVector greedyDir;
    // progress
    LTVector progressPos;
    float progressTime = -1.f, unstickUntil = 0.f, lastStuck = -100.f;
    float lastBlocked = -100.f;    // (native port) when a walk was last blocked (it plans again at once)
    float lastSunk = -100.f;       // (native port) when its body was last found sunk into the floor
    int stuckCount = 0;
    LTVector unstickDir;
    // what it did (animation, trace)
    LTVector moveDir;
    float movedSpeed = 0.f, lastMoveTime = -100.f;
    bool forward = true;
    bool physicsOnly = false;   // the AI state is paused (an animation holds it): gravity only
    // a world with AI volumes: the shipped AI moves the bot until its target is outside the volumes
    // or it stops getting closer; then this navigation drives it (native) until both are inside again
    bool native = false;
    float nextTakeover = 0.f, nativeSince = -100.f, closerSince = -100.f, closest = 1e30f;
};
inline std::map<CAIHuman*, Agent>& Agents() { static std::map<CAIHuman*, Agent> agents; return agents; }
// Bots of the local modes on worlds with AI volumes (the shipped AI moves them): where each was last.
struct Seen { LTVector pos; float lastMove = -100.f; };
inline std::map<const void*, Seen>& SeenBots() { static std::map<const void*, Seen> seen; return seen; }
inline void Forget(CAIHuman* ai) { Agents().erase(ai); SeenBots().erase(ai); }

// A bot of the local modes (One Man Army / TAG).
inline bool LocalBot(CAIObject* ai) {
    return ai && (NativeTagEnabled() || NativeBotOmaEnabled()) && ai->IsBotMode() && !ai->IsDead()
        && dynamic_cast<CAIHuman*>(ai) != NULL;
}
inline void Observe(const LTVector& botDims);
// One Man Army on a world with AI volumes: whether this navigation drives the bot now (TAG's knife bots
// always use it: the shipped AI only walks inside the volumes and stops below a player on a box). It
// takes over when the bot's target (else the nearest player) stands outside every AI volume (on a
// container the shipped AI cannot path onto) or, out of sight, the shipped AI has not got closer to it
// for 2.5 s while more than 250 away; it hands back once the target and the bot are inside volumes
// again, the bot is on the floor and it drove for at least 6 s. Checked every 0.25 s.
inline bool Takeover(CAIHuman* ai) {
    Agent& a = Agents()[ai];
    const float now = g_pLTServer->GetTime();
    Observe(ai->GetDims());   // the player's trail is kept on these worlds too
    if (now < a.nextTakeover) return a.native;
    a.nextTakeover = now + .25f;
    HOBJECT target = ai->HasTarget() ? ai->GetTarget()->GetObject() : NULL;
    const LTVector pos = ai->GetPosition();
    if (!target || !IsCharacter(target)) {
        float nearest = 1e30f;
        target = NULL;
        for (CPlayerObj* player : CPlayerObj::GetPlayerObjList()) {
            if (!player || player->IsDead() || player->GetTeam() == TEAM_OBSERVER) continue;
            LTVector p; g_pLTServer->GetObjectPos(player->m_hObject, &p);
            if ((p - pos).MagSqr() < nearest) { nearest = (p - pos).MagSqr(); target = player->m_hObject; }
        }
    }
    if (!target) return a.native;
    LTVector tpos;
    g_pLTServer->GetObjectPos(target, &tpos);
    const float dist = (tpos - pos).Mag();
    if (dist < a.closest - 24.f) { a.closest = dist; a.closerSince = now; }
    if (now - a.closerSince > 6.f) { a.closest = dist; a.closerSince = now; }   // a fresh start now and then
    const float vertical = ai->GetVerticalThreshold();
    const bool targetIn = g_pAIVolumeMgr->FindContainingVolume(LTNULL, tpos, eAxisAll, vertical, LTNULL) != LTNULL;
    if (!a.native) {
        const bool seen = ai->HasTarget() && ai->GetTarget()->GetObject() == target && ai->GetTarget()->IsVisibleFromEye();
        const bool stalled = dist > 250.f && !seen && now - a.closerSince > 2.5f;
        if (!targetIn || stalled) {
            a.native = true; a.nativeSince = now;
            a.route.clear(); a.search.active = false; a.direct = false; a.lastNode = -1; a.jumping = false;
            a.airborne = false; a.vy = 0.f; a.progressTime = -1.f; a.unstickUntil = 0.f; a.giveUpUntil = 0.f;
            a.lastGround = LTVector(pos.x, pos.y - ai->GetDims().y, pos.z); a.grounded = true;
            Log("bot %p taken over (%s), %.0f from its target", (void*)&a, targetIn ? "no progress" : "target outside the AI volumes", dist);
        }
    } else if (targetIn && !a.airborne && !a.jumping && now - a.nativeSince > 6.f
               && g_pAIVolumeMgr->FindContainingVolume(LTNULL, pos, eAxisAll, vertical, LTNULL) != LTNULL) {
        a.native = false; a.closest = dist; a.closerSince = now;
        Log("bot %p handed back to the shipped AI, %.0f from its target", (void*)&a, dist);
    }
    return a.native;
}
// (native port) A local bot that died in the air: its body falls on (the shipped floor snapping would
// hold it where it died, above a gap or a ledge's foot). CAIHuman::UpdateMovement.
inline bool Falling(CAIObject* ai) {
    if (!ai || !ai->IsDead() || !(NativeTagEnabled() || NativeBotOmaEnabled()) || !ai->IsBotMode()) return false;
    CAIHuman* human = dynamic_cast<CAIHuman*>(ai);
    std::map<CAIHuman*, Agent>::iterator it = human ? Agents().find(human) : Agents().end();
    return it != Agents().end() && it->second.airborne;
}
inline void AirMove(Agent& a, LTVector& feet, float dt, const LTVector& dims);
inline LTVector Fall(CAIHuman* ai, const LTVector& pos) {
    Agent& a = Agents()[ai];
    const LTVector dims = ai->GetDims();
    LTVector feet(pos.x, pos.y - dims.y, pos.z);
    a.jumping = false; a.replay = -1;
    AirMove(a, feet, std::min(std::max(g_pLTServer->GetFrameTime(), 0.f), .1f), dims);
    return LTVector(feet.x, feet.y + dims.y, feet.z);
}
// The hooks' names: CAIObject::Update / UpdateAnimation, CAIHuman::UpdateMovement.
inline bool Driven(CAIObject* ai) {
    if (!LocalBot(ai)) return false;
    if (g_pAIVolumeMgr->GetNumVolumes() == 0 || NativeTagEnabled()) return true;
    return Takeover(dynamic_cast<CAIHuman*>(ai));
}
inline bool Active(CAIObject* ai) { return Driven(ai); }
inline void SetPhysicsOnly(CAIObject* ai, bool only) {
    CAIHuman* human = dynamic_cast<CAIHuman*>(ai);
    if (human) Agents()[human].physicsOnly = only;
}

inline float Rand01() { return (float)(std::rand() % 10000) / 10000.f; }

// A start node for feet position p: the nearest lattice column the bot walks to.
inline int Snap(Graph& g, Agent& a, const LTVector& p, const LTVector& dims) {
    if (a.lastNode >= 0 && a.lastNode < (int)g.nodes.size() && Flat(a.lastNodeFrom, p) < 6.f
        && std::fabs(a.lastNodeFrom.y - p.y) < 6.f)
        return a.lastNode;
    const int bx = (int)std::floor(p.x / kCell), bz = (int)std::floor(p.z / kCell);
    std::vector<std::pair<float, std::pair<int,int>>> columns;
    for (int x = -1; x <= 2; ++x) for (int z = -1; z <= 2; ++z) {
        const int ix = bx + x, iz = bz + z;
        const float dx = ix * kCell - p.x, dz = iz * kCell - p.z;
        columns.push_back(std::make_pair(dx*dx + dz*dz, std::make_pair(ix, iz)));
    }
    std::sort(columns.begin(), columns.end());
    for (size_t i = 0; i < columns.size() && i < 8; ++i) {
        if (!Afford(16)) return -3;
        LTVector b;
        const int ix = columns[i].second.first, iz = columns[i].second.second;
        if (Walk(p, ix * kCell, iz * kCell, dims, kStepDown, b) == kWalkBlocked) continue;
        // (native port) not a node known to lead nowhere (all its edges blocked, no links): the next column
        const auto known = g.index.find(Key(ix, iz, b.y));
        if (known != g.index.end()) {
            const GNode& n = g.nodes[known->second];
            bool open = !n.links.empty();
            for (int d = 0; d < 8 && !open; ++d) open = n.edge[d] != -1;
            if (!open) continue;
        }
        a.lastNode = NodeAt(g, ix, iz, b.y);
        a.lastNodeFrom = p;
        return a.lastNode;
    }
    // squeezed in (a corner, a narrow ledge, a small box it jumped onto): a node of its own right here
    // when it stands on a floor (its own links and edges find the way on), else the nearest column
    // with a floor near the feet; the walk there is left to the ground steps (they slide past corners)
    float fy, fn;
    if (Floor(p.x, p.z, p.y + 4.f, p.y - 4.f, fy, fn) && fn >= kMinNormalY) {
        a.lastNode = FreeNodeAt(g, LTVector(p.x, fy, p.z));
        a.lastNodeFrom = p;
        return a.lastNode;
    }
    for (size_t i = 0; i < columns.size() && i < 4; ++i) {
        float y, normal;
        const int ix = columns[i].second.first, iz = columns[i].second.second;
        if (!Floor(ix * kCell, iz * kCell, p.y + kStepUp, p.y - kStepDown, y, normal) || normal < kMinNormalY) continue;
        a.lastNode = NodeAt(g, ix, iz, y);
        a.lastNodeFrom = p;
        return a.lastNode;
    }
    return -1;
}

inline void StartSearch(Search& s, int start, const LTVector& goal, bool jumps) {
    s.recs.clear(); s.open = decltype(s.open)();
    s.active = true; s.goal = goal; s.start = start; s.best = start; s.found = -1; s.expanded = 0; s.exact = false; s.limit = false;
    s.jumps = jumps;
    s.startedAt = g_pLTServer->GetTime();
    Graph& g = TheGraph();
    s.bestH = Flat(g.nodes[start].p, goal) + 3.f * std::fabs(g.nodes[start].p.y - goal.y);
    s.recs[start] = Rec{0.f, -1, false, -1};
    s.open.push(std::make_pair(-s.bestH * kHeuristic, start));
}
inline int MaxFails(const Link& l) { return l.kind == kLinkTrailJump || l.kind == kLinkTrailWalk ? 3 : 2; }
// Runs the search for one frame. True when it finished (s.found / s.best set).
inline bool RunSearch(Search& s, const LTVector& dims, int reserve = 0) {
    Graph& g = TheGraph();
    // (native port) one that has waited 3 s in line without a step of its own goes on like the first
    // (a run of searches before it, each taking its 6 s, kept a bot standing half a minute)
    if (reserve > 0 && s.expanded == 0 && g_pLTServer->GetTime() - s.startedAt > 3.f) reserve = 0;
    for (int budget = 0; budget < 160 && s.active; ++budget) {
        // (native port) a bot that is not first in line leaves `reserve` tests of the frame for it
        if (reserve > 0 && !Afford(reserve + 300)) return false;
        // (native port) and no search runs longer than 6 s (a cold graph, a goal it cannot reach): the
        // nearest point found so far then, and the next one starts warmer
        if (s.open.empty() || s.expanded > (s.jumps ? kMaxExpand : kWalkOnlyExpand) || g_pLTServer->GetTime() - s.startedAt > 6.f) {
            s.limit = !s.open.empty(); s.active = false; break;
        }
        const int n = s.open.top().second;
        Rec& rec = s.recs[n];
        if (rec.closed) { s.open.pop(); continue; }
        const LTVector p = g.nodes[n].p;
        // the nearest point when the goal cannot be reached: height counts three times (not the
        // floor right under a target on a gallery, but the way up to it)
        const float h = Flat(p, s.goal) + 3.f * std::fabs(p.y - s.goal.y);
        if (h < s.bestH) { s.bestH = h; s.best = n; }
        if (Flat(p, s.goal) < 36.f && std::fabs(p.y - s.goal.y) < 40.f) { s.found = n; s.active = false; s.exact = true; break; }
        if (Flat(p, s.goal) < 110.f && std::fabs(p.y - s.goal.y) < 60.f) {
            if (!Afford(16)) return false;
            LTVector b;
            if (Walk(p, s.goal.x, s.goal.z, dims, kStepDown, b) != kWalkBlocked && std::fabs(b.y - s.goal.y) < 40.f) {
                s.found = n; s.active = false; s.exact = true; break;
            }
        }
        // every neighbour and the node's jumps must be known (or affordable) before it is closed
        for (int d = 0; d < 8; ++d) if (g.nodes[n].edge[d] == -2 && !Afford(16 * (8 - d))) return false;
        for (int d = 0; d < 8; ++d) if (Neighbor(g, n, d, dims) == -3) return false;
        if (s.jumps && !FindLinks(g, n, dims)) return false;
        s.open.pop();
        s.recs[n].closed = true;
        ++s.expanded;
        const float gn = s.recs[n].g;
        for (int d = 0; d < 8; ++d) {
            const int m = g.nodes[n].edge[d];
            if (m < 0) continue;
            const float cost = gn + g.nodes[n].cost[d];
            auto found = s.recs.find(m);
            if (found != s.recs.end() && (found->second.closed || found->second.g <= cost)) continue;
            s.recs[m] = Rec{cost, n, false, -1};
            s.open.push(std::make_pair(-(cost + kHeuristic * (g.nodes[m].p - s.goal).Mag()), m));
        }
        for (size_t j = 0; j < g.nodes[n].links.size(); ++j) {
            const Link& l = g.nodes[n].links[j];
            if (l.fails >= MaxFails(l) || (!s.jumps && (l.kind == kLinkUp || l.kind == kLinkGap))) continue;
            const int m = l.to;
            const float cost = gn + l.cost + 250.f * l.fails;
            auto found = s.recs.find(m);
            if (found != s.recs.end() && (found->second.closed || found->second.g <= cost)) continue;
            s.recs[m] = Rec{cost, n, false, (int)j};
            s.open.push(std::make_pair(-(cost + kHeuristic * (g.nodes[m].p - s.goal).Mag()), m));
        }
    }
    if (s.active) return false;
    if (s.found < 0) s.found = s.best;
    return true;
}

// A link that did not work out once more (two misses and the planner leaves it out).
inline void Missed(int from, int index) {
    Graph& g = TheGraph();
    if (from < 0 || from >= (int)g.nodes.size() || index < 0 || index >= (int)g.nodes[from].links.size()) return;
    Link& l = g.nodes[from].links[index];
    if (l.fails < 255) ++l.fails;
}
inline const Link* LinkOf(const Waypoint& w) {
    Graph& g = TheGraph();
    if (w.from < 0 || w.from >= (int)g.nodes.size() || w.link < 0 || w.link >= (int)g.nodes[w.from].links.size()) return NULL;
    return &g.nodes[w.from].links[w.link];
}
inline bool IsJump(const Waypoint& w) {
    const Link* l = LinkOf(w);
    return l && l->kind != kLinkTrailWalk;
}

// (native port, trace) why the bot dropped its route, at most four lines a second per bot
inline void Replans(Agent& a, const char* why, const LTVector& feet, const LTVector& at) {
    const float now = g_pLTServer->GetTime();
    if (now - a.lastWhy < .25f) return;
    a.lastWhy = now;
    Log("bot %p replans (%s) at (%.0f %.0f %.0f), waypoint (%.0f %.0f %.0f)", (void*)&a, why, feet.x, feet.y, feet.z, at.x, at.y, at.z);
}
inline void TakeRoute(Agent& a, const LTVector& feet, float now) {
    Graph& g = TheGraph();
    Search& s = a.search;
    std::vector<Waypoint> route;
    for (int n = s.found; n >= 0; n = s.recs[n].parent) {
        Waypoint w;
        w.p = g.nodes[n].p;
        w.node = n;
        const Rec& rec = s.recs[n];
        if (rec.via >= 0 && rec.parent >= 0) { w.from = rec.parent; w.link = rec.via; }
        route.push_back(w);
    }
    std::reverse(route.begin(), route.end());
    if (s.exact) { Waypoint w; w.p = s.goal; route.push_back(w); }
    a.route = route;
    a.trailRoute = false;
    a.routeGoal = s.goal;
    a.routePartial = !s.exact;
    a.routeTime = now;
    a.routeVersion = g.version;
    a.approachSince = -1.f;
    // the search started where the bot was a moment ago: go on from the nearest point (never past a jump)
    a.waypoint = 0;
    float best = 1e30f;
    for (size_t i = 0; i < a.route.size() && i < 6; ++i) {
        const float d = Flat(a.route[i].p, feet) + std::fabs(a.route[i].p.y - feet.y);
        if (d < best) { best = d; a.waypoint = i; }
        if (IsJump(a.route[i])) break;
    }
}

// (native port) A route along the player's own way (PlayerTrail::prints): from the latest of his
// footprints up to time `until` that the bot can walk to from where it stands, over each footprint
// after it up to `until`, his jumps where he jumped (TakeOff then copies his flight) and the falls he
// took. It ends before a footprint he did not walk or jump to (a teleport, a respawn) and before a jump
// of his that failed for the bots. False when none of his footprints is near or it is far longer than
// the plain distance (the planner then).
inline bool TrailRoute(Agent& a, HOBJECT of, const LTVector& feet, const LTVector& dims, float until, const LTVector& goal, float now) {
    Graph& g = TheGraph();
    const PlayerTrail* tr = NULL;
    for (const PlayerTrail& t : g.trails) if (t.h == of) tr = &t;
    if (!tr || tr->prints.size() < 2) return false;
    const std::vector<PlayerTrail::Print>& pr = tr->prints;
    int last = (int)pr.size() - 1;
    while (last >= 0 && pr[last].t > until + .05f) --last;
    if (last < 1) return false;
    // the latest footprint near the bot that it walks to (four walk tests at most)
    int first = -1, tests = 0;
    for (int i = last; i >= 0 && tests < 4 && until - pr[i].t < 25.f; --i) {
        const LTVector p = g.nodes[pr[i].node].p;
        const float d = Flat(p, feet);
        if (d > 220.f || std::fabs(p.y - feet.y) > 60.f) continue;
        if (d < 24.f && std::fabs(p.y - feet.y) < 20.f) { first = i; break; }
        if (!Afford(24)) return false;
        ++tests;
        LTVector b;
        if (Walk(feet, p.x, p.z, dims, kStepDown, b) == kWalkOk && std::fabs(b.y - p.y) < 20.f) { first = i; break; }
    }
    if (first < 0 || first >= last) return false;
    std::vector<Waypoint> route;
    float length = Flat(feet, g.nodes[pr[first].node].p);
    int jumps = 0;
    for (int i = first; i <= last; ++i) {
        const LTVector p = g.nodes[pr[i].node].p;
        Waypoint w;
        w.p = p; w.node = pr[i].node;
        if (i > first) {
            const LTVector q = g.nodes[pr[i - 1].node].p;
            const Link* jump = NULL;
            if (pr[i].from >= 0 && pr[i].from < (int)g.nodes.size() && pr[i].link >= 0 && pr[i].link < (int)g.nodes[pr[i].from].links.size())
                jump = &g.nodes[pr[i].from].links[pr[i].link];
            if (jump) {
                if (jump->fails >= MaxFails(*jump) || jump->to != pr[i].node) break;
                w.from = pr[i].from; w.link = pr[i].link;
                ++jumps;
            } else {
                // he walked (a step within the stairs' height) or fell (within a safe drop)
                const float dy = p.y - q.y;
                if (dy > kStepUp || dy < -kMaxDrop || Flat(p, q) > (dy < -kStepDown ? 200.f : 110.f)) break;
            }
            length += Flat(p, q) + std::fabs(p.y - q.y);
        }
        route.push_back(w);
    }
    if (route.size() < 2) return false;
    // while it sees him: on to where he stands from his last footprint
    if (Flat(route.back().p, goal) < 150.f && std::fabs(route.back().p.y - goal.y) < 40.f) {
        Waypoint w;
        w.p = goal;
        route.push_back(w);
        length += Flat(route[route.size() - 2].p, goal);
    }
    const LTVector end = route.back().p;
    if (length > 2.5f * (Flat(feet, end) + std::fabs(end.y - feet.y)) + 500.f) return false;   // a long way round: the planner
    a.route = route;
    a.trailRoute = true;
    a.waypoint = 0;
    a.routeGoal = goal;
    a.routePartial = false;
    a.routeTime = now;
    a.routeVersion = g.version;
    a.approachSince = -1.f;
    Log("bot %p follows the player's way: %d footprints, %d of his jumps, %.0f long, to (%.0f %.0f %.0f)", (void*)&a,
        (int)route.size(), jumps, length, end.x, end.y, end.z);
    return true;
}
// (native port) The footprint of the player's way (up to `until`, the last 25 s) nearest to the bot: where
// a bot that cannot plan its own way to him joins his (and then follows it, TrailRoute).
inline bool TrailJoin(HOBJECT of, const LTVector& feet, float until, LTVector& join) {
    Graph& g = TheGraph();
    const PlayerTrail* tr = NULL;
    for (const PlayerTrail& t : g.trails) if (t.h == of) tr = &t;
    if (!tr || tr->prints.size() < 2) return false;
    float best = 1e30f;
    for (const PlayerTrail::Print& p : tr->prints) {
        if (p.t > until + .05f || until - p.t > 25.f) continue;
        const LTVector q = g.nodes[p.node].p;
        const float d = Flat(q, feet) + 2.f * std::fabs(q.y - feet.y);
        if (d < best) { best = d; join = q; }
    }
    return best < 1500.f;
}
// (native port) Another bot's fresh, complete route to about the same goal, from the latest point of it
// this bot walks to: bots after the same target do not each plan the same way again (eight searches on a
// cold graph at a match start). Never from a jump's landing (it may be up on a ledge).
inline bool ShareRoute(Agent& a, const LTVector& feet, const LTVector& dims, const LTVector& goal, float now) {
    for (std::map<CAIHuman*, Agent>::iterator it = Agents().begin(); it != Agents().end(); ++it) {
        const Agent& o = it->second;
        if (&o == &a || o.route.size() < 2 || o.routePartial || o.joining || now - o.routeTime > 4.f
            || Flat(o.routeGoal, goal) > 120.f || std::fabs(o.routeGoal.y - goal.y) > 60.f) continue;
        int tests = 0;
        for (int i = (int)o.route.size() - 1; i >= 0 && tests < 3; --i) {
            const Waypoint& w = o.route[i];
            if (IsJump(w)) continue;
            const float d = Flat(w.p, feet);
            if (d > 220.f || std::fabs(w.p.y - feet.y) > 40.f) continue;
            if (!Afford(24)) return false;
            ++tests;
            LTVector b;
            if (d < 24.f || (Walk(feet, w.p.x, w.p.z, dims, kStepDown, b) == kWalkOk && std::fabs(b.y - w.p.y) < 20.f)) {
                a.route.assign(o.route.begin() + i, o.route.end());
                a.trailRoute = o.trailRoute;
                a.routeGoal = o.routeGoal;
                a.routePartial = false;
                a.routeTime = now;
                a.routeVersion = TheGraph().version;
                a.waypoint = 0;
                a.approachSince = -1.f;
                Log("bot %p takes another bot's way: %d points from (%.0f %.0f %.0f)", (void*)&a, (int)a.route.size(), w.p.x, w.p.y, w.p.z);
                return true;
            }
        }
    }
    return false;
}
// (native port) whether this bot's search is the oldest one running: it may use the frame's whole budget,
// the others what it leaves. First come, first served: each search ends soon (they are bounded) and
// the bots get their ways one after the other, instead of all of them waiting for all of the searches
// (a share for each every frame) or a bot early in the update order holding the budget for good.
inline bool FirstInLine(const Agent& me) {
    for (std::map<CAIHuman*, Agent>::iterator it = Agents().begin(); it != Agents().end(); ++it) {
        const Agent& o = it->second;
        if (&o == &me || !o.search.active) continue;
        if (o.search.startedAt < me.search.startedAt || (o.search.startedAt == me.search.startedAt && &o < &me)) return false;
    }
    return true;
}

// The character the bot goes after: its own target while that lives, else the nearest enemy.
inline CCharacter* Living(HOBJECT h) {
    if (!h || !IsCharacter(h)) return NULL;
    CCharacter* c = dynamic_cast<CCharacter*>(g_pLTServer->HandleToObject(h));
    return c && !c->IsDead() ? c : NULL;
}
inline CCharacter* PickTarget(CAIHuman* ai, Agent& a, float now) {
    CCharacter* current = ai->HasTarget() ? Living(ai->GetTarget()->GetObject()) : NULL;
    if (current && (!IsPlayer(current->m_hObject) || current->GetTeam() != TEAM_OBSERVER)) return current;
    if (now < a.nextTargetPick) return NULL;
    a.nextTargetPick = now + .5f;
    const LTVector pos = ai->GetPosition();
    CCharacter* best = NULL;
    float nearest = 1e30f;
    for (CPlayerObj* player : CPlayerObj::GetPlayerObjList()) {
        if (!player || player->IsDead() || player->GetTeam() == TEAM_OBSERVER) continue;
        LTVector p; g_pLTServer->GetObjectPos(player->m_hObject, &p);
        const float d = (p - pos).MagSqr();
        if (d < nearest) { nearest = d; best = player; }
    }
    if (NativeBotOmaEnabled()) {
        for (CAIObject* other : CAIObject::GetAIList()) {
            if (other == ai || other->IsDead() || !other->IsBotMode()) continue;
            const float d = (other->GetPosition() - pos).MagSqr();
            if (d < nearest) { nearest = d; best = other; }
        }
    }
    if (best) ai->Target(best->m_hObject);
    return best;
}

// ---- the player's physics (native port) ------------------------------------------------------------
// A bot moves like an extra player (user 2026-11-02): its box goes where it wants to through the engine's
// own player physics (MoveObject -> MovePlayerTo, what moves the player's box: the world and world models,
// the other characters' boxes, stair steps of StairStepHeight, standing on whatever is under the box,
// sliding along walls). The bot only decides where it wants its body to go (its run; its jump's flight
// with the player's take-off speed, gravity and air control) and reads back what the body really did.
// CA_BOT_OWN_PHYSICS=1: the navigation's own collision tests instead (the old way, for comparison).
inline bool EnginePhysics() {
    static const bool own = std::getenv("CA_BOT_OWN_PHYSICS") && !std::strcmp(std::getenv("CA_BOT_OWN_PHYSICS"), "1");
    return !own;
}
// the bot's object collides as the player's: solid, stair steps, the player physics (FLAG2_PLAYERCOLLIDE,
// as CPlayerObj sets it), not through the world (the shipped AI moves with FLAG_GOTHRUWORLD); gravity
// stays the bot's own (the player's 1100, not the world's)
inline void PlayerBody(HOBJECT h) {
    uint32 f = 0, f2 = 0;
    g_pCommonLT->GetObjectFlags(h, OFT_Flags, f);
    g_pCommonLT->GetObjectFlags(h, OFT_Flags2, f2);
    const uint32 want = (f & ~(FLAG_GOTHRUWORLD | FLAG_GRAVITY)) | FLAG_SOLID | FLAG_STAIRSTEP;
    if (want != f) g_pCommonLT->SetObjectFlags(h, OFT_Flags, want, FLAGMASK_ALL);
    if ((f2 & (FLAG2_PLAYERCOLLIDE | FLAG2_SERVERDIMS)) != (FLAG2_PLAYERCOLLIDE | FLAG2_SERVERDIMS))
        g_pCommonLT->SetObjectFlags(h, OFT_Flags2, f2 | FLAG2_PLAYERCOLLIDE | FLAG2_SERVERDIMS, FLAGMASK_ALL);
}
// (native port) Out of the player's crouch after a crouch jump, as CMoveMgr::UpdateCrouchDims does: the
// box grows back to its standing height with the feet where they are (the centre 10 up), when there is
// room above the head; else it stays crouched and tries again. True: standing.
inline bool StandUp(HOBJECT h, float crouchLift) {
    LTVector c, d;
    g_pLTServer->GetObjectPos(h, &c);
    g_pPhysicsLT->GetObjectDims(h, &d);
    LTVector up(c.x, c.y + crouchLift, c.z);
    g_pLTServer->MoveObject(h, &up);
    LTVector got;
    g_pLTServer->GetObjectPos(h, &got);
    if (got.y < c.y + crouchLift - .1f || std::fabs(got.x - c.x) > .1f || std::fabs(got.z - c.z) > .1f) {
        g_pLTServer->SetObjectPos(h, &c);   // (no room: still crouched)
        return false;
    }
    LTVector stand(d.x, d.y + crouchLift, d.z);
    g_pPhysicsLT->SetObjectDims(h, &stand, 0);
    return true;
}
// the body sent to feet position want; the feet position it reached
inline LTVector EngineMove(HOBJECT h, const LTVector& want, const LTVector& dims) {
    LTVector c(want.x, want.y + dims.y, want.z);
    g_pLTServer->MoveObject(h, &c);
    LTVector p;
    g_pLTServer->GetObjectPos(h, &p);
    return LTVector(p.x, p.y - dims.y, p.z);
}

// (native port) A way out for a stuck body through the player physics itself: the body's real moves of
// 24 units in twelve directions (MoveObject, the box put back after each), then down to where it would
// stand there (off a lip it falls), the one that gets furthest and nearest the goal (height three
// times). Where the planner's ray tests and the engine's box collision disagree (a player clip, a beam
// the rays miss, a lip the box rests on) only the body's own moves tell the way out. True: dir is that
// way (the body stays where it was).
inline bool EngineExit(HOBJECT h, const LTVector& feet, const LTVector& dims, const LTVector& goal, LTVector& dir) {
    const LTVector c(feet.x, feet.y + dims.y, feet.z);
    float bestScore = 1e30f;
    bool found = false;
    const float base = 6.2831853f * Rand01();
    for (int i = 0; i < 12; ++i) {
        const float an = base + i * .5235988f;
        const LTVector d(std::cos(an), 0.f, std::sin(an));
        LTVector to = c + d * 24.f;
        g_pLTServer->SetObjectPos(h, const_cast<LTVector*>(&c));
        g_pLTServer->MoveObject(h, &to);
        LTVector got;
        g_pLTServer->GetObjectPos(h, &got);
        const float moved = Flat(got, c);
        if (moved < 10.f) continue;
        LTVector down(got.x, got.y - 48.f, got.z);
        g_pLTServer->MoveObject(h, &down);
        g_pLTServer->GetObjectPos(h, &got);
        const LTVector f(got.x, got.y - dims.y, got.z);
        const float score = Flat(f, goal) + 3.f * std::fabs(f.y - goal.y) - 2.f * moved;
        if (score < bestScore) { bestScore = score; dir = d; found = true; }
    }
    g_pLTServer->SetObjectPos(h, const_cast<LTVector*>(&c));
    return found;
}

// ---- other bodies (native port) ----------------------------------------------------------------------
// The characters are solid to each other in CA (user 2026-10-30): a body does not walk or fly into
// another one's box (the player's or another bot's), it slides past it, and it stands on another's head
// like on a floor (from there onto a container). The planner leaves them out (they move).
struct BodyBox { HOBJECT h; LTVector feet, dims; };
// the living characters' boxes this frame
inline const std::vector<BodyBox>& BodyBoxes() {
    static std::vector<BodyBox> boxes;
    static float at = -1.f;
    const float now = g_pLTServer->GetTime();
    if (at == now) return boxes;
    at = now;
    boxes.clear();
    auto add = [](HOBJECT h) {
        if (!NativeBotBrain::Alive(h)) return;
        BodyBox b;
        b.h = h;
        LTVector p;
        g_pLTServer->GetObjectPos(h, &p);
        g_pPhysicsLT->GetObjectDims(h, &b.dims);
        b.feet = LTVector(p.x, p.y - b.dims.y, p.z);
        boxes.push_back(b);
    };
    for (CPlayerObj* player : CPlayerObj::GetPlayerObjList())
        if (player) add(player->m_hObject);
    for (CAIObject* ai : CAIObject::GetAIList())
        if (ai) add(ai->m_hObject);
    return boxes;
}
// Another character's box in the way of a body moving from feet `from` to feet `to`: the boxes overlap
// on the floor plane and in height at `to`, and the move brings them closer (a body that already
// overlaps one may move out). A body above another's head, or below its feet, is not in its way.
inline bool BodyInWay(HOBJECT self, const LTVector& from, const LTVector& to, const LTVector& dims) {
    for (const BodyBox& b : BodyBoxes()) {
        if (b.h == self) continue;
        const float reach = dims.x + b.dims.x - .5f;
        const float dx = std::fabs(to.x - b.feet.x), dz = std::fabs(to.z - b.feet.z);
        if (dx >= reach || dz >= reach) continue;
        if (to.y >= b.feet.y + 2.f * b.dims.y - 3.f || to.y + 2.f * dims.y <= b.feet.y + 3.f) continue;
        const float before = std::max(std::fabs(from.x - b.feet.x), std::fabs(from.z - b.feet.z));
        if (std::max(dx, dz) < before) return true;
    }
    return false;
}
// Another character standing where a body's box would be at feet p (a jump's landing taken).
inline bool BodyAt(HOBJECT self, const LTVector& p, const LTVector& dims) {
    for (const BodyBox& b : BodyBoxes()) {
        if (b.h == self) continue;
        const float reach = dims.x + b.dims.x;
        if (std::fabs(p.x - b.feet.x) >= reach || std::fabs(p.z - b.feet.z) >= reach) continue;
        if (p.y >= b.feet.y + 2.f * b.dims.y - 3.f || p.y + 2.f * dims.y <= b.feet.y + 3.f) continue;
        return true;
    }
    return false;
}
// The character whose head a body standing at feet p stands on (its feet position in under), if any.
inline bool BodyUnder(HOBJECT self, const LTVector& p, const LTVector& dims, LTVector& under) {
    for (const BodyBox& b : BodyBoxes()) {
        if (b.h == self) continue;
        const float reach = dims.x + b.dims.x - 1.f;
        if (std::fabs(p.x - b.feet.x) >= reach || std::fabs(p.z - b.feet.z) >= reach) continue;
        if (std::fabs(p.y - (b.feet.y + 2.f * b.dims.y)) > 3.f) continue;
        under = b.feet;
        return true;
    }
    return false;
}
// The character standing on the head of a body at feet p (its feet position in over), if any.
inline bool BodyOver(HOBJECT self, const LTVector& p, const LTVector& dims, LTVector& over) {
    for (const BodyBox& b : BodyBoxes()) {
        if (b.h == self) continue;
        const float reach = dims.x + b.dims.x - 1.f;
        if (std::fabs(p.x - b.feet.x) >= reach || std::fabs(p.z - b.feet.z) >= reach) continue;
        if (std::fabs(b.feet.y - (p.y + 2.f * dims.y)) > 3.f) continue;
        over = b.feet;
        return true;
    }
    return false;
}
// The highest head (top of a character's box) under a body's box at (x, z) between y = bottom and
// y = top: a floor to stand on.
inline bool BodyTop(HOBJECT self, float x, float z, float top, float bottom, const LTVector& dims, float& y) {
    bool found = false;
    for (const BodyBox& b : BodyBoxes()) {
        if (b.h == self) continue;
        const float reach = dims.x + b.dims.x - 2.f;
        if (std::fabs(x - b.feet.x) >= reach || std::fabs(z - b.feet.z) >= reach) continue;
        const float head = b.feet.y + 2.f * b.dims.y;
        if (head > top || head < bottom || (found && head <= y)) continue;
        y = head;
        found = true;
    }
    return found;
}

// ---- physics --------------------------------------------------------------------------------------
// One ground step of up to kSubStep from feet toward dir. 0: blocked (wall, too steep, a step too
// high, a ledge it should not leave), 1: walked, 2: walked off a ledge (now falling).
inline int GroundStep(Agent& a, LTVector& feet, const LTVector& dir, float step, float speed, const LTVector& dims, bool allowDrop) {
    LTVector next = feet + dir * step;
    // (native port) another character's box: not into it (it slides past, GroundMove)
    if (BodyInWay(a.self, feet, LTVector(next.x, feet.y, next.z), dims)) return 0;
    // keep the body (its radius ahead) off walls, low obstacles and railings: knee, waist and head
    // lines from the higher of the two floors (a stair or ramp ahead is not a wall)
    const LTVector ahead = next + dir * (dims.x * .9f);
    float y, normal;
    bool floor = Floor(next.x, next.z, feet.y + kStepUp, feet.y - kStepDown - 1.f, y, normal);
    // (native port) another's head under the box within a step: a floor too
    float headY;
    if (BodyTop(a.self, next.x, next.z, feet.y + kStepUp, feet.y - kStepDown - 1.f, dims, headY) && (!floor || headY > y)) {
        y = headY; normal = 1.f; floor = true;
    }
    // (native port) the whole box; the lines are tested 16 units further than this step needs and the
    // clear stretch is remembered, so at a high frame rate the next steps need no new tests
    const float base = floor ? std::max(feet.y, y) : feet.y;
    const LTVector rel(feet.x - a.clearFrom.x, 0.f, feet.z - a.clearFrom.z);
    const bool known = a.clearLen > 0.f && std::fabs(base - a.clearBase) < 1.f && dir.Dot(a.clearDir) > .9995f
        && std::fabs(rel.x * a.clearDir.z - rel.z * a.clearDir.x) < .5f
        && (ahead.x - a.clearFrom.x) * a.clearDir.x + (ahead.z - a.clearFrom.z) * a.clearDir.z <= a.clearLen;
    if (!known) {
        a.clearLen = 0.f;
        const LTVector further = ahead + dir * 16.f;
        if (!BodyBlocked(feet, further, base, dims, true)) {
            a.clearFrom = feet; a.clearDir = dir; a.clearBase = base; a.clearLen = Flat(feet, further);
        } else if (BodyBlocked(feet, ahead, base, dims, true)) return 0;
    }
    // (native port) no walking in under a stair's slab or a shelf (the lines above pass a thin one)
    if (floor && !HeadRoom(LTVector(next.x, y, next.z), dims)) return 0;
    if (floor) {
        if (normal < kMinNormalY && y > feet.y + 1.f) return 0;   // too steep upward
        next.y = y;
        feet = next;
        if (normal < kMinNormalY) {   // a steep slope downward: slide off it
            a.airborne = true; a.vy = 0.f; a.airVel = dir * std::min(speed, kAirSpeedMax); a.airTime = 0.f;
            return 2;
        }
        return 1;
    }
    // a ledge: leave it only when the way goes down there and the floor below is within reach
    if (!allowDrop || !Floor(next.x, next.z, feet.y + 1.f, feet.y - kMaxDrop - 1.f, y, normal)) return 0;
    feet = next;
    a.airborne = true; a.vy = 0.f; a.airVel = dir * std::min(speed, kAirSpeedMax); a.airTime = 0.f;
    return 2;
}
// (native port) A box, a crate or a ledge right ahead that the body ran into: onto it with the player's
// jump (a crouch jump above kJumpUpMax), as a player does instead of stopping at it. Its top 28 ..
// kCrouchJumpMax above the feet within 60 ahead, a landing a body width onto it with room for the box,
// and a flight the bots' own simulation lands. True: `jump` is that jump.
inline bool ClimbAhead(const LTVector& feet, const LTVector& dir, const LTVector& dims, float speed, Link& jump) {
    if (Blocked(LTVector(feet.x, feet.y + 2.f * dims.y - 4.f, feet.z), LTVector(feet.x, feet.y + 2.f * dims.y + kJumpApex + kCrouchLift, feet.z)))
        return false;   // (no room above the head for the jump)
    for (float s = dims.x + 4.f; s <= 60.f; s += 8.f) {
        const LTVector q = feet + dir * s;
        float fy, fn;
        if (!Floor(q.x, q.z, feet.y + kCrouchJumpMax + 1.f, feet.y + kStepUp - 2.f, fy, fn)) continue;
        if (fn < kMinNormalY) return false;
        LTVector land = feet + dir * (s + dims.x + 2.f);
        float ly, ln;
        if (!Floor(land.x, land.z, fy + 6.f, fy - 6.f, ly, ln) || ln < kMinNormalY || !Supported(land.x, land.z, ly, dims)) return false;
        land.y = ly;
        if (!HeadRoom(land, dims)) return false;
        const bool crouch = ly - feet.y > kJumpUpMax;
        const float speeds[2] = { std::max(120.f, std::min(speed, kAirSpeed)), 160.f };
        for (float v : speeds)
            if (SimulateJump(feet, land, v, crouch, dims)) {
                jump = Link();
                jump.to = -1; jump.cost = 0.f; jump.takeoff = feet; jump.land = land; jump.speed = v;
                jump.kind = kLinkUp; jump.fails = 0; jump.crouch = crouch;
                return true;
            }
        return false;
    }
    return false;
}
// (native port) The nearest place around feet (4..64 units, 16 ways) with a floor within a step and room
// for the whole box (BoxInside): where a body found in the world goes (the player's box never gets in).
inline bool PushOut(const LTVector& feet, const LTVector& dims, LTVector& out) {
    for (float r = 4.f; r <= 64.f; r += 6.f)
        for (int k = 0; k < 16; ++k) {
            if (!Afford(24)) return false;
            const float an = k * .3926991f;
            const float x = feet.x + std::cos(an) * r, z = feet.z + std::sin(an) * r;
            float y, n;
            if (!Floor(x, z, feet.y + kStepUp, feet.y - 2.f * kStepDown, y, n) || n < kMinNormalY) continue;
            const LTVector p(x, y, z);
            if (!HeadRoom(p, dims) || BoxInside(p, dims)) continue;
            out = p;
            return true;
        }
    return false;
}
// Moves the feet position over the ground by up to `distance` toward dir (unit, flat). Follows stairs
// and ramps, slides past corners (45 degrees either way), stops at walls, falls off a ledge only with
// allowDrop. Returns the distance covered.
inline float GroundMove(Agent& a, LTVector& feet, const LTVector& dir, float distance, float speed, const LTVector& dims, bool allowDrop, bool& blocked) {
    float covered = 0.f;
    blocked = false;
    const float c = .7071068f;
    const LTVector left(dir.x * c - dir.z * c, 0.f, dir.x * c + dir.z * c), right(dir.x * c + dir.z * c, 0.f, -dir.x * c + dir.z * c);
    while (covered < distance - .01f && !a.airborne) {
        const float step = std::min(kSubStep, distance - covered);
        int result = GroundStep(a, feet, dir, step, speed, dims, allowDrop);
        if (!result) result = GroundStep(a, feet, left, step * c, speed, dims, false);
        if (!result) result = GroundStep(a, feet, right, step * c, speed, dims, false);
        if (!result) { blocked = true; break; }
        covered += step;
    }
    return covered;
}

// The gravity the bots fall with: the player's (CMoveMgr DEFAULT_WORLD_GRAVITY), not the world's
// global force (the server's objects fall faster than the player does).
inline float Gravity() { return kGravity; }
// (native port) The player's take-off speed with his jump delay (CMoveMgr: JumpVel 330 x m_fJumpDelay; a
// jump drops the delay to 0.3, then it comes back 1.2 a second). The old physics jumps at full speed.
inline float LeaveFloor(Agent& a) {
    ++a.leaps;
    if (!EnginePhysics()) return kJumpVel;
    const float v = kJumpVel * a.jumpDelay;
    a.jumpDelay = a.jumpDelay >= .3f ? .3f : std::max(0.f, a.jumpDelay - .05f);
    return v;
}
// Leaves the floor with the player's take-off speed toward the link's landing.
inline void TakeOff(Agent& a, const LTVector& feet, const Link& link, int from, int index) {
    LTVector dir(link.land.x - feet.x, 0.f, link.land.z - feet.z);
    const float distance = dir.Mag();
    if (distance > .01f) dir *= 1.f / distance;
    float speed = link.speed;
    if (link.kind != kLinkUp) {
        // the flight lands where the link does (a gap, the player's jump from where the bot really is)
        const float tf = FlightTime(link.land.y - feet.y);
        if (tf > 0.f) speed = distance / tf * 1.06f;
    }
    a.slowJump = NativeBotSpeed::FlightCap(kAirSpeedMax) < link.speed * .9f;
    speed = std::min(std::max(speed, 40.f), NativeBotSpeed::FlightCap(kAirSpeedMax));   // never faster than it ran
    a.airborne = true; a.vy = LeaveFloor(a); a.airTime = 0.f;
    a.airVel = dir * speed;
    a.bodyHeld = false;
    a.jumping = true; a.jumpLand = link.land; a.jumpSpeed = speed; a.jumpFrom = from; a.jumpLink = index;
    a.crouchJump = link.crouch || (link.kind == kLinkTrailJump && link.land.y - feet.y > kJumpUpMax); a.lift = 0.f;
    a.replay = -1;
    // (native port) the player's own jump: his take-off velocity, then his flight as he flew it (AirMove),
    // from wherever the bot left the floor near his take-off (the offset is taken out over the flight)
    const Graph& g = TheGraph();
    if (link.kind == kLinkTrailJump && link.flight >= 0 && link.flight < (int)g.flights.size()) {
        const Flight& f = g.flights[link.flight];
        // A recorded player jump is reusable only at this bot's own attainable speed.
        // Training speed settings and faster outfits must not accelerate the bot in mid-air.
        const float cap = NativeBotSpeed::FlightCap(kAirSpeedMax);
        float peak = 0.f;
        for (size_t i = 1; i < f.samples.size(); ++i) {
            const float dt = f.samples[i].t - f.samples[i - 1].t;
            if (dt > .0001f) peak = std::max(peak, Flat(f.samples[i].feet, f.samples[i - 1].feet) / dt);
        }
        const float correction = f.duration > .01f ? Flat(feet, f.takeoff) / f.duration : 0.f;
        if (peak + correction <= cap + 1.f) a.replay = link.flight;
        a.replayOffset = feet - f.takeoff;
        if (a.replay >= 0) {
            a.airVel = f.vel;
            a.jumpSpeed = std::min(std::max(std::sqrt(f.vel.x * f.vel.x + f.vel.z * f.vel.z), 60.f), cap);
            a.crouchJump = false;   // (the flight's feet carry his crouch lift)
            speed = a.jumpSpeed;
        }
    }
    a.approaching = false; a.approachFor = -1;
    ++a.jumps;
    Log("bot %p jumps (%s%s) from (%.0f %.0f %.0f) to (%.0f %.0f %.0f) at %.0f/s, link %d:%d (fails %d)%s", (void*)&a,
        link.kind == kLinkUp ? "up" : link.kind == kLinkGap ? "gap" : "trail", a.crouchJump ? ", crouched" : "", feet.x, feet.y, feet.z, link.land.x,
        link.land.y, link.land.z, speed, from, index, (int)link.fails, a.replay >= 0 ? ", his flight" : "");
}
// Lands on what the body box comes down on: the centre's floor, else the highest corner's when that
// floor is a step above where the bot left the floor (a hop or a jump onto a ledge: the box rests on
// its edge, the bot steps over onto it) or the jump's landing level. Not after walking off a ledge:
// its back corners are still over the floor it left.
inline bool Landing(LTVector& next, float fromY, const LTVector& dims, float airFrom, bool jumping, float level) {
    float y, normal;
    if (Floor(next.x, next.z, fromY + 2.f, next.y - 1.f, y, normal) && normal > .3f) { next.y = y; return true; }
    const float r = dims.x * .8f;
    const float off[4][2] = { { r, r }, { -r, r }, { r, -r }, { -r, -r } };
    float best = -1e30f; int corner = -1;
    for (int i = 0; i < 4; ++i)
        if (Floor(next.x + off[i][0], next.z + off[i][1], fromY + 2.f, next.y - 1.f, y, normal) && normal >= kMinNormalY && y > best
            && (y > airFrom + 12.f || (jumping && std::fabs(y - level) < 20.f))) { best = y; corner = i; }
    if (corner < 0) return false;
    for (float f = .25f; f <= 1.01f; f += .25f) {
        const float x = next.x + off[corner][0] * f, z = next.z + off[corner][1] * f;
        if (Floor(x, z, best + 2.f, best - 2.f, y, normal) && normal >= kMinNormalY
            && !Blocked(LTVector(next.x, best + dims.y, next.z), LTVector(x, best + dims.y, z))) {
            next = LTVector(x, y, z);
            return true;
        }
    }
    return false;
}
// (native port) one step of the player's recorded flight (TakeOff of a trail jump): the feet go where
// his went at this time of his flight (his take-off speed, his air control, his crouch lift), plus the
// bot's offset from his take-off, taken out over the flight. The body is still held back by what it
// meets (toes and waist lines; his box went through there, a bot's is as wide): then, or once his
// flight is over, the bot flies on with its own physics from the speed it had.
inline bool ReplayMove(Agent& a, LTVector& feet, float dt, const LTVector& dims) {
    const Graph& g = TheGraph();
    if (a.replay < 0 || a.replay >= (int)g.flights.size()) { a.replay = -1; return false; }
    const Flight& f = g.flights[a.replay];
    if (a.airTime <= 0.f) a.airFrom = feet.y;
    a.airTime += dt;
    const float t = a.airTime;
    const float fade = f.duration > .01f ? std::max(0.f, 1.f - t / f.duration) : 0.f;
    LTVector want = f.At(t) + a.replayOffset * fade;
    const LTVector h(want.x - feet.x, 0.f, want.z - feet.z);
    if (h.MagSqr() > .0001f) {
        // (his box went there, touching faces on the way: only the centre's own way is tested, no reach
        // ahead of it; a wall there means the bot is off his line)
        const LTVector to = feet + h;
        if (Blocked(LTVector(feet.x, feet.y + 4.f, feet.z), LTVector(to.x, feet.y + 4.f, to.z))
            || Blocked(LTVector(feet.x, feet.y + dims.y * .8f, feet.z), LTVector(to.x, feet.y + dims.y * .8f, to.z))) {
            Log("bot %p leaves the player's flight at %.2f s: held back at (%.0f %.0f %.0f)", (void*)&a, t, feet.x, feet.y, feet.z);
            a.replay = -1; a.airVel = LTVector(0.f, 0.f, 0.f);
            a.airTime -= dt;   // (AirMove's own physics takes this frame)
            return false;
        }
    }
    const float vy = dt > 0.f ? (want.y - feet.y) / dt : 0.f;
    if (dt > 0.f) a.airVel = h * (1.f / dt);
    a.vy = std::max(std::min(vy, kJumpVel), -kMaxFall);
    LTVector next(want.x, want.y, want.z);
    if (want.y < feet.y && Landing(next, feet.y, dims, a.airFrom, true, a.jumpLand.y)) {
        a.airborne = false; a.vy = 0.f; a.airVel = LTVector(0.f, 0.f, 0.f); a.replay = -1;
        feet = next;
        return true;
    }
    feet = next;
    if (t >= f.duration) {
        // his flight is over (he landed there): on with the bot's own physics from here
        a.replay = -1;
        a.airTime = t;
    }
    return true;
}
inline void AirMove(Agent& a, LTVector& feet, float dt, const LTVector& dims) {
    if (a.replay >= 0 && ReplayMove(a, feet, dt, dims)) return;
    if (a.airTime <= 0.f) a.airFrom = feet.y;   // where this time in the air began
    a.vy = std::max(a.vy - Gravity() * dt, -kMaxFall);
    a.airTime += dt;
    if (a.jumping) {
        // air control toward the landing (the player's 300 units/s^2), never faster than the take-off
        LTVector to(a.jumpLand.x - feet.x, 0.f, a.jumpLand.z - feet.z);
        const float d = to.Mag();
        const LTVector want = d > 6.f ? to * (a.jumpSpeed / d) : LTVector(0.f, 0.f, 0.f);
        LTVector dv(want.x - a.airVel.x, 0.f, want.z - a.airVel.z);
        const float m = dv.Mag(), most = kAirAccel * dt;
        if (m > most) dv *= most / m;
        a.airVel += dv;
    }
    LTVector h = a.airVel * dt;
    if (h.MagSqr() > .0001f) {
        LTVector dir = h; dir.y = 0.f;
        const float length = dir.Mag();
        dir *= 1.f/length;
        // against a wall or a ledge's face: no sideways motion this frame (a jump goes on once the
        // body is above it)
        if (AirBlocked(feet, feet + h + dir * (dims.x * .9f), dims)) h = LTVector(0.f, 0.f, 0.f);
        else if (BodyInWay(a.self, feet, LTVector(feet.x + h.x, feet.y, feet.z + h.z), dims)) { h = LTVector(0.f, 0.f, 0.f); a.bodyHeld = true; }
    }
    LTVector next(feet.x + h.x, feet.y + a.vy * dt, feet.z + h.z);
    if (a.jumping && a.crouchJump && a.airTime > .1f && a.lift < kCrouchLift) {
        // the crouch: the box shrinks around its centre over about 0.1 s, the feet come up
        const float up = std::min(kCrouchLift - a.lift, kCrouchLift * 10.f * dt);
        next.y += up; a.lift += up;
    }
    if (a.vy > 0.f) {
        IntersectInfo hit;
        const float head = feet.y + 2.f * dims.y;
        if (Trace(LTVector(next.x, head, next.z), LTVector(next.x, head + a.vy * dt + 2.f, next.z), hit)) { a.vy = 0.f; next.y = feet.y; }
        feet = next;
        return;
    }
    // (native port) coming down onto another's head: it stands there
    float headY;
    if (BodyTop(a.self, next.x, next.z, feet.y + 2.f, next.y - 1.f, dims, headY)) {
        next.y = headY;
        a.airborne = false; a.vy = 0.f; a.airVel = LTVector(0.f, 0.f, 0.f);
    } else if (Landing(next, feet.y, dims, a.airFrom, a.jumping, a.jumpLand.y)) {
        a.airborne = false; a.vy = 0.f; a.airVel = LTVector(0.f, 0.f, 0.f);
    }
    feet = next;
    if (a.airborne && a.airTime > 4.f && a.grounded) {
        // fell out of the world (no floor for 4 s): back to the last floor it stood on
        feet = a.lastGround;
        a.airborne = false; a.vy = 0.f; a.airVel = LTVector(0.f, 0.f, 0.f);
    }
}

// (native port) A way out for a bot that makes no progress where it stands: the real ground mover
// (GroundMove, which slides past corners where the planning walk does not and refuses steps the body
// cannot take) tried 40 units in twelve directions, walking off a ledge allowed; else a jump to the
// first floor in each of twelve directions (up onto a ledge, across a gap or down off it, within
// kCrouchJumpMax up and kMaxDrop down) whose flight the bots' own simulation lands. Of those the one
// that ends nearest the goal (height three times). 0: none, 1: walk along dir, 2: the jump `jump`.
inline int FindExit(HOBJECT self, const LTVector& feet, const LTVector& dims, const LTVector& goal, float speed, LTVector& dir, Link& jump) {
    int best = 0;
    float bestScore = 1e30f;
    const float base = 6.2831853f * Rand01();
    for (int i = 0; i < 12; ++i) {
        const float angle = base + i * .5235988f;
        const LTVector d(std::cos(angle), 0.f, std::sin(angle));
        Agent probe;   // (scratch: GroundMove sets it falling off a ledge)
        probe.self = self;
        LTVector f = feet;
        bool blocked = false;
        const float covered = GroundMove(probe, f, d, 40.f, std::max(speed, 100.f), dims, true, blocked);
        if (covered < 20.f || Flat(f, feet) < 16.f) continue;
        if (probe.airborne) {
            float y, n;
            if (!Floor(f.x, f.z, f.y, f.y - kMaxDrop, y, n)) continue;
            f.y = y;
        }
        const float score = Flat(f, goal) + 3.f * std::fabs(f.y - goal.y);
        if (score < bestScore) { bestScore = score; best = 1; dir = d; }
    }
    if (best) return best;
    for (int i = 0; i < 12; ++i) {
        const float angle = base + i * .5235988f;
        const LTVector d(std::cos(angle), 0.f, std::sin(angle));
        if (!Afford(400)) break;   // (native port) the rest of the jumps another time
        for (float s = 40.f; s <= 184.f; s += 24.f) {
            const LTVector q = feet + d * s;
            float y, n;
            if (!Floor(q.x, q.z, feet.y + kCrouchJumpMax + 1.f, feet.y - kMaxDrop, y, n)) continue;
            if (n < kMinNormalY || !Supported(q.x, q.z, y, dims)) break;   // (the first floor that way only)
            const float rise = y - feet.y;
            const bool crouch = rise > kJumpUpMax;
            const float tf = FlightTime(rise - (crouch ? kCrouchLift : 0.f));
            if (tf <= 0.f || s / tf > kAirSpeedMax) break;
            const float fly = rise > 20.f ? std::max(kAirSpeed, s / tf * 1.05f) : std::max(60.f, s / tf * 1.05f);
            const LTVector land(q.x, y, q.z);
            if (!SimulateJump(feet, land, std::min(fly, kAirSpeedMax), crouch, dims)) break;
            const float score = Flat(land, goal) + 3.f * std::fabs(land.y - goal.y);
            if (score < bestScore) {
                bestScore = score; best = 2;
                jump = Link();
                jump.to = -1; jump.cost = 0.f; jump.takeoff = feet; jump.land = land; jump.speed = std::min(fly, kAirSpeedMax);
                jump.kind = rise > kStepUp ? kLinkUp : kLinkGap; jump.fails = 0; jump.crouch = crouch;
            }
            break;
        }
    }
    return best;
}

// ---- the update -----------------------------------------------------------------------------------
// One update of a Driven() bot at object position pos. Returns true with the new position.
inline bool Step(CAIHuman* ai, const LTVector& pos, LTVector& next) {
    const float now = g_pLTServer->GetTime();
    const float dt = std::min(std::max(g_pLTServer->GetFrameTime(), 0.f), .1f);
    Agent& a = Agents()[ai];
    a.self = ai->m_hObject;
    if (EnginePhysics()) PlayerBody(ai->m_hObject);
    // (with the player physics the box itself: crouched in a crouch jump it is 10 shorter at each end)
    LTVector bodyDims = ai->GetDims();
    if (EnginePhysics()) g_pPhysicsLT->GetObjectDims(ai->m_hObject, &bodyDims);
    const LTVector dims = bodyDims;
    LTVector feet(pos.x, pos.y - dims.y, pos.z);
    const LTVector start = feet;
    Observe(dims);
    const char* note = "idle";

    // where to: what the bot's mind wants (native_bot_brain.h): fight, press or circle the target it
    // sees, go where it last knew the target to be and search there, else roam
    LTVector goal;
    bool haveGoal = false, faceTarget = false, strafing = false;
    LTVector targetPos;
    const float range = ai->GetCurWeaponAttackRangeMax();
    const bool melee = NativeTagEnabled() || range < 160.f;
    NativeBotBrain::Intent in;
    CCharacter* target = NativeBotBrain::Think(ai, PickTarget(ai, a, now), pos, feet, dims, melee, range, now, in);
    float speedScale = in.speedScale;
    if (target) {
        targetPos = in.targetPos;
        faceTarget = in.face;
        if (in.act == NativeBotBrain::kFight || in.act == NativeBotBrain::kOrbitHold || in.act == NativeBotBrain::kGunHold) {
            // in a fight or waiting for its turn: no route; footwork and strafes are short steps the
            // ground mover takes (a wall or a ledge stops them and the mind changes side)
            a.mode = kHold;
            if (in.stepOn && !a.airborne) {
                goal = feet + in.step * 48.f;
                haveGoal = strafing = true;
            }
        } else if (now < a.giveUpUntil && !in.sees) {
            target = NULL;   // that place cannot be reached from here: roam below
        } else if (now < a.giveUpUntil && in.act == NativeBotBrain::kEngage && melee) {
            // (native port) it sees him but cannot get there (a roof, a box it cannot climb): it gives its
            // turn away and waits below, facing him, instead of planning the same way again and again
            NativeBotBrain::Unreachable(ai);
            a.mode = kHold;
            faceTarget = true;
        } else if (in.haveGoal) {
            a.mode = kChase;
            goal = in.goal;
            haveGoal = true;
        } else target = NULL;
    }
    if (!target) {
        a.mode = kRoam;
        speedScale = 1.f;
        if (!a.hasRoam || now > a.roamUntil || Flat(a.roamGoal, feet) < 48.f) {
            // somewhere else on the map: a known graph node far away, else a point in a random direction
            Graph& g = TheGraph();
            a.hasRoam = false;
            for (int tries = 0; tries < 8 && !g.nodes.empty(); ++tries) {
                const LTVector p = g.nodes[std::rand() % g.nodes.size()].p;
                if (Flat(p, feet) > 400.f) { a.roamGoal = p; a.hasRoam = true; break; }
            }
            if (!a.hasRoam) {
                const float angle = 6.2831853f * Rand01();
                a.roamGoal = feet + LTVector(std::cos(angle) * 800.f, 0.f, std::sin(angle) * 800.f);
                a.hasRoam = true;
            }
            a.roamUntil = now + 15.f;
        }
        goal = a.roamGoal;
        haveGoal = true;
    }
    // (native port) a body in the world (it fell along a container's wall, something pushed it there):
    // out to the nearest place with room for its box, as the player's box never is in the world
    if (!a.airborne && now >= a.nextInsideCheck && Afford(80)) {
        a.nextInsideCheck = now + .5f;
        LTVector out;
        if (BoxInside(feet, dims) && PushOut(feet, dims, out)) {
            Log("bot %p out of the world at (%.0f %.0f %.0f): to (%.0f %.0f %.0f)", (void*)&a, feet.x, feet.y, feet.z, out.x, out.y, out.z);
            feet = out;
            if (EnginePhysics()) {   // (put there: the player physics would not let the box move out)
                LTVector c(feet.x, feet.y + dims.y, feet.z);
                g_pLTServer->SetObjectPos(ai->m_hObject, &c);
            }
            a.lastGround = feet; a.grounded = true; a.clearLen = 0.f;
            a.route.clear(); a.lastNode = -1; a.nextPlan = std::min(a.nextPlan, now + .1f);
        }
    }
    // the point to steer at this frame
    LTVector steer = feet;
    bool move = false;
    bool unsticking = false;
    Link jumpCopy;                 // the route's next step is this jump: run up to its take-off
    const Link* jumpLink = NULL;   // &jumpCopy then
    int jumpFrom = -1, jumpIndex = -1;
    if (a.airborne) {
        note = "air";   // the flight goes on below
    } else if (now < a.unstickUntil && a.unstickDir.MagSqr() > .5f) {
        steer = feet + a.unstickDir * 64.f; move = true; note = "unstick"; unsticking = true;
    } else if (haveGoal && strafing) {
        steer = goal; move = true; note = "hold:step";
    } else if (haveGoal && a.mode != kHold) {
        // straight at it when it is in plain reach
        if (now >= a.nextDirect) {
            if (!(Flat(goal, feet) < 700.f && goal.y - feet.y < 200.f && feet.y - goal.y < kMaxDrop + 20.f)) { a.nextDirect = now + .3f; a.direct = false; }
            else if (Afford(80)) {
                a.nextDirect = now + .3f;
                LTVector b;
                // (native port) a goal below: straight off the ledge on the way, as a player would
                const bool below = goal.y < feet.y - kStepDown;
                const int walk = Walk(feet, goal.x, goal.z, dims, below ? kMaxDrop : kStepDown, b);
                a.direct = (walk == kWalkOk || (below && walk == kWalkDrop)) && std::fabs(b.y - goal.y) < 40.f;
            }
        }
        if (a.direct) {
            steer = goal; move = true; note = a.mode == kRoam ? "roam:direct" : "chase:direct";
            // the mind's zig-zag on a straight run in (the ground mover stops at what is in the way)
            const float left = Flat(goal, feet);
            if (in.zig.MagSqr() > 1.f && left > 90.f) {
                LTVector ahead(goal.x - feet.x, 0.f, goal.z - feet.z);
                ahead *= 80.f / left;
                steer = feet + ahead + in.zig;
                steer.y = goal.y;
            }
        } else {
            // (on its way to join the player's way it keeps that route; it takes his way once near it)
            const bool trailWanted = in.trailUntil > 0.f && in.trailOf && IsPlayer(in.trailOf) && a.mode == kChase;
            if (a.joining && (!trailWanted || (a.route.empty() && !a.search.active))) a.joining = false;
            if (a.joining && now >= a.nextPlan && !a.search.active) {
                a.nextPlan = now + .4f;
                if (TrailRoute(a, in.trailOf, feet, dims, in.trailUntil, goal, now)) a.joining = false;
            }
            const bool stale = a.route.empty() || a.waypoint >= a.route.size()
                || (!a.joining && Flat(a.routeGoal, goal) > 96.f && now - a.routeTime > .75f) || now - a.routeTime > 5.f
                || (a.routePartial && a.routeVersion != TheGraph().version && now - a.routeTime > .5f);
            if (stale && !a.search.active && now >= a.nextPlan) {
                // (native port) chasing a player it sees or just saw: his own way where it is near it
                // (his steps, his jumps); else the planner
                LTVector join;
                a.joining = false;
                if (trailWanted && TrailRoute(a, in.trailOf, feet, dims, in.trailUntil, goal, now)) {
                    a.nextPlan = now + .5f;
                } else if (trailWanted && now - a.partialAt < 8.f && Flat(a.partialFor, goal) < 250.f
                           && TrailJoin(in.trailOf, feet, in.trailUntil, join) && Flat(join, feet) > 48.f) {
                    // its own plan did not get to him a moment ago: to the nearest point of his way first
                    const int startNode = Snap(TheGraph(), a, feet, dims);
                    if (startNode >= 0) {
                        StartSearch(a.search, startNode, join, false);
                        a.joining = true;
                        Log("bot %p joins the player's way at (%.0f %.0f %.0f)", (void*)&a, join.x, join.y, join.z);
                    }
                    a.nextPlan = now + .5f;
                } else if (ShareRoute(a, feet, dims, goal, now)) {
                    a.nextPlan = now + .5f;
                } else {
                    const int startNode = Snap(TheGraph(), a, feet, dims);
                    if (startNode >= 0) { StartSearch(a.search, startNode, goal, false); a.nextPlan = now + .5f; }
                    else if (startNode == -1) a.nextPlan = now + .5f;
                }
            }
            const bool searched = a.search.active && RunSearch(a.search, dims, FirstInLine(a) ? 0 : 400);
            if (searched) {
                // a walk-only search first; when walking does not get there (or only by a long way
                // round) the search again with the planned jumps (walking stays cheaper where it is
                // not much longer); the walk route, if any, meanwhile
                Search& s = a.search;
                Log("bot %p search %s: %d nodes in %.2f s, %s%s, goal (%.0f %.0f %.0f)", (void*)&a, s.jumps ? "with jumps" : "walking",
                    s.expanded, now - s.startedAt, s.exact ? "reached" : "partial", s.limit ? " (limit)" : "", s.goal.x, s.goal.y, s.goal.z);
                const float cost = s.found >= 0 && s.recs.count(s.found) ? s.recs[s.found].g : 1e30f;
                const float straight = s.start >= 0 ? (TheGraph().nodes[s.start].p - s.goal).Mag() : 0.f;
                if (s.expanded <= 1 && !s.exact) a.lastNode = -1;   // (it started on a node that leads nowhere: snap anew)
                const bool again = !s.jumps && (!s.exact || cost > 1.6f * straight + 300.f);
                if (!again && !s.exact && !a.joining) { a.partialFor = s.goal; a.partialAt = now; }
                if (s.exact || !again) TakeRoute(a, feet, now);
                if (again) {
                    StartSearch(s, s.start, s.goal, true);
                } else if (!s.exact && (a.route.empty() || Flat(a.route.back().p, feet) < 64.f)) {
                    // nowhere closer to go from here: wander elsewhere for a while, then try again
                    Replans(a, "nowhere closer", feet, s.goal);
                    a.route.clear();
                    a.hasRoam = false;
                    // (a point of the ring round the target it cannot get to: another point of it)
                    if (in.act == NativeBotBrain::kOrbit) NativeBotBrain::RingBlocked(ai);
                    else if (a.mode == kChase) a.giveUpUntil = now + 4.f;
                    a.nextPlan = now + 1.f;
                }
            }
            // follow the route; skip waypoints that are in plain reach on the bot's own level (not a
            // stair node above its head while it walks under the stairs; a jump only once it is done:
            // the bot stands on the landing's level)
            while (a.waypoint < a.route.size()) {
                const Waypoint& w = a.route[a.waypoint];
                const float wf = Flat(w.p, feet), wy = std::fabs(w.p.y - feet.y);
                const bool reached = IsJump(w) ? (wf < 24.f && wy < 16.f) : (wf < 20.f && wy < 28.f);
                if (!reached) break;
                ++a.waypoint;
                a.approachSince = -1.f;
            }
            // the next point straight above or below the bot (it went under the stairs it was to climb):
            // plan again from where it stands
            if (a.waypoint < a.route.size() && !IsJump(a.route[a.waypoint]) && Flat(a.route[a.waypoint].p, feet) < 16.f
                && std::fabs(a.route[a.waypoint].p.y - feet.y) >= 28.f && now - a.routeTime > .3f) {
                Replans(a, "the next point above or below", feet, a.route[a.waypoint].p);
                a.route.clear(); a.nextPlan = std::min(a.nextPlan, now + .1f); a.lastNode = -1;
            }
            if (a.waypoint + 1 < a.route.size() && now >= a.nextSkip && !IsJump(a.route[a.waypoint])
                && !IsJump(a.route[a.waypoint + 1]) && Afford(40)) {
                a.nextSkip = now + .2f;
                const LTVector& later = a.route[a.waypoint + 1].p;
                LTVector b;
                if (Flat(later, feet) < 200.f && Walk(feet, later.x, later.z, dims, kStepDown, b) == kWalkOk && std::fabs(b.y - later.y) < 30.f)
                    ++a.waypoint;
            }
            if (a.waypoint < a.route.size()) {
                const Waypoint& w = a.route[a.waypoint];
                steer = w.p; move = true;
                note = a.mode == kRoam ? "roam:route" : a.trailRoute ? "chase:trail"
                     : (a.routePartial ? (a.search.limit ? "chase:partial:limit" : "chase:partial") : "chase:route");
                const Link* link = LinkOf(w);
                if (link && link->kind != kLinkTrailWalk) {
                    jumpCopy = *link; jumpLink = &jumpCopy; jumpFrom = w.from; jumpIndex = w.link;
                    steer = link->takeoff;
                    note = a.mode == kRoam ? "roam:jump" : "chase:jump";
                    if (a.approachSince < 0.f) a.approachSince = now;
                    // (native port) the player's own jump: run into his take-off along his run-up (from a
                    // point behind it on his line, when the bot comes from elsewhere and there is room)
                    const Graph& g = TheGraph();
                    if (link->flight >= 0 && link->flight < (int)g.flights.size()) {
                        const Flight& f = g.flights[link->flight];
                        const long long key = ((long long)w.from << 20) | (long long)w.link;
                        const LTVector run = f.RunDir();
                        const float toTakeoff = Flat(feet, f.takeoff);
                        if (a.approachFor != key && toTakeoff < 140.f && run.MagSqr() > .5f && Afford(60)) {
                            a.approachFor = key;
                            a.approaching = false;
                            const LTVector rel(feet.x - f.takeoff.x, 0.f, feet.z - f.takeoff.z);
                            const float along = rel.x * run.x + rel.z * run.z;
                            const float lateral = std::fabs(rel.x * run.z - rel.z * run.x);
                            if (along > -20.f || lateral > 10.f) {
                                for (float d = 44.f; d >= 20.f && !a.approaching; d -= 12.f) {
                                    const LTVector p = f.takeoff - run * d;
                                    float py, pn;
                                    LTVector b;
                                    if (Floor(p.x, p.z, f.takeoff.y + 8.f, f.takeoff.y - 8.f, py, pn) && pn >= kMinNormalY
                                        && Walk(LTVector(p.x, py, p.z), f.takeoff.x, f.takeoff.z, dims, kStepDown, b) == kWalkOk
                                        && std::fabs(b.y - f.takeoff.y) < 8.f
                                        && Walk(feet, p.x, p.z, dims, kStepDown, b) == kWalkOk && std::fabs(b.y - py) < 8.f) {
                                        a.approach = LTVector(p.x, py, p.z);
                                        a.approaching = true;
                                    }
                                }
                            }
                        }
                        if (a.approachFor == key && a.approaching) {
                            if (Flat(feet, a.approach) < 10.f || now - a.approachSince > 3.f) a.approaching = false;
                            else steer = a.approach;
                        }
                    }
                }
            } else {
                // no route (yet): a plain step toward the goal while that floor is free
                if (now >= a.nextGreedy && Afford(80)) {
                    a.nextGreedy = now + .25f;
                    a.greedyOk = false;
                    LTVector to(goal.x - feet.x, 0.f, goal.z - feet.z);
                    const float length = to.Mag();
                    if (length > 24.f) {
                        // (native port) the goal's way, else 35 or 70 degrees off it (the side it went last
                        // first): it heads that way as a player would while the search runs, not standing
                        to *= 1.f / length;
                        const float turn[5] = { 0.f, .61f, -.61f, 1.22f, -1.22f };
                        const float first = a.greedyDir.x * -to.z + a.greedyDir.z * to.x < 0.f ? -1.f : 1.f;
                        for (int i = 0; i < 5 && !a.greedyOk; ++i) {
                            const float angle = turn[i] * first, c = std::cos(angle), sn = std::sin(angle);
                            const LTVector d(to.x * c - to.z * sn, 0.f, to.x * sn + to.z * c);
                            LTVector b;
                            if (Walk(feet, feet.x + d.x * 48.f, feet.z + d.z * 48.f, dims, kStepDown, b) == kWalkOk) { a.greedyDir = d; a.greedyOk = true; }
                        }
                    }
                }
                if (a.greedyOk) {
                    steer = feet + a.greedyDir * 48.f; move = true;
                    note = a.mode == kRoam ? "roam:greedy" : "chase:greedy";
                } else {
                    note = a.search.active ? (a.mode == kRoam ? "roam:search" : "chase:search") : (a.mode == kRoam ? "roam:wait" : "chase:wait");
                    if (!a.search.active && a.mode == kRoam) a.hasRoam = false;
                }
            }
        }
    } else if (a.mode == kHold) note = "hold";

    // facing and speed
    LTVector want(steer.x - feet.x, 0.f, steer.z - feet.z);
    float distance = want.Mag();
    if (distance < 1.f) move = false;
    LTVector dir = move ? want * (1.f / distance) : LTVector(0.f, 0.f, 0.f);
    if (jumpLink && !move) {
        // at the take-off: face the landing
        LTVector to(jumpLink->land.x - feet.x, 0.f, jumpLink->land.z - feet.z);
        if (to.MagSqr() > 1.f) dir = to * (1.f / to.Mag());
    }
    if (faceTarget && target) ai->FacePos(targetPos);
    else if (a.airborne && a.airVel.MagSqr() > 1.f) ai->FacePosMoving(feet + LTVector(a.airVel.x, 0.f, a.airVel.z));
    else if (move || jumpLink) ai->FacePosMoving(feet + dir * 64.f);
    LTRotation rot;
    g_pLTServer->GetObjectRotation(ai->m_hObject, &rot);
    LTVector forward = rot.Forward(); forward.y = 0.f;
    if (forward.MagSqr() > .0001f) forward.Normalize();
    a.forward = !move || dir.Dot(forward) > .7f;
    // native port: walk, run or sprint with the player's speeds and SP bar (native_bot_speed.h)
    const float speed = NativeBotSpeed::Gait(ai, move && a.forward, a.mode == kChase && target ? in.chaseDist : -1.f,
                                             jumpLink ? jumpLink->speed : 0.f);
    // (the shipped AI's own movement lock is not ours: on a world with AI volumes it still follows its
    // own path, whose jump and ladder waypoints lock its movement until its own move ends, which never
    // comes while this navigation moves the bot)
    if (NativeBotMelee::Committed(ai)) { move = false; jumpLink = NULL; note = "melee:committed"; }
    if (a.physicsOnly) { move = false; jumpLink = NULL; note = "paused"; }
    // (native port) another character on its head (the player physics lets a box stand there): no jump
    // from under it, the head would only bump those feet and drop it back (two bots did that 7 times in
    // a row at a crate); a jump it is to take: out from under first, as a player steps aside
    LTVector overFeet;
    const bool headTaken = EnginePhysics() && !a.airborne && !a.physicsOnly && BodyOver(a.self, feet, dims, overFeet);
    if (headTaken) a.underTime += dt; else a.underTime = 0.f;
    if (headTaken && jumpLink) {
        jumpLink = NULL;
        if (a.underTime > .15f && !NativeBotMelee::Committed(ai)) {
            LTVector out(feet.x - overFeet.x, 0.f, feet.z - overFeet.z);
            if (out.MagSqr() < 4.f) out = dir.MagSqr() > .5f ? LTVector(-dir.z, 0.f, dir.x) : LTVector(1.f, 0.f, 0.f);
            dir = out * (1.f / out.Mag()); distance = 40.f; move = true;
            note = "out from under";
        } else move = false;
    }

    // progress watch: trying to walk but staying put (a wall the plan missed, another body in the
    // way): replan, side-step for a moment, the third time in a row hop. A running search goes on.
    // (native port) waiting while its search runs, or standing on its goal, is no lack of progress
    // (a search right after a blocked walk is no excuse: blocked, planned again, blocked again at once
    // kept a bot 20 s at the foot of a stair, the watch reset by each new search)
    const bool searching = a.search.active && now - a.search.startedAt < 2.f && now - a.lastBlocked > 1.f;
    const bool wants = move || (haveGoal && a.mode != kHold && Flat(goal, feet) > 24.f && !searching);
    if (!wants || a.airborne || a.mode == kHold || a.physicsOnly) { a.progressPos = feet; a.progressTime = now; }
    else if (a.progressTime < 0.f || Flat(feet, a.progressPos) > 24.f) {
        if (a.progressTime >= 0.f) a.stuckCount = std::max(0, a.stuckCount - 1);
        a.progressPos = feet; a.progressTime = now;
    } else if (now - a.progressTime > 1.2f && now >= a.unstickUntil && Afford(300)) {
        a.stuckCount = now - a.lastStuck < 8.f ? a.stuckCount + 1 : 1;
        a.lastStuck = now;
        // a jump it was walking up to: planned again; caught twice in a row on the way, it is missed
        if (jumpLink && a.stuckCount >= 2) Missed(jumpFrom, jumpIndex);
        jumpLink = NULL;
        // the lattice edge it was caught on (the planning walk passed, the body does not): dearer, so
        // the next plan goes another way where there is one
        if (!a.route.empty() && a.waypoint >= 1 && a.waypoint < a.route.size()) {
            Graph& g = TheGraph();
            const int from = a.route[a.waypoint - 1].node, to = a.route[a.waypoint].node;
            if (from >= 0 && from < (int)g.nodes.size() && to >= 0)
                for (int d = 0; d < 8; ++d)
                    if (g.nodes[from].edge[d] == to) g.nodes[from].cost[d] += 400.f;
        }
        Replans(a, "no progress for 1.2 s", feet, steer);
        // (the way out helps along the route: toward its next point, else the goal)
        const bool onRoute = a.waypoint < a.route.size() && !a.direct;
        const LTVector routePoint = onRoute ? a.route[a.waypoint].p : feet;
        a.route.clear(); a.direct = false; a.nextDirect = now + 1.f; a.greedyOk = false;
        a.nextPlan = std::min(a.nextPlan, now + .7f); a.lastNode = -1; a.hasRoam = false;
        // (native port) a way out that the body really takes: a side-step the ground mover itself walks
        // (toward the goal where it can), else a jump that lands on a floor around (up, across or down);
        // never a hop straight up where it stands (that only bounced it in place, Overdose). Nothing
        // found: it stays, plans again, and looks again in a second.
        a.unstickDir = LTVector(0.f, 0.f, 0.f);
        LTVector exitDir;
        Link exitJump;
        const LTVector exitGoal = onRoute ? routePoint : haveGoal ? goal
                                : feet + LTVector(std::cos(6.2831853f * Rand01()), 0.f, std::sin(6.2831853f * Rand01())) * 400.f;
        // (with the player physics: the body's own moves first; the jump search of FindExit after them)
        int exitKind = 0;
        if (!a.physicsOnly && EnginePhysics() && !a.airborne && EngineExit(a.self, feet, dims, exitGoal, exitDir)) exitKind = 1;
        else if (!a.physicsOnly) exitKind = FindExit(a.self, feet, dims, exitGoal, speed, exitDir, exitJump);
        if (exitKind == 1) {
            a.unstickDir = exitDir;
            a.boxedIn = 0;
        } else if (exitKind == 2 && !a.airborne) {
            Log("bot %p no walk out of (%.0f %.0f %.0f): jumps out to (%.0f %.0f %.0f)", (void*)&a, feet.x, feet.y, feet.z,
                exitJump.land.x, exitJump.land.y, exitJump.land.z);
            TakeOff(a, feet, exitJump, -1, -1);
            note = "unstick:jump";
            a.boxedIn = 0;
        } else if (exitKind == 0) {
            if (a.boxedIn++ % 5 == 0)
                Log("bot %p boxed in at (%.0f %.0f %.0f): no walk or jump out (%d)", (void*)&a, feet.x, feet.y, feet.z, a.boxedIn);
        }
        a.unstickUntil = now + .7f;
        if (a.stuckCount >= (EnginePhysics() ? 2 : 3) && !a.airborne) {
            // still caught: hop out that way (the player's jump), or toward the goal when no way was found
            if (a.unstickDir.MagSqr() < .5f) {
                LTVector to(exitGoal.x - feet.x, 0.f, exitGoal.z - feet.z);
                if (to.MagSqr() > 1.f) a.unstickDir = to * (1.f / to.Mag());
            }
        }
        if (a.stuckCount >= (EnginePhysics() ? 2 : 3) && !a.airborne && a.unstickDir.MagSqr() > .5f) {
            a.airborne = true; a.vy = LeaveFloor(a); a.airTime = 0.f;
            a.airVel = a.unstickDir * 150.f;
        }
        a.progressPos = feet; a.progressTime = now;
    }

    // a jump link's take-off: at it, past it, or pressed against the ledge's face near it -> leave the floor
    if (jumpLink && !a.airborne) {
        const float toTakeoff = Flat(feet, jumpLink->takeoff);
        LTVector along(jumpLink->land.x - jumpLink->takeoff.x, 0.f, jumpLink->land.z - jumpLink->takeoff.z);
        const float span = along.Mag();
        if (span > .01f) along *= 1.f / span;
        // (native port) the player's own jump: from his take-off, along his run (his flight starts there)
        const bool copy = jumpLink->flight >= 0 && jumpLink->flight < (int)TheGraph().flights.size();
        if (copy) {
            const LTVector run = TheGraph().flights[jumpLink->flight].RunDir();
            if (run.MagSqr() > .5f) along = run;
        }
        const float past = (feet.x - jumpLink->takeoff.x) * along.x + (feet.z - jumpLink->takeoff.z) * along.z;
        if (EnginePhysics() && a.jumpDelay < .95f && toTakeoff < 48.f) {
            // (the player's jump delay after a landing: a full jump a moment later, as a player waits)
            move = false;
            a.approachSince = std::max(a.approachSince, now - 1.f);
            note = "jump:ready";
        } else if (toTakeoff < (copy ? 8.f : 10.f)
            || (past > 0.f && toTakeoff < (copy ? 24.f : 48.f) && std::fabs(feet.y - jumpLink->takeoff.y) < 16.f)) {
            TakeOff(a, feet, *jumpLink, jumpFrom, jumpIndex);
            move = false;
            note = jumpLink->kind == kLinkUp ? "jump:up" : jumpLink->kind == kLinkGap ? "jump:gap" : "jump:trail";
        } else if (a.approachSince >= 0.f && now - a.approachSince > 4.f) {
            // the take-off cannot be reached: the link is missed, plan again
            Missed(jumpFrom, jumpIndex);
            a.route.clear(); a.nextPlan = std::min(a.nextPlan, now + .3f); a.lastNode = -1; a.approachSince = -1.f;
            move = false;
            note = "jump:noway";
        }
    }

    // (native port) a hop the mind asked for (closing in, in a fight): the player's jump, only over a
    // floor that goes on flat the way it moves
    // (the whole flight and a body's length past its landing: a hop never carries it off a container top)
    if (in.hop && move && !a.airborne && !jumpLink && !headTaken && !a.physicsOnly && speed > 1.f && (!EnginePhysics() || a.jumpDelay >= 1.f) && Afford(48)) {
        const float fly = std::min(speed * speedScale, kAirSpeed), reach = fly * FlightTime(0.f) + dims.x * 2.f;
        LTVector b;
        if (Walk(feet, feet.x + dir.x * reach, feet.z + dir.z * reach, dims, 0.f, b) == kWalkOk && std::fabs(b.y - feet.y) < 8.f) {
            a.airborne = true; a.vy = LeaveFloor(a); a.airTime = 0.f;
            a.airVel = dir * fly;
            note = "hop:mind";
        }
    }

    // move
    if (EnginePhysics()) {
        // (native port) the player's physics (see EnginePhysics): where the body should go this frame,
        // MoveObject moves it, and what it really did decides the rest
        const LTVector before = feet;
        const bool wasJumping = a.jumping;
        LTVector want = feet;
        bool askedDown = false;   // (on the floor: gravity's small step down, to find the floor again)
        bool blocked = false;
        float asked = 0.f;
        if (a.airborne) {
            if (a.airTime <= 0.f) a.airFrom = feet.y;
            a.airTime += dt;
            const Graph& g = TheGraph();
            const bool replaying = a.replay >= 0 && a.replay < (int)g.flights.size();
            if (replaying) {
                // the player's recorded flight (a trail jump): his feet at this time of it, plus the bot's
                // offset from his take-off taken out over the flight
                const Flight& f = g.flights[a.replay];
                const float fade = f.duration > .01f ? std::max(0.f, 1.f - a.airTime / f.duration) : 0.f;
                want = f.At(a.airTime) + a.replayOffset * fade;
                if (dt > 0.f) {
                    a.vy = std::max(std::min((want.y - feet.y) / dt, kJumpVel), -kMaxFall);
                    a.airVel = LTVector(want.x - feet.x, 0.f, want.z - feet.z) * (1.f / dt);
                }
                if (a.airTime >= f.duration) a.replay = -1;   // (his flight is over: the bot's own physics on)
            } else {
                a.replay = -1;
                a.vy = std::max(a.vy - Gravity() * dt, -kMaxFall);
                if (a.jumping) {
                    // air control toward the landing (the player's 300 units/s^2), never faster than the take-off
                    LTVector to(a.jumpLand.x - feet.x, 0.f, a.jumpLand.z - feet.z);
                    const float d = to.Mag();
                    const LTVector wantVel = d > 6.f ? to * (a.jumpSpeed / d) : LTVector(0.f, 0.f, 0.f);
                    LTVector dv(wantVel.x - a.airVel.x, 0.f, wantVel.z - a.airVel.z);
                    const float m = dv.Mag(), most = kAirAccel * dt;
                    if (m > most) dv *= most / m;
                    a.airVel += dv;
                }
                want = LTVector(feet.x + a.airVel.x * dt, feet.y + a.vy * dt, feet.z + a.airVel.z * dt);
            }
            if (a.jumping && a.crouchJump && a.airTime > .1f && !a.crouched) {
                // the crouch in the air: the player's crouched box (half height 40), round the same centre:
                // the feet come up 10, the head down 10
                LTVector crouchedDims(dims.x, dims.y - kCrouchLift, dims.z);
                g_pPhysicsLT->SetObjectDims(ai->m_hObject, &crouchedDims, 0);
                bodyDims = crouchedDims;
                feet.y += kCrouchLift;
                if (!replaying) want.y += kCrouchLift;   // (the player's recorded feet have his crouch in them)
                a.crouched = true;
            }
        } else {
            // (on another character's head - the player physics lets a box stand there - for a moment: off
            // it, away from that body's centre, as a player steps off; down there is allowed)
            LTVector under;
            if (BodyUnder(a.self, feet, dims, under)) a.onHeadTime += dt; else a.onHeadTime = 0.f;
            bool offHead = false;
            if (a.onHeadTime > .2f) {
                if (now >= a.offHeadUntil || a.offHeadDir.MagSqr() < .5f) {
                    // away from that body's centre, or the way the body really moves off it (another body
                    // or a wall can hold it on one side: a bot stood 3 s on a head, pressed against the
                    // player); toward its goal where that way is free
                    LTVector away(feet.x - under.x, 0.f, feet.z - under.z);
                    if (away.MagSqr() < 1.f) away = LTVector(std::cos(6.2831853f * Rand01()), 0.f, std::sin(6.2831853f * Rand01()));
                    away *= 1.f / away.Mag();
                    LTVector exitDir;
                    const LTVector toward = haveGoal && Flat(goal, feet) > 24.f ? goal : feet + away * 200.f;
                    a.offHeadDir = Afford(200) && EngineExit(a.self, feet, dims, toward, exitDir) ? exitDir : away;
                    a.offHeadUntil = now + .5f;
                }
                dir = a.offHeadDir;
                distance = 48.f; move = true; offHead = true;
                note = "off a head";
            }
            // the player's run (see kRunAccel): the keys' acceleration ramps up from 500 to 3000, the
            // engine's friction on the floor, the speed capped at the gait's; no keys: a stop in 0.1 s
            const float maxVel = offHead ? std::max(speed * speedScale, 150.f) : speed * speedScale;
            LTVector v = a.groundVel;
            v.y = 0.f;
            LTVector step(0.f, 0.f, 0.f);
            if (move && maxVel > 1.f && dt > 0.f) {
                const bool reversed = a.running && dir.Dot(a.lastRunDir) < -.5f;
                a.accelRamp = !a.running || reversed ? kStartAccel : std::min(kRunAccel, a.accelRamp + kAccelInc * dt);
                const LTVector acc = dir * (a.accelRamp * std::min(a.jumpDelay, 1.f));
                const float e = std::exp(-kRunFriction * dt);
                const LTVector ak = acc * (1.f / kRunFriction);
                step = ak * dt + (v * kRunFriction - acc) * ((1.f - e) / (kRunFriction * kRunFriction));
                v = ak + (v - ak) * e;
                const float vm = v.Mag();
                if (vm > maxVel) v *= maxVel / vm;
                const float sm = step.Mag(), most = maxVel * dt;
                if (sm > most) step *= most / sm;
                // (not past the point it steers at this frame)
                if (step.Mag() > distance) step *= distance / std::max(step.Mag(), .001f);
                a.running = true; a.lastRunDir = dir;
            } else {
                const float vm = v.Mag(), cut = dt * std::max(maxVel, 285.f) / kSlideToStop;
                v = vm > 5.f && cut < vm ? v * ((vm - cut) / vm) : LTVector(0.f, 0.f, 0.f);
                step = v * dt;
                a.running = false; a.accelRamp = 0.f;
            }
            if (step.MagSqr() > .0001f) {
                want = feet + step;
                asked = step.Mag();
                // not off a ledge it does not mean to leave (a player keeps his feet on the floor there)
                const bool down = offHead || (!jumpLink && (steer.y < feet.y - kStepDown + 1.f || unsticking));
                float fy, fn;
                if (!down && !Floor(want.x, want.z, feet.y + kStepUp, feet.y - kStepDown - 1.f, fy, fn)) {
                    want = feet; asked = 0.f; blocked = true; v = LTVector(0.f, 0.f, 0.f);
                }
            }
            a.groundVel = v;
            // down stairs and ramps to the floor under the body, else gravity's small step down (not
            // into a floor right under the feet: the player physics let that step sink the box 2 units)
            float fy, fn;
            const bool floorUnder = Floor(want.x, want.z, want.y + 1.f, want.y - kStepDown - 1.f, fy, fn);
            if (floorUnder && fy < want.y - .5f) want.y = fy;
            else if (floorUnder) want.y = std::max(want.y, fy);
            else { want.y -= 2.f; askedDown = true; }
        }
        LTVector got = EngineMove(ai->m_hObject, want, bodyDims);
        {
            // (a body sunk into the floor - the world's floor over its feet at the centre, which never
            // happens to a box standing on it, even on a slope: up onto that floor, where there is room)
            float fy, fn;
            if (Floor(got.x, got.z, got.y + 12.f, got.y + 1.5f, fy, fn) && fn >= kMinNormalY && HeadRoom(LTVector(got.x, fy, got.z), bodyDims)) {
                if (now - a.lastSunk > 2.f)
                    Log("bot %p sunk %.1f into the floor at (%.0f %.1f %.0f): wanted (%.0f %.1f %.0f) from (%.0f %.1f %.0f), %s%s", (void*)&a,
                        fy - got.y, got.x, got.y, got.z, want.x, want.y, want.z, before.x, before.y, before.z,
                        a.airborne ? "in the air" : "on the floor", askedDown ? ", asked down" : "");
                a.lastSunk = now;
                got.y = fy + .1f;
                LTVector c(got.x, got.y + bodyDims.y, got.z);
                g_pLTServer->SetObjectPos(ai->m_hObject, &c);
            }
        }
        if (asked > .5f && Flat(got, before) < asked * .6f) blocked = true;
        // (held back by a wall or a body: the velocity is what it really did, as the engine clips the player's)
        if (!a.airborne && asked > .5f && dt > 0.f && Flat(got, want) > .5f) {
            const LTVector real(got.x - before.x, 0.f, got.z - before.z);
            a.groundVel = real * (1.f / dt);
        }
        if (a.airborne) {
            if (a.vy <= 0.f && got.y > want.y + .25f) {
                // came down on something (a floor, a crate's edge, a head): it stands, with the flight's
                // speed along the floor (the player lands running)
                a.groundVel = LTVector(a.airVel.x, 0.f, a.airVel.z);
                a.airborne = false; a.vy = 0.f; a.airVel = LTVector(0.f, 0.f, 0.f); a.replay = -1;
            } else if (a.vy > 0.f && got.y < want.y - .25f) a.vy = 0.f;   // (the head against something)
        } else if (askedDown && got.y <= want.y + .25f) {
            // nothing under it any more (off a ledge, the floor went away): falling, with the run's speed
            a.airborne = true; a.vy = 0.f; a.airTime = 0.f; a.jumping = false; a.replay = -1;
            a.airVel = asked > 0.f && dt > 0.f ? LTVector(got.x - before.x, 0.f, got.z - before.z) * (1.f / dt) : LTVector(0.f, 0.f, 0.f);
        }
        feet = got;
        if (a.airborne) note = a.jumping ? "jump" : (a.vy > 0.f ? "hop" : "fall");
        if (wasJumping && !a.airborne) {
            // landed: on the link's landing (go on with the route), else the jump was missed (on another's
            // head near the landing is not on it)
            LTVector underFeet;
            const bool onHead = BodyUnder(a.self, feet, dims, underFeet);
            const bool made = !onHead && std::fabs(feet.y - a.jumpLand.y) < 20.f && Flat(feet, a.jumpLand) < 96.f;
            Log("bot %p %s at (%.0f %.0f %.0f), aimed at (%.0f %.0f %.0f), %.2f s in the air%s", (void*)&a,
                made ? "landed" : "MISSED", feet.x, feet.y, feet.z, a.jumpLand.x, a.jumpLand.y, a.jumpLand.z, a.airTime, onHead ? ", on a head" : "");
            if (!made && a.climbing) { a.climbMissAt = feet; a.climbMissTime = now; }
            a.climbing = false;
            if (!made) {
                // (another body on the landing or under it: the link is not at fault)
                if (!a.slowJump && !onHead && !BodyAt(a.self, a.jumpLand, dims)) Missed(a.jumpFrom, a.jumpLink);
                ++a.missed;
                a.route.clear(); a.nextPlan = std::min(a.nextPlan, now + .3f); a.lastNode = -1;
                note = "jump:missed";
            } else {
                if (a.waypoint < a.route.size() && a.route[a.waypoint].from == a.jumpFrom && a.route[a.waypoint].link == a.jumpLink) ++a.waypoint;
                note = "jump:landed";
            }
            a.jumping = false; a.approachSince = -1.f;
            a.progressPos = feet; a.progressTime = now;
        }
        if (!a.airborne && move && speed > 1.f) {
            if (blocked && a.mode == kHold) NativeBotBrain::StepBlocked(ai);
            // blocked at a jump link's face on the way to its take-off: jump from here (a full jump: after
            // the jump delay, as a player waits)
            if (blocked && jumpLink && a.jumpDelay >= .95f && Flat(feet, jumpLink->takeoff) < (jumpLink->flight >= 0 ? 24.f : 64.f)
                && std::fabs(feet.y - jumpLink->takeoff.y) < 16.f) {
                TakeOff(a, feet, *jumpLink, jumpFrom, jumpIndex);
                blocked = false;
                note = "jump:face";
            }
            // a step up on the way higher than the stair step: the player's hop onto it
            if (Flat(feet, a.hopPos) > 24.f || std::fabs(feet.y - a.hopPos.y) > 16.f) a.hops = 0;
            if (blocked && !jumpLink && !headTaken && !a.airborne && a.hops < 2 && steer.y > feet.y + kStepUp - 4.f && steer.y < feet.y + kJumpApex - 4.f
                && distance < 80.f) {
                a.airborne = true; a.airTime = 0.f; a.jumping = false;
                a.vy = LeaveFloor(a);
                a.airVel = dir * std::min(speed, kAirSpeed);
                blocked = false;
                if (a.hops++ == 0) a.hopPos = feet;
                note = "hop";
            }
            // ran into a box, a crate or a ledge it can jump onto: onto it, as a player would
            if (blocked && !jumpLink && !headTaken && !a.airborne && a.mode != kHold && now >= a.nextClimb && a.jumpDelay >= .95f && Afford(320)
                && !(now - a.climbMissTime < 2.f && Flat(feet, a.climbMissAt) < 32.f)) {
                a.nextClimb = now + .4f;
                Link climb;
                if (ClimbAhead(feet, dir, dims, speed, climb) && !BodyAt(a.self, climb.land, dims)) {
                    Log("bot %p climbs onto (%.0f %.0f %.0f) from (%.0f %.0f %.0f)", (void*)&a, climb.land.x, climb.land.y, climb.land.z,
                        feet.x, feet.y, feet.z);
                    TakeOff(a, feet, climb, -1, -1);
                    a.climbing = true;
                    blocked = false;
                    note = "jump:climb";
                }
            }
            if (blocked && a.mode != kHold && !jumpLink && now - a.routeTime > .5f) {
                // the route went through something the body does not get through: plan again soon. (native
                // port) With no other body in the way the engine's own box collision is the truth (a gap too
                // narrow for the box, a player clip the planner's rays miss): that edge is closed for good,
                // both ways; a body in the way only makes it dearer for a while. A straight run there waits.
                // (any other body near it counts: in a crowd the box is held back by bodies at its sides too)
                bool bodyThere = false;
                for (const BodyBox& b : BodyBoxes())
                    if (b.h != a.self && Flat(b.feet, feet) < 2.f * (dims.x + b.dims.x) + 16.f && std::fabs(b.feet.y - feet.y) < 2.f * dims.y)
                        bodyThere = true;
                a.direct = false; a.nextDirect = now + (bodyThere ? .5f : 2.f);
                a.lastBlocked = now;
                Replans(a, bodyThere ? "walk blocked by a body" : "walk blocked (closed)", feet, steer);
                if (a.waypoint >= 1 && a.waypoint < a.route.size()) {
                    Graph& g = TheGraph();
                    const int from = a.route[a.waypoint - 1].node, to = a.route[a.waypoint].node;
                    // (closed only with the feet on that edge's floor: a body resting on a lip or a
                    // head above it says nothing about the edge)
                    if (from >= 0 && from < (int)g.nodes.size() && to >= 0 && to < (int)g.nodes.size()) {
                        const bool level = std::fabs(feet.y - g.nodes[from].p.y) < 6.f;
                        for (int d = 0; d < 8; ++d)
                            if (g.nodes[from].edge[d] == to) {
                                if (bodyThere || !level) g.nodes[from].cost[d] += 200.f;
                                else {
                                    g.nodes[from].edge[d] = -1;
                                    if (g.nodes[to].edge[d ^ 1] == from) g.nodes[to].edge[d ^ 1] = -1;
                                    ++g.version;
                                }
                            }
                        for (Link& l : g.nodes[from].links)
                            if (l.to == to && l.kind == kLinkTrailWalk) l.cost += bodyThere ? 200.f : 2000.f;
                    }
                }
                a.route.clear(); a.nextPlan = std::min(a.nextPlan, now + .2f);
            }
        }
        a.jumpDelay = std::min(1.f, a.jumpDelay + 1.2f * dt);
        if (!a.airborne && a.crouched && StandUp(ai->m_hObject, kCrouchLift)) a.crouched = false;
        if (!a.airborne) { a.lastGround = feet; a.grounded = true; }
        else if (a.airTime > 4.f && a.grounded) {
            // fell out of the world (no floor for 4 s): back to the last floor it stood on
            feet = a.lastGround;
            a.airborne = false; a.vy = 0.f; a.airVel = LTVector(0.f, 0.f, 0.f); a.jumping = false;
            LTVector c(feet.x, feet.y + dims.y, feet.z);
            g_pLTServer->SetObjectPos(ai->m_hObject, &c);
        }
    } else if (a.airborne) {
        const bool wasJumping = a.jumping;
        AirMove(a, feet, dt, dims);
        if (std::strcmp(note, "jump:up") && std::strcmp(note, "jump:gap") && std::strcmp(note, "jump:trail"))
            note = a.jumping ? "jump" : (a.vy > 0.f ? "hop" : "fall");
        if (wasJumping && !a.airborne) {
            // landed: on the link's landing (go on with the route), else the jump was missed
            const bool made = std::fabs(feet.y - a.jumpLand.y) < 20.f && Flat(feet, a.jumpLand) < 96.f;
            Log("bot %p %s at (%.0f %.0f %.0f), aimed at (%.0f %.0f %.0f), %.2f s in the air", (void*)&a,
                made ? "landed" : "MISSED", feet.x, feet.y, feet.z, a.jumpLand.x, a.jumpLand.y, a.jumpLand.z, a.airTime);
            if (!made && a.climbing) { a.climbMissAt = feet; a.climbMissTime = now; }
            a.climbing = false;
            if (!made) {
                // (native port) another body in the way of the flight: the link is not at fault
                if (!a.slowJump && !a.bodyHeld) Missed(a.jumpFrom, a.jumpLink);
                ++a.missed;
                a.route.clear(); a.nextPlan = std::min(a.nextPlan, now + .3f); a.lastNode = -1;
                note = "jump:missed";
            } else {
                if (a.waypoint < a.route.size() && a.route[a.waypoint].from == a.jumpFrom && a.route[a.waypoint].link == a.jumpLink) ++a.waypoint;
                note = "jump:landed";
            }
            a.jumping = false; a.approachSince = -1.f;
            a.progressPos = feet; a.progressTime = now;
        }
    } else if (move && speed > 1.f) {
        bool blocked = false;
        const bool down = !jumpLink && (steer.y < feet.y - kStepDown + 1.f || unsticking);
        GroundMove(a, feet, dir, std::min(distance, speed * speedScale * dt), speed, dims, down, blocked);
        if (blocked && a.mode == kHold) NativeBotBrain::StepBlocked(ai);
        // blocked at a jump link's face on the way to its take-off: jump from here
        if (blocked && jumpLink && !a.airborne && Flat(feet, jumpLink->takeoff) < (jumpLink->flight >= 0 ? 24.f : 64.f)
            && std::fabs(feet.y - jumpLink->takeoff.y) < 16.f) {
            TakeOff(a, feet, *jumpLink, jumpFrom, jumpIndex);
            blocked = false;
            note = "jump:face";
        }
        // a step up on the way that the walk could not take (the waypoint is a ledge higher than a
        // step): the player's hop onto it
        if (Flat(feet, a.hopPos) > 24.f || std::fabs(feet.y - a.hopPos.y) > 16.f) a.hops = 0;
        if (blocked && !jumpLink && !a.airborne && a.hops < 2 && steer.y > feet.y + kStepUp - 4.f && steer.y < feet.y + kJumpApex - 4.f
            && distance < 80.f) {
            a.airborne = true; a.airTime = 0.f;
            a.vy = LeaveFloor(a);
            a.airVel = dir * std::min(speed, kAirSpeed);
            blocked = false;
            if (a.hops++ == 0) a.hopPos = feet;
            note = "hop";
        }
        // (native port) ran into a box, a crate or a ledge it can jump onto: onto it, as the player
        // would, instead of standing pressed against it until the route goes round
        if (blocked && !jumpLink && !a.airborne && a.mode != kHold && now >= a.nextClimb && Afford(320)
            && !(now - a.climbMissTime < 2.f && Flat(feet, a.climbMissAt) < 32.f)) {
            a.nextClimb = now + .4f;
            Link climb;
            if (ClimbAhead(feet, dir, dims, speed, climb) && !BodyAt(a.self, climb.land, dims)) {
                Log("bot %p climbs onto (%.0f %.0f %.0f) from (%.0f %.0f %.0f)", (void*)&a, climb.land.x, climb.land.y, climb.land.z,
                    feet.x, feet.y, feet.z);
                TakeOff(a, feet, climb, -1, -1);
                a.climbing = true;
                blocked = false;
                note = "jump:climb";
            }
        }
        if (blocked && a.mode != kHold && !jumpLink) {
            // the route went through something (another bot, a door): plan again soon
            a.direct = false; a.nextDirect = now + .5f;
            if (now - a.routeTime > .5f) {
                Replans(a, "walk blocked", feet, steer);
                // (native port) the edge it was blocked on costs more (the planning walk passed where the body
                // does not): the plans after this one go round it, instead of the same blocked way again
                if (a.waypoint >= 1 && a.waypoint < a.route.size()) {
                    Graph& g = TheGraph();
                    const int from = a.route[a.waypoint - 1].node, to = a.route[a.waypoint].node;
                    if (from >= 0 && from < (int)g.nodes.size() && to >= 0) {
                        for (int d = 0; d < 8; ++d)
                            if (g.nodes[from].edge[d] == to) g.nodes[from].cost[d] += 200.f;
                        for (Link& l : g.nodes[from].links)
                            if (l.to == to && l.kind == kLinkTrailWalk) l.cost += 200.f;
                    }
                }
                a.route.clear(); a.nextPlan = std::min(a.nextPlan, now + .2f);
            }
        }
    } else {
        // standing: stay on the floor (or on another's head), fall when it is gone
        float y, normal, headY;
        const bool onFloor = Floor(feet.x, feet.z, feet.y + kStepUp * .5f, feet.y - kStepDown * .5f, y, normal);
        const bool onHead = BodyTop(a.self, feet.x, feet.z, feet.y + kStepUp * .5f, feet.y - kStepDown * .5f, dims, headY);
        if (onFloor || onHead) {
            feet.y = onHead && (!onFloor || headY > y) ? headY : y;
            a.lastGround = feet; a.grounded = true;
        } else if (Floor(feet.x, feet.z, feet.y + 1.f, feet.y - 6000.f, y, normal)) {
            a.airborne = true; a.vy = 0.f; a.airVel = LTVector(0.f, 0.f, 0.f); a.airTime = 0.f;
        } else {
            // nothing at all below: the feet are inside a brush (a spawn or a push put it there). The
            // floor above the head or beside it, else the last floor it stood on; falling would only
            // go through the world (the AI moves with FLAG_GOTHRUWORLD).
            bool found = false;
            if (Floor(feet.x, feet.z, feet.y + 2.f * dims.y + 40.f, feet.y + 1.f, y, normal) && normal >= kMinNormalY
                && !Blocked(LTVector(feet.x, y + 1.f, feet.z), LTVector(feet.x, y + 2.f * dims.y, feet.z))) {
                feet.y = y; found = true;
            }
            for (int d = 0; d < 8 && !found; ++d) {
                const float x = feet.x + kDX[d] * kCell, z = feet.z + kDZ[d] * kCell;
                if (Floor(x, z, feet.y + kStepUp, feet.y - kMaxDrop, y, normal) && normal >= kMinNormalY) {
                    feet = LTVector(x, y, z); found = true;
                }
            }
            if (!found && a.grounded) { feet = a.lastGround; found = true; }
            if (found) { a.lastGround = feet; a.grounded = true; }
            note = "unstick";
        }
    }
    if (!a.airborne && move) { a.lastGround = feet; a.grounded = true; }

    // what it did
    LTVector moved(feet.x - start.x, 0.f, feet.z - start.z);
    const float flat = moved.Mag();
    if (flat > .05f && dt > 0.f) {
        a.moveDir = moved * (1.f / flat);
        a.movedSpeed = flat / dt;
        a.lastMoveTime = now;
    }
    if (NativeBotTrace::File()) {
        char both[96];
        snprintf(both, sizeof(both), "%s|%s", note, in.note);
        NativeBotTrace::Note(ai, both);
    }
    if ((feet - start).MagSqr() < .0001f) return false;
    next = LTVector(feet.x, feet.y + dims.y, feet.z);
    return true;
}
// CAIHuman::UpdateMovement of a Driven() bot: replaces the AI's own movement and floor snapping (the
// shipped AI cannot walk without volumes; the snapping refused height changes of more than two body
// heights and so held a bot that left a ledge in the air). pos: the object's position. The AI's own
// move request (bMove / movePos) is not used. Returns the position to move the object to.
inline LTVector Update(CAIHuman* ai, const LTVector& pos, LTBOOL bMove, const LTVector& movePos) {
    (void)bMove; (void)movePos;
    LTVector next;
    return Step(ai, pos, next) ? next : pos;
}

// Called from CAIObject::UpdateAnimation, after the states chose posture / movement / direction:
// the lower body shows what the bot really does (stand when it stands, run or strafe the way it moves,
// the jump pose in a jump and a fall). movement: what the animator plays (eJumping is taken from it),
// direction: the AI's; forward / right: the AI's facing.
inline void Animate(CAIObject* ai, CAnimatorPlayer::Movement& movement, CAnimatorPlayer::Direction& direction,
                    LTVector forward, LTVector right) {
    const float now = g_pLTServer->GetTime();
    if (!Active(ai)) {
        // a bot the shipped AI moves (a world with AI volumes): stand when it did not move (its
        // movement can refuse a step out of the volumes while the state keeps a run animation)
        if (!ai || !(NativeTagEnabled() || NativeBotOmaEnabled()) || !ai->IsBotMode() || ai->IsDead()) return;
        Seen& seen = SeenBots()[ai];
        const LTVector pos = ai->GetPosition();
        if (Flat(pos, seen.pos) > .5f) seen.lastMove = now;
        seen.pos = pos;
        if (now - seen.lastMove > .3f && direction != CAnimationSet::eNone) {
            direction = CAnimationSet::eNone;
            if (movement == CAnimationSet::eDash) movement = CAnimationSet::eRunning;
        }
        return;
    }
    CAIHuman* human = dynamic_cast<CAIHuman*>(ai);
    auto found = Agents().find(human);
    if (found == Agents().end()) return;
    const Agent& a = found->second;
    if (a.airborne && (a.jumping || a.vy > 100.f || (a.vy < 0.f && a.airTime > .2f))) {
        movement = CAnimationSet::eJumping;
        return;
    }
    // on the floor: no jump pose (the shipped AI sets one for the jump waypoints of its own path; the
    // hook gives the animator the AI's own movement unless this one is the jump)
    if (movement == CAnimationSet::eJumping) movement = CAnimationSet::eRunning;
    if (ai->GetMovement() == CAnimationSet::eJumping) ai->SetMovement(CAnimationSet::eRunning);
    if (now - a.lastMoveTime > .15f || a.movedSpeed < 25.f) {
        direction = CAnimationSet::eNone;
        if (movement == CAnimationSet::eDash) movement = CAnimationSet::eRunning;
        return;
    }
    forward.y = right.y = 0.f;
    if (forward.MagSqr() < .0001f || right.MagSqr() < .0001f) return;
    forward.Normalize(); right.Normalize();
    const float f = a.moveDir.Dot(forward), r = a.moveDir.Dot(right);
    if (f > .7f) direction = CAnimationSet::eForward;
    else if (f < -.7f) direction = CAnimationSet::eBackward;
    else if (r > 0.f) direction = f > .3f ? CAnimationSet::eRightForward : (f < -.3f ? CAnimationSet::eRightBackward : CAnimationSet::eRight);
    else direction = f > .3f ? CAnimationSet::eLeftForward : (f < -.3f ? CAnimationSet::eLeftBackward : CAnimationSet::eLeft);
    if (movement != CAnimationSet::eWalking && movement != CAnimationSet::eRunning && movement != CAnimationSet::eDash)
        movement = CAnimationSet::eRunning;
    if (direction == CAnimationSet::eForward && movement == CAnimationSet::eRunning) movement = CAnimationSet::eDash;
}

// (native port) What a driven bot's body does, as a player's keys and moves say it: the player's
// animation logic drives its animator from this (native_bot_animation.h). False: not driven here.
struct BodyState {
    bool keys = false;      // a run key held: the body is driven along runDir (its wish, not where a wall let it go)
    LTVector runDir;
    bool airborne = false;
    int leaps = 0;          // its take-offs so far: a new one when it leaves the floor = a jump, else a fall
};
inline bool BodyOf(CAIObject* ai, BodyState& out) {
    if (!Active(ai)) return false;
    CAIHuman* human = dynamic_cast<CAIHuman*>(ai);
    auto found = Agents().find(human);
    if (found == Agents().end()) return false;
    const Agent& a = found->second;
    if (EnginePhysics()) {
        out.keys = a.running;
        out.runDir = a.lastRunDir;
    } else {
        out.keys = g_pLTServer->GetTime() - a.lastMoveTime < .15f && a.movedSpeed >= 25.f;
        out.runDir = a.moveDir;
    }
    out.airborne = a.airborne;
    out.leaps = a.leaps;
    return true;
}
}
