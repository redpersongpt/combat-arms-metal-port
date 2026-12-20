#pragma once
// native port: the grenade throw animation toggle (CShell only).
//
// While it is on, the first-person view model of a thrown weapon (gun type eThrowWeapon, the 4th
// slot: the arms and the grenade in hand) is hidden from the start of the throw (the fire
// animation: the arm swings) through the postfire animation and, after the last grenade, until the
// weapon has switched back (CClientWeapon::NativeUpdateThrowAnimHide). The pin pull (the prefire
// animation) is drawn as usual, arms and grenade in hand. Only the view model's
// FLAG_VISIBLE changes: its animation keeps running (the engine updates hidden models and fires
// their keys), so the release delay, the throw force and everything the server sees stay the same.
// The thrown grenade is a world object of its own and stays visible with its trail.
//
// The key: a command of its own in g_CommandArray (ProfileMgr.cpp), so it is bound, cleared, saved
// and loaded like every other control: the action NativeNadeAnimAction (registered with the engine
// by CUserProfile::ApplyBindings), command NATIVE_COMMAND_ID_NADE_ANIM, its names through the
// string id NATIVE_IDS_NADE_ANIM_TOGGLE (past the BR string list of ResFilter.dat: GetResString
// returns NativeNadeAnimResString for it, StringList key ids_native_nade_anim_toggle). The profile
// keeps it in [Bindings] as NadeThrowAnimToggle; when it has no key, CUserProfile::LoadControls
// gives it NativeNadeAnimDefaultBinding (DirectInput scan code 45, X; unbound in the BR default
// profiles High/Mid/Low_Default.prf and player.txt) unless another command of the profile uses X.
// Options > Controls has its row "Hide grenade throw animation" (CXMLScreenOption::
// NativeAddNadeAnimRow, StringList key option_nade_throw_anim). CCBAInterfaceMgr::OnCommandOn
// flips the state, prints the message and stores it in the profile (tag NativePort, key
// HideGrenadeThrowAnim).

#define NATIVE_COMMAND_ID_NADE_ANIM 143

// the string id of the command's action name (CommandData nStringID / nActionStringID): far past the
// last id of ResFilter.dat (ResFilter.cpp asserts it)
#define NATIVE_IDS_NADE_ANIM_TOGGLE 90143

inline const char* NativeNadeAnimAction() { return "NadeThrowAnimToggle"; }
inline const char* NativeNadeAnimResString() { return "IDS_NATIVE_NADE_ANIM_TOGGLE"; }
inline const char* NativeNadeAnimDefaultKey() { return "##45"; }
inline const char* NativeNadeAnimDefaultBinding() { return "##45@ @ "; }
inline const char* NativeNadeAnimKeyName() { return "X"; }
inline const char* NativeNadeAnimRowLabelKey() { return "option_nade_throw_anim"; }
inline const char* NativeNadeAnimProfileTag() { return "NativePort"; }
inline const char* NativeNadeAnimProfileKey() { return "HideGrenadeThrowAnim"; }

// the state (off by default: the normal animation); shared by every translation unit of CShell
inline bool& NativeNadeAnimHidden()
{
	static bool hidden = false;
	return hidden;
}

// ProfileMgr.cpp: writes the state into the current profile and saves it (Profiles\<name>.txt)
void NativeNadeAnimSaveToProfile();

// ProfileMgr.cpp, autotest only: logs the engine's keyboard bindings of the toggle and of X
// (CUserProfile::ApplyBindings)
void NativeNadeAnimLogBindings();
