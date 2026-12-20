// combatarms_main.cpp - entry point of the native client executable (build/bin/CombatArms).
//
//   CombatArms [Engine.exe arguments: -rez Engine.REZ -rez Game -windowtitle T -authip IP -authport P
//               -config FILE -cmdfile FILE ...] [-offscreen] [-quitafter N] [-autotest SCRIPT]
//   game data: ltmac_PrepareDataRoot (WP-DATA), $CA_GAME_DIR, else MacPort/Client of this repository
//   game modules: $CA_MODULE_DIR, Contents/Frameworks in an app bundle, else native/build/game
// Process set-up the Windows process got for free (SIGPIPE, descriptor limit, App Nap, a log for
// Finder launches), then WinMain/RunClientApp in engine/sys/mac/app/client_app.cpp.
#include "bdefs.h"
#include "client_app.h"
#include "host_mac.h"
#include "ltmac_hooks.h"

#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>

// Ctrl+C / kill: shut down through the engine (logs, sockets, renderer) instead of dying mid-frame;
// a second signal uses the default action.
static void OnQuitSignal(int sig)
{
	g_ltmacQuitSignal = 1;
	signal(sig, SIG_DFL);
}

int main(int argc, char **argv)
{
	// Windows has no SIGPIPE: a send() on a connection the peer closed fails with an error. The
	// default action here would kill the client (exit 141) when the lobby server goes away (B12).
	signal(SIGPIPE, SIG_IGN);
	signal(SIGINT, OnQuitSignal);
	signal(SIGTERM, OnQuitSignal);

	// The engine's loops are not Cocoa run loops: an outermost autorelease pool for whatever the
	// start-up autoreleases outside the host's own pools (client_app.cpp drains per phase / frame).
	void *pPool = ltmac_PoolPush();

	// Finder / `open` launches have no terminal: keep the output in ~/Library/Logs/Combat Arms.
	char logPath[1024] = "";
	int nLog = ltmac_HostRedirectLog(logPath, sizeof(logPath));
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (nLog)
		printf("CombatArms: output -> %s%s (pid %d)\n", logPath, nLog == 2 ? " (appended: another client writes to it)" : "",
			(int)getpid());

	// Descriptors: the engine keeps every resource tree open (105 for the client, the same again for
	// the local server) plus sockets, sounds and files; GUI processes start with a soft limit of 256
	// (B21). Windows has no such per-process limit worth mentioning.
	struct rlimit rl;
	if (getrlimit(RLIMIT_NOFILE, &rl) == 0)
	{
		rlim_t want = 10240;   // OPEN_MAX: setrlimit refuses more than that for RLIMIT_NOFILE
		if (rl.rlim_max != RLIM_INFINITY && rl.rlim_max < want)
			want = rl.rlim_max;
		rlim_t before = rl.rlim_cur;
		if (rl.rlim_cur < want)
		{
			rl.rlim_cur = want;
			setrlimit(RLIMIT_NOFILE, &rl);
			getrlimit(RLIMIT_NOFILE, &rl);
		}
		printf("CombatArms: open file limit %llu (was %llu)\n", (unsigned long long)rl.rlim_cur,
			(unsigned long long)before);
	}

	// No App Nap / timer coalescing while the game runs (the engine paces itself, the lobby
	// connection must keep its keep-alives).
	ltmac_HostBeginActivity("Combat Arms game client");

	int ret = ltmac_RunClientApp(argc, argv);
	// EXITVALUE_CLIENTSHUTDOWN (1): the normal way out (window closed / quit) -> exit status 0
	if (ret == 1)
		ret = 0;

	ltmac_HostEndActivity();
	ltmac_PoolPop(pPool);
	fflush(stdout);
	fflush(stderr);
	ltmac_AutotestShutdown();
	// The engine's static objects were built for a process that ends with ExitProcess; skip their
	// destructors like the Windows build effectively did.
	_exit(ret);
}
