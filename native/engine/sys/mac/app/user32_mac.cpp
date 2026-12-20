// sys/mac/app/user32_mac.cpp - the user32 backend of the native client (see user32_mac.h and
// compat/win32_backend.h) and the Cocoa event -> Win32 message / DirectInput translation.
#include "bdefs.h"
#include "user32_mac.h"
#include "macinput.h"
#include "window_mac.h"
#include "win32_backend.h"

#include <pthread.h>
#include <malloc/malloc.h>

#include <cmath>
#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <vector>

// Windows constants not (all) in the compat headers
#ifndef SW_HIDE
#define SW_HIDE 0
#endif
#define LTM_SW_SHOWMINIMIZED 2
#define LTM_SW_MINIMIZE      6
#define LTM_SW_SHOWMINNOACTIVE 7
#define LTM_SW_FORCEMINIMIZE 11
#define LTM_SW_RESTORE       9
#define LTM_SWP_NOSIZE       0x0001
#define LTM_SWP_NOMOVE       0x0002
#define LTM_GWL_WNDPROC      (-4)
#define LTM_GWL_HINSTANCE    (-6)
#define LTM_GWL_STYLE        (-16)
#define LTM_GWL_EXSTYLE      (-20)
#define LTM_GWL_USERDATA     (-21)
#define LTM_WM_DEADCHAR      0x0103
#define LTM_WM_XBUTTONDOWN   0x020B
#define LTM_WM_XBUTTONUP     0x020C
#define LTM_WM_MBUTTONDBLCLK 0x0209
#define LTM_WM_XBUTTONDBLCLK 0x020D
#define LTM_MK_LBUTTON  0x0001
#define LTM_MK_RBUTTON  0x0002
#define LTM_MK_SHIFT    0x0004
#define LTM_MK_CONTROL  0x0008
#define LTM_MK_MBUTTON  0x0010
#define LTM_MK_XBUTTON1 0x0020
#define LTM_MK_XBUTTON2 0x0040
#define LTM_SC_CLOSE    0xF060
#define LTM_SIZE_RESTORED  0
#define LTM_SIZE_MINIMIZED 1
#define LTM_WA_INACTIVE 0
#define LTM_WA_ACTIVE   1
#define LTM_WHEEL_DELTA 120
#define LTM_ERROR_INVALID_WINDOW_HANDLE 1400
#define LTM_ERROR_CLIPBOARD_NOT_OPEN    1418
#define LTM_ERROR_ACCESS_DENIED         5
#define LTM_ERROR_INVALID_PARAMETER     87

// NSEventModifierFlags
#define NSMOD_CAPSLOCK (1ul << 16)
#define NSMOD_SHIFT    (1ul << 17)
#define NSMOD_CONTROL  (1ul << 18)
#define NSMOD_OPTION   (1ul << 19)
#define NSMOD_COMMAND  (1ul << 20)
// device-dependent modifier bits (IOKit NX_DEVICE*KEYMASK) in the low word of the flags
#define NXDEV_LCTL   0x00000001ul
#define NXDEV_LSHIFT 0x00000002ul
#define NXDEV_RSHIFT 0x00000004ul
#define NXDEV_LCMD   0x00000008ul
#define NXDEV_RCMD   0x00000010ul
#define NXDEV_LALT   0x00000020ul
#define NXDEV_RALT   0x00000040ul
#define NXDEV_RCTL   0x00002000ul
// Carbon modifier state >> 8 (ltmac_KeyTranslate)
#define UCMOD_SHIFT  0x02
#define UCMOD_CAPS   0x04
#define UCMOD_OPTION 0x08

// ---- key table: mac virtual key code -> DIK scan code, Windows VK, extended-key flag -------------------
namespace {

struct KeyMap { unsigned char mac, dik, vk, ext; };
// kVK_* values from <Carbon/HIToolbox/Events.h>
const KeyMap kKeyMap[] = {
	{0x00, 0x1E, 'A', 0}, {0x01, 0x1F, 'S', 0}, {0x02, 0x20, 'D', 0}, {0x03, 0x21, 'F', 0},
	{0x04, 0x23, 'H', 0}, {0x05, 0x22, 'G', 0}, {0x06, 0x2C, 'Z', 0}, {0x07, 0x2D, 'X', 0},
	{0x08, 0x2E, 'C', 0}, {0x09, 0x2F, 'V', 0}, {0x0A, 0x56, 0xE2, 0},   // ISO section -> OEM_102
	{0x0B, 0x30, 'B', 0}, {0x0C, 0x10, 'Q', 0}, {0x0D, 0x11, 'W', 0}, {0x0E, 0x12, 'E', 0},
	{0x0F, 0x13, 'R', 0}, {0x10, 0x15, 'Y', 0}, {0x11, 0x14, 'T', 0}, {0x12, 0x02, '1', 0},
	{0x13, 0x03, '2', 0}, {0x14, 0x04, '3', 0}, {0x15, 0x05, '4', 0}, {0x16, 0x07, '6', 0},
	{0x17, 0x06, '5', 0}, {0x18, 0x0D, 0xBB, 0}, {0x19, 0x0A, '9', 0}, {0x1A, 0x08, '7', 0},
	{0x1B, 0x0C, 0xBD, 0}, {0x1C, 0x09, '8', 0}, {0x1D, 0x0B, '0', 0}, {0x1E, 0x1B, 0xDD, 0},
	{0x1F, 0x18, 'O', 0}, {0x20, 0x16, 'U', 0}, {0x21, 0x1A, 0xDB, 0}, {0x22, 0x17, 'I', 0},
	{0x23, 0x19, 'P', 0}, {0x24, 0x1C, 0x0D, 0}, {0x25, 0x26, 'L', 0}, {0x26, 0x24, 'J', 0},
	{0x27, 0x28, 0xDE, 0}, {0x28, 0x25, 'K', 0}, {0x29, 0x27, 0xBA, 0}, {0x2A, 0x2B, 0xDC, 0},
	{0x2B, 0x33, 0xBC, 0}, {0x2C, 0x35, 0xBF, 0}, {0x2D, 0x31, 'N', 0}, {0x2E, 0x32, 'M', 0},
	{0x2F, 0x34, 0xBE, 0}, {0x30, 0x0F, 0x09, 0}, {0x31, 0x39, 0x20, 0}, {0x32, 0x29, 0xC0, 0},
	{0x33, 0x0E, 0x08, 0}, {0x35, 0x01, 0x1B, 0},
	{0x36, 0xDC, 0x5C, 1},   // right command -> right Windows key
	{0x37, 0xDB, 0x5B, 1},   // command -> left Windows key
	{0x38, 0x2A, 0x10, 0},   // shift
	{0x39, 0x3A, 0x14, 0},   // caps lock
	{0x3A, 0x38, 0x12, 0},   // option -> left Alt
	{0x3B, 0x1D, 0x11, 0},   // control
	{0x3C, 0x36, 0x10, 0},   // right shift
	{0x3D, 0xB8, 0x12, 1},   // right option -> right Alt
	{0x3E, 0x9D, 0x11, 1},   // right control
	{0x40, 0x68, 0x80, 0},   // F17
	{0x41, 0x53, 0x6E, 0},   // keypad .
	{0x43, 0x37, 0x6A, 0},   // keypad *
	{0x45, 0x4E, 0x6B, 0},   // keypad +
	{0x47, 0x45, 0x90, 1},   // keypad clear -> Num Lock
	{0x4B, 0xB5, 0x6F, 1},   // keypad /
	{0x4C, 0x9C, 0x0D, 1},   // keypad enter
	{0x4E, 0x4A, 0x6D, 0},   // keypad -
	{0x4F, 0x69, 0x81, 0},   // F18
	{0x50, 0x6A, 0x82, 0},   // F19
	{0x51, 0x8D, 0x92, 0},   // keypad =
	{0x52, 0x52, 0x60, 0}, {0x53, 0x4F, 0x61, 0}, {0x54, 0x50, 0x62, 0}, {0x55, 0x51, 0x63, 0},
	{0x56, 0x4B, 0x64, 0}, {0x57, 0x4C, 0x65, 0}, {0x58, 0x4D, 0x66, 0}, {0x59, 0x47, 0x67, 0},
	{0x5A, 0x6B, 0x83, 0},   // F20
	{0x5B, 0x48, 0x68, 0}, {0x5C, 0x49, 0x69, 0},
	{0x5D, 0x7D, 0xDC, 0},   // JIS yen
	{0x5E, 0x73, 0xC1, 0},   // JIS underscore / ABNT2 "/?" key -> ABNT_C1 (DIK_ABNT_C1)
	{0x5F, 0xB3, 0xC2, 0},   // JIS keypad comma
	{0x60, 0x3F, 0x74, 0}, {0x61, 0x40, 0x75, 0}, {0x62, 0x41, 0x76, 0}, {0x63, 0x3D, 0x72, 0},   // F5 F6 F7 F3
	{0x64, 0x42, 0x77, 0}, {0x65, 0x43, 0x78, 0}, {0x67, 0x57, 0x7A, 0},                          // F8 F9 F11
	{0x66, 0x7B, 0x1D, 0},   // JIS eisu (left of space) -> NonConvert (DIK_NOCONVERT)
	{0x68, 0x70, 0x15, 0},   // JIS kana
	{0x69, 0xB7, 0x2C, 1},   // F13 -> Print Screen (Apple extended keyboards)
	{0x6A, 0x67, 0x7F, 0},   // F16
	{0x6B, 0x46, 0x91, 0},   // F14 -> Scroll Lock
	{0x6D, 0x44, 0x79, 0},   // F10
	{0x6F, 0x58, 0x7B, 0},   // F12
	{0x71, 0xC5, 0x13, 0},   // F15 -> Pause
	{0x72, 0xD2, 0x2D, 1},   // help -> Insert (PC keyboards)
	{0x73, 0xC7, 0x24, 1},   // home
	{0x74, 0xC9, 0x21, 1},   // page up
	{0x75, 0xD3, 0x2E, 1},   // forward delete
	{0x76, 0x3E, 0x73, 0},   // F4
	{0x77, 0xCF, 0x23, 1},   // end
	{0x78, 0x3C, 0x71, 0},   // F2
	{0x79, 0xD1, 0x22, 1},   // page down
	{0x7A, 0x3B, 0x70, 0},   // F1
	{0x7B, 0xCB, 0x25, 1},   // left
	{0x7C, 0xCD, 0x27, 1},   // right
	{0x7D, 0xD0, 0x28, 1},   // down
	{0x7E, 0xC8, 0x26, 1},   // up
	{0x6E, 0xDD, 0x5D, 1},   // context menu (PC keyboards) -> Apps
};

const KeyMap *FindKey(int mac)
{
	for (const KeyMap &k : kKeyMap)
		if (k.mac == mac)
			return &k;
	return NULL;
}

struct WinData
{
	WNDPROC proc;
	LONG_PTR style, exStyle, userData;
	pthread_t thread;   // creating thread (owns the window's timers)
};

struct Timer
{
	HWND hwnd;
	UINT_PTR id;
	UINT elapse;
	TIMERPROC proc;
	DWORD due;          // GetTickCount of the next expiry
	pthread_t thread;   // thread whose PeekMessage receives the WM_TIMER
};

std::recursive_mutex g_lock;
std::map<HWND, WinData> g_windows;
std::deque<MSG> g_queue;
std::vector<Timer> g_timers;
UINT_PTR g_nextThreadTimerId = 0x7FFF;   // ids of window-less timers (Windows generates them too)
HWND g_main = NULL;
HWND g_capture = NULL;
bool g_vkDown[256];
std::atomic<bool> g_vkPressed[256] = {};  // GetAsyncKeyState low bit: a press since the last read
bool g_vkToggled[256];                   // low bit of GetKeyState: flips on every press
bool g_active = true;
// relative mouse emulation
bool g_relative = false;
DWORD g_lastSetCursor = 0;
double g_virtX = 0, g_virtY = 0;      // virtual cursor (screen points) while relative
double g_fracX = 0, g_fracY = 0, g_wheelAccum = 0;
// NSEvent motion held back from DirectInput while a raw source (GCMouse) is present: dropped if the
// raw source reports motion, released after kRawGraceMs if it does not (another pointing device)
int g_pendX = 0, g_pendY = 0;
bool g_pend = false;
DWORD g_pendTick = 0;
const DWORD kRawGraceMs = 8;
// modifier keys currently held (mac key codes), to synthesize the right up events
unsigned long g_modsDown = 0;          // bit per modifier slot (see kModSlots)
// dead key state of ToUnicode and of the key-down translation (TranslateMessage); Windows keeps it
// in the keyboard layout state, shared by both. g_deadAccent: the pending dead key's spacing accent.
unsigned g_deadKeyState = 0;
unsigned short g_deadAccent = 0;
// clipboard
bool g_clipOpen = false;
pthread_t g_clipOwner;
unsigned short *g_clipUnicode = NULL;  // last GetClipboardData(CF_UNICODETEXT)
char *g_clipText = NULL;               // last GetClipboardData(CF_TEXT)

bool IsMainThread() { return pthread_main_np() != 0; }

// B10: may run on any thread (network threads post to the main window): no AppKit here, the
// cursor position comes from the cache the main thread keeps (window_mac.h).
void Post(HWND wnd, UINT msg, WPARAM w, LPARAM l)
{
	MSG m;
	memset(&m, 0, sizeof(m));
	m.hwnd = wnd;
	m.message = msg;
	m.wParam = w;
	m.lParam = l;
	m.time = GetTickCount();
	double x = 0, y = 0;
	ltmac_GetCachedMouseScreenPos(&x, &y);
	m.pt.x = (LONG)floor(x);
	m.pt.y = (LONG)floor(y);
	std::lock_guard<std::recursive_mutex> g(g_lock);
	g_queue.push_back(m);
}

WNDPROC ProcOf(HWND wnd)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	std::map<HWND, WinData>::iterator it = g_windows.find(wnd);
	return it == g_windows.end() ? NULL : it->second.proc;
}

LPARAM MakeLParam(int lo, int hi) { return (LPARAM)(DWORD)((WORD)(SHORT)lo | ((DWORD)(WORD)(SHORT)hi << 16)); }

// content points -> Win32 client coordinates (back buffer pixels)
void ContentToClient(HWND wnd, double x, double y, int *cx, int *cy)
{
	double ox, oy, w, h;
	ltmac_GetContentRect(wnd, &ox, &oy, &w, &h);
	int lw = 0, lh = 0;
	ltmac_GetWindowLogicalSize(wnd, &lw, &lh);
	*cx = (int)floor(w > 0 ? x * lw / w : x);
	*cy = (int)floor(h > 0 ? y * lh / h : y);
}

WPARAM MouseKeyFlags(unsigned long mods)
{
	WPARAM f = 0;
	if (g_vkDown[0x01]) f |= LTM_MK_LBUTTON;
	if (g_vkDown[0x02]) f |= LTM_MK_RBUTTON;
	if (g_vkDown[0x04]) f |= LTM_MK_MBUTTON;
	if (g_vkDown[0x05]) f |= LTM_MK_XBUTTON1;
	if (g_vkDown[0x06]) f |= LTM_MK_XBUTTON2;
	if (mods & NSMOD_SHIFT) f |= LTM_MK_SHIFT;
	if (mods & NSMOD_CONTROL) f |= LTM_MK_CONTROL;
	return f;
}

void SetVK(int vk, bool down)
{
	if (vk > 0 && vk < 256)
	{
		if (down && !g_vkDown[vk]) {
			g_vkToggled[vk] = !g_vkToggled[vk];
			g_vkPressed[vk].store(true, std::memory_order_relaxed);
		}
		g_vkDown[vk] = down;
	}
}

void UpdateGenericModifiers()
{
	static const int kGeneric[3][3] = { { 0x10, 0xA0, 0xA1 }, { 0x11, 0xA2, 0xA3 }, { 0x12, 0xA4, 0xA5 } };
	for (const int *g : kGeneric)   // VK_SHIFT = L|R, VK_CONTROL, VK_MENU
		SetVK(g[0], g_vkDown[g[1]] || g_vkDown[g[2]]);
}

// left/right VK of a modifier (VK_LSHIFT..VK_RMENU), 0 otherwise
int SidedVK(const KeyMap *k)
{
	switch (k->mac)
	{
	case 0x38: return 0xA0; case 0x3C: return 0xA1;   // shift
	case 0x3B: return 0xA2; case 0x3E: return 0xA3;   // control
	case 0x3A: return 0xA4; case 0x3D: return 0xA5;   // option
	default: return 0;
	}
}

void LeaveRelative(bool warpBack)
{
	if (!g_relative)
		return;
	g_relative = false;
	ltmac_SetMouseLocked(0);
	if (warpBack)
		ltmac_WarpMouse(g_virtX, g_virtY);
}

// SetCursorPos stops being called (menu, console, focus): give the cursor back after a while
void CheckRelativeTimeout()
{
	if (g_relative && GetTickCount() - g_lastSetCursor > 250)
		LeaveRelative(true);
}

// lParam of a key message (and of the characters it produces)
LPARAM KeyLParam(const KeyMap *k, bool down, bool wasDown, bool sysKey)
{
	LPARAM l = 1 | ((LPARAM)(k->dik & 0x7F) << 16);
	if (k->ext || (k->dik & 0x80))
		l |= (LPARAM)1 << 24;
	if (sysKey)
		l |= (LPARAM)1 << 29;
	if (down && wasDown)
		l |= (LPARAM)1 << 30;
	if (!down)
		l |= ((LPARAM)1 << 30) | ((LPARAM)1 << 31);
	return l;
}

// One key event (down/up) of the mac key `mac` as Win32 messages + DirectInput data. vkOverride:
// the VK reported in the message (VK_PROCESSKEY while the text input system composes), 0 = the key's.
LPARAM KeyMessage(HWND wnd, const KeyMap *k, bool down, bool repeat, bool sysKey, int vkOverride = 0)
{
	int sided = SidedVK(k);
	bool wasDown = sided ? g_vkDown[sided] : g_vkDown[k->vk];
	if (!repeat)
		ltmac_input::PushKey(k->dik, down);
	if (sided)
		SetVK(sided, down);
	SetVK(k->vk, down);
	UpdateGenericModifiers();

	LPARAM l = KeyLParam(k, down, repeat || wasDown, sysKey);
	UINT msg = down ? (sysKey ? WM_SYSKEYDOWN : WM_KEYDOWN) : (sysKey ? WM_SYSKEYUP : WM_KEYUP);
	Post(wnd, msg, (WPARAM)(vkOverride ? vkOverride : k->vk), l);
	return l;
}

const struct ModSlot { int mac; unsigned long devMask; unsigned long genericMask; } kModSlots[] = {
	{0x38, NXDEV_LSHIFT, NSMOD_SHIFT}, {0x3C, NXDEV_RSHIFT, NSMOD_SHIFT},
	{0x3B, NXDEV_LCTL, NSMOD_CONTROL}, {0x3E, NXDEV_RCTL, NSMOD_CONTROL},
	{0x3A, NXDEV_LALT, NSMOD_OPTION},  {0x3D, NXDEV_RALT, NSMOD_OPTION},
	{0x37, NXDEV_LCMD, NSMOD_COMMAND}, {0x36, NXDEV_RCMD, NSMOD_COMMAND},
};

// Base (unmodified) character of a mac key in the current layout, 0 if none.
unsigned short BaseChar(int mac)
{
	unsigned dead = 0;
	unsigned short c[4];
	int n = ltmac_KeyTranslate(mac, 0, &dead, 1, c, 4);
	return n == 1 ? c[0] : 0;
}

// The characters TranslateMessage would produce for a key down, besides the text the text input
// system committed (TranslateMessage-compatible: Windows kbd tables, kbdus.c):
//   Ctrl+A..Z -> 1..26, Ctrl+[ ] \ -> 0x1B 0x1D 0x1C, Ctrl+Shift+2/6/- -> 0x00 0x1E 0x1F,
//   Return / keypad Enter -> 0x0D (Ctrl: 0x0A), Backspace (mac Delete) -> 0x08 (Ctrl: 0x7F),
//   Tab -> 0x09, Esc -> 0x1B, Ctrl+Space -> 0x20.
// Documented deviation: Cmd+C/V/X/A give the Ctrl+C/V/X/A characters 3/22/24/1 (the game's edit
// controls copy/paste/cut/select-all on those characters; the mac shortcuts then work too).
int ControlChars(const KeyMap *k, int mac, unsigned long mods, unsigned short *out)
{
	const bool ctrl = (mods & NSMOD_CONTROL) != 0, shift = (mods & NSMOD_SHIFT) != 0;
	const bool opt = (mods & NSMOD_OPTION) != 0, cmd = (mods & NSMOD_COMMAND) != 0;
	if (cmd)
	{
		if (ctrl || opt)
			return 0;
		switch (BaseChar(mac))
		{
		case 'c': out[0] = 3; return 1;
		case 'v': out[0] = 22; return 1;
		case 'x': out[0] = 24; return 1;
		case 'a': out[0] = 1; return 1;
		default: return 0;
		}
	}
	if (!k)
		return 0;
	if (ctrl && !opt)
	{
		const int vk = k->vk;
		if (vk >= 'A' && vk <= 'Z') { out[0] = (unsigned short)(vk - 'A' + 1); return 1; }
		switch (vk)
		{
		case 0xDB: out[0] = 0x1B; return 1;            // VK_OEM_4 [
		case 0xDD: out[0] = 0x1D; return 1;            // VK_OEM_6 ]
		case 0xDC: case 0xE2: out[0] = 0x1C; return 1; // VK_OEM_5 \, VK_OEM_102
		case 0x0D: out[0] = 0x0A; return 1;            // Ctrl+Return
		case 0x08: out[0] = 0x7F; return 1;            // Ctrl+Backspace
		case 0x1B: out[0] = 0x1B; return 1;
		case 0x20: out[0] = 0x20; return 1;
		case '2': if (shift) { out[0] = 0x00; return 1; } return 0;
		case '6': if (shift) { out[0] = 0x1E; return 1; } return 0;
		case 0xBD: if (shift) { out[0] = 0x1F; return 1; } return 0;   // VK_OEM_MINUS
		default: return 0;
		}
	}
	switch (mac)
	{
	case 0x24: case 0x4C: out[0] = 0x0D; return 1;   // Return, keypad Enter (only these two)
	case 0x33: out[0] = 0x08; return 1;              // Delete (backspace)
	case 0x30: out[0] = 0x09; return 1;              // Tab (also with Shift)
	case 0x35: out[0] = 0x1B; return 1;              // Esc
	default: return 0;
	}
}

// characters that are text (not the layout's control / function-key private-use characters,
// which Windows does not post as WM_CHAR)
bool IsTextChar(unsigned short c) { return c >= 0x20 && c != 0x7F && !(c >= 0xF700 && c <= 0xF8FF); }

int TextChars(const unsigned short *in, int n, unsigned short *out, int max)
{
	int k = 0;
	for (int i = 0; i < n && k < max; ++i)
		if (IsTextChar(in[i]))
			out[k++] = in[i];
	return k;
}

void ClearDeadKey()
{
	g_deadKeyState = 0;
	g_deadAccent = 0;
}

// TranslateMessage for a key down with a keyboard layout: the characters of the key in the current
// layout (UCKeyTranslate), with the dead key state shared with ToUnicode. Like Windows:
//  - a dead key -> its spacing accent, *dead = true (WM_DEADCHAR); the next key composes with it;
//  - a key that does not combine -> the accent, then the key's characters (also Return, Esc, Tab,
//    Backspace and Ctrl+key: accent + 0x0D / 0x1B / 0x09 / 0x08 / 1..26);
//  - a key without characters (arrows, function keys, ...) -> nothing, the dead key stays pending;
//  - Ctrl+key -> ControlChars, Ctrl+Option = AltGr -> the Option level of the layout;
//  - Cmd+key -> ControlChars only (mac shortcuts; the dead key state is not touched).
// evChars: the event's characters, used only if there is no layout data.
int LayoutChars(const KeyMap *k, int mac, unsigned long mods, const unsigned short *evChars, int nEv,
	unsigned short *out, int max, bool *dead)
{
	*dead = false;
	unsigned short cc[4];
	const int nc = ControlChars(k, mac, mods, cc);
	const bool ctrl = (mods & NSMOD_CONTROL) != 0, opt = (mods & NSMOD_OPTION) != 0;
	if (mods & NSMOD_COMMAND)
	{
		for (int i = 0; i < nc && i < max; ++i)
			out[i] = cc[i];
		return nc < max ? nc : max;
	}
	std::lock_guard<std::recursive_mutex> g(g_lock);
	int n = 0;
	if (nc)
	{
		// command characters: the pending dead key does not combine with them
		if (g_deadKeyState && g_deadAccent && n < max)
			out[n++] = g_deadAccent;
		ClearDeadKey();
		for (int i = 0; i < nc && n < max; ++i)
			out[n++] = cc[i];
		return n;
	}
	if (ctrl && !opt)
		return 0;   // other Ctrl combinations type nothing
	const unsigned ucmods = ((mods & NSMOD_SHIFT) ? UCMOD_SHIFT : 0) | ((mods & NSMOD_CAPSLOCK) ? UCMOD_CAPS : 0) |
		(opt ? UCMOD_OPTION : 0);
	// the key's own characters (no dead keys): none -> not a character key
	unsigned zero = 0;
	unsigned short base[16], plain[16];
	int nBase = ltmac_KeyTranslate(mac, ucmods, &zero, 1, base, 16);
	if (nBase < 0)
		return TextChars(evChars, nEv, out, max);   // no keyboard layout data
	const int nPlain = TextChars(base, nBase, plain, 16);
	if (!nPlain)
		return 0;
	unsigned state = g_deadKeyState;
	unsigned short buf[16];
	int len = ltmac_KeyTranslate(mac, ucmods, &state, 0, buf, 16);
	if (len == 0 && state)
	{
		// a dead key
		g_deadKeyState = state;
		g_deadAccent = plain[0];
		out[0] = plain[0];
		*dead = true;
		return 1;
	}
	ClearDeadKey();
	return TextChars(buf, len > 0 ? len : 0, out, max);
}

void ResetKeys(HWND wnd)
{
	// release everything that is held (Windows would not send these, but nothing reaches a
	// background window either; this keeps the UI from seeing stuck keys)
	for (size_t i = 0; i < sizeof(kKeyMap) / sizeof(kKeyMap[0]); ++i)
	{
		const KeyMap &k = kKeyMap[i];
		int sided = SidedVK(&k);
		if (sided ? g_vkDown[sided] : g_vkDown[k.vk])
			KeyMessage(wnd, &k, false, true, false);
	}
	memset(g_vkDown, 0, sizeof(g_vkDown));
	for (auto &pressed : g_vkPressed) pressed.store(false, std::memory_order_relaxed);
	g_modsDown = 0;
}

} // namespace

// ================================================================================================
// public helpers
// ================================================================================================
int ltmac_MacKeyToDIK(int mac) { const KeyMap *k = FindKey(mac); return k ? k->dik : 0; }
int ltmac_MacKeyToVK(int mac) { const KeyMap *k = FindKey(mac); return k ? k->vk : 0; }
bool ltmac_IsMouseRelative() { return g_relative; }

HWND ltmac_CreateClientWindowEx(const char *title, int width, int height, int mode, WNDPROC proc, DWORD style,
	DWORD exStyle)
{
	HWND wnd = (HWND)ltmac_CreateMainWindow(title, width, height, mode);
	if (!wnd)
		return NULL;
	{
		std::lock_guard<std::recursive_mutex> g(g_lock);
		WinData d = { proc, (LONG_PTR)style, (LONG_PTR)exStyle, 0, pthread_self() };
		g_windows[wnd] = d;
		if (!g_main)
			g_main = wnd;
	}
	if (proc)
		proc(wnd, WM_CREATE, 0, 0);
	return wnd;
}

HWND ltmac_CreateClientWindow(const char *title, int width, int height, bool visible, WNDPROC proc, DWORD style,
	DWORD exStyle)
{
	return ltmac_CreateClientWindowEx(title, width, height, visible ? 1 : 0, proc, style, exStyle);
}

// ================================================================================================
// Cocoa event callbacks (window_mac.h)
// ================================================================================================
extern "C" void ltmac_ev_Key(void *hwnd, int keyCode, int kind, int isRepeat, unsigned long mods,
	const unsigned short *chars, int nChars, int textFlags)
{
	HWND wnd = (HWND)hwnd;
	const KeyMap *k = keyCode >= 0 ? FindKey(keyCode) : NULL;
	const bool optionHeld = (mods & NSMOD_OPTION) != 0;

	if (kind == 2)
	{
		// modifier change: find out which modifier went down or up
		if (keyCode == 0x39)   // caps lock: one event per toggle -> down + up
		{
			if (k)
			{
				KeyMessage(wnd, k, true, false, false);
				KeyMessage(wnd, k, false, false, false);
			}
			return;
		}
		for (size_t i = 0; i < sizeof(kModSlots) / sizeof(kModSlots[0]); ++i)
		{
			const ModSlot &s = kModSlots[i];
			if (s.mac != keyCode)
				continue;
			// device-dependent bits tell left from right; synthetic events may only carry the
			// generic bit
			bool anyDevBit = (mods & (NXDEV_LSHIFT | NXDEV_RSHIFT | NXDEV_LCTL | NXDEV_RCTL | NXDEV_LALT | NXDEV_RALT |
				NXDEV_LCMD | NXDEV_RCMD)) != 0;
			bool down = anyDevBit ? (mods & s.devMask) != 0 : (mods & s.genericMask) != 0;
			bool was = (g_modsDown & (1ul << i)) != 0;
			if (down == was)
				return;
			if (down) g_modsDown |= 1ul << i; else g_modsDown &= ~(1ul << i);
			if (k)
				KeyMessage(wnd, k, down, false, keyCode == 0x3A || keyCode == 0x3D);
			return;
		}
		return;
	}

	const bool down = kind == 0;
	if (!down)
	{
		if (k)
			KeyMessage(wnd, k, false, false, optionHeld);   // (Alt held: WM_SYSKEYUP, like Windows)
		return;
	}

	// ---- key down: the characters (TranslateMessage) ----
	unsigned short text[64];
	int nText = 0;
	bool deadChar = false;   // text[0] is a dead key's accent: WM_DEADCHAR
	// an input method composes (marked text before or after the key): VK_PROCESSKEY, like a key an
	// IME processes on Windows (a keyboard layout's dead keys keep the real VK: LAYOUT path)
	const bool composing = (textFlags & LTMAC_KEYTEXT_INPUT) && (textFlags & LTMAC_KEYTEXT_COMPOSING);
	if (textFlags & LTMAC_KEYTEXT_LAYOUT)
		nText = LayoutChars(k, keyCode, mods, chars, nChars, text, 64, &deadChar);
	else if (textFlags & LTMAC_KEYTEXT_INPUT)
	{
		// the input method's committed text (filtered like a layout's: no control / private-use
		// characters); keys it maps to commands (Return, Backspace, Tab, Esc, ...) get
		// TranslateMessage's characters unless they were part of the composition
		const bool ctrlOnly = (mods & NSMOD_CONTROL) && !(mods & (NSMOD_OPTION | NSMOD_COMMAND));
		if (!ctrlOnly)
			nText = TextChars(chars, nChars, text, 64);
		if (!nText && !composing)
			nText = ControlChars(k, keyCode, mods, text);
	}
	else
	{
		// no text input system: the event's characters, filtered
		nText = ControlChars(k, keyCode, mods, text);
		if (!nText && !(mods & (NSMOD_COMMAND | NSMOD_CONTROL)))
			nText = TextChars(chars, nChars, text, 64);
	}

	// Option+key that produces a character (or a dead key) is text (e.g. '@' on many European
	// layouts), Option+key without text is an Alt shortcut (WM_SYSKEYDOWN)
	const bool sysKey = optionHeld && nText == 0 && !composing && !(mods & NSMOD_COMMAND);
	LPARAM l = 1;
	if (k)
		l = KeyMessage(wnd, k, true, isRepeat != 0, sysKey, composing ? VK_PROCESSKEY : 0);
	// (an unknown key - no VK, no scan code - still delivers its text)
	const LPARAM cl = l & ~((LPARAM)1 << 31);
	if (deadChar)
		Post(wnd, LTM_WM_DEADCHAR, (WPARAM)text[0], cl);
	else
		for (int i = 0; i < nText; ++i)
			Post(wnd, WM_CHAR, (WPARAM)text[i], cl);
}

extern "C" void ltmac_ev_Mouse(void *hwnd, int kind, int button, double x, double y, double dx, double dy,
	double wheel, int clickCount, unsigned long mods)
{
	HWND wnd = (HWND)hwnd;
	int cx, cy;
	if (g_relative)
	{
		g_virtX += dx;
		g_virtY += dy;
		ltmac_SetCachedMouseScreenPos(g_virtX, g_virtY);
		POINT p = { (LONG)g_virtX, (LONG)g_virtY };
		ScreenToClient(wnd, &p);
		cx = p.x;
		cy = p.y;
	}
	else
		ContentToClient(wnd, x, y, &cx, &cy);

	switch (kind)
	{
	case 0:
	{
		// DirectInput: these (accelerated) deltas, fractions carried over - unless a raw source is
		// present: then they are held back until the end of the pump (ltmac_ev_RawMouse), which
		// drops them if the raw source moved (its device counts are the motion) and releases them
		// otherwise (another pointing device, e.g. the trackpad next to an external mouse)
		g_fracX += dx;
		g_fracY += dy;
		int ix = (int)g_fracX, iy = (int)g_fracY;
		g_fracX -= ix;
		g_fracY -= iy;
		if (!ltmac_RawMouseAvailable())
			ltmac_input::PushMouseMotion(ix, iy);
		else if (ix || iy)
		{
			if (!g_pend)
			{
				g_pend = true;
				g_pendTick = GetTickCount();
			}
			g_pendX += ix;
			g_pendY += iy;
		}
		Post(wnd, WM_MOUSEMOVE, MouseKeyFlags(mods), MakeLParam(cx, cy));
		break;
	}
	case 1:
	case 2:
	{
		const bool down = kind == 1;
		ltmac_input::PushMouseButton(button, down);
		static const int vks[5] = { 0x01, 0x02, 0x04, 0x05, 0x06 };
		if (button < 5)
			SetVK(vks[button], down);
		UINT msg;
		WPARAM w = MouseKeyFlags(mods);
		const bool dbl = down && clickCount == 2;
		switch (button)
		{
		case 0: msg = down ? (dbl ? WM_LBUTTONDBLCLK : WM_LBUTTONDOWN) : WM_LBUTTONUP; break;
		case 1: msg = down ? (dbl ? WM_RBUTTONDBLCLK : WM_RBUTTONDOWN) : WM_RBUTTONUP; break;
		case 2: msg = down ? (dbl ? LTM_WM_MBUTTONDBLCLK : WM_MBUTTONDOWN) : WM_MBUTTONUP; break;
		case 3: case 4:
			msg = down ? (dbl ? LTM_WM_XBUTTONDBLCLK : LTM_WM_XBUTTONDOWN) : LTM_WM_XBUTTONUP;
			w |= (WPARAM)(button == 3 ? 1 : 2) << 16;
			break;
		default: return;
		}
		Post(wnd, msg, w, MakeLParam(cx, cy));
		break;
	}
	case 3:
	{
		// whole notches only (WHEEL_DELTA multiples), like a wheel mouse on Windows: trackpad
		// points accumulate; a change of direction drops the partial notch
		if ((wheel > 0 && g_wheelAccum < 0) || (wheel < 0 && g_wheelAccum > 0))
			g_wheelAccum = 0;
		g_wheelAccum += wheel;
		int notches = (int)(g_wheelAccum / LTM_WHEEL_DELTA);
		if (!notches)
			break;
		int delta = notches * LTM_WHEEL_DELTA;
		g_wheelAccum -= delta;
		ltmac_input::PushMouseWheel(delta);
		POINT p = { cx, cy };
		ClientToScreen(wnd, &p);
		Post(wnd, WM_MOUSEWHEEL, MouseKeyFlags(mods) | ((WPARAM)(WORD)(SHORT)delta << 16), MakeLParam(p.x, p.y));
		break;
	}
	}
}

extern "C" void ltmac_ev_RawMouse(void *, int dx, int dy, int rawRecent)
{
	if (!g_active)
	{
		g_pend = false;
		g_pendX = g_pendY = 0;
		return;
	}
	if (dx || dy)
		ltmac_input::PushMouseMotion(dx, dy);
	if (!g_pend)
		return;
	if (rawRecent)
	{
		// the raw source is moving: the held-back NSEvent motion is (mostly) the same motion
		g_pend = false;
		g_pendX = g_pendY = 0;
	}
	else if (!ltmac_RawMouseAvailable() || GetTickCount() - g_pendTick >= kRawGraceMs)
	{
		// no raw report came with it: motion of a device without raw input
		ltmac_input::PushMouseMotion(g_pendX, g_pendY);
		g_pend = false;
		g_pendX = g_pendY = 0;
	}
}

extern "C" void ltmac_ev_Activate(void *hwnd, int active)
{
	HWND wnd = (HWND)hwnd;
	g_active = active != 0;
	ltmac_input::SetActive(g_active);
	if (!g_active)
	{
		ResetKeys(wnd);
		g_capture = NULL;
		g_wheelAccum = 0;
		g_pend = false;
		g_pendX = g_pendY = 0;
		LeaveRelative(false);
	}
	Post(wnd, WM_ACTIVATEAPP, (WPARAM)(g_active ? 1 : 0), 0);
	Post(wnd, WM_ACTIVATE, (WPARAM)(g_active ? LTM_WA_ACTIVE : LTM_WA_INACTIVE), 0);
	Post(wnd, g_active ? WM_SETFOCUS : WM_KILLFOCUS, 0, 0);
}

extern "C" void ltmac_ev_Size(void *hwnd, int minimized)
{
	HWND wnd = (HWND)hwnd;
	int w = 0, h = 0;
	ltmac_GetWindowLogicalSize(wnd, &w, &h);
	Post(wnd, WM_SIZE, (WPARAM)(minimized ? LTM_SIZE_MINIMIZED : LTM_SIZE_RESTORED), MakeLParam(w, h));
}

extern "C" void ltmac_ev_Close(void *hwnd)
{
	Post((HWND)hwnd, WM_SYSCOMMAND, (WPARAM)LTM_SC_CLOSE, 0);
}

// ================================================================================================
// user32 backend
// ================================================================================================
namespace {

bool HwndFilter(HWND filter, HWND msgWnd)
{
	if (!filter)
		return true;                     // all messages of the thread
	if (filter == (HWND)(intptr_t)-1)
		return msgWnd == NULL;           // only thread messages (PostThreadMessage / hwnd NULL)
	return msgWnd == filter;
}

// The due timer for PeekMessage (Windows: WM_TIMER is synthesized when nothing else is queued;
// multiple expiries coalesce into one message). Called with g_lock held.
bool NextTimerMessage(MSG *out, HWND wnd, UINT min, UINT max, bool remove)
{
	if ((min || max) && (WM_TIMER < min || WM_TIMER > max))
		return false;
	const DWORD now = GetTickCount();
	const pthread_t self = pthread_self();
	Timer *best = NULL;
	for (Timer &t : g_timers)
	{
		if (!pthread_equal(t.thread, self) || !HwndFilter(wnd, t.hwnd) || (int32_t)(now - t.due) < 0)
			continue;
		if (!best || (int32_t)(t.due - best->due) < 0)
			best = &t;
	}
	if (!best)
		return false;
	if (out)
	{
		memset(out, 0, sizeof(*out));
		out->hwnd = best->hwnd;
		out->message = WM_TIMER;
		out->wParam = best->id;
		out->lParam = (LPARAM)best->proc;
		out->time = now;
		double x = 0, y = 0;
		ltmac_GetCachedMouseScreenPos(&x, &y);
		out->pt.x = (LONG)floor(x);
		out->pt.y = (LONG)floor(y);
	}
	if (remove)
	{
		// next expiry: the first period boundary after now (missed periods coalesce)
		const DWORD late = now - best->due;
		best->due += best->elapse * (late / best->elapse + 1);
	}
	return true;
}

BOOL b_PeekMessageA(MSG *msg, HWND wnd, UINT min, UINT max, UINT remove)
{
	// Like Windows, looking for messages processes the window system's input.
	if (IsMainThread())
	{
		bool empty;
		{
			std::lock_guard<std::recursive_mutex> g(g_lock);
			empty = g_queue.empty();
		}
		if (empty)
			ltmac_PumpEvents();
		CheckRelativeTimeout();
	}
	std::lock_guard<std::recursive_mutex> g(g_lock);
	for (size_t i = 0; i < g_queue.size(); ++i)
	{
		const MSG &m = g_queue[i];
		if (!HwndFilter(wnd, m.hwnd))
			continue;
		if ((min || max) && (m.message < min || m.message > max))
			continue;
		if (msg)
			*msg = m;
		if (remove & PM_REMOVE)
			g_queue.erase(g_queue.begin() + (long)i);
		return TRUE;
	}
	return NextTimerMessage(msg, wnd, min, max, (remove & PM_REMOVE) != 0) ? TRUE : FALSE;
}

BOOL b_PostMessageA(HWND wnd, UINT msg, WPARAM w, LPARAM l)
{
	Post(wnd, msg, w, l);
	return TRUE;
}

LRESULT b_SendMessageA(HWND wnd, UINT msg, WPARAM w, LPARAM l)
{
	WNDPROC p = ProcOf(wnd);
	return p ? p(wnd, msg, w, l) : 0;
}

LRESULT b_DispatchMessageA(const MSG *m)
{
	if (!m)
		return 0;
	if (m->message == WM_TIMER && m->lParam)
	{
		// a timer with a TIMERPROC: DispatchMessage calls it (only for a registered timer)
		TIMERPROC proc = NULL;
		{
			std::lock_guard<std::recursive_mutex> g(g_lock);
			for (const Timer &t : g_timers)
				if (t.hwnd == m->hwnd && t.id == m->wParam && (LPARAM)t.proc == m->lParam)
					proc = t.proc;
		}
		if (proc)
			proc(m->hwnd, WM_TIMER, m->wParam, GetTickCount());
		return 0;
	}
	if (!m->hwnd)
		return 0;
	WNDPROC p = ProcOf(m->hwnd);
	return p ? p(m->hwnd, m->message, m->wParam, m->lParam) : 0;
}

// WM_CHAR is posted with the key event itself (the text input system's text and
// TranslateMessage's control characters, see ltmac_ev_Key): nothing left to translate.
BOOL b_TranslateMessage(const MSG *) { return FALSE; }

BOOL b_DestroyWindow(HWND wnd);

LRESULT b_DefWindowProcA(HWND wnd, UINT msg, WPARAM w, LPARAM l)
{
	switch (msg)
	{
	case WM_SYSCOMMAND:
		if ((w & 0xFFF0) == LTM_SC_CLOSE)
			return b_SendMessageA(wnd, WM_CLOSE, 0, 0);
		return 0;
	case WM_CLOSE:
		b_DestroyWindow(wnd);
		return 0;
	case WM_SYSKEYDOWN:
		if (w == 0x73 /* VK_F4 */ && (l & ((LPARAM)1 << 29)))
			Post(wnd, WM_SYSCOMMAND, LTM_SC_CLOSE, 0);
		return 0;
	default:
		return 0;
	}
}

LONG_PTR b_GetWindowLongPtrA(HWND wnd, int index)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	std::map<HWND, WinData>::iterator it = g_windows.find(wnd);
	if (it == g_windows.end())
		return 0;
	switch (index)
	{
	case LTM_GWL_WNDPROC: return (LONG_PTR)it->second.proc;
	case LTM_GWL_STYLE: return it->second.style;
	case LTM_GWL_EXSTYLE: return it->second.exStyle;
	case LTM_GWL_USERDATA: return it->second.userData;
	case LTM_GWL_HINSTANCE: return (LONG_PTR)g_ClientGlob.m_hInstance;
	default: return 0;
	}
}

LONG_PTR b_SetWindowLongPtrA(HWND wnd, int index, LONG_PTR value)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	std::map<HWND, WinData>::iterator it = g_windows.find(wnd);
	if (it == g_windows.end())
		return 0;
	LONG_PTR prev = 0;
	switch (index)
	{
	case LTM_GWL_WNDPROC:
		prev = (LONG_PTR)it->second.proc;
		it->second.proc = (WNDPROC)value;
		break;
	case LTM_GWL_STYLE: prev = it->second.style; it->second.style = value; break;
	case LTM_GWL_EXSTYLE: prev = it->second.exStyle; it->second.exStyle = value; break;
	case LTM_GWL_USERDATA: prev = it->second.userData; it->second.userData = value; break;
	default: break;
	}
	return prev;
}

BOOL b_ShowWindow(HWND wnd, int cmd)
{
	BOOL wasVisible = ltmac_IsWindowVisible(wnd) ? TRUE : FALSE;
	switch (cmd)
	{
	case SW_HIDE: ltmac_ShowWindowMode(wnd, 0); break;
	case LTM_SW_SHOWMINIMIZED: case LTM_SW_MINIMIZE: case LTM_SW_SHOWMINNOACTIVE: case LTM_SW_FORCEMINIMIZE:
		ltmac_ShowWindowMode(wnd, 2); break;
	case LTM_SW_RESTORE: ltmac_ShowWindowMode(wnd, 3); break;
	default: ltmac_ShowWindowMode(wnd, 1); break;
	}
	return wasVisible;
}

BOOL b_IsIconic(HWND wnd) { return ltmac_IsWindowMinimized(wnd) ? TRUE : FALSE; }
BOOL b_IsWindowVisible(HWND wnd) { return ltmac_IsWindowVisible(wnd) ? TRUE : FALSE; }

BOOL b_SetWindowPos(HWND wnd, HWND, int x, int y, int, int, UINT flags)
{
	// The window size follows the render mode (ltmac_PrepareRenderWindow); only moves are applied.
	if (!(flags & LTM_SWP_NOMOVE) && !ltmac_IsFullscreen(wnd))
		ltmac_SetWindowFramePos(wnd, x, y);
	return TRUE;
}

BOOL b_GetClientRect(HWND wnd, RECT *r)
{
	if (!r)
		return FALSE;
	int w = 0, h = 0;
	ltmac_GetWindowLogicalSize(wnd, &w, &h);
	r->left = r->top = 0;
	r->right = w;
	r->bottom = h;
	return TRUE;
}

BOOL b_GetWindowRect(HWND wnd, RECT *r)
{
	if (!r)
		return FALSE;
	double x, y, w, h;
	ltmac_GetWindowFrame(wnd, &x, &y, &w, &h);
	r->left = (LONG)x;
	r->top = (LONG)y;
	r->right = (LONG)(x + w);
	r->bottom = (LONG)(y + h);
	return TRUE;
}

BOOL b_ClientToScreen(HWND wnd, POINT *p)
{
	if (!p)
		return FALSE;
	double ox, oy, w, h;
	ltmac_GetContentRect(wnd, &ox, &oy, &w, &h);
	int lw = 0, lh = 0;
	ltmac_GetWindowLogicalSize(wnd, &lw, &lh);
	p->x = (LONG)floor(ox + (lw ? p->x * w / lw : p->x));
	p->y = (LONG)floor(oy + (lh ? p->y * h / lh : p->y));
	return TRUE;
}

BOOL b_ScreenToClient(HWND wnd, POINT *p)
{
	if (!p)
		return FALSE;
	double ox, oy, w, h;
	ltmac_GetContentRect(wnd, &ox, &oy, &w, &h);
	int lw = 0, lh = 0;
	ltmac_GetWindowLogicalSize(wnd, &lw, &lh);
	p->x = (LONG)floor(w > 0 ? (p->x - ox) * lw / w : p->x - ox);
	p->y = (LONG)floor(h > 0 ? (p->y - oy) * lh / h : p->y - oy);
	return TRUE;
}

HWND b_GetForegroundWindow() { return g_active ? g_main : NULL; }

HWND b_SetFocus(HWND wnd)
{
	HWND prev = g_active ? g_main : NULL;
	if (wnd && ltmac_IsWindowVisible(wnd) && !ltmac_IsWindowMinimized(wnd))
		ltmac_ShowWindowMode(wnd, 1);
	return prev;
}

BOOL b_SetWindowTextA(HWND wnd, const char *text)
{
	ltmac_SetWindowTitle(wnd, text);
	return TRUE;
}

BOOL b_DestroyWindow(HWND wnd)
{
	WNDPROC p = ProcOf(wnd);
	if (!p)
		return FALSE;
	p(wnd, WM_DESTROY, 0, 0);
	p(wnd, WM_NCDESTROY, 0, 0);
	{
		std::lock_guard<std::recursive_mutex> g(g_lock);
		g_windows.erase(wnd);
		for (size_t i = 0; i < g_queue.size();)
			if (g_queue[i].hwnd == wnd) g_queue.erase(g_queue.begin() + (long)i); else ++i;
		for (size_t i = 0; i < g_timers.size();)   // a window's timers die with it
			if (g_timers[i].hwnd == wnd) g_timers.erase(g_timers.begin() + (long)i); else ++i;
		if (g_main == wnd)
			g_main = NULL;
	}
	LeaveRelative(false);
	ltmac_DestroyMainWindow(wnd);
	return TRUE;
}

int b_GetSystemMetrics(int index)
{
	int w = 0, h = 0;
	ltmac_GetMainScreenPoints(&w, &h);
	switch (index)
	{
	case 0: return w ? w : 1280;    // SM_CXSCREEN
	case 1: return h ? h : 800;     // SM_CYSCREEN
	case 78: return w ? w : 1280;   // SM_CXVIRTUALSCREEN
	case 79: return h ? h : 800;    // SM_CYVIRTUALSCREEN
	case 19: return 1;              // SM_MOUSEPRESENT
	case 43: return 3;              // SM_CMOUSEBUTTONS
	case 75: return 1;              // SM_MOUSEWHEELPRESENT
	default: return 0;
	}
}

SHORT b_GetAsyncKeyState(int vk)
{
	if (vk <= 0 || vk >= 256) return 0;
	return (SHORT)((g_vkDown[vk] ? 0x8000 : 0) |
		(g_vkPressed[vk].exchange(false, std::memory_order_relaxed) ? 1 : 0));
}

// toggle bit (low bit of GetKeyState): Caps Lock is the real lock state (read live, the keyboard
// LED), Num Lock is always on (a mac keypad always types digits), the others flip per press
bool KeyToggled(int vk)
{
	if (vk == 0x14)
		return ltmac_CapsLockState() != 0;
	if (vk == 0x90)
		return true;
	return vk > 0 && vk < 256 && g_vkToggled[vk];
}

SHORT b_GetKeyState(int vk)
{
	// Reading the synchronous state must not consume GetAsyncKeyState's press latch.
	SHORT s = vk > 0 && vk < 256 && g_vkDown[vk] ? (SHORT)0x8000 : 0;
	if (KeyToggled(vk))
		s |= 1;
	return s;
}

BOOL b_GetKeyboardState(BYTE *state)
{
	if (!state)
		return FALSE;
	for (int i = 0; i < 256; ++i)
		state[i] = (BYTE)((g_vkDown[i] ? 0x80 : 0) | (g_vkToggled[i] ? 1 : 0));
	state[0x14] = (BYTE)((state[0x14] & 0x80) | (ltmac_CapsLockState() ? 1 : 0));
	state[0x90] = (BYTE)((state[0x90] & 0x80) | 1);
	return TRUE;
}

BOOL b_GetCursorPos(POINT *p)
{
	if (!p)
		return FALSE;
	if (IsMainThread())
		CheckRelativeTimeout();
	double x, y;
	if (g_relative)
	{
		x = g_virtX;
		y = g_virtY;
	}
	else
		ltmac_GetMouseScreenPos(&x, &y);   // (other threads: the cached position)
	p->x = (LONG)floor(x);
	p->y = (LONG)floor(y);
	return TRUE;
}

int b_ShowCursor(BOOL show)
{
	int c = ltmac_ShowCursor(show ? 1 : 0);
	if (c >= 0)
		LeaveRelative(true);
	return c;
}

BOOL b_SetCursorPos(int x, int y)
{
	// Windows games hide the cursor and re-center it every frame to read relative motion
	// (g_CV_CursorCenter). Warping on macOS lags and produces motion spikes, so while the cursor
	// is hidden and the application is active the mouse is locked instead (motion keeps coming
	// as deltas) and the cursor position is virtual until SetCursorPos stops being called.
	const bool hidden = ltmac_GetCursorCounter() < 0;
	if (hidden && g_active && g_main)
	{
		g_virtX = x;
		g_virtY = y;
		ltmac_SetCachedMouseScreenPos(x, y);
		g_lastSetCursor = GetTickCount();
		if (!g_relative)
		{
			g_relative = true;
			ltmac_SetMouseLocked(1);
		}
		return TRUE;
	}
	LeaveRelative(false);
	ltmac_WarpMouse(x, y);
	return TRUE;
}

BOOL b_ClipCursor(const RECT *) { return TRUE; }   // no cursor confinement on macOS (the lock covers games)

HWND b_SetCapture(HWND wnd)
{
	HWND prev = g_capture;
	g_capture = wnd;
	return prev;
}

BOOL b_ReleaseCapture()
{
	g_capture = NULL;
	return TRUE;
}

// ---- timers (B24) ----------------------------------------------------------------------------------
UINT_PTR b_SetTimer(HWND wnd, UINT_PTR id, UINT elapse, TIMERPROC proc)
{
	if (elapse < USER_TIMER_MINIMUM)
		elapse = USER_TIMER_MINIMUM;
	if (elapse > USER_TIMER_MAXIMUM)
		elapse = USER_TIMER_MAXIMUM;
	std::lock_guard<std::recursive_mutex> g(g_lock);
	pthread_t thread = pthread_self();
	if (wnd)
	{
		std::map<HWND, WinData>::iterator it = g_windows.find(wnd);
		if (it == g_windows.end())
		{
			SetLastError(LTM_ERROR_INVALID_WINDOW_HANDLE);
			return 0;
		}
		thread = it->second.thread;   // WM_TIMER goes to the window's thread
	}
	else
	{
		// a window-less timer keeps its id only if it names an existing timer of this thread
		bool existing = false;
		for (const Timer &t : g_timers)
			if (!t.hwnd && t.id == id && pthread_equal(t.thread, thread))
				existing = true;
		if (!existing)
		{
			for (;;)
			{
				id = g_nextThreadTimerId++;
				if (!id)
					continue;
				bool used = false;
				for (const Timer &t : g_timers)
					if (!t.hwnd && t.id == id)
						used = true;
				if (!used)
					break;
			}
		}
	}
	const DWORD due = GetTickCount() + elapse;
	for (Timer &t : g_timers)
		if (t.hwnd == wnd && t.id == id)
		{
			// the same (hwnd, id) again: replaced (new period, procedure, start time)
			t.elapse = elapse;
			t.proc = proc;
			t.due = due;
			t.thread = thread;
			return wnd ? (id ? id : 1) : id;
		}
	Timer t = { wnd, id, elapse, proc, due, thread };
	g_timers.push_back(t);
	return wnd ? (id ? id : 1) : id;
}

BOOL b_KillTimer(HWND wnd, UINT_PTR id)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	for (size_t i = 0; i < g_timers.size(); ++i)
		if (g_timers[i].hwnd == wnd && g_timers[i].id == id)
		{
			g_timers.erase(g_timers.begin() + (long)i);
			return TRUE;
		}
	SetLastError(LTM_ERROR_INVALID_PARAMETER);
	return FALSE;
}

// ---- clipboard (NSPasteboard) ---------------------------------------------------------------------
bool ClipOwned() { return g_clipOpen && pthread_equal(g_clipOwner, pthread_self()); }

void ClipFreeCached()
{
	free(g_clipUnicode);
	g_clipUnicode = NULL;
	free(g_clipText);
	g_clipText = NULL;
}

bool IsTextFormat(UINT fmt) { return fmt == CF_UNICODETEXT || fmt == CF_TEXT || fmt == CF_OEMTEXT; }

BOOL b_OpenClipboard(HWND)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (g_clipOpen && !pthread_equal(g_clipOwner, pthread_self()))
	{
		SetLastError(LTM_ERROR_ACCESS_DENIED);
		return FALSE;
	}
	g_clipOpen = true;
	g_clipOwner = pthread_self();
	return TRUE;
}

BOOL b_CloseClipboard()
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (!ClipOwned())
	{
		SetLastError(LTM_ERROR_CLIPBOARD_NOT_OPEN);
		return FALSE;
	}
	g_clipOpen = false;
	return TRUE;
}

BOOL b_EmptyClipboard()
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (!ClipOwned())
	{
		SetLastError(LTM_ERROR_CLIPBOARD_NOT_OPEN);
		return FALSE;
	}
	ClipFreeCached();
	ltmac_PasteboardClear();
	return TRUE;
}

// length of a NUL-terminated string in a buffer that may come from GlobalAlloc (malloc): never
// read past the allocation
size_t BoundedLength(const void *p, size_t unit)
{
	size_t cap = malloc_size(p);
	size_t maxUnits = cap ? cap / unit : (size_t)-1;
	size_t n = 0;
	if (unit == 2)
		while (n < maxUnits && ((const unsigned short *)p)[n]) ++n;
	else
		while (n < maxUnits && ((const char *)p)[n]) ++n;
	return n;
}

HANDLE b_SetClipboardData(UINT fmt, HANDLE data)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (!ClipOwned())
	{
		SetLastError(LTM_ERROR_CLIPBOARD_NOT_OPEN);
		return NULL;
	}
	if (!data || !IsTextFormat(fmt))   // (no delayed rendering, text formats only)
		return NULL;
	int ok;
	if (fmt == CF_UNICODETEXT)
		ok = ltmac_PasteboardSetText((const unsigned short *)data, (int)BoundedLength(data, 2));
	else
	{
		// CF_TEXT: the ACP, UTF-8 here
		size_t len = BoundedLength(data, 1);
		std::vector<wchar_t> w(len + 1);
		size_t n = ltc_utf8_to_utf16(w.data(), w.size(), (const char *)data, len);
		if (n > len) n = len;
		ok = ltmac_PasteboardSetText((const unsigned short *)w.data(), (int)n);
	}
	ClipFreeCached();          // (after reading `data`, which might be one of them)
	return ok ? data : NULL;   // the data was copied: the caller may free it
}

HANDLE b_GetClipboardData(UINT fmt)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (!ClipOwned())
	{
		SetLastError(LTM_ERROR_CLIPBOARD_NOT_OPEN);
		return NULL;
	}
	if (!IsTextFormat(fmt))
		return NULL;
	unsigned short *u = NULL;
	int n = ltmac_PasteboardGetText(&u);
	if (n < 0 || !u)
		return NULL;
	// the same handle again while the contents are unchanged (Windows: the clipboard owns it)
	if (fmt == CF_UNICODETEXT)
	{
		if (g_clipUnicode && BoundedLength(g_clipUnicode, 2) == (size_t)n && !memcmp(g_clipUnicode, u, (size_t)n * 2))
			free(u);
		else
		{
			free(g_clipUnicode);
			g_clipUnicode = u;
		}
		return (HANDLE)g_clipUnicode;
	}
	size_t len = ltc_utf16_to_utf8(NULL, 0, (const wchar_t *)u, (size_t)n);
	char *t = (char *)malloc(len + 1);
	if (t)
		ltc_utf16_to_utf8(t, len + 1, (const wchar_t *)u, (size_t)n);
	free(u);
	if (t && g_clipText && !strcmp(t, g_clipText))
	{
		free(t);
		return (HANDLE)g_clipText;
	}
	free(g_clipText);
	g_clipText = t;
	return (HANDLE)g_clipText;
}

BOOL b_IsClipboardFormatAvailable(UINT fmt)
{
	return IsTextFormat(fmt) && ltmac_PasteboardHasText() ? TRUE : FALSE;
}

// ---- keyboard layout: ToUnicode / MapVirtualKey ------------------------------------------------------
// VKs that never produce characters (ToUnicode returns 0 for them on Windows)
bool IsNonCharVK(UINT vk)
{
	if (vk >= 0x70 && vk <= 0x87) return true;   // F1..F24
	switch (vk)
	{
	case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x19: case 0x1C: case 0x1D:
	case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28:
	case 0x2C: case 0x2D: case 0x2E: case 0x5B: case 0x5C: case 0x5D: case 0x90: case 0x91:
	case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: case 0xE5:
		return true;
	default:
		return false;
	}
}

// mac key code of a VK (the main-keyboard key when there are several), -1 if none
int MacKeyForVK(UINT vk)
{
	switch (vk)
	{
	case 0xA0: return 0x38; case 0xA1: return 0x3C;   // VK_LSHIFT / VK_RSHIFT
	case 0xA2: return 0x3B; case 0xA3: return 0x3E;   // VK_LCONTROL / VK_RCONTROL
	case 0xA4: return 0x3A; case 0xA5: return 0x3D;   // VK_LMENU / VK_RMENU
	default: break;
	}
	const KeyMap *ext = NULL;
	for (const KeyMap &k : kKeyMap)
		if (k.vk == vk)
		{
			if (!k.ext && !(k.dik & 0x80))
				return k.mac;
			if (!ext)
				ext = &k;
		}
	return ext ? ext->mac : -1;
}

int b_ToUnicode(UINT vk, UINT scan, const BYTE *state, WCHAR *out, int n, UINT flags)
{
	if (!state || !out || n <= 0 || (scan & 0x8000))   // (high bit of scan: key up)
		return 0;
	vk &= 0xFF;
	const bool shift = ((state[0x10] | state[0xA0] | state[0xA1]) & 0x80) != 0;
	const bool ctrl = ((state[0x11] | state[0xA2] | state[0xA3]) & 0x80) != 0;
	const bool alt = ((state[0x12] | state[0xA4] | state[0xA5]) & 0x80) != 0;
	const bool caps = (state[0x14] & 1) != 0;
	const bool altGr = ctrl && alt;   // Ctrl+Alt = AltGr = the mac Option level
	unsigned short c = 0;
	bool fixed = true;
	// layout-independent entries of the Windows keyboard tables
	if (ctrl && !alt)
	{
		if (vk >= 'A' && vk <= 'Z') c = (unsigned short)(vk - 'A' + 1);
		else switch (vk)
		{
		case 0xDB: c = 0x1B; break;            // VK_OEM_4
		case 0xDD: c = 0x1D; break;            // VK_OEM_6
		case 0xDC: case 0xE2: c = 0x1C; break; // VK_OEM_5, VK_OEM_102
		case 0x08: c = 0x7F; break;            // VK_BACK
		case 0x0D: c = 0x0A; break;            // VK_RETURN
		case 0x1B: c = 0x1B; break;
		case 0x20: c = 0x20; break;
		case 0x03: c = 0x03; break;            // VK_CANCEL
		case '2': if (shift) { out[0] = 0; if (n > 1) out[1] = 0; return 1; } return 0;
		case '6': c = shift ? 0x1E : 0; break;
		case 0xBD: c = shift ? 0x1F : 0; break;
		default: return 0;
		}
		if (!c)
			return 0;
	}
	else switch (vk)
	{
	case 0x08: c = 0x08; break;
	case 0x09: c = 0x09; break;
	case 0x0D: c = 0x0D; break;
	case 0x1B: c = 0x1B; break;
	case 0x03: c = 0x03; break;
	case 0x6A: c = '*'; break;
	case 0x6B: c = '+'; break;
	case 0x6D: c = '-'; break;
	case 0x6F: c = '/'; break;
	default:
		if (vk >= 0x60 && vk <= 0x69) c = (unsigned short)('0' + vk - 0x60);   // Num Lock is on
		else fixed = false;
		break;
	}
	if (fixed)
	{
		// (characters of the layout's tables too: a pending dead key does not combine with them,
		// its accent comes first)
		std::lock_guard<std::recursive_mutex> g(g_lock);
		int k = 0;
		if (g_deadKeyState && g_deadAccent && n > 1)
			out[k++] = g_deadAccent;
		out[k++] = c;
		if (k < n) out[k] = 0;
		if (!(flags & 4))
			ClearDeadKey();
		return k;
	}
	if (IsNonCharVK(vk))
		return 0;
	const int mac = MacKeyForVK(vk);
	if (mac < 0)
		return 0;
	unsigned mods = (shift ? UCMOD_SHIFT : 0) | (caps ? UCMOD_CAPS : 0) | (altGr ? UCMOD_OPTION : 0);
	std::lock_guard<std::recursive_mutex> g(g_lock);
	unsigned dead = g_deadKeyState;
	unsigned short buf[8];
	int len = ltmac_KeyTranslate(mac, mods, &dead, 0, buf, 8);
	if (len < 0)
		return 0;
	if (len == 0 && dead)
	{
		// a dead key: -1 and the spacing accent; the next key composes with it
		unsigned zero = 0;
		int m = ltmac_KeyTranslate(mac, mods, &zero, 1, buf, 8);
		if (!(flags & 4))
		{
			g_deadKeyState = dead;
			g_deadAccent = m > 0 ? buf[0] : 0;
		}
		if (m > 0)
		{
			out[0] = buf[0];
			if (n > 1) out[1] = 0;
		}
		return -1;
	}
	if (!(flags & 4))
		ClearDeadKey();
	// the layout's control characters (arrows, function keys, ...) are not characters on Windows
	int k = 0;
	for (int i = 0; i < len; ++i)
		if (buf[i] >= 0x20 && buf[i] != 0x7F && !(buf[i] >= 0xF700 && buf[i] <= 0xF8FF))
			buf[k++] = buf[i];
	if (k > n)
		k = n;
	for (int i = 0; i < k; ++i)
		out[i] = buf[i];
	if (k < n)
		out[k] = 0;
	return k;
}

// keypad scan codes without E0 map to the navigation VKs (the base VKs of the keyboard tables;
// Num Lock is applied when keys are typed, not by MapVirtualKey)
UINT KeypadNavVK(UINT scan)
{
	switch (scan)
	{
	case 0x47: return 0x24; case 0x48: return 0x26; case 0x49: return 0x21; case 0x4B: return 0x25;
	case 0x4C: return 0x0C; case 0x4D: return 0x27; case 0x4F: return 0x23; case 0x50: return 0x28;
	case 0x51: return 0x22; case 0x52: return 0x2D; case 0x53: return 0x2E;
	default: return 0;
	}
}

UINT b_MapVirtualKeyA(UINT code, UINT type)
{
	switch (type)
	{
	case MAPVK_VK_TO_VSC:
	case MAPVK_VK_TO_VSC_EX:
	{
		UINT vk = code & 0xFF;
		int mac;
		switch (vk)   // generic modifiers: the left key
		{
		case 0x10: mac = 0x38; break;
		case 0x11: mac = 0x3B; break;
		case 0x12: mac = 0x3A; break;
		default: mac = MacKeyForVK(vk); break;
		}
		const KeyMap *k = mac >= 0 ? FindKey(mac) : NULL;
		if (!k)
			return 0;
		UINT scan = k->dik & 0x7F;
		bool ext = k->ext || (k->dik & 0x80);
		return (type == MAPVK_VK_TO_VSC_EX && ext) ? (0xE000 | scan) : scan;
	}
	case MAPVK_VSC_TO_VK:
	case MAPVK_VSC_TO_VK_EX:
	{
		const bool ext = (code & 0xFF00) == 0xE000 || (code & 0xFF00) == 0xE100;
		const UINT scan = code & 0xFF;
		if (!ext)
		{
			UINT nav = KeypadNavVK(scan);
			if (nav)
				return nav;
		}
		const int dik = (int)(scan | (ext ? 0x80 : 0));
		for (const KeyMap &k : kKeyMap)
			if (k.dik == dik)
			{
				if (type == MAPVK_VSC_TO_VK_EX && SidedVK(&k))
					return (UINT)SidedVK(&k);
				return k.vk;
			}
		return 0;
	}
	case MAPVK_VK_TO_CHAR:
	{
		UINT vk = code & 0xFF;
		if (vk >= 'A' && vk <= 'Z')
			return vk;   // letters: the upper-case letter
		if (vk >= 0x60 && vk <= 0x69)
			return '0' + (vk - 0x60);
		switch (vk)
		{
		case 0x08: return 0x08; case 0x09: return 0x09; case 0x0D: return 0x0D; case 0x1B: return 0x1B;
		case 0x20: return 0x20; case 0x6A: return '*'; case 0x6B: return '+'; case 0x6D: return '-';
		case 0x6F: return '/';
		default: break;
		}
		if (IsNonCharVK(vk))
			return 0;
		int mac = MacKeyForVK(vk);
		if (mac < 0)
			return 0;
		unsigned dead = 0;
		unsigned short buf[4];
		int len = ltmac_KeyTranslate(mac, 0, &dead, 0, buf, 4);
		if (len == 0 && dead)
		{
			unsigned zero = 0;
			len = ltmac_KeyTranslate(mac, 0, &zero, 1, buf, 4);
			return len > 0 ? (0x80000000u | buf[0]) : 0;   // dead key: high bit set
		}
		return (len > 0 && buf[0] >= 0x20 && buf[0] != 0x7F) ? buf[0] : 0;
	}
	default:
		return 0;
	}
}

} // namespace

extern "C" __attribute__((visibility("default"), used)) const LTCompatUser32Backend ltcompat_user32_backend = {
	LTCOMPAT_USER32_BACKEND_VERSION,
	sizeof(LTCompatUser32Backend),
	b_PeekMessageA,
	b_PostMessageA,
	b_SendMessageA,
	b_DispatchMessageA,
	b_TranslateMessage,
	b_DefWindowProcA,
	b_GetWindowLongPtrA,
	b_SetWindowLongPtrA,
	b_ShowWindow,
	b_IsIconic,
	b_IsWindowVisible,
	b_SetWindowPos,
	b_GetClientRect,
	b_GetWindowRect,
	b_ClientToScreen,
	b_ScreenToClient,
	b_GetForegroundWindow,
	b_SetFocus,
	b_SetWindowTextA,
	b_DestroyWindow,
	b_GetSystemMetrics,
	b_GetAsyncKeyState,
	b_GetKeyState,
	b_GetKeyboardState,
	b_GetCursorPos,
	b_SetCursorPos,
	b_ShowCursor,
	b_ClipCursor,
	b_SetCapture,
	b_ReleaseCapture,
	// v2
	b_SetTimer,
	b_KillTimer,
	b_OpenClipboard,
	b_CloseClipboard,
	b_EmptyClipboard,
	b_GetClipboardData,
	b_SetClipboardData,
	b_IsClipboardFormatAvailable,
	b_ToUnicode,
	b_MapVirtualKeyA,
};
