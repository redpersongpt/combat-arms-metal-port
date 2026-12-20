// ca_engine_headless_profile.cpp - the ButeMgr side of ca_engine_headless's "display" check.
// Compiled with LIBS/ButeMgr's flags (its stdafx.h + compat/msvc_ver.h, see mk/engine.mk), not the
// engine's: ButeMgr's only usable branch is the MSVC one.
//
// CShell's CUserProfile::PreEngineInitialized (ClientShellShared/ProfileMgr.cpp) parses the player
// profile with CButeMgr - Final_BR: Blowfish key "seungho", Release_BR: no key - and takes the
// display mode from [Display]. This reads the same file the same way (pKey NULL = Release_BR's
// unencrypted parse); a missing key returns -1.
#include "stdafx.h"     // LIBS/ButeMgr/stdafx.h
#include "butemgr.h"

extern "C" int headless_ReadProfileDisplay(const char *pPath, const char *pKey, int *pWidth, int *pHeight)
{
	CButeMgr bm;
	*pWidth = *pHeight = -1;
	if (!(pKey ? bm.Parse(CString(pPath), pKey) : bm.Parse(CString(pPath))))
		return 0;
	*pWidth = bm.GetInt("Display", "ScreenWidth", -1);
	*pHeight = bm.GetInt("Display", "ScreenHeight", -1);
	return 1;
}
