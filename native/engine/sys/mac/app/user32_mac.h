// sys/mac/app/user32_mac.h - Win32 windows on Cocoa for the native client (user32_mac.cpp).
//
// user32_mac.cpp is the process' user32 backend (compat/win32_backend.h): real window
// procedures (incl. GWL_WNDPROC subclassing by the client shell), one message queue for the
// whole process (PostMessage / PeekMessage / DispatchMessage, also from the game dylibs and from
// any thread), timers (SetTimer/KillTimer: WM_TIMER synthesized by PeekMessage, TIMERPROC called
// by DispatchMessage), key state (GetAsyncKeyState, GetKeyState toggles with the real Caps Lock),
// cursor position and capture, the clipboard (NSPasteboard) and the keyboard layout functions
// (ToUnicode/ToAscii/MapVirtualKey on UCKeyTranslate). It also receives the Cocoa events from
// window_mac.mm and turns them into the Windows messages a Win32 window procedure expects
// (WM_KEYDOWN/WM_KEYUP with VK codes, WM_CHAR with TranslateMessage's characters and the text of
// the text input system - dead keys, IMEs (VK_PROCESSKEY while composing) -, WM_SYSKEYDOWN,
// WM_MOUSEMOVE, WM_xBUTTONDOWN/UP, WM_MOUSEWHEEL in whole notches, WM_ACTIVATEAPP/WM_ACTIVATE,
// WM_SIZE, WM_SYSCOMMAND(SC_CLOSE) -> WM_CLOSE), and into DirectInput data (macinput.h /
// dinput_mac.cpp) for the engine's InputMgr (mouse motion: raw GCMouse counts when available).
#ifndef LTMAC_USER32_MAC_H
#define LTMAC_USER32_MAC_H

#include "ltcompat.h"

// Creates the main window (window_mac.mm) and registers it with its window procedure.
HWND ltmac_CreateClientWindow(const char *title, int width, int height, bool visible, WNDPROC proc,
                              DWORD style, DWORD exStyle);
// mode: 0 offscreen, 1 visible NSWindow, 2 NSWindow that is never shown (tests)
HWND ltmac_CreateClientWindowEx(const char *title, int width, int height, int mode, WNDPROC proc,
                                DWORD style, DWORD exStyle);

// Mac virtual key code (kVK_*) -> DIK scan code / Windows VK code (0 if unknown).
int ltmac_MacKeyToDIK(int macKeyCode);
int ltmac_MacKeyToVK(int macKeyCode);

// Relative-mouse emulation state (SetCursorPos while the cursor is hidden locks the mouse).
bool ltmac_IsMouseRelative();

#endif
