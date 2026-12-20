/*
 * win32_shell.h - small Windows APIs used by the game modules, reached through the
 * <shellapi.h>, <shlwapi.h>, <iphlpapi.h>/<iptypes.h>, <mstcpip.h>, <mbstring.h>, <rpc.h>,
 * <lmerr.h> shims (compat/include). Included from ltcompat.h.
 *   - ShellExecute(Ex) "open"/"explore" (or no verb) of an http/https URL, or of a local
 *     document/folder given as a path or a file: URL: LaunchServices (LSOpenCFURLRef: default
 *     browser / document's application / Finder), returns a value > 32 like Windows. No program
 *     is ever launched: local targets (file: URLs included, after resolving symlinks) that are
 *     Windows programs, applications or other bundles/packages, Finder aliases, Terminal/
 *     Automator/installer/Java/profile/location files (.command .terminal .tool .workflow .pkg
 *     .jar .mobileconfig .webloc ...) or executables (extension-less, #! script or Mach-O with
 *     an execute bit) fail with SE_ERR_NOASSOC; other schemes and verbs fail too (<= 32);
 *     LTCOMPAT_SHELLEXECUTE_DRYRUN=1 in the environment logs instead of opening (tests; the
 *     checks still run);
 *   - GetAdaptersInfo: one Ethernet adapter with the Mac's hardware MAC: IOKit's primary
 *     interface (IOMACAddress, normally en0) first, since getifaddrs AF_LINK shows
 *     02:00:00:00:00:00 to ordinary processes on current macOS; then getifaddrs; then a fixed
 *     locally administered address (UuidCreateSequential then returns RPC_S_UUID_LOCAL_ONLY).
 *     With the interface's IPv4 address/mask and the default gateway; Next = NULL (the login
 *     code walks the list without checking the return value, so there must always be one);
 *   - UuidCreateSequential: RFC 4122 version 1 (time based), node = the same MAC;
 *   - PathFileExists/PathMatchSpec: real (access(2), fnmatch(3));
 *   - _mbs*: the narrow code page is UTF-8, so these are the byte-string functions;
 *   - UuidCreate: random (RFC 4122 v4).
 */
#ifndef LTCOMPAT_WIN32_SHELL_H
#define LTCOMPAT_WIN32_SHELL_H

#include "win32types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- shellapi.h ------------------------------------------------------------------------------ */
#define SEE_MASK_DEFAULT       0x00000000
#define SEE_MASK_NOCLOSEPROCESS 0x00000040
#define SEE_MASK_INVOKEIDLIST  0x0000000c
#define SEE_MASK_FLAG_NO_UI    0x00000400
typedef struct _SHELLEXECUTEINFOA {
    DWORD cbSize; ULONG fMask; HWND hwnd; const char *lpVerb; const char *lpFile; const char *lpParameters;
    const char *lpDirectory; int nShow; HINSTANCE hInstApp; void *lpIDList; const char *lpClass;
    HKEY hkeyClass; DWORD dwHotKey; union { HANDLE hIcon; HANDLE hMonitor; } DUMMYUNIONNAME; HANDLE hProcess;
} SHELLEXECUTEINFOA, *LPSHELLEXECUTEINFOA;
typedef struct _SHELLEXECUTEINFOW {
    DWORD cbSize; ULONG fMask; HWND hwnd; const wchar_t *lpVerb; const wchar_t *lpFile; const wchar_t *lpParameters;
    const wchar_t *lpDirectory; int nShow; HINSTANCE hInstApp; void *lpIDList; const wchar_t *lpClass;
    HKEY hkeyClass; DWORD dwHotKey; union { HANDLE hIcon; HANDLE hMonitor; } DUMMYUNIONNAME; HANDLE hProcess;
} SHELLEXECUTEINFOW, *LPSHELLEXECUTEINFOW;
typedef SHELLEXECUTEINFOA SHELLEXECUTEINFO;
typedef LPSHELLEXECUTEINFOA LPSHELLEXECUTEINFO;
/* > 32: opened; <= 32: SE_ERR_* (see the file comment) */
HINSTANCE ShellExecuteA(HWND hwnd, const char *op, const char *file, const char *params, const char *dir, int show);
HINSTANCE ShellExecuteW(HWND hwnd, const wchar_t *op, const wchar_t *file, const wchar_t *params, const wchar_t *dir, int show);
BOOL ShellExecuteExA(SHELLEXECUTEINFOA *info);
BOOL ShellExecuteExW(SHELLEXECUTEINFOW *info);
#define ShellExecute   ShellExecuteA
#define ShellExecuteEx ShellExecuteExA
#define SE_ERR_FNF          2
#define SE_ERR_ACCESSDENIED 5
#define SE_ERR_NOASSOC      31

/* ---- shlwapi.h -------------------------------------------------------------------------------- */
BOOL PathFileExistsA(const char *path);
BOOL PathFileExistsW(const wchar_t *path);
BOOL PathMatchSpecA(const char *file, const char *spec);
BOOL PathMatchSpecW(const wchar_t *file, const wchar_t *spec);
#define PathFileExists PathFileExistsA
#define PathMatchSpec  PathMatchSpecA

/* ---- iptypes.h / iphlpapi.h --------------------------------------------------------------------- */
#define MAX_ADAPTER_DESCRIPTION_LENGTH 128
#define MAX_ADAPTER_NAME_LENGTH        256
#define MAX_ADAPTER_ADDRESS_LENGTH     8
#define MIB_IF_TYPE_OTHER     1
#define MIB_IF_TYPE_ETHERNET  6
#define MIB_IF_TYPE_LOOPBACK  24
#ifndef ERROR_NO_DATA
#define ERROR_NO_DATA 232L
#endif
#ifndef ERROR_BUFFER_OVERFLOW
#define ERROR_BUFFER_OVERFLOW 111L
#endif
typedef struct { char String[4 * 4]; } IP_ADDRESS_STRING, *PIP_ADDRESS_STRING, IP_MASK_STRING, *PIP_MASK_STRING;
typedef struct _IP_ADDR_STRING {
    struct _IP_ADDR_STRING *Next; IP_ADDRESS_STRING IpAddress; IP_MASK_STRING IpMask; DWORD Context;
} IP_ADDR_STRING, *PIP_ADDR_STRING;
typedef struct _IP_ADAPTER_INFO {
    struct _IP_ADAPTER_INFO *Next; DWORD ComboIndex;
    char AdapterName[MAX_ADAPTER_NAME_LENGTH + 4]; char Description[MAX_ADAPTER_DESCRIPTION_LENGTH + 4];
    UINT AddressLength; BYTE Address[MAX_ADAPTER_ADDRESS_LENGTH]; DWORD Index; UINT Type; UINT DhcpEnabled;
    PIP_ADDR_STRING CurrentIpAddress; IP_ADDR_STRING IpAddressList; IP_ADDR_STRING GatewayList;
    IP_ADDR_STRING DhcpServer; BOOL HaveWins; IP_ADDR_STRING PrimaryWinsServer; IP_ADDR_STRING SecondaryWinsServer;
    int64_t LeaseObtained; int64_t LeaseExpires;
} IP_ADAPTER_INFO, *PIP_ADAPTER_INFO;
#ifndef ERROR_INVALID_PARAMETER
#define ERROR_INVALID_PARAMETER 87L
#endif
DWORD GetAdaptersInfo(PIP_ADAPTER_INFO info, ULONG *len);

/* ---- mstcpip.h ------------------------------------------------------------------------------------ */
struct tcp_keepalive { ULONG onoff; ULONG keepalivetime; ULONG keepaliveinterval; };
#define SIO_KEEPALIVE_VALS 0x98000004u

/* ---- mbstring.h (narrow code page = UTF-8: byte semantics) ------------------------------------- */
size_t _mbstrlen(const char *s);
unsigned char *_mbsncpy(unsigned char *d, const unsigned char *s, size_t n);
/* _mbsicmp: crt_compat.h */

/* ---- rpc.h: UUIDs ----------------------------------------------------------------------------------- */
typedef GUID UUID;
#define RPC_S_OK 0
#define RPC_S_UUID_LOCAL_ONLY 1824L   /* UuidCreateSequential without a network card */
typedef long RPC_STATUS;
RPC_STATUS UuidCreate(UUID *uuid);
RPC_STATUS UuidCreateSequential(UUID *uuid);

/* ---- oleauto.h: OLE automation dates (days since 1899-12-30, fraction = time of day) --------- */
INT SystemTimeToVariantTime(const SYSTEMTIME *st, double *vt);
INT VariantTimeToSystemTime(double vt, SYSTEMTIME *st);

/* ---- CompareString (winnls.h): ordinal compare, NORM_IGNORECASE folds ASCII/Latin case ------- */
#define NORM_IGNORECASE     0x00000001
#define NORM_IGNORENONSPACE 0x00000002
#define NORM_IGNORESYMBOLS  0x00000004
#define NORM_IGNOREWIDTH    0x00020000
#define NORM_IGNOREKANATYPE 0x00010000
#define SORT_STRINGSORT     0x00001000
#define CSTR_LESS_THAN    1
#define CSTR_EQUAL        2
#define CSTR_GREATER_THAN 3
int CompareStringA(DWORD lcid, DWORD flags, const char *a, int na, const char *b, int nb);
int CompareStringW(DWORD lcid, DWORD flags, const wchar_t *a, int na, const wchar_t *b, int nb);
#define CompareString CompareStringA

/* ---- registry: there is none; opening a key fails like a missing key ---------------------------- */
#define HKEY_CLASSES_ROOT   ((HKEY)(uintptr_t)0x80000000u)
#define HKEY_CURRENT_USER   ((HKEY)(uintptr_t)0x80000001u)
#define HKEY_LOCAL_MACHINE  ((HKEY)(uintptr_t)0x80000002u)
#define HKEY_USERS          ((HKEY)(uintptr_t)0x80000003u)
typedef DWORD REGSAM;
typedef HKEY *PHKEY;
#define KEY_QUERY_VALUE 0x0001
#define KEY_SET_VALUE   0x0002
#define KEY_READ        0x20019
#define KEY_WRITE       0x20006
#define KEY_ALL_ACCESS  0xF003F
#define KEY_WOW64_64KEY 0x0100
#define REG_NONE      0
#define REG_SZ        1
#define REG_EXPAND_SZ 2
#define REG_BINARY    3
#define REG_DWORD     4
#define REG_OPTION_NON_VOLATILE 0
#ifndef ERROR_FILE_NOT_FOUND
#define ERROR_FILE_NOT_FOUND 2L
#endif
static inline LONG RegOpenKeyExA(HKEY k, const char *sub, DWORD o, REGSAM sam, PHKEY out) { (void)k; (void)sub; (void)o; (void)sam; if (out) *out = 0; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegOpenKeyExW(HKEY k, const wchar_t *sub, DWORD o, REGSAM sam, PHKEY out) { (void)k; (void)sub; (void)o; (void)sam; if (out) *out = 0; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegOpenKeyA(HKEY k, const char *sub, PHKEY out) { return RegOpenKeyExA(k, sub, 0, KEY_READ, out); }
static inline LONG RegCreateKeyExA(HKEY k, const char *sub, DWORD r, char *cls, DWORD o, REGSAM sam, void *sa, PHKEY out, DWORD *disp) { (void)k; (void)sub; (void)r; (void)cls; (void)o; (void)sam; (void)sa; (void)disp; if (out) *out = 0; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegQueryValueExA(HKEY k, const char *name, DWORD *r, DWORD *type, BYTE *data, DWORD *len) { (void)k; (void)name; (void)r; (void)type; (void)data; (void)len; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegQueryValueExW(HKEY k, const wchar_t *name, DWORD *r, DWORD *type, BYTE *data, DWORD *len) { (void)k; (void)name; (void)r; (void)type; (void)data; (void)len; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegSetValueExA(HKEY k, const char *name, DWORD r, DWORD type, const BYTE *data, DWORD len) { (void)k; (void)name; (void)r; (void)type; (void)data; (void)len; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegCloseKey(HKEY k) { (void)k; return 0; }
#define RegOpenKeyEx    RegOpenKeyExA
#define RegOpenKey      RegOpenKeyA
#define RegCreateKeyEx  RegCreateKeyExA
#define RegQueryValueEx RegQueryValueExA
#define RegSetValueEx   RegSetValueExA

/* ---- misc kernel32 / user32 used by the game (stubs) ---------------------------------------------- */
#define strtok_s strtok_r                       /* same argument order */
#define wcstok_s ltcompat_wcstok_s
wchar_t *ltcompat_wcstok_s(wchar_t *s, const wchar_t *delim, wchar_t **ctx);
static inline DWORD GetVersion(void) { return 0x1DB10106u; }   /* Windows 7 SP1 (6.1.7601) */
#define KEYEVENTF_EXTENDEDKEY 0x0001
#define KEYEVENTF_KEYUP       0x0002
static inline void keybd_event(BYTE vk, BYTE scan, DWORD flags, ULONG_PTR extra) { (void)vk; (void)scan; (void)flags; (void)extra; }
int LoadStringW(HINSTANCE m, UINT id, wchar_t *buf, int max);
static inline HWND GetDesktopWindow(void) { return (HWND)0; }
static inline HWND FindWindowA(const char *cls, const char *name) { (void)cls; (void)name; return (HWND)0; }
static inline HWND FindWindowW(const wchar_t *cls, const wchar_t *name) { (void)cls; (void)name; return (HWND)0; }
#define FindWindow FindWindowA
static inline int GetWindowTextA(HWND w, char *buf, int n) { (void)w; if (buf && n > 0) buf[0] = 0; return 0; }
static inline int GetWindowTextW(HWND w, wchar_t *buf, int n) { (void)w; if (buf && n > 0) buf[0] = 0; return 0; }
#define GetWindowText GetWindowTextA
#define DRIVE_UNKNOWN     0
#define DRIVE_NO_ROOT_DIR 1
#define DRIVE_REMOVABLE   2
#define DRIVE_FIXED       3
#define DRIVE_REMOTE      4
#define DRIVE_CDROM       5
#define DRIVE_RAMDISK     6
static inline UINT GetDriveTypeA(const char *root) { (void)root; return DRIVE_FIXED; }
#define GetDriveType GetDriveTypeA
#define SEM_FAILCRITICALERRORS     0x0001
#define SEM_NOGPFAULTERRORBOX      0x0002
#define SEM_NOALIGNMENTFAULTEXCEPT 0x0004
#define SEM_NOOPENFILEERRORBOX     0x8000
static inline UINT SetErrorMode(UINT mode) { (void)mode; return 0; }
#define MB_ABORTRETRYIGNORE 0x02
#define MB_YESNOCANCEL      0x03
#define MB_RETRYCANCEL      0x05
#define IDABORT  3
#define IDRETRY  4
#define IDIGNORE 5
#ifndef SW_MAXIMIZE
#define SW_MAXIMIZE 3
#endif
#define SW_MINIMIZE 6
#define SW_RESTORE  9
static inline BOOL IsDBCSLeadByteEx(UINT cp, BYTE c) { (void)cp; (void)c; return FALSE; }   /* ACP is UTF-8 */
static inline BOOL IsDBCSLeadByte(BYTE c) { (void)c; return FALSE; }
int GetDateFormatW(DWORD locale, DWORD flags, const SYSTEMTIME *st, const wchar_t *fmt, wchar_t *buf, int n);
int GetTimeFormatW(DWORD locale, DWORD flags, const SYSTEMTIME *st, const wchar_t *fmt, wchar_t *buf, int n);
BOOL WritePrivateProfileStringW(const wchar_t *section, const wchar_t *key, const wchar_t *value, const wchar_t *file);
BOOL PostMessageW(HWND wnd, UINT msg, WPARAM w, LPARAM l);
/* OpenFile (16-bit era API): only OF_EXIST is supported */
typedef int HFILE;
#define HFILE_ERROR ((HFILE)-1)
#define OFS_MAXPATHNAME 128
typedef struct _OFSTRUCT { BYTE cBytes; BYTE fFixedDisk; WORD nErrCode; WORD Reserved1; WORD Reserved2; char szPathName[OFS_MAXPATHNAME]; } OFSTRUCT, *LPOFSTRUCT;
#define OF_READ   0x0000
#define OF_EXIST  0x4000
HFILE OpenFile(const char *name, LPOFSTRUCT of, UINT style);

/* ---- crtdbg.h report hooks (never called: there are no CRT debug reports) --------------------------- */
#define _CRT_WARN   0
#define _CRT_ERROR  1
#define _CRT_ASSERT 2
typedef int (*_CRT_REPORT_HOOK)(int reportType, char *message, int *returnValue);
static inline _CRT_REPORT_HOOK _CrtSetReportHook(_CRT_REPORT_HOOK h) { (void)h; return (_CRT_REPORT_HOOK)0; }
static inline int _CrtSetReportMode(int type, int mode) { (void)type; (void)mode; return 0; }
static inline int _CrtSetDbgFlag(int f) { (void)f; return 0; }
#define _CRTDBG_MODE_DEBUG 0x2
#define _CRTDBG_MODE_WNDW  0x4
#define _CRTDBG_REPORT_FLAG -1

/* ---- MSVC CRT crash-handler setup: accepted, nothing is installed --------------------------------- */
typedef void (*_purecall_handler)(void);
typedef void (*_invalid_parameter_handler)(const wchar_t *, const wchar_t *, const wchar_t *, unsigned int, uintptr_t);
typedef int (*_PNH)(size_t);
static inline _purecall_handler _set_purecall_handler(_purecall_handler h) { (void)h; return (_purecall_handler)0; }
static inline _invalid_parameter_handler _set_invalid_parameter_handler(_invalid_parameter_handler h) { (void)h; return (_invalid_parameter_handler)0; }
static inline _PNH _set_new_handler(_PNH h) { (void)h; return (_PNH)0; }
static inline int _set_new_mode(int m) { (void)m; return 0; }
#define _WRITE_ABORT_MSG  0x1
#define _CALL_REPORTFAULT 0x2
static inline unsigned int _set_abort_behavior(unsigned int f, unsigned int m) { (void)f; (void)m; return 0; }

/* ---- timers / power notifications (user32) --------------------------------------------------------- */
#ifndef WM_POWERBROADCAST
#define WM_POWERBROADCAST 0x0218
#endif
#define PBT_APMQUERYSUSPEND 0x0000
#define PBT_APMSUSPEND      0x0004
#define PBT_APMRESUMESUSPEND 0x0007
#define BROADCAST_QUERY_DENY 0x424D5144
#define RT_HTML MAKEINTRESOURCE(23)
/* (SetTimer/KillTimer/TIMERPROC: win32_user.h, WM_TIMER from the user32 backend) */

/* ---- more kernel32/user32 bits used by the game ---------------------------------------------------- */
#ifndef MAKE_HRESULT
#define MAKE_HRESULT(sev, fac, code) ((HRESULT)(((uint32_t)(sev) << 31) | ((uint32_t)(fac) << 16) | ((uint32_t)(code))))
#endif
#define mmioFOURCC(a, b, c, d) ((DWORD)(BYTE)(a) | ((DWORD)(BYTE)(b) << 8) | ((DWORD)(BYTE)(c) << 16) | ((DWORD)(BYTE)(d) << 24))
#ifndef MAKEFOURCC
#define MAKEFOURCC(a, b, c, d) mmioFOURCC(a, b, c, d)
#endif
#define VER_PLATFORM_WIN32s        0
#define VER_PLATFORM_WIN32_WINDOWS 1
/* the "system directory" is where system DLLs live: none of them exist here */
UINT GetSystemDirectoryA(char *buf, UINT n);
UINT GetSystemDirectoryW(wchar_t *buf, UINT n);
#define GetSystemDirectory GetSystemDirectoryA
DWORD GetPrivateProfileSectionNamesA(char *buf, DWORD n, const char *file);
DWORD GetPrivateProfileSectionNamesW(wchar_t *buf, DWORD n, const wchar_t *file);
/* wsprintf: MSVC wide printf semantics (%s = wchar_t*), 1024-character limit like user32 */
int wsprintfW(wchar_t *buf, const wchar_t *fmt, ...);
#ifdef __cplusplus   /* (wide functions are C++-only, see wcrt16.h) */
static inline wchar_t *StrCatW(wchar_t *d, const wchar_t *s) { return wcscat(d, s); }
#endif
DWORD FormatMessageW(DWORD flags, const void *source, DWORD msgId, DWORD langId, wchar_t *buf, DWORD size, va_list *args);
/* clipboard: no clipboard access yet (the Cocoa phase can map it to NSPasteboard) */
/*   -> done: OpenClipboard..SetClipboardData and CF_* are in win32_user.h (NSPasteboard backend) */
/* processes: the game launches nothing (uploaders, browsers): CreateProcess fails */
typedef struct _PROCESS_INFORMATION { HANDLE hProcess; HANDLE hThread; DWORD dwProcessId; DWORD dwThreadId; } PROCESS_INFORMATION, *LPPROCESS_INFORMATION;
typedef struct _STARTUPINFOA {
    DWORD cb; char *lpReserved; char *lpDesktop; char *lpTitle; DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars,
          dwYCountChars, dwFillAttribute, dwFlags; WORD wShowWindow, cbReserved2; BYTE *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOA, STARTUPINFO, *LPSTARTUPINFOA, *LPSTARTUPINFO;
#define STARTF_USESHOWWINDOW 0x00000001
#define STARTF_USESTDHANDLES 0x00000100
#define CREATE_NO_WINDOW     0x08000000
static inline BOOL CreateProcessA(const char *app, char *cmd, void *pa, void *ta, BOOL inherit, DWORD flags, void *env,
                                  const char *dir, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{ (void)app; (void)cmd; (void)pa; (void)ta; (void)inherit; (void)flags; (void)env; (void)dir; (void)si; (void)pi; return FALSE; }
#define CreateProcess CreateProcessA

/* ---- window styles / text / misc CRT names ------------------------------------------------------------ */
#ifndef WS_CHILD
#define WS_CHILD        0x40000000L
#endif
#define WS_CLIPSIBLINGS 0x04000000L
#define WS_CLIPCHILDREN 0x02000000L
#define WS_DISABLED     0x08000000L
#define WS_BORDER       0x00800000L
#define WS_TILED        WS_OVERLAPPED
#define WS_EX_TOPMOST   0x00000008L
#define WS_EX_TOOLWINDOW 0x00000080L
#define WS_EX_APPWINDOW  0x00040000L
#define MK_LBUTTON  0x0001
#define MK_RBUTTON  0x0002
#define MK_SHIFT    0x0004
#define MK_CONTROL  0x0008
#define MK_MBUTTON  0x0010
BOOL SetWindowTextW(HWND wnd, const wchar_t *text);
#define wcslwr _wcslwr
#define wcsupr _wcsupr
#define vsnprintf_s(buf, size, count, fmt, ap) _vsnprintf_s((buf), (size), (count), (fmt), (ap))
int wprintf_s(const wchar_t *fmt, ...);

/* swscanf_s for formats with numeric conversions only (%d %u %x %f %ld %lu ...): the input and the
 * format are converted to UTF-8 and parsed with vsscanf. String conversions (%s %c %[) are not
 * supported (returns -1); libSystem's swscanf assumes a 4-byte wchar_t. */
int swscanf_s(const wchar_t *input, const wchar_t *fmt, ...);

#ifndef GENERIC_ALL
#define GENERIC_ALL     0x10000000u
#define GENERIC_EXECUTE 0x20000000u
#endif
#ifndef WHEEL_DELTA
#define WHEEL_DELTA 120
#define GET_WHEEL_DELTA_WPARAM(w) ((short)HIWORD(w))
#endif

/* ---- system / disk information (HardwareInfoMgr; the HWID report uses fixed values, decision 6) ----- */
#define PROCESSOR_INTEL_386     386
#define PROCESSOR_INTEL_486     486
#define PROCESSOR_INTEL_PENTIUM 586
#define PROCESSOR_ARM           2577
#ifndef MAXDWORD
#define MAXDWORD 0xffffffffu
#endif
UINT GetWindowsDirectoryA(char *buf, UINT n);
#define GetWindowsDirectory GetWindowsDirectoryA
static inline BOOL GetVolumeInformationA(const char *root, char *name, DWORD nName, DWORD *serial, DWORD *maxComp,
                                         DWORD *flags, char *fs, DWORD nFs)
{
    (void)root;
    if (name && nName) name[0] = 0;
    if (serial) *serial = 0x0CA0F00Du;   /* fixed volume serial */
    if (maxComp) *maxComp = 255;
    if (flags) *flags = 0;
    if (fs && nFs > 4) { fs[0] = 'A'; fs[1] = 'P'; fs[2] = 'F'; fs[3] = 'S'; fs[4] = 0; }
    return TRUE;
}
#define GetVolumeInformation GetVolumeInformationA
BOOL GetDiskFreeSpaceExA(const char *dir, ULARGE_INTEGER *avail, ULARGE_INTEGER *total, ULARGE_INTEGER *free_);
#define GetDiskFreeSpaceEx GetDiskFreeSpaceExA
#define ENUM_CURRENT_SETTINGS  ((DWORD)-1)
#define ENUM_REGISTRY_SETTINGS ((DWORD)-2)

/* ---- display modes: the desktop mode is reported as the main display's size (CoreGraphics) ------------ */
typedef struct _devicemodeA {
    char  dmDeviceName[32];
    WORD  dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
    DWORD dmFields;
    short dmOrientation, dmPaperSize, dmPaperLength, dmPaperWidth, dmScale, dmCopies, dmDefaultSource, dmPrintQuality;
    short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
    char  dmFormName[32];
    WORD  dmLogPixels;
    DWORD dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
} DEVMODEA, DEVMODE, *LPDEVMODEA, *LPDEVMODE;
#define DM_BITSPERPEL       0x00040000L
#define DM_PELSWIDTH        0x00080000L
#define DM_PELSHEIGHT       0x00100000L
#define DM_DISPLAYFREQUENCY 0x00400000L
BOOL EnumDisplaySettingsA(const char *device, DWORD mode, DEVMODEA *dm);
#define EnumDisplaySettings EnumDisplaySettingsA
static inline HRESULT CoCreateGuid(GUID *g) { return UuidCreate(g) == RPC_S_OK ? S_OK : E_FAIL; }

/* ---- wide variants of kernel32/user32 entry points that only have an A version so far --------------- */
typedef struct _OSVERSIONINFOW {
    DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
    wchar_t szCSDVersion[128];
} OSVERSIONINFOW, *POSVERSIONINFOW, *LPOSVERSIONINFOW;
BOOL GetVersionExW(OSVERSIONINFOW *info);
#define PeekMessageW     PeekMessageA      /* MSG carries no text */
#define GetMessageW      GetMessageA
#define DispatchMessageW DispatchMessageA
#ifndef ADDR_ANY
#define ADDR_ANY INADDR_ANY
#endif

/* ---- lmerr.h ------------------------------------------------------------------------------------------ */
#define NERR_BASE    2100
#define MAX_NERR     (NERR_BASE + 899)

#ifdef __cplusplus
}
#endif

#endif /* LTCOMPAT_WIN32_SHELL_H */
