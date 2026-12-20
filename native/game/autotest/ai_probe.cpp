// game/autotest/ai_probe.cpp - native port: a character's state on the in-process server for the
// -autotest driver (engine/sys/mac/app/host_autotest.cpp: log-ai-health, aim-ai's target reports).
// Development only: nothing in the game calls it; the driver looks the function up in Object.dylib
// with dlsym.
//
// native_autotest_character(hObject, out) reads what the game itself keeps: the CDestructible's hit
// and armor points (what a hit takes away, what a kill needs), whether it can be damaged, and for
// an AI its NPC type, zombie flag and attribute template (AIButes), plus the model node the last
// hit struck and the hit location the skeleton gives that node.
#include "AI.h"
#include "AIButeMgr.h"
#include "AIUtils.h"
#include "Character.h"
#include "ModelButeMgr.h"
#include "ServerUtilities.h"

#include "ai_probe.h"

#include <string.h>

extern "C" __attribute__((visibility("default")))
int native_autotest_character(void *hObject, NativeAutotestCharacter *pOut)
{
	if (!g_pLTServer || !hObject || !pOut)
		return 0;
	HOBJECT h = (HOBJECT)hObject;
	if (!IsCharacter(h))
		return 0;
	CCharacter *pChar = (CCharacter *)g_pLTServer->HandleToObject(h);
	if (!pChar)
		return 0;
	memset(pOut, 0, sizeof(*pOut));
	const CDestructible *pDamage = pChar->GetDestructible();
	pOut->hp = pDamage->GetHitPoints();
	pOut->maxHp = pDamage->GetMaxHitPoints();
	pOut->armor = pDamage->GetArmorPoints();
	pOut->maxArmor = pDamage->GetMaxArmorPoints();
	pOut->canDamage = pDamage->GetCanDamage() ? 1 : 0;
	pOut->dead = pDamage->IsDead() ? 1 : 0;
	pOut->lastHitNode = (int)pChar->GetModelNodeLastHit();
	pOut->lastHitLoc = g_pModelButeMgr && pChar->GetModelNodeLastHit() != eModelNodeInvalid ?
		(int)g_pModelButeMgr->GetSkeletonNodeLocation(pChar->GetModelSkeleton(), pChar->GetModelNodeLastHit()) : 0;
	if (IsAI(h))
	{
		CAIObject *pAI = (CAIObject *)pChar;
		pOut->ai = 1;
		pOut->npcType = (int)pAI->GetNPCType();
		pOut->zombie = pAI->IsZombieType() ? 1 : 0;
		if (const AIBM_Template *pTemplate = pAI->GetAITemplate())
		{
			strncpy(pOut->tmpl, pTemplate->szName, sizeof(pOut->tmpl) - 1);
			pOut->tmpl[sizeof(pOut->tmpl) - 1] = 0;
		}
	}
	return 1;
}
