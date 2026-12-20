// ca_engine_headless - Phase 3 smoke test of the native LithTech engine core.
//
// Starts the engine the way WinMain/RunClientApp/StartClient (kernel/src/sys/win/client.cpp) do:
// command line, locale, dsi_Init, ModelManager, CClientMgr with the full resource tree list of
// client.cpp (Game + Game\*.rez + engine.rez) and autoexec.cfg. The client shell module is not
// loaded (no native CShell yet): CClientMgr::Init stops in dsi_InitClientShellDE with
// "would load CShell". The test then continues with what Init would have done next and
// exercises more of the engine:
//   1. the console configuration (cc_RunConfigFile). CA_CONFIG=final (Final_BR, default): the
//      engine's built-in szConfigLines - checks "actions" (>= 128 AddAction, Forward=0, Fire=8),
//      "devices" (the configuration enables ##keyboard and ##mouse; the headless InputMgr accepts
//      every device - the real DirectInput-on-Cocoa path is ca_config_test, `make
//      ENGINE_RENDERER=d3d input-test`), "console" (Final command block list) - and "display": the
//      profile the display mode comes from (Profiles/player.txt) needs the Final Blowfish key.
//      CA_CONFIG=release: autoexec.cfg ("autoexec").
//   2. the null renderer (r_InitRender with the mode from the console variables)
//   3. a DTX texture through the client file manager + dtx_Create
//   4. an LTB model through CClientMgr::LoadModel (engine model loader)
//   5. a UDP socket (udp_BindToPort) + a loopback datagram through the engine's packet classes
// Each step prints "CHECK <name>: OK|FAIL ..." and the exit code is the number of failures.
//
// Phase 4 (game modules, native/build/game or $CA_MODULE_DIR):
//   6. clientfx: ClientFx.dylib bound like CShell's ClientFXDB does (SetMasterDatabase through the
//      engine's bm_BindModule), fxGetNum/fxGetRef/... resolved, effect types listed
//   7. object:   Object.dylib through the engine's class-binding path (cb_LoadModule ->
//      ObjectDLLSetup), SERVEROBJ_VERSION and class count checked
//   8. cshell:   a child process runs CClientMgr::Init WITHOUT stopping before the client shell:
//      dsi_InitClientShellDE binds CShell.dylib (SetMasterDatabase, IClientShell holder) and the
//      engine continues into the shell (OnEngineInitialized ...) with the null renderer. The child
//      reports how far it gets (return code, or the signal + backtrace if it crashes); the check
//      passes when the shell module was bound. The parent then runs steps 1-5 as before.
//      The shell writes into the game directory, so step 8 only runs in a test data clone (marker
//      .ca-test-data, made by mk/test_data.sh for `make engine-test`) or with CA_ALLOW_REAL_DATA=1.
//
// usage: ca_engine_headless [--game DIR] [--dtx NAME] [--ltb NAME] [--quiet] [--no-modules] [--shell-only]
//                           [engine args...]
#include "bdefs.h"

#include "clientmgr.h"
#include "input.h"         // InputMgr (kernel/src/sys/win; engine/sys/mac/input_null.cpp headless)
#include "client_filemgr.h"
#include "consolecommands.h"
#include "console.h"
#include "render.h"
#include "dtxmgr.h"
#include "sysfile.h"
#include "model.h"
#include "model_manager.h"
#include "icommandlineargs.h"
#include "CA_LocaleLanguageCode.h"
#include "packet.h"
#include "sysudpdriver.h"
#include "sys/win/UDPDriverInternals.h"  // kernel/net/src/sys/win
#include "sys/mac/client_mac.h"
#include "classbind.h"
#include "bindmgr.h"
#include "ltserverobj.h"   // ClassDef, SERVEROBJ_VERSION
#include "iclientshell.h"
#include "ifaces_mac.h"      // engine/sys/mac: CHECK ifaces (WP-IFACE)

#include <string>
#include <vector>
#include <dlfcn.h>
#include <execinfo.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static ICommandLineArgs *command_line_args;
define_holder(ICommandLineArgs, command_line_args);

static IClientFileMgr *client_file_mgr;
define_holder(IClientFileMgr, client_file_mgr);

static int g_nFailures = 0;
static bool g_bQuietChecks = false;

static void Check(const char *pName, bool bOk, const char *pFmt = "", ...)
{
	if (g_bQuietChecks)
	{
		if (!bOk)
			++g_nFailures;
		return;
	}
	char detail[512];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(detail, sizeof(detail), pFmt, ap);
	va_end(ap);
	printf("CHECK %-12s %s %s\n", pName, bOk ? "OK  " : "FAIL", detail);
	fflush(stdout);
	if (!bOk)
		++g_nFailures;
}

// Resource trees, in the order of client.cpp StartClient (Release_BR: no -rez arguments, no
// LANGUAGE_PACK, no ENGINE2 HD trees).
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

static void PrintConsoleVar(const char *pName)
{
	LTCommandVar *pVar = cc_FindConsoleVar(&g_ClientConsoleState, pName);
	printf("  cvar %-16s = %s\n", pName, pVar ? (pVar->pStringVal ? pVar->pStringVal : "(null)") : "(undefined)");
}

// ---- step 1 (CA_CONFIG=final): what the console configuration does to the input manager ----------
// The InputMgr entry points the console commands call (AddAction, EnableDevice) are wrapped while
// the configuration runs; the calls are recorded and forwarded to the real implementation.
static InputMgr g_InputOrig;
static std::vector<std::pair<std::string, int> > g_RecActions;
static std::vector<std::pair<std::string, bool> > g_RecDevices;

static void RecAddAction(InputMgr *pMgr, const char *pName, int code)
{
	g_RecActions.push_back(std::make_pair(std::string(pName ? pName : ""), code));
	g_InputOrig.AddAction(pMgr, pName, code);
}

static bool RecEnableDevice(InputMgr *pMgr, const char *pName)
{
	bool bOk = g_InputOrig.EnableDevice(pMgr, pName);
	g_RecDevices.push_back(std::make_pair(std::string(pName ? pName : ""), bOk));
	return bOk;
}

static void InputRecorder(bool bInstall)
{
	InputMgr *pMgr = g_pClientMgr ? g_pClientMgr->m_InputMgr : NULL;
	if (!pMgr)
		return;
	if (bInstall)
	{
		g_InputOrig = *pMgr;
		pMgr->AddAction = RecAddAction;
		pMgr->EnableDevice = RecEnableDevice;
	}
	else
	{
		pMgr->AddAction = g_InputOrig.AddAction;
		pMgr->EnableDevice = g_InputOrig.EnableDevice;
	}
}

static int RecActionCode(const char *pName)
{
	for (size_t i = 0; i < g_RecActions.size(); ++i)
		if (_stricmp(g_RecActions[i].first.c_str(), pName) == 0)
			return g_RecActions[i].second;
	return -1;
}

static bool RecDeviceEnabled(const char *pName)
{
	bool bOk = false;
	for (size_t i = 0; i < g_RecDevices.size(); ++i)
		if (_stricmp(g_RecDevices[i].first.c_str(), pName) == 0)
			bOk = g_RecDevices[i].second;
	return bOk;
}

// engine/tools/ca_engine_headless_profile.cpp (compiled with ButeMgr's flags)
extern "C" int headless_ReadProfileDisplay(const char *pPath, const char *pKey, int *pWidth, int *pHeight);
// shared/src/concommand.cpp: Final console command block list (szFinalBlockCmd)
int IsBlockCommand(const char *pCmd);

static bool TestDtx(const char *pName)
{
	FileRef ref;
	ref.m_FileType = FILE_ANYFILE;
	ref.m_pFilename = pName;
	ILTStream *pStream = client_file_mgr->OpenFile(&ref);
	if (!pStream)
	{
		Check("dtx", false, "%s: not found in the resource trees", pName);
		return false;
	}
	uint32 len = 0;
	pStream->GetLen(&len);
	TextureData *pData = NULL;
	uint32 w = 0, h = 0;
	LTRESULT r = dtx_Create(pStream, &pData, w, h);
	pStream->Release();
	if (r != LT_OK || !pData)
	{
		Check("dtx", false, "%s: dtx_Create returned %u", pName, (unsigned)r);
		return false;
	}
	Check("dtx", w > 0 && h > 0 && pData->m_Header.m_nMipmaps > 0,
		"%s: %u bytes, %ux%u, %u mips, BPP ident %d, version %d", pName, (unsigned)len, (unsigned)w, (unsigned)h,
		(unsigned)pData->m_Header.m_nMipmaps, (int)pData->m_Header.GetBPPIdent(), (int)pData->m_Header.m_Version);
	dtx_Destroy(pData);
	return true;
}

static bool TestLtb(const char *pName)
{
	FileRef ref;
	ref.m_FileType = FILE_ANYFILE;
	ref.m_pFilename = pName;
	ModelDB *pModelDB = NULL;
	LTRESULT r = g_pClientMgr->LoadModel(ref, pModelDB);
	if (r != LT_OK || !pModelDB)
	{
		Check("ltb", false, "%s: LoadModel returned %u", pName, (unsigned)r);
		return false;
	}
	const ModelShared *pShared = pModelDB->GetModelShared();
	Check("ltb", pShared && pShared->NumPieces() > 0 && pShared->NumNodes() > 0,
		"%s: %u pieces, %u nodes, %u sockets, %u anims, %u child models, vis radius %.2f", pModelDB->GetFilename(),
		pShared ? (unsigned)pShared->NumPieces() : 0, pShared ? (unsigned)pShared->NumNodes() : 0,
		pShared ? (unsigned)pShared->NumSockets() : 0, (unsigned)pModelDB->NumAnims(),
		(unsigned)pModelDB->NumChildModels(), pModelDB->GetVisRadius());
	return true;
}

static bool TestUdp()
{
	sockaddr_in addr, bound;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(0);                       // any free port
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	SOCKET s = udp_BindToPort(&addr, &bound);
	if (s == INVALID_SOCKET)
	{
		Check("udp", false, "udp_BindToPort failed: %s", udp_GetLastError());
		return false;
	}
	unsigned port = ntohs(bound.sin_port);
	if (port == 0)
	{
		sockaddr_in name;
		socklen_t len = sizeof(name);
		if (getsockname((int)s, (sockaddr *)&name, &len) == 0)
		{
			bound = name;
			port = ntohs(name.sin_port);
		}
	}

	// Engine packet: bit-packed fields, sent to ourselves and read back.
	CPacket_Write cWrite;
	cWrite.Writeuint8(0x5A);
	cWrite.Writeuint32(0xC0FFEE42u);
	cWrite.WriteBits(5, 3);
	cWrite.Writefloat(1.5f);
	CPacket_Read cSend(cWrite);
	bool bSent = udp_SendToSocket(s, bound, cSend, (NetStatistics::DriverStatsTracker *)NULL, 0);

	CPacket_Read cRecv;
	sockaddr_in from;
	bool bCompressed = false, bGot = false;
	for (int i = 0; i < 200 && !bGot; ++i)
	{
		bGot = udp_RecvFromSocket(s, &cRecv, &bCompressed, &from);
		if (!bGot)
			Sleep(1);
	}
	bool bOk = bSent && bGot;
	uint32 a = 0, b = 0, c = 0;
	float f = 0.0f;
	if (bGot)
	{
		a = cRecv.Readuint8();
		b = cRecv.Readuint32();
		c = cRecv.ReadBits(3);
		f = cRecv.Readfloat();
		bOk = a == 0x5A && b == 0xC0FFEE42u && c == 5 && f == 1.5f;
	}
	closesocket(s);
	Check("udp", bOk, "bound 127.0.0.1:%u, loopback packet %s (%u bits: %02X %08X %u %.1f)", port,
		bGot ? "received" : "NOT received", (unsigned)cSend.Size(), a, b, c, f);
	return bOk;
}


// ---- Phase 4: game modules ----------------------------------------------------------------------
static std::string g_ModuleDir;

static std::string ModulePath(const char *pName) { return g_ModuleDir + "/" + pName; }

static bool FileExists(const std::string &path) { return access(path.c_str(), F_OK) == 0; }

// Mirror of GAME/Shared/BaseFx.h FX_REF (returned by value from fxGetRef).
struct FxRefMirror
{
	char   m_sName[128];
	uint32 m_dwType;
	void  *m_pfnCreate;
	void  *m_pfnDelete;
	void  *m_pfnGetProps;
};

static void TestClientFx()
{
	std::string path = ModulePath("ClientFx.dylib");
	CBindModuleType *hModule = NULL;
	int status = bm_BindModule(path.c_str(), false, hModule);
	if (status == BIND_CANTFINDMODULE || !hModule)
	{
		Check("clientfx", false, "%s: bm_BindModule failed (%s)", path.c_str(), dlerror());
		return;
	}
	static const char *s_Fns[] = { "SetMasterDatabase", "fxGetNum", "fxGetRef", "fxSetPlayer", "fxSetAppFocus",
		"fxDelete", "fxSetCreateFunction", "fxCreatePropList", "fxFreePropList" };
	int nResolved = 0;
	std::string missing;
	for (size_t i = 0; i < sizeof(s_Fns) / sizeof(s_Fns[0]); ++i)
	{
		if (bm_GetFunctionPointer(hModule, s_Fns[i]))
			++nResolved;
		else
			missing += std::string(" ") + s_Fns[i];
	}
	typedef int (*FxGetNumFn)();
	typedef FxRefMirror (*FxGetRefFn)(int);
	FxGetNumFn pfnNum = (FxGetNumFn)bm_GetFunctionPointer(hModule, "fxGetNum");
	FxGetRefFn pfnRef = (FxGetRefFn)bm_GetFunctionPointer(hModule, "fxGetRef");
	int nFx = pfnNum ? pfnNum() : -1;
	std::string names;
	for (int i = 0; pfnRef && i < nFx && i < 6; ++i)
		names += std::string(i ? ", " : "") + pfnRef(i).m_sName;
	Check("clientfx", nResolved == (int)(sizeof(s_Fns) / sizeof(s_Fns[0])) && nFx > 0,
		"%d/%d entry points%s, %d effect types (%s%s)", nResolved, (int)(sizeof(s_Fns) / sizeof(s_Fns[0])),
		missing.c_str(), nFx, names.c_str(), nFx > 6 ? ", ..." : "");
	bm_UnbindModule(hModule);
}

static void TestObject()
{
	std::string path = ModulePath("Object.dylib");
	ClassBindModule module;
	memset(&module, 0, sizeof(module));
	int version = -1;
	int status = cb_LoadModule(path.c_str(), false, module, &version);
	if (status != CB_NOERROR)
	{
		Check("object", false, "%s: cb_LoadModule status %d (version %d, expected %d) %s", path.c_str(), status, version,
			SERVEROBJ_VERSION, status == CB_CANTFINDMODULE ? dlerror() : "");
		return;
	}
	std::string names;
	for (int i = 0; i < module.m_nClassDefs && i < 6; ++i)
		names += std::string(i ? ", " : "") + module.m_pClassDefs[i]->m_ClassName;
	Check("object", module.m_nClassDefs > 0, "ObjectDLLSetup: version %d, %d classes (%s%s)", version,
		module.m_nClassDefs, names.c_str(), module.m_nClassDefs > 6 ? ", ..." : "");
	// native port (WP-CRT, B28): Object.dylib no longer has TLV descriptors, so dlclose really
	// unloads it and runs its static destructors, like FreeLibrary. ~CCBAGameServerShell then
	// calls ServerAppGameEnd -> g_pLTServer->SendToServerApp, which the engine only fills in for
	// a running server (the engine unloads the module in CClassMgr::Term, after the server ran).
	// This check never starts a server, so the module stays bound; main() ends with _exit.
}

// The child process of step 8 (see the header comment).
static IClientShell *g_pShellHost;
define_holder(IClientShell, g_pShellHost);
static int g_nShellFrames = 30;

static volatile sig_atomic_t g_bShellBound = 0;

static void CShellCrashHandler(int sig)
{
	char buf[256];
	bool bBound = g_pClientMgr && g_pClientMgr->m_hShellModule;
	int n = snprintf(buf, sizeof(buf), "CSHELL-RUN stopped by signal %d (%s) - client shell %s\n", sig, strsignal(sig),
		bBound ? "was bound" : "NOT bound");
	write(1, buf, n);
	void *frames[48];
	int nFrames = backtrace(frames, 48);
	backtrace_symbols_fd(frames, nFrames, 1);
	// innermost frame in a game module (diagnostics only: dladdr is not async-signal-safe)
	const char *where = "?";
	for (int i = 2; i < nFrames; ++i)
	{
		Dl_info info;
		if (dladdr(frames[i], &info) && info.dli_fname && strstr(info.dli_fname, "build/game/") && info.dli_sname)
		{
			where = info.dli_sname;
			break;
		}
	}
	n = snprintf(buf, sizeof(buf), "CSHELL-RUN stopped in %s\n", where);
	write(1, buf, n);
	n = snprintf(buf, sizeof(buf), "CHECK %-12s %s CShell.dylib %s; engine stopped in the shell init (signal %d in %.60s)\n",
		"cshell", bBound ? "OK  " : "FAIL", bBound ? "bound by dsi_InitClientShellDE" : "not bound", sig, where);
	write(1, buf, n);
	_exit(bBound ? 0 : 1);
}

static void CShellWatchdog(int)
{
	const char msg[] = "CSHELL-RUN watchdog: no return from CClientMgr::Init after the time limit\n";
	write(1, msg, sizeof(msg) - 1);
	CShellCrashHandler(SIGALRM);
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);

	// ---- arguments ---------------------------------------------------------------------------
	std::string gameRoot = "../MacPort/Client";
	if (const char *pEnv = getenv("CA_GAME_ROOT"))
		gameRoot = pEnv;
	std::string dtxName = "UI_SCR_LOADING\\LOGIN\\TITLE.DTX";
	std::string ltbName = "CHARS_M_HAND\\CM_HND_BRAVOTEAM_KI.LTB";
	bool bQuiet = false;
	bool bModules = true;
	bool bShellOnly = false;   // --shell-only: run step 8 in this process (for a debugger), nothing else
	std::vector<char *> engineArgs;
	engineArgs.push_back(argv[0]);
	for (int i = 1; i < argc; ++i)
	{
		std::string a = argv[i];
		if (a == "--game" && i + 1 < argc) gameRoot = argv[++i];
		else if (a == "--dtx" && i + 1 < argc) dtxName = argv[++i];
		else if (a == "--ltb" && i + 1 < argc) ltbName = argv[++i];
		else if (a == "--quiet") bQuiet = true;
		else if (a == "--no-modules") bModules = false;
		else if (a == "--shell-only") bShellOnly = true;
		else if (a == "--frames" && i + 1 < argc) g_nShellFrames = atoi(argv[++i]);
		else engineArgs.push_back(argv[i]);
	}
	// native game modules: $CA_MODULE_DIR, else <dir of this program>/../game (native/build/game)
	if (const char *pEnv = getenv("CA_MODULE_DIR"))
		g_ModuleDir = pEnv;
	else
	{
		char exe[PATH_MAX];
		if (realpath(argv[0], exe))
		{
			std::string e = exe;
			std::string dir = e.substr(0, e.rfind('/'));
			g_ModuleDir = dir.substr(0, dir.rfind('/')) + "/game";
		}
	}
	if (bModules && !g_ModuleDir.empty() && FileExists(g_ModuleDir + "/CShell.dylib"))
		setenv("CA_MODULE_DIR", g_ModuleDir.c_str(), 1);   // read by dsys_interface.cpp
	else
		bModules = false;

	if (chdir(gameRoot.c_str()) != 0)
	{
		fprintf(stderr, "ca_engine_headless: can't enter game root %s\n", gameRoot.c_str());
		return 100;
	}
	printf("ca_engine_headless: game root %s\n", gameRoot.c_str());
	dsi_SetConsoleEcho(!bQuiet);

	// ---- WinMain: command line, locale ---------------------------------------------------------
	command_line_args->Init((int32)engineArgs.size(), &engineArgs[0]);
	CA_LanguageLocale::Init();

	// ---- step 8 (child process): the engine runs into the native client shell ------------------
	// The client shell writes into the data directory (profile, Game/Etc; until WP-DATA's B3 compat
	// DeleteFile even removes Game/Etc/CustomChange*.txt while ButeMgr rewrites them under backslash
	// names), so it only runs in a disposable copy: a clone made by mk/test_data.sh (`make
	// engine-test`), marked with .ca-test-data - or anywhere with CA_ALLOW_REAL_DATA=1.
	bool bRunShell = bModules;
	if (bRunShell && !FileExists(".ca-test-data"))
	{
		const char *pAllow = getenv("CA_ALLOW_REAL_DATA");
		if (!(pAllow && !strcmp(pAllow, "1")))
		{
			printf("CHECK %-12s FAIL not run: %s is not a test data clone (no .ca-test-data) and the client shell "
				"writes into it - use `make engine-test` (fresh clone) or set CA_ALLOW_REAL_DATA=1\n", "cshell",
				gameRoot.c_str());
			++g_nFailures;
			bRunShell = false;
			bShellOnly = false;
		}
	}
	pid_t child = -1;
	if (bRunShell)
	{
		printf("ca_engine_headless: modules from %s\n", g_ModuleDir.c_str());
		fflush(stdout);
		child = bShellOnly ? 0 : fork();
		if (child == 0)
		{
			signal(SIGSEGV, CShellCrashHandler);
			signal(SIGBUS, CShellCrashHandler);
			signal(SIGILL, CShellCrashHandler);
			signal(SIGFPE, CShellCrashHandler);
			signal(SIGABRT, CShellCrashHandler);
			signal(SIGALRM, CShellWatchdog);
			alarm(120);
			g_bQuietChecks = true;     // only the cshell result is reported by the child
		}
		else if (child > 0)
		{
			int st = 0;
			waitpid(child, &st, 0);
			if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0))
			{
				if (WIFSIGNALED(st))
					printf("CHECK %-12s FAIL child killed by signal %d\n", "cshell", WTERMSIG(st));
				++g_nFailures;
			}
		}
	}

	// ---- RunClientApp ------------------------------------------------------------------------------
	g_IsHeadlessClient = true;         // no renderer objects (model pieces use the default drawable)
	g_ClientGlob = ClientGlob();
	g_ClientGlob.m_bConsoleEnabled = true;
	g_ClientGlob.m_bInputEnabled = LTTRUE;
	g_ClientGlob.m_WndClassName = (char *)"Combat_Arms";
	g_ClientGlob.m_WndCaption = "Combat_Arms";

	Check("dsi_Init", dsi_Init() == 0);
	ModelManager_InitResult mm = ModelManager::Init();
	Check("modelmgr", mm.Succeeded, "shared memory %s", mm.SharedMemoryEnabled ? "on" : "off");
	cm_Init();
	g_ClientGlob.m_bClientActive = LTTRUE;
	if (!g_pClientMgr)
	{
		Check("clientmgr", false, "cm_Init failed");
		return 1;
	}

	// interfaces the engine registers for the client shell (ILocaleManager, CA_IURLDownloaderFactory,
	// CA_IHttpUploader) and the CWSInterface ltmac_GetWSInterface() makes available for the host's
	// SetWSInstance call (the call itself is in client_app.cpp and is not exercised here)
	{
		char szIfaces[512];
		bool bIfaces = ltmac_CheckIfaces(szIfaces, sizeof(szIfaces));
		Check("ifaces", bIfaces, "%s", szIfaces);
	}

	// ---- StartClient --------------------------------------------------------------------------------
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

	if (child == 0)
	{
		// child: the full CClientMgr::Init, client shell included. The engine console (where the
		// shell's CPrint goes) is mirrored to <module dir>/../cshell-console.log (engine ErrorLog).
		g_bMacSkipClientShell = false;
		std::string conLog = g_ModuleDir.substr(0, g_ModuleDir.rfind('/')) + "/cshell-console.log";
		unlink(conLog.c_str());
		static std::vector<std::string> shellArgStore;
		std::vector<char *> shellArgs(engineArgs);
		const char *extra[] = { "+ErrorLog", "1", "+AlwaysFlushLog", "1", "+errorlogfile", conLog.c_str() };
		for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); ++i)
			shellArgStore.push_back(extra[i]);
		for (size_t i = 0; i < shellArgStore.size(); ++i)
			shellArgs.push_back(&shellArgStore[i][0]);
		command_line_args->Init((int32)shellArgs.size(), &shellArgs[0]);
		uint32 t1 = timeGetTime();
		printf("CSHELL-RUN CClientMgr::Init with the client shell (CA_MODULE_DIR=%s)\n", g_ModuleDir.c_str());
		fflush(stdout);
		LTRESULT rs = g_pClientMgr->Init(resTrees, nResTrees, 1, configFiles);
		bool bBound = g_pClientMgr->m_hShellModule != NULL;
		printf("CSHELL-RUN CClientMgr::Init returned %u (%s) after %u ms\n", (unsigned)rs,
			rs == LT_OK ? "LT_OK" : "error", (unsigned)(timeGetTime() - t1));
		fflush(stdout);
		// then what kernel/src/sys/win/client.cpp's main loop does (_WINDOW_MODE): the shell's
		// resource initialisation and a few frames of CClientMgr::Update
		std::string reached = "OnEngineInitialized";
		if (rs == LT_OK && g_pShellHost)
		{
			g_pShellHost->PreEngineInitialized();   // (already called by Init; harmless)
			uint32 t2 = timeGetTime();
			bool bRes = g_pShellHost->InitializeResources();
			printf("CSHELL-RUN IClientShell::InitializeResources returned %s after %u ms\n", bRes ? "true" : "false",
				(unsigned)(timeGetTime() - t2));
			fflush(stdout);
			if (bRes)
			{
				reached = "InitializeResources";
				g_pShellHost->PostInitializeResources();
				reached = "PostInitializeResources";
				printf("CSHELL-RUN IClientShell::PostInitializeResources done\n");
				fflush(stdout);
				int nFrames = 0;
				for (; nFrames < g_nShellFrames; ++nFrames)
				{
					LTRESULT ru = g_pClientMgr->Update();
					if (ru != LT_OK)
					{
						printf("CSHELL-RUN CClientMgr::Update returned %u at frame %d\n", (unsigned)ru, nFrames);
						break;
					}
				}
				char buf[64];
				snprintf(buf, sizeof(buf), "%d main-loop frames", nFrames);
				reached = buf;
				printf("CSHELL-RUN %d frames of CClientMgr::Update\n", nFrames);
			}
		}
		alarm(0);
		printf("CHECK %-12s %s CShell.dylib %s; Init returned %u, reached: %s\n", "cshell", bBound ? "OK  " : "FAIL",
			bBound ? "bound by dsi_InitClientShellDE" : "not bound", (unsigned)rs, reached.c_str());
		fflush(stdout);
		_exit(bBound ? 0 : 1);
	}
	if (bModules)
	{
		TestClientFx();
		TestObject();
	}

	g_bMacSkipClientShell = true;      // Phase 3: stop where cshell would be loaded
	uint32 t0 = timeGetTime();
	LTRESULT r = g_pClientMgr->Init(resTrees, nResTrees, 1, configFiles);
	printf("ClientMgr::Init returned %u (%s) after %u ms\n", (unsigned)r,
		ERROR_CODE(r) == LT_MISSINGSHELLDLL ? "LT_MISSINGSHELLDLL: stopped before CShell, as intended" : "?",
		(unsigned)(timeGetTime() - t0));
	Check("clientmgr", ERROR_CODE(r) == LT_MISSINGSHELLDLL, "Init ran up to dsi_InitClientShellDE");

	// Resource trees: open each one again through the engine's file layer (de_file).
	{
		uint32 nDir = 0, nRez = 0;
		for (uint32 i = 0; i < nResTrees; ++i)
		{
			HLTFileTree *hTree = NULL;
			if (df_OpenTree(resTrees[i], hTree) == 0 && hTree)
			{
				if (df_GetTreeType(hTree) == DosTree) ++nDir; else ++nRez;
				df_CloseTree(hTree);
			}
		}
		Check("restrees", nDir + nRez == nResTrees, "%u/%u opened by df_OpenTree (%u directory, %u .rez)",
			(unsigned)(nDir + nRez), (unsigned)nResTrees, (unsigned)nDir, (unsigned)nRez);
	}

	// ---- 1. console configuration ------------------------------------------------------------------
	// RunAutoConfig = cc_RunConfigFile, as CClientMgr::Init calls it (variables pass, commands pass).
	c_InitConsoleCommands();
	con_InitBare();
	InputRecorder(true);
	g_pClientMgr->RunAutoConfig("autoexec.cfg", CC_NOCOMMANDS);
	g_pClientMgr->RunAutoConfig("autoexec.cfg", CC_NOVARS);
	InputRecorder(false);
#ifdef _FINAL
	// Final_BR (CA_CONFIG=final): cc_RunConfigFile ignores the file and runs the engine's built-in
	// szConfigLines (shared/src/concommand.cpp): 128 AddAction (130 lines, StrafeLeft/StrafeRight are
	// commented out), "enabledevice" ##keyboard/##mouse and the default bindings - autoexec.cfg is
	// never read.
	{
		int nForward = RecActionCode("Forward"), nFire = RecActionCode("Fire");
		Check("actions", g_RecActions.size() >= 128 && nForward == 0 && nFire == 8,
			"%u AddAction from szConfigLines (Forward=%d, Fire=%d, last %s=%d)", (unsigned)g_RecActions.size(),
			nForward, nFire, g_RecActions.empty() ? "-" : g_RecActions.back().first.c_str(),
			g_RecActions.empty() ? -1 : g_RecActions.back().second);
		// (the headless InputMgr's EnableDevice always succeeds: this checks what the configuration
		// asks for; ca_config_test checks it against the d3d engine's real devices)
		bool bKbd = RecDeviceEnabled("##keyboard"), bMouse = RecDeviceEnabled("##mouse");
		Check("devices", bKbd && bMouse, "szConfigLines: enabledevice ##keyboard %s, ##mouse %s (%u enabledevice calls)",
			bKbd ? "yes" : "NO", bMouse ? "yes" : "NO", (unsigned)g_RecDevices.size());
		// Final console: debug variables are blocked (IsBlockCommand, szFinalBlockCmd)
		int nBlockFps = IsBlockCommand("ShowFPS"), nBlockWire = IsBlockCommand("wireframe");
		Check("console", nBlockFps > 0 && nBlockWire > 0 && IsBlockCommand("ScreenWidth") == 0,
			"Final block list: ShowFPS #%d, Wireframe #%d, ScreenWidth not blocked", nBlockFps, nBlockWire);
	}
	// The display mode comes from the profile: CShell's CUserProfile::PreEngineInitialized parses
	// Profiles/player.txt with the Final Blowfish key (ProfileMgr.cpp: pCryptKey "seungho" under
	// _FINAL) and writes [Display] to the console. That code itself only runs once ButeMgr resolves
	// "Profiles\\Player.txt" (WP-DATA B3; it needs CShell's profile manager), so this is a data/key
	// check: the profile parses with the Final key and has a display mode, and it does NOT parse
	// (or has no [Display]) without a key - Release_BR's path, which is what made the native
	// client fall back to the defaults (B4). The mode is then written to the console the way
	// PreEngineInitialized does ("+ScreenWidth N"), so the render step below uses it; that write is
	// the harness's own and is not part of the check.
	{
		int w = -1, h = -1, w0 = -1, h0 = -1;
		bool bParsed = headless_ReadProfileDisplay("Profiles/player.txt", "seungho", &w, &h) != 0;
		bool bPlain = headless_ReadProfileDisplay("Profiles/player.txt", NULL, &w0, &h0) != 0 && w0 > 0 && h0 > 0;
		if (bParsed && w > 0 && h > 0)
		{
			char cmd[64];
			LTSNPrintF(cmd, sizeof(cmd), "+ScreenWidth %d", w);
			cc_HandleCommand(&g_ClientConsoleState, cmd);
			LTSNPrintF(cmd, sizeof(cmd), "+ScreenHeight %d", h);
			cc_HandleCommand(&g_ClientConsoleState, cmd);
		}
		Check("display", bParsed && w > 0 && h > 0 && !bPlain,
			"Profiles/player.txt: Final key %s, [Display] ScreenWidth=%d ScreenHeight=%d; without a key %s",
			bParsed ? "parses" : "does NOT parse", w, h, bPlain ? "ALSO READABLE" : "unreadable (Release_BR path)");
	}
#else
	// Release_BR (CA_CONFIG=release): autoexec.cfg is read.
	{
		LTCommandVar *pW = cc_FindConsoleVar(&g_ClientConsoleState, "ScreenWidth");
		LTCommandVar *pH = cc_FindConsoleVar(&g_ClientConsoleState, "ScreenHeight");
		Check("autoexec", pW && pH && pW->floatVal == 1280.0f && pH->floatVal == 800.0f,
			"ScreenWidth=%g ScreenHeight=%g", pW ? pW->floatVal : -1.0f, pH ? pH->floatVal : -1.0f);
	}
#endif
	PrintConsoleVar("ScreenWidth");
	PrintConsoleVar("ScreenHeight");
	PrintConsoleVar("windowed");
	PrintConsoleVar("BitDepth");

	// ---- 2. null renderer ------------------------------------------------------------------------------
	LTRESULT rr = g_pClientMgr->StartRenderFromGlobals();
	RenderStruct *pRS = r_GetRenderStruct();
	Check("render", rr == LT_OK && pRS && pRS->m_bInitted, "null renderer init %u, mode %ux%u", (unsigned)rr,
		(unsigned)g_RMode.m_Width, (unsigned)g_RMode.m_Height);

	// ---- 3/4. resources ----------------------------------------------------------------------------------
	TestDtx(dtxName.c_str());
	TestLtb(ltbName.c_str());

	// ---- 5. network ----------------------------------------------------------------------------------------
	TestUdp();

	printf("ca_engine_headless: %s (%d failure%s)\n", g_nFailures ? "FAILED" : "all checks passed", g_nFailures,
		g_nFailures == 1 ? "" : "s");
	fflush(stdout);
	// The engine is left as is: a full CClientMgr shutdown needs the client shell (Phase 4).
	_exit(g_nFailures);
}
