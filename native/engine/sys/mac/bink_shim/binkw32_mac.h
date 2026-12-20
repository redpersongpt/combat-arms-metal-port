// engine/sys/mac/bink_shim/binkw32_mac.h - force-included (-include) into the engine's
// kernel/src/sys/win/binkvideomgrimpl.cpp, which is compiled unchanged (decision K5, WP-MEDIA).
//
// BinkVideoMgr::Init does what the Windows engine did with the RAD SDK:
//     m_hBinkDLL = LoadLibrary("Binkw32.dll");
//     m_BinkOpen = (BinkOpenFn)GetProcAddress(m_hBinkDLL, "_BinkOpen@8"); ... (13 entry points)
// The native binkw32 (engine/sys/mac/bink_shim/binkw32.cpp: the Bink 1.5 API of RAD's bink.h on
// AVFoundation) is linked into the executable and exports exactly those stdcall-decorated names,
// so GetProcAddress (compat: dlsym) finds them unchanged. Only the library load is redirected: a
// "binkw32.dll" (any case, any directory) is the image that contains the shim, every other name
// goes to compat's LoadLibraryA. FreeLibrary of that handle is compat's (dlclose of a dlopen
// reference; the image stays loaded).
//
// RAD's radbase.h identifies the platform from the compiler (_WIN32 / __NT__ / ...); our global
// _WINDOWS without _WIN32 would select its 16-bit Windows branch (__far pointers, __pascal).
// __NT__ (Watcom's Win32 switch, used nowhere else in the tree) selects the Win32 branch, which is
// the API the shim implements. radbase.h then defines _WIN32/WIN32 itself; binkvideomgrimpl.cpp
// includes the Bink headers last ("this needs to come last"), after every engine header.
#ifndef LTMAC_BINKW32_MAC_H
#define LTMAC_BINKW32_MAC_H

#ifndef __NT__
#define __NT__ 1
#endif

#ifdef __cplusplus
extern "C" {
#endif
// compat's HMODULE; LoadLibraryA's fallback for every other DLL name
void *ltmac_BinkLoadLibrary(const char *pName);
#ifdef __cplusplus
}
#endif

#ifdef LoadLibrary
#undef LoadLibrary
#endif
#define LoadLibrary(name) ((HMODULE)ltmac_BinkLoadLibrary(name))

#endif
