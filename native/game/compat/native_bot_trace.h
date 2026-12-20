#pragma once
// native port: development trace of the local bots' locomotion (OMA / TAG on maps without AI
// volumes). Only active when the autotest harness runs with CA_BOT_TRACE=1: every 0.25 s per bot,
// one CSV row in $CA_AUTOTEST_OUT/bottrace.csv (position, gap between the feet and the floor below,
// movement / direction / animation, state, goal, target, what the native navigation did).
// tests/autotest/e2e/bottrace.py turns it into airborne / stuck shares.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include "AIUtils.h"
#include "AIHuman.h"
#include "AITarget.h"
#include "AIState.h"
#include "AIGoalMgr.h"
#include "AIGoalAbstract.h"

namespace NativeBotTrace {
inline FILE* File() {
    static FILE* file = NULL;
    static bool tried = false;
    if (tried) return file;
    tried = true;
    const char* on = std::getenv("CA_BOT_TRACE");
    const char* dir = std::getenv("CA_AUTOTEST_OUT");
    if (!on || on[0] != '1' || !dir || !dir[0]) return NULL;
    std::string path = std::string(dir) + "/bottrace.csv";
    file = std::fopen(path.c_str(), "w");
    if (file) std::fprintf(file, "t,bot,alive,x,y,z,dimsy,gap,normaly,movement,direction,posture,state,goal,target,targetdist,nav,anims\n");
    return file;
}
// What the native navigation did for this AI in its last update (set by native_bot_navigation.h).
inline std::map<const void*, std::string>& NavNote() { static std::map<const void*, std::string> notes; return notes; }
inline void Note(const void* ai, const char* text) { if (File()) NavNote()[ai] = text; }

inline void Sample(CAIObject* ai) {
    FILE* file = File();
    if (!file || !ai || !ai->IsBotMode()) return;
    static std::map<const void*, float> next;
    const float now = g_pLTServer->GetTime();
    float& due = next[ai];
    if (now < due) return;
    due = now + .25f;
    LTVector pos, dims;
    g_pLTServer->GetObjectPos(ai->m_hObject, &pos);
    g_pPhysicsLT->GetObjectDims(ai->m_hObject, &dims);
    IntersectQuery query;
    IntersectInfo hit;
    query.m_From = pos;
    query.m_To = pos - LTVector(0.f, 5000.f, 0.f);
    query.m_Flags = INTERSECT_OBJECTS | IGNORE_NONSOLID | INTERSECT_HPOLY;
    query.m_FilterFn = GroundFilterFn;
    float gap = 99999.f, normal = 0.f;
    if (g_pLTServer->IntersectSegment(&query, &hit)) {
        gap = (pos.y - dims.y) - hit.m_Point.y;
        normal = hit.m_Plane.m_Normal.y;
    }
    float targetDist = -1.f;
    if (ai->HasTarget() && ai->GetTarget()->GetObject()) {
        LTVector target;
        g_pLTServer->GetObjectPos(ai->GetTarget()->GetObject(), &target);
        targetDist = (target - pos).Mag();
    }
    std::string anims;
    for (int tracker = 0; tracker < 4; ++tracker) {
        HMODELANIM anim = INVALID_MODEL_ANIM;
        if (g_pModelLT->GetCurAnim(ai->m_hObject, (ANIMTRACKERID)tracker, anim) != LT_OK || anim == INVALID_MODEL_ANIM) continue;
        const char* name = g_pLTServer->GetAnimName(ai->m_hObject, anim);
        if (!anims.empty()) anims += '|';
        anims += name ? name : "?";
    }
    const CAIGoalAbstract* goal = ai->GetGoalMgr() ? ai->GetGoalMgr()->GetCurrentGoal() : NULL;
    std::map<const void*, std::string>::iterator note = NavNote().find(ai);
    std::fprintf(file, "%.2f,%d,%d,%.1f,%.1f,%.1f,%.1f,%.1f,%.2f,%d,%d,%d,%s,%s,%d,%.0f,%s,%s\n",
        now, ai->GetBotID(), ai->IsDead() ? 0 : 1, pos.x, pos.y, pos.z, dims.y, gap, normal,
        (int)ai->GetMovement(), (int)ai->GetDirection(), (int)ai->GetPosture(),
        ai->GetState() ? ai->GetState()->GetName() : "-",
        goal ? s_aszGoalTypes[goal->GetGoalType()] : "-",
        ai->HasTarget() ? 1 : 0, targetDist,
        note != NavNote().end() ? note->second.c_str() : "-", anims.c_str());
    std::fflush(file);
}
}
