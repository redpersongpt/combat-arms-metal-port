// sys/mac/app/host_autotest.cpp - "-autotest <script>": scripted runs of the native client for the
// end-to-end tests (development only; Engine.exe has no such switch).
//
// The script runs inside the client's own main loop, one step per frame, after CClientMgr::Update
// (so the back buffer holds the frame that was just presented). Input goes through the real
// Cocoa path (synthetic CGEvents -> window_mac.mm -> user32_mac.cpp -> WndProc/DirectInput).
// stdout/stderr are teed so the script can wait for log lines.
//
// Script: one command per line; empty lines and lines starting with '#' are ignored.
//   wait <frames>              let N frames pass
//   sleep <ms>                 let at least <ms> milliseconds pass (frames keep running)
//   timeout <ms>               time limit of the following expect-log / wait-screen (default 30000)
//   expect-log <regex>         wait for an output line matching the ECMAScript regex, searched after
//                              the line the previous expect-log matched ("autotest:" lines excluded)
//   wait-screen <id>           wait until CShell's current screen is <id>: a number, SCREEN_ID_LOGIN,
//                              LOGIN or the screen class name (ScreenXMLLogin)
//   key <name> [down|up]       key press (default: down + up); <name>: a-z 0-9 f1-f15 return enter
//                              (keypad) escape tab space backspace delete home end pageup pagedown
//                              up down left right shift rshift ctrl alt cmd capslock grave minus
//                              equal lbracket rbracket backslash semicolon quote comma period slash,
//                              or a mac virtual key code (0x24)
//   type <text>                one key press per frame per character (US layout; other characters
//                              are sent as text-only key events)
//   move <x> <y>               mouse move to client coordinates (back buffer pixels)
//   click <x> <y> [left|right|middle]   move, button down, button up (one frame each)
//   mousedown|mouseup <x> <y> [button]
//   wheel <lines>              mouse wheel (positive = away from the user)
//   look <dx> <dy>             relative mouse motion (DirectInput deltas: turning / aiming in the
//                              game) at the current cursor position
//   screenshot [<frame>] <png> back buffer -> PNG (at frame <frame> if given: waits for it)
//   expect-diff <a.png> <b.png> <x> <y> <w> <h> <min%> [<max%>]
//                              two screenshots taken earlier in this script: the share of pixels in
//                              the rectangle whose color differs (largest channel difference above
//                              the diff threshold) must be at least <min%> (and at most <max%> when
//                              given); the measured share is printed either way (the game reacted to
//                              input: ammo counter, turned view, typed text; or nothing moved
//                              without input)
//   diff-threshold <n>         channel difference the following expect-diff count as a change
//                              (default 32; dark 3D scenes want less, HUD text over the scene more)
//   expect-color <a.png> <x> <y> <w> <h> <rrggbb> <tol> <min-count>
//                              at least <min-count> pixels of the rectangle in an earlier screenshot
//                              are within <tol> of the color in each channel (minimap AI markers)
//   load-image <name> <file>   a reference image (PNG/JPEG; relative to the start directory like the
//                              script path) that the following expect-diff / expect-color use under
//                              <name> like a screenshot (the login screen within a threshold of its
//                              reference)
//   rawlook <dx> <dy> <frames> <reports> [<max-dev%>]
//                              raw mouse (the GCMouse path: unaccelerated device counts) at a high
//                              report rate: for <frames> frames, 1..<reports> reports of (dx,dy)
//                              counts each per frame (varying like a 1 kHz mouse at varying frame
//                              times); every frame's axis offset the game read (CClientMgr's
//                              m_AxisOffsets) is put against the counts of that frame: with
//                              <max-dev%> the largest deviation of offset/counts from their mean must
//                              stay below it (linear, no wobble); the numbers are printed either way
//   console <command>          an engine console command (ILTClient::RunConsoleString)
//   activate-window           foreground the native test window for presentation measurements
//   expect-mode <w> <h> [windowed|fullscreen]
//                              the render mode: the main window's logical (back buffer) size and the
//                              "windowed" console variable the profile set (CUserProfile::ApplyDisplay)
//   log <text>                 print "autotest: <text>" (while bottrack runs also a row of bot
//                              "mark:<text>" in its CSV)
//   server-cinema <name>       development stand-in for a world trigger's
//                              "msg <GameControl> (PLAYCINEMA <name>)": the in-process server sends
//                              what TDMGameControl::HandlePlayCinema sends (MID_PLAYVIDEO_MSG, play,
//                              <name>) to its clients through ILTServer::SendToClient; CShell then
//                              plays the cinema (HandleMsgVideo -> StartVideo, ClientButes [Cinema])
//                              exactly as after the real trigger (the Fireteam ending cinematics)
//   server-showhud 0|1         the same for "msg <GameControl> (SHOWHUD 0|1)" (MID_SHOWHUD_MSG)
//   server-trigger <object|class> <message>
//                              development stand-in for a world trigger's "msg <object> (<message>)":
//                              the in-process server sends MID_TRIGGER with <message> to every object
//                              of that name (or, when none has it, of that class), from no sender as
//                              SendTriggerMsgToObject does ("server-trigger TDMGameControl AIALLKILL":
//                              every AI of the wave dies, as at the end of a won round)
//   frameprof start <file.csv> [<spike-ms> [<interval-us>]]
//   frameprof stop [<label>]   per-frame times of the main loop (host_frameprof.cpp): each frame's time
//                              and d3d9metal counters to the CSV ($CA_AUTOTEST_OUT), the main thread's
//                              stacks (sampled every <interval-us>, default 1000) of every frame of at
//                              least <spike-ms> (default 25) printed ("frameprof: spike ..."), and at
//                              stop the distribution ("frameprof: <label>: N frames ... median, p90,
//                              p99, p99.9, max ..."); the script's own work (screenshots) is not counted
//   wait-state <GS_PLAYING|PLAYING|n>
//                              wait until CShell's game state (CInterfaceMgr::m_eGameState) is it;
//                              every change is reported ("autotest: state GS_PLAYING (1)")
// The game world of a single play (read from the in-process server; <class> is a server class, a
// kind of it counts; "Class@text" keeps only models whose file name contains the text, any case:
// RechagableItem@AMMO is an ammo drop). The player is moved only through the input path:
//   mark-objects <class>       remember the objects of the class (for "new" below)
//   expect-objects <class> <min> [<max>] [alive] [new]
//                              wait until min..max objects of the class exist ("alive": with
//                              USRFLG_ALIVE, living characters; "new": not among the marked ones /
//                              those of the command's start - spawned since, a wave)
//   log-objects <class>        print them: name, position, distance to the player, model file
//   aim-ai <ms> [fire] [<kills>] [new] [stick] [range <units>] [watch <class>]... [collect <class>] [until <class>] [until-log <regex>]
//                              turn the view (look deltas; the counts -> angle gains are measured
//                              first) onto the nearest living CAIObject in the line of sight and,
//                              with "fire", hold the left button while the crosshair is on it; ends
//                              after <ms>, after <kills> of its targets died, when an object of the
//                              "until" class exists or an output line matches "until-log" (the
//                              rest of the line); "watch": new objects of the class are reported
//                              (what the kills dropped); "collect": with no AI in sight, walk (W)
//                              over such pickups within 1500 units; "new": only AI that is not among
//                              the last mark-objects (not a world's placeholder AI); "stick": the
//                              target stays while it lives and is in sight (a crowd: the nearest one
//                              changes every few frames), the targets taken and each kill's server
//                              state are reported (Object.dylib's probe, as log-ai-health); a target
//                              whose hit points stay the same for 5 s is left for 15 s;
//                              "range <units>": fire only while the target is that near
//   show-ai <n> <ms> [<distance> [<turn>]] [new]
//                              hold the n-th living AI (name order, n wraps around) <distance>
//                              (default 110) units in front of the view on the player's floor,
//                              facing the view turned by <turn> degrees, for <ms> (teleported every
//                              frame; freeze the AI first: server-trigger TDMGameControl AIFREEZE 1):
//                              a close-up for the next screenshot (what the bots wear); "new": only
//                              AI that is not among the last mark-objects (spawned since); ends early
//                              when the AI dies
//   goto-object <class> <ms> [<radius>]
//                              turn toward the nearest object of the class and walk (W) until it is
//                              gone (picked up) or within <radius> (default 24; 0: only its removal)
// The bots' locomotion (native_bot_navigation.h), measured from outside:
//   bottrack start <file.csv> [<interval-ms>] [player-only]
//   bottrack stop [<label>]    every interval (default 100 ms) each living CAIObject: position, vertical
//                              and horizontal speed, the gap between its feet and the highest floor
//                              under its box (world geometry and world models); a row per bot (and the
//                              player) to the CSV ($CA_AUTOTEST_OUT); at stop per bot and in total the
//                              share of samples grounded / falling / rising / hanging (in the air and
//                              not descending) and stuck (no 40-unit progress for 3 s while no enemy -
//                              the player, other bots unless "player-only" - is within 150 units)
//   find-ledge [<min> [<max>]] [from <x> <y> <z>]
//                              from the player (or the feet position x y z), a flood fill over the walkable floor for an edge whose
//                              floor ends with one <min>..<max> (default 120..300) below: "ledge-top" on
//                              the high side, "ledge-bottom" below it, 64 units out
//   place player|bot[:<n>] ledge-top|ledge-bottom [<back>]|<x> <y> <z>
//                              (<back>: units back from the edge, away from the drop) the player through a TeleportPoint (CPlayerObj::Teleport tells the
//                              client), a living bot (the n-th, default the nearest to the player) by
//                              its object position
//   find-perch [<min-height> [<max-jump> [<radius> [<drop> [<jumps>]]]]] [soft] [from <x> <y> <z>]
//                              a 0-1 search over the floor from the player's feet (walking free, each jump
//                              up of 30..<max-jump> (default 44) onto room for the body costs one): the
//                              nearest floor that needs <jumps> (default 1) or more jumps, lies
//                              <min-height> (default 80) above the start and is the top of something (a
//                              floor <drop> (default 60) lower two or three cells out): "perch" (its
//                              top), "perch-foot" (before the first jump), "perch-takeoff" (the last
//                              jump's start), for place / walk-to / walk-perch; "soft": none found only
//                              logs and the last perch stays
//                              [gaps]: jumps across a gap too (from an edge to a floor 2..9 cells out, at
//                              most 96 lower and 20 higher, within a running jump's flight, its arc clear);
//                              [to <x> <y> <z>]: the perch is the cell at that feet position (a given spot,
//                              no other test); [dump <file.csv>]: every cell the search reached (with no
//                              perch found: the whole search) with its jumps, gap jumps and parent;
//                              [fall <d>]: the deepest ledge walked off (default 280; 30: climbing only)
//   place ... perch|perch-foot|perch-takeoff|perch-leg <k>   (feet positions of the last find-perch; leg k of its way)
//   place player|bot <x> <y> <z> feet   the point is a feet position (the box put on it)
//   wait-reach <ms> <radius> <dy> [<label>]
//                              a parkour trial: waits until a living bot is within <radius> of the player
//                              on the floor plane standing with its feet within <dy> of his (on his level), or the
//                              player dies (a knife); never fails: logs "reached", "killed" or "not
//                              reached" with how close the bot came, its highest feet and where it ended
//   skip-unless-reached <n>    the next <n> commands only run when the last wait-reach reached
//   wait-alive <ms>            wait until the player is alive (respawned), at most <ms> (no fail)
//   at-spot <x> <y> <z> <radius> <dy> [<label>]   logs whether the player's feet are on the point (no fail)
//   skip-if-on <n>             the next <n> commands are skipped when the last at-spot was on
//   face-point <x> <y> <z> <ms>   turn the view onto the point (no fail)
//   hold-bots on [<x> <y> <z> [feet]] | off   every living bot put back at its position (or the point) every frame
//   log-physics                the player's and the bots' half dims, the world's gravity
//   dump-heights <file.csv> [<cell>] [<x0> <z0> <x1> <z1>]
//                              up to three floors (y, normal y) of every <cell> column of the world box
//   walk-to <x> <y> <z> <ms> [<radius>] [jump <d>] [crouch] [dash] [soft]
//                              the player walks (W, the view turned onto the point; y: feet height) until
//                              within <radius> (default 24) and 40 in height; "jump <d>": space once within
//                              d, "crouch": the duck key held from 0.12 s after the jump to the landing,
//                              "dash": the dash key held; "soft": a timeout only logs
//   walk-perch <ms> [dash] [soft] [from <k>] [release <k>]   the player walks the last find-perch's way onto its perch:
//                              straight legs between its turns, space for each jump on the way; <ms> per
//                              leg; "from <k>": from leg k (negative: from the end; "place player perch-leg
//                              <k-1>" first); "release <k>": hold-bots off as leg k begins (the bot
//                              let go behind the player)
//   expect-near <class> <radius>   wait until a living object of the class is within radius of the player
//   log-client-models [<text>] the client's model objects (or those whose file name contains the
//                              text): file, visible / invisible (FLAG_VISIBLE), player-view
//                              (FLAG_REALLYCLOSE: the weapon and arms in hand), the distance from the
//                              view: what the first-person view draws (nadetoggle_1.txt)
//   expect-client-model <text> visible|invisible [player-view|world [<max-distance>]]
//                              wait until a client model whose file name contains the text is drawn
//                              (or not), optionally only a player-view or only a world model within
//                              max-distance of the view: the thrown grenade in flight
//                              ("HH_THROWING visible world 600")
//   face-open <ms> [<pitch-deg>]
//                              turn the view toward the horizontal direction with the most free room
//                              in front of the player (24 rays through the world, up to 4000 units),
//                              pitched up by <pitch-deg>: where a thrown grenade lands away from the
//                              player (tagweapons_1.txt)
//   quit                       close the window like the user would (WM_SYSCOMMAND SC_CLOSE)
//   quit cmd-q                 press Cmd+Q (the script ends; the client must shut down by itself)
// CShell's UI by its text (game/autotest/ui_text_probe.cpp: UiLib's visible controls, the open drop
// list of a combo box included), so a script does not depend on where a list puts a row:
//   click-text <text>          wait until a visible control shows <text> (whole text, ASCII case
//                              ignored), then click its centre (move, down, up like click): a row of
//                              an open drop list before anything else, else the control drawn last;
//                              a row its list has scrolled out of view is brought in with the wheel
//   log-ui-text [<text>]       print every visible text (or those that are <text>) and its rectangle
//   goto-ai [<distance>] [soft] (development) the player through a TeleportPoint to <distance> (default
//                              250) units from the nearest living AI spawned since the last
//                              mark-objects, on his side of it: walking up to an objective map's AI
//   expect-hurt                wait until the player's health (CShell's CPlayerStats: the HUD's) is
//                              below its maximum: the AI hit him
//   log-health                 print the player's health and its maximum
//   log-ai-health [<n>] [new]  (development) the <n> (default 6) living AI nearest the player with their
//                              server state (game/autotest/ai_probe.cpp in Object.dylib): hit / armor
//                              points, NPC type, AI template, where the last hit struck ("new": only
//                              AI spawned since the last mark-objects), then the player's
// A Fireteam mission run to its end (development: the waves and the end trigger are the world's own):
//   kill-waves <ms> [until-log <regex>]
//                              whenever living AI are on the server, AIALLKILL to the GameControl (as
//                              "server-trigger TDMGameControl AIALLKILL"; at most every 250 ms, each one
//                              reported), until an output line matches the regex (searched after the
//                              previous expect-log match; fails after <ms>, or when the single play
//                              ends otherwise), or for <ms>; R (reload) once a minute keeps the
//                              standing player from the 300 s dummy player kick
// The current screen is reported on every change ("autotest: screen ScreenMain (1)").
// The script already runs during the logo movies before the main loop (RenderMovie): there are no
// frame numbers yet (wait <frames> waits for the main loop), sleep / screenshot / expect-log work.
// The first failing step prints "autotest: FAIL line N: ..." and closes the client; its exit code
// is then EXITVALUE_AUTOTEST_FAIL (101). A script that reaches its end prints "autotest: PASS".
// Relative paths are relative to the directory the client was started from; screenshots go to
// $CA_AUTOTEST_OUT instead when it is set.
#include "bdefs.h"
#include "iltserver.h"
#include "iltmessage.h"
#include "iltcommon.h"
#include "iltphysics.h"
#include "ltobjectcreate.h"
#include "iltbaseclass.h"

#include "clientmgr.h"
#include "consolecommands.h"
#include "concommand.h"
#include "render.h"
#include "window_mac.h"
#include "image_mac.h"
#include "client_app.h"
#include "../../../../game/autotest/ui_text_probe.h"   // click-text: CShell's UI text probe
#include "../../../../game/autotest/ai_probe.h"        // log-ai-health: Object.dylib's character probe

#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <queue>
#include <fstream>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <tuple>
#include <string>
#include <vector>

extern ClientGlob g_ClientGlob;
extern int32 g_CV_MouseSmoothingEnable;   // engine_vars.cpp (rawlook prints it)
extern ConsoleState g_ClientConsoleState;
class CServerMgr;
extern CServerMgr *g_pServerMgr;

// server-cinema: the engine's server interface (the in-process server of a single play)
static ILTServer *g_pAutotestServer = NULL;
define_holder(ILTServer, g_pAutotestServer);

namespace {

// ---- output tee --------------------------------------------------------------------------------------
struct LogTee
{
	int origFd[2] = { -1, -1 };    // the real stdout / stderr
	int pipeRd[2] = { -1, -1 };
	pthread_t thread;
	bool running = false;
	volatile bool done = false;   // the reader saw EOF on both pipes
	std::mutex lock;
	std::vector<std::string> lines;
	std::string partial[2];
};
LogTee g_tee;

void TeeAddBytes(int k, const char *p, size_t n)
{
	std::lock_guard<std::mutex> g(g_tee.lock);
	std::string &part = g_tee.partial[k];
	for (size_t i = 0; i < n; ++i)
	{
		if (p[i] == '\n')
		{
			if (!part.empty() && part.back() == '\r')
				part.pop_back();
			g_tee.lines.push_back(part);
			part.clear();
		}
		else
			part += p[i];
	}
}

void *TeeThread(void *)
{
	struct pollfd fds[2];
	int open = 2;
	for (int k = 0; k < 2; ++k)
	{
		fds[k].fd = g_tee.pipeRd[k];
		fds[k].events = POLLIN;
	}
	char buf[8192];
	while (open > 0)
	{
		if (poll(fds, 2, -1) < 0)
		{
			if (errno == EINTR)
				continue;
			break;
		}
		for (int k = 0; k < 2; ++k)
		{
			if (fds[k].fd < 0 || !(fds[k].revents & (POLLIN | POLLHUP | POLLERR)))
				continue;
			ssize_t n = read(fds[k].fd, buf, sizeof(buf));
			if (n <= 0)
			{
				close(fds[k].fd);
				fds[k].fd = -1;
				--open;
				continue;
			}
			for (ssize_t done = 0; done < n;)
			{
				ssize_t w = write(g_tee.origFd[k], buf + done, (size_t)(n - done));
				if (w <= 0)
					break;
				done += w;
			}
			TeeAddBytes(k, buf, (size_t)n);
		}
	}
	g_tee.done = true;
	return NULL;
}

bool TeeStart()
{
	fflush(stdout);
	fflush(stderr);
	for (int k = 0; k < 2; ++k)
	{
		int fd = k == 0 ? STDOUT_FILENO : STDERR_FILENO;
		int p[2];
		if (pipe(p) != 0)
			return false;
		g_tee.origFd[k] = dup(fd);
		fcntl(g_tee.origFd[k], F_SETFD, FD_CLOEXEC);
		fcntl(p[0], F_SETFD, FD_CLOEXEC);
		dup2(p[1], fd);
		close(p[1]);
		g_tee.pipeRd[k] = p[0];
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	g_tee.running = pthread_create(&g_tee.thread, NULL, TeeThread, NULL) == 0;
	return g_tee.running;
}

void TeeStop()
{
	if (!g_tee.running)
		return;
	fflush(stdout);
	fflush(stderr);
	// the pipes' write ends are fds 1 and 2: putting the real files back closes them (EOF), unless
	// a child process inherited them - then the reader is left behind after 2 s
	dup2(g_tee.origFd[0], STDOUT_FILENO);
	dup2(g_tee.origFd[1], STDERR_FILENO);
	for (int i = 0; i < 200 && !g_tee.done; ++i)
		usleep(10000);
	if (g_tee.done)
		pthread_join(g_tee.thread, NULL);
	else
		pthread_detach(g_tee.thread);
	g_tee.running = false;
}

// ---- CShell's screen manager (exported C++ symbols of CShell.dylib) ---------------------------------
typedef int (*FnGetCurrentScreen)(void *pInterfaceMgr);            // CInterfaceMgr::GetCurrentScreen()
typedef const char *(*FnGetScreenName)(void *pScreenMgr, int id);  // CCBAScreenMgr::GetScreenName (static data)
typedef uint16 (*FnGetScreenIDFromName)(void *pScreenMgr, char *pName);

struct ShellSyms
{
	bool resolved = false;          // CShell.dylib was found and its symbols looked up
	void **ppInterfaceMgr = NULL;   // g_pInterfaceMgr
	FnGetCurrentScreen getCurrentScreen = NULL;
	FnGetScreenName getScreenName = NULL;
	FnGetScreenIDFromName getScreenIDFromName = NULL;
};
ShellSyms g_shell;

// The symbols are only used from the main loop (ltmac_AutotestFrame), while the engine's own
// reference (bm_BindModule) keeps CShell.dylib mapped. dlopen(RTLD_NOLOAD) takes a reference as well;
// it is dropped right away, so CClientMgr::Term's dlclose unloads CShell exactly as in a run without
// -autotest.
bool ResolveShell()
{
	if (g_shell.resolved)
		return g_shell.getCurrentScreen && g_shell.ppInterfaceMgr;
	void *hShell = NULL;
	for (uint32_t i = 0, n = _dyld_image_count(); i < n && !hShell; ++i)
	{
		const char *pName = _dyld_get_image_name(i);
		size_t len = pName ? strlen(pName) : 0;
		if (len >= 13 && strcmp(pName + len - 13, "/CShell.dylib") == 0)
			hShell = dlopen(pName, RTLD_LAZY | RTLD_NOLOAD);
	}
	if (!hShell)
		return false;
	g_shell.ppInterfaceMgr = (void **)dlsym(hShell, "g_pInterfaceMgr");
	g_shell.getScreenName = (FnGetScreenName)dlsym(hShell, "_ZN13CCBAScreenMgr13GetScreenNameE9eScreenID");
	g_shell.getScreenIDFromName = (FnGetScreenIDFromName)dlsym(hShell, "_ZN13CCBAScreenMgr19GetScreenIDFromNameEPc");
	g_shell.getCurrentScreen = (FnGetCurrentScreen)dlsym(hShell, "_ZN13CInterfaceMgr16GetCurrentScreenEv");
	dlclose(hShell);
	g_shell.resolved = true;
	return g_shell.getCurrentScreen && g_shell.ppInterfaceMgr;
}

// click-text / log-ui-text: CShell's UI text probe (game/autotest/ui_text_probe.cpp), looked up like
// the symbols above once CShell.dylib is loaded
void *ShellProbeSymbol(const char *pSymbol)
{
	void *p = NULL;
	for (uint32_t i = 0, n = _dyld_image_count(); i < n && !p; ++i)
	{
		const char *pName = _dyld_get_image_name(i);
		size_t len = pName ? strlen(pName) : 0;
		if (len >= 13 && strcmp(pName + len - 13, "/CShell.dylib") == 0)
			if (void *h = dlopen(pName, RTLD_LAZY | RTLD_NOLOAD))
			{
				p = dlsym(h, pSymbol);
				dlclose(h);
			}
	}
	return p;
}

FnNativeAutotestUIText UITextProbe()
{
	static FnNativeAutotestUIText s_fn = NULL;
	if (!s_fn)
		s_fn = (FnNativeAutotestUIText)ShellProbeSymbol(NATIVE_AUTOTEST_UI_TEXT_SYMBOL);
	return s_fn;
}

// expect-hurt / log-health: the player's health as CShell's HUD has it (same file)
FnNativeAutotestPlayerHealth PlayerHealthProbe()
{
	static FnNativeAutotestPlayerHealth s_fn = NULL;
	if (!s_fn)
		s_fn = (FnNativeAutotestPlayerHealth)ShellProbeSymbol(NATIVE_AUTOTEST_PLAYER_HEALTH_SYMBOL);
	return s_fn;
}

// log-ai-health / aim-ai's target reports: Object.dylib's character probe (game/autotest/ai_probe.cpp),
// looked up like CShell's while the server module is loaded (NULL before a single play). Not kept:
// the server module is unloaded and loaded again between two single plays.
FnNativeAutotestCharacter CharacterProbe()
{
	FnNativeAutotestCharacter s_fn = NULL;
	for (uint32_t i = 0, n = _dyld_image_count(); i < n && !s_fn; ++i)
	{
		const char *pName = _dyld_get_image_name(i);
		size_t len = pName ? strlen(pName) : 0;
		if (len >= 13 && strcmp(pName + len - 13, "/Object.dylib") == 0)
			if (void *h = dlopen(pName, RTLD_LAZY | RTLD_NOLOAD))
			{
				s_fn = (FnNativeAutotestCharacter)dlsym(h, NATIVE_AUTOTEST_CHARACTER_SYMBOL);
				dlclose(h);
			}
	}
	return s_fn;
}

// -1: unknown (no CShell / interface manager yet)
int CurrentScreen()
{
	if (!g_ClientGlob.m_bProcessWindowMessages || !ResolveShell() || !*g_shell.ppInterfaceMgr)
		return -1;
	return g_shell.getCurrentScreen(*g_shell.ppInterfaceMgr);
}

// CInterfaceMgr's game state (GameState, InterfaceMgr.h). Its accessor is inline, so the field's
// offset is read from the exported CInterfaceMgr::GetCurrentScreen, whose first instructions are
// "ldr wN, [x0, #m_eGameState]; cmp wN, #GS_SCREEN" (checked; -1 when the code looks different).
const char *const g_gameStates[] = { "GS_UNDEFINED", "GS_PLAYING", "GS_EXITINGLEVEL", "GS_LOADINGLEVEL",
	"GS_SPLASHSCREEN", "GS_SCREEN", "GS_PAUSED", "GS_DEMOSCREEN", "GS_MOVIE" };

int GameStateOffset()
{
	static int s_off = -2;
	if (s_off != -2 || !ResolveShell())
		return s_off == -2 ? -1 : s_off;
	s_off = -1;
	const uint32_t *p = (const uint32_t *)(void *)g_shell.getCurrentScreen;
	for (int i = 0; i < 6 && s_off < 0; ++i)
		if ((p[i] & 0xFFC003E0u) == 0xB9400000u)   // ldr wT, [x0, #imm12 * 4]
		{
			uint32_t rt = p[i] & 31;
			if (p[i + 1] == (0x7100141Fu | (rt << 5)))   // cmp wT, #5 (GS_SCREEN)
				s_off = (int)((p[i] >> 10) & 0xFFF) * 4;
		}
	return s_off;
}

// -1: unknown
int CurrentGameState()
{
	if (!g_ClientGlob.m_bProcessWindowMessages || !ResolveShell() || !*g_shell.ppInterfaceMgr)
		return -1;
	int off = GameStateOffset();
	return off < 0 ? -1 : *(const int *)((const char *)*g_shell.ppInterfaceMgr + off);
}

std::string GameStateName(int s)
{
	return s >= 0 && s < (int)(sizeof(g_gameStates) / sizeof(g_gameStates[0])) ? g_gameStates[s] : "?";
}

std::string ScreenName(int id)
{
	if (id >= 0 && g_shell.getScreenName)
		if (const char *p = g_shell.getScreenName(NULL, id))
			return p;
	return "?";
}

// eScreenID names (GAME/ClientShellDLL/ClientShellShared/ScreenEnum.h, same conditionals as CShell)
const char *const g_screenIds[] = {
	"NONE", "MAIN", "MULTI", "CHARACTER_SELECT", "HOST", "JOIN_LAN", "WEAPON_SETTING", "LOGIN",
	"SERVER_SELECT", "CHANNEL_SELECT", "CHARACTER_CREATE", "NICKNAME", "SERVER_JOIN", "SERVER_CREATE",
	"WAITING_ROOM", "MAP_LIST", "INVENTORY", "GUNSMITH", "CLAN", "QUEST", "GAME_START", "GAME_END", "RESULT",
	"GAME_OPTION", "MESSENGER", "CHAT",
#if defined(_Ladder)
	"EMPTY",
#endif
	"SCREEN_TEST",
#ifndef _FINAL
	"FXVIEWER", "MODELVIEWER",
#endif
#ifdef _SeasonalRanking
	"RANK",
#endif
	"UNASSIGNED",
};

int ParseScreenId(const std::string &s)
{
	char *pEnd = NULL;
	long n = strtol(s.c_str(), &pEnd, 0);
	if (!s.empty() && pEnd && *pEnd == '\0')
		return (int)n;
	std::string id = s;
	if (id.compare(0, 10, "SCREEN_ID_") == 0)
		id = id.substr(10);
	for (size_t i = 0; i < sizeof(g_screenIds) / sizeof(g_screenIds[0]); ++i)
		if (_stricmp(id.c_str(), g_screenIds[i]) == 0)
			return (int)i;
	if (ResolveShell() && g_shell.getScreenIDFromName)
	{
		std::vector<char> name(s.begin(), s.end());
		name.push_back('\0');
		int r = g_shell.getScreenIDFromName(NULL, &name[0]);
		if (r >= 0 && r < (int)(sizeof(g_screenIds) / sizeof(g_screenIds[0])) - 1)
			return r;
	}
	return -1;
}

// ---- keys --------------------------------------------------------------------------------------------
#define MOD_SHIFT_   (1ul << 17)
#define MOD_CONTROL_ (1ul << 18)
#define MOD_OPTION_  (1ul << 19)
#define MOD_COMMAND_ (1ul << 20)

struct KeyName { const char *name; int code; unsigned long mod; };
const KeyName g_keys[] = {
	{ "a", 0x00 }, { "s", 0x01 }, { "d", 0x02 }, { "f", 0x03 }, { "h", 0x04 }, { "g", 0x05 }, { "z", 0x06 },
	{ "x", 0x07 }, { "c", 0x08 }, { "v", 0x09 }, { "b", 0x0B }, { "q", 0x0C }, { "w", 0x0D }, { "e", 0x0E },
	{ "r", 0x0F }, { "y", 0x10 }, { "t", 0x11 }, { "1", 0x12 }, { "2", 0x13 }, { "3", 0x14 }, { "4", 0x15 },
	{ "6", 0x16 }, { "5", 0x17 }, { "equal", 0x18 }, { "9", 0x19 }, { "7", 0x1A }, { "minus", 0x1B },
	{ "8", 0x1C }, { "0", 0x1D }, { "rbracket", 0x1E }, { "o", 0x1F }, { "u", 0x20 }, { "lbracket", 0x21 },
	{ "i", 0x22 }, { "p", 0x23 }, { "return", 0x24 }, { "l", 0x25 }, { "j", 0x26 }, { "quote", 0x27 },
	{ "k", 0x28 }, { "semicolon", 0x29 }, { "backslash", 0x2A }, { "comma", 0x2B }, { "slash", 0x2C },
	{ "n", 0x2D }, { "m", 0x2E }, { "period", 0x2F }, { "tab", 0x30 }, { "space", 0x31 }, { "grave", 0x32 },
	{ "backspace", 0x33 }, { "escape", 0x35 }, { "esc", 0x35 }, { "cmd", 0x37, MOD_COMMAND_ },
	{ "shift", 0x38, MOD_SHIFT_ }, { "capslock", 0x39 }, { "alt", 0x3A, MOD_OPTION_ },
	{ "ctrl", 0x3B, MOD_CONTROL_ }, { "rshift", 0x3C, MOD_SHIFT_ }, { "ralt", 0x3D, MOD_OPTION_ },
	{ "rctrl", 0x3E, MOD_CONTROL_ }, { "enter", 0x4C }, { "f5", 0x60 }, { "f6", 0x61 }, { "f7", 0x62 },
	{ "f3", 0x63 }, { "f8", 0x64 }, { "f9", 0x65 }, { "f11", 0x67 }, { "f13", 0x69 }, { "f14", 0x6B },
	{ "f10", 0x6D }, { "f12", 0x6F }, { "f15", 0x71 }, { "home", 0x73 }, { "pageup", 0x74 },
	{ "delete", 0x75 }, { "f4", 0x76 }, { "end", 0x77 }, { "f2", 0x78 }, { "pagedown", 0x79 }, { "f1", 0x7A },
	{ "left", 0x7B }, { "right", 0x7C }, { "down", 0x7D }, { "up", 0x7E },
};

const KeyName *FindKey(const std::string &name)
{
	for (size_t i = 0; i < sizeof(g_keys) / sizeof(g_keys[0]); ++i)
		if (_stricmp(name.c_str(), g_keys[i].name) == 0)
			return &g_keys[i];
	return NULL;
}

// US layout: character -> key code (+ shift); -1 if there is no key for it
int CharKey(char c, bool *pShift)
{
	static const char *const kPlain = "`1234567890-=qwertyuiop[]\\asdfghjkl;'zxcvbnm,./ ";
	static const char *const kShift = "~!@#$%^&*()_+QWERTYUIOP{}|ASDFGHJKL:\"ZXCVBNM<>? ";
	static const int kCodes[] = { 0x32, 0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1A, 0x1C, 0x19, 0x1D, 0x1B, 0x18,
		0x0C, 0x0D, 0x0E, 0x0F, 0x11, 0x10, 0x20, 0x22, 0x1F, 0x23, 0x21, 0x1E, 0x2A, 0x00, 0x01, 0x02, 0x03,
		0x05, 0x04, 0x26, 0x28, 0x25, 0x29, 0x27, 0x06, 0x07, 0x08, 0x09, 0x0B, 0x2D, 0x2E, 0x2B, 0x2F, 0x2C,
		0x31 };
	if (const char *p = strchr(kPlain, c))
	{
		*pShift = false;
		return kCodes[p - kPlain];
	}
	if (const char *p = strchr(kShift, c))
	{
		*pShift = true;
		return kCodes[p - kShift];
	}
	return -1;
}

// ---- script ------------------------------------------------------------------------------------------
struct Cmd
{
	int line;
	std::string op;
	std::vector<std::string> args;
	std::string rest;   // the text after the command word (expect-log, type, log)
};

// a screenshot kept in memory for expect-diff / expect-color (tightly packed BGRA)
struct Shot
{
	int w = 0, h = 0;
	std::vector<unsigned char> bgra;
};

struct State
{
	bool active = false;
	bool finished = false;
	bool failed = false;
	bool quitRequested = false;
	std::string baseDir;   // where the client was started (relative paths)
	std::vector<Cmd> cmds;
	size_t pc = 0;
	int step = 0;                     // step inside a multi-frame command
	unsigned waitUntilFrame = 0;
	std::chrono::steady_clock::time_point deadline;
	bool deadlineSet = false;
	unsigned timeoutMs = 30000;
	int diffThreshold = 32;           // expect-diff: largest channel difference that is no change
	size_t logCursor = 0;             // expect-log searches lines [logCursor, ...)
	unsigned long heldMods = 0;       // modifiers held by "key shift down" etc.
	int lastScreen = -2;
	int lastState = -2;
	std::set<HOBJECT> marked;                 // mark-objects
	unsigned nFrame = 0;
	std::set<std::string> keepShots;          // screenshot names an expect-diff / expect-color uses
	std::map<std::string, Shot> shots;
	HOBJECT showBack = NULL;                  // show-ai: the AI to put back after the next command
	LTVector showBackPos;
	LTRotation showBackRot;
};
State g_at;

// rawlook: per-frame raw counts injected and the axis offsets read back
struct RawLook
{
	std::vector<int> counts;      // counts (x) injected at step i
	std::vector<float> offsets;   // x offset the game read in the frame after step i
	std::vector<float> offsetsY;
	int frames = 0, maxReports = 1;
	double dx = 0, dy = 0;
};
RawLook g_raw;

std::string Resolve(const std::string &p)
{
	if (p.empty() || p[0] == '/')
		return p;
	return g_at.baseDir + "/" + p;
}

// output files (screenshots): $CA_AUTOTEST_OUT if set, else like Resolve
std::string ResolveOut(const std::string &p)
{
	const char *pOut = getenv("CA_AUTOTEST_OUT");
	if (p.empty() || p[0] == '/' || !pOut || !*pOut)
		return Resolve(p);
	return std::string(pOut) + "/" + p;
}

void Say(const char *pFmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(buf, sizeof(buf), pFmt, ap);
	va_end(ap);
	printf("autotest: %s\n", buf);
	fflush(stdout);
}

void Fail(const Cmd &c, const char *pFmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(buf, sizeof(buf), pFmt, ap);
	va_end(ap);
	Say("FAIL line %d (%s): %s", c.line, c.op.c_str(), buf);
	g_at.failed = true;
	g_at.finished = true;
	g_at.quitRequested = true;
}

bool LoadScript(const char *pPath)
{
	std::ifstream in(Resolve(pPath).c_str());
	if (!in)
		return false;
	std::string line;
	int n = 0;
	while (std::getline(in, line))
	{
		++n;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		size_t b = line.find_first_not_of(" \t");
		if (b == std::string::npos || line[b] == '#')
			continue;
		Cmd c;
		c.line = n;
		size_t e = line.find_first_of(" \t", b);
		c.op = line.substr(b, e == std::string::npos ? std::string::npos : e - b);
		if (e != std::string::npos)
		{
			size_t r = line.find_first_not_of(" \t", e);
			if (r != std::string::npos)
				c.rest = line.substr(r);
		}
		for (size_t p = 0; p < c.rest.size();)
		{
			size_t s = c.rest.find_first_not_of(" \t", p);
			if (s == std::string::npos)
				break;
			size_t t = c.rest.find_first_of(" \t", s);
			c.args.push_back(c.rest.substr(s, t == std::string::npos ? std::string::npos : t - s));
			p = t == std::string::npos ? c.rest.size() : t;
		}
		g_at.cmds.push_back(c);
	}
	// the screenshots the image checks compare stay in memory (no PNG decoding)
	for (const Cmd &c : g_at.cmds)
	{
		if (c.op == "expect-diff" && c.args.size() >= 2)
		{
			g_at.keepShots.insert(c.args[0]);
			g_at.keepShots.insert(c.args[1]);
		}
		else if (c.op == "expect-color" && !c.args.empty())
			g_at.keepShots.insert(c.args[0]);
	}
	return true;
}

void ClientToContent(int x, int y, double *cx, double *cy)
{
	void *hWnd = g_ClientGlob.m_hMainWnd;
	double ox, oy, w = 0, h = 0;
	int lw = 0, lh = 0;
	ltmac_GetContentRect(hWnd, &ox, &oy, &w, &h);
	ltmac_GetWindowLogicalSize(hWnd, &lw, &lh);
	*cx = lw > 0 ? x * w / lw : x;
	*cy = lh > 0 ? y * h / lh : y;
}

int ButtonArg(const Cmd &c, size_t i)
{
	if (c.args.size() <= i)
		return 0;
	const std::string &b = c.args[i];
	return b == "right" ? 1 : b == "middle" ? 2 : 0;
}

// back buffer -> PNG; with pKeep, also a tightly packed BGRA copy for the image checks
bool SaveBackBuffer(const std::string &path, Shot *pKeep)
{
	if (!r_GetRenderStruct() || !r_GetRenderStruct()->m_bInitted)
		return false;
	IDirect3DDevice9 *pDev = r_GetRenderStruct()->GetD3DDevice();
	if (!pDev)
		return false;
	IDirect3DSurface9 *pBB = NULL, *pSys = NULL;
	if (FAILED(pDev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &pBB)) || !pBB)
		return false;
	D3DSURFACE_DESC desc;
	pBB->GetDesc(&desc);
	bool bOk = false;
	if (SUCCEEDED(pDev->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &pSys, NULL)) &&
		SUCCEEDED(pDev->GetRenderTargetData(pBB, pSys)))
	{
		D3DLOCKED_RECT lr;
		if (SUCCEEDED(pSys->LockRect(&lr, NULL, D3DLOCK_READONLY)))
		{
			bOk = ltmac_WritePNG(path.c_str(), lr.pBits, (int)desc.Width, (int)desc.Height, (int)lr.Pitch, 0) != 0;
			if (bOk && pKeep)
			{
				pKeep->w = (int)desc.Width;
				pKeep->h = (int)desc.Height;
				pKeep->bgra.resize((size_t)desc.Width * desc.Height * 4);
				for (UINT y = 0; y < desc.Height; ++y)
					memcpy(&pKeep->bgra[(size_t)y * desc.Width * 4], (const unsigned char *)lr.pBits + (size_t)y * lr.Pitch,
						(size_t)desc.Width * 4);
			}
			pSys->UnlockRect();
		}
	}
	if (pSys)
		pSys->Release();
	pBB->Release();
	return bOk;
}

bool TimedOut()
{
	if (!g_at.deadlineSet)
	{
		g_at.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(g_at.timeoutMs);
		g_at.deadlineSet = true;
	}
	return std::chrono::steady_clock::now() > g_at.deadline;
}

// ---- the game world (expect-objects / aim-ai / goto-object) -------------------------------------------
// Read from the in-process server (ILTServer: object list, classes, positions, the AI's alive flag)
// and the client's view camera; the player is driven only through the input path (look deltas,
// the left button, W), so the game sees what a player would do.
const uint32 kUsrFlgAlive = 1u << 25;   // USRFLG_ALIVE (GAME/Shared/ClientServerShared.h)
const float kPi = 3.14159265358979f;

HCLASS ServerClass(const char *pName)
{
	return g_pAutotestServer ? g_pAutotestServer->GetClass(pName) : NULL;
}

// every server object (active and inactive) that is a kind of hClass
void ServerObjects(HCLASS hClass, std::vector<HOBJECT> *pOut)
{
	pOut->clear();
	if (!g_pAutotestServer || !hClass)
		return;
	for (int pass = 0; pass < 2; ++pass)
		for (HOBJECT h = pass ? g_pAutotestServer->GetNextInactiveObject(NULL) : g_pAutotestServer->GetNextObject(NULL); h;
			 h = pass ? g_pAutotestServer->GetNextInactiveObject(h) : g_pAutotestServer->GetNextObject(h))
			if (g_pAutotestServer->IsKindOf(g_pAutotestServer->GetObjectClass(h), hClass))
				pOut->push_back(h);
}

// "Class" or "Class@text": the objects of the class; with "@text" only the models whose file name
// contains the text (any case): RechagableItem@AMMO is an ammo drop, RechagableItem@MEDIC a medikit
HCLASS SpecClass(const std::string &spec)
{
	return ServerClass(spec.substr(0, spec.find('@')).c_str());
}

void SpecObjects(const std::string &spec, std::vector<HOBJECT> *pOut)
{
	ServerObjects(SpecClass(spec), pOut);
	size_t at = spec.find('@');
	if (at == std::string::npos)
		return;
	std::string want = spec.substr(at + 1);
	std::transform(want.begin(), want.end(), want.begin(), ::toupper);
	std::vector<HOBJECT> v;
	for (HOBJECT h : *pOut)
	{
		char model[256] = "", skin[256] = "";
		uint32 type = OT_NORMAL;
		g_pAutotestServer->Common()->GetObjectType(h, &type);
		if (type == OT_MODEL)
			g_pAutotestServer->GetModelFilenames(h, model, sizeof(model), skin, sizeof(skin));
		std::string m = model;
		std::transform(m.begin(), m.end(), m.begin(), ::toupper);
		if (m.find(want) != std::string::npos)
			v.push_back(h);
	}
	pOut->swap(v);
}

bool ServerObjectExists(HOBJECT hObj, HCLASS hClass)
{
	std::vector<HOBJECT> v;
	ServerObjects(hClass, &v);
	return std::find(v.begin(), v.end(), hObj) != v.end();
}

// an object's identity across handle reuse: the handle and the object's name ("noname169")
std::string ObjectKey(HOBJECT h)
{
	char name[64] = "";
	g_pAutotestServer->GetObjectName(h, name, sizeof(name));
	char key[96];
	snprintf(key, sizeof(key), "%p:%s", (void *)h, name);
	return key;
}

bool IsAlive(HOBJECT h)
{
	uint32 flags = 0;
	return g_pAutotestServer->Common()->GetObjectFlags(h, OFT_User, flags) == LT_OK && (flags & kUsrFlgAlive);
}

std::string ServerClassName(HOBJECT h)
{
	char name[128] = "?";
	g_pAutotestServer->GetClassName(g_pAutotestServer->GetObjectClass(h), name, sizeof(name));
	return name;
}

// the local player's server object (the single play has one)
HOBJECT ServerPlayer()
{
	std::vector<HOBJECT> v;
	ServerObjects(ServerClass("CPlayerObj"), &v);
	return v.empty() ? NULL : v[0];
}

// the client's view: the camera object closest to the player (CShell's player camera, at his eyes)
CameraInstance *ViewCamera()
{
	if (!g_pClientMgr)
		return NULL;
	LTVector vPlayer;
	HOBJECT hPlayer = ServerPlayer();
	if (!hPlayer || g_pAutotestServer->GetObjectPos(hPlayer, &vPlayer) != LT_OK)
		return NULL;
	CameraInstance *pBest = NULL;
	float best = 1e30f;
	LTLink *pHead = &g_pClientMgr->m_ObjectMgr.m_ObjectLists[OT_CAMERA].m_Head;
	for (LTLink *pCur = pHead->m_pNext; pCur != pHead; pCur = pCur->m_pNext)
	{
		CameraInstance *pCam = (CameraInstance *)pCur->m_pData;
		float d = (pCam->GetPos() - vPlayer).Mag();
		if (d < best)
		{
			best = d;
			pBest = pCam;
		}
	}
	return best < 300.0f ? pBest : NULL;
}

// yaw (0 = +z, growing to the right / +x) and pitch (up positive) of a direction
void DirAngles(const LTVector &v, float *pYaw, float *pPitch)
{
	float h = sqrtf(v.x * v.x + v.z * v.z);
	*pYaw = atan2f(v.x, v.z);
	*pPitch = atan2f(v.y, h);
}

float WrapAngle(float a)
{
	while (a > kPi)
		a -= 2 * kPi;
	while (a < -kPi)
		a += 2 * kPi;
	return a;
}

// line of sight through the world geometry (objects ignored)
bool WorldClear(const LTVector &from, const LTVector &to)
{
	IntersectQuery q;
	IntersectInfo info;
	q.m_From = from;
	q.m_To = to;
	q.m_Flags = IGNORE_NONSOLID;
	return !g_pAutotestServer->IntersectSegment(&q, &info);
}

// ---- bottrack / find-ledge / place: the bots' locomotion, measured from outside ---------------------
// Read from the server like the commands above: positions, dims, and vertical probes through the
// world geometry and world models (not through characters).
bool WorldGeomFilter(HOBJECT h, void *)
{
	if (g_pAutotestServer->Physics()->IsWorldObject(h) == LT_YES)
		return true;
	uint32 type = OT_NORMAL;
	return g_pAutotestServer->Common()->GetObjectType(h, &type) == LT_OK && type == OT_WORLDMODEL;
}

// the first surface of the vertical segment from (x, top, z) down to (x, bottom, z)
bool FloorAt(float x, float z, float top, float bottom, float *pY, float *pNormalY = NULL)
{
	IntersectQuery q;
	IntersectInfo info;
	q.m_From = LTVector(x, top, z);
	q.m_To = LTVector(x, bottom, z);
	q.m_Flags = INTERSECT_OBJECTS | IGNORE_NONSOLID;
	q.m_FilterFn = WorldGeomFilter;
	if (!g_pAutotestServer->IntersectSegment(&q, &info))
		return false;
	*pY = info.m_Point.y;
	if (pNormalY)
		*pNormalY = info.m_Plane.m_Normal.y;
	return true;
}

// the gap between a body's feet and the highest floor under its box (center and four corners, from 30
// above the feet: a box resting on an edge or a stair stands)
float FeetGap(const LTVector &pos, const LTVector &dims)
{
	const float feet = pos.y - dims.y, r = dims.x * 0.8f;
	const float off[5][2] = { { 0, 0 }, { r, r }, { -r, r }, { r, -r }, { -r, -r } };
	float best = -1e30f, y;
	for (const auto &o : off)
		if (FloorAt(pos.x + o[0], pos.z + o[1], feet + 30.0f, feet - 6000.0f, &y) && y > best)
			best = y;
	return best > -1e29f ? feet - best : 1e9f;
}

struct TrackSample
{
	double t;
	LTVector pos;
};
struct TrackBot
{
	std::string name;
	double first = -1, last = 0;
	int samples = 0, grounded = 0, falling = 0, rising = 0, hanging = 0;
	int hangRun = 0, maxHangRun = 0;
	int stuck = 0, stuckNoLos = 0, episodes = 0;
	bool inStuck = false;
	double stuckSince = 0, longestStuck = 0;
	double walked = 0;
	float minY = 1e30f, maxY = -1e30f;
	LTVector lastPos;
	double lastT = -1;
	std::vector<TrackSample> hist;
};
struct BotTrack
{
	bool on = false;
	FILE *csv = NULL;
	double interval = 0.1;
	bool playerOnly = false;
	std::chrono::steady_clock::time_point start, next;
	std::map<std::string, TrackBot> bots;
	std::vector<std::string> order;
};
BotTrack g_track;

double TrackNow()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_track.start).count();
}

// (native port) how far a body's box is inside the world: rays from 60 units out to its centre (8 ways, at
// 35 above the feet - over a stair step the box climbs -, waist and chest height); a surface met nearer
// the centre than the box's half width is inside
// the box (the player's box could not be there). The depth of the deepest one (0: clear).
float BoxOverlap(const LTVector &pos, const LTVector &dims)
{
	const float feet = pos.y - dims.y;
	const float heights[3] = { 35.0f, dims.y, dims.y * 1.7f };
	float worst = 0.0f;
	for (float h : heights)
		for (int k = 0; k < 8; ++k)
		{
			const float a = k * 0.7853982f;
			const LTVector c(pos.x, feet + h, pos.z), out(c.x + cosf(a) * 60.0f, c.y, c.z + sinf(a) * 60.0f);
			IntersectQuery q;
			IntersectInfo info;
			q.m_From = out;
			q.m_To = c;
			q.m_Flags = INTERSECT_OBJECTS | IGNORE_NONSOLID;
			q.m_FilterFn = WorldGeomFilter;
			if (!g_pAutotestServer->IntersectSegment(&q, &info))
				continue;
			const float dx = info.m_Point.x - c.x, dz = info.m_Point.z - c.z;
			const float d = sqrtf(dx * dx + dz * dz);
			if (d < dims.x - 1.0f)
				worst = std::max(worst, dims.x - d);
		}
	return worst;
}

// every <interval> while "bottrack start" runs: each living AI's position, vertical speed and the gap
// under its feet; classified grounded (gap <= 8), falling (descending faster than 40/s), rising, or
// hanging (in the air and not descending: the defect); stuck = no 40-unit progress for 3 s while no
// enemy is within 150 (and, separately, while none is in sight either)
void BotTrackSample()
{
	if (!g_track.on || !g_pAutotestServer || !g_pServerMgr || !g_pAutotestServer->GetNextObject || CurrentGameState() != 1)
		return;
	const auto now = std::chrono::steady_clock::now();
	if (now < g_track.next)
		return;
	g_track.next = now + std::chrono::microseconds((long)(g_track.interval * 1e6));
	const double t = TrackNow();
	std::vector<HOBJECT> ais;
	ServerObjects(ServerClass("CAIObject"), &ais);
	struct Ch
	{
		HOBJECT h;
		LTVector pos, dims;
		bool player;
	};
	std::vector<Ch> chars;
	for (HOBJECT h : ais)
		if (IsAlive(h))
		{
			Ch c = { h, LTVector(0, 0, 0), LTVector(0, 0, 0), false };
			g_pAutotestServer->GetObjectPos(h, &c.pos);
			g_pAutotestServer->Physics()->GetObjectDims(h, &c.dims);
			chars.push_back(c);
		}
	if (HOBJECT hPlayer = ServerPlayer())
	{
		Ch c = { hPlayer, LTVector(0, 0, 0), LTVector(0, 0, 0), true };
		g_pAutotestServer->GetObjectPos(hPlayer, &c.pos);
		g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &c.dims);
		if (IsAlive(hPlayer))
			chars.push_back(c);
		// the player's vertical and horizontal speed between samples and his box height (a crouch in
		// the air shrinks the box around its centre: the feet come up)
		static LTVector s_lastPlayer;
		static double s_lastPlayerT = -1;
		float pvy = 0, pvh = 0;
		if (s_lastPlayerT >= 0 && t > s_lastPlayerT && t - s_lastPlayerT < 1.0)
		{
			const double dt = t - s_lastPlayerT;
			pvy = (float)((c.pos.y - s_lastPlayer.y) / dt);
			const float dx = c.pos.x - s_lastPlayer.x, dz = c.pos.z - s_lastPlayer.z;
			pvh = (float)(sqrtf(dx * dx + dz * dz) / dt);
		}
		s_lastPlayer = c.pos;
		s_lastPlayerT = t;
		// the client's own view height (the local player moves on the client; the server's copy of
		// his position comes in steps)
		CameraInstance *pCam = ViewCamera();
		if (g_track.csv) {
            NativeAutotestPlayerMotion motion = {};
            if (auto probe = (FnNativeAutotestPlayerMotion)ShellProbeSymbol(NATIVE_AUTOTEST_PLAYER_MOTION_SYMBOL)) probe(&motion);
			fprintf(g_track.csv, "%.2f,player,%.1f,%.1f,%.1f,%.0f,%.0f,%.1f,%s%.1f,,,,%.1f,%.2f,%.2f,%.2f,%.6f,%.1f\n", t, c.pos.x, c.pos.y, c.pos.z, pvy, pvh,
				FeetGap(c.pos, c.dims), pCam ? "cam " : "", pCam ? pCam->GetPos().y : 0.0f, c.dims.y,
                motion.maxSpeed, motion.stamina, motion.velocity, motion.frameTime, BoxOverlap(c.pos, c.dims));
        }
	}
	for (const Ch &c : chars)
	{
		if (c.player)
			continue;
		const std::string key = ObjectKey(c.h);
		auto it = g_track.bots.find(key);
		if (it == g_track.bots.end())
		{
			it = g_track.bots.insert(std::make_pair(key, TrackBot())).first;
			char name[64] = "";
			g_pAutotestServer->GetObjectName(c.h, name, sizeof(name));
			it->second.name = name;
			g_track.order.push_back(key);
		}
		TrackBot &b = it->second;
		const float gap = FeetGap(c.pos, c.dims);
		float vy = 0, vh = 0;
		const bool bHaveV = b.lastT >= 0 && t - b.lastT < 1.0 && t > b.lastT;
		if (bHaveV)
		{
			const double dt = t - b.lastT;
			vy = (float)((c.pos.y - b.lastPos.y) / dt);
			const float dx = c.pos.x - b.lastPos.x, dz = c.pos.z - b.lastPos.z;
			vh = (float)(sqrtf(dx * dx + dz * dz) / dt);
			if (vh * dt < 400)
				b.walked += vh * dt;
		}
		if (b.first < 0)
			b.first = t;
		b.last = t;
		b.minY = std::min(b.minY, c.pos.y);
		b.maxY = std::max(b.maxY, c.pos.y);
		const char *state = "-";
		if (bHaveV)
		{
			++b.samples;
			if (gap <= 8.0f)
			{
				++b.grounded;
				state = "ground";
			}
			else if (vy < -40.0f)
			{
				++b.falling;
				state = "fall";
			}
			else if (vy > 40.0f)
			{
				++b.rising;
				state = "rise";
			}
			else
			{
				++b.hanging;
				state = "HANG";
			}
			b.hangRun = !strcmp(state, "HANG") ? b.hangRun + 1 : 0;
			b.maxHangRun = std::max(b.maxHangRun, b.hangRun);
		}
		// progress over the last 3 s
		b.hist.push_back({ t, c.pos });
		while (!b.hist.empty() && t - b.hist.front().t > 3.05)
			b.hist.erase(b.hist.begin());
		bool stationary = !b.hist.empty() && t - b.hist.front().t >= 2.9;
		for (const TrackSample &s : b.hist)
			if ((s.pos - c.pos).Mag() > 40.0f)
				stationary = false;
		float nearest = 1e30f;
		bool los = false;
		const LTVector eye = c.pos + LTVector(0, c.dims.y * 0.7f, 0);
		for (const Ch &o : chars)
		{
			if (o.h == c.h || (g_track.playerOnly && !o.player))
				continue;
			nearest = std::min(nearest, (o.pos - c.pos).Mag());
			if (!los && WorldClear(eye, o.pos + LTVector(0, o.dims.y * 0.7f, 0)))
				los = true;
		}
		const bool stuck = stationary && nearest > 150.0f;
		if (stuck)
		{
			++b.stuck;
			if (!los)
				++b.stuckNoLos;
			if (!b.inStuck)
			{
				b.inStuck = true;
				++b.episodes;
				b.stuckSince = b.hist.front().t;
			}
			b.longestStuck = std::max(b.longestStuck, t - b.stuckSince);
		}
		else
			b.inStuck = false;
		b.lastPos = c.pos;
		b.lastT = t;
		if (g_track.csv)
			fprintf(g_track.csv, "%.2f,%s,%.1f,%.1f,%.1f,%.0f,%.0f,%.1f,%s,%.0f,%d,%d,%.1f,,,,,%.1f\n", t, b.name.c_str(), c.pos.x, c.pos.y,
				c.pos.z, vy, vh, gap > 1e8f ? -1.0f : gap, state, nearest > 1e29f ? -1.0f : nearest, los ? 1 : 0, stuck ? 1 : 0,
				c.dims.y, BoxOverlap(c.pos, c.dims));
	}
}

void BotTrackReport(const char *pLabel)
{
	int n = 0, samples = 0, grounded = 0, falling = 0, rising = 0, hanging = 0, stuck = 0, stuckNoLos = 0, episodes = 0;
	double longest = 0;
	for (const std::string &key : g_track.order)
	{
		const TrackBot &b = g_track.bots[key];
		if (b.samples < 5)
			continue;
		const double s = b.samples;
		Say("bottrack %s: %s alive %.1f s: grounded %.1f%%, falling %.1f%%, rising %.1f%%, hanging %.1f%% (longest %.1f s), "
			"stuck>3s %.1f%% (%d episode(s), longest %.1f s; %.1f%% with no enemy in sight), walked %.0f, y %.0f..%.0f",
			pLabel, b.name.c_str(), b.last - b.first, 100 * b.grounded / s, 100 * b.falling / s, 100 * b.rising / s,
			100 * b.hanging / s, b.maxHangRun * g_track.interval, 100 * b.stuck / s, b.episodes, b.longestStuck,
			100 * b.stuckNoLos / s, b.walked, b.minY, b.maxY);
		++n;
		samples += b.samples;
		grounded += b.grounded;
		falling += b.falling;
		rising += b.rising;
		hanging += b.hanging;
		stuck += b.stuck;
		stuckNoLos += b.stuckNoLos;
		episodes += b.episodes;
		longest = std::max(longest, b.longestStuck);
	}
	const double s = samples ? samples : 1;
	Say("bottrack %s: total %d bot(s), %d samples (%.1f bot-seconds): grounded %.1f%%, falling %.1f%%, rising %.1f%%, "
		"hanging %.2f%%, stuck>3s %.2f%% (%d episode(s), longest %.1f s; %.2f%% with no enemy in sight)",
		pLabel, n, samples, samples * g_track.interval, 100 * grounded / s, 100 * falling / s, 100 * rising / s,
		100 * hanging / s, 100 * stuck / s, episodes, longest, 100 * stuckNoLos / s);
}

// find-ledge: a flood fill over the walkable floor around the player (32-unit grid, steps up to 36,
// down to 60) for an edge whose far side has no floor within 60 below but one <min>..<max> below with
// room to stand (and 128 units of floor behind the edge on the high side): "top" is on the edge's
// high side, "bottom" below it, 64 out from the edge
struct Ledge
{
	bool found = false;
	LTVector top, bottom;
	LTVector out;   // from the high side over the edge (flat, unit)
	float drop = 0;
};
Ledge g_ledge;

bool FindLedge(const LTVector &start, const LTVector &dims, float minDrop, float maxDrop, Ledge *pOut)
{
	const float g = 32.0f;
	struct C
	{
		float x, z, feet;
	};
	std::vector<C> queue;
	std::set<std::tuple<int, int, int>> seen;
	float y0;
	const float feet0 = FloorAt(start.x, start.z, start.y, start.y - dims.y - 200, &y0) ? y0 : start.y - dims.y;
	queue.push_back({ start.x, start.z, feet0 });
	seen.insert(std::make_tuple((int)lrintf(start.x / g), (int)lrintf(start.z / g), (int)lrintf(feet0 / 16)));
	const int dx[4] = { 1, 0, -1, 0 }, dz[4] = { 0, 1, 0, -1 };
	for (size_t i = 0; i < queue.size() && queue.size() < 40000; ++i)
	{
		const C c = queue[i];
		for (int d = 0; d < 4; ++d)
		{
			const float nx = c.x + dx[d] * g, nz = c.z + dz[d] * g;
			// at the high level: open at the knees and at the head
			if (!WorldClear(LTVector(c.x, c.feet + 40, c.z), LTVector(nx, c.feet + 40, nz)) ||
				!WorldClear(LTVector(c.x, c.feet + dims.y * 2 - 10, c.z), LTVector(nx, c.feet + dims.y * 2 - 10, nz)))
				continue;
			float y, ny;
			if (FloorAt(nx, nz, c.feet + 36, c.feet - 60, &y, &ny))
			{
				if (ny < 0.7f)
					continue;
				auto key = std::make_tuple((int)lrintf(nx / g), (int)lrintf(nz / g), (int)lrintf(y / 16));
				if (seen.insert(key).second)
					queue.push_back({ nx, nz, y });
				continue;
			}
			// an edge: the floor below, and room on it (two more cells out at that height)
			const float ox = nx + dx[d] * 64, oz = nz + dz[d] * 64;
			float y1, y2, n1, n2;
			if (!FloorAt(nx, nz, c.feet + 36, c.feet - maxDrop, &y, &ny) || ny < 0.7f || c.feet - y < minDrop)
				continue;
			// room on the high side: 128 units back from the edge at the same height, open at the knees
			bool bRoom = true;
			for (int k = 1; k <= 4 && bRoom; ++k)
			{
				const float bx = c.x - dx[d] * g * k, bz = c.z - dz[d] * g * k;
				float by;
				bRoom = WorldClear(LTVector(bx + dx[d] * g, c.feet + 40, bz + dz[d] * g), LTVector(bx, c.feet + 40, bz)) &&
					WorldClear(LTVector(bx, c.feet + 40, bz), LTVector(bx, c.feet + dims.y * 2 - 10, bz)) &&
					FloorAt(bx, bz, c.feet + 36, c.feet - 30, &by) && fabsf(by - c.feet) < 20;
			}
			if (!bRoom)
				continue;
			if (!WorldClear(LTVector(nx, c.feet + 40, nz), LTVector(ox, c.feet + 40, oz)) ||
				!FloorAt(ox, oz, c.feet + 36, c.feet - maxDrop - 40, &y1, &n1) || fabsf(y1 - y) > 20 || n1 < 0.7f ||
				!FloorAt(ox + dx[d] * 64, oz + dz[d] * 64, c.feet + 36, c.feet - maxDrop - 40, &y2, &n2) || fabsf(y2 - y) > 20)
				continue;
			pOut->found = true;
			pOut->top = LTVector(c.x - dx[d] * 24, c.feet, c.z - dz[d] * 24);   // feet positions
			pOut->bottom = LTVector(ox, y1, oz);
			pOut->drop = c.feet - y;
			pOut->out = LTVector((float)dx[d], 0, (float)dz[d]);
			return true;
		}
	}
	return false;
}

// ---- hold-bots / dump-heights / find-perch / walk-to: climbing and following, measured from outside -
// a segment through the world geometry and world models (what a body collides with)
bool GeomClear(const LTVector &from, const LTVector &to)
{
	IntersectQuery q;
	IntersectInfo info;
	q.m_From = from;
	q.m_To = to;
	q.m_Flags = INTERSECT_OBJECTS | IGNORE_NONSOLID;
	q.m_FilterFn = WorldGeomFilter;
	return !g_pAutotestServer->IntersectSegment(&q, &info);
}

// hold-bots: living bots put back at a position every frame (by ObjectKey: handles are reused)
std::map<std::string, LTVector> g_held;
void HoldBotsFrame()
{
	if (g_held.empty() || !g_pAutotestServer || !g_pServerMgr || !g_pAutotestServer->GetNextObject)
		return;
	std::vector<HOBJECT> v;
	ServerObjects(ServerClass("CAIObject"), &v);
	for (HOBJECT h : v)
	{
		if (!IsAlive(h))
			continue;
		auto it = g_held.find(ObjectKey(h));
		if (it != g_held.end())
			g_pAutotestServer->SetObjectPos(h, &it->second);
	}
}

// find-perch: a 0-1 breadth-first search over the floor from the player's feet (24-unit cells, eight
// directions): walking (steps up to 30, drops down to 280) costs nothing, a jump up onto a floor 30..
// <max-jump> higher one or two cells ahead (room for the body box on the landing: four corner probes,
// head room there and above the take-off, the body line just above the ledge and at the head clear)
// costs one jump. The first cell that needs at least one jump and lies <min-height> or more above the
// start, with a 3x3 cell flat area around it, is the perch; "foot" is the last cell before the first
// jump of its chain (on the ground), "takeoff" the cell of the last jump.
// a leg of the way onto the perch: walk straight to `to` (feet position), with a jump when `jump`
struct PerchLeg
{
	LTVector to;
	bool jump = false;
	bool gap = false;   // a jump across a gap (native port: parkour battery)
	float jumpDist = 0;
	// (native port) a jump: how much higher the landing is than the take-off, and how far back from
	// the landing (on the line the player runs) the face of the ledge is (a jump up) or the floor he
	// leaves ends (a gap); -1 unknown. walk-to presses space from these and his speed at the moment.
	float rise = 0, face = -1;
};
struct Perch
{
	bool found = false;
	LTVector top, foot, takeoff;   // feet positions
	int jumps = 0, gapJumps = 0;
	float height = 0;
	std::vector<PerchLeg> legs;   // from the search's start to the perch
};
Perch g_perch;
bool g_lastReached = false;   // the last wait-reach reached (skip-unless-reached)
bool g_lastAtSpot = false;    // the last at-spot found the player on the point (skip-if-on)

// what find-perch looks for (native port: gaps / to / dump for the parkour battery)
struct PerchSearch
{
	float minHeight = 80.0f, maxJump = 44.0f, radius = 2500.0f, minDrop = 60.0f;
	int minJumps = 1;
	bool isolated = false;
	bool gaps = false;        // jumps across gaps too
	float maxDrop = 280.0f;   // "fall <d>": the deepest ledge walked off (30: climbing only, no falls)
	bool hasTarget = false;   // "to x y z": the perch is the cell at that feet position
	LTVector target;
	std::string dump;         // every cell reached, to this CSV
};

// The player's jump (CMoveMgr: take-off 330, gravity 1100): the flight time from the take-off onto a
// floor h higher (h may be negative), -1 when he cannot get that high; a gap jump is planned with a
// run of 230 units/s in the air (the run speed 285 less the vest's 10 %, less 10 % margin)
const float kPlayerJumpVel = 330.0f, kPlayerGravity = 1100.0f, kGapRunSpeed = 230.0f, kGapMaxDrop = 96.0f, kGapMaxRise = 20.0f;
float PlayerFlightTime(float h)
{
	const float disc = kPlayerJumpVel * kPlayerJumpVel - 2 * kPlayerGravity * h;
	return disc < 0 ? -1.0f : (kPlayerJumpVel + sqrtf(disc)) / kPlayerGravity;
}

bool FindPerch(const LTVector &startFeet, const LTVector &dims, const PerchSearch &o, Perch *pOut)
{
	const float minHeight = o.minHeight, maxJump = o.maxJump, radius = o.radius, minDrop = o.minDrop;
	const int minJumps = o.minJumps;
	const bool isolated = o.isolated;
	const float g = 24.0f;
	struct C
	{
		float x, z, feet;
		int jumps, parent;
		bool viaJump;
		bool viaGap;
		int gapJumps;
		float dist;   // the way's length from the start
	};
	// (native port: a search in the order of (jumps, the way's length): the fewest jumps, then the
	// shortest walk, so the legs walked to a given spot do not wander)
	std::vector<C> cells;
	typedef std::pair<double, int> Open;
	std::priority_queue<Open, std::vector<Open>, std::greater<Open>> open;
	std::map<std::tuple<int, int, int>, int> seen;
	auto key = [&](float x, float z, float y) { return std::make_tuple((int)lrintf(x / g), (int)lrintf(z / g), (int)lrintf(y / 16)); };
	auto cost = [](const C &c) { return c.jumps * 1e6 + c.dist; };
	// a cell reached from the parent: added, or a better way to a known one
	auto relax = [&](const C &n) {
		auto k = key(n.x, n.z, n.feet);
		auto it = seen.find(k);
		if (it == seen.end())
		{
			seen[k] = (int)cells.size();
			cells.push_back(n);
			open.push(Open(cost(n), (int)cells.size() - 1));
		}
		else if (cost(n) < cost(cells[it->second]) - 1e-3)
		{
			cells[it->second] = n;
			open.push(Open(cost(n), it->second));
		}
	};
	cells.push_back({ startFeet.x, startFeet.z, startFeet.y, 0, -1, false, false, 0, 0.0f });
	seen[key(startFeet.x, startFeet.z, startFeet.y)] = 0;
	open.push(Open(0.0, 0));
	const int dx[8] = { 1, 0, -1, 0, 1, 1, -1, -1 }, dz[8] = { 0, 1, 0, -1, 1, -1, 1, -1 };
	const float r = dims.x * 0.8f;
	auto supported = [&](float x, float z, float y) {
		float yy, ny;
		const float off[4][2] = { { r, r }, { -r, r }, { r, -r }, { -r, -r } };
		for (const auto &o : off)
			if (!FloorAt(x + o[0], z + o[1], y + 6, y - 6, &yy, &ny) || ny < 0.65f)
				return false;
		return true;
	};
	// a gap jump's flight from the feet a to the landing l: the toes, waist and head lines between
	// eight points of the player's arc clear of the world
	auto arcClear = [&](const LTVector &a, const LTVector &l) {
		const float tf = PlayerFlightTime(l.y - a.y);
		if (tf <= 0)
			return false;
		LTVector prev = a;
		for (int s = 1; s <= 8; ++s)
		{
			const float t = tf * s / 8, f = (float)s / 8;
			const LTVector p(a.x + (l.x - a.x) * f, a.y + kPlayerJumpVel * t - 0.5f * kPlayerGravity * t * t, a.z + (l.z - a.z) * f);
			const float lines[3] = { 6.0f, dims.y, dims.y * 2 - 6 };
			for (float h : lines)
				if (!GeomClear(LTVector(prev.x, prev.y + h, prev.z), LTVector(p.x, p.y + h, p.z)))
					return false;
			prev = p;
		}
		return true;
	};
	auto dumpCells = [&]() {
		if (o.dump.empty())
			return;
		const std::string path = ResolveOut(o.dump);
		if (FILE *f = fopen(path.c_str(), "w"))
		{
			fprintf(f, "i,x,z,feet,jumps,gaps,parent,via\n");
			for (size_t k = 0; k < cells.size(); ++k)
				fprintf(f, "%u,%.0f,%.0f,%.1f,%d,%d,%d,%d\n", (unsigned)k, cells[k].x, cells[k].z, cells[k].feet, cells[k].jumps,
					cells[k].gapJumps, cells[k].parent, cells[k].viaGap ? 2 : cells[k].viaJump ? 1 : 0);
			fclose(f);
			Say("find-perch: %u cells -> %s", (unsigned)cells.size(), path.c_str());
		}
	};
	size_t popped = 0;
	while (!open.empty() && cells.size() < 150000)
	{
		const Open top = open.top();
		open.pop();
		const int i = top.second;
		if (top.first > cost(cells[i]) + 1e-3)
			continue;   // a way to it that has been bettered
		const C c = cells[i];
		++popped;
		const bool bAtTarget = o.hasTarget && fabsf(c.feet - o.target.y) <= 12 &&
			sqrtf((c.x - o.target.x) * (c.x - o.target.x) + (c.z - o.target.z) * (c.z - o.target.z)) <= 17;
		if (o.hasTarget ? bAtTarget : (c.jumps >= std::max(1, minJumps) && c.feet - startFeet.y >= minHeight))
		{
			bool flat = true, elevated = false;
			for (int d = 0; d < 8 && flat; ++d)
			{
				float yy;
				flat = FloorAt(c.x + dx[d] * g, c.z + dz[d] * g, c.feet + 6, c.feet - 6, &yy);
			}
			// the top of something: two or three cells out a floor at least <drop> lower (or none);
			// "isolated": such a drop within eight cells in every one of the eight directions (the top of
			// a box or a container, not a gallery)
			int dropping = 0;
			for (int d = 0; d < 8 && flat; ++d)
			{
				bool drop = false;
				for (int n = 2; n <= (isolated ? 8 : 3) && !drop; ++n)
				{
					float yy;
					drop = !FloorAt(c.x + dx[d] * g * n, c.z + dz[d] * g * n, c.feet + 6, c.feet - 400, &yy) || yy <= c.feet - minDrop;
				}
				dropping += drop;
			}
			elevated = isolated ? dropping == 8 : dropping > 0;
			if (o.hasTarget || (flat && elevated))
			{
				pOut->found = true;
				pOut->top = LTVector(c.x, c.feet, c.z);
				pOut->jumps = c.jumps;
				pOut->gapJumps = c.gapJumps;
				pOut->height = c.feet - startFeet.y;
				int k = i, lastJump = -1, firstJump = -1;
				std::string chain;
				for (; k >= 0; k = cells[k].parent)
					if (cells[k].viaJump)
					{
						if (lastJump < 0)
							lastJump = cells[k].parent;
						firstJump = cells[k].parent;
						const C &from = cells[cells[k].parent];
						char b[160];
						snprintf(b, sizeof(b), "%s(%.0f %.0f %.0f) -> (%.0f %.0f %.0f) rise %.0f", cells[k].viaGap ? "gap " : "", from.x, from.feet,
							from.z, cells[k].x, cells[k].feet, cells[k].z, cells[k].feet - from.feet);
						chain = std::string(b) + (chain.empty() ? "" : "; ") + chain;
					}
				Say("find-perch: jumps: %s", chain.c_str());
				pOut->takeoff = lastJump >= 0 ? LTVector(cells[lastJump].x, cells[lastJump].feet, cells[lastJump].z) : pOut->top;
				pOut->foot = firstJump >= 0 ? LTVector(cells[firstJump].x, cells[firstJump].feet, cells[firstJump].z) : pOut->top;
				// the legs: the cells from the start, kept where the way turns, at each take-off and landing
				std::vector<int> path;
				for (k = i; k >= 0; k = cells[k].parent)
					path.push_back(k);
				std::reverse(path.begin(), path.end());
				pOut->legs.clear();
				// a straight walk from a to b on one floor: probes every 12 units up or down at most 30,
				// knee and head lines clear
				auto straightLen = [&](const C &a, const C &b, float maxLen) {
					const float len = sqrtf((b.x - a.x) * (b.x - a.x) + (b.z - a.z) * (b.z - a.z));
					const int steps = std::max(1, (int)ceilf(len / 12));
					float feet = a.feet;
					for (int s = 1; s <= steps; ++s)
					{
						const float f = (float)s / steps;
						float y, ny;
						if (!FloorAt(a.x + (b.x - a.x) * f, a.z + (b.z - a.z) * f, feet + 30, feet - 30, &y, &ny) || ny < 0.65f)
							return false;
						feet = y;
					}
					// the knee and head lines of the whole box (centre and both sides)
					const float base = std::max(a.feet, b.feet);
					const float sx = -(b.z - a.z) / std::max(len, 1.0f) * dims.x, sz = (b.x - a.x) / std::max(len, 1.0f) * dims.x;
					for (int k = -1; k <= 1; ++k)
						if (!GeomClear(LTVector(a.x + sx * k, base + 32, a.z + sz * k), LTVector(b.x + sx * k, base + 32, b.z + sz * k)) ||
							!GeomClear(LTVector(a.x + sx * k, base + dims.y, a.z + sz * k), LTVector(b.x + sx * k, base + dims.y, b.z + sz * k)) ||
							!GeomClear(LTVector(a.x + sx * k, base + dims.y * 2 - 8, a.z + sz * k),
								LTVector(b.x + sx * k, base + dims.y * 2 - 8, b.z + sz * k)))
							return false;
					return fabsf(feet - b.feet) < 8 && len <= maxLen;
				};
				auto straight = [&](const C &a, const C &b) { return straightLen(a, b, 120.0f); };
				for (size_t j = 0; j + 1 < path.size();)
				{
					const C &from = cells[path[j]];
					size_t to = j + 1;
					if (!cells[path[to]].viaJump)
						// as far as a straight walk goes, up to the next take-off
						for (size_t m = j + 2; m < path.size() && !cells[path[m]].viaJump; ++m)
							if (straight(from, cells[path[m]]))
								to = m;
					const C &cur = cells[path[to]], &prev = cells[path[to - 1]];
					PerchLeg leg;
					leg.to = LTVector(cur.x, cur.feet, cur.z);
					leg.jump = cur.viaJump;
					leg.gap = cur.viaGap;
					// space a little before the take-off cell, running: the arc clears the edge before the box meets
					// the face (against the face the player's forward speed is lost); across a gap at the take-off
					// cell (the edge is within a cell ahead of it)
					const float across = sqrtf((cur.x - prev.x) * (cur.x - prev.x) + (cur.z - prev.z) * (cur.z - prev.z));
					leg.jumpDist = cur.viaGap ? across + 4 : across + 30;
					leg.rise = cur.feet - prev.feet;
					// (native port) the face of the ledge (up) or the end of the take-off floor (a gap) on the line
					// from (fx, fz) to the landing, as a distance back from the landing
					auto faceOnLine = [&](float fx, float fz) {
						const float len = sqrtf((cur.x - fx) * (cur.x - fx) + (cur.z - fz) * (cur.z - fz));
						if (len < 1)
							return -1.0f;
						const float vx = (cur.x - fx) / len, vz = (cur.z - fz) / len;
						float yy;
						if (!cur.viaGap)
						{
							for (float e = 2; e <= len; e += 2)
								if (!FloorAt(cur.x - vx * e, cur.z - vz * e, cur.feet + 6, cur.feet - 6, &yy))
									return e - 1;
							return -1.0f;
						}
						for (float s2 = 2; s2 <= len; s2 += 2)
							if (!FloorAt(fx + vx * s2, fz + vz * s2, prev.feet + 30, prev.feet - 40, &yy))
								return len - s2 + 1;
						return -1.0f;
					};
					leg.face = cur.viaJump ? faceOnLine(prev.x, prev.z) : -1.0f;
					if (cur.viaJump && !cur.viaGap)
					{
						// (native port) up: space in the middle of the window that works when running at 210 (at
						// the press he is often slower than his run; planned for 250 the presses came too early
						// and fell short): early enough that the box's front (the landing's edge, probed, plus its
						// half width) meets the face only once the feet are as high as the ledge (a crouch above
						// 30 lifts them by 10), late enough that the centre is 10 past the edge before the feet
						// come down to it again (a frame or two of delay either way is fine)
						const float rise = cur.feet - prev.feet, h = std::max(0.0f, rise > 30 ? rise - 10 : rise);
						const float disc = kPlayerJumpVel * kPlayerJumpVel - 2 * kPlayerGravity * h;
						const float riseTime = disc > 0 ? (kPlayerJumpVel - sqrtf(disc)) / kPlayerGravity : 0.2f;
						const float fallTime = disc > 0 ? (kPlayerJumpVel + sqrtf(disc)) / kPlayerGravity : 0.3f;
						// the edge: where the landing's floor ends going back toward the take-off (half a cell
						// when it cannot be found)
						float edge = 12;
						for (float e = 4; e <= across; e += 4)
						{
							float yy;
							if (!FloorAt(cur.x - (cur.x - prev.x) / across * e, cur.z - (cur.z - prev.z) / across * e, cur.feet + 6, cur.feet - 6, &yy))
							{
								edge = e - 2;
								break;
							}
						}
						const float lo = edge + dims.x + 210 * riseTime, hi = 210 * fallTime + edge - 10;
						leg.jumpDist = std::max(across + 6, 0.5f * (lo + hi));
					}
					// (native port) the press point in line with the jump (where space goes down) and a run-up
					// four (or two) cells before it, both on the take-off's floor and walked straight, so the player runs
					// straight at the landing at full speed (a turn at the take-off loses his speed); after a
					// landing (consecutive jumps) he first walks back on the top he landed on to them
					const bool bAfterJump = !pOut->legs.empty() && pOut->legs.back().jump;
					if (cur.viaJump && across > 1 && !pOut->legs.empty())
					{
						const LTVector begin = bAfterJump ? LTVector(prev.x, prev.feet, prev.z)
							: pOut->legs.size() > 1 ? pOut->legs[pOut->legs.size() - 2].to : startFeet;
						const C from = { begin.x, begin.z, begin.y, 0, -1, false, false, 0, 0.0f };
						float ux = (cur.x - prev.x) / across, uz = (cur.z - prev.z) / across;
						// a point d back from the landing on the take-off's floor
						auto back = [&](float d, C *pc) {
							float yy, nn;
							const float px = cur.x - ux * d, pz = cur.z - uz * d;
							if (!FloorAt(px, pz, prev.feet + 30, prev.feet - 30, &yy, &nn) || nn < 0.65f || fabsf(yy - prev.feet) > 8)
								return false;
							*pc = { px, pz, yy, 0, -1, false, false, 0, 0.0f };
							return true;
						};
						// the flight from the press point onto the landing clear just above the ledge and at the head
						auto lineClear = [&](const C &a) {
							return GeomClear(LTVector(a.x, cur.feet + 4, a.z), LTVector(cur.x, cur.feet + 4, cur.z)) &&
								GeomClear(LTVector(a.x, cur.feet + dims.y * 2 - 8, a.z), LTVector(cur.x, cur.feet + dims.y * 2 - 8, cur.z)) &&
								GeomClear(LTVector(a.x, a.feet + 2, a.z), LTVector(a.x, a.feet + dims.y * 2 + 50, a.z));
						};
						C press = prev, runup = prev;
						bool bPress = false;
						// a diagonal jump up straight along x or z onto the same landing first (a face is met
						// square), else in the jump's own direction
						const bool bDiagonal = !cur.viaGap && fabsf(ux) > 0.3f && fabsf(uz) > 0.3f;
						const float dirs[3][2] = { { ux > 0 ? 1.0f : -1.0f, 0.0f }, { 0.0f, uz > 0 ? 1.0f : -1.0f }, { ux, uz } };
						for (int di = bDiagonal ? 0 : 2; di < 3 && !bPress; ++di)
						{
							ux = dirs[di][0];
							uz = dirs[di][1];
							const float minD = cur.viaGap ? across : di == 2 ? across + 6 : 30.0f;
							for (float d = leg.jumpDist; d >= minD && !bPress; d -= 6)
								bPress = back(d, &press) && (di == 2 ? straightLen(press, prev, 400) : lineClear(press)) &&
									straightLen(from, press, 400);
						}
						if (bPress)
						{
							leg.jumpDist = sqrtf((cur.x - press.x) * (cur.x - press.x) + (cur.z - press.z) * (cur.z - press.z));
							// (native port) the face on the line he runs now (from the press point)
							const float f2 = faceOnLine(press.x, press.z);
							if (f2 > 0)
								leg.face = f2;
							if (bAfterJump)
							{
								// (the landing stays a leg of its own: the walk back to the press point is a new one)
								PerchLeg p;
								p.to = LTVector(press.x, press.feet, press.z);
								pOut->legs.push_back(p);
							}
							else
								pOut->legs.back().to = LTVector(press.x, press.feet, press.z);
							// (four cells of run-up where there is room, else two: he is at full speed at the press)
							for (float extra = 96; extra >= 48; extra -= 48)
								if (back(leg.jumpDist + extra, &runup) && straightLen(runup, press, 400) && straightLen(from, runup, 400))
								{
									PerchLeg r;
									r.to = LTVector(runup.x, runup.feet, runup.z);
									pOut->legs.insert(pOut->legs.end() - 1, r);
									break;
								}
						}
					}
					pOut->legs.push_back(leg);
					j = to;
				}
				std::string legs;
				for (const PerchLeg &l : pOut->legs)
				{
					char b[96];
					if (l.jump)
						snprintf(b, sizeof(b), " %s(%.0f %.0f %.0f)[press %.0f, face %.0f]", l.gap ? "gap " : "jump ", l.to.x, l.to.y, l.to.z,
							l.jumpDist, l.face);
					else
						snprintf(b, sizeof(b), " (%.0f %.0f %.0f)", l.to.x, l.to.y, l.to.z);
					legs += b;
				}
				Say("find-perch: legs:%s", legs.c_str());
				Say("find-perch: %u cells searched", (unsigned)popped);
				dumpCells();
				return true;
			}
		}
		if (sqrtf((c.x - startFeet.x) * (c.x - startFeet.x) + (c.z - startFeet.z) * (c.z - startFeet.z)) > radius)
			continue;
		for (int d = 0; d < 8; ++d)
		{
			const float step = d < 4 ? g : g * 1.4142f;
			// (gaps) a jump across a gap: from an edge (no floor within 40 below one cell ahead, head room
			// for the jump) to the first floor 2..9 cells out that is at most kGapMaxDrop lower and
			// kGapMaxRise higher, within the flight of a running jump, room for the body there, the arc
			// clear; costs one jump like a jump up (walking off the edge is searched as well)
			if (o.gaps)
			{
				float ey;
				if (!FloorAt(c.x + dx[d] * g, c.z + dz[d] * g, c.feet + 30, c.feet - 40, &ey) &&
					GeomClear(LTVector(c.x, c.feet + 2, c.z), LTVector(c.x, c.feet + dims.y * 2 + 50, c.z)))
					for (int n = 2; n <= 9; ++n)
					{
						const float nx = c.x + dx[d] * g * n, nz = c.z + dz[d] * g * n, across = step * n;
						float y, ny;
						if (!FloorAt(nx, nz, c.feet + kGapMaxRise + 30, c.feet - kGapMaxDrop, &y, &ny))
							continue;   // still the gap
						if (y > c.feet + kGapMaxRise)
							break;      // a wall or a higher floor
						const float tf = PlayerFlightTime(y - c.feet);
						if (tf <= 0 || across > kGapRunSpeed * tf)
							break;      // too far for a running jump
						if (ny < 0.65f || !supported(nx, nz, y) || !GeomClear(LTVector(nx, y + 1, nz), LTVector(nx, y + dims.y * 2, nz)) ||
							!arcClear(LTVector(c.x, c.feet, c.z), LTVector(nx, y, nz)))
							continue;
						relax({ nx, nz, y, c.jumps + 1, i, true, true, c.gapJumps + 1, c.dist + across });
						break;
					}
			}
			// walk (or walk off a ledge), in two 12-unit steps of up to 30 each like the bots
			{
				const float nx = c.x + dx[d] * g, nz = c.z + dz[d] * g;
				float y, ny, ym = c.feet, nm = 1;
				const bool bMid = FloorAt(c.x + dx[d] * g * 0.5f, c.z + dz[d] * g * 0.5f, c.feet + 30, c.feet - o.maxDrop, &ym, &nm) && nm >= 0.65f;
				// (native port: the waist line too, as the bots' BodyBlocked: a handrail between the knee and
				// the head lines stops the player)
				if (bMid && GeomClear(LTVector(c.x, std::max(c.feet, ym) + 32, c.z), LTVector(nx, std::max(c.feet, ym) + 32, nz)) &&
					GeomClear(LTVector(c.x, std::max(c.feet, ym) + dims.y, c.z), LTVector(nx, std::max(c.feet, ym) + dims.y, nz)) &&
					GeomClear(LTVector(c.x, std::max(c.feet, ym) + dims.y * 2 - 8, c.z), LTVector(nx, std::max(c.feet, ym) + dims.y * 2 - 8, nz)) &&
					FloorAt(nx, nz, ym + 30, ym - o.maxDrop, &y, &ny) && ny >= 0.65f &&
					GeomClear(LTVector(nx, y + 2, nz), LTVector(nx, y + dims.y * 2, nz)))   // room to stand there
				{
					relax({ nx, nz, y, c.jumps, i, false, false, c.gapJumps, c.dist + step });
					continue;
				}
			}
			// a jump up, one or two cells ahead
			for (int n = 1; n <= 2; ++n)
			{
				const float nx = c.x + dx[d] * g * n, nz = c.z + dz[d] * g * n;
				float y, ny;
				if (!FloorAt(nx, nz, c.feet + maxJump + 1, c.feet + 30, &y, &ny) || ny < 0.65f || y <= c.feet + 30)
					continue;
				if (!supported(nx, nz, y) || !GeomClear(LTVector(nx, y + 1, nz), LTVector(nx, y + dims.y * 2, nz)) ||
					!GeomClear(LTVector(c.x, c.feet + 2, c.z), LTVector(c.x, c.feet + dims.y * 2 + maxJump, c.z)) ||
					!GeomClear(LTVector(c.x, y + 4, c.z), LTVector(nx, y + 4, nz)) ||
					!GeomClear(LTVector(c.x, y + dims.y * 2 - 8, c.z), LTVector(nx, y + dims.y * 2 - 8, nz)))
					continue;
				relax({ nx, nz, y, c.jumps + 1, i, true, false, c.gapJumps, c.dist + step * n });
				break;
			}
		}
	}
	Say("find-perch: %u cells searched, none found", (unsigned)popped);
	dumpCells();
	return false;
}

// walk-to: the player walks (W) to a point, turning the view onto it (look deltas); "jump <d>": space
// once the point is within d on the floor plane, "crouch": the duck key from 0.12 s after the jump to
// the landing (a crouch jump), "dash": the dash key held, "soft": a timeout only logs
struct WalkTo
{
	bool jumped = false, spaceDown = false, crouchDown = false, dashDown = false, airborne = false;
	std::chrono::steady_clock::time_point start, jumpAt;
	unsigned spaceFrame = 0;
	// (native port) the player's speed on the floor plane (smoothed), for the jump press
	LTVector lastPos;
	std::chrono::steady_clock::time_point lastAt;
	bool havePos = false;
	float speed = 0;
	// (native port) his place (the view camera's) over the last frames, for his speed
	struct Sample { std::chrono::steady_clock::time_point at; LTVector pos; };
	static const size_t kHist = 64;
	Sample hist[kHist];
	size_t histN = 0;
	// (native port) where space went down and at what speed, whether he has left the floor since
	LTVector pressPos;
	float pressSpeed = 0;
	bool tookOff = false;
};
WalkTo g_walkTo;

void PostKeyByName(const char *pName, bool bDown)
{
	const KeyName *k = FindKey(pName);
	if (!k)
		return;
	char text[2] = { 0, 0 };
	if (!strcmp(k->name, "space"))
		text[0] = ' ';
	if (k->mod)
	{
		if (bDown)
			g_at.heldMods |= k->mod;
		else
			g_at.heldMods &= ~k->mod;
	}
	ltmac_PostSyntheticKey(k->code, bDown ? 1 : 0, k->mod ? NULL : text, g_at.heldMods);
}

void SetWalk(bool bOn);
void WalkToRelease()
{
	WalkTo &w = g_walkTo;
	SetWalk(false);
	if (w.spaceDown)
		PostKeyByName("space", false);
	if (w.crouchDown)
		PostKeyByName("ctrl", false);
	if (w.dashDown)
		PostKeyByName("shift", false);
	w.spaceDown = w.crouchDown = w.dashDown = false;
}

// a TeleportPoint at the position (the player teleports through one: CPlayerObj tells the client)
HOBJECT AutotestTeleportPoint(const LTVector &pos, std::string *pName)
{
	static int s_n = 0;
	HCLASS hClass = ServerClass("TeleportPoint");
	if (!hClass || !g_pAutotestServer->CreateObject)
		return NULL;
	ObjectCreateStruct ocs;
	ocs.Clear();
	ocs.m_ObjectType = OT_NORMAL;
	ocs.m_Pos = pos;
	snprintf(ocs.m_Name, sizeof(ocs.m_Name), "autotest_tp%d", ++s_n);
	*pName = ocs.m_Name;
	LPBASECLASS pObj = g_pAutotestServer->CreateObject(hClass, &ocs);
	return pObj ? pObj->m_hObject : NULL;
}

// MID_TRIGGER with a message to one object, as server-trigger sends it
void SendTrigger(HOBJECT h, const std::string &msg)
{
	static std::string s_msg;
	s_msg = msg;
	ILTMessage_Write *pMsg = NULL;
	if (g_pAutotestServer->Common()->CreateMessage(pMsg) != LT_OK || !pMsg)
		return;
	pMsg->IncRef();
	pMsg->Writeuint32(1000);
	pMsg->Writeuint64((uint64)(uintptr_t)s_msg.c_str());
	{
		CLTMsgRef_Read cRead(pMsg->Read());
		g_pAutotestServer->SendToObject(cRead, LTNULL, h, 0);
	}
	pMsg->DecRef();
}

// Turning the view with look deltas: the counts -> radians gains are measured first (calibration:
// one push on each axis, the view's change read back), then each cycle pushes the deltas that close
// the remaining angle and waits for the game to take them.
struct Steer
{
	int phase = 0;              // 0 calibrate yaw, 1 calibrate pitch, 2 steer
	float gainYaw = 0, gainPitch = 0;
	float yaw0 = 0, pitch0 = 0;
	int pushX = 0, pushY = 0;
	unsigned frame0 = 0;
	bool waiting = false;
	bool fire = false;          // the left button is held
	bool walk = false;          // W is held
	std::chrono::steady_clock::time_point start;
	HOBJECT target = NULL;
	int kills = 0;
	int lost = 0;
	float lastDist = 0;
	std::string targetClass;
	std::set<HOBJECT> seen;     // expect-objects "new": the objects that are not new
	std::set<std::string> seenKeys;   // aim-ai "watch": objects reported (handle + name: handles are reused)
	size_t logScan = 0;         // aim-ai "until-log": the next output line to look at
	HOBJECT collect = NULL;     // aim-ai "collect": the pickup walked to
	std::chrono::steady_clock::time_point collectStart;
	std::set<HOBJECT> skip;     // pickups that were not taken (full health / ammo, out of reach)
	int collected = 0;
	int targets = 0;            // aim-ai: targets taken (a change of target counts)
	// aim-ai "stick": the target's hit points when they last went down, and since when they have not
	// (a target the shots do not reach - behind a prop - is given up after a while)
	float targetHp = -1.0f;
	std::chrono::steady_clock::time_point targetHpSince;
	std::map<HOBJECT, std::chrono::steady_clock::time_point> givenUp;   // until when it is not taken
};
Steer g_steer;

// a character's state on the server (Object.dylib's probe): "hp 120/150, armor 100/100, npc type 3,
// zombie, template X, last hit head"; "" without the probe or for a non-character
std::string CharacterReport(HOBJECT h)
{
	FnNativeAutotestCharacter probe = CharacterProbe();
	NativeAutotestCharacter ch;
	if (!probe || !h || !probe(h, &ch))
		return "";
	static const char *const s_locs[] = { "unknown", "head", "torso", "arm", "leg", "nut" };
	char buf[256];
	snprintf(buf, sizeof(buf), "hp %.1f/%.1f, armor %.1f/%.1f%s%s", ch.hp, ch.maxHp, ch.armor, ch.maxArmor,
		ch.canDamage ? "" : ", cannot be damaged", ch.dead ? ", dead" : "");
	std::string r = buf;
	if (ch.ai)
	{
		snprintf(buf, sizeof(buf), ", npc type %d%s, template %s", ch.npcType, ch.zombie ? " (zombie)" : "",
			ch.tmpl[0] ? ch.tmpl : "?");
		r += buf;
	}
	if (ch.lastHitNode != 255)
	{
		snprintf(buf, sizeof(buf), ", last hit node %d (%s)", ch.lastHitNode,
			ch.lastHitLoc >= 0 && ch.lastHitLoc < 6 ? s_locs[ch.lastHitLoc] : "?");
		r += buf;
	}
	return r;
}

void PostLook(int dx, int dy)
{
	double x, y;
	POINT pt = { 0, 0 };
	GetCursorPos(&pt);
	ScreenToClient((HWND)g_ClientGlob.m_hMainWnd, &pt);
	ClientToContent(pt.x, pt.y, &x, &y);
	ltmac_PostSyntheticMouse(0, 0, x, y, dx, dy, 0);
}

void SetFire(bool bOn)
{
	if (g_steer.fire == bOn)
		return;
	double x, y;
	int lw = 0, lh = 0;
	ltmac_GetWindowLogicalSize(g_ClientGlob.m_hMainWnd, &lw, &lh);
	ClientToContent(lw / 2, lh / 2, &x, &y);
	ltmac_PostSyntheticMouse(bOn ? 1 : 2, 0, x, y, 0, 0, 0);
	g_steer.fire = bOn;
}

void SetWalk(bool bOn)
{
	if (g_steer.walk == bOn)
		return;
	ltmac_PostSyntheticKey(0x0D, bOn ? 1 : 0, "w", g_at.heldMods);
	g_steer.walk = bOn;
}

// One control step toward (wantYaw, wantPitch). Returns false while a push is still on its way;
// *pErr is the remaining angle (radians, the larger axis) when it returns true.
bool SteerStep(float wantYaw, float wantPitch, float *pErr)
{
	Steer &s = g_steer;
	CameraInstance *pCam = ViewCamera();
	if (!pCam)
		return false;
	float yaw, pitch;
	DirAngles(pCam->m_Rotation.Forward(), &yaw, &pitch);
	if (s.waiting)
	{
		float dYaw = WrapAngle(yaw - s.yaw0), dPitch = pitch - s.pitch0;
		bool bMoved = fabsf(dYaw) > 1e-4f || fabsf(dPitch) > 1e-4f;
		if (!bMoved && g_at.nFrame - s.frame0 < 40)
			return false;   // the push has not reached the view yet
		s.waiting = false;
		if (s.phase == 0)
		{
			if (fabsf(dYaw) > 1e-4f)
			{
				s.gainYaw = dYaw / s.pushX;
				s.phase = 1;
			}
		}
		else if (s.phase == 1)
		{
			if (fabsf(dPitch) > 1e-4f)
			{
				s.gainPitch = dPitch / s.pushY;
				s.phase = 2;
				Say("steer: %.5f rad per count (yaw), %.5f (pitch)", s.gainYaw, s.gainPitch);
			}
		}
	}
	float errYaw = WrapAngle(wantYaw - yaw), errPitch = wantPitch - pitch;
	*pErr = std::max(fabsf(errYaw), fabsf(errPitch));
	int dx = 0, dy = 0;
	if (s.phase == 0)
		dx = 60;
	else if (s.phase == 1)
		dy = pitch > 0 ? 40 : -40;   // toward level: away from a pitch limit
	else
	{
		dx = (int)lrintf(std::max(-400.0f, std::min(400.0f, errYaw / s.gainYaw * 0.8f)));
		dy = (int)lrintf(std::max(-300.0f, std::min(300.0f, errPitch / s.gainPitch * 0.8f)));
	}
	if (dx || dy)
	{
		PostLook(dx, dy);
		s.pushX = dx;
		s.pushY = dy;
		s.yaw0 = yaw;
		s.pitch0 = pitch;
		s.frame0 = g_at.nFrame;
		s.waiting = true;
	}
	return s.phase == 2;
}

// the AI to shoot: the nearest living one in the line of sight (else the nearest one coming within
// 2000 units, to turn toward it before it comes in); bOnlyNew: not among the last mark-objects (a
// world's placeholder AI parked out of the way)
HOBJECT PickAI(const LTVector &eye, LTVector *pAim, bool bOnlyNew = false, const std::set<HOBJECT> *pSkip = NULL)
{
	std::vector<HOBJECT> v;
	ServerObjects(ServerClass("CAIObject"), &v);
	HOBJECT best = NULL;
	float bestD = 1e30f;
	bool bestVisible = false;
	for (HOBJECT h : v)
	{
		if (!IsAlive(h) || (bOnlyNew && g_at.marked.count(h)) || (pSkip && pSkip->count(h)))
			continue;
		LTVector pos, dims;
		g_pAutotestServer->GetObjectPos(h, &pos);
		g_pAutotestServer->Physics()->GetObjectDims(h, &dims);
		LTVector aim = pos + LTVector(0, dims.y * 0.5f, 0);
		bool visible = WorldClear(eye, aim);
		float d = (aim - eye).Mag();
		if (!visible && d > 2000.0f)
			continue;   // far away behind walls (the spawn pool of a wave): not a target yet
		if ((visible && !bestVisible) || (visible == bestVisible && d < bestD))
		{
			best = h;
			bestD = d;
			bestVisible = visible;
			*pAim = aim;
		}
	}
	return best;
}

// walk-to / walk-perch: a new leg (the dash key held when asked)
void WalkToBegin(bool bDash)
{
	g_steer.start = std::chrono::steady_clock::now();
	g_steer.waiting = false;
	const bool bWasDash = g_walkTo.dashDown;
	const WalkTo was = g_walkTo;
	g_walkTo = WalkTo();
	g_walkTo.start = g_steer.start;
	g_walkTo.dashDown = bWasDash;
	// (the speed goes on from the leg before: W stays held from one leg to the next)
	g_walkTo.lastPos = was.lastPos;
	g_walkTo.lastAt = was.lastAt;
	g_walkTo.havePos = was.havePos;
	g_walkTo.speed = was.speed;
	std::copy(was.hist, was.hist + WalkTo::kHist, g_walkTo.hist);
	g_walkTo.histN = was.histN;
	if (bDash && !g_walkTo.dashDown)
	{
		PostKeyByName("shift", true);
		g_walkTo.dashDown = true;
	}
}

// One frame of walking to target (feet position). 0: on the way, 1: reached (within radius on the
// floor plane, 40 in height, on the floor), 2: not reached within ms (logged). bKeep: W stays held
// once reached (the next leg follows at once).
int WalkToFrame(int line, HOBJECT hPlayer, const LTVector &target, int ms, float radius, float jumpDist, bool bCrouch, bool bKeep = false,
	const PerchLeg *pJump = NULL)
{
	WalkTo &w = g_walkTo;
	const auto now = std::chrono::steady_clock::now();
	const long elapsed = (long)std::chrono::duration_cast<std::chrono::milliseconds>(now - g_steer.start).count();
	LTVector pos, dims;
	g_pAutotestServer->GetObjectPos(hPlayer, &pos);
	g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &dims);
	const float feet = pos.y - dims.y;
	const float flat = sqrtf((target.x - pos.x) * (target.x - pos.x) + (target.z - pos.z) * (target.z - pos.z));
	const float gap = FeetGap(pos, dims);
	// (native port) space stays down until he is off the floor (0.3 s at most): a press in a frame where
	// the client does not see him on the floor (the edge of a step, a ridge of a container top) is not
	// lost; let go at once after that, so he does not jump again when he lands
	if (w.spaceDown && g_at.nFrame - w.spaceFrame >= 3 &&
		(gap > 4 || std::chrono::duration<double>(now - w.jumpAt).count() > 0.3))
	{
		PostKeyByName("space", false);
		w.spaceDown = false;
	}
	if (w.jumped && !w.tookOff && gap > 4)
	{
		w.tookOff = true;
		const float on = sqrtf((pos.x - w.pressPos.x) * (pos.x - w.pressPos.x) + (pos.z - w.pressPos.z) * (pos.z - w.pressPos.z));
		Say("walk-to line %d: off the floor %.2f s after the press, %.0f on from it, at %.0f/s (%.0f at the press), %.0f from the point", line,
			std::chrono::duration<double>(now - w.jumpAt).count(), on, w.speed, w.pressSpeed, flat);
	}
	if (w.jumped)
	{
		const double since = std::chrono::duration<double>(now - w.jumpAt).count();
		if (gap > 4)
			w.airborne = true;
		// (native port) the duck key once he is off the floor (0.05 s on): ducking clamps his speed to the
		// crouch walk at once, in the air too (CMoveMgr::GetMaxVelMag), so a crouch jump is made close to
		// the face, and the lift (the box shrinks over some 0.25 s) is wanted early; not before he is off
		// the floor (a duck that comes first makes the client refuse the jump: it wants his full height)
		if (bCrouch && !w.crouchDown && w.airborne && since > 0.03 && gap > 2)
		{
			PostKeyByName("ctrl", true);
			w.crouchDown = true;
		}
		if (w.crouchDown && w.airborne && gap <= 2 && since > 0.25)
		{
			PostKeyByName("ctrl", false);
			w.crouchDown = false;
		}
	}
	if (flat < radius && fabsf(feet - target.y) < (jumpDist >= 0 ? 40 : 16) && !w.spaceDown && !(w.jumped && gap > 2))
	{
		if (!bKeep)
			WalkToRelease();
		else
		{
			if (w.crouchDown)
				PostKeyByName("ctrl", false);
			w.crouchDown = false;
		}
		Say("walk-to line %d: reached (%.0f %.0f %.0f) after %ld ms, player feet at (%.0f %.0f %.0f)", line, target.x, target.y, target.z,
			elapsed, pos.x, feet, pos.z);
		return 1;
	}
	if (elapsed >= ms)
	{
		WalkToRelease();
		Say("walk-to line %d: not reached in %d ms, player feet at (%.0f %.0f %.0f), %.0f from (%.0f %.0f %.0f)", line, ms, pos.x, feet,
			pos.z, flat, target.x, target.y, target.z);
		return 2;
	}
	// (native port) space only while the view faces the point and he runs (W held, 170 units/s or more:
	// a jump from a slow walk falls short), or once he is 24 past the press distance whatever his speed
	// (native port) his speed and place from the view camera: the client moves him every frame, the
	// server's copy of his position comes in bursts (a speed from it read 300 and more while he ran 230);
	// the speed over the last 0.1 s
	LTVector here = pos;
	if (CameraInstance *pEye = ViewCamera())
	{
		const LTVector e = pEye->GetPos();
		if (fabsf(e.x - pos.x) < 40 && fabsf(e.z - pos.z) < 40)
			here = LTVector(e.x, pos.y, e.z);
	}
	{
		w.hist[w.histN % WalkTo::kHist] = { now, here };
		++w.histN;
		const size_t n = std::min(w.histN, (size_t)WalkTo::kHist);
		for (size_t k = 1; k < n; ++k)
		{
			const WalkTo::Sample &old = w.hist[(w.histN - 1 - k) % WalkTo::kHist];
			const double dt = std::chrono::duration<double>(now - old.at).count();
			if (dt >= 0.1 || k + 1 == n)
			{
				if (dt > 0.02)
					w.speed = sqrtf((here.x - old.pos.x) * (here.x - old.pos.x) + (here.z - old.pos.z) * (here.z - old.pos.z)) / (float)dt;
				break;
			}
		}
	}
	const float flatNow = sqrtf((target.x - here.x) * (target.x - here.x) + (target.z - here.z) * (target.z - here.z));
	bool bFacing = true;
	if (CameraInstance *pView = ViewCamera())
	{
		float wantYaw, wantPitch, yaw, pitch;
		DirAngles(target - pos, &wantYaw, &wantPitch);
		DirAngles(pView->m_Rotation.Forward(), &yaw, &pitch);
		bFacing = fabsf(WrapAngle(wantYaw - yaw)) < 0.35f || flat < 8;
	}
	// (native port) a jump of walk-perch whose ledge face (up) or floor end (a gap) is known: the press
	// point from his speed now, not from a speed planned beforehand (his speed at the press ranges from
	// a walk to a full run, and the window for a jump up is only some 20 units wide). Up: the box's
	// front meets the face only once the feet are 3 above the ledge (plain, or with the crouch's 10 from
	// about 0.24 s on), and it is 12 over the edge before the feet come down to the ledge again; space
	// goes down in the first 40 % of that window (late is safer than early: against the face he still
	// rises and his air control carries him over the top). A gap: space as late as he still leaves from
	// the floor (his centre 4 short of its end). Both with 0.04 s for the press to become a jump.
	float pressAt = jumpDist;
	const char *how = "planned";
	bool bWindow = false;   // the press point is his speed's own (no need to be running at 170)
	if (pJump && pJump->face > 0 && jumpDist >= 0 && (w.speed >= 90 || (bCrouch && !pJump->gap)))
	{
		const float v = std::max(w.speed, 60.0f), lag = 0.04f, r = dims.x;
		if (pJump->gap)
		{
			pressAt = pJump->face + 4 + v * lag;
			how = "at the edge";
			bWindow = true;
		}
		else if (bCrouch)
		{
			// a crouch jump: from right at the face (his front 6 short of it), at any speed: he rises along
			// the face, the duck lifts his feet over the top and his air control takes him onto it (from
			// further back the duck's clamp to the crouch walk lets him come down short of the face)
			pressAt = pJump->face + r + 6 + v * lag;
			how = "crouch jump at the face";
			bWindow = true;
		}
		else
		{
			const float rise = pJump->rise;
			auto riseTime = [](float h) {
				const float disc = kPlayerJumpVel * kPlayerJumpVel - 2 * kPlayerGravity * h;
				return disc < 0 ? -1.0f : (kPlayerJumpVel - sqrtf(disc)) / kPlayerGravity;
			};
			auto fallTime = [](float h) {
				const float disc = kPlayerJumpVel * kPlayerJumpVel - 2 * kPlayerGravity * h;
				return disc < 0 ? -1.0f : (kPlayerJumpVel + sqrtf(disc)) / kPlayerGravity;
			};
			// a plain jump (no duck: his full speed stays with him in the air)
			float tUp = riseTime(rise + 3);
			if (tUp < 0)
				tUp = riseTime(rise);
			const float tDown = fallTime(rise);
			const float lo = r + v * tUp, hi = tDown > 0 ? v * tDown + r - 12 : lo;
			pressAt = pJump->face + (hi > lo ? lo + 0.4f * (hi - lo) : lo) + v * lag;
			how = hi > lo ? "his speed" : "his speed, no window";
			bWindow = hi > lo;
		}
	}
	const bool bRunning = w.speed >= 170 || flatNow <= pressAt - 24 || bWindow;
	// (native port) not while he is still standing up from a crouch (a crouch jump that fell short): the
	// client refuses a jump until his box is back to its full height (CMoveMgr::UpdateNormalControlFlags)
	const bool bStanding = dims.y >= 48;
	if (!w.jumped && jumpDist >= 0 && flatNow <= pressAt && bFacing && bRunning && bStanding)
	{
		PostKeyByName("space", true);
		w.spaceDown = true;
		w.spaceFrame = g_at.nFrame;
		w.jumped = true;
		w.jumpAt = now;
		w.pressPos = pos;
		w.pressSpeed = w.speed;
		w.tookOff = false;
		Say("walk-to line %d: jump %.0f from the point, feet at (%.0f %.0f %.0f), %.0f/s, press point %.0f (%s; planned %.0f, face %.0f, rise %.0f%s)",
			line, flatNow, here.x, feet, here.z, w.speed, pressAt, how, jumpDist, pJump ? pJump->face : -1.0f, pJump ? pJump->rise : 0.0f,
			bCrouch ? ", crouched" : "");
	}
	CameraInstance *pCam = ViewCamera();
	if (!pCam)
		return 0;
	float wantYaw, wantPitch, err = 1.0f;
	DirAngles(target - pos, &wantYaw, &wantPitch);
	wantPitch = -0.15f;
	if (SteerStep(wantYaw, wantPitch, &err))
	{
		float yaw, pitch;
		DirAngles(pCam->m_Rotation.Forward(), &yaw, &pitch);
		SetWalk(fabsf(WrapAngle(wantYaw - yaw)) < 0.3f || w.jumped);
	}
	return 0;
}

// Runs the current command; returns true when it is complete (the next one may run this frame).
bool Exec(const Cmd &c)
{
	const std::string &op = c.op;
	const size_t na = c.args.size();
	if (op == "wait")
	{
		if (g_at.step == 0)
		{
			g_at.waitUntilFrame = g_at.nFrame + (na ? (unsigned)atoi(c.args[0].c_str()) : 1);
			g_at.step = 1;
		}
		return g_at.nFrame >= g_at.waitUntilFrame;
	}
	if (op == "sleep")
	{
		if (g_at.step == 0)
		{
			g_at.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(na ? atoi(c.args[0].c_str()) : 0);
			g_at.step = 1;
		}
		return std::chrono::steady_clock::now() >= g_at.deadline;
	}
	if (op == "diff-threshold")
	{
		g_at.diffThreshold = na ? atoi(c.args[0].c_str()) : 32;
		return true;
	}
	if (op == "timeout")
	{
		g_at.timeoutMs = na ? (unsigned)atoi(c.args[0].c_str()) : 30000;
		return true;
	}
	if (op == "log")
	{
		Say("%s", c.rest.c_str());
		// while bottrack runs: a mark row in its CSV at this moment (bot "mark:<text>", state "-")
		if (g_track.on && g_track.csv)
		{
			std::string text = c.rest;
			std::replace(text.begin(), text.end(), ',', ' ');
			fprintf(g_track.csv, "%.2f,mark:%s,0,0,0,0,0,-1,-,-1,0,0,0\n", TrackNow(), text.c_str());
		}
		return true;
	}
	if (op == "server-cinema" || op == "server-showhud")
	{
		// TDMGameControl::HandlePlayCinema(true, name): MID_PLAYVIDEO_MSG (SHARED/MsgIDs.h: 226),
		// Writebool(true), WriteString(name); TDMGameControl::HandleShowHUD(show): MID_SHOWHUD_MSG
		// (227), Writebool(show); to every client, MESSAGE_GUARANTEED
		ILTMessage_Write *pMsg = NULL;
		if (!g_pAutotestServer || !na || g_pAutotestServer->Common()->CreateMessage(pMsg) != LT_OK || !pMsg)
		{
			Fail(c, "no server to send from (a single play must be running) or no argument");
			return true;
		}
		pMsg->IncRef();
		if (op == "server-cinema")
		{
			pMsg->Writeuint8(226);
			pMsg->Writebool(true);
			pMsg->WriteString(c.args[0].c_str());
		}
		else
		{
			pMsg->Writeuint8(227);
			pMsg->Writebool(atoi(c.args[0].c_str()) != 0);
		}
		{
			CLTMsgRef_Read cRead(pMsg->Read());
			LTRESULT r = g_pAutotestServer->SendToClient(cRead, NULL, MESSAGE_GUARANTEED);
			Say("%s %s: sent to the clients (%s)", op.c_str(), c.args[0].c_str(), r == LT_OK ? "ok" : "failed");
		}
		pMsg->DecRef();
		return true;
	}
	if (op == "frameprof")
	{
		// frameprof start <file.csv> [<spike-ms> [<sample-interval-us>]] | frameprof stop [<label>]
		if (na && c.args[0] == "start")
		{
			const std::string csv = na > 1 ? ResolveOut(c.args[1]) : std::string();
			const double spikeMs = na > 2 ? atof(c.args[2].c_str()) : 25.0;
			const unsigned us = na > 3 ? (unsigned)atoi(c.args[3].c_str()) : 1000u;
			if (!ltmac_FrameProfStart(csv.c_str(), spikeMs, us, na > 1 ? c.args[1].c_str() : ""))
				Fail(c, "frameprof: no main thread");
			else
				Say("frameprof line %d: started (%s, spikes >= %g ms, sampling every %u us)", c.line, csv.c_str(), spikeMs, us);
			return true;
		}
		if (na && c.args[0] == "stop")
		{
			ltmac_FrameProfStop(na > 1 ? c.rest.substr(c.rest.find(c.args[1], 4)).c_str() : "");
			return true;
		}
		Fail(c, "usage: frameprof start <file.csv> [spike-ms [interval-us]] | frameprof stop [label]");
		return true;
	}
	if (op == "server-trigger")
	{
		// development stand-in for a world trigger's "msg <object> (<message>)": the in-process server
		// sends MID_TRIGGER (ObjectDLL ObjectMsgs.h: 1000) with the message to every object of that
		// name - or, when no object has the name, of that class - from the "Command Manager" (no
		// sender), as SendTriggerMsgToObject does (e.g. "server-trigger TDMGameControl AIALLKILL")
		// The ILTServer interface survives the single-play server. Before its first initialization
		// its function table is empty; after world teardown the server manager is gone.
		if (!g_pAutotestServer || !g_pServerMgr || !g_pAutotestServer->GetNextObject || na < 2)
		{
			Fail(c, "no server (a single play must be running) or usage: server-trigger <object|class> <message>");
			return true;
		}
		static std::string s_msg;   // read by the receiver during SendToObject
		s_msg = c.rest.substr(c.rest.find(c.args[1], c.args[0].size()));
		// the active and the inactive objects (a GameControl does not update)
		std::vector<HOBJECT> all, targets;
		for (HOBJECT h = g_pAutotestServer->GetNextObject(LTNULL); h; h = g_pAutotestServer->GetNextObject(h))
			all.push_back(h);
		for (HOBJECT h = g_pAutotestServer->GetNextInactiveObject(LTNULL); h; h = g_pAutotestServer->GetNextInactiveObject(h))
			all.push_back(h);
		char buf[256];
		// (native port) "player": the player's object (server-trigger player CANDAMAGE 0: the parkour
		// battery's trials, where a knife from below must not end a trial)
		if (_stricmp(c.args[0].c_str(), "player") == 0)
			if (HOBJECT hPlayer = ServerPlayer())
				targets.push_back(hPlayer);
		for (int pass = 0; pass < 2 && targets.empty(); ++pass)
			for (HOBJECT h : all)
			{
				buf[0] = 0;
				if (pass == 0)
					g_pAutotestServer->GetObjectName(h, buf, sizeof(buf));
				else if (HCLASS hc = g_pAutotestServer->GetObjectClass(h))
					g_pAutotestServer->GetClassName(hc, buf, sizeof(buf));
				if (_stricmp(buf, c.args[0].c_str()) == 0)
					targets.push_back(h);
			}
		if (targets.empty())
		{
			Fail(c, "no object or class \"%s\" among the server's %u objects", c.args[0].c_str(), (unsigned)all.size());
			return true;
		}
		for (HOBJECT h : targets)
		{
			ILTMessage_Write *pMsg = NULL;
			if (g_pAutotestServer->Common()->CreateMessage(pMsg) != LT_OK || !pMsg)
				break;
			pMsg->IncRef();
			pMsg->Writeuint32(1000);
			pMsg->Writeuint64((uint64)(uintptr_t)s_msg.c_str());
			{
				CLTMsgRef_Read cRead(pMsg->Read());
				g_pAutotestServer->SendToObject(cRead, LTNULL, h, 0);
			}
			pMsg->DecRef();
		}
		Say("server-trigger %s (%s): sent to %u object(s)", c.args[0].c_str(), s_msg.c_str(), (unsigned)targets.size());
		return true;
	}
	if (op == "bottrack")
	{
		// bottrack start <file.csv> [<interval-ms>] [player-only] | bottrack stop [<label>]
		if (na && c.args[0] == "start")
		{
			if (g_track.csv)
				fclose(g_track.csv);
			g_track = BotTrack();
			g_track.on = true;
			g_track.start = g_track.next = std::chrono::steady_clock::now();
			if (na > 2 && isdigit((unsigned char)c.args[2][0]))
				g_track.interval = atoi(c.args[2].c_str()) / 1000.0;
			g_track.playerOnly = std::find(c.args.begin(), c.args.end(), std::string("player-only")) != c.args.end();
			if (na > 1)
			{
				const std::string csv = ResolveOut(c.args[1]);
				g_track.csv = fopen(csv.c_str(), "w");
				if (g_track.csv)
					fprintf(g_track.csv, "t,bot,x,y,z,vy,vh,gap,state,nearest,los,stuck,dimsy,maxspeed,sp,local_vh,step_dt,overlap\n");
			}
			Say("bottrack line %d: started (every %.0f ms%s)", c.line, g_track.interval * 1000, g_track.playerOnly ? ", enemy: the player" : "");
			return true;
		}
		if (na && c.args[0] == "stop")
		{
			BotTrackReport(na > 1 ? c.args[1].c_str() : "");
			if (g_track.csv)
				fclose(g_track.csv);
			g_track.csv = NULL;
			g_track.on = false;
			return true;
		}
		Fail(c, "usage: bottrack start <file.csv> [interval-ms] [player-only] | bottrack stop [label]");
		return true;
	}
	if (op == "find-ledge")
	{
		// find-ledge [<min-drop> [<max-drop>]] [from <x> <y> <z>]: an edge near the player (or near the
		// feet position x y z) with a floor min..max below
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr ? ServerPlayer() : NULL;
		if (!hPlayer)
		{
			Fail(c, "no player (a single play must be running)");
			return true;
		}
		LTVector pos, dims;
		g_pAutotestServer->GetObjectPos(hPlayer, &pos);
		g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &dims);
		for (size_t i = 0; i + 3 < na; ++i)
			if (c.args[i] == "from")
				pos = LTVector((float)atof(c.args[i + 1].c_str()), (float)atof(c.args[i + 2].c_str()) + dims.y,
					(float)atof(c.args[i + 3].c_str()));
		const float minDrop = na > 0 && c.args[0] != "from" ? (float)atof(c.args[0].c_str()) : 120.0f;
		const float maxDrop = na > 1 && c.args[0] != "from" && c.args[1] != "from" ? (float)atof(c.args[1].c_str()) : 300.0f;
		g_ledge = Ledge();
		if (!FindLedge(pos, dims, minDrop, maxDrop, &g_ledge))
		{
			Fail(c, "no ledge with a %.0f..%.0f drop reachable from the player at (%.0f %.0f %.0f)", minDrop, maxDrop, pos.x, pos.y, pos.z);
			return true;
		}
		Say("find-ledge line %d: top (%.0f %.0f %.0f), bottom (%.0f %.0f %.0f) (feet), drop %.0f (player at %.0f %.0f %.0f)", c.line,
			g_ledge.top.x, g_ledge.top.y, g_ledge.top.z, g_ledge.bottom.x, g_ledge.bottom.y, g_ledge.bottom.z, g_ledge.drop,
			pos.x, pos.y, pos.z);
		return true;
	}
	if (op == "goto-ai")
	{
		// goto-ai [<distance>]: (development) the player through a TeleportPoint to <distance> (default
		// 250) units from the nearest living AI spawned since the last mark-objects, on the side the
		// player came from (on an objective map the AI waits along the way: a stand-in for walking
		// up to it; aim-ai then fights it)
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr && g_pAutotestServer->GetNextObject ? ServerPlayer() : NULL;
		if (!hPlayer)
		{
			Fail(c, "no player (a single play must be running)");
			return true;
		}
		const float dist = na ? (float)atof(c.args[0].c_str()) : 250.0f;
		LTVector pp, ap, best;
		g_pAutotestServer->GetObjectPos(hPlayer, &pp);
		std::vector<HOBJECT> v;
		ServerObjects(ServerClass("CAIObject"), &v);
		float bestDist = 1e30f;
		std::string bestName;
		for (HOBJECT h : v)
		{
			if (!IsAlive(h) || g_at.marked.count(h))
				continue;
			g_pAutotestServer->GetObjectPos(h, &ap);
			// (one on about the player's floor first: a sniper on a roof has no floor around it)
			const float score = (ap - pp).Mag() + (fabsf(ap.y - pp.y) > 150.0f ? 100000.0f : 0.0f);
			if (score < bestDist)
			{
				bestDist = score;
				best = ap;
				char name[64] = "";
				g_pAutotestServer->GetObjectName(h, name, sizeof(name));
				bestName = name;
			}
		}
		if (bestDist > 1e29f)
		{
            if (std::find(c.args.begin(), c.args.end(), std::string("soft")) != c.args.end()) {
                Say("goto-ai line %d: no living AI left; optional reposition skipped", c.line);
                return true;
            }
			if (TimedOut())
				Fail(c, "no living AI spawned since the last mark-objects");
			return false;
		}
		bestDist = (best - pp).Mag();
		// the spot: <distance> from the AI toward the player, else around it (8 directions), short of
		// the first wall on the way and with floor under it
		LTVector d0 = pp - best;
		d0.y = 0;
		if (d0.Mag() < 1.0f)
			d0 = LTVector(1, 0, 0);
		d0.Normalize();
		LTVector to = best;
		bool bFound = false;
		for (int k = 0; k < 8 && !bFound; ++k)
		{
			const float a = k * (kPi / 4.0f), ca = cosf(a), sa = sinf(a);
			const LTVector d(d0.x * ca - d0.z * sa, 0, d0.x * sa + d0.z * ca);
			IntersectQuery q;
			IntersectInfo info;
			q.m_From = best;
			q.m_To = best + d * dist;
			q.m_Flags = IGNORE_NONSOLID;
			float free = dist;
			if (g_pAutotestServer->IntersectSegment(&q, &info))
				free = (info.m_Point - best).Mag() - 48.0f;
			if (free < 80.0f)
				continue;
			const LTVector spot = best + d * free;
			q.m_From = spot;
			q.m_To = spot - LTVector(0, 300, 0);
			if (!g_pAutotestServer->IntersectSegment(&q, &info))
				continue;
			to = spot;
			bFound = true;
		}
		if (!bFound)
		{
			Fail(c, "no free floor around %s", bestName.c_str());
			return true;
		}
		std::string name;
		if (!AutotestTeleportPoint(to, &name))
		{
			Fail(c, "no TeleportPoint");
			return true;
		}
		SendTrigger(hPlayer, "TELEPORT " + name);
		Say("goto-ai line %d: player -> (%.0f %.0f %.0f), %.0f from %s (it was %.0f away)", c.line, to.x, to.y, to.z,
			(to - best).Mag(), bestName.c_str(), bestDist);
		return true;
	}
	if (op == "place")
	{
		// place player|bot[:<n>] ledge-top|ledge-bottom [<back>]|<x> <y> <z>: the player through a TeleportPoint
		// (CPlayerObj::Teleport, the client is told), a living bot (n-th, default the nearest to the
		// player) by its object position
		if (!g_pAutotestServer || !g_pServerMgr || na < 2)
		{
			Fail(c, "usage: place player|bot[:n] ledge-top|ledge-bottom|x y z (a single play must be running)");
			return true;
		}
		LTVector to;
		const bool bLeg = c.args[1] == "perch-leg";
		const bool bPerch = c.args[1] == "perch" || c.args[1] == "perch-foot" || c.args[1] == "perch-takeoff" || bLeg;
		// (native port: "<x> <y> <z> feet": the point is a feet position)
		const bool bFeetPoint = na >= 5 && c.args[4] == "feet";
		const bool bFeet = c.args[1] == "ledge-top" || c.args[1] == "ledge-bottom" || bPerch || bFeetPoint;
		if (bPerch)
		{
			if (!g_perch.found || (bLeg && (na < 3 || g_perch.legs.empty())))
			{
				Fail(c, "no find-perch result (perch-leg: place player perch-leg <k>, negative from the end)");
				return true;
			}
			if (bLeg)
			{
				const int n = (int)g_perch.legs.size(), k = atoi(c.args[2].c_str());
				to = g_perch.legs[std::max(0, std::min(n - 1, k < 0 ? n + k : k))].to;
			}
			else
				to = c.args[1] == "perch" ? g_perch.top : c.args[1] == "perch-foot" ? g_perch.foot : g_perch.takeoff;
		}
		else if (bFeetPoint)
			to = LTVector((float)atof(c.args[1].c_str()), (float)atof(c.args[2].c_str()), (float)atof(c.args[3].c_str()));
		else if (bFeet)
		{
			if (!g_ledge.found)
			{
				Fail(c, "no find-ledge result");
				return true;
			}
			to = c.args[1] == "ledge-top" ? g_ledge.top : g_ledge.bottom;
			// [<back>]: that many units back from the edge (negative: further out)
			if (na > 2)
				to = to - g_ledge.out * (float)atof(c.args[2].c_str());
		}
		else if (na >= 4)
			to = LTVector((float)atof(c.args[1].c_str()), (float)atof(c.args[2].c_str()), (float)atof(c.args[3].c_str()));
		else
		{
			Fail(c, "usage: place player|bot[:n] ledge-top|ledge-bottom|x y z");
			return true;
		}
		HOBJECT hPlayer = ServerPlayer();
		if (c.args[0] == "player")
		{
			if (bFeet && hPlayer)
			{
				LTVector dims;
				g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &dims);
				to.y += dims.y + 1;
			}
			std::string name;
			if (!hPlayer || !AutotestTeleportPoint(to, &name))
			{
				Fail(c, "no player or no TeleportPoint");
				return true;
			}
			SendTrigger(hPlayer, "TELEPORT " + name);
			Say("place line %d: player -> (%.0f %.0f %.0f) through %s", c.line, to.x, to.y, to.z, name.c_str());
			return true;
		}
		std::vector<HOBJECT> v, alive;
		ServerObjects(ServerClass("CAIObject"), &v);
		for (HOBJECT h : v)
			if (IsAlive(h))
				alive.push_back(h);
		if (alive.empty())
		{
			Fail(c, "no living bot");
			return true;
		}
		HOBJECT hBot = alive[0];
		size_t colon = c.args[0].find(':');
		if (colon != std::string::npos)
			hBot = alive[std::min(alive.size() - 1, (size_t)atoi(c.args[0].c_str() + colon + 1))];
		else if (hPlayer)
		{
			LTVector pp, bp;
			g_pAutotestServer->GetObjectPos(hPlayer, &pp);
			float best = 1e30f;
			for (HOBJECT h : alive)
			{
				g_pAutotestServer->GetObjectPos(h, &bp);
				if ((bp - pp).Mag() < best)
				{
					best = (bp - pp).Mag();
					hBot = h;
				}
			}
		}
		if (bFeet)
		{
			LTVector dims;
			g_pAutotestServer->Physics()->GetObjectDims(hBot, &dims);
			to.y += dims.y + 1;
		}
		g_pAutotestServer->SetObjectPos(hBot, &to);
		char name[64] = "";
		g_pAutotestServer->GetObjectName(hBot, name, sizeof(name));
		Say("place line %d: bot %s -> (%.0f %.0f %.0f)", c.line, name, to.x, to.y, to.z);
		return true;
	}
	if (op == "hold-bots")
	{
		// hold-bots on [<x> <y> <z>] | off: every living bot is put back at its position (or at the
		// point) every frame, so the player can be measured or placed without being caught
		if (!g_pAutotestServer || !g_pServerMgr || !na)
		{
			Fail(c, "usage: hold-bots on [x y z] | off (a single play must be running)");
			return true;
		}
		g_held.clear();
		if (c.args[0] == "on")
		{
			std::vector<HOBJECT> v;
			ServerObjects(ServerClass("CAIObject"), &v);
			for (HOBJECT h : v)
				if (IsAlive(h))
				{
					LTVector pos;
					g_pAutotestServer->GetObjectPos(h, &pos);
					if (na >= 4)
						pos = LTVector((float)atof(c.args[1].c_str()), (float)atof(c.args[2].c_str()), (float)atof(c.args[3].c_str()));
					// (native port: "on x y z feet": the point is a feet position)
					if (na >= 5 && c.args[4] == "feet")
					{
						LTVector dims;
						g_pAutotestServer->Physics()->GetObjectDims(h, &dims);
						pos.y += dims.y + 1;
					}
					g_held[ObjectKey(h)] = pos;
				}
		}
		Say("hold-bots line %d: %u bot(s) held", c.line, (unsigned)g_held.size());
		return true;
	}
	if (op == "log-physics")
	{
		if (auto logSpeed = (void (*)())ShellProbeSymbol("native_autotest_log_player_speed")) logSpeed();
		// log-physics: the player's and the bots' box (half dims), the world's gravity (the global force)
		if (!g_pAutotestServer || !g_pServerMgr)
		{
			Fail(c, "a single play must be running");
			return true;
		}
		LTVector force(0, 0, 0), dims(0, 0, 0);
		g_pAutotestServer->Physics()->GetGlobalForce(force);
		if (HOBJECT hPlayer = ServerPlayer())
			g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &dims);
		Say("log-physics line %d: world gravity (%.0f %.0f %.0f), player half dims (%.1f %.1f %.1f)", c.line, force.x, force.y,
			force.z, dims.x, dims.y, dims.z);
		std::vector<HOBJECT> v;
		ServerObjects(ServerClass("CAIObject"), &v);
		for (HOBJECT h : v)
			if (IsAlive(h))
			{
				g_pAutotestServer->Physics()->GetObjectDims(h, &dims);
				char name[64] = "";
				g_pAutotestServer->GetObjectName(h, name, sizeof(name));
				Say("log-physics line %d: bot %s half dims (%.1f %.1f %.1f)", c.line, name, dims.x, dims.y, dims.z);
			}
		return true;
	}
	if (op == "dump-heights")
	{
		// dump-heights <file.csv> [<cell>] [<x0> <z0> <x1> <z1>]: every column of the world box (or of the
		// rectangle) traced from the top down: up to three surfaces (y, normal y) per column, a top view
		// of the floors (containers, boxes, roofs) to find a way up
		if (!g_pAutotestServer || !g_pServerMgr || !na)
		{
			Fail(c, "usage: dump-heights file.csv [cell] [x0 z0 x1 z1] (a single play must be running)");
			return true;
		}
		LTVector mn, mx;
		g_pAutotestServer->GetWorldBox(mn, mx);
		const float cell = na > 1 ? std::max(4.0f, (float)atof(c.args[1].c_str())) : 32.0f;
		float x0 = mn.x, z0 = mn.z, x1 = mx.x, z1 = mx.z;
		if (na >= 6)
		{
			x0 = (float)atof(c.args[2].c_str());
			z0 = (float)atof(c.args[3].c_str());
			x1 = (float)atof(c.args[4].c_str());
			z1 = (float)atof(c.args[5].c_str());
		}
		const std::string path = ResolveOut(c.args[0]);
		FILE *f = fopen(path.c_str(), "w");
		if (!f)
		{
			Fail(c, "can't write %s", path.c_str());
			return true;
		}
		fprintf(f, "x,z,y1,n1,y2,n2,y3,n3\n");
		unsigned columns = 0;
		for (float x = x0; x <= x1; x += cell)
			for (float z = z0; z <= z1; z += cell)
			{
				fprintf(f, "%.0f,%.0f", x, z);
				float top = mx.y + 10;
				for (int k = 0; k < 3; ++k)
				{
					float y, n;
					if (!FloorAt(x, z, top, mn.y - 10, &y, &n))
						break;
					fprintf(f, ",%.1f,%.2f", y, n);
					top = y - 2;
				}
				fprintf(f, "\n");
				++columns;
			}
		fclose(f);
		Say("dump-heights line %d: %u columns (cell %.0f, world box (%.0f %.0f %.0f)..(%.0f %.0f %.0f)) -> %s", c.line, columns,
			cell, mn.x, mn.y, mn.z, mx.x, mx.y, mx.z, path.c_str());
		return true;
	}
	if (op == "find-perch")
	{
		// find-perch [<min-height> [<max-jump> [<radius>]]] [from <x> <y> <z>]: a floor that needs jumps
		// to get onto, <min-height> (default 80) above the player's feet (or the feet position x y z);
		// jumps up to <max-jump> (default 44) each, within <radius> (default 2500) of the start
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr ? ServerPlayer() : NULL;
		if (!hPlayer)
		{
			Fail(c, "no player (a single play must be running)");
			return true;
		}
		LTVector pos, dims;
		g_pAutotestServer->GetObjectPos(hPlayer, &pos);
		g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &dims);
		LTVector feet(pos.x, pos.y - dims.y, pos.z);
		float y0;
		if (FloorAt(pos.x, pos.z, pos.y, pos.y - dims.y - 200, &y0))
			feet.y = y0;
		// (native port: the words "from x y z", "to x y z" and "dump file" take their arguments along)
		std::vector<float> nums;
		PerchSearch o;
		for (size_t i = 0; i < na; ++i)
		{
			if ((c.args[i] == "from" || c.args[i] == "to") && i + 3 < na)
			{
				const LTVector v((float)atof(c.args[i + 1].c_str()), (float)atof(c.args[i + 2].c_str()), (float)atof(c.args[i + 3].c_str()));
				if (c.args[i] == "from")
					feet = v;
				else
				{
					o.hasTarget = true;
					o.target = v;
				}
				i += 3;
				continue;
			}
			if (c.args[i] == "dump" && i + 1 < na)
			{
				o.dump = c.args[++i];
				continue;
			}
			if (c.args[i] == "fall" && i + 1 < na)
			{
				o.maxDrop = std::max(1.0f, (float)atof(c.args[++i].c_str()));
				continue;
			}
			if (isdigit((unsigned char)c.args[i][0]) || c.args[i][0] == '-')
				nums.push_back((float)atof(c.args[i].c_str()));
		}
		o.minHeight = nums.size() > 0 ? nums[0] : 80.0f;
		o.maxJump = nums.size() > 1 ? nums[1] : 44.0f;
		o.radius = nums.size() > 2 ? nums[2] : 2500.0f;
		o.minDrop = nums.size() > 3 ? nums[3] : 60.0f;
		o.minJumps = nums.size() > 4 ? (int)nums[4] : 1;
		const float minHeight = o.minHeight, maxJump = o.maxJump, radius = o.radius;
		const int minJumps = o.minJumps;
		const bool bSoft = std::find(c.args.begin(), c.args.end(), std::string("soft")) != c.args.end();
		o.isolated = std::find(c.args.begin(), c.args.end(), std::string("isolated")) != c.args.end();
		o.gaps = std::find(c.args.begin(), c.args.end(), std::string("gaps")) != c.args.end();
		Perch found;
		if (!FindPerch(feet, dims, o, &found))
		{
			// soft: the last perch stays
			if (bSoft)
			{
				// (a given spot that cannot be reached: no perch, so a walk-perch does not walk an old way)
				if (o.hasTarget)
				{
					g_perch = Perch();
					Say("find-perch line %d: no way from (%.0f %.0f %.0f) to (%.0f %.0f %.0f); no perch", c.line, feet.x, feet.y,
						feet.z, o.target.x, o.target.y, o.target.z);
				}
				else
					Say("find-perch line %d: none with %d jump(s) %.0f above (%.0f %.0f %.0f); the last perch stays", c.line, minJumps,
						minHeight, feet.x, feet.y, feet.z);
			}
			else
				Fail(c, "no perch %.0f above (%.0f %.0f %.0f) with jumps up to %.0f within %.0f", minHeight, feet.x, feet.y, feet.z,
					maxJump, radius);
			return true;
		}
		g_perch = found;
		Say("find-perch line %d: perch (%.0f %.0f %.0f), %.0f above the start (%.0f %.0f %.0f), %d jump(s) (%d across a gap); foot "
			"(%.0f %.0f %.0f), last take-off (%.0f %.0f %.0f)", c.line, g_perch.top.x, g_perch.top.y, g_perch.top.z, g_perch.height, feet.x,
			feet.y, feet.z, g_perch.jumps, g_perch.gapJumps, g_perch.foot.x, g_perch.foot.y, g_perch.foot.z, g_perch.takeoff.x,
			g_perch.takeoff.y, g_perch.takeoff.z);
		return true;
	}
	if (op == "walk-to")
	{
		// walk-to <x> <y> <z> <ms> [<radius>] [jump <d>] [crouch] [dash] [soft]: the player walks to the
		// point (y: the feet height; reached within <radius>, default 24, on the floor plane and 40 in
		// height), W held while the view is turned onto it
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr ? ServerPlayer() : NULL;
		// the point: x y z, or perch / perch-foot / perch-takeoff (the last find-perch)
		const bool bPerchTarget = na > 0 && (c.args[0] == "perch" || c.args[0] == "perch-foot" || c.args[0] == "perch-takeoff");
		const size_t a0 = bPerchTarget ? 1 : 3;
		if (na < a0 + 1 || !hPlayer || (bPerchTarget && !g_perch.found))
		{
			Fail(c, "usage: walk-to x y z|perch|perch-foot|perch-takeoff ms [radius] [jump d] [crouch] [dash] [soft] (a single play "
				"must be running, find-perch before a perch point)");
			return true;
		}
		const LTVector target = bPerchTarget ? (c.args[0] == "perch" ? g_perch.top : c.args[0] == "perch-foot" ? g_perch.foot : g_perch.takeoff)
			: LTVector((float)atof(c.args[0].c_str()), (float)atof(c.args[1].c_str()), (float)atof(c.args[2].c_str()));
		const int ms = atoi(c.args[a0].c_str());
		float radius = 24.0f, jumpDist = -1.0f;
		bool bCrouch = false, bDash = false, bSoft = false;
		if (na > a0 + 1 && isdigit((unsigned char)c.args[a0 + 1][0]))
			radius = (float)atof(c.args[a0 + 1].c_str());
		for (size_t i = a0 + 1; i < na; ++i)
		{
			if (c.args[i] == "jump" && i + 1 < na)
				jumpDist = (float)atof(c.args[i + 1].c_str());
			bCrouch = bCrouch || c.args[i] == "crouch";
			bDash = bDash || c.args[i] == "dash";
			bSoft = bSoft || c.args[i] == "soft";
		}
		if (g_at.step == 0)
		{
			WalkToBegin(bDash);
			g_at.step = 1;
		}
		const int r = WalkToFrame(c.line, hPlayer, target, ms, radius, jumpDist, bCrouch);
		if (r == 2 && !bSoft)
			Fail(c, "(%.0f %.0f %.0f) not reached in %d ms", target.x, target.y, target.z, ms);
		return r != 0;
	}
	if (op == "walk-perch")
	{
		// walk-perch <ms> [dash] [soft]: the player walks the last find-perch's way from its start to the
		// perch: straight legs between its turns, a jump (space once within a cell of the landing) onto
		// each ledge on the way; <ms> per leg
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr ? ServerPlayer() : NULL;
		const bool bSoft = std::find(c.args.begin(), c.args.end(), std::string("soft")) != c.args.end();
		if (na && hPlayer && bSoft && (!g_perch.found || g_perch.legs.empty()))
		{
			// (soft: no way found, nothing to walk; held bots are let go when asked to)
			if (std::find(c.args.begin(), c.args.end(), std::string("release")) != c.args.end())
				g_held.clear();
			Say("walk-perch line %d: no perch, nothing walked", c.line);
			return true;
		}
		if (!na || !hPlayer || !g_perch.found || g_perch.legs.empty())
		{
			Fail(c, "usage: walk-perch ms [dash] [soft] (after a find-perch)");
			return true;
		}
		const int ms = atoi(c.args[0].c_str());
		const bool bDash = std::find(c.args.begin(), c.args.end(), std::string("dash")) != c.args.end();
		static size_t s_leg = 0;
		static int s_release = -1;
		static int s_retries = 0;
		// "release <k>": the held bots are let go as leg k begins (native port: parkour battery)
		auto release = [&]() {
			if (s_release >= 0 && (size_t)s_release == s_leg && !g_held.empty())
			{
				g_held.clear();
				Say("walk-perch line %d: bots released as leg %u begins", c.line, (unsigned)s_leg);
			}
		};
		if (g_at.step == 0)
		{
			// "from <k>": begin with leg k (negative from the end; the player placed at leg k-1 before)
			s_leg = 0;
			s_release = -1;
			s_retries = 0;
			for (size_t i = 0; i + 1 < na; ++i)
				if (c.args[i] == "from")
				{
					const int n = (int)g_perch.legs.size(), k = atoi(c.args[i + 1].c_str());
					s_leg = (size_t)std::max(0, std::min(n - 1, k < 0 ? n + k : k));
				}
				else if (c.args[i] == "release")
				{
					const int n = (int)g_perch.legs.size(), k = atoi(c.args[i + 1].c_str());
					s_release = std::max(0, std::min(n - 1, k < 0 ? n + k : k));
				}
			g_at.step = 1;
			WalkToBegin(bDash);
			Say("walk-perch line %d: %u legs to (%.0f %.0f %.0f)", c.line, (unsigned)g_perch.legs.size(), g_perch.top.x, g_perch.top.y,
				g_perch.top.z);
			release();
		}
		// (native port) a walking leg is passed when the player already stands on the next leg's level
		// over its point (stairs whose top lies under a walkway), next to the next point, or when he has
		// been close to its point for a second without getting closer (a rail, a corner)
		static float s_best = 1e30f;
		static std::chrono::steady_clock::time_point s_bestAt;
		static size_t s_bestLeg = (size_t)-1;
		if (g_at.step == 1)
		{
			s_bestLeg = (size_t)-1;
			g_at.step = 2;
		}
		if (!g_perch.legs[s_leg].jump ? s_leg + 1 < g_perch.legs.size() : g_walkTo.jumped)
		{
			const PerchLeg &cur = g_perch.legs[s_leg], &next = g_perch.legs[std::min(s_leg + 1, g_perch.legs.size() - 1)];
			LTVector pos, dims;
			g_pAutotestServer->GetObjectPos(hPlayer, &pos);
			g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &dims);
			const float feet = pos.y - dims.y;
			const float fc = sqrtf((pos.x - cur.to.x) * (pos.x - cur.to.x) + (pos.z - cur.to.z) * (pos.z - cur.to.z));
			const float fn = sqrtf((pos.x - next.to.x) * (pos.x - next.to.x) + (pos.z - next.to.z) * (pos.z - next.to.z));
			const auto now = std::chrono::steady_clock::now();
			if (s_bestLeg != s_leg || fc < s_best - 4)
			{
				s_bestLeg = s_leg;
				s_best = fc;
				s_bestAt = now;
			}
			const char *why = NULL;
			if (cur.jump)
			{
				// a jump leg: landed on the landing's level close to its point and no closer for 0.6 s (the
				// box against the next face, a small top)
				if (FeetGap(pos, dims) <= 2 && fabsf(feet - cur.to.y) < 16 && fc < 40 && now - s_bestAt > std::chrono::milliseconds(600))
					why = "landed close, no closer for 0.6 s";
			}
			else if (fc < 24 && fabsf(feet - cur.to.y) >= 16 && fabsf(feet - next.to.y) < 16)
				why = "on the next level over it";
			else if (!next.jump && fn < 40 && fabsf(feet - next.to.y) < 16)
				why = "at the next point";
			else if (fc < 48 && fabsf(feet - cur.to.y) < 20 && now - s_bestAt > std::chrono::seconds(1))
				why = "close, no closer for 1 s";
			if (why)
			{
				Say("walk-perch line %d: leg %u to (%.0f %.0f %.0f) passed (%s), player feet (%.0f %.0f %.0f)", c.line, (unsigned)s_leg, cur.to.x,
					cur.to.y, cur.to.z, why, pos.x, feet, pos.z);
				if (++s_leg >= g_perch.legs.size())
				{
					WalkToRelease();
					Say("walk-perch line %d: on the perch", c.line);
					if (s_release >= 0 && !g_held.empty())
					{
						g_held.clear();
						Say("walk-perch line %d: bots released at the end of the walk", c.line);
					}
					return true;
				}
				WalkToBegin(bDash);
				release();
				return false;
			}
		}
		const PerchLeg &leg = g_perch.legs[s_leg];
		// (native port) a jump up that fell short (he is back on the floor he left, under the ledge): the
		// run-up again, from the leg that leads to the press point (twice at most per walk)
		if (leg.jump && !leg.gap && s_leg > 0 && g_walkTo.jumped && g_walkTo.airborne && s_retries < 2)
		{
			LTVector pos, dims;
			g_pAutotestServer->GetObjectPos(hPlayer, &pos);
			g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &dims);
			const float feet = pos.y - dims.y, takeoffY = g_perch.legs[s_leg - 1].to.y;
			if (FeetGap(pos, dims) <= 2 && fabsf(feet - leg.to.y) >= 16 && fabsf(feet - takeoffY) < 16)
			{
				size_t back = s_leg - 1;
				if (s_leg >= 2 && !g_perch.legs[s_leg - 2].jump && fabsf(g_perch.legs[s_leg - 2].to.y - takeoffY) < 16)
					back = s_leg - 2;
				++s_retries;
				Say("walk-perch line %d: the jump of leg %u fell short, player feet (%.0f %.0f %.0f): again from leg %u (retry %d)", c.line,
					(unsigned)s_leg, pos.x, feet, pos.z, (unsigned)back, s_retries);
				WalkToRelease();
				s_leg = back;
				WalkToBegin(bDash);
				return false;
			}
		}
		// a jump up of more than 42 gets the crouch (the player's crouch jump: 10 more; native port: not from 30 any more, the
		// duck clamps his speed in the air, a plain jump of up to 42 at full speed gets over the edge better)
		const bool bCrouchJump = leg.jump && !leg.gap && s_leg > 0 && leg.to.y - g_perch.legs[s_leg - 1].to.y > 42;
		// the leg up to a take-off ends a little early (still running), the jump leg presses space at once
		const bool bNextJump = s_leg + 1 < g_perch.legs.size() && g_perch.legs[s_leg + 1].jump;
		const int r = WalkToFrame(c.line, hPlayer, leg.to, ms, leg.jump ? 24.0f : bNextJump ? 36.0f : 18.0f, leg.jump ? leg.jumpDist : -1.0f, bCrouchJump,
			s_leg + 1 < g_perch.legs.size(), leg.jump ? &leg : NULL);
		if (r == 0)
			return false;
		// (a walk that ends before leg <release> still lets the bots go)
		auto releaseAtEnd = [&]() {
			if (s_release >= 0 && !g_held.empty())
			{
				g_held.clear();
				Say("walk-perch line %d: bots released at the end of the walk", c.line);
			}
		};
		if (r == 2)
		{
			if (!bSoft)
				Fail(c, "leg %u to (%.0f %.0f %.0f) not walked in %d ms", (unsigned)s_leg, leg.to.x, leg.to.y, leg.to.z, ms);
			releaseAtEnd();
			return true;
		}
		if (++s_leg >= g_perch.legs.size())
		{
			Say("walk-perch line %d: on the perch", c.line);
			releaseAtEnd();
			return true;
		}
		WalkToBegin(bDash);
		release();
		return false;
	}
	if (op == "wait-reach")
	{
		// (native port: parkour battery) wait-reach <ms> <radius> <dy> [<label>]: a trial of the bots'
		// climbing: done when a living bot is within <radius> of the player on the floor plane with its
		// feet within <dy> of his and on a floor (on his level, not passing it in a jump), or when the player dies (a knife); after <ms> it is
		// not reached. Never fails; one line with the result: "reached <s>", "killed <s>" or
		// "not-reached <s>" with the closest the bot came (and when), when its feet first were on his
		// level, its highest feet and where it ended.
		// (native port) "hold <ms>": reached only once the bot has stood there that long without a break
		// (the strict rule of the parkour battery: 500); its time is when the hold was done, "from" when
		// it began. A kill is logged as "killed" (the battery makes the player undamageable first).
		static std::chrono::steady_clock::time_point s_start;
		static float s_closest, s_closestAt, s_levelAt, s_top, s_onSince, s_onLongest, s_levelClosest;
		static LTVector s_playerStart;
		static bool s_playerMoved;
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr && g_pAutotestServer->GetNextObject ? ServerPlayer() : NULL;
		if (na < 3 || !hPlayer)
		{
			Fail(c, "usage: wait-reach ms radius dy [label] [hold ms] (a single play must be running)");
			return true;
		}
		const int ms = atoi(c.args[0].c_str());
		const float radius = (float)atof(c.args[1].c_str()), level = (float)atof(c.args[2].c_str());
		const char *label = na > 3 && c.args[3] != "hold" ? c.args[3].c_str() : "-";
		float holdS = 0;
		for (size_t i = 3; i + 1 < na; ++i)
			if (c.args[i] == "hold")
				holdS = (float)atof(c.args[i + 1].c_str()) / 1000.0f;
		const auto now = std::chrono::steady_clock::now();
		LTVector pp, pd;
		g_pAutotestServer->GetObjectPos(hPlayer, &pp);
		g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &pd);
		const LTVector pf(pp.x, pp.y - pd.y, pp.z);
		if (g_at.step == 0)
		{
			g_at.step = 1;
			s_start = now;
			s_closest = 1e30f;
			s_closestAt = s_levelAt = -1;
			s_top = -1e30f;
			s_onSince = -1;
			s_onLongest = 0;
			s_levelClosest = 1e30f;
			s_playerStart = pf;
			s_playerMoved = false;
			g_lastReached = false;
		}
		const float t = std::chrono::duration<float>(now - s_start).count();
		if (CurrentGameState() != 1)
		{
			Say("wait-reach line %d: %s stopped %.1f: the game is no longer playing (%s)", c.line, label, t, GameStateName(CurrentGameState()).c_str());
			return true;
		}
		if (!IsAlive(hPlayer))
		{
			// (native port: the nearest bot's feet against his, a kill from below shows here)
			float nearFlat = -1, nearDy = 0;
			std::vector<HOBJECT> kv;
			ServerObjects(ServerClass("CAIObject"), &kv);
			for (HOBJECT h : kv)
			{
				LTVector bp, bd;
				g_pAutotestServer->GetObjectPos(h, &bp);
				g_pAutotestServer->Physics()->GetObjectDims(h, &bd);
				const float f = sqrtf((bp.x - pf.x) * (bp.x - pf.x) + (bp.z - pf.z) * (bp.z - pf.z));
				if (IsAlive(h) && (nearFlat < 0 || f < nearFlat))
				{
					nearFlat = f;
					nearDy = bp.y - bd.y - pf.y;
				}
			}
			g_lastReached = holdS <= 0;
			Say("wait-reach line %d: %s killed %.1f: the player died, player feet (%.0f %.0f %.0f), the nearest bot %.0f away, %.0f higher", c.line,
				label, t, pf.x, pf.y, pf.z, nearFlat, nearDy);
			return true;
		}
		const float pmx = pf.x - s_playerStart.x, pmz = pf.z - s_playerStart.z;
		if (!s_playerMoved && (sqrtf(pmx * pmx + pmz * pmz) > 48 || fabsf(pf.y - s_playerStart.y) > 24))
		{
			s_playerMoved = true;
			Say("wait-reach line %d: %s the player left his place at %.1f: feet (%.0f %.0f %.0f), was (%.0f %.0f %.0f)", c.line, label, t, pf.x,
				pf.y, pf.z, s_playerStart.x, s_playerStart.y, s_playerStart.z);
		}
		std::vector<HOBJECT> v;
		ServerObjects(ServerClass("CAIObject"), &v);
		LTVector last(0, 0, 0);
		float lastFlat = -1;
		bool onNow = false;
		for (HOBJECT h : v)
		{
			if (!IsAlive(h))
				continue;
			LTVector bp, bd;
			g_pAutotestServer->GetObjectPos(h, &bp);
			g_pAutotestServer->Physics()->GetObjectDims(h, &bd);
			const LTVector bf(bp.x, bp.y - bd.y, bp.z);
			const float flat = sqrtf((bf.x - pf.x) * (bf.x - pf.x) + (bf.z - pf.z) * (bf.z - pf.z)), dy = bf.y - pf.y;
			if (flat < s_closest)
			{
				s_closest = flat;
				s_closestAt = t;
			}
			s_top = std::max(s_top, bf.y);
			// (on his level: a floor under the bot's centre at its feet, not passing it in a jump and not
			// pressed against the ledge's face with a corner of the box over its top)
			float underY;
			const bool grounded = FloorAt(bf.x, bf.z, bf.y + 4, bf.y - 6, &underY);
			if (fabsf(dy) <= level && grounded && s_levelAt < 0)
				s_levelAt = t;
			if (fabsf(dy) <= level && grounded)
				s_levelClosest = std::min(s_levelClosest, flat);
			if (flat <= radius && fabsf(dy) <= level && grounded)
			{
				onNow = true;
				if (s_onSince < 0)
					s_onSince = t;
				s_onLongest = std::max(s_onLongest, t - s_onSince);
				if (t - s_onSince >= holdS)
				{
					g_lastReached = true;
					Say("wait-reach line %d: %s reached %.1f: bot feet (%.0f %.0f %.0f), player feet (%.0f %.0f %.0f), %.0f apart, %.0f higher, "
						"on his level from %.1f", c.line, label, t, bf.x, bf.y, bf.z, pf.x, pf.y, pf.z, flat, dy, s_onSince);
					return true;
				}
				last = bf;
				lastFlat = flat;
				continue;
			}
			last = bf;
			lastFlat = flat;
		}
		// (the hold broken: no bot there this frame)
		if (!onNow)
			s_onSince = -1;
		if (t * 1000 >= ms)
		{
			Say("wait-reach line %d: %s not-reached %.1f: closest %.0f at %.1f, on his level first at %.1f, highest bot feet %.0f (player %.0f), "
				"bot ends at (%.0f %.0f %.0f), %.0f apart, %.0f higher; closest on his level %.0f, longest there %.1f s", c.line, label, t,
				s_closest > 1e29f ? -1.0f : s_closest, s_closestAt, s_levelAt, s_top < -1e29f ? 0.0f : s_top, pf.y, last.x, last.y, last.z,
				lastFlat, last.y - pf.y, s_levelClosest > 1e29f ? -1.0f : s_levelClosest, s_onLongest);
			return true;
		}
		return false;
	}
	if (op == "wait-alive")
	{
		// (native port: parkour battery) wait-alive <ms>: waits until the player is alive (respawned after
		// a knife), at most <ms>; never fails
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr && g_pAutotestServer->GetNextObject ? ServerPlayer() : NULL;
		static std::chrono::steady_clock::time_point s_start;
		if (g_at.step == 0)
		{
			s_start = std::chrono::steady_clock::now();
			g_at.step = 1;
		}
		const long elapsed = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - s_start).count();
		if (hPlayer && IsAlive(hPlayer))
		{
			if (elapsed > 100)
				Say("wait-alive line %d: the player is alive again after %ld ms", c.line, elapsed);
			return true;
		}
		if (elapsed >= (na ? atoi(c.args[0].c_str()) : 20000))
		{
			Say("wait-alive line %d: the player is still dead after %ld ms", c.line, elapsed);
			return true;
		}
		return false;
	}
	if (op == "skip-unless-reached")
	{
		// skip-unless-reached <n>: the next <n> commands run only when the last wait-reach reached
		const size_t n = na ? (size_t)std::max(0, atoi(c.args[0].c_str())) : 1;
		if (!g_lastReached)
		{
			g_at.pc = std::min(g_at.pc + n, g_at.cmds.size() - 1);
			Say("skip-unless-reached line %d: not reached, %u command(s) skipped", c.line, (unsigned)n);
		}
		return true;
	}
	if (op == "at-spot")
	{
		// at-spot <x> <y> <z> <radius> <dy> [<label>]: whether the player's feet are on the point
		// (within <radius> on the floor plane and <dy> in height); logs, never fails
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr ? ServerPlayer() : NULL;
		if (na < 5 || !hPlayer)
		{
			Fail(c, "usage: at-spot x y z radius dy [label] (a single play must be running)");
			return true;
		}
		const LTVector at((float)atof(c.args[0].c_str()), (float)atof(c.args[1].c_str()), (float)atof(c.args[2].c_str()));
		LTVector pp, pd;
		g_pAutotestServer->GetObjectPos(hPlayer, &pp);
		g_pAutotestServer->Physics()->GetObjectDims(hPlayer, &pd);
		const float feet = pp.y - pd.y, flat = sqrtf((pp.x - at.x) * (pp.x - at.x) + (pp.z - at.z) * (pp.z - at.z));
		const bool on = flat <= atof(c.args[3].c_str()) && fabsf(feet - at.y) <= atof(c.args[4].c_str()) && IsAlive(hPlayer);
		Say("at-spot line %d: %s %s: player feet (%.0f %.0f %.0f), %.0f from (%.0f %.0f %.0f), %.0f higher", c.line, na > 5 ? c.args[5].c_str() : "-",
			on ? "on" : "off", pp.x, feet, pp.z, flat, at.x, at.y, at.z, feet - at.y);
		g_lastAtSpot = on;
		return true;
	}
	if (op == "skip-if-on")
	{
		// skip-if-on <n>: the next <n> commands are skipped when the last at-spot found the player on it
		// (a second try of a walk only when the first one did not get there)
		const size_t n = na ? (size_t)std::max(0, atoi(c.args[0].c_str())) : 1;
		if (g_lastAtSpot)
		{
			g_at.pc = std::min(g_at.pc + n, g_at.cmds.size() - 1);
			Say("skip-if-on line %d: on the spot, %u command(s) skipped", c.line, (unsigned)n);
		}
		return true;
	}
	if (op == "expect-near")
	{
		// expect-near <class> <radius>: wait until a living object of the class is within radius of the player
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr && g_pAutotestServer->GetNextObject ? ServerPlayer() : NULL;
		if (hPlayer && na >= 2)
		{
			LTVector pp, bp;
			g_pAutotestServer->GetObjectPos(hPlayer, &pp);
			std::vector<HOBJECT> v;
			SpecObjects(c.args[0], &v);
			for (HOBJECT h : v)
			{
				if (!IsAlive(h))
					continue;
				g_pAutotestServer->GetObjectPos(h, &bp);
				if ((bp - pp).Mag() <= atof(c.args[1].c_str()))
				{
					Say("expect-near line %d: %s at (%.0f %.0f %.0f), %.0f from the player at (%.0f %.0f %.0f)", c.line,
						c.args[0].c_str(), bp.x, bp.y, bp.z, (bp - pp).Mag(), pp.x, pp.y, pp.z);
					return true;
				}
			}
		}
		if (TimedOut())
			Fail(c, "no living %s within %s of the player in %u ms", na ? c.args[0].c_str() : "?", na > 1 ? c.args[1].c_str() : "?", g_at.timeoutMs);
		return false;
	}
	if (op == "show-ai")
	{
		// show-ai <n> <ms> [<distance> [<turn>]]: the n-th living AI (in name order; n wraps around) is
		// held <distance> (default 110) units in front of the view, on the player's floor, facing the
		// view turned by <turn> degrees (180: its back), for <ms> (teleported every frame): the next
		// screenshot shows that bot up close (what it wears). A running AI moves away within a frame:
		// freeze them first ("server-trigger TDMGameControl AIFREEZE 1"). Development stand-in for
		// walking up to a bot.
		static HOBJECT s_hShow = NULL;
		static LTVector s_showFrom;
		static LTRotation s_showFromRot;
		static std::chrono::steady_clock::time_point s_showStart;
		if (na < 2 || !g_pAutotestServer)
		{
			Fail(c, "usage: show-ai n ms [distance [turn]] (a single play must be running)");
			return true;
		}
		if (!g_pServerMgr || !g_pAutotestServer->GetNextObject)
		{
			// the single play's world ended under it (the player died, the mission ended)
			g_at.showBack = NULL;
			Fail(c, "the single play ended (screen %s, game state %s)", ScreenName(CurrentScreen()).c_str(),
				GameStateName(CurrentGameState()).c_str());
			return true;
		}
		const float dist = na > 2 ? (float)atof(c.args[2].c_str()) : 110.0f;
		const float turn = na > 3 ? (float)atof(c.args[3].c_str()) * kPi / 180.0f : 0.0f;
		if (g_at.step == 0)
		{
			// "new" (after the numbers): only AI that is not among those of the last mark-objects (the
			// spawned enemies, not a world's placeholder AI parked out of the way)
			const bool bOnlyNew = std::find(c.args.begin(), c.args.end(), std::string("new")) != c.args.end();
			std::vector<HOBJECT> v, alive;
			ServerObjects(ServerClass("CAIObject"), &v);
			for (HOBJECT h : v)
				if (IsAlive(h) && !(bOnlyNew && g_at.marked.count(h)))
					alive.push_back(h);
			if (alive.empty())
			{
				if (TimedOut())
					Fail(c, "no living AI");
				return TimedOut();   // all dead: wait for a respawn (within the timeout)
			}
			std::vector<std::pair<std::string, HOBJECT> > named;
			for (HOBJECT h : alive)
			{
				char name[64] = "";
				g_pAutotestServer->GetObjectName(h, name, sizeof(name));
				named.push_back(std::make_pair(std::string(name), h));
			}
			std::sort(named.begin(), named.end());
			const size_t i = (size_t)atoi(c.args[0].c_str()) % named.size();
			s_hShow = named[i].second;
			if (g_at.showBack && g_at.showBack != s_hShow && ServerObjectExists(g_at.showBack, ServerClass("CAIObject")))
			{
				// the one shown before goes back first (show-ai right after show-ai)
				g_pAutotestServer->TeleportObject(g_at.showBack, &g_at.showBackPos);
				g_pAutotestServer->SetObjectRotation(g_at.showBack, &g_at.showBackRot);
			}
			if (g_at.showBack == s_hShow)
			{
				s_showFrom = g_at.showBackPos;   // the same one again: its place before the first show-ai
				s_showFromRot = g_at.showBackRot;
			}
			else
			{
				g_pAutotestServer->GetObjectPos(s_hShow, &s_showFrom);
				g_pAutotestServer->GetObjectRotation(s_hShow, &s_showFromRot);
			}
			g_at.showBack = NULL;
			s_showStart = std::chrono::steady_clock::now();
			Say("show-ai line %d: %s (%u living AI)", c.line, named[i].first.c_str(), (unsigned)named.size());
			g_at.step = 1;
		}
		if (!ServerObjectExists(s_hShow, ServerClass("CAIObject")) || !IsAlive(s_hShow))
		{
			Say("show-ai line %d: the AI died or was removed", c.line);
			return true;
		}
		CameraInstance *pCam = ViewCamera();
		HOBJECT hPlayer = ServerPlayer();
		LTVector vPlayer;
		if (pCam && hPlayer && g_pAutotestServer->GetObjectPos(hPlayer, &vPlayer) == LT_OK)
		{
			LTVector fwd = pCam->m_Rotation.Forward();
			fwd.y = 0;
			if (fwd.Mag() > 0.01f)
			{
				fwd.Normalize();
				LTVector pos = pCam->GetPos() + fwd * dist;
				pos.y = vPlayer.y;
				g_pAutotestServer->TeleportObject(s_hShow, &pos);
				const float ct = cosf(turn), st = sinf(turn);
				LTRotation rot(LTVector(-(fwd.x * ct + fwd.z * st), 0, -(fwd.z * ct - fwd.x * st)), LTVector(0, 1, 0));
				g_pAutotestServer->SetObjectRotation(s_hShow, &rot);
			}
		}
		const long elapsed = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - s_showStart).count();
		if (elapsed < atoi(c.args[1].c_str()))
			return false;
		// back where it was after the screenshot that follows (a frozen AI would stay in the next one's way)
		g_at.showBack = s_hShow;
		g_at.showBackPos = s_showFrom;
		g_at.showBackRot = s_showFromRot;
		return true;
	}
	if (op == "mark-objects")
	{
		// mark-objects <class>: the objects of the class now; a later "expect-objects ... new" counts
		// only those that are not among them (the world's own AI vs. a wave spawned after the start)
		std::vector<HOBJECT> v;
		ServerObjects(na ? ServerClass(c.args[0].c_str()) : NULL, &v);
		g_at.marked.clear();
		g_at.marked.insert(v.begin(), v.end());
		Say("mark-objects line %d: %u %s", c.line, (unsigned)v.size(), na ? c.args[0].c_str() : "");
		return true;
	}
	if (op == "expect-objects" || op == "log-objects")
	{
		// expect-objects <class> <min> [<max>] [alive] [new]: waits until the server has min..max objects
		// of the class (a kind of it; "alive": only those with USRFLG_ALIVE, the living characters;
		// "new": only those that did not exist when the command started - spawned since, a wave)
		if (g_pAutotestServer && g_pAutotestServer->GetNextObject && !g_pServerMgr)
		{
			// (the single play's world ended under it: the player died or the mission ended)
			Fail(c, "the single play ended (screen %s, game state %s)", ScreenName(CurrentScreen()).c_str(),
				GameStateName(CurrentGameState()).c_str());
			return true;
		}
		HCLASS hClass = na ? SpecClass(c.args[0]) : NULL;
		if (!hClass)
		{
			if (TimedOut())
				Fail(c, "no server (a single play must be running) or no class \"%s\"", na ? c.args[0].c_str() : "");
			return false;
		}
		std::vector<HOBJECT> v;
		SpecObjects(c.args[0], &v);
		bool bAlive = std::find(c.args.begin(), c.args.end(), std::string("alive")) != c.args.end();
		bool bNew = std::find(c.args.begin(), c.args.end(), std::string("new")) != c.args.end();
		if (g_at.step == 0)
		{
			// "new": against the objects of the last mark-objects, else those of this moment
			g_steer.seen.clear();
			if (bNew)
			{
				if (g_at.marked.empty())
					g_steer.seen.insert(v.begin(), v.end());
				else
					g_steer.seen = g_at.marked;
			}
			g_at.step = 1;
		}
		int n = 0;
		LTVector vPlayer(0, 0, 0);
		if (HOBJECT hPlayer = ServerPlayer())
			g_pAutotestServer->GetObjectPos(hPlayer, &vPlayer);
		for (HOBJECT h : v)
		{
			if ((bAlive && !IsAlive(h)) || (bNew && g_steer.seen.count(h)))
				continue;
			++n;
			if (op == "log-objects")
			{
				LTVector pos;
				g_pAutotestServer->GetObjectPos(h, &pos);
				char name[64] = "", model[256] = "", skin[256] = "";
				g_pAutotestServer->GetObjectName(h, name, sizeof(name));
				uint32 type = OT_NORMAL;
				g_pAutotestServer->Common()->GetObjectType(h, &type);
				if (type == OT_MODEL)
					g_pAutotestServer->GetModelFilenames(h, model, sizeof(model), skin, sizeof(skin));
				Say("log-objects line %d: %s \"%s\" at (%.0f %.0f %.0f), %.0f from the player%s%s%s", c.line,
					ServerClassName(h).c_str(), name, pos.x, pos.y, pos.z, (pos - vPlayer).Mag(), IsAlive(h) ? ", alive" : "",
					model[0] ? ", model " : "", model);
			}
		}
		if (op == "log-objects")
		{
			Say("log-objects line %d: %d %s", c.line, n, c.args[0].c_str());
			return true;
		}
		int nMin = na > 1 ? atoi(c.args[1].c_str()) : 1;
		int nMax = na > 2 && isdigit((unsigned char)c.args[2][0]) ? atoi(c.args[2].c_str()) : 1 << 30;
		const char *pWhat = bNew ? (bAlive ? "new living " : "new ") : bAlive ? "living " : "";
		if (n >= nMin && n <= nMax)
		{
			Say("expect-objects line %d: %d %s%s (want %d..%d)", c.line, n, pWhat, c.args[0].c_str(), nMin,
				nMax == 1 << 30 ? -1 : nMax);
			return true;
		}
		if (TimedOut())
			Fail(c, "%d %s%s, not %d..%d within %u ms", n, pWhat, c.args[0].c_str(), nMin, nMax, g_at.timeoutMs);
		return false;
	}
	if (op == "face-point")
	{
		// (native port: parkour battery) face-point <x> <y> <z> <ms>: turns the view onto the point (look
		// deltas, as aim-ai), for a screenshot of a spot; never fails (logs when it did not get there)
		Steer &s = g_steer;
		CameraInstance *pCam = ViewCamera();
		if (na < 4 || !g_pAutotestServer)
		{
			Fail(c, "usage: face-point x y z ms (a single play must be running)");
			return true;
		}
		if (!pCam)
			return false;
		const int ms = atoi(c.args[3].c_str());
		if (g_at.step == 0)
		{
			s.start = std::chrono::steady_clock::now();
			s.waiting = false;
			g_at.step = 1;
		}
		const LTVector at((float)atof(c.args[0].c_str()), (float)atof(c.args[1].c_str()), (float)atof(c.args[2].c_str()));
		float wantYaw, wantPitch, err = 1.0f;
		DirAngles(at - pCam->GetPos(), &wantYaw, &wantPitch);
		const long elapsed = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - s.start).count();
		if (SteerStep(wantYaw, wantPitch, &err) && err < 0.04f)
		{
			Say("face-point line %d: facing (%.0f %.0f %.0f) after %ld ms", c.line, at.x, at.y, at.z, elapsed);
			return true;
		}
		if (elapsed >= ms)
		{
			Say("face-point line %d: not facing (%.0f %.0f %.0f) after %d ms (%.2f off)", c.line, at.x, at.y, at.z, ms, err);
			return true;
		}
		return false;
	}
	if (op == "log-client-models")
	{
		// log-client-models [<text>]: the client's model objects (all, or those whose model file name
		// contains the text, any case): model file, whether the view draws it (FLAG_VISIBLE), whether
		// it is a player-view model (FLAG_REALLYCLOSE: the weapon and the arms in hand), its additional
		// models (the hand), the distance from the view camera. What the first-person view shows of the
		// hand and of a thrown grenade (nadetoggle_1.txt)
		if (!g_pClientMgr)
		{
			Fail(c, "no client");
			return true;
		}
		std::string want = na ? c.args[0] : std::string();
		std::transform(want.begin(), want.end(), want.begin(), ::tolower);
		CameraInstance *pCam = ViewCamera();
		int n = 0, nVisible = 0;
		LTLink *pHead = &g_pClientMgr->m_ObjectMgr.m_ObjectLists[OT_MODEL].m_Head;
		for (LTLink *pCur = pHead->m_pNext; pCur != pHead; pCur = pCur->m_pNext)
		{
			ModelInstance *pModel = (ModelInstance *)pCur->m_pData;
			if (!pModel)
				continue;
			ModelDB *pDB = pModel->GetModelDB();
			std::string file = pDB && pDB->GetFilename() ? pDB->GetFilename() : "";
			std::string lower = file;
			std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
			if (!want.empty() && lower.find(want) == std::string::npos)
				continue;
			++n;
			const bool bVisible = (pModel->m_Flags & FLAG_VISIBLE) != 0;
			nVisible += bVisible;
			Say("log-client-models line %d: %s %s%s, %u additional, %.0f from the view", c.line, file.c_str(),
				bVisible ? "visible" : "invisible", (pModel->m_Flags & FLAG_REALLYCLOSE) ? ", player-view" : "",
				(unsigned)pModel->GetNumAddtionalModels(), pCam ? (pModel->GetPos() - pCam->GetPos()).Mag() : -1.0f);
		}
		Say("log-client-models line %d: %d models%s%s, %d visible", c.line, n, want.empty() ? "" : " matching ",
			want.c_str(), nVisible);
		return true;
	}
	if (op == "expect-client-model")
	{
		// expect-client-model <text> visible|invisible [player-view|world [<max-distance>]]: waits until
		// a client model whose file name contains the text (any case) is drawn (FLAG_VISIBLE) or not,
		// optionally only player-view models (FLAG_REALLYCLOSE) or only world ones, within max-distance
		// of the view: the grenade the player just threw, drawn in flight (nadetoggle_1.txt:
		// "expect-client-model HH_THROWING visible world 600")
		if (na < 2 || (c.args[1] != "visible" && c.args[1] != "invisible") ||
			(na > 2 && c.args[2] != "player-view" && c.args[2] != "world"))
		{
			Fail(c, "usage: expect-client-model text visible|invisible [player-view|world [max-distance]]");
			return true;
		}
		if (!g_pClientMgr)
		{
			if (TimedOut())
				Fail(c, "no client");
			return false;
		}
		std::string want = c.args[0];
		std::transform(want.begin(), want.end(), want.begin(), ::tolower);
		const bool bWantVisible = c.args[1] == "visible";
		const int kind = na > 2 ? (c.args[2] == "player-view" ? 1 : 2) : 0;
		const float maxDist = na > 3 ? (float)atof(c.args[3].c_str()) : 1e30f;
		CameraInstance *pCam = ViewCamera();
		LTLink *pHead = &g_pClientMgr->m_ObjectMgr.m_ObjectLists[OT_MODEL].m_Head;
		for (LTLink *pCur = pHead->m_pNext; pCur != pHead; pCur = pCur->m_pNext)
		{
			ModelInstance *pModel = (ModelInstance *)pCur->m_pData;
			ModelDB *pDB = pModel ? pModel->GetModelDB() : NULL;
			if (!pDB || !pDB->GetFilename())
				continue;
			std::string lower = pDB->GetFilename();
			std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
			const bool bPV = (pModel->m_Flags & FLAG_REALLYCLOSE) != 0;
			if (lower.find(want) == std::string::npos || (kind == 1 && !bPV) || (kind == 2 && bPV))
				continue;
			if (pCam && (pModel->GetPos() - pCam->GetPos()).Mag() > maxDist)
				continue;
			if (((pModel->m_Flags & FLAG_VISIBLE) != 0) == bWantVisible)
			{
				Say("expect-client-model line %d: %s %s%s, %.0f from the view", c.line, pDB->GetFilename(),
					bWantVisible ? "visible" : "invisible", bPV ? ", player-view" : "",
					pCam ? (pModel->GetPos() - pCam->GetPos()).Mag() : -1.0f);
				return true;
			}
		}
		if (TimedOut())
			Fail(c, "no %s%s client model \"%s\" within %u ms", c.args[1].c_str(), kind == 1 ? " player-view" : kind == 2 ? " world" : "",
				c.args[0].c_str(), g_at.timeoutMs);
		return false;
	}
	if (op == "face-open")
	{
		// face-open <ms> [<pitch-degrees>]: turns the view (look deltas, as aim-ai) toward the horizontal
		// direction with the most free room in front of the player's eye (24 rays through the world
		// geometry, up to 4000 units), pitched up by <pitch-degrees> (default 0): somewhere to throw a
		// grenade that does not land at the player's feet
		static float s_wantYaw = 0, s_wantPitch = 0, s_free = 0;
		Steer &s = g_steer;
		CameraInstance *pCam = ViewCamera();
		if (na < 1 || !g_pAutotestServer)
		{
			Fail(c, "usage: face-open ms [pitch-degrees] (a single play must be running)");
			return true;
		}
		const int ms = atoi(c.args[0].c_str());
		if (g_at.step == 0)
		{
			if (!pCam)
				return false;
			s.start = std::chrono::steady_clock::now();
			s.waiting = false;
			const LTVector eye = pCam->GetPos();
			const float maxDist = 4000.0f;
			s_free = -1;
			for (int i = 0; i < 24; ++i)
			{
				const float yaw = -kPi + i * (2 * kPi / 24);
				IntersectQuery q;
				IntersectInfo info;
				q.m_From = eye;
				q.m_To = eye + LTVector(sinf(yaw), 0, cosf(yaw)) * maxDist;
				q.m_Flags = IGNORE_NONSOLID;
				const float d = g_pAutotestServer->IntersectSegment(&q, &info) ? (info.m_Point - eye).Mag() : maxDist;
				if (d > s_free)
				{
					s_free = d;
					s_wantYaw = yaw;
				}
			}
			s_wantPitch = (na > 1 ? (float)atof(c.args[1].c_str()) : 0.0f) * kPi / 180.0f;
			g_at.step = 1;
		}
		const long elapsed = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - s.start).count();
		float err = 1.0f;
		if (SteerStep(s_wantYaw, s_wantPitch, &err) && err < 0.05f)
		{
			Say("face-open line %d: facing yaw %.2f pitch %.2f, %.0f units free, after %ld ms", c.line, s_wantYaw, s_wantPitch,
				s_free, elapsed);
			return true;
		}
		if (elapsed >= ms)
			Fail(c, "the view did not turn to yaw %.2f pitch %.2f within %d ms (%.2f off)", s_wantYaw, s_wantPitch, ms, err);
		return elapsed >= ms;
	}
	if (op == "aim-ai" || op == "goto-object")
	{
		// aim-ai <ms> [fire] [<kills>] [watch <class>]... [until <class>] [until-log <regex>]: turns the
		// view onto the nearest living AI in sight (look deltas) and, with "fire", holds the left
		// button while the crosshair is on it; ends after <ms>, when <kills> of its targets died, when
		// an object of the "until" class exists or when an output line matches "until-log" (the rest
		// of the line). "watch": every new object of the class is reported (the drops of the kills).
		// "collect <class[@model]>": with no AI in sight, walks over such pickups (ammo, medikits).
		// goto-object <class> <ms> [<radius>]: turns toward the nearest object of the class and walks
		// (W) until the object is gone (picked up) or within <radius> (default 24) on the floor plane;
		// radius 0: only its removal (a pickup) ends it.
		Steer &s = g_steer;
		const bool bAim = op == "aim-ai";
		if (na < (bAim ? 1u : 2u) || !g_pAutotestServer)
		{
			Fail(c, bAim ? "usage: aim-ai ms [fire] [kills] (a single play must be running)" :
				"usage: goto-object class ms [radius] (a single play must be running)");
			return true;
		}
		if (!g_pServerMgr || !g_pAutotestServer->GetNextObject)
		{
			// the single play's world ended under it (the player died, the mission ended): its
			// objects are gone
			SetFire(false);
			SetWalk(false);
			Fail(c, "the single play ended (screen %s, game state %s)", ScreenName(CurrentScreen()).c_str(),
				GameStateName(CurrentGameState()).c_str());
			return true;
		}
		const int ms = atoi(c.args[bAim ? 0 : 1].c_str());
		const bool bFire = bAim && std::find(c.args.begin(), c.args.end(), std::string("fire")) != c.args.end();
		// "stick": keep the target while it lives and stays in sight (a nearer one does not take over:
		// in a crowd the nearest one changes every few frames and the shots spread over all of them)
		const bool bStick = bAim && std::find(c.args.begin(), c.args.end(), std::string("stick")) != c.args.end();
		// "range <units>": hold fire while the target is farther (the shots would not reach it: the
		// magazine is not spent on AI across the map)
		float fireRange = 0.0f;
		for (size_t i = 0; bAim && i + 1 < na; ++i)
			if (c.args[i] == "range")
				fireRange = (float)atof(c.args[i + 1].c_str());
		int wantKills = 0;
		float radius = 24.0f;
		for (size_t i = 1; bAim && i < na && c.args[i] != "until-log"; ++i)
			if (isdigit((unsigned char)c.args[i][0]) && c.args[i - 1] != "watch" && c.args[i - 1] != "until" &&
				c.args[i - 1] != "range")
				wantKills = atoi(c.args[i].c_str());
		if (!bAim && na > 2)
			radius = (float)atof(c.args[2].c_str());
		// the in-process server can go away in the middle of the command (the idle kick or another
		// disconnect: ForceDisconnect shuts it down within the frame) or before it (a command after
		// the match ended): stop before asking it for a class, its class list is gone with it
		if (!g_pServerMgr || CurrentGameState() != 1)
		{
			SetFire(false);
			SetWalk(false);
			Say("%s line %d: the game is no longer playing (%s, server %s), stopped", op.c_str(), c.line,
				GameStateName(CurrentGameState()).c_str(), g_pServerMgr ? "running" : "gone");
			return true;
		}
		HCLASS hClass = bAim ? ServerClass("CAIObject") : SpecClass(c.args[0]);
		if (g_at.step == 0)
		{
			s.start = std::chrono::steady_clock::now();
			s.target = NULL;
			s.kills = 0;
			s.lost = 0;
			s.waiting = false;
			s.logScan = g_at.logCursor;
			s.collect = NULL;
			s.skip.clear();
			s.collected = 0;
			s.targets = 0;
			s.targetHp = -1.0f;
			s.givenUp.clear();
			g_at.step = 1;
			if (!hClass)
			{
				Fail(c, "no class %s", c.args[0].c_str());
				return true;
			}
			// objects of the watched classes that exist before the command are not drops
			s.seenKeys.clear();
			for (size_t i = 0; i + 1 < na; ++i)
				if (c.args[i] == "watch")
				{
					std::vector<HOBJECT> v;
					ServerObjects(ServerClass(c.args[i + 1].c_str()), &v);
					for (HOBJECT h : v)
						s.seenKeys.insert(ObjectKey(h));
				}
		}
		const long elapsed = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - s.start).count();
		// the round ended (TAG's kill limit) and the world is gone: nothing more to aim at
		if (CurrentGameState() != 1)
		{
			SetFire(false);
			SetWalk(false);
			Say("%s line %d: the game is no longer playing (%s), stopped after %ld ms", op.c_str(), c.line,
				GameStateName(CurrentGameState()).c_str(), elapsed);
			return true;
		}
		CameraInstance *pCam = ViewCamera();
		LTVector eye = pCam ? pCam->GetPos() : LTVector(0, 0, 0);
		if (bAim)
		{
			// "watch <class>": every new object of the class is reported (what the kills dropped)
			for (size_t i = 0; i + 1 < na; ++i)
				if (c.args[i] == "watch")
				{
					std::vector<HOBJECT> v;
					ServerObjects(ServerClass(c.args[i + 1].c_str()), &v);
					for (HOBJECT h : v)
						if (s.seenKeys.insert(ObjectKey(h)).second)
						{
							LTVector pos;
							char model[256] = "", skin[256] = "";
							g_pAutotestServer->GetObjectPos(h, &pos);
							uint32 type = OT_NORMAL;
							g_pAutotestServer->Common()->GetObjectType(h, &type);
							if (type == OT_MODEL)
								g_pAutotestServer->GetModelFilenames(h, model, sizeof(model), skin, sizeof(skin));
							Say("aim-ai line %d: new %s at (%.0f %.0f %.0f) after %ld ms, %d kill(s)%s%s", c.line,
								ServerClassName(h).c_str(), pos.x, pos.y, pos.z, elapsed, s.kills, model[0] ? ", model " : "", model);
						}
				}
			// the target died (its alive flag went, or it was removed): a kill
			if (s.target && (!ServerObjectExists(s.target, hClass) || !IsAlive(s.target)))
			{
				++s.kills;
				Say("aim-ai line %d: target %d down after %ld ms", c.line, s.kills, elapsed);
				if (bStick)
				{
					// (stick: what the kill took - its last hit's location, the template)
					const std::string r = ServerObjectExists(s.target, hClass) ? CharacterReport(s.target) : "";
					if (!r.empty())
						Say("aim-ai line %d: target %d: %s", c.line, s.kills, r.c_str());
				}
				s.target = NULL;
				SetFire(false);
			}
			// "until <class>": done as soon as the server has an object of that class (a drop)
			std::vector<std::string>::const_iterator itUntil = std::find(c.args.begin(), c.args.end(), std::string("until"));
			std::vector<HOBJECT> vUntil;
			if (itUntil != c.args.end() && itUntil + 1 != c.args.end())
				SpecObjects(*(itUntil + 1), &vUntil);
			// "until-log <regex>" (the rest of the line): done when an output line matches it (searched
			// after the line the previous expect-log matched; the expect-log cursor stays where it is,
			// so a following expect-log can check the lines in order)
			bool bLogMatched = false;
			const size_t posUntilLog = c.rest.find("until-log ");
			if (posUntilLog != std::string::npos)
			{
				static std::string s_pattern;
				static std::regex s_re;
				const std::string pattern = c.rest.substr(posUntilLog + 10);
				if (pattern != s_pattern)
				{
					try
					{
						s_re = std::regex(pattern, std::regex::ECMAScript);
						s_pattern = pattern;
					}
					catch (const std::regex_error &e)
					{
						Fail(c, "bad regex \"%s\": %s", pattern.c_str(), e.what());
						return true;
					}
				}
				const std::regex &re = s_re;
				std::string matched;
				{
					std::lock_guard<std::mutex> g(g_tee.lock);
					for (; s.logScan < g_tee.lines.size() && !bLogMatched; ++s.logScan)
						if (g_tee.lines[s.logScan].compare(0, 10, "autotest: ") != 0 && std::regex_search(g_tee.lines[s.logScan], re))
						{
							bLogMatched = true;
							matched = g_tee.lines[s.logScan];
						}
				}
				if (bLogMatched)
					Say("aim-ai line %d: until-log matched: %s", c.line, matched.c_str());
			}
			if (elapsed >= ms || (wantKills && s.kills >= wantKills) || !vUntil.empty() || bLogMatched)
			{
				SetFire(false);
				SetWalk(false);
				Say("aim-ai line %d: %d kill(s), %d pickup(s) in %ld ms%s%s", c.line, s.kills, s.collected, elapsed,
					vUntil.empty() ? "" : ", a ", vUntil.empty() ? "" : (itUntil + 1)->c_str());
				if (bStick)
				{
					// (stick: how often the target changed, and the state of the last one)
					const std::string r = s.target && ServerObjectExists(s.target, hClass) ? CharacterReport(s.target) : "";
					Say("aim-ai line %d: %d target(s) taken%s%s", c.line, s.targets, r.empty() ? "" : "; the last one: ", r.c_str());
				}
				if (wantKills && s.kills < wantKills)
					Fail(c, "%d kill(s), not %d, within %d ms", s.kills, wantKills, ms);
				else if (itUntil != c.args.end() && vUntil.empty())
					Fail(c, "no %s within %d ms (%d kills)", itUntil + 1 != c.args.end() ? (itUntil + 1)->c_str() : "?", ms, s.kills);
				else if (posUntilLog != std::string::npos && !bLogMatched)
					Fail(c, "no output line matched /%s/ within %d ms (%d kills)", c.rest.substr(posUntilLog + 10).c_str(), ms, s.kills);
				return true;
			}
			// every step: the best target now (a nearer one coming into sight takes over)
			LTVector aim;
			if (!pCam)
				return false;
			// stick: a target whose hit points have not gone down for 5 s of aiming at it (the shots
			// hit a prop or a wall the line of sight test does not see) is left for 15 s
			std::set<HOBJECT> skipAI;
			const auto nowSteer = std::chrono::steady_clock::now();
			if (bStick)
			{
				for (auto it = s.givenUp.begin(); it != s.givenUp.end();)
					if (nowSteer >= it->second)
						it = s.givenUp.erase(it);
					else
						skipAI.insert((it++)->first);
				FnNativeAutotestCharacter probe = CharacterProbe();
				NativeAutotestCharacter ch;
				if (s.target && probe && ServerObjectExists(s.target, hClass) && probe(s.target, &ch))
				{
					if (s.targetHp < 0.0f || ch.hp < s.targetHp)
					{
						s.targetHp = ch.hp;
						s.targetHpSince = nowSteer;
					}
					else if (nowSteer - s.targetHpSince > std::chrono::seconds(5))
					{
						Say("aim-ai line %d: target given up after %ld ms, its hit points stayed %.1f for 5 s", c.line,
							elapsed, ch.hp);
						s.givenUp[s.target] = nowSteer + std::chrono::seconds(15);
						skipAI.insert(s.target);
						s.target = NULL;
						s.targetHp = -1.0f;
						SetFire(false);
					}
				}
			}
			HOBJECT hBest = PickAI(eye, &aim, std::find(c.args.begin(), c.args.end(), std::string("new")) != c.args.end(),
				bStick ? &skipAI : NULL);
			if (bStick && s.target && hBest && hBest != s.target && ServerObjectExists(s.target, hClass) && IsAlive(s.target))
			{
				// stick: the current target stays while it is in sight
				LTVector pos, dims;
				g_pAutotestServer->GetObjectPos(s.target, &pos);
				g_pAutotestServer->Physics()->GetObjectDims(s.target, &dims);
				if (WorldClear(eye, pos + LTVector(0, dims.y * 0.5f, 0)))
					hBest = s.target;
			}
			if (hBest != s.target)
			{
				if (bStick && s.target && ServerObjectExists(s.target, hClass) && IsAlive(s.target))
				{
					// (stick: a living target out of sight is left; what the shots took from it)
					const std::string r = CharacterReport(s.target);
					if (!r.empty())
						Say("aim-ai line %d: target left after %ld ms: %s", c.line, elapsed, r.c_str());
				}
				s.target = hBest;
				s.targetHp = -1.0f;
				if (hBest)
					++s.targets;
				SetFire(false);
			}
			// "collect <class[@model]>": with no AI in sight, walk over the nearest such pickup within
			// 1500 units (the drops: ammo, medikits); one not taken within 8 s is left alone
			std::vector<std::string>::const_iterator itCollect = std::find(c.args.begin(), c.args.end(), std::string("collect"));
			if (itCollect != c.args.end() && itCollect + 1 != c.args.end() && (!s.target || !WorldClear(eye, aim)))
			{
				if (s.collect && !ServerObjectExists(s.collect, SpecClass(*(itCollect + 1))))
				{
					++s.collected;
					Say("aim-ai line %d: pickup %d taken after %ld ms", c.line, s.collected, elapsed);
					s.collect = NULL;
				}
				std::vector<HOBJECT> v;
				SpecObjects(*(itCollect + 1), &v);
				HOBJECT hItem = NULL;
				float best = 1500.0f;
				LTVector itemPos;
				for (HOBJECT h : v)
				{
					LTVector pos;
					g_pAutotestServer->GetObjectPos(h, &pos);
					float d = (pos - eye).Mag();
					if (d < best && !s.skip.count(h))
					{
						best = d;
						hItem = h;
						itemPos = pos;
					}
				}
				if (hItem)
				{
					if (hItem != s.collect)
					{
						s.collect = hItem;
						s.collectStart = std::chrono::steady_clock::now();
					}
					else if (std::chrono::steady_clock::now() - s.collectStart > std::chrono::seconds(8))
					{
						s.skip.insert(hItem);
						s.collect = NULL;
						SetWalk(false);
						return false;
					}
					SetFire(false);
					float wantYaw, wantPitch, err = 1.0f;
					DirAngles(itemPos - eye, &wantYaw, &wantPitch);
					wantPitch = std::max(-0.6f, std::min(-0.2f, wantPitch));
					if (SteerStep(wantYaw, wantPitch, &err))
					{
						float yaw, pitch;
						DirAngles(pCam->m_Rotation.Forward(), &yaw, &pitch);
						SetWalk(fabsf(WrapAngle(wantYaw - yaw)) < 0.3f);
					}
					return false;
				}
			}
			SetWalk(false);
			if (!s.target)
				return false;
			LTVector pos, dims;
			g_pAutotestServer->GetObjectPos(s.target, &pos);
			g_pAutotestServer->Physics()->GetObjectDims(s.target, &dims);
			aim = pos + LTVector(0, dims.y * 0.5f, 0);
			float wantYaw, wantPitch, err = 1.0f;
			DirAngles(aim - eye, &wantYaw, &wantPitch);
			if (SteerStep(wantYaw, wantPitch, &err) && bFire)
			{
				const bool bInRange = fireRange <= 0.0f || (aim - eye).Mag() <= fireRange;
				if (err < 0.04f && WorldClear(eye, aim) && bInRange)
					SetFire(true);
				else if (err > 0.12f || !bInRange)
					SetFire(false);
			}
			return false;
		}
		// goto-object
		if (s.target && !ServerObjectExists(s.target, hClass))
		{
			SetWalk(false);
			Say("goto-object line %d: the %s is gone (picked up) after %ld ms, %.0f away when last seen", c.line,
				c.args[0].c_str(), elapsed, s.lastDist);
			return true;
		}
		if (elapsed >= ms)
		{
			SetWalk(false);
			Fail(c, "no %s reached within %d ms (%.0f away)", c.args[0].c_str(), ms, s.lastDist);
			return true;
		}
		if (!pCam)
			return false;
		if (!s.target)
		{
			std::vector<HOBJECT> v;
			SpecObjects(c.args[0], &v);
			float best = 1e30f;
			for (HOBJECT h : v)
			{
				LTVector pos;
				g_pAutotestServer->GetObjectPos(h, &pos);
				float d = (pos - eye).Mag();
				if (d < best)
				{
					best = d;
					s.target = h;
				}
			}
			if (!s.target)
			{
				if (TimedOut())
					Fail(c, "no %s on the server", c.args[0].c_str());
				return false;
			}
			Say("goto-object line %d: walking to a %s %.0f away", c.line, c.args[0].c_str(), best);
		}
		LTVector pos;
		g_pAutotestServer->GetObjectPos(s.target, &pos);
		LTVector d = pos - eye;
		s.lastDist = sqrtf(d.x * d.x + d.z * d.z);
		float wantYaw, wantPitch, err = 1.0f;
		DirAngles(d, &wantYaw, &wantPitch);
		// look down at it while walking (it is on the floor in front of the player)
		wantPitch = std::max(-0.6f, std::min(-0.2f, wantPitch));
		const bool bSteered = SteerStep(wantYaw, wantPitch, &err);
		if (radius > 0 && s.lastDist < radius)
		{
			SetWalk(false);
			// "reached" once the view is on it (it is in the picture)
			if (!bSteered || err > 0.08f)
				return false;
			Say("goto-object line %d: reached the %s (%.0f away) after %ld ms", c.line, c.args[0].c_str(), s.lastDist, elapsed);
			return true;
		}
		if (bSteered)
		{
			CameraInstance *pNow = ViewCamera();
			float yaw, pitch;
			DirAngles(pNow->m_Rotation.Forward(), &yaw, &pitch);
			SetWalk(fabsf(WrapAngle(wantYaw - yaw)) < 0.3f);
		}
		return false;
	}
	if (op == "expect-log")
	{
		std::regex re;
		try
		{
			re = std::regex(c.rest, std::regex::ECMAScript);
		}
		catch (const std::regex_error &e)
		{
			Fail(c, "bad regex \"%s\": %s", c.rest.c_str(), e.what());
			return true;
		}
		bool bMatched = false;
		std::string matched;
		{
			std::lock_guard<std::mutex> g(g_tee.lock);
			for (size_t i = g_at.logCursor; i < g_tee.lines.size() && !bMatched; ++i)
			{
				const std::string &l = g_tee.lines[i];
				if (l.compare(0, 10, "autotest: ") == 0)
					continue;
				if (std::regex_search(l, re))
				{
					g_at.logCursor = i + 1;
					matched = l;
					bMatched = true;
				}
			}
		}
		if (bMatched)
		{
			Say("expect-log line %d matched: %s", c.line, matched.c_str());
			return true;
		}
		if (TimedOut())
			Fail(c, "no output line matched /%s/ within %u ms", c.rest.c_str(), g_at.timeoutMs);
		return false;
	}
	if (op == "wait-state")
	{
		// wait-state <GS_PLAYING|...|n>: CInterfaceMgr's game state
		int want = -1;
		if (na)
		{
			for (size_t i = 0; i < sizeof(g_gameStates) / sizeof(g_gameStates[0]); ++i)
				if (_stricmp(c.args[0].c_str(), g_gameStates[i]) == 0 || _stricmp(c.args[0].c_str(), g_gameStates[i] + 3) == 0)
					want = (int)i;
			if (want < 0 && isdigit((unsigned char)c.args[0][0]))
				want = atoi(c.args[0].c_str());
		}
		if (want < 0)
		{
			Fail(c, "unknown game state \"%s\"", na ? c.args[0].c_str() : "");
			return true;
		}
		int now = CurrentGameState();
		if (now == want)
		{
			Say("wait-state line %d: %s", c.line, GameStateName(want).c_str());
			return true;
		}
		if (TimedOut())
			Fail(c, "game state is %s (%d), not %s after %u ms%s", GameStateName(now).c_str(), now, GameStateName(want).c_str(),
				g_at.timeoutMs, GameStateOffset() < 0 ? " (CInterfaceMgr's state field not found)" : "");
		return false;
	}
	if (op == "wait-screen")
	{
		int want = na ? ParseScreenId(c.args[0]) : -1;
		if (want < 0)
		{
			if (TimedOut())
				Fail(c, "unknown screen \"%s\"", na ? c.args[0].c_str() : "");
			return false;   // CShell's name table may not be reachable yet
		}
		if (CurrentScreen() == want)
		{
			Say("wait-screen line %d: %s (%d)", c.line, ScreenName(want).c_str(), want);
			return true;
		}
		if (TimedOut())
			Fail(c, "screen is %s (%d), not %s (%d) after %u ms", ScreenName(CurrentScreen()).c_str(), CurrentScreen(),
				ScreenName(want).c_str(), want, g_at.timeoutMs);
		return false;
	}
	if (op == "key")
	{
		if (!na)
		{
			Fail(c, "key name missing");
			return true;
		}
		const KeyName *k = FindKey(c.args[0]);
		int code = k ? k->code : -1;
		if (!k && c.args[0].size() > 2 && c.args[0][0] == '0' && (c.args[0][1] == 'x' || c.args[0][1] == 'X'))
			code = (int)strtol(c.args[0].c_str(), NULL, 16);
		if (code < 0)
		{
			Fail(c, "unknown key \"%s\"", c.args[0].c_str());
			return true;
		}
		std::string mode = na > 1 ? c.args[1] : "press";
		unsigned long mod = k ? k->mod : 0;
		char text[2] = { 0, 0 };
		if (k && strlen(k->name) == 1)
			text[0] = (g_at.heldMods & MOD_SHIFT_) ? (char)toupper(k->name[0]) : k->name[0];
		else if (k && !strcmp(k->name, "space"))
			text[0] = ' ';
		else if (k && (!strcmp(k->name, "return") || !strcmp(k->name, "enter")))
			text[0] = '\r';
		else if (k && !strcmp(k->name, "tab"))
			text[0] = '\t';
		else if (k && (!strcmp(k->name, "escape") || !strcmp(k->name, "esc")))
			text[0] = 0x1B;
		else if (k && !strcmp(k->name, "backspace"))
			text[0] = 0x7F;   // what AppKit reports for the Delete (backspace) key
		if (mode == "down" || mode == "press")
		{
			if (mod)
				g_at.heldMods |= mod;
			ltmac_PostSyntheticKey(code, 1, mod ? NULL : text, g_at.heldMods);
		}
		if (mode == "up" || mode == "press")
		{
			if (mod)
				g_at.heldMods &= ~mod;
			ltmac_PostSyntheticKey(code, 0, mod ? NULL : text, g_at.heldMods);
		}
		return true;
	}
	if (op == "type")
	{
		if ((size_t)g_at.step >= c.rest.size())
			return true;
		unsigned char ch = (unsigned char)c.rest[g_at.step];
		size_t len = ch < 0x80 ? 1 : (ch >> 5) == 6 ? 2 : (ch >> 4) == 14 ? 3 : 4;   // one UTF-8 sequence
		std::string s = c.rest.substr(g_at.step, len);
		g_at.step += (int)len;
		bool bShift = false;
		int code = len == 1 ? CharKey(s[0], &bShift) : -1;
		unsigned long mods = g_at.heldMods | (bShift ? MOD_SHIFT_ : 0);
		if (code < 0)
			code = 0x0A;   // no key for it: a text-only event (ISO section key position)
		ltmac_PostSyntheticKey(code, 1, s.c_str(), mods);
		ltmac_PostSyntheticKey(code, 0, s.c_str(), mods);
		return (size_t)g_at.step >= c.rest.size();
	}
	if (op == "expect-hurt" || op == "log-health")
	{
		// expect-hurt: wait until the player's health (CShell's CPlayerStats, what the HUD shows) is
		// below its maximum - the AI hit him; log-health: print it
		FnNativeAutotestPlayerHealth probe = PlayerHealthProbe();
		int max = 0;
		const int health = probe ? probe(&max) : -1;
		if (op == "log-health")
		{
			Say("log-health line %d: health %d of %d", c.line, health, max);
			return true;
		}
		if (health >= 0 && max > 0 && health < max)
		{
			Say("expect-hurt line %d: health %d of %d", c.line, health, max);
			return true;
		}
		if (TimedOut())
			Fail(c, "the player's health stayed %d of %d for %u ms%s", health, max, g_at.timeoutMs,
				probe ? "" : " (CShell's health probe not found)");
		return false;
	}
	if (op == "log-ai-health")
	{
		// log-ai-health [<n>] [new]: (development) the <n> (default 6) living AI nearest the player with
		// their server state (Object.dylib's probe, game/autotest/ai_probe.cpp): hit and armor points,
		// NPC type, attribute template, where the last hit struck; "new": only AI spawned since the last
		// mark-objects
		HOBJECT hPlayer = g_pAutotestServer && g_pServerMgr && g_pAutotestServer->GetNextObject ? ServerPlayer() : NULL;
		if (!hPlayer)
		{
			Fail(c, "no player (a single play must be running)");
			return true;
		}
		if (!CharacterProbe())
		{
			Fail(c, "Object.dylib's character probe (%s) not found", NATIVE_AUTOTEST_CHARACTER_SYMBOL);
			return true;
		}
		const int want = na && isdigit((unsigned char)c.args[0][0]) ? atoi(c.args[0].c_str()) : 6;
		const bool bNew = std::find(c.args.begin(), c.args.end(), std::string("new")) != c.args.end();
		LTVector pp;
		g_pAutotestServer->GetObjectPos(hPlayer, &pp);
		std::vector<HOBJECT> v;
		ServerObjects(ServerClass("CAIObject"), &v);
		std::vector<std::pair<float, HOBJECT>> byDist;
		for (HOBJECT h : v)
		{
			if (!IsAlive(h) || (bNew && g_at.marked.count(h)))
				continue;
			LTVector ap;
			g_pAutotestServer->GetObjectPos(h, &ap);
			byDist.push_back(std::make_pair((ap - pp).Mag(), h));
		}
		std::sort(byDist.begin(), byDist.end());
		for (size_t i = 0; i < byDist.size() && (int)i < want; ++i)
		{
			char name[64] = "";
			g_pAutotestServer->GetObjectName(byDist[i].second, name, sizeof(name));
			Say("log-ai-health line %d: %s \"%s\" %.0f from the player: %s", c.line, ServerClassName(byDist[i].second).c_str(),
				name, byDist[i].first, CharacterReport(byDist[i].second).c_str());
		}
		Say("log-ai-health line %d: %d living AI%s, the player: %s", c.line, (int)byDist.size(), bNew ? " spawned since the mark" : "",
			CharacterReport(hPlayer).c_str());
		return true;
	}
	if (op == "kill-waves")
	{
		// kill-waves <ms> [until-log <regex>]: (development) a Fireteam mission run to its end without
		// the fight: whenever living AI are on the server, AIALLKILL to the GameControl (as
		// "server-trigger TDMGameControl AIALLKILL": CCooperativeMissionMgr::AIAllKill, every AI of the
		// wave dies by AISystemKill - no drops), at most every 250 ms. The waves, their KillCount events,
		// NextRound and the end trigger stay the world's own. Done when an output line matches the regex
		// (searched after the line the previous expect-log matched), fails after <ms>.
		static size_t s_forPc = (size_t)-1;
		static std::chrono::steady_clock::time_point s_start, s_last;
		static size_t s_logScan = 0;
		static int s_sends = 0, s_killed = 0;
		static std::regex s_re;
		static bool s_hasRe = false;
		const auto now = std::chrono::steady_clock::now();
		if (s_forPc != g_at.pc)
		{
			s_forPc = g_at.pc;
			s_start = now;
			s_last = now - std::chrono::seconds(10);
			s_logScan = g_at.logCursor;
			s_sends = s_killed = 0;
			s_hasRe = false;
			const size_t posUntilLog = c.rest.find("until-log ");
			if (posUntilLog != std::string::npos)
			{
				try
				{
					s_re = std::regex(c.rest.substr(posUntilLog + 10), std::regex::ECMAScript);
					s_hasRe = true;
				}
				catch (const std::regex_error &e)
				{
					Fail(c, "bad regex \"%s\": %s", c.rest.substr(posUntilLog + 10).c_str(), e.what());
					return true;
				}
			}
		}
		const long ms = na ? atol(c.args[0].c_str()) : 0;
		const long elapsed = (long)std::chrono::duration_cast<std::chrono::milliseconds>(now - s_start).count();
		if (s_hasRe)
		{
			std::string matched;
			{
				std::lock_guard<std::mutex> g(g_tee.lock);
				for (; s_logScan < g_tee.lines.size() && matched.empty(); ++s_logScan)
					if (g_tee.lines[s_logScan].compare(0, 10, "autotest: ") != 0 && std::regex_search(g_tee.lines[s_logScan], s_re))
						matched = g_tee.lines[s_logScan];
			}
			if (!matched.empty())
			{
				Say("kill-waves line %d: until-log matched after %d AIALLKILL(s) (%d AI) in %ld ms: %s", c.line, s_sends, s_killed,
					elapsed, matched.c_str());
				return true;
			}
		}
		if (elapsed >= ms)
		{
			if (s_hasRe)
				Fail(c, "no output line matched /%s/ within %ld ms (%d AIALLKILL(s), %d AI)", c.rest.substr(c.rest.find("until-log ") + 10).c_str(),
					ms, s_sends, s_killed);
			else
				Say("kill-waves line %d: %d AIALLKILL(s) (%d AI) in %ld ms", c.line, s_sends, s_killed, elapsed);
			return true;
		}
		FnNativeAutotestPlayerHealth health = PlayerHealthProbe();
		int maxHealth = 0;
		const int hp = health ? health(&maxHealth) : -1;
		if (!g_pAutotestServer || !g_pServerMgr || !g_pAutotestServer->GetNextObject)
		{
			// the single play's server went away before the line came: the mission ended otherwise
			if (s_sends)
			{
				Fail(c, "the single play ended (screen %s, game state %s, health %d of %d) after %d AIALLKILL(s) (%d AI) in %ld ms, "
					"no line matched", ScreenName(CurrentScreen()).c_str(), GameStateName(CurrentGameState()).c_str(), hp, maxHealth,
					s_sends, s_killed, elapsed);
				return true;
			}
			return false;
		}
		// the player stands where he is; CCBAPlayerMgr::Update kicks a player without key or button
		// input for 300 s (the dummy player kick of a Final build): R (reload) once a minute
		static std::chrono::steady_clock::time_point s_lastKey;
		if (elapsed < 1000)
			s_lastKey = now;
		if (now - s_lastKey >= std::chrono::seconds(60))
		{
			if (const KeyName *k = FindKey("r"))
			{
				ltmac_PostSyntheticKey(k->code, 1, "r", g_at.heldMods);
				ltmac_PostSyntheticKey(k->code, 0, "r", g_at.heldMods);
			}
			s_lastKey = now;
			// the progress as the HUD shows it: its "<round>/<rounds>" counter (UiLib text)
			if (FnNativeAutotestUIText probe = UITextProbe())
			{
				NativeAutotestUIText m[96];
				const int n = std::min(probe(NULL, m, 96), 96);
				std::string counters;
				for (int i = 0; i < n; ++i)
				{
					int a = 0, b = 0;
					char rest = 0;
					if (sscanf(m[i].text, "%d / %d%c", &a, &b, &rest) == 2 && b > 0)
						counters += std::string(counters.empty() ? "" : ", ") + m[i].text;
				}
				Say("kill-waves line %d: at %ld ms the HUD shows %s, health %d of %d", c.line, elapsed,
					counters.empty() ? "no n/m counter" : counters.c_str(), hp, maxHealth);
			}
		}
		// (every 250 ms at most: a wave dies right after it is spawned in, before it can hurt the
		// player)
		if (now - s_last < std::chrono::milliseconds(250))
			return false;
		std::vector<HOBJECT> ai, controls;
		ServerObjects(ServerClass("CAIObject"), &ai);
		int living = 0;
		for (HOBJECT h : ai)
			living += IsAlive(h) ? 1 : 0;
		if (!living)
			return false;
		ServerObjects(ServerClass("TDMGameControl"), &controls);
		if (controls.empty())
		{
			Fail(c, "no TDMGameControl on the server");
			return true;
		}
		for (HOBJECT h : controls)
			SendTrigger(h, "AIALLKILL");
		// reported when the living count changes (a new burst of the wave) and every 50th time
		static int s_lastLiving = -1;
		if (s_sends == 0)
			s_lastLiving = -1;
		if (living != s_lastLiving || s_sends % 50 == 0)
			Say("kill-waves line %d: %d living AI -> AIALLKILL (%d) at %ld ms, health %d of %d", c.line, living, s_sends + 1, elapsed, hp,
				maxHealth);
		s_lastLiving = living;
		s_last = now;
		++s_sends;
		s_killed += living;
		return false;
	}
	if (op == "click-text" || op == "log-ui-text")
	{
		static double s_cx = 0, s_cy = 0;         // click-text: the point being clicked (content coordinates)
		static size_t s_forPc = (size_t)-1;       // the command the counters below belong to
		static int s_wheels = 0, s_wheelFrames = 0;
		if (s_forPc != g_at.pc)
		{
			s_forPc = g_at.pc;
			s_wheels = s_wheelFrames = 0;
		}
		if (op == "click-text" && g_at.step > 0)
		{
			// the click: move, down, up on three frames (hover state first, like click)
			ltmac_PostSyntheticMouse(g_at.step == 1 ? 0 : g_at.step == 2 ? 1 : 2, 0, s_cx, s_cy, 0, 0, 0);
			return ++g_at.step > 3;
		}
		if (op == "click-text" && c.rest.empty())
		{
			Fail(c, "text missing");
			return true;
		}
		FnNativeAutotestUIText probe = UITextProbe();
		if (!probe)
		{
			if (TimedOut())
				Fail(c, "CShell's UI text probe (%s) not found", NATIVE_AUTOTEST_UI_TEXT_SYMBOL);
			return false;
		}
		NativeAutotestUIText m[64];
		const int total = probe(c.rest.c_str(), m, 64), n = std::min(total, 64);
		if (op == "log-ui-text")
		{
			for (int i = 0; i < n; ++i)
				Say("log-ui-text line %d: \"%s\" %s at %d,%d %dx%d%s%s", c.line, m[i].text, m[i].cls, m[i].x, m[i].y, m[i].w,
					m[i].h, m[i].dropList ? " (drop list)" : "", m[i].clipped ? " (scrolled list)" : "");
			Say("log-ui-text line %d: %d visible text(s)", c.line, total);
			return true;
		}
		int best = -1, hidden = -1;
		for (int i = 0; i < n; ++i)
		{
			const int cx = m[i].x + m[i].w / 2, cy = m[i].y + m[i].h / 2;
			const bool bInView = !m[i].clipped || (cx >= m[i].clipX && cx < m[i].clipX + m[i].clipW &&
				cy >= m[i].clipY && cy < m[i].clipY + m[i].clipH);
			if (!bInView)
				hidden = i;
			else if (best < 0 || m[i].dropList || !m[best].dropList)
				best = i;
		}
		if (best >= 0)
		{
			const int cx = m[best].x + m[best].w / 2, cy = m[best].y + m[best].h / 2;
			Say("click-text line %d: \"%s\" (%s%s) at %d,%d (%dx%d), %d match(es)%s", c.line, m[best].text, m[best].cls,
				m[best].dropList ? ", drop list row" : "", cx, cy, m[best].w, m[best].h, total,
				s_wheels ? (" after scrolling its list " + std::to_string(s_wheels) + " step(s)").c_str() : "");
			ClientToContent(cx, cy, &s_cx, &s_cy);
			ltmac_PostSyntheticMouse(0, 0, s_cx, s_cy, 0, 0, 0);
			g_at.step = 2;
			return false;
		}
		if (hidden >= 0 && s_wheels < 100)
		{
			// a row outside its list's visible part: the wheel over the list, one step every 4 frames
			if (s_wheelFrames++ % 4 == 0)
			{
				const NativeAutotestUIText &h = m[hidden];
				double x, y;
				ClientToContent(h.clipX + h.clipW / 2, h.clipY + h.clipH / 2, &x, &y);
				ltmac_PostSyntheticMouse(0, 0, x, y, 0, 0, 0);
				ltmac_PostSyntheticMouse(3, 0, x, y, 0, 0, h.y + h.h / 2 < h.clipY ? 1.0 : -1.0);
				++s_wheels;
			}
			return false;
		}
		if (TimedOut())
			Fail(c, "no visible control shows \"%s\" within %u ms (%d match(es), %s)", c.rest.c_str(), g_at.timeoutMs, total,
				hidden >= 0 ? "out of its list's view" : "none drawn");
		return false;
	}
	if (op == "move" || op == "click" || op == "mousedown" || op == "mouseup")
	{
		if (na < 2)
		{
			Fail(c, "x y missing");
			return true;
		}
		double x, y;
		ClientToContent(atoi(c.args[0].c_str()), atoi(c.args[1].c_str()), &x, &y);
		int button = ButtonArg(c, 2);
		if (op == "move")
		{
			ltmac_PostSyntheticMouse(0, 0, x, y, 0, 0, 0);
			return true;
		}
		if (op == "mousedown")
		{
			ltmac_PostSyntheticMouse(1, button, x, y, 0, 0, 0);
			return true;
		}
		if (op == "mouseup")
		{
			ltmac_PostSyntheticMouse(2, button, x, y, 0, 0, 0);
			return true;
		}
		// click: move, down, up on three frames (hover state first, like a real click)
		ltmac_PostSyntheticMouse(g_at.step == 0 ? 0 : g_at.step == 1 ? 1 : 2, button, x, y, 0, 0, 0);
		return ++g_at.step >= 3;
	}
	if (op == "look")
	{
		// relative motion at the current cursor position: the mouse deltas DirectInput reads in
		// the game (turning, aiming); the cursor itself does not move
		if (na < 2)
		{
			Fail(c, "dx dy missing");
			return true;
		}
		double x, y;
		POINT pt = { 0, 0 };
		GetCursorPos(&pt);
		ScreenToClient((HWND)g_ClientGlob.m_hMainWnd, &pt);
		ClientToContent(pt.x, pt.y, &x, &y);
		ltmac_PostSyntheticMouse(0, 0, x, y, atoi(c.args[0].c_str()), atoi(c.args[1].c_str()), 0);
		return true;
	}
	if (op == "console")
	{
		int nBlock = 0;
		c_CommandHandler(c.rest.c_str(), &nBlock);
		Say("console \"%s\" (MouseSmoothingEnable now %d)", c.rest.c_str(), (int)g_CV_MouseSmoothingEnable);
		return true;
	}
	if (op == "expect-mode")
	{
		if (na < 2)
		{
			Fail(c, "w h missing");
			return true;
		}
		int w = 0, h = 0;
		ltmac_GetWindowLogicalSize(g_ClientGlob.m_hMainWnd, &w, &h);
		LTCommandVar *pVar = cc_FindConsoleVar(&g_ClientConsoleState, "windowed");
		const int windowed = pVar ? (int)pVar->floatVal : -1;
		const int ww = atoi(c.args[0].c_str()), wh = atoi(c.args[1].c_str());
		const int wantWindowed = na > 2 ? (c.args[2] == "windowed" ? 1 : 0) : -1;
		Say("expect-mode line %d: render mode %dx%d, windowed %d (want %dx%d%s)", c.line, w, h, windowed, ww, wh,
			wantWindowed < 0 ? "" : wantWindowed ? " windowed" : " fullscreen");
		if (w != ww || h != wh || (wantWindowed >= 0 && windowed != wantWindowed))
			Fail(c, "render mode %dx%d windowed %d", w, h, windowed);
		return true;
	}
	if (op == "rawlook")
	{
		if (na < 4)
		{
			Fail(c, "dx dy frames reports missing");
			return true;
		}
		RawLook &r = g_raw;
		if (g_at.step == 0)
		{
			r = RawLook();
			r.dx = atof(c.args[0].c_str());
			r.dy = atof(c.args[1].c_str());
			r.frames = std::max(2, atoi(c.args[2].c_str()));
			r.maxReports = std::max(1, atoi(c.args[3].c_str()));
			ltmac_SetRawMouseOverride(1);   // a raw source is present (offscreen runs have none)
		}
		else if (g_pClientMgr)
		{
			// the offsets of the frame that just ran: the reports of the previous step
			r.offsets.push_back(g_pClientMgr->m_AxisOffsets[0]);
			r.offsetsY.push_back(g_pClientMgr->m_AxisOffsets[1]);
		}
		if (g_at.step < r.frames)
		{
			const int k = 1 + (g_at.step * 7) % r.maxReports;
			for (int i = 0; i < k; ++i)
				ltmac_InjectRawMouse(r.dx, r.dy);
			r.counts.push_back((int)(k * r.dx));
			++g_at.step;
			return false;
		}
		ltmac_SetRawMouseOverride(-1);
		// offset per count of every frame
		const size_t n = std::min(r.counts.size(), r.offsets.size());
		double mean = 0.0;
		int used = 0;
		for (size_t i = 0; i < n; ++i)
			if (r.counts[i])
			{
				mean += r.offsets[i] / r.counts[i];
				++used;
			}
		mean = used ? mean / used : 0.0;
		double maxDev = 0.0;
		std::string trace;
		for (size_t i = 0; i < n; ++i)
		{
			if (r.counts[i] && mean != 0.0)
				maxDev = std::max(maxDev, fabs(r.offsets[i] / r.counts[i] / mean - 1.0));
			if (i < 12)
			{
				char b[40];
				snprintf(b, sizeof(b), "%s%d:%.2f", i ? " " : "", r.counts[i], r.offsets[i]);
				trace += b;
			}
		}
		Say("rawlook line %d: MouseSmoothingEnable %d, %d frames, 1..%d reports of (%g,%g) per frame: offset per count "
			"%.4f, largest deviation %.2f%% [counts:offset %s]", c.line, (int)g_CV_MouseSmoothingEnable, (int)n, r.maxReports,
			r.dx, r.dy, mean, maxDev * 100.0, trace.c_str());
		if (na > 4 && (used == 0 || mean == 0.0 || maxDev * 100.0 > atof(c.args[4].c_str())))
			Fail(c, "rawlook: deviation %.2f%% (limit %s%%), offset per count %.4f", maxDev * 100.0, c.args[4].c_str(), mean);
		return true;
	}
	if (op == "wheel")
	{
		double x, y;
		POINT pt = { 0, 0 };
		GetCursorPos(&pt);
		ScreenToClient((HWND)g_ClientGlob.m_hMainWnd, &pt);
		ClientToContent(pt.x, pt.y, &x, &y);
		ltmac_PostSyntheticMouse(3, 0, x, y, 0, 0, na ? atof(c.args[0].c_str()) : 1.0);
		return true;
	}
	if (op == "screenshot")
	{
		if (!na)
		{
			Fail(c, "file name missing");
			return true;
		}
		if (na >= 2)
		{
			unsigned frame = (unsigned)atoi(c.args[0].c_str());
			if (g_at.nFrame < frame)
				return false;
		}
		std::string path = ResolveOut(c.args[na - 1]);
		Shot shot;
		bool bKeep = g_at.keepShots.count(c.args[na - 1]) != 0;
		if (SaveBackBuffer(path, bKeep ? &shot : NULL))
		{
			Say("screenshot frame %u -> %s", g_at.nFrame, path.c_str());
			if (bKeep)
				g_at.shots[c.args[na - 1]] = std::move(shot);
		}
		else
			Fail(c, "back buffer readback to %s failed", path.c_str());
		return true;
	}
	if (op == "load-image")
	{
		if (na < 2)
		{
			Fail(c, "usage: load-image name file");
			return true;
		}
		std::string path = Resolve(c.args[1]);
		unsigned char *pBGRA = NULL;
		Shot shot;
		if (!ltmac_ReadImageBGRA(path.c_str(), &pBGRA, &shot.w, &shot.h))
		{
			Fail(c, "can't read the image %s", path.c_str());
			return true;
		}
		shot.bgra.assign(pBGRA, pBGRA + (size_t)shot.w * shot.h * 4);
		free(pBGRA);
		Say("load-image %s: %s (%dx%d)", c.args[0].c_str(), path.c_str(), shot.w, shot.h);
		g_at.shots[c.args[0]] = std::move(shot);
		return true;
	}
	if (op == "expect-diff" || op == "expect-color")
	{
		bool bDiff = op == "expect-diff";
		if (na < (bDiff ? 7u : 8u))
		{
			Fail(c, bDiff ? "usage: expect-diff a.png b.png x y w h min%% [max%%]" :
				"usage: expect-color a.png x y w h rrggbb tol min-count");
			return true;
		}
		const Shot *pShot[2] = { NULL, NULL };
		for (int i = 0; i < (bDiff ? 2 : 1); ++i)
		{
			auto it = g_at.shots.find(c.args[i]);
			if (it == g_at.shots.end())
			{
				Fail(c, "no screenshot %s was taken before this line", c.args[i].c_str());
				return true;
			}
			pShot[i] = &it->second;
		}
		size_t a = bDiff ? 2 : 1;
		const Shot &s0 = *pShot[0];
		// Percentage coordinates let a startup check work before the profile has applied
		// its resolution (a fresh install starts at 1024x768, an existing profile may not).
		auto coordinate = [](const std::string &value, int extent) {
			return !value.empty() && value.back() == '%' ? (int)std::lround(atof(value.c_str()) * extent / 100.0) : atoi(value.c_str());
		};
		int x = coordinate(c.args[a], s0.w), y = coordinate(c.args[a + 1], s0.h);
		int w = coordinate(c.args[a + 2], s0.w), h = coordinate(c.args[a + 3], s0.h);
		if (bDiff && (pShot[1]->w != s0.w || pShot[1]->h != s0.h))
		{
			Fail(c, "%s is %dx%d, %s is %dx%d", c.args[0].c_str(), s0.w, s0.h, c.args[1].c_str(), pShot[1]->w, pShot[1]->h);
			return true;
		}
		if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > s0.w || y + h > s0.h)
		{
			Fail(c, "rectangle %d %d %d %d is not inside the %dx%d screenshot", x, y, w, h, s0.w, s0.h);
			return true;
		}
		if (bDiff)
		{
			const int kThreshold = g_at.diffThreshold;
			size_t nChanged = 0;
			for (int yy = y; yy < y + h; ++yy)
			{
				const unsigned char *p0 = &s0.bgra[((size_t)yy * s0.w + x) * 4];
				const unsigned char *p1 = &pShot[1]->bgra[((size_t)yy * s0.w + x) * 4];
				for (int xx = 0; xx < w; ++xx, p0 += 4, p1 += 4)
				{
					int d = 0;
					for (int k = 0; k < 3; ++k)
						d = std::max(d, abs((int)p0[k] - (int)p1[k]));
					nChanged += d > kThreshold;
				}
			}
			double pct = 100.0 * (double)nChanged / ((double)w * h);
			double minPct = atof(c.args[6].c_str());
			double maxPct = na > 7 ? atof(c.args[7].c_str()) : 100.0;
			Say("expect-diff line %d: %s / %s at %d %d %d %d: %.2f%% of the pixels differ by > %d (want %g..%g%%)",
				c.line, c.args[0].c_str(), c.args[1].c_str(), x, y, w, h, pct, kThreshold, minPct, maxPct);
			if (pct < minPct || pct > maxPct)
				Fail(c, "%.2f%% of the pixels differ, not %g..%g%%", pct, minPct, maxPct);
			return true;
		}
		unsigned long rgb = strtoul(c.args[5].c_str(), NULL, 16);
		int want[3] = { (int)(rgb & 0xFF), (int)((rgb >> 8) & 0xFF), (int)((rgb >> 16) & 0xFF) };   // B, G, R
		int tol = atoi(c.args[6].c_str());
		long minCount = atol(c.args[7].c_str());
		long n = 0;
		for (int yy = y; yy < y + h; ++yy)
		{
			const unsigned char *p0 = &s0.bgra[((size_t)yy * s0.w + x) * 4];
			for (int xx = 0; xx < w; ++xx, p0 += 4)
				n += abs((int)p0[0] - want[0]) <= tol && abs((int)p0[1] - want[1]) <= tol && abs((int)p0[2] - want[2]) <= tol;
		}
		Say("expect-color line %d: %s at %d %d %d %d: %ld pixels near #%06lx (want >= %ld)", c.line, c.args[0].c_str(), x, y,
			w, h, n, rgb, minCount);
		if (n < minCount)
			Fail(c, "%ld pixels near #%06lx, not >= %ld", n, rgb, minCount);
		return true;
	}
	if (op == "activate-window")
	{
		if (!g_ClientGlob.m_hMainWnd || !SetForegroundWindow((HWND)g_ClientGlob.m_hMainWnd) ||
			!ltmac_ActivateWindowForTest(g_ClientGlob.m_hMainWnd))
			Fail(c, "could not activate the native window");
		return true;
	}
	if (op == "quit" && na && c.args[0] == "cmd-q")
	{
		// the user's Cmd+Q, through the Cocoa key path (window_mac.mm closes the window on the Q
		// key-down): the script ends here, the client then has to shut down and exit by itself
		ltmac_PostSyntheticKey(0x37, 1, NULL, MOD_COMMAND_);
		ltmac_PostSyntheticKey(0x0C, 1, "q", MOD_COMMAND_);
		ltmac_PostSyntheticKey(0x0C, 0, "q", MOD_COMMAND_);
		ltmac_PostSyntheticKey(0x37, 0, NULL, 0);
		g_at.finished = true;
		Say("PASS (%u commands, frame %u) - Cmd+Q", (unsigned)g_at.cmds.size(), g_at.nFrame);
		return true;
	}
	if (op == "quit")
	{
		g_at.finished = true;
		g_at.quitRequested = true;
		Say("PASS (%u commands, frame %u) - quit", (unsigned)g_at.cmds.size(), g_at.nFrame);
		return true;
	}
	Fail(c, "unknown command");
	return true;
}

} // namespace

bool ltmac_AutotestStart(const char *pScriptPath)
{
	char cwd[PATH_MAX];
	g_at.baseDir = getcwd(cwd, sizeof(cwd)) ? cwd : ".";
	if (!LoadScript(pScriptPath))
	{
		fprintf(stderr, "autotest: can't read the script %s\n", Resolve(pScriptPath).c_str());
		return false;
	}
	if (!TeeStart())
	{
		fprintf(stderr, "autotest: can't tee stdout/stderr\n");
		return false;
	}
	g_at.active = true;
	ltmac_FrameProfInitMainThread();
	// "type"/"key" send US key codes: translate them with the US layout and no input method, so a
	// script types the same text whatever the user's input source is (with Turkish-Q, 'i' came
	// out as U+0131 and the login id "admin" as "admın").
	ltmac_SetKeyboardLayoutOverride("com.apple.keylayout.US");
	ltmac_SetInputMethodOverride(0);
	Say("script %s: %u commands", Resolve(pScriptPath).c_str(), (unsigned)g_at.cmds.size());
	return true;
}

bool ltmac_AutotestActive()
{
	return g_at.active;
}

namespace {
bool RunSteps(bool loading = false);
}

bool ltmac_AutotestFrame(unsigned nFrame)
{
	if (!g_at.active)
		return false;
	g_at.nFrame = nFrame;
	ltmac_FrameProfFrame(nFrame);
	BotTrackSample();
	HoldBotsFrame();
	const bool bQuit = RunSteps();
	ltmac_FrameProfFrameBegin();
	return bQuit;
}

bool ltmac_AutotestMovieFrame()
{
	if (!g_at.active)
		return false;
	return RunSteps();
}

bool ltmac_AutotestLoadingFrame()
{
	return g_at.active && RunSteps(true);
}

namespace {
bool RunSteps(bool loading)
{
	unsigned nFrame = g_at.nFrame;
	int screen = loading ? -1 : CurrentScreen();
	if (screen != g_at.lastScreen && screen >= 0)
		Say("screen %s (%d) at frame %u", ScreenName(screen).c_str(), screen, nFrame);
	if (screen >= 0)
		g_at.lastScreen = screen;
	int state = loading ? -1 : CurrentGameState();
	if (state != g_at.lastState && state >= 0)
		Say("state %s (%d) at frame %u", GameStateName(state).c_str(), state, nFrame);
	if (state >= 0)
		g_at.lastState = state;

	while (!g_at.finished && g_at.pc < g_at.cmds.size())
	{
		const Cmd &c = g_at.cmds[g_at.pc];
		// CShell's worker owns its UI until initialization completes. Only input, image and
		// log commands may run here; a wait-screen or gameplay command resumes in the main loop.
		if (loading && c.op != "timeout" && c.op != "sleep" && c.op != "key" && c.op != "screenshot" &&
			c.op != "expect-log" && c.op != "log" && c.op != "diff-threshold" && c.op != "expect-diff" && c.op != "quit")
			break;
		if (!Exec(c))
			break;   // continues next frame
		if (g_at.finished)
			break;
		++g_at.pc;
		g_at.step = 0;
		g_at.deadlineSet = false;
		if (g_at.showBack && c.op != "show-ai")
		{
			if (g_pAutotestServer && ServerObjectExists(g_at.showBack, ServerClass("CAIObject")))
			{
				g_pAutotestServer->TeleportObject(g_at.showBack, &g_at.showBackPos);
				g_pAutotestServer->SetObjectRotation(g_at.showBack, &g_at.showBackRot);
			}
			g_at.showBack = NULL;
		}
		// commands that post input end the frame, so the input is seen before the next command
		if (c.op == "key" || c.op == "type" || c.op == "move" || c.op == "click" || c.op == "mousedown" ||
			c.op == "mouseup" || c.op == "wheel" || c.op == "look" || c.op == "click-text")
			break;
	}
	if (!g_at.finished && g_at.pc >= g_at.cmds.size())
	{
		g_at.finished = true;
		Say("PASS (%u commands, frame %u) - script done, the client keeps running", (unsigned)g_at.cmds.size(), nFrame);
	}
	if (g_at.quitRequested)
	{
		g_at.quitRequested = false;
		return true;
	}
	return false;
}
} // namespace

int ltmac_AutotestExitCode(int nClientExit)
{
	if (!g_at.active)
		return nClientExit;
	if (!g_at.finished)
	{
		const Cmd *c = g_at.pc < g_at.cmds.size() ? &g_at.cmds[g_at.pc] : NULL;
		Say("FAIL line %d (%s): the client left its main loop (exit value %d) before the script ended",
			c ? c->line : 0, c ? c->op.c_str() : "", nClientExit);
		g_at.failed = true;
	}
	return g_at.failed ? EXITVALUE_AUTOTEST_FAIL : nClientExit;
}

void ltmac_AutotestShutdown()
{
	ltmac_FrameProfShutdown();
	if (g_at.active)
		TeeStop();
}
