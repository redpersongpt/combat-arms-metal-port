/* tools/protocol-check/win32_prelude.h - Windows (Win32/x86, MSVC) base types for the protocol
 * probe (protocol_check.py). Compiled with -target i686-pc-windows-msvc and no system headers:
 * only the types and declarations the game's protocol headers need
 * (Source/src/Shared/{Client_Lobby,Lobby_Client,TypeDefine}.h and
 * GAME/Libs/DoobicClientInterface/Protocol_*.h). Same content as native/game/wire/win32_prelude.h,
 * kept here so the emulator's checker does not depend on the native tree. */
#pragma once
typedef unsigned long DWORD;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef wchar_t WCHAR;
typedef char CHAR;
typedef unsigned int UINT;
typedef int INT;
typedef long LONG;
typedef unsigned long ULONG;
typedef short SHORT;
typedef unsigned short USHORT;
typedef float FLOAT;
typedef __int64 INT64;
typedef unsigned __int64 UINT64;
typedef __int64 LONGLONG;
typedef unsigned __int64 ULONGLONG;
typedef unsigned __int64 DWORD64;
typedef unsigned int UINT32;
typedef int INT32;
typedef unsigned short UINT16;
typedef unsigned char UINT8;
typedef signed char INT8;
typedef short INT16;
typedef unsigned int size_t;
typedef int intptr_t;
typedef unsigned int uintptr_t;
typedef unsigned int uint32;
typedef int int32;
typedef unsigned short uint16;
typedef short int16;
typedef unsigned char uint8;
typedef signed char int8;
typedef unsigned __int64 uint64;
typedef __int64 int64;
typedef DWORD *LPDWORD;
typedef WCHAR *LPWSTR;
typedef const WCHAR *LPCWSTR;
typedef char *LPSTR;
typedef const char *LPCSTR;
typedef void *LPVOID;
typedef void *HANDLE;
typedef struct _FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; } FILETIME;
typedef struct _SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME;
typedef struct _GUID { unsigned long Data1; unsigned short Data2, Data3; unsigned char Data4[8]; } GUID;
#define NULL 0
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
extern "C" {
void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
size_t wcslen(const wchar_t *);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
wchar_t *wcscpy(wchar_t *, const wchar_t *);
wchar_t *wcsncpy(wchar_t *, const wchar_t *, size_t);
int wcscmp(const wchar_t *, const wchar_t *);
int strcmp(const char *, const char *);
int _wcsicmp(const wchar_t *, const wchar_t *);
int _stricmp(const char *, const char *);
wchar_t *lstrcpynW(wchar_t *, const wchar_t *, int);
char *lstrcpynA(char *, const char *, int);
int lstrlenW(const wchar_t *);
int swprintf(wchar_t *, const wchar_t *, ...);
int sprintf(char *, const char *, ...);
}
#define lstrcpyn lstrcpynA
typedef unsigned long DWORD_PTR;
typedef unsigned int UINT_PTR;
typedef int INT_PTR;
typedef long LONG_PTR;
typedef unsigned long ULONG_PTR;
typedef unsigned char UCHAR;
typedef double DOUBLE;
typedef unsigned short WCHAR16;
#define ZeroMemory(p, n) memset((p), 0, (n))
#define CopyMemory(d, s, n) memcpy((d), (s), (n))
#define FillMemory(d, n, v) memset((d), (v), (n))
extern "C" void __stdcall GetLocalTime(SYSTEMTIME *);
extern "C" void __stdcall GetSystemTime(SYSTEMTIME *);
