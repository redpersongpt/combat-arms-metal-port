// sys/mac/app/macinput.h - the raw input stream between the Cocoa event layer (user32_mac.cpp,
// which receives the NSEvents through window_mac.mm) and the DirectInput 8 emulation
// (dinput_mac.cpp) that the engine's InputMgr (kernel/src/sys/win/input.cpp) reads.
// Plain C++, no engine or Cocoa headers.
#ifndef LTMAC_MACINPUT_H
#define LTMAC_MACINPUT_H

namespace ltmac_input {

// Keyboard: a DIK scan code went down / up.
void PushKey(int dik, bool down);
// Mouse: button 0..7 (0 left, 1 right, 2 middle, 3.. other), relative motion in mickeys
// (device units, y down), wheel in WHEEL_DELTA (120) units per notch (up = positive).
void PushMouseButton(int button, bool down);
void PushMouseMotion(int dx, int dy);
void PushMouseWheel(int delta);
// Application focus. Losing it releases every key/button (state and buffers are cleared and the
// devices become unacquired, like DirectInput's DISCL_FOREGROUND devices on Windows); while
// inactive, Acquire fails with DIERR_OTHERAPPHASPRIO.
void SetActive(bool active);
bool IsActive();
// Current state (for tests / diagnostics).
bool IsKeyDown(int dik);
bool IsMouseButtonDown(int button);

}

#endif
