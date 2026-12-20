/*
 * win32_kernel.h - kernel32 subset on top of pthreads/POSIX: waitable kernel objects (events,
 * mutexes, semaphores, threads), WaitForSingleObject/WaitForMultipleObjects, TLS, modules
 * (dlopen), directories/temp files, FindFirstFile, .ini files, code page conversion, version
 * info and the x87/SSE control word API.
 *
 * Kernel objects are reference-counted heap objects behind HANDLE (never truncated: HANDLE is a
 * pointer). All waitable state is protected by one process-wide mutex/condition variable pair,
 * which keeps WaitForMultipleObjects (wait-all and wait-any) simple and correct; the engine and
 * game wait on these objects at frame rate, not in hot loops. Object names are ignored (every
 * object is private to the process, which is all Combat Arms needs).
 *
 * Included from ltcompat.h; usable from C and C++. Implementation: win32_kernel.cpp.
 */
#ifndef LTCOMPAT_WIN32_KERNEL_H
#define LTCOMPAT_WIN32_KERNEL_H

#include "win32types.h"
#include <errno.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void VOID;
#define VOID VOID

/* ---- waitable objects -------------------------------------------------------------------- */
#define INFINITE            0xFFFFFFFFu
#define WAIT_OBJECT_0       0x00000000u
#define WAIT_ABANDONED      0x00000080u
#define WAIT_ABANDONED_0    0x00000080u
#define WAIT_TIMEOUT        0x00000102u
#define WAIT_FAILED         0xFFFFFFFFu
#define MAXIMUM_WAIT_OBJECTS 64
#define STILL_ACTIVE        259
#define CREATE_SUSPENDED    0x00000004

typedef struct _SECURITY_ATTRIBUTES {
    DWORD nLength;
    void *lpSecurityDescriptor;
    BOOL  bInheritHandle;
} SECURITY_ATTRIBUTES, *PSECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;

HANDLE CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manualReset, BOOL initialState, const char *name);
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manualReset, BOOL initialState, const wchar_t *name);
BOOL   SetEvent(HANDLE h);
BOOL   ResetEvent(HANDLE h);
BOOL   PulseEvent(HANDLE h);
HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL initialOwner, const char *name);
HANDLE CreateMutexW(LPSECURITY_ATTRIBUTES sa, BOOL initialOwner, const wchar_t *name);
/* Named objects are process-private: Open* never finds an existing object. */
HANDLE OpenEventA(DWORD access, BOOL inherit, const char *name);
HANDLE OpenEventW(DWORD access, BOOL inherit, const wchar_t *name);
HANDLE OpenMutexA(DWORD access, BOOL inherit, const char *name);
HANDLE OpenMutexW(DWORD access, BOOL inherit, const wchar_t *name);
#define EVENT_ALL_ACCESS     0x1F0003
#define MUTEX_ALL_ACCESS     0x1F0001
#define SYNCHRONIZE          0x00100000
#define EVENT_MODIFY_STATE   0x0002
BOOL   ReleaseMutex(HANDLE h);
HANDLE CreateSemaphoreA(LPSECURITY_ATTRIBUTES sa, LONG initialCount, LONG maxCount, const char *name);
HANDLE CreateSemaphoreW(LPSECURITY_ATTRIBUTES sa, LONG initialCount, LONG maxCount, const wchar_t *name);
BOOL   ReleaseSemaphore(HANDLE h, LONG releaseCount, LONG *previousCount);
DWORD  WaitForSingleObject(HANDLE h, DWORD ms);
DWORD  WaitForMultipleObjects(DWORD count, const HANDLE *handles, BOOL waitAll, DWORD ms);
DWORD  WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable);
BOOL   CloseHandle(HANDLE h);
BOOL   DuplicateHandle(HANDLE srcProcess, HANDLE src, HANDLE dstProcess, HANDLE *dst,
                       DWORD access, BOOL inherit, DWORD options);
#ifdef UNICODE
#define CreateEvent CreateEventW
#define CreateMutex CreateMutexW
#define CreateSemaphore CreateSemaphoreW
#else
#define CreateEvent CreateEventA
#define CreateMutex CreateMutexA
#define CreateSemaphore CreateSemaphoreA
#endif

/* ---- threads ----------------------------------------------------------------------------- */
typedef DWORD (*LPTHREAD_START_ROUTINE)(void *param);
typedef LPTHREAD_START_ROUTINE PTHREAD_START_ROUTINE;
HANDLE    CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stackSize, LPTHREAD_START_ROUTINE start,
                       void *param, DWORD flags, DWORD *threadId);
uintptr_t _beginthreadex(void *security, unsigned stackSize, unsigned (*start)(void *), void *arg,
                         unsigned flags, unsigned *threadId);
uintptr_t _beginthread(void (*start)(void *), unsigned stackSize, void *arg);
void      _endthreadex(unsigned retval);
void      _endthread(void);
void      ExitThread(DWORD code);
DWORD     ResumeThread(HANDLE h);
DWORD     SuspendThread(HANDLE h);     /* unsupported: returns (DWORD)-1 */
BOOL      TerminateThread(HANDLE h, DWORD code); /* unsupported: returns FALSE */
BOOL      GetExitCodeThread(HANDLE h, DWORD *code);
HANDLE    GetCurrentThread(void);      /* pseudo handle */
HANDLE    GetCurrentProcess(void);     /* pseudo handle */
DWORD     GetThreadId(HANDLE h);
#define THREAD_PRIORITY_IDLE          (-15)
#define THREAD_PRIORITY_LOWEST        (-2)
#define THREAD_PRIORITY_BELOW_NORMAL  (-1)
#define THREAD_PRIORITY_NORMAL        0
#define THREAD_PRIORITY_ABOVE_NORMAL  1
#define THREAD_PRIORITY_HIGHEST       2
#define THREAD_PRIORITY_TIME_CRITICAL 15
BOOL      SetThreadPriority(HANDLE h, int priority);   /* recorded, not applied */
int       GetThreadPriority(HANDLE h);
DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask); /* no-op, returns 1 */
DWORD     SetThreadIdealProcessor(HANDLE h, DWORD proc);
BOOL      SwitchToThread(void);
BOOL      SetPriorityClass(HANDLE h, DWORD cls);
DWORD     GetPriorityClass(HANDLE h);
#define NORMAL_PRIORITY_CLASS   0x20
#define HIGH_PRIORITY_CLASS     0x80
#define IDLE_PRIORITY_CLASS     0x40

/* ---- thread local storage ---------------------------------------------------------------- */
#define TLS_OUT_OF_INDEXES ((DWORD)0xFFFFFFFF)
DWORD TlsAlloc(void);
BOOL  TlsFree(DWORD index);
void *TlsGetValue(DWORD index);
BOOL  TlsSetValue(DWORD index, void *value);

/* ---- modules (dlopen) -------------------------------------------------------------------- */
HMODULE LoadLibraryA(const char *name);
HMODULE LoadLibraryW(const wchar_t *name);
BOOL    FreeLibrary(HMODULE h);
FARPROC GetProcAddress(HMODULE h, const char *name);
HMODULE GetModuleHandleA(const char *name);   /* NULL -> main executable */
DWORD   GetModuleFileNameA(HMODULE h, char *buf, DWORD size); /* NULL -> executable path */
#ifdef UNICODE
#define LoadLibrary LoadLibraryW
#else
#define LoadLibrary LoadLibraryA
#endif
#define GetModuleHandle   GetModuleHandleA
#define GetModuleFileName GetModuleFileNameA

/* ---- directories, files, temp files ------------------------------------------------------ */
DWORD GetCurrentDirectoryA(DWORD size, char *buf);
BOOL  SetCurrentDirectoryA(const char *path);
DWORD GetTempPathA(DWORD size, char *buf);
UINT  GetTempFileNameA(const char *path, const char *prefix, UINT unique, char *out);
BOOL  CopyFileA(const char *src, const char *dst, BOOL failIfExists);
BOOL  MoveFileA(const char *src, const char *dst);
BOOL  RemoveDirectoryA(const char *path);
DWORD GetCurrentDirectoryW(DWORD size, wchar_t *buf);
#define GetCurrentDirectory GetCurrentDirectoryA
#define SetCurrentDirectory SetCurrentDirectoryA
#define GetTempPath         GetTempPathA
#define GetTempFileName     GetTempFileNameA
#define CopyFile            CopyFileA
#define MoveFile            MoveFileA
#define RemoveDirectory     RemoveDirectoryA

typedef struct _WIN32_FIND_DATAA {
    DWORD    dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD    nFileSizeHigh;
    DWORD    nFileSizeLow;
    DWORD    dwReserved0;
    DWORD    dwReserved1;
    char     cFileName[MAX_PATH];
    char     cAlternateFileName[14];
} WIN32_FIND_DATAA, *PWIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;
typedef struct _WIN32_FIND_DATAW {
    DWORD    dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD    nFileSizeHigh;
    DWORD    nFileSizeLow;
    DWORD    dwReserved0;
    DWORD    dwReserved1;
    WCHAR    cFileName[MAX_PATH];
    WCHAR    cAlternateFileName[14];
} WIN32_FIND_DATAW, *PWIN32_FIND_DATAW, *LPWIN32_FIND_DATAW;
HANDLE FindFirstFileA(const char *spec, WIN32_FIND_DATAA *data);
BOOL   FindNextFileA(HANDLE h, WIN32_FIND_DATAA *data);
HANDLE FindFirstFileW(const wchar_t *spec, WIN32_FIND_DATAW *data);
BOOL   FindNextFileW(HANDLE h, WIN32_FIND_DATAW *data);
BOOL   FindClose(HANDLE h);
#ifdef UNICODE
typedef WIN32_FIND_DATAW WIN32_FIND_DATA;
#define FindFirstFile FindFirstFileW
#define FindNextFile  FindNextFileW
#else
typedef WIN32_FIND_DATAA WIN32_FIND_DATA;
#define FindFirstFile FindFirstFileA
#define FindNextFile  FindNextFileA
#endif

/* .ini files (GetPrivateProfile*): case-insensitive sections/keys, ';' comments */
UINT  GetPrivateProfileIntA(const char *section, const char *key, int def, const char *file);
DWORD GetPrivateProfileStringA(const char *section, const char *key, const char *def,
                               char *out, DWORD size, const char *file);
BOOL  WritePrivateProfileStringA(const char *section, const char *key, const char *value,
                                 const char *file);
UINT  GetPrivateProfileIntW(const wchar_t *section, const wchar_t *key, int def, const wchar_t *file);
DWORD GetPrivateProfileStringW(const wchar_t *section, const wchar_t *key, const wchar_t *def,
                               wchar_t *out, DWORD size, const wchar_t *file);
#define GetPrivateProfileInt      GetPrivateProfileIntA
#define GetPrivateProfileString   GetPrivateProfileStringA
#define WritePrivateProfileString WritePrivateProfileStringA

/* ---- code pages ---------------------------------------------------------------------------- */
/* Narrow strings are UTF-8 in the port (see wcrt16.h), so CP_ACP/CP_OEMCP behave as CP_UTF8. */
#define CP_ACP    0
#define CP_OEMCP  1
#define CP_THREAD_ACP 3
#define CP_UTF8   65001
#define MB_PRECOMPOSED       0x01
#define MB_ERR_INVALID_CHARS 0x08
#define WC_NO_BEST_FIT_CHARS 0x400
int MultiByteToWideChar(UINT cp, DWORD flags, const char *src, int srclen, wchar_t *dst, int dstlen);
int WideCharToMultiByte(UINT cp, DWORD flags, const wchar_t *src, int srclen, char *dst, int dstlen,
                        const char *defchar, BOOL *useddef);
UINT GetACP(void);
int  lstrlenA(const char *s);
int  lstrlenW(const wchar_t *s);
#define lstrlen   lstrlenA
#define lstrcpyA  strcpy
#define lstrcpy   strcpy
#define lstrcatA  strcat
#define lstrcat   strcat
#define lstrcmpiA _stricmp
#define lstrcmpi  _stricmp
#define lstrcmpA  strcmp
#define lstrcmp   strcmp
#define wsprintfA sprintf
#define wsprintf  sprintf
/* lstrcpyn copies at most n-1 characters and always terminates (n > 0) */
char    *lstrcpynA(char *d, const char *s, int n);
wchar_t *lstrcpynW(wchar_t *d, const wchar_t *s, int n);
wchar_t *lstrcpyW(wchar_t *d, const wchar_t *s);
wchar_t *lstrcatW(wchar_t *d, const wchar_t *s);
int      lstrcmpW(const wchar_t *a, const wchar_t *b);
int      lstrcmpiW(const wchar_t *a, const wchar_t *b);
#define lstrcpyn  lstrcpynA

/* ---- system / version information ------------------------------------------------------------ */
typedef struct _OSVERSIONINFOA {
    DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
    char  szCSDVersion[128];
} OSVERSIONINFOA, OSVERSIONINFO, *POSVERSIONINFO, *LPOSVERSIONINFO;
typedef struct _OSVERSIONINFOEXA {
    DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
    char  szCSDVersion[128];
    WORD  wServicePackMajor, wServicePackMinor, wSuiteMask;
    BYTE  wProductType, wReserved;
} OSVERSIONINFOEXA, OSVERSIONINFOEX, *POSVERSIONINFOEX, *LPOSVERSIONINFOEX;
#define VER_PLATFORM_WIN32_NT 2
BOOL GetVersionExA(OSVERSIONINFOA *info);   /* reports Windows 7 (6.1), platform NT */
#define GetVersionEx(p) GetVersionExA((OSVERSIONINFOA *)(p))

typedef struct _SYSTEM_INFO {
    WORD      wProcessorArchitecture;
    WORD      wReserved;
    DWORD     dwPageSize;
    void     *lpMinimumApplicationAddress;
    void     *lpMaximumApplicationAddress;
    DWORD_PTR dwActiveProcessorMask;
    DWORD     dwNumberOfProcessors;
    DWORD     dwProcessorType;
    DWORD     dwAllocationGranularity;
    WORD      wProcessorLevel;
    WORD      wProcessorRevision;
} SYSTEM_INFO, *LPSYSTEM_INFO;
void GetSystemInfo(SYSTEM_INFO *info);

typedef struct _MEMORYSTATUS {
    DWORD  dwLength, dwMemoryLoad;
    SIZE_T dwTotalPhys, dwAvailPhys, dwTotalPageFile, dwAvailPageFile, dwTotalVirtual, dwAvailVirtual;
} MEMORYSTATUS, *LPMEMORYSTATUS;
void GlobalMemoryStatus(MEMORYSTATUS *ms);

/* ---- floating point control word ---------------------------------------------------------- */
/* arm64 has no x87 precision control; the precision bits are remembered per thread so code that
 * sets and then verifies _PC_24 is satisfied. Rounding control maps to fesetround(). */
#define _MCW_EM  0x0008001F
#define _MCW_IC  0x00040000
#define _MCW_RC  0x00000300
#define _MCW_PC  0x00030000
#define _RC_NEAR 0x00000000
#define _RC_DOWN 0x00000100
#define _RC_UP   0x00000200
#define _RC_CHOP 0x00000300
#define _PC_24   0x00020000
#define _PC_53   0x00010000
#define _PC_64   0x00000000
#define _EM_INVALID    0x00000010
#define _EM_DENORMAL   0x00080000
#define _EM_ZERODIVIDE 0x00000008
#define _EM_OVERFLOW   0x00000004
#define _EM_UNDERFLOW  0x00000002
#define _EM_INEXACT    0x00000001
unsigned int _controlfp(unsigned int newval, unsigned int mask);
unsigned int _control87(unsigned int newval, unsigned int mask);
errno_t      _controlfp_s(unsigned int *current, unsigned int newval, unsigned int mask);
unsigned int _clearfp(void);
unsigned int _statusfp(void);

#ifdef __cplusplus
}
#endif

#endif /* LTCOMPAT_WIN32_KERNEL_H */
