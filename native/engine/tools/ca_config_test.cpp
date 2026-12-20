// ca_config_test - the Final_BR console configuration on the d3d engine's real input path (B23).
//
// Native Release_BR read only the 4-line autoexec.cfg, so the client had no movement/fire actions
// and the keyboard and mouse devices stayed off (PLAN_1TO1.md B23). Final_BR's cc_RunConfigFile
// runs the engine's built-in szConfigLines (shared/src/concommand.cpp) instead. This runs them the
// way CClientMgr::Init does - InputMgr::Init, then RunAutoConfig with CC_NOCOMMANDS and with
// CC_NOVARS - against the engine's real InputMgr (kernel/src/sys/win/input.cpp on DirectInput-on-
// Cocoa, dinput_mac) and an offscreen client window, then drives it with synthetic NSEvents:
//   config   the configuration enabled ##keyboard and ##mouse on the real devices (EnableDevice
//            returned true, IsDeviceEnabled), added >= 128 actions, and every binding was accepted
//            except those naming an action szConfigLines never adds ("F10 -> Option": input.cpp's
//            input_FindAction fails the same way on Windows)
//   forward  W (DIK 17, "rangebind ##keyboard ##17 ... Forward") -> action Forward (0) on, then off
//   fire     mouse button 0 ("rangebind ##mouse ##3 ... Fire") -> action Fire (8) on, then off
// The headless engine-test only sees the configuration's calls (its InputMgr accepts any device).
// Each step prints "CHECK name OK|FAIL ..."; the exit code is the number of failures.
//
// usage: ca_config_test [--window]
#include "bdefs.h"

#include "clientmgr.h"
#include "input.h"
#include "concommand.h"
#include "consolecommands.h"
#include "console.h"
#include "sys/mac/client_mac.h"
#include "window_mac.h"
#include "user32_mac.h"

#include <string>
#include <vector>

extern ConsoleState g_ClientConsoleState;

static int g_nFailures = 0;

static void Check(const char *pName, bool bOk, const char *pFmt = "", ...)
{
	char detail[512];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(detail, sizeof(detail), pFmt, ap);
	va_end(ap);
	printf("CHECK %-14s %s %s\n", pName, bOk ? "OK  " : "FAIL", detail);
	fflush(stdout);
	if (!bOk)
		++g_nFailures;
}

static LRESULT TestWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	return DefWindowProc(hwnd, message, wParam, lParam);
}

static void Pump()
{
	for (int i = 0; i < 5; ++i)   // posted CGEvents become NSEvents asynchronously
	{
		ltmac_PumpEvents();
		MSG msg;
		while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
		{
			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
		usleep(2000);
	}
}

// ---- what the configuration does to the InputMgr: recorded and forwarded -----------------------
static InputMgr g_Orig;
static int g_nActions = 0, g_nBindings = 0;
static std::vector<std::string> g_ActionNames;
static std::vector<std::string> g_BadBindings;    // rejected although the action exists
static std::vector<std::string> g_NoAction;       // rejected: no such action (as on Windows)
static std::vector<std::pair<std::string, bool> > g_Devices;

static void RecAddAction(InputMgr *pMgr, const char *pName, int code)
{
	++g_nActions;
	g_ActionNames.push_back(pName ? pName : "");
	g_Orig.AddAction(pMgr, pName, code);
}

static bool RecEnableDevice(InputMgr *pMgr, const char *pName)
{
	bool bOk = g_Orig.EnableDevice(pMgr, pName);
	g_Devices.push_back(std::make_pair(std::string(pName ? pName : ""), bOk));
	return bOk;
}

static bool RecAddBinding(InputMgr *pMgr, const char *pDev, const char *pTrigger, const char *pAction, float lo, float hi)
{
	bool bOk = g_Orig.AddBinding(pMgr, pDev, pTrigger, pAction, lo, hi);
	++g_nBindings;
	if (!bOk)
	{
		std::string desc = std::string(pDev ? pDev : "") + " " + (pTrigger ? pTrigger : "") + " -> " + (pAction ? pAction : "");
		bool bKnown = pAction && pAction[0] == '*';   // console-string bindings need no action
		for (size_t i = 0; pAction && !bKnown && i < g_ActionNames.size(); ++i)
			bKnown = _stricmp(g_ActionNames[i].c_str(), pAction) == 0;
		(bKnown ? g_BadBindings : g_NoAction).push_back(desc);
	}
	return bOk;
}

static bool DeviceCallOk(const char *pName)
{
	bool bOk = false;
	for (size_t i = 0; i < g_Devices.size(); ++i)
		if (_stricmp(g_Devices[i].first.c_str(), pName) == 0)
			bOk = g_Devices[i].second;
	return bOk;
}

static InputMgr *g_pInput;
static BYTE g_actions[1024];   // action codes of szConfigLines go up to 201
static float g_axes[3];

static void Read()
{
	memset(g_actions, 0, sizeof(g_actions));
	g_axes[0] = g_axes[1] = g_axes[2] = 0.0f;
	g_pInput->ReadInput(g_pInput, g_actions, g_axes);
}

enum { kW = 0x0D };                  // mac virtual key code of W
enum { ACT_FORWARD = 0, ACT_FIRE = 8 };   // szConfigLines: AddAction Forward 0, AddAction Fire 8

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
#ifndef _FINAL
	printf("ca_config_test: skipped - Release_BR (CA_CONFIG=release) reads autoexec.cfg, not szConfigLines\n");
	return 0;
#else
	bool bWindow = argc > 1 && !strcmp(argv[1], "--window");
	dsi_SetConsoleEcho(false);

	// an empty working directory: Final_BR's cc_RunConfigFile never opens a file
	const char *pTmp = getenv("TMPDIR");
	std::string dirStore = std::string(pTmp && *pTmp ? pTmp : "/tmp") + "/ca_config_test.XXXXXX";
	char *tmpl = &dirStore[0];
	if (!mkdtemp(tmpl) || chdir(tmpl) != 0)
	{
		printf("ca_config_test: no temporary directory\n");
		return 100;
	}

	ltmac_EnsureApplication();
	HWND hWnd = ltmac_CreateClientWindow("ca_config_test", 640, 400, bWindow, TestWndProc, 0, 0);
	g_ClientGlob.m_hMainWnd = hWnd;
	g_ClientGlob.m_bInputEnabled = LTTRUE;
	ltmac_SimulateActivate(1);   // deterministic focus (a test run may not own the keyboard focus)
	Pump();

	// CClientMgr::Init's order: console commands, InputMgr::Init, the config passes
	cm_Init();
	if (!g_pClientMgr || !g_pClientMgr->m_InputMgr || !hWnd)
	{
		Check("config", false, "no CClientMgr/InputMgr/window");
		return 1;
	}
	c_InitConsoleCommands();
	con_InitBare();
	g_pInput = g_pClientMgr->m_InputMgr;
	bool bInit = g_pInput->Init(g_pInput, &g_ClientConsoleState);
	g_Orig = *g_pInput;
	g_pInput->AddAction = RecAddAction;
	g_pInput->EnableDevice = RecEnableDevice;
	g_pInput->AddBinding = RecAddBinding;
	g_pClientMgr->RunAutoConfig("autoexec.cfg", CC_NOCOMMANDS);
	g_pClientMgr->RunAutoConfig("autoexec.cfg", CC_NOVARS);
	g_pInput->AddAction = g_Orig.AddAction;
	g_pInput->EnableDevice = g_Orig.EnableDevice;
	g_pInput->AddBinding = g_Orig.AddBinding;

	bool bKbd = DeviceCallOk("##keyboard") && g_pInput->IsDeviceEnabled("##keyboard");
	bool bMouse = DeviceCallOk("##mouse") && g_pInput->IsDeviceEnabled("##mouse");
	std::string bad, noAct;
	for (size_t i = 0; i < g_BadBindings.size() && i < 4; ++i)
		bad += (i ? "; " : ", REJECTED: ") + g_BadBindings[i];
	for (size_t i = 0; i < g_NoAction.size() && i < 4; ++i)
		noAct += (i ? "; " : ", no such action (as on Windows): ") + g_NoAction[i];
	int nOk = g_nBindings - (int)g_BadBindings.size() - (int)g_NoAction.size();
	Check("config", bInit && bKbd && bMouse && g_nActions >= 128 && nOk > 0 && g_BadBindings.empty(),
		"InputMgr::Init %d; szConfigLines: ##keyboard %s, ##mouse %s, %d actions, %d/%d bindings%s%s", bInit,
		bKbd ? "enabled" : "NOT enabled", bMouse ? "enabled" : "NOT enabled", g_nActions, nOk, g_nBindings,
		noAct.c_str(), bad.c_str());
	Read();

	// ---- W -> Forward ------------------------------------------------------------------------------
	ltmac_PostSyntheticKey(kW, 1, "w", 0);
	Pump();
	Read();
	bool bOn = g_actions[ACT_FORWARD] != 0;
	ltmac_PostSyntheticKey(kW, 0, "w", 0);
	Pump();
	Read();   // (input.cpp applies key-up events at the end of the frame that reads them)
	Read();
	Check("forward", bOn && !g_actions[ACT_FORWARD], "W (##17) -> Forward (0) %s, then %s", bOn ? "on" : "OFF",
		g_actions[ACT_FORWARD] ? "STILL ON" : "off");

	// ---- mouse button 0 -> Fire ----------------------------------------------------------------------
	ltmac_PostSyntheticMouse(1, 0, 120.0, 60.0, 0, 0, 0.0);
	Pump();
	Read();
	bool bFire = g_actions[ACT_FIRE] != 0;
	ltmac_PostSyntheticMouse(2, 0, 120.0, 60.0, 0, 0, 0.0);
	Pump();
	Read();
	Read();
	Check("fire", bFire && !g_actions[ACT_FIRE], "mouse button 0 (##3) -> Fire (8) %s, then %s", bFire ? "on" : "OFF",
		g_actions[ACT_FIRE] ? "STILL ON" : "off");

	g_pInput->Term(g_pInput);
	rmdir(tmpl);
	printf("ca_config_test: %s (%d failure%s)\n", g_nFailures ? "FAILED" : "all checks passed", g_nFailures,
		g_nFailures == 1 ? "" : "s");
	fflush(stdout);
	_exit(g_nFailures);
#endif
}
