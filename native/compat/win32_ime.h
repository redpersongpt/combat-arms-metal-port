/*
 * win32_ime.h - IMM32 (imm.h/dimm.h), Uniscribe (usp10.h), keyboard layouts, locale and
 * version-resource APIs for the port: types, constants and failing stubs.
 *
 * There is no Windows IME on macOS; the game's IME code paths (GUIControls edit boxes) fall back
 * to plain WM_CHAR input when these report "no IME" (ImmGetContext -> NULL, ImmIsIME -> FALSE),
 * exactly as on a Windows system without an IME. Text input through the macOS input methods is
 * a later Cocoa-input task. Included from win32_user.h (so <windows.h> provides it) and by the
 * <imm.h>/<dimm.h>/<usp10.h>/<winver.h> shims.
 */
#ifndef LTCOMPAT_WIN32_IME_H
#define LTCOMPAT_WIN32_IME_H

#include "win32types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- keyboard layouts / languages ---------------------------------------------------------- */
typedef struct HKL__ *HKL;
#ifndef LANG_CHINESE
#define LANG_CHINESE    0x04
#define LANG_JAPANESE   0x11
#define LANG_KOREAN     0x12
#endif
#define SUBLANG_ENGLISH_US           0x01
#define SUBLANG_CHINESE_TRADITIONAL  0x01
#define SUBLANG_CHINESE_SIMPLIFIED   0x02
#define PRIMARYLANGID(lgid) ((WORD)(lgid) & 0x3ff)
#define SUBLANGID(lgid)     ((WORD)(lgid) >> 10)
#define LANGIDFROMLCID(lcid) ((WORD)(lcid))
#define MAKELCID(lgid, srtid) ((DWORD)((((DWORD)((WORD)(srtid))) << 16) | ((DWORD)((WORD)(lgid)))))
#define SORT_DEFAULT 0x0
/* US English (0x0409) is the only layout */
static inline HKL GetKeyboardLayout(DWORD idThread) { (void)idThread; return (HKL)(uintptr_t)0x04090409u; }
static inline int GetKeyboardLayoutList(int n, HKL *list)
{
    if (n > 0 && list) list[0] = (HKL)(uintptr_t)0x04090409u;
    return 1;
}
static inline HKL ActivateKeyboardLayout(HKL hkl, UINT flags) { (void)flags; return hkl; }
static inline HKL LoadKeyboardLayoutA(const char *id, UINT flags) { (void)id; (void)flags; return (HKL)(uintptr_t)0x04090409u; }
#define LoadKeyboardLayout LoadKeyboardLayoutA
#define KLF_ACTIVATE 0x00000001
#define WM_IME_SETCONTEXT 0x0281
#define WM_IME_NOTIFY     0x0282
#define WM_IME_CONTROL    0x0283
#define WM_IME_COMPOSITIONFULL 0x0284
#define WM_IME_SELECT     0x0285
#define WM_IME_CHAR       0x0286
#define WM_IME_REQUEST    0x0288
#define WM_IME_KEYDOWN    0x0290
#define WM_IME_KEYUP      0x0291
#define WM_INPUTLANGCHANGEREQUEST 0x0050

/* ---- locale info ---------------------------------------------------------------------------- */
typedef DWORD LCTYPE;
#define LOCALE_SLANGUAGE            0x00000002
#define LOCALE_SABBREVLANGNAME      0x00000003
#define LOCALE_IDEFAULTANSICODEPAGE 0x00001004
#define LOCALE_IDEFAULTCODEPAGE     0x0000000B
#define LOCALE_SISO639LANGNAME      0x00000059
#define LOCALE_SISO3166CTRYNAME     0x0000005A
int GetLocaleInfoA(DWORD lcid, LCTYPE type, char *data, int cch);
int GetLocaleInfoW(DWORD lcid, LCTYPE type, wchar_t *data, int cch);
#define GetLocaleInfo GetLocaleInfoA

/* ---- IMM32 ----------------------------------------------------------------------------------- */
typedef struct HIMCC__ *HIMCC;
typedef struct tagCANDIDATELIST {
    DWORD dwSize, dwStyle, dwCount, dwSelection, dwPageStart, dwPageSize;
    DWORD dwOffset[1];
} CANDIDATELIST, *PCANDIDATELIST, *LPCANDIDATELIST;
typedef struct tagCOMPOSITIONFORM { DWORD dwStyle; POINT ptCurrentPos; RECT rcArea; } COMPOSITIONFORM, *LPCOMPOSITIONFORM;
typedef struct tagCANDIDATEFORM { DWORD dwIndex, dwStyle; POINT ptCurrentPos; RECT rcArea; } CANDIDATEFORM, *LPCANDIDATEFORM;
typedef struct tagINPUTCONTEXT {
    HWND hWnd; BOOL fOpen; POINT ptStatusWndPos, ptSoftKbdPos; DWORD fdwConversion, fdwSentence;
    union { LOGFONTA A; LOGFONTW W; } lfFont;
    COMPOSITIONFORM cfCompForm; CANDIDATEFORM cfCandForm[4];
    HIMCC hCompStr, hCandInfo, hGuideLine, hPrivate; DWORD dwNumMsgBuf; HIMCC hMsgBuf;
    DWORD fdwInit; DWORD dwReserve[3];
} INPUTCONTEXT, *PINPUTCONTEXT, *LPINPUTCONTEXT;
#define GCS_COMPREADSTR    0x0001
#define GCS_COMPREADATTR   0x0002
#define GCS_COMPREADCLAUSE 0x0004
#define GCS_COMPSTR        0x0008
#define GCS_COMPATTR       0x0010
#define GCS_COMPCLAUSE     0x0020
#define GCS_CURSORPOS      0x0080
#define GCS_DELTASTART     0x0100
#define GCS_RESULTREADSTR  0x0200
#define GCS_RESULTREADCLAUSE 0x0400
#define GCS_RESULTSTR      0x0800
#define GCS_RESULTCLAUSE   0x1000
#define ATTR_INPUT               0x00
#define ATTR_TARGET_CONVERTED    0x01
#define ATTR_CONVERTED           0x02
#define ATTR_TARGET_NOTCONVERTED 0x03
#define ISC_SHOWUICANDIDATEWINDOW   0x00000001
#define ISC_SHOWUICOMPOSITIONWINDOW 0x80000000
#define ISC_SHOWUIGUIDELINE         0x40000000
#define ISC_SHOWUIALLCANDIDATEWINDOW 0x0000000F
#define ISC_SHOWUIALL               0xC000000F
#define IMN_CLOSESTATUSWINDOW    0x0001
#define IMN_OPENSTATUSWINDOW     0x0002
#define IMN_CHANGECANDIDATE      0x0003
#define IMN_CLOSECANDIDATE       0x0004
#define IMN_OPENCANDIDATE        0x0005
#define IMN_SETCONVERSIONMODE    0x0006
#define IMN_SETSENTENCEMODE      0x0007
#define IMN_SETOPENSTATUS        0x0008
#define IMN_SETCANDIDATEPOS      0x0009
#define IMN_SETCOMPOSITIONFONT   0x000A
#define IMN_SETCOMPOSITIONWINDOW 0x000B
#define IMN_SETSTATUSWINDOWPOS   0x000C
#define IMN_GUIDELINE            0x000D
#define IMN_PRIVATE              0x000E
#define NI_OPENCANDIDATE      0x0010
#define NI_CLOSECANDIDATE     0x0011
#define NI_SELECTCANDIDATESTR 0x0012
#define NI_CHANGECANDIDATELIST 0x0013
#define NI_COMPOSITIONSTR     0x0015
#define CPS_COMPLETE 0x0001
#define CPS_CONVERT  0x0002
#define CPS_REVERT   0x0003
#define CPS_CANCEL   0x0004
#define IME_CMODE_ALPHANUMERIC 0x0000
#define IME_CMODE_NATIVE       0x0001
#define IME_CMODE_CHINESE      IME_CMODE_NATIVE
#define IME_CMODE_HANGEUL      IME_CMODE_NATIVE
#define IME_CMODE_HANGUL       IME_CMODE_NATIVE
#define IME_CMODE_JAPANESE     IME_CMODE_NATIVE
#define IME_CMODE_KATAKANA     0x0002
#define IME_CMODE_LANGUAGE     0x0003
#define IME_CMODE_FULLSHAPE    0x0008
#define IME_CMODE_ROMAN        0x0010
#define IME_CMODE_CHARCODE     0x0020
#define IME_CMODE_HANJACONVERT 0x0040
#define IME_CMODE_SOFTKBD      0x0080
#define IME_CMODE_NOCONVERSION 0x0100
#define IME_CMODE_EUDC         0x0200
#define IME_CMODE_SYMBOL       0x0400
#define IME_SMODE_NONE         0x0000
#define IME_PROP_AT_CARET      0x00010000
#define IGP_PROPERTY           0x00000004
#define IGP_CONVERSION         0x00000008
#define IGP_SENTENCE           0x0000000c
#define IGP_UI                 0x00000010
#define IACE_CHILDREN          0x0001
#define IACE_DEFAULT           0x0010
#define IACE_IGNORENOCONTEXT   0x0020
#define IMM_ERROR_NODATA       (-1)
#define IMM_ERROR_GENERAL      (-2)

static inline HIMC  ImmGetContext(HWND w) { (void)w; return (HIMC)0; }
static inline BOOL  ImmReleaseContext(HWND w, HIMC c) { (void)w; (void)c; return TRUE; }
static inline HIMC  ImmAssociateContext(HWND w, HIMC c) { (void)w; (void)c; return (HIMC)0; }
static inline BOOL  ImmAssociateContextEx(HWND w, HIMC c, DWORD f) { (void)w; (void)c; (void)f; return TRUE; }
static inline LONG  ImmGetCompositionStringW(HIMC c, DWORD i, void *buf, DWORD len) { (void)c; (void)i; (void)buf; (void)len; return IMM_ERROR_NODATA; }
static inline LONG  ImmGetCompositionStringA(HIMC c, DWORD i, void *buf, DWORD len) { (void)c; (void)i; (void)buf; (void)len; return IMM_ERROR_NODATA; }
#define ImmGetCompositionString ImmGetCompositionStringA
static inline BOOL  ImmSetCompositionStringW(HIMC c, DWORD i, const void *a, DWORD al, const void *b, DWORD bl) { (void)c; (void)i; (void)a; (void)al; (void)b; (void)bl; return FALSE; }
static inline DWORD ImmGetCandidateListW(HIMC c, DWORD i, LPCANDIDATELIST l, DWORD len) { (void)c; (void)i; (void)l; (void)len; return 0; }
static inline DWORD ImmGetCandidateListA(HIMC c, DWORD i, LPCANDIDATELIST l, DWORD len) { (void)c; (void)i; (void)l; (void)len; return 0; }
static inline DWORD ImmGetCandidateListCountW(HIMC c, DWORD *n) { (void)c; if (n) *n = 0; return 0; }
static inline DWORD ImmGetCandidateListCountA(HIMC c, DWORD *n) { (void)c; if (n) *n = 0; return 0; }
#define ImmGetCandidateListCount ImmGetCandidateListCountA
static inline BOOL  ImmNotifyIME(HIMC c, DWORD a, DWORD i, DWORD v) { (void)c; (void)a; (void)i; (void)v; return FALSE; }
static inline BOOL  ImmIsIME(HKL k) { (void)k; return FALSE; }
static inline BOOL  ImmGetOpenStatus(HIMC c) { (void)c; return FALSE; }
static inline BOOL  ImmSetOpenStatus(HIMC c, BOOL f) { (void)c; (void)f; return FALSE; }
static inline BOOL  ImmGetConversionStatus(HIMC c, DWORD *cm, DWORD *sm) { (void)c; if (cm) *cm = 0; if (sm) *sm = 0; return FALSE; }
static inline BOOL  ImmSetConversionStatus(HIMC c, DWORD cm, DWORD sm) { (void)c; (void)cm; (void)sm; return FALSE; }
static inline BOOL  ImmSimulateHotKey(HWND w, DWORD id) { (void)w; (void)id; return FALSE; }
static inline UINT  ImmGetVirtualKey(HWND w) { (void)w; return 0; }
static inline HWND  ImmGetDefaultIMEWnd(HWND w) { (void)w; return (HWND)0; }
static inline BOOL  ImmDisableTextFrameService(DWORD id) { (void)id; return TRUE; }
static inline BOOL  ImmDisableIME(DWORD id) { (void)id; return TRUE; }
static inline UINT  ImmGetIMEFileNameA(HKL k, char *buf, UINT len) { (void)k; if (buf && len) buf[0] = 0; return 0; }
static inline UINT  ImmGetDescriptionW(HKL k, wchar_t *buf, UINT len) { (void)k; if (buf && len) buf[0] = 0; return 0; }
static inline UINT  ImmGetDescriptionA(HKL k, char *buf, UINT len) { (void)k; if (buf && len) buf[0] = 0; return 0; }
#define ImmGetDescription ImmGetDescriptionA
static inline DWORD ImmGetProperty(HKL k, DWORD i) { (void)k; (void)i; return 0; }
static inline LPINPUTCONTEXT ImmLockIMC(HIMC c) { (void)c; return (LPINPUTCONTEXT)0; }
static inline BOOL  ImmUnlockIMC(HIMC c) { (void)c; return FALSE; }
static inline void *ImmLockIMCC(HIMCC c) { (void)c; return (void *)0; }
static inline BOOL  ImmUnlockIMCC(HIMCC c) { (void)c; return FALSE; }
static inline BOOL  ImmSetCompositionWindow(HIMC c, LPCOMPOSITIONFORM f) { (void)c; (void)f; return FALSE; }
static inline BOOL  ImmSetCandidateWindow(HIMC c, LPCANDIDATEFORM f) { (void)c; (void)f; return FALSE; }

/* ---- Uniscribe (usp10.h) ------------------------------------------------------------------------ */
typedef void *SCRIPT_STRING_ANALYSIS;
typedef struct tag_SCRIPT_CONTROL {
    DWORD uDefaultLanguage : 16, fContextDigits : 1, fInvertPreBoundDir : 1, fInvertPostBoundDir : 1,
          fLinkStringBefore : 1, fLinkStringAfter : 1, fNeutralOverride : 1, fNumericOverride : 1,
          fLegacyBidiClass : 1, fMergeNeutralItems : 1, fReserved : 7;
} SCRIPT_CONTROL;
typedef struct tag_SCRIPT_STATE {
    WORD uBidiLevel : 5, fOverrideDirection : 1, fInhibitSymSwap : 1, fCharShape : 1, fDigitSubstitute : 1,
         fInhibitLigate : 1, fDisplayZWG : 1, fArabicNumContext : 1, fGcpClusters : 1, fReserved : 1,
         fEngineReserved : 2;
} SCRIPT_STATE;
typedef struct tag_SCRIPT_TABDEF { int cTabStops; int iScale; int *pTabStops; int iTabOrigin; } SCRIPT_TABDEF;
typedef struct tag_SCRIPT_DIGITSUBSTITUTE {
    DWORD NationalDigitLanguage : 16, TraditionalDigitLanguage : 16, DigitSubstitute : 8; DWORD dwReserved;
} SCRIPT_DIGITSUBSTITUTE;
typedef struct tag_SCRIPT_LOGATTR {
    BYTE fSoftBreak : 1, fWhiteSpace : 1, fCharStop : 1, fWordStop : 1, fInvalid : 1, fReserved : 3;
} SCRIPT_LOGATTR;
#define SSA_PASSWORD 0x00000001
#define SSA_TAB      0x00000002
#define SSA_CLIP     0x00000004
#define SSA_FIT      0x00000008
#define SSA_DZWG     0x00000010
#define SSA_FALLBACK 0x00000020
#define SSA_BREAK    0x00000040
#define SSA_GLYPHS   0x00000080
#define SSA_RTL      0x00000100
#define SSA_GCP      0x00000200
#define SSA_HOTKEY   0x00000400
#define SSA_METAFILE 0x00000800
#define SSA_LINK     0x00001000
#define SSA_HIDEHOTKEY 0x00002000
#define SSA_HOTKEYONLY 0x00002400
#define SCRIPT_UNDEFINED 0

/* ---- version resources (winver.h) ---------------------------------------------------------------- */
typedef struct tagVS_FIXEDFILEINFO {
    DWORD dwSignature, dwStrucVersion, dwFileVersionMS, dwFileVersionLS, dwProductVersionMS,
          dwProductVersionLS, dwFileFlagsMask, dwFileFlags, dwFileOS, dwFileType, dwFileSubtype,
          dwFileDateMS, dwFileDateLS;
} VS_FIXEDFILEINFO;
/* no PE version resources: these fail like for a file without one */
static inline DWORD GetFileVersionInfoSizeA(const char *f, DWORD *h) { (void)f; if (h) *h = 0; return 0; }
static inline BOOL  GetFileVersionInfoA(const char *f, DWORD h, DWORD len, void *data) { (void)f; (void)h; (void)len; (void)data; return FALSE; }
static inline BOOL  VerQueryValueA(const void *b, const char *sub, void **buf, UINT *len) { (void)b; (void)sub; if (buf) *buf = 0; if (len) *len = 0; return FALSE; }
#define GetFileVersionInfoSize GetFileVersionInfoSizeA
#define GetFileVersionInfo     GetFileVersionInfoA
#define VerQueryValue          VerQueryValueA

#ifdef __cplusplus
}
#endif

#endif /* LTCOMPAT_WIN32_IME_H */
