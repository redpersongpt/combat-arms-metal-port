// game/stubs/bandicap_mac.h - force-included into GAME/ClientShellDLL/ClientShellShared/
// VideoCaptureMgr.cpp (mk/game.mk; WP-MEDIA, PLAN_1TO1.md 2.13 item 3).
//
// CVideoCaptureMgr creates Bandicam's capture object through bandicap.h's inline
// CBandiCaptureLibrary::Create, which does what the Windows client did with bdcap32.dll:
//     m_hDll = LoadLibrary("bdcap32.dll");
//     m_pCreateBandiCap = GetProcAddress(m_hDll, "CreateBandiCapture");
// The native bdcap32 (game/stubs/bandicap_native.cpp) is linked into CShell itself and exports
// CreateBandiCapture, so only the library load is redirected: "bdcap32.dll"/"bdcap64.dll" (any
// case, any directory, _d too) is the image that contains it; every other name goes to compat's
// LoadLibraryA. Create is the only LoadLibrary user in that file, and VideoCaptureMgr.cpp is the
// only translation unit that calls (and so emits) CBandiCaptureLibrary::Create.
#ifndef LTMAC_BANDICAP_MAC_H
#define LTMAC_BANDICAP_MAC_H

extern "C" HMODULE ltmac_BandiLoadLibrary(const char *pName);

#ifdef LoadLibrary
#undef LoadLibrary
#endif
#define LoadLibrary(name) ltmac_BandiLoadLibrary(name)

#endif
