// ca_server_test - the in-process single-play server gate (PLAN_1TO1.md 2.10: B22, with B19, B28).
//
// `make ENGINE_RENDERER=d3d server-test` runs it in a fresh clone of the game data, in two phases.
//
// The engine starts like the client (WinMain/RunClientApp/StartClient of kernel/src/sys/win/
// client.cpp: command line, locale, an offscreen main window, dsi_Init, ModelManager, cm_Init,
// CClientMgr::Init with the 105 resource trees) with a host client shell (CServerTestShell below,
// registered in this executable) in place of CShell.dylib. Each cycle then starts Cabin Fever the
// way CShell does when the waiting room starts a single-play room (ScreenXMLWaitingRoom::
// OnStartSinglePlay -> CBAConnectionMgr::CreateWorldCmd / SetupServerSinglePlayer /
// StartServerAsSinglePlayer; the game-side structures and command strings are built by
// ca_server_test_game.cpp with Object.dylib's own flags), runs the simulation for a number of
// seconds and ends the match; the second cycle must find a freshly loaded module (B28: dlclose
// really unloads it; the shell's m_pRewardCalculateButeMgr is NULL again when InitGameType starts,
// CAIObject's function-local AllGotoNodeSet lives in the module's remapped data).
//
// --server-only (the server phase; PLAN_1TO1.md 2.10 item 2): no render mode and no client in the
// world. The server half of CClientShell::StartupLocal (CreateServerMgr: new CServerMgr, Init, the
// client's app GUID; SetGameInfo(NetGame{type, m_bStandAlone}), game convar IsSinglePlay=TRUE,
// AddResources (loads Object.dylib), Listen("local")) without the self-connect, then what
// CClientMgr::StartShell does for single play: CServerMgr::SendServerAppMessage(
// SERVERSHELL_SINGLEPLAY_SETWORLD <map> <mode> ...) -> InitGameType, MID_START_GAME, MID_START_LEVEL.
// The server is updated every 33 ms (CClientShell::Update, _SinglePlay; the time of
// MyServerInterface::Update) and deleted at the end of the match (~CClientShell). Without a loaded
// client the server keeps every object paused (CGameServerShell::StartSwitchingWorlds) and the coop
// mission waits for a player (CCooperativeMissionMgr::OnClientEnterWorld) - as on Windows; AI
// activity and the player are the client phase's checks. This phase needs no renderer.
//
// Default (the client phase): like CGameClientShell, the host shell starts the renderer in
// OnEngineInitialized (ILTClient::SetRenderMode: render_a on d3d9metal, offscreen) and each cycle
// goes through the engine's own client:
//   ILTClient::StartGame(STARTGAME_NORMAL, NetGame{type, m_bStandAlone}, CBANetClientData,
//                        m_CreateWorldCmd = SERVERSHELL_SINGLEPLAY_SETWORLD <map> <mode> ...)
//     -> CClientShell::StartupLocal (the server as above + a local connection)
//     -> CServerMgr::SendServerAppMessage(m_CreateWorldCmd)
// and runs the main loop (CClientMgr::Update: the client loads the world from the local server and
// enters it; the host shell then sends MID_CLIENT_LOADED like CGameClientShell, which unpauses the
// server's objects; the server runs the mission). ILTClient::Disconnect ends the match: the client
// shell deletes the server, which unloads Object.dylib. The client loads the render data of the
// world it enters (CWorldClientBSP::LoadRenderData): CABINFEVER.DAT's render blocks need render_a's
// R13 (32-bit child indices in d3d_renderblock.cpp, WP-RENDER) - without it the load runs off the
// data and the watchdog stops the test. `make server-test` runs this phase only when the staged
// d3d_renderblock.cpp has R13 (SERVER_TEST_CLIENT=auto) and says SKIP otherwise.
//
// Both phases send SERVERSHELL_SINGLEPLAY_USERINFO through ILTClient::HostServerAppMessage, as
// CBAConnectionMgr::CreateMyLobbyUserInfo does.
//
// Checks ("CHECK <name> OK|FAIL|SKIP ..."; the exit code is the number of failures):
//   clientmgr  CClientMgr::Init with the host shell returned LT_OK
//   render     (client) the host shell's SetRenderMode started render_a on a d3d9metal device
//   classes    Object.dylib registers WorldProperties, Door, SlidingDoor, RotatingDoor,
//              StartupCommand, AINodeGuard, LightGroup, ScaleSprite (B19) - per cycle
//   startgame  StartGame (client) / the server start (server-only) returned LT_OK, the server runs
//              a world
//   world      the world is CABINFEVER; 0 "Server is missing class" lines while loading it
//   objects    the AI volume manager holds AIVolumes (lite objects, CF_CLASSONLY), AINode and
//              GameStartPoint objects exist
//   mission    the server shell's mission manager is a CCooperativeMissionMgr (vtable), single
//              play, game type eGameTypeCooperativeMission; (client) COOP STATE GAMESTART was reached
//   lobbyuser  the server side of the single-play user info: a SERVERSHELL_SINGLEPLAY_USERINFO
//              message in CreateMyLobbyUserInfo's format, with the test's values (built by
//              ca_svtest_UserInfoCmd - a copy of the function's statements, not CShell's function,
//              which needs an initialised CGameClientShell for CharInfo), goes through
//              HostServerAppMessage; ServerAppMessageFn must return LT_OK and the server shell's
//              lobby user info map must hold the room user key with the UID, SID, team, experience
//              and KDR that were sent
//   player     (client) the local client entered the world, the server made a CCBAPlayerObj for it
//              and the host shell sent MID_CLIENT_LOADED (CInterfaceMgr sends it once the player is
//              in the world; until then the server keeps every object paused - FLAG_PAUSED, no
//              MID_UPDATE)
//   ai         server-only: CAIHuman objects exist during the simulated time (the plan's ">= 1
//              CAIHuman in 30 s"; the AIs the world load placed - paused, no client).
//              client: AI activity, not just the placed AIs: more AIs past their first complete
//              update (CAIObject::PostUpdate) than right after the world load and, in a match of
//              >= 30 s, CAIHuman objects made during the match (the first wave)
//   unload     at the end of the match Object.dylib is gone (dyld remove-image + dlopen RTLD_NOLOAD)
//   fresh      (cycle 2+) the module was mapped again and the shell's reward calculator was NULL
//              when InitGameType started (no state of the previous match)
//   shutdown   CClientMgr::Term and the engine teardown return
//
// usage: ca_server_test [--server-only] [--game DIR] [--seconds N] [--seconds2 N] [--cycles N]
//                       [--map ID] [--mode ID] [--players N] [--goal N] [--quiet] [engine args...]
//   The server writes into the data directory (logs, Game/Etc), so it only runs in a test data
//   clone (marker .ca-test-data, mk/test_data.sh) or with CA_ALLOW_REAL_DATA=1.
#include "bdefs.h"

#include "clientmgr.h"
#include "clientshell.h"
#include "servermgr.h"
#include "server_filemgr.h"
#include "client_filemgr.h"
#include "consolecommands.h"
#include "console.h"
#include "render.h"
#include "timemgr.h"
#include "model_manager.h"
#include "icommandlineargs.h"
#include "CA_LocaleLanguageCode.h"
#include "iltclient.h"
#include "iltserver.h"
#include "iclientshell.h"
#include "classbind.h"
#include "sys/mac/client_mac.h"
#include "host_mac.h"
#include "window_mac.h"
#include "ltmac_hooks.h"   // ltmac_PoolPush/Pop (WP-HOST)

#include <string>
#include <vector>
#include <set>
#include <dlfcn.h>
#include <execinfo.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

extern bool g_bMacHostClientShell;     // engine/sys/mac/dsys_interface.cpp

// ca_server_test_game.cpp (Object.dylib's flags)
extern "C" size_t ca_svtest_ClientData(void *pBuf, size_t nBuf, const char *pName, const char *pGuid);
extern "C" size_t ca_svtest_NetGame(void *pBuf, size_t nBuf, int nGameType);
extern "C" int ca_svtest_GameTypeCooperativeMission();
extern "C" int ca_svtest_MsgClientLoaded();
extern "C" void ca_svtest_CreateWorldCmd(char *pBuf, size_t nBuf, int nServerID, int nMaxPlayer, int nGoal, int nMapID,
                                         int nModeID);
extern "C" size_t ca_svtest_UserInfoCmd(char *pOut, size_t nOut, uint32 dwUID, uint32 dwSID, uint32 dwRoomUserKey,
                                        uint32 dwTeam, uint32 dwExp, float fKDR);
extern "C" int ca_svtest_LobbyUserInfo(void *pShell, uint32 dwRoomUserKey, int *pFound, uint32 *pUID, uint32 *pSID,
                                       uint32 *pTeam, uint32 *pExp, float *pKDR);
extern "C" int ca_svtest_MissionState(void *pShell);
extern "C" int ca_svtest_MissionStateObjectPlay();
extern "C" int ca_svtest_AIFreeze(void *pShell);
extern "C" int ca_svtest_AIStats(void *pAIList, int *pUpdated, int *pAlive, void **pIDs, int nIDs);
extern "C" void *ca_svtest_RewardCalculateButeMgr(void *pShell);
extern "C" void *ca_svtest_ServerMissionMgr(void *pShell);
extern "C" int ca_svtest_GameType(void *pShell);
extern "C" int ca_svtest_IsSinglePlay(void *pShell);
extern "C" int ca_svtest_NumAIVolumes(void *ppVolumeMgr);

static ICommandLineArgs *command_line_args;
define_holder(ICommandLineArgs, command_line_args);

static ILTClient *g_pTestClient;
define_holder(ILTClient, g_pTestClient);

static ILTServer *g_pTestServer;
define_holder(ILTServer, g_pTestServer);

static IServerFileMgr *g_pTestServerFileMgr;
define_holder(IServerFileMgr, g_pTestServerFileMgr);

static int g_nFailures = 0;
static bool g_bServerOnly = false;     // --server-only: the server phase (no render mode, no client)

static void Check(const char *pName, bool bOk, const char *pFmt = "", ...)
{
	char detail[1024];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(detail, sizeof(detail), pFmt, ap);
	va_end(ap);
	printf("CHECK %-12s %s %s\n", pName, bOk ? "OK  " : "FAIL", detail);
	fflush(stdout);
	if (!bOk)
		++g_nFailures;
}

// A check that this phase does not make (the other phase does).
static void Skip(const char *pName, const char *pWhy)
{
	printf("CHECK %-12s SKIP %s\n", pName, pWhy);
	fflush(stdout);
}

// Resource trees, in the order of client.cpp StartClient (the list of ca_engine_headless).
static const char *g_GameRezFiles[] = {
	"GMS", "ATTACH_M", "ATTACH_T", "CHARS_M_BODY", "CHARS_M_FACE", "CHARS_M_HAND", "CHARS_M_HEAD",
	"CHARS_T_FACE", "CHARS_T_HAND", "CHARS_T_HEAD", "ClanMark0", "CLASSICONS", "CLIENTFX", "FONTS", "FX",
	"GUNS_M_HH", "GUNS_M_PV_OPTION", "GUNS_PT", "GUNS_SC", "GUNS_SND_AR", "GUNS_SND_ETC", "GUNS_SND_IMPACTS",
	"GUNS_SND_LAUNCHER", "GUNS_SND_MELEE", "GUNS_SND_MG", "GUNS_SND_OPTION", "GUNS_SND_Pistol", "GUNS_SND_SG",
	"GUNS_SND_SHELLS", "GUNS_SND_SMG", "GUNS_SND_SR", "GUNS_SND_Throwing", "GUNS_T_HH", "GUNS_T_PV_AR",
	"GUNS_T_PV_ETC", "GUNS_T_PV_HAND", "GUNS_T_PV_LAUNCHER", "GUNS_T_PV_MELEE", "GUNS_T_PV_MG",
	"GUNS_T_PV_OPTION", "GUNS_T_PV_Pistol", "GUNS_T_PV_SG", "GUNS_T_PV_SMG", "GUNS_T_PV_SR",
	"GUNS_T_PV_Throwing", "LOGO", "MODELS", "PREFABS", "PROPS", "PS", "SND", "TEXFX", "UI_SCR_Clan",
	"UI_SCR_Common", "UI_SCR_Create", "UI_SCR_Gameroom", "UI_SCR_Inventory", "UI_SCR_ItemImage",
	"UI_SCR_Loading", "UI_SCR_Lobby", "UI_SCR_Messenger", "UI_SCR_Modification", "UI_SCR_Popup",
	"UI_SCR_Result", "UI_SCR_ServerList", "UI_SCR_Shop", "UI_SND", "WORLDS", "UI_HUD_Weapon",
	"UI_HUD_ScoreBoard", "UI_HUD_RadarMap", "UI_HUD_Message", "UI_HUD_Map", "UI_HUD_KillCam",
	"UI_HUD_Indicator", "UI_HUD_Common", "UI_HUD_Character", "GUNSMITH_NPC", "UI_SCR_Gunsmith", "Sprites",
	"GMS", "GUNS_M_PV_OPTION", "TEXTURESCRIPTS", "TEXTUREEFFECTGROUPS", "WORLDS2", "WORLDS3",
	// CRC-checked files last
	"CHARS_SND", "ATTRIBUTES", "CHARS_T_BODY", "GUNS_M_PV_AR", "GUNS_M_PV_ETC", "GUNS_M_PV_LAUNCHER",
	"GUNS_M_PV_MELEE", "GUNS_M_PV_MG", "GUNS_M_PV_Pistol", "GUNS_M_PV_SG", "GUNS_M_PV_SMG", "GUNS_M_PV_SR",
	"GUNS_M_PV_Throwing", "RS", "SHADERS", "TEXTURES", "XML",
};

// ---- Object.dylib as dyld sees it -----------------------------------------------------------------
static std::string g_ObjectPath;          // realpath of <module dir>/Object.dylib
static int g_nObjectLoads = 0, g_nObjectUnloads = 0;

static bool IsObjectImage(const struct mach_header *mh)
{
	Dl_info info;
	if (!dladdr(mh, &info) || !info.dli_fname)
		return false;
	char real[PATH_MAX];
	const char *p = realpath(info.dli_fname, real) ? real : info.dli_fname;
	return g_ObjectPath == p;
}
static void OnAddImage(const struct mach_header *mh, intptr_t)
{
	if (IsObjectImage(mh))
		++g_nObjectLoads;
}
static void OnRemoveImage(const struct mach_header *mh, intptr_t)
{
	if (IsObjectImage(mh))
		++g_nObjectUnloads;
}

// A handle of the loaded module without keeping a reference (like GetModuleHandle).
static void *ObjectModule()
{
	void *h = dlopen(g_ObjectPath.c_str(), RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
	if (h)
		dlclose(h);
	return h;
}
static void *ObjectSymbol(const char *pName)
{
	void *h = ObjectModule();
	return h ? dlsym(h, pName) : NULL;
}
static void *GameServerShell()
{
	void **pp = (void **)ObjectSymbol("g_pGameServerShell");
	return pp ? *pp : NULL;
}

// ---- SERVERSHELL_SINGLEPLAY_USERINFO: the server side ----------------------------------------------
// A message in CBAConnectionMgr::CreateMyLobbyUserInfo's format with the test's values
// (ca_svtest_UserInfoCmd re-types the patched function's statements: CShell's own function needs
// CharInfo, i.e. an initialised CGameClientShell, so it is not what runs here) goes through
// ILTClient::HostServerAppMessage like CShell's; the server shell must accept it
// (CCBAGameServerShell::ServerAppMessageFn) and hold the values in its lobby user info map under the
// room user key.
static void CheckLobbyUserInfo(const char *pTag, int nCycle)
{
	const uint32 dwUID = 4700 + nCycle, dwSID = 815, dwKey = 7 + nCycle, dwTeam = 1, dwExp = 123456;
	const float fKDR = 1.25f;
	char szMsg[512 + 1];
	size_t nLen = ca_svtest_UserInfoCmd(szMsg, sizeof(szMsg), dwUID, dwSID, dwKey, dwTeam, dwExp, fKDR);
	LTRESULT r = g_pTestClient->HostServerAppMessage(szMsg);
	int bFound = 0;
	uint32 sUID = 0, sSID = 0, sTeam = 0, sExp = 0;
	float sKDR = 0.0f;
	int nEntries = ca_svtest_LobbyUserInfo(GameServerShell(), dwKey, &bFound, &sUID, &sSID, &sTeam, &sExp, &sKDR);
	std::string shown = szMsg;
	for (size_t i = 0; i < shown.size(); ++i)
		if (shown[i] == '\n')
			shown[i] = ' ';
	Check("lobbyuser", nLen < 512 && r == LT_OK && bFound && sUID == dwUID && sSID == dwSID && sTeam == dwTeam && sExp == dwExp &&
		sKDR == fKDR, "%sSERVERSHELL_SINGLEPLAY_USERINFO \"%s\" (test message, %zu bytes, NUL-terminated %s): ServerAppMessageFn returned %u; "
		"lobby user info [room user key %u] %s: UID %u SID %u team %u exp %u KDR %g (sent %u %u %u %u %g; %d entr%s)", pTag,
		shown.c_str(), nLen, nLen < 512 ? "yes" : "NO", (unsigned)r, (unsigned)dwKey, bFound ? "found" : "MISSING",
		(unsigned)sUID, (unsigned)sSID, (unsigned)sTeam, (unsigned)sExp, sKDR, (unsigned)dwUID, (unsigned)dwSID,
		(unsigned)dwTeam, (unsigned)dwExp, fKDR, nEntries, nEntries == 1 ? "y" : "ies");
}

// ---- console (everything the engine and the game modules print) -----------------------------------
struct CycleState
{
	int nMissingClasses;
	std::string missingClasses;
	bool bInitGameTypeSeen;
	void *pRewardAtInitGameType;        // the shell's m_pRewardCalculateButeMgr when InitGameType began
	bool bStartLevelOk;
	bool bCoopGameStart;
	int nEnterWorld;
	int nMessages;
	int nDisconnectEvents;
	bool bClientLoadedSent;
	LTRESULT rClientLoaded;
	uint32 tClientLoaded;               // ms into the main loop
};
static CycleState g_Cycle;

static void OnConsoleLine(const char *pMsg)
{
	if (!pMsg)
		return;
	if (const char *p = strstr(pMsg, "Server is missing class "))
	{
		++g_Cycle.nMissingClasses;
		if (g_Cycle.missingClasses.size() < 400)
		{
			std::string name(p + strlen("Server is missing class "));
			while (!name.empty() && (name.back() == '\n' || name.back() == '\r'))
				name.pop_back();
			g_Cycle.missingClasses += (g_Cycle.missingClasses.empty() ? "" : ", ") + name;
		}
	}
	else if (strstr(pMsg, "CCBAGameServerShell::InitGameType -- Start") && !g_Cycle.bInitGameTypeSeen)
	{
		g_Cycle.bInitGameTypeSeen = true;
		g_Cycle.pRewardAtInitGameType = ca_svtest_RewardCalculateButeMgr(GameServerShell());
	}
	else if (strstr(pMsg, "MID_START_LEVEL --- Success"))
		g_Cycle.bStartLevelOk = true;
	else if (strstr(pMsg, "COOP STATE : GAMESTART"))
		g_Cycle.bCoopGameStart = true;
}

// ---- the host client shell ----------------------------------------------------------------------
// Stands in for CShell.dylib: the engine calls it like the game's client shell; it renders nothing
// and, apart from MID_CLIENT_LOADED (SendClientLoaded, from the main loop), sends nothing.
class CServerTestShell : public IClientShell
{
public:
	declare_interface(CServerTestShell);
	CServerTestShell() { m_pkWSInstance = NULL; }

	void PreUpdate(const ClientFixedFrameUpdateInfo *) {}
	void PostUpdate(const ClientFixedFrameUpdateInfo *) {}
	void Update(const ClientFixedFrameUpdateInfo *) {}
	LTRESULT OnObjectRotate(HLOCALOBJ, bool, const LTRotation *) { return LT_OK; }
	// CGameClientShell::OnEngineInitialized: the mode the engine made from the console variables,
	// 32 bpp, hardware TnL first. The server phase starts no renderer.
	LTRESULT OnEngineInitialized(RMode *pMode, LTGUID *)
	{
		if (g_bServerOnly)
			return LT_OK;
		RMode rMode;
		memset(&rMode, 0, sizeof(rMode));
		rMode.m_Width = pMode->m_Width;
		rMode.m_Height = pMode->m_Height;
		rMode.m_BitDepth = 32;
		rMode.m_bHWTnL = true;
		rMode.m_pNext = NULL;
		m_RenderResult = g_pTestClient->SetRenderMode(&rMode);
		if (m_RenderResult != LT_OK)
		{
			rMode.m_bHWTnL = false;
			m_RenderResult = g_pTestClient->SetRenderMode(&rMode);
		}
		return m_RenderResult == LT_OK ? LT_OK : LT_ERROR;
	}
	LTRESULT m_RenderResult = LT_ERROR;
	void OnEngineTerm() {}
	void OnEvent(uint32 dwEventID, uint32 dwParam)
	{
		if (dwEventID == LTEVENT_DISCONNECT)
		{
			++g_Cycle.nDisconnectEvents;
			printf("ca_server_test: LTEVENT_DISCONNECT (%u)\n", (unsigned)dwParam);
		}
	}
	LTRESULT OnTouchNotify(HOBJECT, const CollisionInfo *, float) { return LT_OK; }
	void OnPlaySound(PlaySoundInfo *) {}
	void OnLockRenderer() {}
	void OnUnLockRenderer() {}
	void OnConsolePrint(CConsolePrintData *pData) { OnConsoleLine(pData ? pData->m_pMessage : NULL); }
	void OnKeyUp(int) {}
	void OnKeyDown(int, int) {}
	void OnCommandOff(int) {}
	void OnCommandOn(int) {}
	void OnModelKey(HLOCALOBJ, ArgList *) {}
	void OnEnterWorld() { ++g_Cycle.nEnterWorld; }
	void OnExitWorld() {}
	void OnMessage(ILTMessage_Read *) { ++g_Cycle.nMessages; }
	void PreLoadWorld(const char *) {}
	LTRESULT OnObjectMove(HLOCALOBJ, bool, const LTVector *) { return LT_OK; }
	void SpecialEffectNotify(HLOCALOBJ, ILTMessage_Read *) {}
	void OnObjectRemove(HLOCALOBJ) {}
	void SetServerVar(const char *, const char *, const char *, const char *, const char *, const char *, const char *,
	                  const char *, const char *) {}
	void SetXignCodeInstance(IXignCodeInstance *) {}
	IXignCodeInstance *GetXignCodeInstance() { return NULL; }
};
define_interface(CServerTestShell, IClientShell);

// CGameClientShell::SendClientLoadedMessage: CInterfaceMgr sends it once the player is in the world
// and the loading screen is gone. The server keeps the game paused (CGameServerShell::
// StartSwitchingWorlds, FLAG_PAUSED on every object: no MID_UPDATE for the AIs) until a player's
// client is loaded (UpdateSwitchingWorlds -> FinishSwitchingWorlds).
static LTRESULT SendClientLoaded()
{
	ILTMessage_Write *pMsg = NULL;
	if (g_pTestClient->Common()->CreateMessage(pMsg) != LT_OK || !pMsg)
		return LT_ERROR;
	pMsg->IncRef();
	pMsg->Writeuint8((uint8)ca_svtest_MsgClientLoaded());
	CLTMsgRef_Read cRead(pMsg->Read());
	LTRESULT r = g_pTestClient->SendToServer(cRead, MESSAGE_GUARANTEED);
	pMsg->DecRef();
	return r;
}

// ---- crash reporting -------------------------------------------------------------------------------
static void CrashHandler(int sig)
{
	char buf[256];
	int n = snprintf(buf, sizeof(buf), "ca_server_test: stopped by signal %d (%s)\n", sig, strsignal(sig));
	write(1, buf, n);
	void *frames[64];
	int nFrames = backtrace(frames, 64);
	backtrace_symbols_fd(frames, nFrames, 1);
	n = snprintf(buf, sizeof(buf), "CHECK %-12s FAIL signal %d\nca_server_test: FAILED (crash)\n", "crash", sig);
	write(1, buf, n);
	_exit(100 + sig);
}

static void Watchdog(int)
{
	const char msg[] = "ca_server_test: watchdog - no progress within the time limit\n";
	write(1, msg, sizeof(msg) - 1);
	CrashHandler(SIGALRM);
}

// ---- object counts ---------------------------------------------------------------------------------
static int CountObjects(const char *pClassName, bool *pClassExists = NULL)
{
	HCLASS hClass = g_pTestServer ? g_pTestServer->GetClass(pClassName) : NULL;
	if (pClassExists)
		*pClassExists = hClass != NULL;
	if (!hClass || !g_pServerMgr)
		return 0;
	std::set<HOBJECT> objects;
	g_pTestServer->GetClassObjects(&hClass, 1, objects);
	return (int)objects.size();
}

struct Options
{
	int nSeconds, nSeconds2, nCycles, nMap, nMode, nPlayers, nGoal;
};

// The server phase's start (PLAN_1TO1.md 2.10 item 2): CClientShell::CreateServerMgr and the server
// half of CClientShell::StartupLocal (everything but the self-connect: bSelfConnect is the engine's
// "you just want to serve a game" switch), then CClientMgr::StartShell's single-play world command.
static LTRESULT StartServerOnly(StartGameRequest *pRequest)
{
	char err[256];
	// CClientShell::CreateServerMgr
	g_pServerMgr = new CServerMgr(NULL);
	if (!g_pServerMgr || !g_pServerMgr->Init())
	{
		delete g_pServerMgr;
		g_pServerMgr = NULL;
		printf("ca_server_test: CServerMgr::Init failed\n");
		return LT_CANTCREATESERVER;
	}
	g_pServerMgr->m_NetMgr.SetAppGuid(g_pClientMgr->m_NetMgr.GetAppGuid());

	// CClientShell::StartupLocal
	if (pRequest->m_pGameInfo && pRequest->m_GameInfoLen > 0)
		g_pServerMgr->SetGameInfo(pRequest->m_pGameInfo, pRequest->m_GameInfoLen);
	g_pTestServer->SetGameConVar("IsSinglePlay", "TRUE");     // the client's IsSinglePlay is 1 (+IsSinglePlay 1)
	if (!g_pServerMgr->AddResources(g_pClientMgr->m_ResTrees, g_pClientMgr->m_nResTrees))
	{
		g_pServerMgr->GetErrorString(err, sizeof(err));
		printf("ca_server_test: CServerMgr::AddResources failed: %s\n", err);
		return LT_SERVERERROR;
	}
	if (!g_pServerMgr->Listen("local", "LithTech Session"))
	{
		g_pServerMgr->GetErrorString(err, sizeof(err));
		printf("ca_server_test: CServerMgr::Listen(\"local\") failed: %s\n", err);
		return LT_SERVERERROR;
	}

	// CClientMgr::StartShell (_SinglePlay): the world command instead of DoStartWorld
	LTRESULT r = g_pServerMgr->SendServerAppMessage(pRequest->m_CreateWorldCmd);
	if (r != LT_OK)
	{
		g_pServerMgr->GetErrorString(err, sizeof(err));
		printf("ca_server_test: SendServerAppMessage(SERVERSHELL_SINGLEPLAY_SETWORLD) returned %u: %s\n", (unsigned)r, err);
	}
	return r;
}

// The end of a server-phase match: ~CClientShell deletes the server.
static void EndServerOnly()
{
	delete g_pServerMgr;
	g_pServerMgr = NULL;
}

// One single-play match: StartGame ... Disconnect (server phase: the server start ... delete CServerMgr).
static void RunCycle(int nCycle, const Options &opt)
{
	char tag[32];
	snprintf(tag, sizeof(tag), "[%d] ", nCycle);
	g_Cycle = CycleState();
	int nLoadsBefore = g_nObjectLoads;

	// ---- CBAConnectionMgr::CreateWorldCmd / SetupServerSinglePlayer / StartServerAsSinglePlayer
	static unsigned char netGame[512], clientData[1024];
	size_t nNetGame = ca_svtest_NetGame(netGame, sizeof(netGame), ca_svtest_GameTypeCooperativeMission());
	size_t nClientData = ca_svtest_ClientData(clientData, sizeof(clientData), "native", "{native-server-test}");
	StartGameRequest req;
	req.m_Type = STARTGAME_NORMAL;
	req.m_pGameInfo = netGame;
	req.m_GameInfoLen = (uint32)nNetGame;
	req.m_pClientData = clientData;
	req.m_ClientDataLen = (uint32)nClientData;
	req.m_nPlayerOID = 1;
	const wchar_t wszName[] = L"native";
	memcpy(req.m_wszPlayerName, wszName, sizeof(wszName));
	ca_svtest_CreateWorldCmd(req.m_CreateWorldCmd, sizeof(req.m_CreateWorldCmd), 1, opt.nPlayers, opt.nGoal, opt.nMap,
		opt.nMode);

	alarm(300);
	uint32 t0 = timeGetTime();
	LTRESULT r = g_bServerOnly ? StartServerOnly(&req) : g_pTestClient->StartGame(&req);
	uint32 tStart = timeGetTime() - t0;
	const char *pWorld = (g_pServerMgr && g_pServerMgr->m_pWorldFile && g_pTestServerFileMgr)
		? g_pTestServerFileMgr->GetUsedFilename(g_pServerMgr->m_pWorldFile) : NULL;
	Check("startgame", r == LT_OK && g_pServerMgr && g_pServerMgr->m_State == SERV_RUNNINGWORLD,
		"%s%s (single play, map %d mode %d) returned %u in %u ms; server %s", tag, g_bServerOnly
		? "CServerMgr Init/SetGameInfo/IsSinglePlay/AddResources/Listen(local)/SendServerAppMessage" : "ILTClient::StartGame",
		opt.nMap, opt.nMode, (unsigned)r, (unsigned)tStart, !g_pServerMgr ? "not created" : g_pServerMgr->m_State ==
		SERV_RUNNINGWORLD ? "running a world" : "not running a world");
	if (r != LT_OK || !g_pServerMgr)
	{
		char err[256] = "";
		if (g_bServerOnly)
		{
			if (g_pServerMgr)
				g_pServerMgr->GetErrorString(err, sizeof(err));
			EndServerOnly();
		}
		else if (g_pClientMgr)
			LTStrCpy(err, g_pClientMgr->m_ErrorString, sizeof(err));
		printf("ca_server_test: %sstart error string: %s\n", tag, err);
		alarm(0);
		return;
	}

	// ---- SERVERSHELL_SINGLEPLAY_USERINFO (CBAConnectionMgr::CreateMyLobbyUserInfo's message)
	CheckLobbyUserInfo(tag, nCycle);

	// ---- the module (B19 classes, B28 freshness)
	ClassBindModule *pModule = g_pServerMgr->GetClassModule();
	static const char *s_Required[] = { "WorldProperties", "Door", "SlidingDoor", "RotatingDoor", "StartupCommand",
		"AINodeGuard", "LightGroup", "ScaleSprite", "AIVolume", "AINode", "GameStartPoint", "CAIHuman" };
	std::string missing;
	for (size_t i = 0; i < sizeof(s_Required) / sizeof(s_Required[0]); ++i)
		if (!cb_FindClass(pModule, s_Required[i]))
			missing += std::string(" ") + s_Required[i];
	Check("classes", missing.empty() && pModule->m_nClassDefs >= 219, "%sObject.dylib: %d classes; required%s", tag,
		pModule->m_nClassDefs, missing.empty() ? " all present" : (" MISSING:" + missing).c_str());
	if (nCycle > 1)
	{
		Check("fresh", g_nObjectLoads == nLoadsBefore + 1 && g_Cycle.bInitGameTypeSeen && g_Cycle.pRewardAtInitGameType == NULL,
			"%sObject.dylib mapped again (loads %d, unloads %d); shell reward calculator when InitGameType began: %p (%s)",
			tag, g_nObjectLoads, g_nObjectUnloads, g_Cycle.pRewardAtInitGameType,
			!g_Cycle.bInitGameTypeSeen ? "InitGameType not seen" : g_Cycle.pRewardAtInitGameType ? "STALE" : "fresh");
	}

	// ---- the world
	pWorld = (g_pServerMgr->m_pWorldFile && g_pTestServerFileMgr) ? g_pTestServerFileMgr->GetUsedFilename(g_pServerMgr->m_pWorldFile) : NULL;
	std::string worldUpper = pWorld ? pWorld : "";
	for (size_t i = 0; i < worldUpper.size(); ++i)
		worldUpper[i] = (char)toupper((unsigned char)worldUpper[i]);
	Check("world", worldUpper.find("CABINFEVER") != std::string::npos && g_Cycle.bStartLevelOk && g_Cycle.nMissingClasses == 0,
		"%s%s (MID_START_LEVEL %s), %d \"Server is missing class\"%s%s", tag, pWorld ? pWorld : "(no world)",
		g_Cycle.bStartLevelOk ? "ok" : "not ok", g_Cycle.nMissingClasses, g_Cycle.missingClasses.empty() ? "" : ": ",
		g_Cycle.missingClasses.c_str());
	int nVolumes = ca_svtest_NumAIVolumes(ObjectSymbol("g_pAIVolumeMgr"));
	int nNodes = CountObjects("AINode"), nStarts = CountObjects("GameStartPoint");
	Check("objects", nVolumes > 0 && nNodes > 0 && nStarts > 0,
		"%sAIVolume %d, AINode %d, GameStartPoint %d, WorldProperties %d, Door %d, StartupCommand %d, AINodeGuard %d", tag,
		nVolumes, nNodes, nStarts, CountObjects("WorldProperties"), CountObjects("Door"), CountObjects("StartupCommand"),
		CountObjects("AINodeGuard"));

	// ---- the main loop
	// AI baseline: the AIs the world load placed (CAIObject::m_lstAIs before the first update). The
	// ai check wants AI activity during the simulation, not just these objects: AIs made during the
	// match (spawns) or AIs that completed an update (CAIObject::PostUpdate).
	void *pAIList = ObjectSymbol("_ZN9CAIObject8m_lstAIsE");
	void *aBaseAI[256];
	int nBaseUpdated = 0, nBaseAlive = 0;
	int nBaseAI = ca_svtest_AIStats(pAIList, &nBaseUpdated, &nBaseAlive, aBaseAI, 256);
	int nBaseAIHuman = CountObjects("CAIHuman");
	std::set<void *> baseAI(aBaseAI, aBaseAI + (nBaseAI > 256 ? 256 : nBaseAI > 0 ? nBaseAI : 0));
	printf("ca_server_test: %sAI baseline (world load): %d AI objects (%d CAIHuman), %d past their first update, mission state %d, "
		"AI freeze %d\n", tag, nBaseAI, nBaseAIHuman, nBaseUpdated, ca_svtest_MissionState(GameServerShell()),
		ca_svtest_AIFreeze(GameServerShell()));
	int nSeconds = nCycle == 1 ? opt.nSeconds : opt.nSeconds2;
	int nMaxAIHuman = 0, nMaxAIObject = 0, nPlayers = 0, nFrames = 0;
	int nMaxUpdated = 0, nMaxSpawned = 0, nMaxMissionState = -1;
	uint32 tFirstActive = 0;
	LTRESULT rUpdate = LT_OK;
	uint32 tLoop = timeGetTime(), tNextReport = tLoop, tNextServer = tLoop;
	while (timeGetTime() - tLoop < (uint32)nSeconds * 1000u)
	{
		alarm(60);
		void *pPool = ltmac_PoolPush();     // like the client's main loop (Metal objects of the frame)
		if (g_bServerOnly)
		{
			// CClientShell::Update (_SinglePlay): the local server every 33 ms
			if (timeGetTime() >= tNextServer)
			{
				tNextServer = timeGetTime() + 33;
				if (!g_pServerMgr->Update(0, time_GetMSTime()))
					rUpdate = LT_SERVERERROR;
				++nFrames;
			}
		}
		else
		{
			rUpdate = g_pClientMgr->Update();
			++nFrames;
		}
		ltmac_PoolPop(pPool);
		if (rUpdate != LT_OK || !g_pServerMgr)
			break;
		uint32 now = timeGetTime();
		if (!g_bServerOnly && g_Cycle.nEnterWorld > 0 && !g_Cycle.bClientLoadedSent)
		{
			g_Cycle.bClientLoadedSent = true;
			g_Cycle.rClientLoaded = SendClientLoaded();
			g_Cycle.tClientLoaded = now - tLoop;
			printf("ca_server_test: %sMID_CLIENT_LOADED sent at t=%.1f s (%u)\n", tag, g_Cycle.tClientLoaded / 1000.0f,
				(unsigned)g_Cycle.rClientLoaded);
		}
		if (now >= tNextReport)
		{
			int nAIHuman = CountObjects("CAIHuman"), nAIObject = CountObjects("CAIObject");
			nPlayers = CountObjects("CCBAPlayerObj");
			void *aAI[256];
			int nUpdated = 0, nAlive = 0, nSpawned = 0;
			int nAI = ca_svtest_AIStats(pAIList, &nUpdated, &nAlive, aAI, 256);
			for (int i = 0; i < nAI && i < 256; ++i)
				if (!baseAI.count(aAI[i]))
					++nSpawned;
			int nState = ca_svtest_MissionState(GameServerShell());
			if ((nUpdated > nBaseUpdated || nSpawned > 0) && !tFirstActive)
				tFirstActive = now - tLoop;
			nMaxAIHuman = nAIHuman > nMaxAIHuman ? nAIHuman : nMaxAIHuman;
			nMaxAIObject = nAIObject > nMaxAIObject ? nAIObject : nMaxAIObject;
			nMaxUpdated = nUpdated > nMaxUpdated ? nUpdated : nMaxUpdated;
			nMaxSpawned = nSpawned > nMaxSpawned ? nSpawned : nMaxSpawned;
			nMaxMissionState = nState > nMaxMissionState ? nState : nMaxMissionState;
			printf("ca_server_test: %st=%5.1f s frames %d players %d CAIHuman %d CAIObject %d (AI list %d: updated %d, alive %d, "
				"made in the match %d) mission state %d AI freeze %d client in world %d messages %d\n", tag,
				(now - tLoop) / 1000.0f, nFrames, nPlayers, nAIHuman, nAIObject, nAI, nUpdated, nAlive, nSpawned, nState,
				ca_svtest_AIFreeze(GameServerShell()), g_Cycle.nEnterWorld, g_Cycle.nMessages);
			fflush(stdout);
			tNextReport = now + 1000;
		}
		Sleep(2);    // the local server runs every 33 ms (CClientShell::Update, _SinglePlay)
	}
	alarm(0);
	if (rUpdate != LT_OK || !g_pServerMgr)
	{
		char err[256] = "";
		if (g_bServerOnly && g_pServerMgr)
			g_pServerMgr->GetErrorString(err, sizeof(err));
		else if (!g_bServerOnly)
			LTStrCpy(err, g_pClientMgr->m_ErrorString, sizeof(err));
		printf("ca_server_test: %s%s returned %u after %d frames (server %s): %s\n", tag, g_bServerOnly ? "CServerMgr::Update"
			: "CClientMgr::Update", (unsigned)rUpdate, nFrames, g_pServerMgr ? "alive" : "gone", err);
	}

	void *pShell = GameServerShell();
	void *pMission = ca_svtest_ServerMissionMgr(pShell);
	void *pCoopVtbl = ObjectSymbol("_ZTV22CCooperativeMissionMgr");
	bool bCoop = pMission && pCoopVtbl && *(void **)pMission == (char *)pCoopVtbl + 2 * sizeof(void *);
	int nType = ca_svtest_GameType(pShell), nSingle = ca_svtest_IsSinglePlay(pShell);
	// The coop mission starts (GAMESTART) when a player's client enters the world
	// (CCooperativeMissionMgr::OnClientEnterWorld): the client phase's part of the check.
	Check("mission", bCoop && nType == ca_svtest_GameTypeCooperativeMission() && nSingle == 1 &&
		(g_bServerOnly || g_Cycle.bCoopGameStart),
		"%smission manager %s, game type %d (cooperative %d), single play %d, COOP STATE GAMESTART %s; reward calculator %p",
		tag, !pMission ? "none" : bCoop ? "CCooperativeMissionMgr" : "of another class", nType,
		ca_svtest_GameTypeCooperativeMission(), nSingle, g_Cycle.bCoopGameStart ? "seen" : g_bServerOnly
		? "not seen (no player: the client phase checks it)" : "not seen", ca_svtest_RewardCalculateButeMgr(pShell));
	if (g_bServerOnly)
	{
		Skip("player", "server-only: no client (the client phase checks the player)");
		// The plan's ">= 1 CAIHuman in 30 s of simulation": the AIs the world load placed. Without a
		// loaded client the server keeps them paused (StartSwitchingWorlds), as on Windows.
		Check("ai", nMaxAIHuman >= 1 && nBaseAI > 0,
			"%sCAIHuman max %d (world load: %d), CAIObject max %d, AI list %d over %d s and %d server updates; %d AI past "
			"their first update (no client is loaded: the server keeps every object paused - AI activity is the client "
			"phase's check), highest mission state %d", tag, nMaxAIHuman, nBaseAIHuman, nMaxAIObject, nBaseAI, nSeconds,
			nFrames, nMaxUpdated, nMaxMissionState);
	}
	else
	{
		Check("player", g_Cycle.nEnterWorld > 0 && nPlayers > 0 && g_Cycle.bClientLoadedSent && g_Cycle.rClientLoaded == LT_OK,
			"%sclient entered the world %d time(s), CCBAPlayerObj %d, MID_CLIENT_LOADED %s; %d frames", tag, g_Cycle.nEnterWorld,
			nPlayers, !g_Cycle.bClientLoadedSent ? "not sent" : g_Cycle.rClientLoaded == LT_OK ? "sent" : "NOT sent (error)",
			nFrames);
		// Cabin Fever's first wave comes about 16 s after the client is loaded: a match of 30 s (the
		// plan's "30 s of simulation") must have made CAIHuman objects of its own; a shorter one
		// (cycle 2) must at least have run the AIs.
		bool bNeedSpawn = nSeconds >= 30;
		Check("ai", nMaxUpdated > nBaseUpdated && (!bNeedSpawn || (nMaxSpawned > 0 && nMaxAIHuman > nBaseAIHuman)),
			"%sCAIHuman max %d (world load: %d), CAIObject max %d; in %d s of simulation up to %d AI past their first update "
			"(world load: %d), %d AI made in the match%s, first activity after %.1f s; highest mission state %d (ObjectPlay %d)",
			tag, nMaxAIHuman, nBaseAIHuman, nMaxAIObject, nSeconds, nMaxUpdated, nBaseUpdated, nMaxSpawned,
			bNeedSpawn ? " (required)" : "", tFirstActive / 1000.0f, nMaxMissionState, ca_svtest_MissionStateObjectPlay());
	}

	// ---- end of the match: the server is deleted (by the client shell in the client phase), it
	// unloads Object.dylib
	int nUnloadsBefore = g_nObjectUnloads;
	if (g_bServerOnly)
		EndServerOnly();
	else
		g_pTestClient->Disconnect();
	bool bGone = ObjectModule() == NULL;
	Check("unload", g_pServerMgr == NULL && bGone && g_nObjectUnloads == nUnloadsBefore + 1,
		"%s%s: server %s, Object.dylib %s (dyld remove-image events %d)", tag, g_bServerOnly ? "delete CServerMgr" : "Disconnect",
		g_pServerMgr ? "still there" : "deleted", bGone ? "unloaded" : "STILL LOADED", g_nObjectUnloads - nUnloadsBefore);
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);

	std::string gameRoot;
	if (const char *pEnv = getenv("CA_GAME_ROOT"))
		gameRoot = pEnv;
	Options opt = { 30, 15, 2, 18, 18, 4, 0 };
	bool bQuiet = false;
	std::vector<char *> engineArgs;
	engineArgs.push_back(argv[0]);
	for (int i = 1; i < argc; ++i)
	{
		std::string a = argv[i];
		if (a == "--server-only") g_bServerOnly = true;
		else if (a == "--game" && i + 1 < argc) gameRoot = argv[++i];
		else if (a == "--seconds" && i + 1 < argc) opt.nSeconds = atoi(argv[++i]);
		else if (a == "--seconds2" && i + 1 < argc) opt.nSeconds2 = atoi(argv[++i]);
		else if (a == "--cycles" && i + 1 < argc) opt.nCycles = atoi(argv[++i]);
		else if (a == "--map" && i + 1 < argc) opt.nMap = atoi(argv[++i]);
		else if (a == "--mode" && i + 1 < argc) opt.nMode = atoi(argv[++i]);
		else if (a == "--players" && i + 1 < argc) opt.nPlayers = atoi(argv[++i]);
		else if (a == "--goal" && i + 1 < argc) opt.nGoal = atoi(argv[++i]);
		else if (a == "--quiet") bQuiet = true;
		else engineArgs.push_back(argv[i]);
	}
	if (gameRoot.empty())
	{
		fprintf(stderr, "ca_server_test: no game data (--game DIR or CA_GAME_ROOT)\n");
		return 100;
	}

	// native game modules: $CA_MODULE_DIR, else <dir of this program>/../game (native/build/game)
	std::string moduleDir;
	if (const char *pEnv = getenv("CA_MODULE_DIR"))
		moduleDir = pEnv;
	else
	{
		char exe[PATH_MAX];
		uint32_t size = sizeof(exe);
		char real[PATH_MAX];
		if (_NSGetExecutablePath(exe, &size) == 0 && realpath(exe, real))
		{
			std::string e = real;
			std::string dir = e.substr(0, e.rfind('/'));
			moduleDir = dir.substr(0, dir.rfind('/')) + "/game";
		}
	}
	char realModule[PATH_MAX];
	std::string objectPath = moduleDir + "/Object.dylib";
	if (!realpath(objectPath.c_str(), realModule))
	{
		fprintf(stderr, "ca_server_test: %s not found (make game)\n", objectPath.c_str());
		return 100;
	}
	g_ObjectPath = realModule;
	setenv("CA_MODULE_DIR", moduleDir.c_str(), 1);    // read by dsys_interface.cpp (FindServerModule)

	if (chdir(gameRoot.c_str()) != 0)
	{
		fprintf(stderr, "ca_server_test: can't enter game root %s\n", gameRoot.c_str());
		return 100;
	}
	if (access(".ca-test-data", F_OK) != 0)
	{
		const char *pAllow = getenv("CA_ALLOW_REAL_DATA");
		if (!(pAllow && !strcmp(pAllow, "1")))
		{
			fprintf(stderr, "ca_server_test: %s is not a test data clone (no .ca-test-data) and the server writes into "
				"it - use `make ENGINE_RENDERER=d3d server-test` (fresh clone) or set CA_ALLOW_REAL_DATA=1\n",
				gameRoot.c_str());
			return 100;
		}
	}
	printf("ca_server_test: %s phase; game root %s, Object.dylib %s\n", g_bServerOnly ? "server (--server-only)" : "client",
		gameRoot.c_str(), g_ObjectPath.c_str());
	dsi_SetConsoleEcho(!bQuiet);
	ltmac_HostSetAlertsInteractive(0);   // MessageBox -> stderr only

	signal(SIGSEGV, CrashHandler);
	signal(SIGBUS, CrashHandler);
	signal(SIGILL, CrashHandler);
	signal(SIGFPE, CrashHandler);
	signal(SIGABRT, CrashHandler);
	signal(SIGALRM, Watchdog);
	alarm(300);

	_dyld_register_func_for_add_image(OnAddImage);
	_dyld_register_func_for_remove_image(OnRemoveImage);

	// ---- WinMain: command line, locale ---------------------------------------------------------
	// +alwaysfocused 1: the test has no active window; without it the local server would be updated
	// with UPDATEFLAG_NONACTIVE (CClientShell::Update). +IsSinglePlay 1: what CharInfo::SetSinglePlay
	// writes for a single-play room (CClientShell::StartupLocal turns it into the server's game convar).
	// +windowed 1: the offscreen window (no display mode change).
	static char s_AlwaysFocused[] = "+alwaysfocused", s_One[] = "1", s_SinglePlay[] = "+IsSinglePlay",
		s_Windowed[] = "+windowed";
	engineArgs.push_back(s_AlwaysFocused);
	engineArgs.push_back(s_One);
	engineArgs.push_back(s_SinglePlay);
	engineArgs.push_back(s_One);
	engineArgs.push_back(s_Windowed);
	engineArgs.push_back(s_One);
	command_line_args->Init((int32)engineArgs.size(), &engineArgs[0]);
	CA_LanguageLocale::Init();

	// ---- RunClientApp: the main window (offscreen: d3d9metal renders into its own front buffer) -------
	g_IsHeadlessClient = false;         // real renderer objects for the client's models
	g_ClientGlob = ClientGlob();
	g_ClientGlob.m_bConsoleEnabled = true;
	g_ClientGlob.m_bInputEnabled = LTFALSE;   // no input devices (nobody types)
	g_ClientGlob.m_WndClassName = (char *)"Combat_Arms";
	g_ClientGlob.m_WndCaption = "Combat_Arms";
	g_ClientGlob.m_hMainWnd = (HWND)ltmac_CreateMainWindow("Combat_Arms", 1024, 768, 0);
	if (!g_ClientGlob.m_hMainWnd)
	{
		Check("window", false, "ltmac_CreateMainWindow (offscreen) failed");
		return 1;
	}

	Check("dsi_Init", dsi_Init() == 0);
	ModelManager::Init();
	cm_Init();
	if (!g_pClientMgr)
	{
		Check("clientmgr", false, "cm_Init failed");
		return 1;
	}

	std::vector<std::string> trees;
	trees.push_back("Game");
	for (size_t i = 0; i < sizeof(g_GameRezFiles) / sizeof(g_GameRezFiles[0]); ++i)
		trees.push_back(std::string("Game\\") + g_GameRezFiles[i] + ".rez");
	trees.push_back("engine.rez");
	const char *resTrees[MAX_RESTREES];
	uint32 nResTrees = 0;
	for (size_t i = 0; i < trees.size() && nResTrees < MAX_RESTREES; ++i)
		resTrees[nResTrees++] = trees[i].c_str();
	const char *configFiles[] = { "autoexec.cfg" };

	g_bMacHostClientShell = true;       // CServerTestShell instead of CShell.dylib
	uint32 t0 = timeGetTime();
	LTRESULT r = g_pClientMgr->Init(resTrees, nResTrees, 1, configFiles);
	Check("clientmgr", r == LT_OK, "CClientMgr::Init with the host client shell returned %u in %u ms (%u resource trees)",
		(unsigned)r, (unsigned)(timeGetTime() - t0), (unsigned)nResTrees);
	RenderStruct *pRS = r_GetRenderStruct();
	if (g_bServerOnly)
		Skip("render", "server-only: no render mode (the client phase starts render_a)");
	else
		Check("render", r == LT_OK && pRS && pRS->m_bInitted && pRS->GetD3DDevice(), "SetRenderMode: render_a %s, %ux%u, \"%s\"",
			pRS && pRS->m_bInitted && pRS->GetD3DDevice() ? "on a d3d9metal device" : "NOT initialized",
			(unsigned)g_RMode.m_Width, (unsigned)g_RMode.m_Height, g_RMode.m_Description);
	if (r != LT_OK)
	{
		printf("ca_server_test: FAILED (%d failures)\n", g_nFailures);
		return g_nFailures;
	}
	LTCommandVar *pSingle = cc_FindConsoleVar(&g_ClientConsoleState, "IsSinglePlay");
	printf("ca_server_test: client console IsSinglePlay = %s\n", pSingle && pSingle->pStringVal ? pSingle->pStringVal : "(undefined)");

	for (int nCycle = 1; nCycle <= opt.nCycles; ++nCycle)
	{
		printf("ca_server_test: ---- cycle %d: single-play match ----\n", nCycle);
		RunCycle(nCycle, opt);
		if (g_pServerMgr)
		{
			printf("ca_server_test: the server is still there after cycle %d - stopping\n", nCycle);
			break;
		}
	}

	// ---- shutdown (client.cpp after the main loop) -------------------------------------------------
	alarm(120);
	g_pClientMgr->Term();
	delete g_pClientMgr;
	g_pClientMgr = LTNULL;
	ModelManager::Shutdown();
	dsi_Term();
	alarm(0);
	Check("shutdown", true, "CClientMgr::Term, ModelManager::Shutdown, dsi_Term returned (Object.dylib loads %d, unloads %d)",
		g_nObjectLoads, g_nObjectUnloads);

	printf("ca_server_test: %s (%d failure%s)\n", g_nFailures ? "FAILED" : "all checks passed", g_nFailures,
		g_nFailures == 1 ? "" : "s");
	fflush(stdout);
	return g_nFailures;
}
