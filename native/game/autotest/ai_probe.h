// game/autotest/ai_probe.h - native port: the interface between Object.dylib's character probe
// (game/autotest/ai_probe.cpp) and the -autotest driver (engine/sys/mac/app/host_autotest.cpp, which
// looks the function up with dlsym). Plain C layout. Development only.
#ifndef NATIVE_AI_PROBE_H
#define NATIVE_AI_PROBE_H

struct NativeAutotestCharacter
{
	float hp, maxHp;              // CDestructible hit points
	float armor, maxArmor;        // CDestructible armor points
	int canDamage;                // CDestructible::GetCanDamage
	int dead;                     // CDestructible::IsDead
	int ai;                       // 1: a CAIObject (the fields below are set)
	int npcType;                  // CAIObject::GetNPCType (eNPCType, Ai.h)
	int zombie;                   // CAIObject::IsZombieType
	int lastHitNode;              // CCharacter::GetModelNodeLastHit (ModelNode; 255: none)
	int lastHitLoc;               // its HitLocation (ClientServerShared.h: HL_HEAD 1, HL_TORSO 2, ...)
	char tmpl[64];                // the AI's attribute template (AIBM_Template::szName)
};

// fills *out for a character object (player or AI); returns 0 when hObject is not a character
typedef int (*FnNativeAutotestCharacter)(void *hObject, NativeAutotestCharacter *out);
#define NATIVE_AUTOTEST_CHARACTER_SYMBOL "native_autotest_character"

#endif
