/* compat shim for <vfw.h> (Video for Windows AVIFile API): used only to list the recorded
 * Bandicam AVI files (XMLVideoPopup). Video capture is not ported (NATIVE_PORT.md decision 6):
 * every file fails to open, so the list stays empty. */
#pragma once
#include "../ltcompat.h"
typedef struct IAVIFile *PAVIFILE;
typedef struct _AVIFILEINFOW {
    DWORD dwMaxBytesPerSec, dwFlags, dwCaps, dwStreams, dwSuggestedBufferSize, dwWidth, dwHeight, dwScale, dwRate,
          dwLength, dwEditCount;
    wchar_t szFileType[64];
} AVIFILEINFOW, *LPAVIFILEINFOW;
#define AVIERR_FILEOPEN ((HRESULT)0x80044068)
static inline void AVIFileInit(void) {}
static inline void AVIFileExit(void) {}
static inline HRESULT AVIFileOpenW(PAVIFILE *pf, const wchar_t *name, UINT mode, void *handler)
{ (void)name; (void)mode; (void)handler; if (pf) *pf = 0; return AVIERR_FILEOPEN; }
static inline HRESULT AVIFileInfoW(PAVIFILE f, LPAVIFILEINFOW info, LONG size) { (void)f; (void)info; (void)size; return AVIERR_FILEOPEN; }
static inline ULONG AVIFileRelease(PAVIFILE f) { (void)f; return 0; }
