// ca_server_test_game.cpp - the game side of ca_server_test (engine/tools/ca_server_test.cpp).
//
// Compiled with Object.dylib's flags and precompiled header (mk/game.mk: G_Object_FLAGS), so the
// structures it fills and the inline accessors it calls have exactly the module's layout. It only
// builds data and reads members; no game code runs here. Plain C entry points for the engine-side
// test program (which is compiled with the engine's flags and cannot include game headers).
#include "CBANetDefs.h"          // CBANetClientData, NetGame (GAME/Shared/NetDefs.h), GameType
#include "GameServerShell.h"     // CGameServerShell accessors
#include "CombatMsg.h"           // SERVERSHELL_SINGLEPLAY_SETWORLD / _USERINFO (SHARED/)
#include "AIVolumeMgr.h"         // CAIVolumeMgr (g_pAIVolumeMgr, exported by Object.dylib)
// This file is not part of Object.dylib: the class registration references of the module headers
// below (LINKTO_MODULE -> g_n<module>, defined by the module's members) are left out.
#include "CommonUtilities.h"
#undef LINKTO_MODULE
#define LINKTO_MODULE(linkto_module_name)
#include "AI.h"                  // CAIObject::AIList (CAIObject::m_lstAIs, exported by Object.dylib)
#include "ServerMissionMgr.h"    // CServerMissionMgr::GetMissionState

#include <strstream>

// What CBAConnectionMgr::SetupServerSinglePlayer puts in m_NetClientData (+ the name the
// waiting room's StartServerAsSinglePlayer copies): name, player GUID, model 0.
extern "C" size_t ca_svtest_ClientData(void *pBuf, size_t nBuf, const char *pName, const char *pGuid)
{
	if (!pBuf || nBuf < sizeof(CBANetClientData))
		return 0;
	CBANetClientData *p = (CBANetClientData *)pBuf;
	memset(p, 0, sizeof(*p));
	SAFE_STRCPY(p->m_szName, pName);
	SAFE_STRCPY(p->m_szPlayerGuid, pGuid);
	p->m_ePlayerModelId = 0;
	for (size_t i = 0; pName[i] && i + 1 < MAX_PLAYER_NAME; ++i)
		p->m_wszName[i] = (wchar_t)(unsigned char)pName[i];
	return sizeof(CBANetClientData);
}

// CBAConnectionMgr::SetupServerSinglePlayer + StartServerAsSinglePlayer: m_NetGame with the room's
// game type, no asset precache, not a performance test, stand-alone.
extern "C" size_t ca_svtest_NetGame(void *pBuf, size_t nBuf, int nGameType)
{
	if (!pBuf || nBuf < sizeof(NetGame))
		return 0;
	NetGame *p = (NetGame *)pBuf;
	memset(p, 0, sizeof(*p));
	p->m_bPreCacheAssets = false;
	p->m_bPerformanceTest = false;
	p->m_bStandAlone = true;
	p->m_byType = (uint8)nGameType;
	return sizeof(NetGame);
}

extern "C" int ca_svtest_GameTypeCooperativeMission() { return eGameTypeCooperativeMission; }

// CGameClientShell::SendClientLoadedMessage's message ID (SHARED/MsgIDs.h)
extern "C" int ca_svtest_MsgClientLoaded() { return MID_CLIENT_LOADED; }

// CBAConnectionMgr::CreateWorldCmd, the same stream statements.
extern "C" void ca_svtest_CreateWorldCmd(char *pBuf, size_t nBuf, int nServerID, int nMaxPlayer, int nGoal, int nMapID,
                                         int nModeID)
{
	memset(pBuf, 0, nBuf);
	std::ostrstream kStream(pBuf, (std::streamsize)nBuf - 1);
	kStream << (int)SERVERSHELL_SINGLEPLAY_SETWORLD << std::endl;
	kStream << nServerID << std::endl;
	kStream << "SinglePlay" << std::endl;
	kStream << nMaxPlayer << std::endl;
	kStream << nGoal << std::endl;
	kStream << nMapID << std::endl;
	kStream << nModeID << std::endl;
	kStream << nGoal << std::endl;
}

// CBAConnectionMgr::CreateMyLobbyUserInfo (patched: zeroed 513-byte buffer, the stream gets 512
// bytes, the text ends with std::ends), the same statements and fields with the values of the
// test instead of CharInfo's. The function itself is CShell.dylib's and cannot run here: CharInfo's
// constructor needs the client's attribute managers (LevelButeMgr::GetGrade), which only an
// initialised CGameClientShell has. Returns strlen of the message.
extern "C" size_t ca_svtest_UserInfoCmd(char *pOut, size_t nOut, uint32 dwUID, uint32 dwSID, uint32 dwRoomUserKey,
                                        uint32 dwTeam, uint32 dwExp, float fKDR)
{
	char szMsg[512+1] = {};

	std::ostrstream memStream(szMsg, sizeof(szMsg) - 1);
	memStream << (int)SERVERSHELL_SINGLEPLAY_USERINFO << std::endl;

	memStream << (DWORD)dwUID << std::endl;
	memStream << (DWORD)dwSID << std::endl;
	memStream << (DWORD)dwRoomUserKey << std::endl;
	memStream << (DWORD)dwTeam << std::endl;
	memStream << (DWORD)dwExp << std::endl;
	memStream << (float)fKDR << std::endl; // m_fKDR
#if defined(_Ladder)
	memStream << (float)0.0f << std::endl;           // GetMMRPoint
#endif
#ifdef COVER_MARK
	memStream << (DWORD)0 << std::endl;              // GetCoverRankMarkID
	memStream << (float)0.0f << std::endl;           // GetCoverNationMarkID
#endif
	memStream << std::ends;

	size_t n = strnlen(szMsg, sizeof(szMsg));
	if (nOut)
	{
		size_t c = n < nOut - 1 ? n : nOut - 1;
		memcpy(pOut, szMsg, c);
		pOut[c] = 0;
	}
	return n;
}

// Members of the module's server shell (g_pGameServerShell, exported by Object.dylib).
extern "C" void *ca_svtest_RewardCalculateButeMgr(void *pShell)
{
	return pShell ? (void *)((CGameServerShell *)pShell)->GetRewardCalculateButeMgr() : NULL;
}
extern "C" void *ca_svtest_ServerMissionMgr(void *pShell)
{
	return pShell ? (void *)((CGameServerShell *)pShell)->GetServerMissionMgr() : NULL;
}
extern "C" int ca_svtest_GameType(void *pShell)
{
	return pShell ? (int)((CGameServerShell *)pShell)->GetGameType() : -1;
}
extern "C" int ca_svtest_IsSinglePlay(void *pShell)
{
	return pShell ? (((CGameServerShell *)pShell)->IsSinglePlay() ? 1 : 0) : -1;
}

// AIVolumes are lite objects (CF_CLASSONLY): the world load hands them to the AI volume manager
// instead of the engine's object list. pVolumeMgr: &g_pAIVolumeMgr in the module.
extern "C" int ca_svtest_NumAIVolumes(void *ppVolumeMgr)
{
	CAIVolumeMgr *pMgr = ppVolumeMgr ? *(CAIVolumeMgr **)ppVolumeMgr : NULL;
	return pMgr ? (int)pMgr->GetNumVolumes() : -1;
}

// The mission manager's state (CServerMissionMgr::m_eMissionState, kMissionState_*; -1: no shell /
// no manager). CCooperativeMissionMgr overrides the virtual GetMissionState with its coop result
// state, so the base class's accessor is called by name.
extern "C" int ca_svtest_MissionState(void *pShell)
{
	CServerMissionMgr *pMgr = pShell ? ((CGameServerShell *)pShell)->GetServerMissionMgr() : NULL;
	return pMgr ? pMgr->CServerMissionMgr::GetMissionState() : -1;
}
extern "C" int ca_svtest_MissionStateObjectPlay() { return CServerMissionMgr::kMissionState_ObjectPlay; }
extern "C" int ca_svtest_AIFreeze(void *pShell)
{
	return pShell ? (((CGameServerShell *)pShell)->GetAIFreeze() ? 1 : 0) : -1;
}

// The module's AI list (pAIList: &CAIObject::m_lstAIs in the module; every CAIObject adds itself
// in its constructor). pUpdated: AIs past their first complete update (CAIObject::PostUpdate clears
// m_bFirstUpdate; an AI frozen by GetAIFreeze or not updated by the engine keeps it). pIDs: up to
// nIDs object pointers, to tell AIs made during the match from the ones the world load placed.
extern "C" int ca_svtest_AIStats(void *pAIList, int *pUpdated, int *pAlive, void **pIDs, int nIDs)
{
	*pUpdated = *pAlive = 0;
	if (!pAIList)
		return -1;
	const CAIObject::AIList &list = *(const CAIObject::AIList *)pAIList;
	int n = 0;
	for (CAIObject::AIList::const_iterator it = list.begin(); it != list.end(); ++it, ++n)
	{
		CAIObject *pAI = *it;
		if (n < nIDs)
			pIDs[n] = pAI;
		if (!pAI)
			continue;
		if (!pAI->IsFirstUpdate())
			++*pUpdated;
		if (!pAI->IsDead())
			++*pAlive;
	}
	return n;
}

// The server shell's lobby user info for a room user key (CGameServerShell::m_mLobbyUserInfoMap,
// which CCBAGameServerShell::ServerAppMessageFn fills for SERVERSHELL_SINGLEPLAY_USERINFO). The map
// is protected: a derived class names it (a pointer to member; nothing is constructed).
typedef std::map<DWORD, _LOBBY_USER_INFO> CaSvTestLobbyUserInfoMap;
struct CaSvTestServerShellAccess : public CGameServerShell
{
	static CaSvTestLobbyUserInfoMap CGameServerShell::*LobbyUserInfoMap()
	{
		return &CaSvTestServerShellAccess::m_mLobbyUserInfoMap;
	}
};
// returns the number of entries (-1: no shell); *pFound: the key is there, with its fields
extern "C" int ca_svtest_LobbyUserInfo(void *pShell, uint32 dwRoomUserKey, int *pFound, uint32 *pUID, uint32 *pSID,
                                       uint32 *pTeam, uint32 *pExp, float *pKDR)
{
	*pFound = 0;
	if (!pShell)
		return -1;
	const CaSvTestLobbyUserInfoMap &map = ((CGameServerShell *)pShell)->*CaSvTestServerShellAccess::LobbyUserInfoMap();
	CaSvTestLobbyUserInfoMap::const_iterator it = map.find(dwRoomUserKey);
	if (it != map.end())
	{
		*pFound = 1;
		*pUID = it->second.m_dwUID;
		*pSID = it->second.m_dwSID;
		*pTeam = it->second.m_dwTeam;
		*pExp = it->second.m_dwExp;
		*pKDR = it->second.m_fKDR;
	}
	return (int)map.size();
}
