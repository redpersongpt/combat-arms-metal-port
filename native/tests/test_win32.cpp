// test_win32 - compat/win32_kernel + win32_user: kernel objects, threads, waits, TLS, .ini files,
// code pages, file handles, FindFirstFile, _controlfp_s, Winsock names.
#include <windows.h>
#include <winsock2.h>
#include <process.h>
#include <stdio.h>

static int g_fail = 0, g_ok = 0;
#define CHECK(c) do { if (c) ++g_ok; else { ++g_fail; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static HANDLE g_evGo;
static volatile LONG g_counter;

static unsigned __stdcall Worker(void *arg)
{
    WaitForSingleObject(g_evGo, INFINITE);
    for (int i = 0; i < 1000; ++i) InterlockedIncrement(&g_counter);
    return (unsigned)(uintptr_t)arg;
}

static DWORD WINAPI WinWorker(void *arg)
{
    SetEvent((HANDLE)arg);
    return 7;
}

int main()
{
    // ---- events --------------------------------------------------------------------------------
    HANDLE ev = CreateEvent(NULL, FALSE, FALSE, NULL);      // auto-reset
    CHECK(WaitForSingleObject(ev, 0) == WAIT_TIMEOUT);
    SetEvent(ev);
    CHECK(WaitForSingleObject(ev, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(ev, 0) == WAIT_TIMEOUT);     // consumed
    HANDLE mev = CreateEventA(NULL, TRUE, TRUE, "named");  // manual, initially set
    CHECK(WaitForSingleObject(mev, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(mev, 0) == WAIT_OBJECT_0);   // stays set
    ResetEvent(mev);
    DWORD t0 = GetTickCount();
    CHECK(WaitForSingleObject(mev, 30) == WAIT_TIMEOUT);
    CHECK(GetTickCount() - t0 >= 25);

    // ---- wait any / wait all ------------------------------------------------------------------------
    HANDLE two[2] = { ev, mev };
    SetEvent(mev);
    CHECK(WaitForMultipleObjects(2, two, FALSE, 0) == WAIT_OBJECT_0 + 1);
    CHECK(WaitForMultipleObjects(2, two, TRUE, 0) == WAIT_TIMEOUT);
    SetEvent(ev);
    CHECK(WaitForMultipleObjects(2, two, TRUE, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(ev, 0) == WAIT_TIMEOUT);     // auto-reset consumed by wait-all

    // ---- mutex (recursive, owned) / semaphore -------------------------------------------------------
    HANDLE mtx = CreateMutex(NULL, TRUE, NULL);
    CHECK(WaitForSingleObject(mtx, 0) == WAIT_OBJECT_0);   // recursion by the owner
    CHECK(ReleaseMutex(mtx));
    CHECK(ReleaseMutex(mtx));
    CHECK(!ReleaseMutex(mtx));                             // not owned any more
    HANDLE sem = CreateSemaphore(NULL, 2, 2, NULL);
    CHECK(WaitForSingleObject(sem, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(sem, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(sem, 0) == WAIT_TIMEOUT);
    LONG prev = -1;
    CHECK(ReleaseSemaphore(sem, 2, &prev) && prev == 0);
    CHECK(!ReleaseSemaphore(sem, 1, NULL));                // over max

    // ---- threads ---------------------------------------------------------------------------------------
    g_evGo = CreateEvent(NULL, TRUE, FALSE, NULL);
    HANDLE th[4];
    for (int i = 0; i < 4; ++i)
        th[i] = (HANDLE)_beginthreadex(NULL, 0, Worker, (void *)(uintptr_t)(100 + i), i == 3 ? CREATE_SUSPENDED : 0, NULL);
    CHECK(WaitForMultipleObjects(4, th, TRUE, 20) == WAIT_TIMEOUT);
    SetEvent(g_evGo);
    CHECK(WaitForMultipleObjects(3, th, TRUE, 5000) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(th[3], 20) == WAIT_TIMEOUT); // still suspended
    ResumeThread(th[3]);
    CHECK(WaitForSingleObject(th[3], 5000) == WAIT_OBJECT_0);
    CHECK(g_counter == 4000);
    DWORD code = 0;
    CHECK(GetExitCodeThread(th[2], &code) && code == 102);
    for (int i = 0; i < 4; ++i) CloseHandle(th[i]);
    HANDLE done = CreateEvent(NULL, TRUE, FALSE, NULL);
    DWORD tid = 0;
    HANDLE wt = CreateThread(NULL, 0, WinWorker, done, 0, &tid);
    CHECK(WaitForSingleObject(done, 5000) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(wt, 5000) == WAIT_OBJECT_0 && GetExitCodeThread(wt, &code) && code == 7);
    CHECK(tid != 0);
    CloseHandle(wt);

    // ---- TLS --------------------------------------------------------------------------------------------
    DWORD tls = TlsAlloc();
    CHECK(tls != TLS_OUT_OF_INDEXES && TlsGetValue(tls) == NULL);
    TlsSetValue(tls, &tls);
    CHECK(TlsGetValue(tls) == &tls);
    TlsFree(tls);

    // ---- .ini, files, find ---------------------------------------------------------------------------
    char tmp[MAX_PATH], ini[MAX_PATH];
    CHECK(GetTempPathA(sizeof(tmp), tmp) > 0);
    snprintf(ini, sizeof(ini), "%sltcompat_test_%u.ini", tmp, (unsigned)GetCurrentProcessId());
    CHECK(WritePrivateProfileStringA("Display", "ScreenWidth", "1280", ini));
    CHECK(WritePrivateProfileStringA("Display", "Name", "\"Combat Arms\"", ini));
    CHECK(GetPrivateProfileIntA("display", "screenwidth", 7, ini) == 1280);
    CHECK(GetPrivateProfileIntA("Display", "Missing", 7, ini) == 7);
    char buf[64];
    GetPrivateProfileStringA("Display", "Name", "", buf, sizeof(buf), ini);
    CHECK(strcmp(buf, "Combat Arms") == 0);
    CHECK(GetPrivateProfileIntW(L"Display", L"ScreenWidth", 0, NULL) == 0);
    HANDLE f = CreateFileA(ini, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE);
    DWORD size = GetFileSize(f, NULL), got = 0;
    CHECK(size > 10 && ReadFile(f, buf, 9, &got, NULL) && got == 9 && memcmp(buf, "[Display]", 9) == 0);
    CHECK(CloseHandle(f));
    char spec[MAX_PATH];
    snprintf(spec, sizeof(spec), "%sltcompat_test_*.INI", tmp);
    WIN32_FIND_DATAA fd;
    HANDLE fh = FindFirstFileA(spec, &fd);
    CHECK(fh != INVALID_HANDLE_VALUE && fd.nFileSizeLow == size);
    if (fh != INVALID_HANDLE_VALUE) FindClose(fh);
    CHECK(DeleteFileA(ini));

    // ---- code pages -------------------------------------------------------------------------------------
    const char *utf8 = "Ça\xC3\xA7";                          // "Ça" + U+00E7
    wchar_t w[16];
    int nw = MultiByteToWideChar(CP_ACP, 0, utf8, -1, w, 16);
    CHECK(nw == 4 && w[0] == 0x00C7 && w[2] == 0x00E7 && w[3] == 0);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0) == 4);
    char back[16];
    CHECK(WideCharToMultiByte(CP_UTF8, 0, w, -1, back, sizeof(back), NULL, NULL) == 6 && strcmp(back, utf8) == 0);

    // ---- misc ------------------------------------------------------------------------------------------
    unsigned int cw = 0;
    _controlfp_s(&cw, _PC_24 | _RC_NEAR, _MCW_PC | _MCW_RC);
    _controlfp_s(&cw, 0, 0);
    CHECK((cw & _MCW_PC) == _PC_24 && (cw & _MCW_RC) == _RC_NEAR);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    CHECK(si.dwNumberOfProcessors >= 1);
    OSVERSIONINFO vi;
    vi.dwOSVersionInfoSize = sizeof(vi);
    CHECK(GetVersionEx(&vi) && vi.dwPlatformId == VER_PLATFORM_WIN32_NT);
    CHECK(MulDiv(7, 3, 2) == 11 && MulDiv(-7, 3, 2) == -11);
    CHECK(sizeof(SOCKET) == sizeof(void *) && INVALID_SOCKET == (SOCKET)~(UINT_PTR)0);
    WSASetLastError(WSAEWOULDBLOCK);
    CHECK(WSAGetLastError() == WSAEWOULDBLOCK);
    CHECK(PostMessage(NULL, WM_USER + 1, 2, 3));
    MSG msg;
    CHECK(PeekMessage(&msg, NULL, 0, 0, PM_REMOVE) && msg.message == WM_USER + 1 && msg.wParam == 2);
    CHECK(!PeekMessage(&msg, NULL, 0, 0, PM_REMOVE));

    CloseHandle(ev);
    CloseHandle(mev);
    CloseHandle(mtx);
    CloseHandle(sem);
    CloseHandle(g_evGo);
    CloseHandle(done);
    printf("test_win32: %d checks, %d failed\n", g_ok + g_fail, g_fail);
    if (g_fail) return 1;
    printf("test_win32: OK\n");
    return 0;
}
