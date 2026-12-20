// native/package/launcher.mm - CFBundleExecutable of the native CombatArms.app (WP-DATA, PLAN_1TO1.md 2.7).
//
// Bundle layout (native/package/build_app.sh):
//   Contents/MacOS/CombatArms         this launcher
//   Contents/MacOS/CombatArmsClient   the native client (native/build/bin/CombatArms = Engine.exe)
//   Contents/Frameworks/              CShell.dylib, Object.dylib, ClientFx.dylib
//   Contents/Resources/Client/        read-only game data (Engine.REZ, Game/, Profiles/, *.cfg)
//   Contents/Resources/cae-lobby/     local auth + lobby emulator and its shop data
//
// What it does, then exec()s the client (same process: Dock icon, activation and the client's
// exit code stay those of the app):
//   1. prepares the writable data root (engine/sys/mac/dataroot_mac.mm, decision K6) and hands it
//      to the client as CA_GAME_DIR; CA_MODULE_DIR = Contents/Frameworks;
//   2. starts cae-lobby --auth-port 10002 (decision K4: CombatArms.cfg [Connection] points there)
//      unless something already listens on 127.0.0.1:10002; a watcher process stops it again when
//      the client exits; its state (account, inventory, inbox) and lobby.ini live in
//      <data root>/Lobby;
//   3. without a terminal, stdout/stderr go to ~/Library/Logs/Combat Arms/client.log.
// Client arguments: Engine.exe's (-rez Engine.REZ -rez Game -windowtitle ...) followed by the
// launcher's own arguments. Launcher-only options (consumed here):
//   --prepare-only   prepare the data root, print it and exit (tests)
//   --no-lobby       do not start cae-lobby
// Environment: CA_DATA_ROOT (data root), CA_GAME_DIR (skip the data root: use this directory),
// CA_IMPORT_DIR (first-launch import source, "" = none), CA_LOG_FILE (log file, "" = no redirect).
// Set for the client when the launcher starts cae-lobby: CA_UNLIMITED_INVENTORY (1 unless lobby.ini
// says "inventory = limited"; an explicit value wins).

#import <Foundation/Foundation.h>

#include "ltmac_hooks.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <netinet/in.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <string>
#include <vector>

extern char **environ;

static const int kAuthPort = 10002;

static std::string ExecutableDir()
{
	char buf[PATH_MAX];
	uint32_t n = sizeof(buf);
	if (_NSGetExecutablePath(buf, &n) != 0)
		return ".";
	char real[PATH_MAX];
	std::string p = realpath(buf, real) ? real : buf;
	size_t slash = p.rfind('/');
	return slash == std::string::npos ? "." : p.substr(0, slash);
}

static bool IsExecutable(const std::string &p) { return access(p.c_str(), X_OK) == 0; }

static bool PortListening(int port)
{
	int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0)
		return false;
	sockaddr_in a = {};
	a.sin_family = AF_INET;
	a.sin_port = htons((uint16_t)port);
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	bool ok = connect(s, (sockaddr *)&a, sizeof(a)) == 0;
	close(s);
	return ok;
}

// $CA_LOG_FILE: log file instead of the default one ("" = never redirect)
static void RedirectOutput()
{
	std::string path;
	if (const char *p = getenv("CA_LOG_FILE"))
	{
		if (!*p)
			return;
		path = p;
	}
	else
	{
		if (isatty(STDOUT_FILENO) || isatty(STDERR_FILENO))
			return;
		NSString *logs = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Logs/Combat Arms"];
		[[NSFileManager defaultManager] createDirectoryAtPath:logs withIntermediateDirectories:YES attributes:nil error:nil];
		path = std::string(logs.fileSystemRepresentation) + "/client.log";
	}
	int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd < 0)
		return;
	dup2(fd, STDOUT_FILENO);
	dup2(fd, STDERR_FILENO);
	close(fd);
	time_t t = time(NULL);
	char when[64];
	strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", localtime(&t));
	fprintf(stderr, "== Combat Arms launch %s\n", when);
}

// lobby.ini "inventory = unlimited | limited" (cae-lobby's default, also for a missing file: unlimited)
static bool LobbyInventoryUnlimited(const std::string &ini)
{
	FILE *f = fopen(ini.c_str(), "r");
	if (!f)
		return true;
	bool unlimited = true;
	char line[256];
	while (fgets(line, sizeof(line), f))
	{
		std::string s;
		for (const char *p = line; *p; ++p)
			if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
				s += (char)tolower((unsigned char)*p);
		if (s.compare(0, 10, "inventory=") == 0)
			unlimited = s.substr(10) != "limited";
	}
	fclose(f);
	return unlimited;
}

// cae-lobby, stopped by a watcher process once this process (the client after exec) exits.
static void StartLobby(const std::string &res, const std::string &dataRoot)
{
	const std::string lobby = res + "/cae-lobby/cae-lobby";
	if (!IsExecutable(lobby))
	{
		fprintf(stderr, "[launcher] %s missing: no local lobby\n", lobby.c_str());
		return;
	}
	if (PortListening(kAuthPort))
	{
		fprintf(stderr, "[launcher] 127.0.0.1:%d already listening: using that server\n", kAuthPort);
		return;
	}
	const std::string data = res + "/cae-lobby/data";
	const std::string port = std::to_string(kAuthPort);
	const std::string log = dataRoot + "/Log/lobby.log";
	// the account, inventory, inbox and equipment survive restarts (WP-LSHOP); lobby.ini holds the
	// user options (wallet = unlimited, inventory = unlimited) and is written with the defaults
	const std::string state = dataRoot + "/Lobby/state.json";
	const std::string ini = dataRoot + "/Lobby/lobby.ini";
	std::vector<const char *> args = { lobby.c_str(), "--auth-port", port.c_str(), "--data", data.c_str(), "--log", log.c_str(),
	                                   "--state", state.c_str(), "--config", ini.c_str(), NULL };
	// native port: user option unlimited inventory - the client drops its "/250" display and the
	// silver coin's 250-item check when our lobby has no item limit (CShell reads CA_UNLIMITED_INVENTORY)
	setenv("CA_UNLIMITED_INVENTORY", LobbyInventoryUnlimited(ini) ? "1" : "0", 0);

	const pid_t client = getpid();
	pid_t watcher = fork();
	if (watcher < 0)
		return;
	if (watcher > 0)
		return;   // parent: goes on to exec the client

	// watcher: own process group (a Ctrl+C in a terminal reaches the client only), start the
	// lobby, wait for the client to exit, stop the lobby
	setsid();
	pid_t pid = 0;
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
	posix_spawn_file_actions_adddup2(&fa, STDOUT_FILENO, STDERR_FILENO);
	int err = posix_spawn(&pid, lobby.c_str(), &fa, NULL, (char *const *)args.data(), environ);
	posix_spawn_file_actions_destroy(&fa);
	if (err != 0)
	{
		fprintf(stderr, "[launcher] can't start %s: %s\n", lobby.c_str(), strerror(err));
		_exit(1);
	}
	fprintf(stderr, "[launcher] cae-lobby pid %d (auth port %d)\n", (int)pid, kAuthPort);
	int kq = kqueue();
	struct kevent ev[2];
	EV_SET(&ev[0], client, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, NULL);
	EV_SET(&ev[1], pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, NULL);
	if (kq >= 0 && kevent(kq, ev, 2, NULL, 0, NULL) == 0)
	{
		struct kevent out;
		while (kevent(kq, NULL, 0, &out, 1, NULL) < 0 && errno == EINTR)
		{
		}
	}
	else
	{
		while (kill(client, 0) == 0 || errno == EPERM)
			sleep(1);
	}
	// SIGKILL only while the lobby is still our unreaped child: once waitpid has returned its pid,
	// the pid may already belong to an unrelated process
	kill(pid, SIGTERM);
	bool reaped = false;
	for (int i = 0; i < 20 && !reaped; ++i)
	{
		pid_t r = waitpid(pid, NULL, WNOHANG);
		if (r == pid || (r < 0 && errno == ECHILD))
			reaped = true;
		else
			usleep(100 * 1000);
	}
	if (!reaped)
	{
		kill(pid, SIGKILL);
		while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
		{
		}
	}
	_exit(0);
}

int main(int argc, char **argv)
{
	bool bPrepareOnly = false, bLobby = true;
	std::vector<std::string> userArgs;
	for (int i = 1; i < argc; ++i)
	{
		if (!strcmp(argv[i], "--prepare-only"))
			bPrepareOnly = true;
		else if (!strcmp(argv[i], "--no-lobby"))
			bLobby = false;
		else if (!strncmp(argv[i], "-psn_", 5))
			;   // old Finder process serial number argument
		else
			userArgs.push_back(argv[i]);
	}

	const std::string macos = ExecutableDir();           // Contents/MacOS
	const std::string contents = macos.substr(0, macos.rfind('/'));
	const std::string res = contents + "/Resources";
	if (!bPrepareOnly)
		RedirectOutput();

	std::string dataRoot;
	@autoreleasepool
	{
		if (!getenv("CA_BUNDLE_DATA"))
			setenv("CA_BUNDLE_DATA", (res + "/Client").c_str(), 1);
		const char *root = ltmac_PrepareDataRoot(argc, argv);
		if (!root)
		{
			fprintf(stderr, "[launcher] no data root (bundle data %s/Client)\n", res.c_str());
			return 1;
		}
		dataRoot = root;
	}
	if (bPrepareOnly)
	{
		printf("%s\n", dataRoot.c_str());
		return 0;
	}
	setenv("CA_GAME_DIR", dataRoot.c_str(), 1);
	if (!getenv("CA_MODULE_DIR"))
		setenv("CA_MODULE_DIR", (contents + "/Frameworks").c_str(), 1);
	unsetenv("CA_BUNDLE_DATA");
	// The app always plays sound; the development mute file (/tmp/combatarms-mute, sound/src/
	// snd_output.cpp) is only for automated runs. An explicit CA_MUTE still wins.
	setenv("CA_MUTE", "0", 0);
	if (chdir(dataRoot.c_str()) != 0)
		fprintf(stderr, "[launcher] can't enter %s: %s\n", dataRoot.c_str(), strerror(errno));

	if (bLobby)
		StartLobby(res, dataRoot);

	// Engine.exe command line of the Nexon launcher, then ours
	const std::string client = macos + "/CombatArmsClient";
	std::vector<std::string> args = { client, "-rez", "Engine.REZ", "-rez", "Game", "-windowtitle", "Combat Arms",
	                                  "-authip", "127.0.0.1", "-authport", std::to_string(kAuthPort) };
	args.insert(args.end(), userArgs.begin(), userArgs.end());
	std::vector<char *> cargs;
	for (std::string &a : args)
		cargs.push_back(&a[0]);
	cargs.push_back(NULL);
	execv(client.c_str(), cargs.data());
	fprintf(stderr, "[launcher] can't run %s: %s\n", client.c_str(), strerror(errno));
	return 1;
}
