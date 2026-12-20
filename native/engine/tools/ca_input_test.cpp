// ca_input_test - test of the Cocoa input backend of the native client.
//
// Synthetic NSEvents (CGEvent-based, the same objects real devices produce) are posted to the
// application queue and go through the whole input path:
//   window_mac.mm (ltmac_PumpEvents; NSTextInputContext for input methods) -> user32_mac.cpp
//   (TranslateMessage on the keyboard layout) -> Win32 messages for the window procedure
//   (WM_KEYDOWN/UP + VK codes, WM_CHAR, WM_DEADCHAR, WM_MOUSEMOVE, WM_LBUTTONDOWN,
//   WM_MOUSEWHEEL, WM_ACTIVATEAPP, WM_TIMER, WM_SYSCOMMAND/WM_CLOSE), user32 state
//   (GetAsyncKeyState, GetKeyState, GetCursorPos, relative mouse mode, timers, clipboard,
//   ToUnicode/MapVirtualKey) and DirectInput data -> the engine's own InputMgr
//   (kernel/src/sys/win/input.cpp: actions, bindings with the profile's "##<instance>"
//   triggers, ReadInput).
// Each step prints "CHECK name OK|FAIL ..."; the exit code is the number of failures.
//
// usage: ca_input_test [--window]   (default: offscreen window object, events still via NSApp)
//        ca_input_test --mtc-child [control]   (internal: the Main Thread Checker run of "postthread")
#include "bdefs.h"

#include "input.h"
#include "concommand.h"
#include "sys/mac/client_mac.h"
#include "window_mac.h"
#include "user32_mac.h"
#include "macinput.h"
#include "render/arrow_cur.h"

#include <pthread.h>
#include <spawn.h>
#include <sys/wait.h>

#include <IOKit/IOKitLib.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <IOKit/hidsystem/IOHIDParameter.h>
// the independent Caps Lock source of the "locks" check (IOHIDSystem), linked by this object
__asm__(".linker_option \"-framework\", \"IOKit\"");

#include <string>
#include <vector>

extern char **environ;
extern ConsoleState g_ClientConsoleState;
extern int32 g_CV_MouseSmoothingEnable;   // engine_vars.cpp (Engine2.exe's mouse input)
void D3D9MSetPresentationLayer(void *caMetalLayer);   // d3d9metal

// cursor_mac.h (only declared there: that header renames ShowCursor/LoadImage/SetCursor)
extern "C" void *ltmac_LoadCursorImage(const char *name);
extern "C" void *ltmac_SetCursor(void *cursor);
// Objective-C runtime (its headers' BOOL clashes with ltcompat.h's)
extern "C" void *objc_getClass(const char *name);
extern "C" void *sel_registerName(const char *name);
extern "C" void objc_msgSend(void);

#ifndef WM_DEADCHAR
#define WM_DEADCHAR 0x0103
#endif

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

// ---- the test window's procedure records what it receives ---------------------------------------
struct Msg { UINT msg; WPARAM w; LPARAM l; };
static std::vector<Msg> g_msgs;

static LRESULT TestWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Msg m = { message, wParam, lParam };
	g_msgs.push_back(m);
	return DefWindowProc(hwnd, message, wParam, lParam);
}

static void DispatchAll()
{
	MSG msg;
	while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
	{
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}
}

static void Pump()
{
	// a few rounds: posted CGEvents become NSEvents asynchronously
	for (int i = 0; i < 5; ++i)
	{
		ltmac_PumpEvents();
		DispatchAll();
		usleep(2000);
	}
}

// the message loop for `ms` milliseconds
static void RunFor(DWORD ms)
{
	DWORD start = GetTickCount();
	while (GetTickCount() - start < ms)
	{
		DispatchAll();
		usleep(1000);
	}
}

static const Msg *Find(UINT msg, WPARAM w = (WPARAM)-1)
{
	for (size_t i = 0; i < g_msgs.size(); ++i)
		if (g_msgs[i].msg == msg && (w == (WPARAM)-1 || g_msgs[i].w == w))
			return &g_msgs[i];
	return NULL;
}

static int Count(UINT msg, WPARAM w = (WPARAM)-1)
{
	int n = 0;
	for (size_t i = 0; i < g_msgs.size(); ++i)
		if (g_msgs[i].msg == msg && (w == (WPARAM)-1 || g_msgs[i].w == w))
			++n;
	return n;
}

static InputMgr *g_pInput;
static BYTE g_actions[256];
static float g_axes[3];

static void Read()
{
	memset(g_actions, 0, sizeof(g_actions));
	g_axes[0] = g_axes[1] = g_axes[2] = 0.0f;
	g_pInput->ReadInput(g_pInput, g_actions, g_axes);
}

// mac virtual key codes (kVK_*) and NSEvent modifier flags
enum { kW = 0x0D, kS = 0x01, kA = 0x00, kC = 0x08, kV = 0x09, kSpace = 0x31, kShift = 0x38, kQ = 0x0C, kCmd = 0x37,
	kReturn = 0x24, kKeypadEnter = 0x4C, kDelete = 0x33, kTab = 0x30 };
static const unsigned long NSMOD_SHIFT_ = 1ul << 17, NSMOD_CTRL_ = 1ul << 18, NSMOD_OPT_ = 1ul << 19,
	NSMOD_CMD_ = 1ul << 20;

enum { ACT_FORWARD = 0, ACT_JUMP = 1, ACT_FIRE = 2, ACT_WHEELUP = 3, ACT_WHEELDOWN = 4 };

static void Key(int code, unsigned long mods = 0, const char *text = NULL)
{
	ltmac_PostSyntheticKey(code, 1, text, mods);
	ltmac_PostSyntheticKey(code, 0, text, mods);
}

// the WM_CHARs between the first WM_KEYDOWN of `vk` and the next WM_KEYDOWN
static std::vector<unsigned> CharsAfterKeyDown(WPARAM vk)
{
	std::vector<unsigned> v;
	bool seen = false;
	for (size_t i = 0; i < g_msgs.size(); ++i)
	{
		if (g_msgs[i].msg == WM_KEYDOWN && !seen && g_msgs[i].w == vk)
			seen = true;
		else if (seen && g_msgs[i].msg == WM_KEYDOWN)
			break;
		else if (seen && g_msgs[i].msg == WM_CHAR)
			v.push_back((unsigned)g_msgs[i].w);
	}
	return v;
}

// the first WM_CHAR after the first WM_KEYDOWN of `vk` (-1 if none)
static int CharAfterKeyDown(WPARAM vk)
{
	bool seen = false;
	for (size_t i = 0; i < g_msgs.size(); ++i)
	{
		if (g_msgs[i].msg == WM_KEYDOWN && g_msgs[i].w == vk)
			seen = true;
		else if (seen && g_msgs[i].msg == WM_KEYDOWN)
			return -1;
		else if (seen && g_msgs[i].msg == WM_CHAR)
			return (int)g_msgs[i].w;
	}
	return -1;
}

// ---- timers ----------------------------------------------------------------------------------------
static int g_timerProcCalls = 0;
static UINT_PTR g_timerProcId = 0;
static void TestTimerProc(HWND, UINT msg, UINT_PTR id, DWORD)
{
	if (msg == WM_TIMER)
	{
		++g_timerProcCalls;
		g_timerProcId = id;
	}
}

// ---- B10: PostMessage from another thread ---------------------------------------------------------------
static HWND g_postWnd;
static const UINT WM_TEST_POST = WM_USER + 7;
static const int kPostCount = 10000;
static bool g_postQueries = true;

static void *PostThread(void *)
{
	for (int i = 0; i < kPostCount; ++i)
	{
		PostMessage(g_postWnd, WM_TEST_POST, (WPARAM)i, 0);
		if (g_postQueries && i % 500 == 0)
		{
			// the window/cursor queries a network thread may make: answered from the main
			// thread's cache, never through AppKit
			POINT p;
			RECT r;
			GetCursorPos(&p);
			ClientToScreen(g_postWnd, &p);
			ScreenToClient(g_postWnd, &p);
			GetWindowRect(g_postWnd, &r);
			GetClientRect(g_postWnd, &r);
			IsWindowVisible(g_postWnd);
			IsIconic(g_postWnd);
		}
	}
	return NULL;
}

// a window destroyed while other threads still use it: setters queued on the main queue before the
// destruction, queries after it
static void *g_doomedWnd;
static void *QueueSettersThread(void *)
{
	ltmac_SetWindowTitle(g_doomedWnd, "destroyed");
	ltmac_SetWindowFramePos(g_doomedWnd, 40.0, 40.0);
	ltmac_ShowWindowMode(g_doomedWnd, 0);   // (orderOut: nothing appears on screen either way)
	return NULL;
}
static int g_doomedVisible = -1, g_doomedW = -1;
static double g_doomedRect = -1.0;
static void *QueryDestroyedThread(void *)
{
	double x, y, w, h;
	int lw = 0, lh = 0;
	g_doomedVisible = ltmac_IsWindowVisible(g_doomedWnd) + ltmac_IsWindowMinimized(g_doomedWnd);
	ltmac_GetContentRect(g_doomedWnd, &x, &y, &w, &h);
	g_doomedRect = w + h;
	ltmac_GetWindowFrame(g_doomedWnd, &x, &y, &w, &h);
	g_doomedRect += w + h;
	ltmac_GetWindowLogicalSize(g_doomedWnd, &lw, &lh);
	g_doomedW = lw + lh;
	return NULL;
}

// positive control of the Main Thread Checker run: a real AppKit call off the main thread
static void *AppKitOffMainThread(void *)
{
	typedef void *(*MsgSend)(void *, void *);
	void *v = ((MsgSend)objc_msgSend)(objc_getClass("NSView"), sel_registerName("alloc"));
	v = ((MsgSend)objc_msgSend)(v, sel_registerName("init"));
	(void)v;   // (leaked: the child exits right after)
	return NULL;
}

static int g_childPosts = 0;
static int g_childOrder = 1;
static LRESULT ChildWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_TEST_POST)
	{
		if ((int)wParam != g_childPosts)
			g_childOrder = 0;
		++g_childPosts;
		return 0;
	}
	return DefWindowProc(hwnd, message, wParam, lParam);
}

// --mtc-child: a hidden NSWindow (so window queries could reach AppKit), 10,000 posts + queries
// from a pthread, run under libMainThreadChecker by the parent
static int MtcChild(bool control)
{
	ltmac_EnsureApplication();
	g_postWnd = ltmac_CreateClientWindowEx("mtc", 640, 400, 2, ChildWndProc, 0, 0);
	pthread_t t;
	pthread_create(&t, NULL, PostThread, NULL);
	pthread_join(t, NULL);
	if (control)
	{
		pthread_create(&t, NULL, AppKitOffMainThread, NULL);
		pthread_join(t, NULL);
	}
	DWORD start = GetTickCount();
	while (g_childPosts < kPostCount && GetTickCount() - start < 5000)
	{
		ltmac_PumpEvents();
		DispatchAll();
	}
	// (the checker does not flag [NSEvent mouseLocation] / NSScreen: the AppKit branches count
	// themselves when they run off the main thread)
	unsigned long appKitOff = ltmac_AppKitOffMainCalls();
	printf("MTC-CHILD received %d in order %d, AppKit branches off the main thread %lu\n", g_childPosts, g_childOrder,
		appKitOff);
	fflush(stdout);
	_exit(g_childPosts == kPostCount && g_childOrder && !appKitOff ? 0 : 1);
}

// runs `self --mtc-child [control]` with libMainThreadChecker; returns the exit status, the
// output in `out`; -2 if the checker library is not installed
static int RunMtcChild(const char *self, bool control, std::string &out)
{
	std::string lib;
	const char *dev = getenv("DEVELOPER_DIR");
	const char *cands[] = { dev, "/Applications/Xcode.app/Contents/Developer" };
	for (const char *c : cands)
	{
		if (!c)
			continue;
		std::string p = std::string(c) + "/usr/lib/libMainThreadChecker.dylib";
		if (access(p.c_str(), R_OK) == 0)
		{
			lib = p;
			break;
		}
	}
	if (lib.empty())
		return -2;
	std::vector<std::string> envs;
	for (char **e = environ; *e; ++e)
		if (strncmp(*e, "DYLD_INSERT_LIBRARIES=", 22) != 0)
			envs.push_back(*e);
	envs.push_back("DYLD_INSERT_LIBRARIES=" + lib);
	std::vector<char *> envp;
	for (std::string &s : envs)
		envp.push_back(&s[0]);
	envp.push_back(NULL);
	int fds[2];
	if (pipe(fds) != 0)
		return -1;
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
	posix_spawn_file_actions_adddup2(&fa, fds[1], 2);
	posix_spawn_file_actions_addclose(&fa, fds[0]);
	char a0[] = "ca_input_test", a1[] = "--mtc-child", a2[] = "control";
	char *argv[] = { a0, a1, control ? a2 : NULL, NULL };
	pid_t pid;
	int rc = posix_spawn(&pid, self, &fa, NULL, argv, envp.data());
	posix_spawn_file_actions_destroy(&fa);
	close(fds[1]);
	if (rc != 0)
	{
		close(fds[0]);
		return -1;
	}
	char buf[4096];
	ssize_t n;
	while ((n = read(fds[0], buf, sizeof(buf))) > 0)
		out.append(buf, (size_t)n);
	close(fds[0]);
	int status = 0;
	waitpid(pid, &status, 0);
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

// ---- keyboard layout helpers ----------------------------------------------------------------------------
// mac key + Carbon modifiers (>> 8) of a dead key in the current layout and what it makes with the
// base key `with` (0 if the layout has no dead key)
static bool FindDeadKey(int with, int *mac, unsigned *mods, unsigned short *composed)
{
	static const unsigned kMods[4] = { 0, 0x02, 0x08, 0x0A };   // none, shift, option, option+shift
	for (unsigned m : kMods)
		for (int kc = 0; kc < 0x7F; ++kc)
		{
			unsigned dead = 0;
			unsigned short buf[8];
			if (ltmac_KeyTranslate(kc, m, &dead, 0, buf, 8) != 0 || !dead)
				continue;
			int n = ltmac_KeyTranslate(with, 0, &dead, 0, buf, 8);
			if (n == 1 && buf[0] > 0x7F)
			{
				*mac = kc;
				*mods = m;
				*composed = buf[0];
				return true;
			}
		}
	return false;
}

// what the mac key types without modifiers in the current layout (`def` if nothing)
static unsigned short PlainChar(int kc, unsigned short def)
{
	unsigned dead = 0;
	unsigned short buf[8];
	return ltmac_KeyTranslate(kc, 0, &dead, 1, buf, 8) == 1 && buf[0] >= 0x20 ? buf[0] : def;
}

// Caps Lock from IOHIDSystem (independent of the CGEventSource state user32 reads); -1 unavailable
static int HidCapsLock()
{
	io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(kIOHIDSystemClass));
	if (!svc)
		return -1;
	io_connect_t conn = 0;
	kern_return_t kr = IOServiceOpen(svc, mach_task_self(), kIOHIDParamConnectType, &conn);
	IOObjectRelease(svc);
	if (kr != KERN_SUCCESS)
		return -1;
	bool state = false;
	kr = IOHIDGetModifierLockState(conn, kIOHIDCapsLockState, &state);
	IOServiceClose(conn);
	return kr == KERN_SUCCESS ? (state ? 1 : 0) : -1;
}

// the mac key that types `ch` without modifiers in the current layout, -1 if none
static int KeyForChar(unsigned short ch)
{
	for (int kc = 0; kc < 0x7F; ++kc)
	{
		unsigned dead = 0;
		unsigned short buf[8];
		if (ltmac_KeyTranslate(kc, 0, &dead, 1, buf, 8) == 1 && buf[0] == ch)
			return kc;
	}
	return -1;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc > 1 && !strcmp(argv[1], "--mtc-child"))
		return MtcChild(argc > 2 && !strcmp(argv[2], "control"));
	bool bWindow = argc > 1 && !strcmp(argv[1], "--window");
	dsi_SetConsoleEcho(false);

	// ---- window + Cocoa application -------------------------------------------------------------
	ltmac_EnsureApplication();
	ltmac_SetRawMouseOverride(0);      // NSEvent deltas for DirectInput until the raw-mouse check
	ltmac_SetInputMethodOverride(0);   // the keyboard-layout path, whatever input source is selected
	HWND hWnd = ltmac_CreateClientWindow("ca_input_test", 640, 400, bWindow, TestWndProc, 0, 0);
	g_ClientGlob.m_hMainWnd = hWnd;
	ltmac_SimulateActivate(1);   // deterministic focus (a test run may not own the keyboard focus)
	Pump();
	Check("window", hWnd != NULL && Find(WM_CREATE) && Find(WM_ACTIVATEAPP, 1), "%s window, WM_CREATE + WM_ACTIVATEAPP(1)",
		bWindow ? "NSWindow" : "offscreen");
	{
		RECT rc;
		GetClientRect(hWnd, &rc);
		Check("clientrect", rc.right == 640 && rc.bottom == 400, "GetClientRect %dx%d", (int)rc.right, (int)rc.bottom);
	}

	// ---- the engine's InputMgr (DirectInput 8 on Cocoa) with profile-style bindings --------------
	input_GetManager(&g_pInput);
	bool bInit = g_pInput->Init(g_pInput, &g_ClientConsoleState);
	g_pInput->AddAction(g_pInput, "Forward", ACT_FORWARD);
	g_pInput->AddAction(g_pInput, "Jump", ACT_JUMP);
	g_pInput->AddAction(g_pInput, "Fire", ACT_FIRE);
	g_pInput->AddAction(g_pInput, "WheelUp", ACT_WHEELUP);
	g_pInput->AddAction(g_pInput, "WheelDown", ACT_WHEELDOWN);
	g_pInput->AddAction(g_pInput, "Axis1", -1);
	g_pInput->AddAction(g_pInput, "Axis2", -2);
	char kbName[64] = "", mouseName[64] = "";
	g_pInput->GetDeviceName(DEVICETYPE_KEYBOARD, kbName, sizeof(kbName));
	g_pInput->GetDeviceName(DEVICETYPE_MOUSE, mouseName, sizeof(mouseName));
	bool bEn = g_pInput->EnableDevice(g_pInput, "##keyboard") && g_pInput->EnableDevice(g_pInput, "##mouse");
	// the bindings of Profiles/player.txt: Forward "##17" (W), Jump "##57" (Space), Fire "##3"
	// (mouse button 0), wheel via "##z-axis" ranges, look via the mouse axes
	bool bBind = g_pInput->AddBinding(g_pInput, kbName, "##17", "Forward", 0.0f, 0.0f) &&
		g_pInput->AddBinding(g_pInput, kbName, "##57", "Jump", 0.0f, 0.0f) &&
		g_pInput->AddBinding(g_pInput, mouseName, "##3", "Fire", 0.0f, 0.0f) &&
		g_pInput->AddBinding(g_pInput, mouseName, "##z-axis", "WheelUp", 0.10f, 255.0f) &&
		g_pInput->AddBinding(g_pInput, mouseName, "##z-axis", "WheelDown", -0.10f, -255.0f) &&
		g_pInput->AddBinding(g_pInput, mouseName, "##x-axis", "Axis1", 0.0f, 0.0f) &&
		g_pInput->AddBinding(g_pInput, mouseName, "##y-axis", "Axis2", 0.0f, 0.0f);
	Check("inputmgr", bInit && bEn && bBind && !strcmp(kbName, "Keyboard") && !strcmp(mouseName, "Mouse"),
		"Init %d, devices \"%s\"/\"%s\" enabled %d, 7 bindings %d", bInit, kbName, mouseName, bEn, bBind);
	{
		// (one device per call: input.cpp's GetDeviceObjects restarts its list for every device)
		int nKeys = 0, nMouse = 0;
		bool bW = false, bBtn0 = false;
		DeviceObject *pObjs = g_pInput->GetDeviceObjects(DEVICETYPE_KEYBOARD);
		for (DeviceObject *p = pObjs; p; p = p->m_pNext)
		{
			++nKeys;
			if (!strcmp(p->m_ObjectName, "W") && ((p->m_nObjectId >> 8) & 0xFFFF) == 17) bW = true;
		}
		g_pInput->FreeDeviceObjects(pObjs);
		pObjs = g_pInput->GetDeviceObjects(DEVICETYPE_MOUSE);
		for (DeviceObject *p = pObjs; p; p = p->m_pNext)
		{
			++nMouse;
			if (!strcmp(p->m_ObjectName, "Button 0") && ((p->m_nObjectId >> 8) & 0xFFFF) == 3) bBtn0 = true;
		}
		g_pInput->FreeDeviceObjects(pObjs);
		Check("objects", nKeys > 100 && nMouse == 11 && bW && bBtn0, "%d keys, %d mouse objects, W = instance 17, Button 0 = instance 3",
			nKeys, nMouse);
	}
	Read();

	// ---- keyboard: W down -> WM_KEYDOWN('W') + WM_CHAR('w') + action Forward ------------------------
	g_msgs.clear();
	ltmac_PostSyntheticKey(kW, 1, "w", 0);
	Pump();
	Read();
	const unsigned short wChar = PlainChar(kW, 'w');   // (the layout's character of the W key)
	const Msg *pDown = Find(WM_KEYDOWN, 'W');
	const Msg *pChar = Find(WM_CHAR, wChar);
	Check("key down", pDown && pChar && g_actions[ACT_FORWARD] && (GetAsyncKeyState('W') & 0x8000) &&
		ltmac_input::IsKeyDown(0x11) && pDown && ((pDown->l >> 16) & 0xFF) == 0x11,
		"WM_KEYDOWN %s (scan %d), WM_CHAR U+%04X %s, Forward %d, GetAsyncKeyState %d", pDown ? "VK_W" : "missing",
		pDown ? (int)((pDown->l >> 16) & 0xFF) : -1, wChar, pChar ? "ok" : "missing", g_actions[ACT_FORWARD],
		(GetAsyncKeyState('W') & 0x8000) != 0);
	g_msgs.clear();
	ltmac_PostSyntheticKey(kW, 0, "w", 0);
	Pump();
	Read();   // (input.cpp applies key-up events at the end of the frame that reads them)
	Read();
	Check("key up", Find(WM_KEYUP, 'W') && !g_actions[ACT_FORWARD] && !(GetAsyncKeyState('W') & 0x8000),
		"WM_KEYUP %s, Forward %d", Find(WM_KEYUP, 'W') ? "VK_W" : "missing", g_actions[ACT_FORWARD]);

	// The loading screen uses the async press bit, including a tap released between two frames.
	GetAsyncKeyState(VK_SPACE);
	ltmac_PostSyntheticKey(0x31, 1, " ", 0);
	ltmac_PostSyntheticKey(0x31, 0, " ", 0);
	Pump();
	const SHORT syncSpace = GetKeyState(VK_SPACE);
	const SHORT tappedSpace = GetAsyncKeyState(VK_SPACE);
	Check("async tap", !(syncSpace & 0x8000) && tappedSpace == 1 && GetAsyncKeyState(VK_SPACE) == 0,
		"released Space tap reports its press once, and GetKeyState does not consume it");
	ltmac_PostSyntheticKey(0x31, 1, " ", 0);
	Pump();
	const SHORT heldSpace = GetAsyncKeyState(VK_SPACE);
	Check("async held", (unsigned short)heldSpace == 0x8001 && (unsigned short)GetAsyncKeyState(VK_SPACE) == 0x8000,
		"held Space reports down + press once, then only down");
	ltmac_PostSyntheticKey(0x31, 0, " ", 0);
	Pump();
	Read();
	Read();

	// ---- modifiers (flagsChanged) and text ----------------------------------------------------------------
	g_msgs.clear();
	ltmac_PostSyntheticKey(kShift, 1, NULL, NSMOD_SHIFT_);
	Pump();
	bool bShiftDown = Find(WM_KEYDOWN, VK_SHIFT) && (GetAsyncKeyState(VK_SHIFT) & 0x8000) && (GetAsyncKeyState(0xA0) & 0x8000) &&
		ltmac_input::IsKeyDown(0x2A);
	ltmac_PostSyntheticKey(kShift, 0, NULL, 0);
	Pump();
	Check("modifiers", bShiftDown && Find(WM_KEYUP, VK_SHIFT) && !(GetAsyncKeyState(VK_SHIFT) & 0x8000),
		"shift: WM_KEYDOWN/UP VK_SHIFT, VK_LSHIFT state, DIK_LSHIFT");
	{
		// the text comes from the keyboard layout (TranslateMessage on UCKeyTranslate): the key that
		// types s-cedilla in this layout (Turkish), else any non-ASCII letter key, else 'w'
		unsigned short want = 0x015F;
		int kc = KeyForChar(want);
		for (unsigned short c = 0xE0; kc < 0 && c <= 0xFF; ++c)
			if ((kc = KeyForChar(c)) >= 0)
				want = c;
		if (kc < 0)
		{
			kc = kW;
			want = 'w';
		}
		g_msgs.clear();
		Key(kc);
		Key(kDelete, 0, "\x7F");   // backspace (NSEvent: DEL) -> WM_CHAR 0x08
		Key(kReturn, 0, "\r");
		Key(kTab, 0, "\t");
		Pump();
		Check("text", Find(WM_CHAR, want) && Find(WM_CHAR, 0x08) && Find(WM_CHAR, 0x0D) && Find(WM_CHAR, 0x09) &&
			Find(WM_KEYDOWN, VK_RETURN) && Count(WM_CHAR) == 4,
			"layout key 0x%02X -> WM_CHAR U+%04X, backspace 0x08, enter 0x0D, tab 0x09 (%d WM_CHAR)", kc, want,
			Count(WM_CHAR));
	}

	// ---- TranslateMessage-compatible characters by key code + modifiers ------------------------------------
	{
		g_msgs.clear();
		Key(kC, NSMOD_CTRL_);
		Pump();
		int ctrlC = CharAfterKeyDown('C');
		g_msgs.clear();
		Key(kKeypadEnter, 0, "\x03");
		Pump();
		int kpEnter = CharAfterKeyDown(VK_RETURN);
		const Msg *kpDown = Find(WM_KEYDOWN, VK_RETURN);
		bool kpExt = kpDown && (kpDown->l & (1 << 24));   // (g_msgs is reused below)
		g_msgs.clear();
		Key(kDelete, NSMOD_CTRL_);
		Pump();
		int ctrlBack = CharAfterKeyDown(VK_BACK);
		g_msgs.clear();
		Key(kReturn, NSMOD_CTRL_);
		Pump();
		int ctrlRet = CharAfterKeyDown(VK_RETURN);
		g_msgs.clear();
		Key(kA, NSMOD_CTRL_);
		Key(kV, NSMOD_CMD_);
		Key(kA, NSMOD_CMD_);
		Pump();
		int ctrlA = CharAfterKeyDown('A');
		bool cmdV = Find(WM_CHAR, 22) != NULL, cmdA = Count(WM_CHAR, 1) == 2;
		Check("chars", ctrlC == 0x03 && kpEnter == 0x0D && kpExt && ctrlBack == 0x7F &&
			ctrlRet == 0x0A && ctrlA == 0x01 && cmdV && cmdA,
			"Ctrl+C %#x, keypad Enter %#x (extended %d), Ctrl+Backspace %#x, Ctrl+Return %#x, Ctrl+A %#x, Cmd+V 22 %d, Cmd+A 1 %d",
			ctrlC, kpEnter, kpExt, ctrlBack, ctrlRet, ctrlA, cmdV, cmdA);
	}
	{
		// keys of other Apple keyboards: ABNT2 "/?" (0x5E) -> VK_ABNT_C1 / DIK 0x73, F18-F20, JIS eisu
		g_msgs.clear();
		ltmac_PostSyntheticKey(0x5E, 1, NULL, 0);
		Pump();
		bool abntDI = ltmac_input::IsKeyDown(0x73);
		const Msg *abnt = Find(WM_KEYDOWN, VK_ABNT_C1);
		ltmac_PostSyntheticKey(0x5E, 0, NULL, 0);
		Key(0x4F);
		Key(0x50);
		Key(0x5A);
		Key(0x66);
		Pump();
		Check("extra keys", abnt && ((abnt->l >> 16) & 0xFF) == 0x73 && abntDI && Find(WM_KEYDOWN, VK_F18) &&
			Find(WM_KEYDOWN, VK_F19) && Find(WM_KEYDOWN, VK_F20) && Find(WM_KEYDOWN, VK_NONCONVERT),
			"0x5E -> VK_ABNT_C1 scan 0x73 (DirectInput %d), F18/F19/F20, eisu -> VK_NONCONVERT", abntDI);
		// text without a key (an input method committing on its own): WM_CHAR, no WM_KEYDOWN
		g_msgs.clear();
		const unsigned short kText[2] = { 0xD55C, 0xAE00 };   // "Hangul"
		ltmac_ev_Key(hWnd, -1, 0, 0, 0, kText, 2, LTMAC_KEYTEXT_INPUT);
		Pump();
		Check("text only", Count(WM_CHAR) == 2 && Find(WM_CHAR, 0xD55C) && Find(WM_CHAR, 0xAE00) && !Find(WM_KEYDOWN),
			"committed text without a key -> 2 WM_CHAR, no WM_KEYDOWN");
	}
	{
		// dead keys of a keyboard layout, like TranslateMessage: the dead key keeps its real VK and
		// posts WM_DEADCHAR (spacing accent); the next key composes (WM_CHAR U+00E1); a key that
		// does not combine gets the accent first (Return -> accent + 0x0D, Esc -> accent + 0x1B, with
		// VK_RETURN / VK_ESCAPE); a key without characters (Left) leaves the dead key pending.
		// Brazilian ABNT2 (dead acute), else the current layout's dead key. No VK_PROCESSKEY.
		const bool abnt = ltmac_SetKeyboardLayoutOverride("com.apple.keylayout.Brazilian-ABNT2") != 0;
		int dk;
		unsigned dmods;
		unsigned short composed;
		if (FindDeadKey(kA, &dk, &dmods, &composed))
		{
			const unsigned long flags = ((dmods & 0x02) ? NSMOD_SHIFT_ : 0) | ((dmods & 0x08) ? NSMOD_OPT_ : 0);
			const WPARAM dvk = (WPARAM)ltmac_MacKeyToVK(dk);
			unsigned zero = 0;
			unsigned short accent = 0;
			ltmac_KeyTranslate(dk, dmods, &zero, 1, &accent, 1);
			bool anyProcess = false;
			// dead key, then A
			g_msgs.clear();
			Key(dk, flags);
			Pump();
			const bool first = Find(WM_KEYDOWN, dvk) && Count(WM_DEADCHAR) == 1 && Find(WM_DEADCHAR, accent) && !Find(WM_CHAR);
			anyProcess |= Find(WM_KEYDOWN, VK_PROCESSKEY) != NULL;
			g_msgs.clear();
			Key(kA);
			Pump();
			const bool comp = Find(WM_KEYDOWN, 'A') && Count(WM_CHAR) == 1 && Find(WM_CHAR, composed);
			anyProcess |= Find(WM_KEYDOWN, VK_PROCESSKEY) != NULL;
			// dead key, then Return / Esc
			g_msgs.clear();
			Key(dk, flags);
			Key(kReturn);
			Pump();
			std::vector<unsigned> ret = CharsAfterKeyDown(VK_RETURN);
			anyProcess |= Find(WM_KEYDOWN, VK_PROCESSKEY) != NULL;
			g_msgs.clear();
			Key(dk, flags);
			Key(0x35);   // Esc
			Pump();
			std::vector<unsigned> esc = CharsAfterKeyDown(VK_ESCAPE);
			anyProcess |= Find(WM_KEYDOWN, VK_PROCESSKEY) != NULL;
			const bool retOk = ret.size() == 2 && ret[0] == accent && ret[1] == 0x0D;
			const bool escOk = esc.size() == 2 && esc[0] == accent && esc[1] == 0x1B;
			// dead key, Left (no characters: still pending), A
			g_msgs.clear();
			Key(dk, flags);
			Key(0x7B);   // Left
			Key(kA);
			Pump();
			const bool pending = Find(WM_KEYDOWN, VK_LEFT) && CharsAfterKeyDown(VK_LEFT).empty() && Count(WM_CHAR) == 1 &&
				Find(WM_CHAR, composed);
			anyProcess |= Find(WM_KEYDOWN, VK_PROCESSKEY) != NULL;
			Check("dead key", first && comp && retOk && escOk && pending && !anyProcess,
				"%s key 0x%02X (VK %#lx) mods %#x: WM_DEADCHAR U+%04X %d, + A -> U+%04X %d, + Return -> %s%04X %04X, "
				"+ Esc -> %s%04X %04X, + Left + A pending %d, VK_PROCESSKEY %d",
				abnt ? "ABNT2" : "current layout", dk, (unsigned long)dvk, dmods, accent, first, composed, comp,
				retOk ? "" : "WRONG ", ret.size() > 0 ? ret[0] : 0u, ret.size() > 1 ? ret[1] : 0u, escOk ? "" : "WRONG ",
				esc.size() > 0 ? esc[0] : 0u, esc.size() > 1 ? esc[1] : 0u, pending, anyProcess);
		}
		else
			Check("dead key", true, "SKIP: no layout with a dead key");
		if (abnt)
			ltmac_SetKeyboardLayoutOverride(NULL);
	}
	{
		// an input method (forced): keys go through NSTextInputContext, marked text (a composition)
		// makes the key VK_PROCESSKEY. Driven by a dead key of the live layout, which the text input
		// system composes with marked text like an IME.
		ltmac_SetInputMethodOverride(1);
		int dk;
		unsigned dmods;
		unsigned short composed;
		if (FindDeadKey(kA, &dk, &dmods, &composed))
		{
			unsigned long flags = ((dmods & 0x02) ? NSMOD_SHIFT_ : 0) | ((dmods & 0x08) ? NSMOD_OPT_ : 0);
			g_msgs.clear();
			ltmac_PostSyntheticKey(dk, 1, NULL, flags);
			Pump();
			bool marked = ltmac_HasMarkedText() != 0;
			bool firstProcess = Find(WM_KEYDOWN, VK_PROCESSKEY) && !Find(WM_CHAR);
			ltmac_PostSyntheticKey(dk, 0, NULL, flags);
			g_msgs.clear();
			Key(kA);
			Pump();
			Check("ime path", marked && firstProcess && Find(WM_KEYDOWN, VK_PROCESSKEY) && Find(WM_CHAR, composed) &&
				Count(WM_CHAR) == 1 && !ltmac_HasMarkedText(),
				"key 0x%02X mods %#x: marked text + VK_PROCESSKEY, then key A -> WM_CHAR U+%04X", dk, dmods, composed);
		}
		else
			Check("ime path", true, "SKIP: the current keyboard layout has no dead key");
		// committed text is filtered like a layout's (no control / private-use characters); Ctrl
		// keys do not reach the text input system unless it composes (no quoted-insert state)
		g_msgs.clear();
		Key(kQ, NSMOD_CTRL_);
		Key(0x7A);   // F1
		Key(0x7E);   // Up
		Pump();
		const unsigned short kF1Text[1] = { 0xF704 }, kEscText[1] = { 0x1B };
		ltmac_ev_Key(hWnd, 0x7A, 0, 0, 0, kF1Text, 1, LTMAC_KEYTEXT_INPUT);
		ltmac_ev_Key(hWnd, 0x7A, 1, 0, 0, NULL, 0, 0);
		ltmac_ev_Key(hWnd, 0x35, 0, 0, 0, kEscText, 1, LTMAC_KEYTEXT_INPUT);
		ltmac_ev_Key(hWnd, 0x35, 1, 0, 0, NULL, 0, 0);
		DispatchAll();
		int bad = 0;
		for (const Msg &m : g_msgs)
			if (m.msg == WM_CHAR && m.w != 0x11 && m.w != 0x1B)
				++bad;
		ltmac_SetInputMethodOverride(0);
		Check("input filter", bad == 0 && Count(WM_CHAR, 0x11) == 1 && Count(WM_CHAR, 0x1B) == 1 && Find(WM_KEYDOWN, VK_F1) &&
			Find(WM_KEYDOWN, VK_UP),
			"Ctrl+Q 0x11, F1/Up no character, committed U+F704 dropped, committed Esc -> one 0x1B (%d other WM_CHAR)", bad);
	}

	// ---- ToUnicode / ToAscii / MapVirtualKey (UCKeyTranslate) -------------------------------------------
	{
		BYTE ks[256];
		memset(ks, 0, sizeof(ks));
		wchar_t out[4];
		WORD a[2] = { 0, 0 };
		int nA = ToAscii('A', 0, ks, a, 0);
		ks[VK_SHIFT] = 0x80;
		int nU = ToUnicode('A', 0, ks, out, 4, 0);
		wchar_t shiftA = out[0];
		ks[VK_SHIFT] = 0;
		ks[VK_CONTROL] = 0x80;
		int nC = ToUnicode('C', 0, ks, out, 4, 0);
		wchar_t ctrlC = out[0];
		ks[VK_CONTROL] = 0;
		int nLeft = ToUnicode(VK_LEFT, 0, ks, out, 4, 0);
		Check("tounicode", nA == 1 && (a[0] & 0xFF) == 'a' && nU == 1 && shiftA == L'A' && nC == 1 && ctrlC == 3 && nLeft == 0,
			"ToAscii(A) '%c', ToUnicode(Shift+A) '%c', Ctrl+C %#x, VK_LEFT %d", (char)a[0], (char)shiftA, (unsigned)ctrlC, nLeft);
		// ABNT2 (Brazilian) layout: the dead acute composes, the ABNT_C1 key types '/'
		if (ltmac_SetKeyboardLayoutOverride("com.apple.keylayout.Brazilian-ABNT2"))
		{
			int nDead = ToUnicode(VK_OEM_4, 0, ks, out, 4, 0);
			wchar_t accent = out[0];
			int nComp = ToUnicode('A', 0, ks, out, 4, 0);
			wchar_t aacute = out[0];
			int nSlash = ToUnicode(VK_ABNT_C1, 0, ks, out, 4, 0);
			wchar_t slash = out[0];
			ltmac_SetKeyboardLayoutOverride(NULL);
			Check("abnt2", nDead == -1 && accent == 0x00B4 && nComp == 1 && aacute == 0x00E1 && nSlash == 1 && slash == L'/',
				"dead acute -1 (U+%04X) + A -> U+%04X, ABNT_C1 -> '%c'", (unsigned)accent, (unsigned)aacute, (char)slash);
		}
		else
			Check("abnt2", true, "SKIP: com.apple.keylayout.Brazilian-ABNT2 not installed");
		UINT vsc = MapVirtualKey('A', MAPVK_VK_TO_VSC), vk = MapVirtualKey(0x1E, MAPVK_VSC_TO_VK);
		UINT rctl = MapVirtualKey(VK_RCONTROL, MAPVK_VK_TO_VSC_EX), rsh = MapVirtualKey(0x36, MAPVK_VSC_TO_VK_EX);
		UINT rctlVk = MapVirtualKey(0xE01D, MAPVK_VSC_TO_VK_EX), ch = MapVirtualKey('A', MAPVK_VK_TO_CHAR);
		UINT left = MapVirtualKey(VK_LEFT, MAPVK_VK_TO_VSC), kp4 = MapVirtualKey(0x4B, MAPVK_VSC_TO_VK);
		Check("mapvk", vsc == 0x1E && vk == 'A' && rctl == 0xE01D && rsh == VK_RSHIFT && rctlVk == VK_RCONTROL && ch == 'A' &&
			left == 0x4B && kp4 == VK_LEFT,
			"A->%#x, 0x1E->%#x, VK_RCONTROL->%#x, 0x36->%#x, 0xE01D->%#x, char(A)=%#x, VK_LEFT->%#x, 0x4B->%#x",
			vsc, vk, rctl, rsh, rctlVk, ch, left, kp4);
	}

	// ---- Caps Lock / Num Lock state ---------------------------------------------------------------------
	{
		// Caps Lock: compared with IOHIDSystem's lock state (an independent source); manual step for
		// the plan's "started with Caps Lock on": CA_INPUT_TEST_CAPS=1 (or 0) = the expected state
		BYTE ks[256];
		GetKeyboardState(ks);
		const int caps = GetKeyState(VK_CAPITAL) & 1;
		const int hid = HidCapsLock();
		const char *expectEnv = getenv("CA_INPUT_TEST_CAPS");
		const int expect = expectEnv && *expectEnv ? atoi(expectEnv) : -1;
		Check("locks", (hid < 0 || caps == hid) && (ks[VK_CAPITAL] & 1) == caps && (expect < 0 || caps == expect) &&
			(GetKeyState(VK_NUMLOCK) & 1) && (ks[VK_NUMLOCK] & 1),
			"GetKeyState(VK_CAPITAL)&1 = %d, IOHIDSystem Caps Lock %d%s, expected %s; Num Lock on", caps, hid,
			hid < 0 ? " (unavailable)" : "", expect < 0 ? "- (set CA_INPUT_TEST_CAPS)" : (expect ? "1" : "0"));
	}

	// ---- mouse: motion (DirectInput axes + WM_MOUSEMOVE), button 0 = Fire, wheel ------------------------
	g_msgs.clear();
	ltmac_PostSyntheticMouse(0, 0, 100.0, 50.0, 25, -10, 0.0);
	Pump();
	Read();
	const Msg *pMove = Find(WM_MOUSEMOVE);
	int mx = pMove ? (short)LOWORD(pMove->l) : -1, my = pMove ? (short)HIWORD(pMove->l) : -1;
	Check("mouse move", pMove && mx == 100 && my == 50 && g_axes[0] > 0.0f && g_axes[1] < 0.0f,
		"WM_MOUSEMOVE (%d,%d), DirectInput axes x %.2f y %.2f", mx, my, g_axes[0], g_axes[1]);
	// InputMgr's scale of a device count per axis (from the (25,-10) motion above)
	const float scaleX = g_axes[0] / 25.0f, scaleY = g_axes[1] / -10.0f;
	g_msgs.clear();
	ltmac_PostSyntheticMouse(1, 0, 120.0, 60.0, 0, 0, 0.0);
	Pump();
	Read();
	bool bFire = g_actions[ACT_FIRE] != 0;
	const Msg *pLB = Find(WM_LBUTTONDOWN);
	ltmac_PostSyntheticMouse(2, 0, 120.0, 60.0, 0, 0, 0.0);
	Pump();
	Read();
	Read();
	Check("mouse button", bFire && pLB && (short)LOWORD(pLB->l) == 120 && Find(WM_LBUTTONUP) && !g_actions[ACT_FIRE],
		"WM_LBUTTONDOWN/UP at (120,60), Fire on then off");
	g_msgs.clear();
	ltmac_PostSyntheticMouse(3, 0, 120.0, 60.0, 0, 0, 2.0);
	Pump();
	Read();
	const Msg *pWheel = Find(WM_MOUSEWHEEL);
	int wheelDelta = pWheel ? (short)HIWORD(pWheel->w) : 0;
	Check("wheel", pWheel && wheelDelta == 240 && g_actions[ACT_WHEELUP] && !g_actions[ACT_WHEELDOWN],
		"WM_MOUSEWHEEL delta %d, WheelUp %d", wheelDelta, g_actions[ACT_WHEELUP]);
	{
		// trackpad: 10 events of 12 points -> exactly one notch
		g_msgs.clear();
		int afterNine = 0;
		for (int i = 0; i < 10; ++i)
		{
			ltmac_PostSyntheticMouse(4, 0, 120.0, 60.0, 0, 0, 12.0);
			Pump();
			if (i == 8)
				afterNine = Count(WM_MOUSEWHEEL);
		}
		const Msg *pw = Find(WM_MOUSEWHEEL);
		Check("wheel notch", afterNine == 0 && Count(WM_MOUSEWHEEL) == 1 && pw && (short)HIWORD(pw->w) == 120,
			"10 x 12 trackpad points -> %d WM_MOUSEWHEEL (delta %d), none after 9", Count(WM_MOUSEWHEEL),
			pw ? (short)HIWORD(pw->w) : 0);
	}
	Read();

	// ---- raw mouse (B26): DirectInput from the raw source, WM_MOUSEMOVE from the NSEvent ---------------
	{
		ltmac_SetRawMouseOverride(1);   // a raw source (GCMouse) is present
		Read();
		g_msgs.clear();
		ltmac_PostSyntheticMouse(0, 0, 110.0, 55.0, 25, -10, 0.0);   // accelerated motion: up-right
		ltmac_InjectRawMouse(7.0, 3.0);                              // raw device counts: down-right
		Pump();
		Pump();
		Read();
		float rx = g_axes[0], ry = g_axes[1];
		bool move1 = Find(WM_MOUSEMOVE) != NULL;
		// the raw source idle (> 100 ms): motion of another pointing device (NSEvent only, e.g. the
		// trackpad next to an external mouse) still reaches DirectInput
		usleep(150 * 1000);
		for (int i = 0; i < 4; ++i)
		{
			// (input.cpp smooths an axis over its last 3 samples; idle reads add zero samples, so the
			// measurement starts from the same flat history as the scale measurement)
			usleep(3000);
			Read();
		}
		g_msgs.clear();
		ltmac_PostSyntheticMouse(0, 0, 105.0, 52.0, 25, -10, 0.0);
		Pump();
		Pump();
		Read();
		float fx = g_axes[0], fy = g_axes[1];
		bool move2 = Find(WM_MOUSEMOVE) != NULL;
		ltmac_SetRawMouseOverride(0);
		Check("raw mouse", move1 && move2 && fabsf(rx - 7.0f * scaleX) < 0.01f && fabsf(ry - 3.0f * scaleY) < 0.01f &&
			fabsf(fx - 25.0f * scaleX) < 0.01f && fabsf(fy + 10.0f * scaleY) < 0.01f,
			"raw source moving: DirectInput = raw counts (7,3): x %.2f y %.2f; raw source idle: NSEvent (25,-10) -> "
			"x %.2f y %.2f; WM_MOUSEMOVE both times", rx, ry, fx, fy);
	}

	// ---- Engine2.exe mouse input (input.cpp's ENGINE2 blocks): MouseSmoothingEnable, default 0 --------
	// Unsmoothed, every frame's axis offset is the raw counts of that frame times one constant
	// (3 x the sensitivity: Engine2's compensation for the dropped 3-sample average), whatever the
	// frame time / report count. A 1 kHz mouse is emulated with 1..19 reports of (3,-1) counts per
	// frame; MouseSmoothingEnable 1 (Engine.exe's path) is measured as the control: its offsets
	// follow the average of the last 3 samples, so the per-frame ratio wobbles.
	{
		const int defSmooth = g_CV_MouseSmoothingEnable;
		ltmac_SetRawMouseOverride(1);
		struct Run { float maxDevX, maxDevY, ratio; double sumAxis; long sumCounts; std::string trace; };
		auto measure = [&](int smooth) {
			Run r = { 0.0f, 0.0f, 0.0f, 0.0, 0, "" };
			g_CV_MouseSmoothingEnable = smooth;
			for (int i = 0; i < 6; ++i) { usleep(3000); Pump(); Read(); }   // flat history, nothing pending
			for (int f = 0; f < 40; ++f)
			{
				const int k = 1 + (f * 7) % 19;
				for (int i = 0; i < k; ++i)
					ltmac_InjectRawMouse(3.0, -1.0);
				Pump();
				Read();
				// (scaleX / scaleY: offset per count measured above, with the unsmoothed default)
				const float ex = 3.0f * k * scaleX, ey = -1.0f * k * scaleY;
				const float dx = fabsf(g_axes[0] / ex - 1.0f), dy = fabsf(g_axes[1] / ey - 1.0f);
				r.maxDevX = std::max(r.maxDevX, dx);
				r.maxDevY = std::max(r.maxDevY, dy);
				r.sumAxis += g_axes[0];
				r.sumCounts += 3 * k;
				if (f < 8)
				{
					char b[48];
					snprintf(b, sizeof(b), "%s%d:%.3g", f ? " " : "", 3 * k, g_axes[0] / scaleX);
					r.trace += b;
				}
			}
			for (int i = 0; i < 6; ++i) { usleep(3000); Pump(); Read(); r.sumAxis += g_axes[0]; }
			r.ratio = (float)(r.sumAxis / (r.sumCounts * scaleX));
			return r;
		};
		Run raw = measure(0), smooth = measure(1);

		// real time: a 1000 Hz report stream from another thread while frames of 2..17 ms run;
		// nothing is lost (the sum of the offsets = the sum of the counts)
		g_CV_MouseSmoothingEnable = 0;
		for (int i = 0; i < 6; ++i) { usleep(3000); Pump(); Read(); }
		struct Feeder { static void *Run(void *p) {
			for (int i = 0; i < 400; ++i) { ltmac_InjectRawMouse(2.0, 0.0); usleep(1000); }
			*(volatile int *)p = 1;
			return NULL; } };
		volatile int fed = 0;
		pthread_t t;
		pthread_create(&t, NULL, Feeder::Run, (void *)&fed);
		double sum = 0.0;
		int frames = 0;
		while (!fed)
		{
			usleep(2000 + (frames * 5000) % 15000);
			Pump();
			Read();
			sum += g_axes[0];
			++frames;
		}
		pthread_join(t, NULL);
		for (int i = 0; i < 4; ++i) { usleep(3000); Pump(); Read(); sum += g_axes[0]; }
		const double rtCounts = sum / scaleX;
		g_CV_MouseSmoothingEnable = defSmooth;
		ltmac_SetRawMouseOverride(0);
		Check("engine2 mouse", defSmooth == 0 && raw.maxDevX < 1e-4f && raw.maxDevY < 1e-4f && fabsf(raw.ratio - 1.0f) < 1e-4f &&
			smooth.maxDevX > 0.05f && fabs(rtCounts - 800.0) < 0.5,
			"MouseSmoothingEnable default %d; unsmoothed: per-frame offset / counts constant (max deviation x %.2g y %.2g, "
			"total %.4f of the counts) [counts:offset %s]; smoothed control (Engine.exe): max deviation %.0f%% "
			"[%s]; 1 kHz stream over %d frames of 2-17 ms: %.2f of 800 counts", defSmooth, raw.maxDevX, raw.maxDevY,
			raw.ratio, raw.trace.c_str(), smooth.maxDevX * 100.0f, smooth.trace.c_str(), frames, rtCounts);
	}

	// ---- relative mouse: SetCursorPos with a hidden cursor locks the mouse, GetCursorPos is virtual -----
	{
		ShowCursor(FALSE);
		SetCursorPos(400, 300);
		POINT p;
		GetCursorPos(&p);
		bool bRel = ltmac_IsMouseRelative() && p.x == 400 && p.y == 300;
		double cx = 0, cy = 0;
		ltmac_GetCachedMouseScreenPos(&cx, &cy);
		ShowCursor(TRUE);
		Check("relative", bRel && cx == 400 && cy == 300 && !ltmac_IsMouseRelative(),
			"hidden cursor + SetCursorPos -> locked, virtual cursor (%d,%d) (MSG.pt cache too); ShowCursor releases",
			(int)p.x, (int)p.y);
	}

	// ---- timers (B24) ------------------------------------------------------------------------------------
	{
		g_msgs.clear();
		UINT_PTR id = SetTimer(hWnd, 10737, 100, NULL);
		RunFor(1000);
		DispatchAll();
		int n = Count(WM_TIMER, 10737);
		BOOL killed = KillTimer(hWnd, 10737);
		g_msgs.clear();
		RunFor(300);
		int after = Count(WM_TIMER, 10737);
		Check("timer", id == 10737 && n >= 9 && n <= 11 && killed && after == 0 && !KillTimer(hWnd, 10737),
			"SetTimer(10737, 100 ms): %d WM_TIMER in 1 s; KillTimer -> %d more", n, after);
		// same (hwnd, id) again replaces; missed periods coalesce into one WM_TIMER
		SetTimer(hWnd, 1, 30, NULL);
		SetTimer(hWnd, 1, 200, NULL);
		g_msgs.clear();
		RunFor(450);
		int replaced = Count(WM_TIMER, 1);
		KillTimer(hWnd, 1);
		SetTimer(hWnd, 2, 20, NULL);
		usleep(250 * 1000);
		g_msgs.clear();
		DispatchAll();
		int coalesced = Count(WM_TIMER, 2);
		KillTimer(hWnd, 2);
		// window-less timer with a TIMERPROC: DispatchMessage calls it
		UINT_PTR tid = SetTimer(NULL, 0, 30, TestTimerProc);
		RunFor(250);
		int procCalls = g_timerProcCalls;
		bool procId = g_timerProcId == tid;
		KillTimer(NULL, tid);
		Check("timer rules", replaced == 2 && coalesced == 1 && tid != 0 && procCalls >= 6 && procCalls <= 9 && procId,
			"replace: %d (200 ms in 450 ms), coalesced: %d, TIMERPROC (id %#lx): %d calls in 250 ms", replaced, coalesced,
			(unsigned long)tid, procCalls);
	}

	// ---- B10: PostMessage from a pthread, no AppKit off the main thread ---------------------------------
	{
		g_postWnd = hWnd;
		const unsigned long appKitBefore = ltmac_AppKitOffMainCalls();
		int got[2] = { 0, 0 };
		bool order[2] = { true, true };
		unsigned long offCalls[2] = { 0, 0 };
		for (int pass = 0; pass < 2; ++pass)
		{
			// pass 0: posts only - Post() must not reach window_mac at all (only the lock-free cursor
			// cache): no off-main call; pass 1: posts + window/cursor queries, answered from caches
			g_postQueries = pass == 1;
			g_msgs.clear();
			unsigned long offBefore = ltmac_OffMainThreadCalls();
			pthread_t t;
			pthread_create(&t, NULL, PostThread, NULL);
			pthread_join(t, NULL);
			offCalls[pass] = ltmac_OffMainThreadCalls() - offBefore;
			DispatchAll();
			for (const Msg &m : g_msgs)
				if (m.msg == WM_TEST_POST)
				{
					if ((int)m.w != got[pass])
						order[pass] = false;
					++got[pass];
				}
		}
		g_postQueries = true;
		const unsigned long appKitOff = ltmac_AppKitOffMainCalls() - appKitBefore;
		Check("postthread", got[0] == kPostCount && order[0] && got[1] == kPostCount && order[1] && offCalls[0] == 0 &&
			offCalls[1] > 0 && appKitOff == 0,
			"2 x %d PostMessage from a pthread received in order; posts alone: %lu off-main calls into window_mac; "
			"with queries: %lu answered from the cache; AppKit branches off the main thread: %lu",
			kPostCount, offCalls[0], offCalls[1], appKitOff);
		std::string out, outControl;
		int rc = RunMtcChild(argv[0], false, out);
		if (rc == -2)
			Check("mainthread", true, "SKIP: libMainThreadChecker.dylib not found (Xcode)");
		else
		{
			int rcControl = RunMtcChild(argv[0], true, outControl);
			bool clean = out.find("Main Thread Checker") == std::string::npos;
			bool controlSeen = outControl.find("Main Thread Checker") != std::string::npos;
			Check("mainthread", rc == 0 && clean && controlSeen && rcControl == 0,
				"Main Thread Checker: 10000 posts + queries from a pthread (hidden NSWindow) -> exit %d (0 = all received "
				"in order, no AppKit branch off main), %s; control (-[NSView init] off main) %s",
				rc, clean ? "no report" : "REPORTED", controlSeen ? "reported" : "NOT reported");
			if (!clean || rc != 0)
				printf("%s\n", out.c_str());
		}
	}

	// ---- clipboard (NSPasteboard; a private pasteboard, the user's clipboard is not touched) ------------
	{
		char pbName[64];
		snprintf(pbName, sizeof(pbName), "com.combatarms.ca_input_test.%d", (int)getpid());
		ltmac_UsePrivatePasteboard(pbName);
		static const wchar_t kText[] = L"Jogador şğü€";
		BOOL notOpen = GetClipboardData(CF_UNICODETEXT) == NULL;
		BOOL opened = OpenClipboard(hWnd);
		EmptyClipboard();
		HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, sizeof(kText));
		memcpy(GlobalLock(h), kText, sizeof(kText));
		GlobalUnlock(h);
		bool set = SetClipboardData(CF_UNICODETEXT, h) == h;
		CloseClipboard();
		GlobalFree(h);   // (like GUIEditCtrl::CopyToClipboard: SetClipboardData copied it)
		bool avail = IsClipboardFormatAvailable(CF_UNICODETEXT) && IsClipboardFormatAvailable(CF_TEXT);
		OpenClipboard(NULL);
		const wchar_t *u = (const wchar_t *)GlobalLock(GetClipboardData(CF_UNICODETEXT));
		bool uniOk = u && wcscmp(u, kText) == 0;
		const char *a = (const char *)GetClipboardData(CF_TEXT);
		bool textOk = a && !strcmp(a, "Jogador \xC5\x9F\xC4\x9F\xC3\xBC\xE2\x82\xAC");
		// CF_TEXT in (UTF-8), CF_UNICODETEXT out
		EmptyClipboard();
		char *t = (char *)GlobalAlloc(GMEM_FIXED, 16);
		strcpy(t, "caf\xC3\xA9");
		SetClipboardData(CF_TEXT, t);
		GlobalFree(t);
		u = (const wchar_t *)GetClipboardData(CF_UNICODETEXT);
		bool backOk = u && wcscmp(u, L"café") == 0;
		CloseClipboard();
		ltmac_UsePrivatePasteboard(NULL);
		Check("clipboard", notOpen && opened && set && avail && uniOk && textOk && backOk,
			"CF_UNICODETEXT round trip %d (data copied), CF_TEXT = UTF-8 %d, CF_TEXT -> CF_UNICODETEXT %d", uniOk, textOk, backOk);
	}

	// ---- cursor (R10): IDC_CA_ARROW = the engine's arrow.cur, pixel for pixel ---------------------------
	{
		void *c = ltmac_LoadCursorImage((const char *)(uintptr_t)154);
		std::vector<unsigned char> ref(256 * 256 * 4), img(256 * 256 * 4);
		int rw = 0, rh = 0, rhx = -1, rhy = -1, iw = 0, ih = 0;
		double hx = -1, hy = -1;
		bool dec = ltmac_DecodeCursorFile(kLTMacArrowCur, (int)sizeof(kLTMacArrowCur), ref.data(), 256 * 256, &rw, &rh, &rhx, &rhy);
		bool got = ltmac_GetCursorImageRGBA(c, img.data(), 256 * 256, &iw, &ih, &hx, &hy) != 0;
		int opaque = 0, clear = 0;
		for (int i = 0; i < rw * rh; ++i)
		{
			if (ref[i * 4 + 3] == 255) ++opaque;
			else if (ref[i * 4 + 3] == 0) ++clear;
		}
		bool same = got && dec && iw == rw && ih == rh && !memcmp(ref.data(), img.data(), (size_t)rw * rh * 4);
		ltmac_SetCursor(c);
		Check("cursor", dec && rw == 32 && rh == 32 && rhx == 0 && rhy == 0 && opaque == 397 && clear == 1024 - 397 && same &&
			hx == 0 && hy == 0,
			"arrow.cur 32x32 (%d opaque px) -> NSCursor %dx%d hot (%g,%g), pixels %s", opaque, iw, ih, hx, hy,
			same ? "equal" : "DIFFERENT");
	}

	// ---- window style (R12): no resize, no zoom, no macOS full screen ------------------------------------
	{
		const unsigned long kResizable = 1ul << 3, kTitled = 1ul << 0, kClosable = 1ul << 1, kMini = 1ul << 2;
		const unsigned long kFullScreenNone = 1ul << 9;
		unsigned long base = ltmac_WindowedStyleMask();
		// a real NSWindow: the test window (--window) or one that is never shown
		void *probe = bWindow ? (void *)hWnd : ltmac_CreateMainWindow("style probe", 320, 200, 2);
		unsigned long mask = 0, behavior = 0;
		int zoom = 1;
		int info = ltmac_GetWindowStyleInfo(probe, &mask, &zoom, &behavior);
		if (!bWindow) {
			const bool windowedKey = ltmac_CanWindowBecomeKey(probe) != 0;
			ltmac_PrepareRenderWindow(probe, 320, 200, 0);
			const bool fullscreenKey = ltmac_CanWindowBecomeKey(probe) != 0;
			ltmac_PrepareRenderWindow(probe, 320, 200, 1);
			Check("fullscreen-focus", windowedKey && fullscreenKey && ltmac_CanWindowBecomeKey(probe),
				"windowed -> borderless fullscreen -> windowed retain keyboard focus eligibility");
		}
		if (!bWindow)
			ltmac_DestroyMainWindow(probe);
		Check("style", base == (kTitled | kClosable | kMini) && info && !(mask & kResizable) && (mask & kMini) && !zoom &&
			(behavior & kFullScreenNone),
			"styleMask %#lx (no Resizable), zoom button %s, collectionBehavior %#lx", mask, zoom ? "enabled" : "disabled",
			behavior);
	}

	// ---- presentation (Retina, fullscreen, aspect): where a render mode's back buffer is shown ----------
	// A real NSWindow that is never shown, sized by ltmac_PrepareRenderWindow like render_a's d3d_Init
	// does: windowed 1280x800 = 1280x800 points (one back buffer pixel per point: the game covers the
	// share of the desktop Engine.exe's window covers on Windows, a pixel is 2x2 physical pixels on
	// Retina, magnified with nearest filtering = sharp); 2560x1600 windowed on a 2x screen = 1280x800
	// points (one pixel per physical pixel); fullscreen 1280x800 = aspect-fitted into the area below
	// the camera housing (letterbox, linear), the mouse mapping follows the fitted rect; fullscreen at
	// the panel's native pixel size = the whole screen 1:1 (nearest); the drawable is always the back
	// buffer.
	{
		double fr[4], safe[4];
		ltmac_GetScreenAreas(fr, safe);
		void *probe = ltmac_CreateMainWindow("presentation probe", 1280, 800, 2);
		double r[4], d[2], k = 1.0;
		int nearest = -1;
		std::string info;
		bool ok = fr[2] > 0;
		auto Info = [&](const char *name) {
			int n = -1;
			ltmac_GetPresentationInfo(probe, r, d, &k, &n);
			nearest = n;
			char b[200];
			snprintf(b, sizeof(b), "%s%s: view %.1fx%.1f at (%.1f,%.1f) pt, drawable %.0fx%.0f, %s", info.empty() ? "" : "; ", name,
				r[2], r[3], r[0], r[1], d[0], d[1], n ? "nearest" : "linear");
			info += b;
		};
		auto Near = [](double a, double b, double tol) { return fabs(a - b) <= tol; };
		// windowed 1280x800
		ltmac_PrepareRenderWindow(probe, 1280, 800, 1);
		Info("windowed 1280x800");
		const bool intScale = Near(k, floor(k + 0.5), 1e-6);
		ok = ok && Near(r[2], 1280, 0.01) && Near(r[3], 800, 0.01) && d[0] == 1280 && d[1] == 800 && nearest == (intScale ? 1 : 0);
		// windowed at twice that (a Retina pixel mode): one back buffer pixel per physical pixel
		ltmac_PrepareRenderWindow(probe, 2560, 1600, 1);
		Info("windowed 2560x1600");
		if (k >= 2.0 && safe[2] <= 1800 && safe[3] <= 1200)   // (a laptop-sized desktop: 1280x800 pt is near the largest fit)
			ok = ok && Near(r[2], 2560 / k, 0.01) && Near(r[3], 1600 / k, 0.01) && d[0] == 2560 && nearest == 1;
		// windowed at the desktop's own point size (1728x1117 on a 16" MacBook Pro): too tall for the
		// visible frame; the largest fit, not one pixel per physical pixel (half the size)
		const int dw = (int)floor(fr[2] + 0.5), dh = (int)floor(fr[3] + 0.5);
		ltmac_PrepareRenderWindow(probe, dw, dh, 1);
		char db[40];
		snprintf(db, sizeof(db), "windowed %dx%d", dw, dh);
		Info(db);
		ok = ok && r[2] > 0.75 * dw && r[2] <= dw && Near(r[2] / r[3], (double)dw / dh, 2.0 / r[3]) && d[0] == dw && d[1] == dh;
		// fullscreen 1280x800: fitted into the safe area, aspect kept, centered
		ltmac_PrepareRenderWindow(probe, 1280, 800, 0);
		Info("fullscreen 1280x800");
		const double px = 1.0 / k;
		ok = ok && ltmac_IsFullscreen(probe) && d[0] == 1280 && d[1] == 800 && Near(r[2] / r[3], 1.6, 2 * px / r[3] + 1e-6) &&
			r[0] >= safe[0] - 1e-6 && r[1] >= safe[1] - 1e-6 && r[0] + r[2] <= safe[0] + safe[2] + 1e-6 &&
			r[1] + r[3] <= safe[1] + safe[3] + 1e-6 && (Near(r[2], safe[2], px) || Near(r[3], safe[3], px)) &&
			Near(r[0] - safe[0], safe[0] + safe[2] - r[0] - r[2], px + 1e-6);
		// the Win32 mapping follows the fitted rect: its center is the back buffer's center
		POINT pc = { (LONG)floor(r[0] + r[2] / 2), (LONG)floor(r[1] + r[3] / 2) };
		ScreenToClient((HWND)probe, &pc);
		POINT p0 = { 0, 0 };
		ClientToScreen((HWND)probe, &p0);
		char mb[96];
		snprintf(mb, sizeof(mb), "; screen center -> client (%d,%d), client (0,0) -> screen (%d,%d)", (int)pc.x, (int)pc.y,
			(int)p0.x, (int)p0.y);
		info += mb;
		ok = ok && abs((int)pc.x - 640) <= 1 && abs((int)pc.y - 400) <= 1 && abs((int)p0.x - (int)floor(r[0])) <= 1 &&
			abs((int)p0.y - (int)floor(r[1])) <= 1;
		// fullscreen at the panel's native pixel size: the whole screen, 1:1
		const int nw = (int)floor(fr[2] * k + 0.5), nh = (int)floor(fr[3] * k + 0.5);
		ltmac_PrepareRenderWindow(probe, nw, nh, 0);
		char nb[32];
		snprintf(nb, sizeof(nb), "fullscreen %dx%d", nw, nh);
		Info(nb);
		ok = ok && Near(r[0], fr[0], 1e-6) && Near(r[1], fr[1], 1e-6) && Near(r[2], fr[2], 1e-6) && Near(r[3], fr[3], 1e-6) &&
			nearest == (intScale ? 1 : 0);
		// back to the window (the options' windowed mode)
		ltmac_PrepareRenderWindow(probe, 1280, 800, 0);
		ltmac_PrepareRenderWindow(probe, 1280, 800, 1);
		Info("windowed again");
		ok = ok && !ltmac_IsFullscreen(probe) && Near(r[2], 1280, 0.01) && Near(r[3], 800, 0.01);
		ltmac_DestroyMainWindow(probe);
		D3D9MSetPresentationLayer(NULL);
		char hb[160];
		snprintf(hb, sizeof(hb), " (screen %.0fx%.0f pt, safe area %.0fx%.0f at y %.0f, backing scale %.0f)", fr[2], fr[3], safe[2],
			safe[3], safe[1], k);
		Check("presentation", ok, "%s%s", info.c_str(), hb);
	}

	// ---- a window destroyed while other threads use it (setters queued before, queries after) -------
	{
		g_doomedWnd = ltmac_CreateMainWindow("destroyed probe", 320, 200, 2);
		pthread_t t;
		pthread_create(&t, NULL, QueueSettersThread, NULL);
		pthread_join(t, NULL);
		ltmac_DestroyMainWindow(g_doomedWnd);   // before the queued blocks run
		for (int i = 0; i < 5; ++i)
		{
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);   // (runs the main queue)
			ltmac_PumpEvents();
		}
		pthread_create(&t, NULL, QueryDestroyedThread, NULL);
		pthread_join(t, NULL);
		RECT rc;
		GetClientRect(hWnd, &rc);
		Check("destroyed", g_doomedVisible == 0 && g_doomedRect == 0.0 && g_doomedW == 0 && rc.right == 640,
			"setters queued from a pthread ran after DestroyWindow without touching it; queries from a pthread: "
			"visible/minimized %d, rects %g, size %d; the main window unaffected", g_doomedVisible, g_doomedRect, g_doomedW);
	}

	// ---- focus loss: everything is released, devices unacquired; regained: input works again -----------
	ltmac_PostSyntheticKey(kSpace, 1, " ", 0);
	Pump();
	Read();
	bool bJump = g_actions[ACT_JUMP] != 0;
	g_msgs.clear();
	ltmac_SimulateActivate(0);
	Pump();
	Read();
	bool bLost = Find(WM_ACTIVATEAPP, 0) && !g_actions[ACT_JUMP] && !(GetAsyncKeyState(VK_SPACE) & 0x8000) &&
		!ltmac_input::IsKeyDown(0x39) && Find(WM_KEYUP, VK_SPACE);
	ltmac_SimulateActivate(1);
	Pump();
	g_pInput->ClearInput();   // what the engine's WM_ACTIVATEAPP handler does on regaining focus
	ltmac_PostSyntheticKey(kW, 1, "w", 0);
	Pump();
	Read();
	bool bAgain = g_actions[ACT_FORWARD] != 0;
	ltmac_PostSyntheticKey(kW, 0, "w", 0);
	Pump();
	Check("focus", bJump && bLost && Find(WM_ACTIVATEAPP, 1) && bAgain,
		"Jump %d before; WM_ACTIVATEAPP(0) releases keys + DirectInput; after WM_ACTIVATEAPP(1) Forward %d", bJump, bAgain);

	// ---- window procedure subclassing (the client shell's GWL_WNDPROC hook) -----------------------------
	{
		static int s_hooked = 0;
		struct Hook { static LRESULT Proc(HWND h, UINT m, WPARAM w, LPARAM l)
			{ if (m == WM_CHAR) ++s_hooked; return CallWindowProc(TestWndProc, h, m, w, l); } };
		LONG_PTR prev = SetWindowLongPtr(hWnd, GWL_WNDPROC, (LONG_PTR)&Hook::Proc);
		g_msgs.clear();
		ltmac_PostSyntheticKey(kQ, 1, "q", 0);
		ltmac_PostSyntheticKey(kQ, 0, "q", 0);
		Pump();
		SetWindowLongPtr(hWnd, GWL_WNDPROC, prev);
		Check("subclass", prev == (LONG_PTR)&TestWndProc && s_hooked == 1 && Find(WM_CHAR, PlainChar(kQ, 'q')),
			"SetWindowLongPtr(GWL_WNDPROC) hook saw WM_CHAR, chained with CallWindowProc");
	}

	// ---- close: Cmd+Q -> WM_SYSCOMMAND(SC_CLOSE) -> DefWindowProc -> WM_CLOSE ------------------------------
	g_msgs.clear();
	ltmac_PostSyntheticKey(kCmd, 1, NULL, NSMOD_CMD_);
	ltmac_PostSyntheticKey(kQ, 1, "q", NSMOD_CMD_);
	Pump();
	Check("close", Find(WM_SYSCOMMAND, 0xF060) && Find(WM_CLOSE), "Cmd+Q: WM_SYSCOMMAND(SC_CLOSE) and WM_CLOSE");

	g_pInput->Term(g_pInput);
	printf("ca_input_test: %s (%d failure%s)\n", g_nFailures ? "FAILED" : "all checks passed", g_nFailures,
		g_nFailures == 1 ? "" : "s");
	fflush(stdout);
	_exit(g_nFailures);
}
