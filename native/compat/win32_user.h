/*
 * win32_user.h - user32/gdi32/winmm *declarations* (types, constants) plus the small part of
 * kernel32 that deals with file handles, virtual memory, heaps and resources.
 *
 * Windowing, GDI and input functions are stubs (no window system behind them): they fail or do
 * nothing, so code paths that only *query* the window degrade gracefully. When the executable
 * defines a user32 backend (win32_backend.h: the native client's Cocoa layer) the user32 part -
 * windows, messages, timers, key state, cursor, clipboard, keyboard layout - forwards to it.
 * File handles (CreateFile/ReadFile/...) and VirtualAlloc are real (POSIX fds / mmap).
 *
 * Included from ltcompat.h; usable from C and C++. Implementation: win32_user.cpp.
 */
#ifndef LTCOMPAT_WIN32_USER_H
#define LTCOMPAT_WIN32_USER_H

#include "win32types.h"
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================================== */
/* kernel32: file handles                                                                     */
/* ========================================================================================== */
#define GENERIC_READ          0x80000000u
#define GENERIC_WRITE         0x40000000u
#define FILE_SHARE_READ       0x00000001
#define FILE_SHARE_WRITE      0x00000002
#define FILE_SHARE_DELETE     0x00000004
#define CREATE_NEW            1
#define CREATE_ALWAYS         2
#define OPEN_EXISTING         3
#define OPEN_ALWAYS           4
#define TRUNCATE_EXISTING     5
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000
#define FILE_FLAG_RANDOM_ACCESS   0x10000000
#define FILE_FLAG_WRITE_THROUGH   0x80000000u
#define FILE_BEGIN            0
#define FILE_CURRENT          1
#define FILE_END              2
#define INVALID_FILE_SIZE     ((DWORD)0xFFFFFFFF)
#define INVALID_SET_FILE_POINTER ((DWORD)-1)
typedef struct _OVERLAPPED OVERLAPPED, *LPOVERLAPPED;

HANDLE CreateFileA(const char *name, DWORD access, DWORD share, void *sa, DWORD disposition,
                   DWORD flags, HANDLE templ);
HANDLE CreateFileW(const wchar_t *name, DWORD access, DWORD share, void *sa, DWORD disposition,
                   DWORD flags, HANDLE templ);
BOOL   ReadFile(HANDLE h, void *buf, DWORD n, DWORD *read, LPOVERLAPPED ov);
BOOL   WriteFile(HANDLE h, const void *buf, DWORD n, DWORD *written, LPOVERLAPPED ov);
DWORD  GetFileSize(HANDLE h, DWORD *high);
BOOL   GetFileSizeEx(HANDLE h, LARGE_INTEGER *size);
DWORD  SetFilePointer(HANDLE h, LONG dist, LONG *high, DWORD method);
BOOL   SetFilePointerEx(HANDLE h, LARGE_INTEGER dist, LARGE_INTEGER *newpos, DWORD method);
BOOL   SetEndOfFile(HANDLE h);
BOOL   FlushFileBuffers(HANDLE h);
BOOL   GetFileTime(HANDLE h, FILETIME *create, FILETIME *access, FILETIME *write);
#ifdef UNICODE
#define CreateFile CreateFileW
#else
#define CreateFile CreateFileA
#endif

#define STD_INPUT_HANDLE  ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE  ((DWORD)-12)
HANDLE GetStdHandle(DWORD which);
BOOL   WriteConsoleA(HANDLE h, const void *buf, DWORD n, DWORD *written, void *reserved);
BOOL   WriteConsoleW(HANDLE h, const void *buf, DWORD n, DWORD *written, void *reserved);
#define WriteConsole WriteConsoleA

/* file mappings: not supported (CreateFileMapping fails; callers fall back) */
#define FILE_MAP_COPY       0x0001
#define FILE_MAP_WRITE      0x0002
#define FILE_MAP_READ       0x0004
#define FILE_MAP_ALL_ACCESS 0x000F001F
HANDLE CreateFileMappingA(HANDLE file, void *sa, DWORD protect, DWORD sizeHigh, DWORD sizeLow, const char *name);
HANDLE CreateFileMappingW(HANDLE file, void *sa, DWORD protect, DWORD sizeHigh, DWORD sizeLow, const wchar_t *name);
HANDLE OpenFileMappingA(DWORD access, BOOL inherit, const char *name);
HANDLE OpenFileMappingW(DWORD access, BOOL inherit, const wchar_t *name);
void  *MapViewOfFile(HANDLE mapping, DWORD access, DWORD offHigh, DWORD offLow, SIZE_T n);
BOOL   UnmapViewOfFile(const void *p);
#define CreateFileMapping CreateFileMappingA
#define OpenFileMapping   OpenFileMappingA

typedef enum _GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard, GetFileExMaxInfoLevel } GET_FILEEX_INFO_LEVELS;
typedef struct _WIN32_FILE_ATTRIBUTE_DATA {
    DWORD    dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD    nFileSizeHigh;
    DWORD    nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA, *LPWIN32_FILE_ATTRIBUTE_DATA;
BOOL GetFileAttributesExA(const char *name, GET_FILEEX_INFO_LEVELS level, void *info);
BOOL GetFileAttributesExW(const wchar_t *name, GET_FILEEX_INFO_LEVELS level, void *info);
DWORD GetFileAttributesW(const wchar_t *name);
BOOL CreateDirectoryW(const wchar_t *path, void *secattr);
BOOL DeleteFileW(const wchar_t *path);
#define GetFileAttributesEx GetFileAttributesExA
BOOL FileTimeToSystemTime(const FILETIME *ft, SYSTEMTIME *st);
BOOL SystemTimeToFileTime(const SYSTEMTIME *st, FILETIME *ft);
BOOL FileTimeToLocalFileTime(const FILETIME *ft, FILETIME *local);
void GetSystemTimeAsFileTime(FILETIME *ft);
LONG CompareFileTime(const FILETIME *a, const FILETIME *b);

/* ========================================================================================== */
/* kernel32: memory                                                                           */
/* ========================================================================================== */
#define MEM_COMMIT            0x00001000
#define MEM_RESERVE           0x00002000
#define MEM_DECOMMIT          0x00004000
#define MEM_RELEASE           0x00008000
#define MEM_RESET             0x00080000
#define PAGE_NOACCESS         0x01
#define PAGE_READONLY         0x02
#define PAGE_READWRITE        0x04
#define PAGE_EXECUTE          0x10
#define PAGE_EXECUTE_READ     0x20
#define PAGE_EXECUTE_READWRITE 0x40
void *VirtualAlloc(void *addr, SIZE_T size, DWORD type, DWORD protect);
BOOL  VirtualFree(void *addr, SIZE_T size, DWORD type);
BOOL  VirtualProtect(void *addr, SIZE_T size, DWORD protect, DWORD *old);

#define HEAP_ZERO_MEMORY      0x00000008
#define HEAP_NO_SERIALIZE     0x00000001
HANDLE GetProcessHeap(void);
HANDLE HeapCreate(DWORD options, SIZE_T initial, SIZE_T max);
BOOL   HeapDestroy(HANDLE heap);
void  *HeapAlloc(HANDLE heap, DWORD flags, SIZE_T size);
void  *HeapReAlloc(HANDLE heap, DWORD flags, void *p, SIZE_T size);
BOOL   HeapFree(HANDLE heap, DWORD flags, void *p);
SIZE_T HeapSize(HANDLE heap, DWORD flags, const void *p);
SIZE_T HeapCompact(HANDLE heap, DWORD flags);

#define LMEM_FIXED    0x0000
#define LMEM_ZEROINIT 0x0040
#define LPTR          (LMEM_FIXED | LMEM_ZEROINIT)
#define GMEM_FIXED    0x0000
#define GMEM_MOVEABLE 0x0002
#define GMEM_ZEROINIT 0x0040
#define GPTR          (GMEM_FIXED | GMEM_ZEROINIT)
HLOCAL  LocalAlloc(UINT flags, SIZE_T size);
HLOCAL  LocalFree(HLOCAL p);
HGLOBAL GlobalAlloc(UINT flags, SIZE_T size);
HGLOBAL GlobalFree(HGLOBAL p);
void   *GlobalLock(HGLOBAL p);
BOOL    GlobalUnlock(HGLOBAL p);

/* _malloca/_freea (always heap here) */
#define _malloca(n) malloc(n)
#define _freea(p)   free(p)

/* ========================================================================================== */
/* kernel32: process, errors, resources, exceptions                                           */
/* ========================================================================================== */
DWORD GetProcessId(HANDLE process);
int   MulDiv(int number, int numerator, int denominator);
/* GetDateFormat/GetTimeFormat: only the default formats (fmt == NULL) and explicit picture
 * strings with d/M/y/H/h/m/s/t elements are supported. */
int   GetDateFormatA(DWORD locale, DWORD flags, const SYSTEMTIME *st, const char *fmt, char *buf, int n);
int   GetTimeFormatA(DWORD locale, DWORD flags, const SYSTEMTIME *st, const char *fmt, char *buf, int n);
#define GetDateFormat GetDateFormatA
#define GetTimeFormat GetTimeFormatA
#define DATE_SHORTDATE 0x1
#define DATE_LONGDATE  0x2
#define TIME_NOSECONDS 0x2
#define TIME_FORCE24HOURFORMAT 0x8
BOOL  IsDebuggerPresent(void);

#define FORMAT_MESSAGE_ALLOCATE_BUFFER 0x00000100
#define FORMAT_MESSAGE_IGNORE_INSERTS  0x00000200
#define FORMAT_MESSAGE_FROM_STRING     0x00000400
#define FORMAT_MESSAGE_FROM_HMODULE    0x00000800
#define FORMAT_MESSAGE_FROM_SYSTEM     0x00001000
#define FORMAT_MESSAGE_ARGUMENT_ARRAY  0x00002000
#define LANG_NEUTRAL    0x00
#define LANG_ENGLISH    0x09
#define SUBLANG_DEFAULT 0x01
#define SUBLANG_NEUTRAL 0x00
#define MAKELANGID(p, s) ((((WORD)(s)) << 10) | (WORD)(p))
#define LOCALE_SYSTEM_DEFAULT 0x0800
#define LOCALE_USER_DEFAULT   0x0400
/* FORMAT_MESSAGE_FROM_STRING with %1..%9 inserts (from a va_list, or an array of DWORD_PTR),
 * FROM_SYSTEM -> strerror-like text. Returns the number of chars written. */
DWORD FormatMessageA(DWORD flags, const void *source, DWORD msgId, DWORD langId, char *buf,
                     DWORD size, va_list *args);
#define FormatMessage FormatMessageA

typedef struct HRSRC__ *HRSRC;
#define MAKEINTRESOURCEA(i) ((char *)(uintptr_t)(WORD)(i))
#define MAKEINTRESOURCE MAKEINTRESOURCEA
#define RT_RCDATA       MAKEINTRESOURCE(10)
#define RT_STRING       MAKEINTRESOURCE(6)
#define RT_VERSION      MAKEINTRESOURCE(16)
/* there are no PE resources: these always fail */
HRSRC   FindResourceA(HMODULE m, const char *name, const char *type);
HGLOBAL LoadResource(HMODULE m, HRSRC r);
void   *LockResource(HGLOBAL r);
DWORD   SizeofResource(HMODULE m, HRSRC r);
int     LoadStringA(HINSTANCE m, UINT id, char *buf, int max);
#define FindResource FindResourceA
#define LoadString   LoadStringA

#define EXCEPTION_EXECUTE_HANDLER     1
#define EXCEPTION_CONTINUE_SEARCH     0
#define EXCEPTION_CONTINUE_EXECUTION (-1)
#define EXCEPTION_NONCONTINUABLE      0x1
typedef struct _EXCEPTION_RECORD {
    DWORD ExceptionCode, ExceptionFlags;
    struct _EXCEPTION_RECORD *ExceptionRecord;
    void *ExceptionAddress;
    DWORD NumberParameters;
    ULONG_PTR ExceptionInformation[15];
} EXCEPTION_RECORD, *PEXCEPTION_RECORD;
typedef struct _CONTEXT CONTEXT, *PCONTEXT;
typedef struct _EXCEPTION_POINTERS {
    PEXCEPTION_RECORD ExceptionRecord;
    PCONTEXT ContextRecord;
} EXCEPTION_POINTERS, *PEXCEPTION_POINTERS, *LPEXCEPTION_POINTERS;
/* Raises SIGTRAP-style abort with a message (SEH is not available). */
void RaiseException(DWORD code, DWORD flags, DWORD nargs, const ULONG_PTR *args);

/* ========================================================================================== */
/* user32: windows, messages, timers, input, clipboard (stubs or the backend)                 */
/* ========================================================================================== */
typedef struct tagMSG {
    HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt;
} MSG, *PMSG, *LPMSG;
typedef LRESULT (*WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef struct tagPAINTSTRUCT { HDC hdc; BOOL fErase; RECT rcPaint; BOOL fRestore; BOOL fIncUpdate; BYTE rgbReserved[32]; } PAINTSTRUCT;

#define WM_NULL         0x0000
#define WM_CREATE       0x0001
#define WM_DESTROY      0x0002
#define WM_MOVE         0x0003
#define WM_SIZE         0x0005
#define WM_ACTIVATE     0x0006
#define WM_SETFOCUS     0x0007
#define WM_KILLFOCUS    0x0008
#define WM_PAINT        0x000F
#define WM_CLOSE        0x0010
#define WM_QUIT         0x0012
#define WM_ACTIVATEAPP  0x001C
#define WM_SETCURSOR    0x0020
#define WM_NCDESTROY    0x0082
#define WM_KEYDOWN      0x0100
#define WM_KEYUP        0x0101
#define WM_CHAR         0x0102
#define WM_SYSKEYDOWN   0x0104
#define WM_SYSKEYUP     0x0105
#define WM_SYSCHAR      0x0106
#define WM_IME_STARTCOMPOSITION 0x010D
#define WM_IME_ENDCOMPOSITION   0x010E
#define WM_IME_COMPOSITION      0x010F
#define WM_COMMAND      0x0111
#define WM_SYSCOMMAND   0x0112
#define WM_TIMER        0x0113
#define WM_MOUSEMOVE    0x0200
#define WM_LBUTTONDOWN  0x0201
#define WM_LBUTTONUP    0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN  0x0204
#define WM_RBUTTONUP    0x0205
#define WM_RBUTTONDBLCLK 0x0206
#define WM_MBUTTONDOWN  0x0207
#define WM_MBUTTONUP    0x0208
#define WM_MOUSEWHEEL   0x020A
#define WM_INPUTLANGCHANGE 0x0051
#define WM_HOTKEY       0x0312
#define WM_USER         0x0400
#define WM_APP          0x8000
#define PM_NOREMOVE     0x0000
#define PM_REMOVE       0x0001
#define SW_HIDE         0
#define SW_SHOWNORMAL   1
#define SW_NORMAL       1
#define SW_SHOWMINIMIZED 2
#define SW_SHOWMAXIMIZED 3
#define SW_SHOW         5
#define SW_MINIMIZE     6
#define SW_RESTORE      9
#define SWP_NOSIZE      0x0001
#define SWP_NOMOVE      0x0002
#define SWP_NOZORDER    0x0004
#define SWP_NOACTIVATE  0x0010
#define SWP_FRAMECHANGED 0x0020
#define SWP_SHOWWINDOW  0x0040
#define SWP_NOOWNERZORDER 0x0200
#define SWP_NOREPOSITION SWP_NOOWNERZORDER
#define WS_OVERLAPPED   0x00000000L
#define WS_POPUP        0x80000000L
#define WS_VISIBLE      0x10000000L
#define WS_CAPTION      0x00C00000L
#define WS_SYSMENU      0x00080000L
#define WS_THICKFRAME   0x00040000L
#define WS_MINIMIZEBOX  0x00020000L
#define WS_MAXIMIZEBOX  0x00010000L
#define WS_OVERLAPPEDWINDOW (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)
#define SM_CXSCREEN     0
#define SM_CYSCREEN     1
#define HWND_TOP        ((HWND)0)
#define HWND_TOPMOST    ((HWND)(intptr_t)-1)
#define HWND_NOTOPMOST  ((HWND)(intptr_t)-2)

BOOL    PeekMessageA(MSG *msg, HWND wnd, UINT min, UINT max, UINT remove);
BOOL    GetMessageA(MSG *msg, HWND wnd, UINT min, UINT max);
BOOL    TranslateMessage(const MSG *msg);
LRESULT DispatchMessageA(const MSG *msg);
BOOL    PostMessageA(HWND wnd, UINT msg, WPARAM w, LPARAM l);
LRESULT SendMessageA(HWND wnd, UINT msg, WPARAM w, LPARAM l);
void    PostQuitMessage(int code);
BOOL    PostThreadMessageA(DWORD tid, UINT msg, WPARAM w, LPARAM l);
#define PeekMessage       PeekMessageA
#define GetMessage        GetMessageA
#define DispatchMessage   DispatchMessageA
#define PostMessage       PostMessageA
#define SendMessage       SendMessageA
#define PostThreadMessage PostThreadMessageA
/* Messages posted to the thread (hwnd NULL) are queued per process and returned by
 * PeekMessage/GetMessage, so the engine's WM_EXITGAME-style shutdown requests still work. */

BOOL  ShowWindow(HWND wnd, int cmd);
BOOL  IsIconic(HWND wnd);
BOOL  IsWindow(HWND wnd);
BOOL  IsWindowVisible(HWND wnd);
BOOL  SetWindowPos(HWND wnd, HWND after, int x, int y, int cx, int cy, UINT flags);
BOOL  MoveWindow(HWND wnd, int x, int y, int w, int h, BOOL repaint);
BOOL  AdjustWindowRect(RECT *r, DWORD style, BOOL menu);
BOOL  AdjustWindowRectEx(RECT *r, DWORD style, BOOL menu, DWORD exstyle);
BOOL  GetClientRect(HWND wnd, RECT *r);
BOOL  GetWindowRect(HWND wnd, RECT *r);
BOOL  ClientToScreen(HWND wnd, POINT *p);
BOOL  ScreenToClient(HWND wnd, POINT *p);
HWND  GetForegroundWindow(void);
HWND  GetActiveWindow(void);
HWND  GetFocus(void);
HWND  SetFocus(HWND wnd);
BOOL  SetForegroundWindow(HWND wnd);
BOOL  UpdateWindow(HWND wnd);
BOOL  InvalidateRect(HWND wnd, const RECT *r, BOOL erase);
HDC   BeginPaint(HWND wnd, PAINTSTRUCT *ps);
BOOL  EndPaint(HWND wnd, const PAINTSTRUCT *ps);
BOOL  DestroyWindow(HWND wnd);
BOOL  SetWindowTextA(HWND wnd, const char *text);
int   GetSystemMetrics(int index);
LONG  GetWindowLongA(HWND wnd, int index);
LONG  SetWindowLongA(HWND wnd, int index, LONG value);
LONG_PTR GetWindowLongPtrA(HWND wnd, int index);
LONG_PTR SetWindowLongPtrA(HWND wnd, int index, LONG_PTR value);
LRESULT CallWindowProcA(WNDPROC proc, HWND wnd, UINT msg, WPARAM w, LPARAM l);
LRESULT DefWindowProcA(HWND wnd, UINT msg, WPARAM w, LPARAM l);
#define GetWindowLongPtr GetWindowLongPtrA
#define SetWindowLongPtr SetWindowLongPtrA
#define CallWindowProc   CallWindowProcA
#ifndef GWL_WNDPROC
#define GWL_WNDPROC    (-4)
#define GWLP_WNDPROC   (-4)
#define GWL_USERDATA   (-21)
#define GWLP_USERDATA  (-21)
#endif
/* Real windows, message queue, key state and cursor: see win32_backend.h. */
BOOL  RegisterHotKey(HWND wnd, int id, UINT mods, UINT vk);
BOOL  UnregisterHotKey(HWND wnd, int id);
#define SetWindowText  SetWindowTextA
#define GetWindowLong  GetWindowLongA
#define SetWindowLong  SetWindowLongA
#define DefWindowProc  DefWindowProcA
#define GWL_STYLE      (-16)
#define GWL_EXSTYLE    (-20)
#define MOD_ALT        0x0001
#define MOD_CONTROL    0x0002
#define MOD_SHIFT      0x0004
#define IDHOT_SNAPWINDOW  (-1)
#define IDHOT_SNAPDESKTOP (-2)

SHORT GetAsyncKeyState(int vk);
SHORT GetKeyState(int vk);
BOOL  GetKeyboardState(BYTE *state);
BOOL  GetCursorPos(POINT *p);
BOOL  SetCursorPos(int x, int y);
int   ShowCursor(BOOL show);
HCURSOR SetCursor(HCURSOR c);
HCURSOR LoadCursorA(HINSTANCE inst, const char *name);
BOOL  ClipCursor(const RECT *r);
HWND  SetCapture(HWND wnd);
BOOL  ReleaseCapture(void);
#define LoadCursor LoadCursorA
#define IDC_ARROW MAKEINTRESOURCE(32512)
/* Keyboard layout (backend: UCKeyTranslate with the current layout; without one: 0).
 * ToAscii writes up to 2 bytes (CP1252/Latin-1, '?' if unmappable) like Windows' ToAscii. */
UINT  MapVirtualKeyA(UINT code, UINT type);
int   ToAscii(UINT vk, UINT scan, const BYTE *keystate, WORD *out, UINT flags);
int   ToUnicode(UINT vk, UINT scan, const BYTE *keystate, wchar_t *out, int n, UINT flags);
#define MapVirtualKey MapVirtualKeyA
#define MAPVK_VK_TO_VSC    0
#define MAPVK_VSC_TO_VK    1
#define MAPVK_VK_TO_CHAR   2
#define MAPVK_VSC_TO_VK_EX 3
#define MAPVK_VK_TO_VSC_EX 4

/* Timers (backend: WM_TIMER generated by PeekMessage like Windows; without one SetTimer fails). */
typedef void (*TIMERPROC)(HWND, UINT, UINT_PTR, DWORD);
#define USER_TIMER_MINIMUM 0x0000000A
#define USER_TIMER_MAXIMUM 0x7FFFFFFF
UINT_PTR SetTimer(HWND wnd, UINT_PTR id, UINT elapse, TIMERPROC fn);
BOOL     KillTimer(HWND wnd, UINT_PTR id);

/* Clipboard (backend: NSPasteboard; CF_UNICODETEXT = UTF-16, CF_TEXT/CF_OEMTEXT = UTF-8 like
 * the ACP). SetClipboardData copies the data at once (the caller may GlobalFree it); the handle
 * returned by GetClipboardData stays valid until the next clipboard call that changes it. */
#define CF_TEXT        1
#define CF_OEMTEXT     7
#define CF_UNICODETEXT 13
BOOL   OpenClipboard(HWND wnd);
BOOL   CloseClipboard(void);
BOOL   EmptyClipboard(void);
HANDLE GetClipboardData(UINT fmt);
HANDLE SetClipboardData(UINT fmt, HANDLE data);
BOOL   IsClipboardFormatAvailable(UINT fmt);

/* virtual key codes */
#define VK_LBUTTON  0x01
#define VK_RBUTTON  0x02
#define VK_CANCEL   0x03
#define VK_MBUTTON  0x04
#define VK_XBUTTON1 0x05
#define VK_XBUTTON2 0x06
#define VK_BACK     0x08
#define VK_TAB      0x09
#define VK_CLEAR    0x0C
#define VK_RETURN   0x0D
#define VK_SHIFT    0x10
#define VK_CONTROL  0x11
#define VK_MENU     0x12
#define VK_PAUSE    0x13
#define VK_CAPITAL  0x14
#define VK_HANGUL   0x15
#define VK_KANA     0x15
#define VK_HANJA    0x19
#define VK_KANJI    0x19
#define VK_ESCAPE   0x1B
#define VK_CONVERT    0x1C
#define VK_NONCONVERT 0x1D
#define VK_SPACE    0x20
#define VK_PRIOR    0x21
#define VK_NEXT     0x22
#define VK_END      0x23
#define VK_HOME     0x24
#define VK_LEFT     0x25
#define VK_UP       0x26
#define VK_RIGHT    0x27
#define VK_DOWN     0x28
#define VK_SELECT   0x29
#define VK_PRINT    0x2A
#define VK_SNAPSHOT 0x2C
#define VK_INSERT   0x2D
#define VK_DELETE   0x2E
#define VK_HELP     0x2F
#define VK_LWIN     0x5B
#define VK_RWIN     0x5C
#define VK_APPS     0x5D
#define VK_NUMPAD0  0x60
#define VK_NUMPAD1  0x61
#define VK_NUMPAD2  0x62
#define VK_NUMPAD3  0x63
#define VK_NUMPAD4  0x64
#define VK_NUMPAD5  0x65
#define VK_NUMPAD6  0x66
#define VK_NUMPAD7  0x67
#define VK_NUMPAD8  0x68
#define VK_NUMPAD9  0x69
#define VK_MULTIPLY 0x6A
#define VK_ADD      0x6B
#define VK_SEPARATOR 0x6C
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL  0x6E
#define VK_DIVIDE   0x6F
#define VK_F1  0x70
#define VK_F2  0x71
#define VK_F3  0x72
#define VK_F4  0x73
#define VK_F5  0x74
#define VK_F6  0x75
#define VK_F7  0x76
#define VK_F8  0x77
#define VK_F9  0x78
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_F13 0x7C
#define VK_F14 0x7D
#define VK_F15 0x7E
#define VK_F16 0x7F
#define VK_F17 0x80
#define VK_F18 0x81
#define VK_F19 0x82
#define VK_F20 0x83
#define VK_F21 0x84
#define VK_F22 0x85
#define VK_F23 0x86
#define VK_F24 0x87
#define VK_NUMLOCK  0x90
#define VK_SCROLL   0x91
#define VK_LSHIFT   0xA0
#define VK_RSHIFT   0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU    0xA4
#define VK_RMENU    0xA5
#define VK_OEM_1      0xBA
#define VK_OEM_PLUS   0xBB
#define VK_OEM_COMMA  0xBC
#define VK_OEM_MINUS  0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2      0xBF
#define VK_OEM_3      0xC0
#define VK_ABNT_C1    0xC1
#define VK_ABNT_C2    0xC2
#define VK_OEM_4      0xDB
#define VK_OEM_5      0xDC
#define VK_OEM_6      0xDD
#define VK_OEM_7      0xDE
#define VK_OEM_8      0xDF
#define VK_OEM_102    0xE2
#define VK_PROCESSKEY 0xE5
#define VK_PACKET     0xE7

/* ========================================================================================== */
/* gdi32 (types + failing stubs)                                                              */
/* ========================================================================================== */
typedef struct tagRGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
#pragma pack(push, 2)
typedef struct tagBITMAPFILEHEADER {
    WORD bfType; DWORD bfSize; WORD bfReserved1; WORD bfReserved2; DWORD bfOffBits;
} BITMAPFILEHEADER, *LPBITMAPFILEHEADER;
#pragma pack(pop)
typedef struct tagBITMAPINFOHEADER {
    DWORD biSize; LONG biWidth; LONG biHeight; WORD biPlanes; WORD biBitCount; DWORD biCompression;
    DWORD biSizeImage; LONG biXPelsPerMeter; LONG biYPelsPerMeter; DWORD biClrUsed; DWORD biClrImportant;
} BITMAPINFOHEADER, *LPBITMAPINFOHEADER, *PBITMAPINFOHEADER;
typedef struct tagBITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO, *LPBITMAPINFO;
typedef struct tagBITMAP {
    LONG bmType, bmWidth, bmHeight, bmWidthBytes; WORD bmPlanes, bmBitsPixel; void *bmBits;
} BITMAP;
#define BI_RGB        0
#define BI_BITFIELDS  3
#define DIB_RGB_COLORS 0
#define DIB_PAL_COLORS 1
#define SRCCOPY       0x00CC0020
#define TRANSPARENT   1
#define OPAQUE        2
typedef struct _RGNDATAHEADER { DWORD dwSize, iType, nCount, nRgnSize; RECT rcBound; } RGNDATAHEADER;
typedef struct _RGNDATA { RGNDATAHEADER rdh; char Buffer[1]; } RGNDATA, *LPRGNDATA;

#define LF_FACESIZE 32
typedef struct tagLOGFONTA {
    LONG lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily;
    char lfFaceName[LF_FACESIZE];
} LOGFONTA, *LPLOGFONTA;
typedef struct tagLOGFONTW {
    LONG lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily;
    WCHAR lfFaceName[LF_FACESIZE];
} LOGFONTW, *LPLOGFONTW;
#ifdef UNICODE
typedef LOGFONTW LOGFONT, *LPLOGFONT;
#else
typedef LOGFONTA LOGFONT, *LPLOGFONT;
#endif
typedef struct tagTEXTMETRICA {
    LONG tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth, tmMaxCharWidth,
         tmWeight, tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
    BYTE tmFirstChar, tmLastChar, tmDefaultChar, tmBreakChar, tmItalic, tmUnderlined, tmStruckOut,
         tmPitchAndFamily, tmCharSet;
} TEXTMETRICA, TEXTMETRIC, *LPTEXTMETRIC, *LPTEXTMETRICA, *PTEXTMETRICA;
typedef struct tagTEXTMETRICW {
    LONG tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth, tmMaxCharWidth,
         tmWeight, tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
    WCHAR tmFirstChar, tmLastChar, tmDefaultChar, tmBreakChar;
    BYTE tmItalic, tmUnderlined, tmStruckOut, tmPitchAndFamily, tmCharSet;
} TEXTMETRICW, *LPTEXTMETRICW, *PTEXTMETRICW;
typedef struct tagABC { int abcA; UINT abcB; int abcC; } ABC;
typedef struct _FIXED { WORD fract; short value; } FIXED;
typedef struct _MAT2 { FIXED eM11, eM12, eM21, eM22; } MAT2;
typedef struct _GLYPHMETRICS { UINT gmBlackBoxX, gmBlackBoxY; POINT gmptGlyphOrigin; short gmCellIncX, gmCellIncY; } GLYPHMETRICS, *LPGLYPHMETRICS;
#define GGO_METRICS 0
#define GGO_BITMAP  1
#define GGO_GRAY8_BITMAP 6
#define GDI_ERROR   ((DWORD)0xFFFFFFFF)
DWORD GetGlyphOutlineA(HDC dc, UINT ch, UINT fmt, GLYPHMETRICS *gm, DWORD size, void *buf, const MAT2 *mat);
DWORD GetGlyphOutlineW(HDC dc, UINT ch, UINT fmt, GLYPHMETRICS *gm, DWORD size, void *buf, const MAT2 *mat);
#define GetGlyphOutline GetGlyphOutlineA
#define FW_DONTCARE 0
#define FW_THIN     100
#define FW_LIGHT    300
#define FW_NORMAL   400
#define FW_MEDIUM   500
#define FW_SEMIBOLD 600
#define FW_BOLD     700
#define FW_HEAVY    900
#define ANSI_CHARSET     0
#define DEFAULT_CHARSET  1
#define HANGEUL_CHARSET  129
#define OUT_DEFAULT_PRECIS 0
#define OUT_TT_PRECIS      4
#define OUT_TT_ONLY_PRECIS 7
#define CLIP_DEFAULT_PRECIS 0
#define DEFAULT_QUALITY       0
#define NONANTIALIASED_QUALITY 3
#define ANTIALIASED_QUALITY   4
#define CLEARTYPE_QUALITY     5
#define DEFAULT_PITCH  0
#define FIXED_PITCH    1
#define VARIABLE_PITCH 2
#define FF_DONTCARE    0x00
#define FF_SWISS       0x20
#define FR_PRIVATE     0x10

HDC     GetDC(HWND wnd);
int     ReleaseDC(HWND wnd, HDC dc);
HDC     CreateCompatibleDC(HDC dc);
BOOL    DeleteDC(HDC dc);
HGDIOBJ SelectObject(HDC dc, HGDIOBJ obj);
BOOL    DeleteObject(HGDIOBJ obj);
HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO *bmi, UINT usage, void **bits, HANDLE section, DWORD offset);
BOOL    BitBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, DWORD rop);
HFONT   CreateFontIndirectA(const LOGFONTA *lf);
HFONT   CreateFontA(int h, int w, int esc, int orient, int weight, DWORD italic, DWORD underline, DWORD strike,
                    DWORD charset, DWORD outprec, DWORD clipprec, DWORD quality, DWORD pitch, const char *face);
int     AddFontResourceA(const char *file);
int     AddFontResourceExA(const char *file, DWORD fl, void *res);
BOOL    RemoveFontResourceA(const char *file);
BOOL    RemoveFontResourceExA(const char *file, DWORD fl, void *res);
BOOL    GetTextMetricsA(HDC dc, TEXTMETRICA *tm);
COLORREF SetTextColor(HDC dc, COLORREF c);
COLORREF SetBkColor(HDC dc, COLORREF c);
int     SetBkMode(HDC dc, int mode);
BOOL    TextOutA(HDC dc, int x, int y, const char *s, int n);
BOOL    GetTextExtentPoint32A(HDC dc, const char *s, int n, SIZE *sz);
BOOL    GetTextExtentPoint32W(HDC dc, const wchar_t *s, int n, SIZE *sz);
BOOL    GetCharABCWidthsA(HDC dc, UINT first, UINT last, ABC *abc);
BOOL    GetTextMetricsW(HDC dc, TEXTMETRICW *tm);
int     GetTextFaceA(HDC dc, int n, char *name);
int     SetMapMode(HDC dc, int mode);
BOOL    GdiFlush(void);
int     StretchDIBits(HDC dc, int x, int y, int w, int h, int sx, int sy, int sw, int sh, const void *bits,
                      const BITMAPINFO *bmi, UINT usage, DWORD rop);
int     SetDIBitsToDevice(HDC dc, int x, int y, DWORD w, DWORD h, int sx, int sy, UINT start, UINT lines,
                          const void *bits, const BITMAPINFO *bmi, UINT usage);
#define GetTextFace GetTextFaceA
#define MM_TEXT 1
#define CreateFontIndirect   CreateFontIndirectA
#define CreateFont           CreateFontA
#define AddFontResource      AddFontResourceA
#define AddFontResourceEx    AddFontResourceExA
#define RemoveFontResource   RemoveFontResourceA
#define RemoveFontResourceEx RemoveFontResourceExA
#define GetTextMetrics       GetTextMetricsA
#define TextOut              TextOutA
#define GetTextExtentPoint32 GetTextExtentPoint32A

/* ========================================================================================== */
/* winmm / mmreg                                                                              */
/* ========================================================================================== */
#define WC_COMPOSITECHECK 0x00000200
#define WC_DEFAULTCHAR    0x00000040
#define WC_SEPCHARS       0x00000020
#define WAVE_FORMAT_PCM 1
#define WAVE_FORMAT_ADPCM 2
#define WAVE_FORMAT_IMA_ADPCM 0x0011
#define WAVE_FORMAT_MPEGLAYER3 0x0055
#pragma pack(push, 1)
typedef struct waveformat_tag {
    WORD wFormatTag; WORD nChannels; DWORD nSamplesPerSec; DWORD nAvgBytesPerSec; WORD nBlockAlign;
} WAVEFORMAT, *PWAVEFORMAT, *LPWAVEFORMAT;
typedef struct pcmwaveformat_tag { WAVEFORMAT wf; WORD wBitsPerSample; } PCMWAVEFORMAT, *PPCMWAVEFORMAT;
typedef struct tWAVEFORMATEX {
    WORD wFormatTag; WORD nChannels; DWORD nSamplesPerSec; DWORD nAvgBytesPerSec; WORD nBlockAlign;
    WORD wBitsPerSample; WORD cbSize;
} WAVEFORMATEX, *PWAVEFORMATEX, *LPWAVEFORMATEX;
typedef const WAVEFORMATEX *LPCWAVEFORMATEX;
#pragma pack(pop)
typedef struct HWAVEOUT__ *HWAVEOUT;
typedef HWAVEOUT *LPHWAVEOUT;
#define MMSYSERR_NOERROR 0
typedef UINT MMRESULT;

#ifdef __cplusplus
}
#endif

#include "win32_ime.h"   /* IMM32 / Uniscribe / locale / version info */

#endif /* LTCOMPAT_WIN32_USER_H */
