// sys/mac/app/client_app.h - the native client application (WP-HOST, PLAN_1TO1.md 2.3).
//
//   client_app.cpp     WinMain / RunClientApp / StartClient / MainWndProc / RenderMovie /
//                      RenderSplash / RenderLoadingAnim of Engine.exe (kernel/src/sys/win/client.cpp)
//   host_cmdline.cpp   CA_CmdLineArgs, SetupArgs (MSDN quoting, -cmdfile), CheckEnableStartCmd
//   host_instance.cpp  TiMutexHandler ("CA_GAME" single-instance mutex -> flock on the data root)
//   host_autotest.cpp  -autotest <script> driver (development / E2E tests only)
//   ../host_mac.mm     NSAlert, App Nap, autorelease pools, log redirection
#ifndef LTMAC_CLIENT_APP_H
#define LTMAC_CLIENT_APP_H

#include <string>

// WinMain + RunClientApp of Engine.exe for macOS. Takes Engine.exe's command line (plus the native
// options -offscreen, -quitafter N and -autotest FILE); returns the exit value of the main loop.
int ltmac_RunClientApp(int argc, char **argv);

// SIGINT / SIGTERM (combatarms_main.cpp): the first one asks the main loop to close the window like
// the user would (WM_SYSCOMMAND SC_CLOSE); the handler then restores the default action.
extern volatile int g_ltmacQuitSignal;

// ---- host_cmdline.cpp ----------------------------------------------------------------------------
// client.cpp CA_CmdLineArgs: the launcher's options, parsed from the raw argv (argv[0] included).
class CA_CmdLineArgs
{
public:
	CA_CmdLineArgs();
	~CA_CmdLineArgs();

	void Parse(int argc, char **argv);
	void Parse(int argc, const char *const *argv);

	const char *Passport() const { return passport; }
	bool UseNxALauncher() const { return nxa_launcher; }
	const char *LanguageCode() const { return languageCode; }
	const char *CountryCode() const { return countryCode; }
	const char *AuthIP() const { return authIP; }
	const char *AuthPort() const { return authPort; }

	void OverrideAuthIP();
	void OverrideAuthPort();

private:
	enum Key
	{
		PType_Passport,
		PType_NXAPP,
		PType_LanguageCode,
		PType_CountryCode,
		PType_AuthIP,
		PType_AuthPort,
		PType_RunWindowed,
	};

	void HandleParams(Key key, const char *value);

private:
	char passport[8192];
	bool nxa_launcher;
	char languageCode[16];
	char countryCode[16];
	char authIP[64];
	char authPort[16];
};

extern CA_CmdLineArgs g_CA_CmdLineArgs;

// client.cpp SetupArgs: builds the engine's ICommandLineArgs from a Windows command line
// (lpszCmdParam: no program name; MSDN quoting rules; -cmdfile expansion; CheckEnableStartCmd).
// Returns false for an empty command line (Engine.exe then asks to use the launcher).
bool SetupArgs(const char *pszCommandLine);

// argv[first..] -> one Windows command line whose SetupArgs parse gives back the same arguments.
std::string ltmac_JoinCommandLine(int argc, char **argv, int first);

// The directory of Engine.exe (with a trailing '/'): the game data root of this run, before
// -workingdir (client_app.cpp). CombatArms.cfg is read from there.
std::string GetExeModuleDirectoryNarrow();

// ---- host_instance.cpp ---------------------------------------------------------------------------
// client.cpp TiMutexHandler: one client per data root (CreateMutex("CA_GAME") on Windows).
class TiMutexHandler
{
public:
	TiMutexHandler() : m_fd(-1) {}
	~TiMutexHandler() { Clear(); }

	bool Initialize(const char *szMutexName);
	bool IsMutexEnable();
	void Clear();

private:
	int m_fd;   // flock()ed descriptor of the data root directory
};

// ---- host_autotest.cpp ---------------------------------------------------------------------------
// -autotest <file>: see host_autotest.cpp for the script language.
// Start: tees stdout/stderr (expect-log) and loads the script; false if the file can't be read.
bool ltmac_AutotestStart(const char *pScriptPath);
bool ltmac_AutotestActive();
// Once per main-loop frame, after CClientMgr::Update (the back buffer holds the frame just
// presented). Returns true when the client should close now (quit, or a failed step).
bool ltmac_AutotestFrame(unsigned nFrame);
// The same during RenderMovie's logo loop, after every flip (before the main loop: no frame
// number, "wait <frames>" waits for the main loop; sleep / screenshot / expect-log work).
bool ltmac_AutotestMovieFrame();
// Loading-screen commands only (no reads of CShell's UI while its worker initializes it).
bool ltmac_AutotestLoadingFrame();
// The process exit code: EXITVALUE_AUTOTEST_FAIL if a step failed or the client left its main
// loop before the script ended, else nClientExit.
int ltmac_AutotestExitCode(int nClientExit);
// Restores stdout/stderr and drains the tee (before _exit).
void ltmac_AutotestShutdown();

#define EXITVALUE_AUTOTEST_FAIL 101

// ---- host_frameprof.cpp --------------------------------------------------------------------------
// -autotest "frameprof start|stop": per-frame times + a main-thread sampling profiler (development).
void ltmac_FrameProfInitMainThread();   // from the main thread, once
bool ltmac_FrameProfStart(const char *pCsvPath, double spikeMs, unsigned intervalUs, const char *pLabel);
void ltmac_FrameProfFrame(unsigned nFrame);   // a main-loop frame ended (before the script's work)
void ltmac_FrameProfFrameBegin();             // the next frame starts (after the script's work)
bool ltmac_FrameProfActive();
void ltmac_FrameProfStop(const char *pLabel);   // prints the distribution
void ltmac_FrameProfShutdown();

#endif
