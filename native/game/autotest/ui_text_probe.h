// game/autotest/ui_text_probe.h - native port: the interface between CShell's UI text probe
// (game/autotest/ui_text_probe.cpp, exported from CShell.dylib) and the -autotest driver
// (engine/sys/mac/app/host_autotest.cpp, which looks the function up with dlsym). Plain C layout.
#ifndef NATIVE_UI_TEXT_PROBE_H
#define NATIVE_UI_TEXT_PROBE_H

struct NativeAutotestUIText
{
	int x, y, w, h;               // the control in client pixels (what "click x y" takes)
	int clipped;                  // 1: in a scrolled list; clipX.. is the list's visible rectangle
	int clipX, clipY, clipW, clipH;
	int dropList;                 // 1: a row of an open combo box list
	char cls[32];                 // UiLib class (CUITextControl, ...)
	char text[96];                // the text (UTF-8, cut)
};

// visible controls whose text is `text` (ASCII case-insensitive, blanks around it ignored; NULL or
// "": every visible text) in the order UiLib draws them; returns how many there are, out[] holds
// the first `max`
typedef int (*FnNativeAutotestUIText)(const char *text, NativeAutotestUIText *out, int max);
#define NATIVE_AUTOTEST_UI_TEXT_SYMBOL "native_autotest_ui_text"

// the player's health as CShell's HUD has it (CPlayerStats), its maximum in *max; -1: no stats yet
typedef int (*FnNativeAutotestPlayerHealth)(int *max);
#define NATIVE_AUTOTEST_PLAYER_HEALTH_SYMBOL "native_autotest_player_health"

struct NativeAutotestPlayerMotion { float maxSpeed, stamina, velocity, frameTime; };
typedef int (*FnNativeAutotestPlayerMotion)(NativeAutotestPlayerMotion*);
#define NATIVE_AUTOTEST_PLAYER_MOTION_SYMBOL "native_autotest_player_motion"

#endif
