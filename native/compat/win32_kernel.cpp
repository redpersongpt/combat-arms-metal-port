/*
 * win32_kernel.cpp - implementation of win32_kernel.h (C linkage).
 */
#include "crt_compat.h"
#include "hostpath.h"
#include "win32_kernel.h"

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <fenv.h>
#include <fnmatch.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <sched.h>
#include <sys/sysctl.h>

#include <new>
#include <string>
#include <vector>

/* ========================================================================================== */
/* kernel objects                                                                             */
/* ========================================================================================== */
namespace {

enum KType { K_EVENT = 0x45564e54, K_MUTEX = 0x4d555458, K_SEM = 0x53454d41, K_THREAD = 0x54485244,
             K_FIND = 0x46494e44 };

/* Non-polymorphic so that `type` is the first word of every handle object (file handles of
 * win32_user.cpp use the same convention with their own tag). */
struct KObj {
    uint32_t type;
    int refs;               /* protected by g_klock */
    explicit KObj(uint32_t t) : type(t), refs(1) {}
};

struct KEvent : KObj {
    bool manual, signaled;
    KEvent(bool m, bool s) : KObj(K_EVENT), manual(m), signaled(s) {}
};

struct KMutex : KObj {
    pthread_t owner;
    unsigned count;
    KMutex() : KObj(K_MUTEX), owner(), count(0) {}
};

struct KSem : KObj {
    LONG count, max;
    KSem(LONG c, LONG m) : KObj(K_SEM), count(c), max(m) {}
};

struct KThread : KObj {
    pthread_t thread;
    bool started, finished;
    DWORD exitCode;
    DWORD tid;
    int priority;
    /* start routine (one of the two) */
    unsigned (*startEx)(void *);
    DWORD (*startWin)(void *);
    void (*startPlain)(void *);
    void *arg;
    size_t stackSize;
    KThread() : KObj(K_THREAD), thread(), started(false), finished(false), exitCode(STILL_ACTIVE),
                tid(0), priority(0), startEx(0), startWin(0), startPlain(0), arg(0), stackSize(0) {}
};

pthread_mutex_t g_klock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t  g_kcond = PTHREAD_COND_INITIALIZER;

#define PSEUDO_CURRENT_THREAD  ((HANDLE)(intptr_t)-2)
#define PSEUDO_CURRENT_PROCESS ((HANDLE)(intptr_t)-1)

KObj *kobj(HANDLE h, uint32_t type)
{
    if (!h || h == INVALID_HANDLE_VALUE || h == PSEUDO_CURRENT_THREAD || h == PSEUDO_CURRENT_PROCESS) return NULL;
    KObj *o = (KObj *)h;
    if (o->type != K_EVENT && o->type != K_MUTEX && o->type != K_SEM && o->type != K_THREAD && o->type != K_FIND)
        return NULL;
    return (type == 0 || o->type == type) ? o : NULL;
}

void kdelete(KObj *o);
void kunref_locked(KObj *o)
{
    if (--o->refs == 0) kdelete(o);
}

/* Can this object satisfy a wait by the calling thread right now? (g_klock held) */
bool kready(KObj *o)
{
    switch (o->type) {
    case K_EVENT: return ((KEvent *)o)->signaled;
    case K_MUTEX: { KMutex *m = (KMutex *)o; return m->count == 0 || pthread_equal(m->owner, pthread_self()); }
    case K_SEM: return ((KSem *)o)->count > 0;
    case K_THREAD: return ((KThread *)o)->finished;
    default: return false;
    }
}

/* Consume the wait on o (g_klock held, kready(o) true). */
void kacquire(KObj *o)
{
    switch (o->type) {
    case K_EVENT: { KEvent *e = (KEvent *)o; if (!e->manual) e->signaled = false; break; }
    case K_MUTEX: { KMutex *m = (KMutex *)o; m->owner = pthread_self(); m->count++; break; }
    case K_SEM: ((KSem *)o)->count--; break;
    default: break;
    }
}

struct timespec deadline_after(DWORD ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    return ts;
}

DWORD kwait(DWORD n, const HANDLE *hs, bool all, DWORD ms)
{
    if (n == 0 || n > MAXIMUM_WAIT_OBJECTS) { SetLastError(87); return WAIT_FAILED; }
    KObj *objs[MAXIMUM_WAIT_OBJECTS];
    for (DWORD i = 0; i < n; ++i) {
        objs[i] = kobj(hs[i], 0);
        if (!objs[i]) { SetLastError(ERROR_INVALID_HANDLE); return WAIT_FAILED; }
    }
    struct timespec dl = {};
    if (ms != INFINITE) dl = deadline_after(ms);
    pthread_mutex_lock(&g_klock);
    for (;;) {
        if (all) {
            bool ok = true;
            for (DWORD i = 0; i < n && ok; ++i) ok = kready(objs[i]);
            if (ok) {
                for (DWORD i = 0; i < n; ++i) kacquire(objs[i]);
                pthread_mutex_unlock(&g_klock);
                return WAIT_OBJECT_0;
            }
        } else {
            for (DWORD i = 0; i < n; ++i) {
                if (kready(objs[i])) {
                    kacquire(objs[i]);
                    pthread_mutex_unlock(&g_klock);
                    return WAIT_OBJECT_0 + i;
                }
            }
        }
        if (ms == 0) break;
        int rc = (ms == INFINITE) ? pthread_cond_wait(&g_kcond, &g_klock)
                                  : pthread_cond_timedwait(&g_kcond, &g_klock, &dl);
        if (rc == ETIMEDOUT) {
            /* one last check after the timeout */
            if (all) {
                bool ok = true;
                for (DWORD i = 0; i < n && ok; ++i) ok = kready(objs[i]);
                if (ok) { for (DWORD i = 0; i < n; ++i) kacquire(objs[i]); pthread_mutex_unlock(&g_klock); return WAIT_OBJECT_0; }
            } else {
                for (DWORD i = 0; i < n; ++i)
                    if (kready(objs[i])) { kacquire(objs[i]); pthread_mutex_unlock(&g_klock); return WAIT_OBJECT_0 + i; }
            }
            break;
        }
    }
    pthread_mutex_unlock(&g_klock);
    return WAIT_TIMEOUT;
}

/* KThread of the calling thread if it was created through this API. native port: a pthread key
 * slot instead of a __thread variable (TLV descriptors keep an image from unloading, B28). */
inline KThread *self_thread() { return (KThread *)ltc_tls_get(LTC_TLS_KTHREAD); }

void *thread_trampoline(void *p)
{
    KThread *t = (KThread *)p;
    ltc_tls_set(LTC_TLS_KTHREAD, (uintptr_t)t);
    pthread_mutex_lock(&g_klock);
    t->tid = GetCurrentThreadId();
    while (!t->started) pthread_cond_wait(&g_kcond, &g_klock); /* CREATE_SUSPENDED */
    pthread_mutex_unlock(&g_klock);
    DWORD code = 0;
    if (t->startEx) code = t->startEx(t->arg);
    else if (t->startWin) code = t->startWin(t->arg);
    else if (t->startPlain) t->startPlain(t->arg);
    pthread_mutex_lock(&g_klock);
    t->exitCode = code;
    t->finished = true;
    kunref_locked(t); /* the thread's own reference */
    pthread_cond_broadcast(&g_kcond);
    pthread_mutex_unlock(&g_klock);
    return NULL;
}

KThread *spawn(size_t stack, bool suspended, KThread *t)
{
    t->refs = 2; /* caller's handle + running thread */
    t->started = !suspended;
    t->stackSize = stack;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (stack) pthread_attr_setstacksize(&attr, stack < PTHREAD_STACK_MIN ? PTHREAD_STACK_MIN : (stack + 4095) & ~(size_t)4095);
    else pthread_attr_setstacksize(&attr, 1 << 20); /* Win32 default reserve: 1 MB */
    int rc = pthread_create(&t->thread, &attr, thread_trampoline, t);
    pthread_attr_destroy(&attr);
    if (rc != 0) { kdelete(t); return NULL; }
    return t;
}

} /* namespace */

extern "C" {

HANDLE CreateEventA(LPSECURITY_ATTRIBUTES, BOOL manualReset, BOOL initialState, const char *)
{
    return (HANDLE) new (std::nothrow) KEvent(manualReset != 0, initialState != 0);
}
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manualReset, BOOL initialState, const wchar_t *)
{
    return CreateEventA(sa, manualReset, initialState, NULL);
}
BOOL SetEvent(HANDLE h)
{
    KEvent *e = (KEvent *)kobj(h, K_EVENT);
    if (!e) return FALSE;
    pthread_mutex_lock(&g_klock);
    e->signaled = true;
    pthread_cond_broadcast(&g_kcond);
    pthread_mutex_unlock(&g_klock);
    return TRUE;
}
BOOL ResetEvent(HANDLE h)
{
    KEvent *e = (KEvent *)kobj(h, K_EVENT);
    if (!e) return FALSE;
    pthread_mutex_lock(&g_klock);
    e->signaled = false;
    pthread_mutex_unlock(&g_klock);
    return TRUE;
}
BOOL PulseEvent(HANDLE h)
{
    /* Approximation: release current waiters by signalling, give them a chance, then reset. */
    if (!SetEvent(h)) return FALSE;
    sched_yield();
    return ResetEvent(h);
}

HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES, BOOL initialOwner, const char *)
{
    KMutex *m = new (std::nothrow) KMutex();
    if (m && initialOwner) { m->owner = pthread_self(); m->count = 1; }
    return (HANDLE)m;
}
HANDLE CreateMutexW(LPSECURITY_ATTRIBUTES sa, BOOL initialOwner, const wchar_t *)
{
    return CreateMutexA(sa, initialOwner, NULL);
}
HANDLE OpenEventA(DWORD, BOOL, const char *) { SetLastError(ERROR_FILE_NOT_FOUND); return NULL; }
HANDLE OpenEventW(DWORD, BOOL, const wchar_t *) { SetLastError(ERROR_FILE_NOT_FOUND); return NULL; }
HANDLE OpenMutexA(DWORD, BOOL, const char *) { SetLastError(ERROR_FILE_NOT_FOUND); return NULL; }
HANDLE OpenMutexW(DWORD, BOOL, const wchar_t *) { SetLastError(ERROR_FILE_NOT_FOUND); return NULL; }

BOOL ReleaseMutex(HANDLE h)
{
    KMutex *m = (KMutex *)kobj(h, K_MUTEX);
    if (!m) return FALSE;
    pthread_mutex_lock(&g_klock);
    BOOL ok = FALSE;
    if (m->count > 0 && pthread_equal(m->owner, pthread_self())) {
        ok = TRUE;
        if (--m->count == 0) pthread_cond_broadcast(&g_kcond);
    }
    pthread_mutex_unlock(&g_klock);
    return ok;
}

HANDLE CreateSemaphoreA(LPSECURITY_ATTRIBUTES, LONG initialCount, LONG maxCount, const char *)
{
    if (initialCount < 0 || maxCount <= 0 || initialCount > maxCount) return NULL;
    return (HANDLE) new (std::nothrow) KSem(initialCount, maxCount);
}
HANDLE CreateSemaphoreW(LPSECURITY_ATTRIBUTES sa, LONG initialCount, LONG maxCount, const wchar_t *)
{
    return CreateSemaphoreA(sa, initialCount, maxCount, NULL);
}
BOOL ReleaseSemaphore(HANDLE h, LONG n, LONG *prev)
{
    KSem *s = (KSem *)kobj(h, K_SEM);
    if (!s || n <= 0) return FALSE;
    pthread_mutex_lock(&g_klock);
    BOOL ok = FALSE;
    if (prev) *prev = s->count;
    if (s->count + n <= s->max) {
        s->count += n;
        ok = TRUE;
        pthread_cond_broadcast(&g_kcond);
    }
    pthread_mutex_unlock(&g_klock);
    return ok;
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms)
{
    if (h == PSEUDO_CURRENT_THREAD) return WAIT_TIMEOUT; /* waiting on yourself never ends */
    return kwait(1, &h, false, ms);
}
DWORD WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL) { return WaitForSingleObject(h, ms); }
DWORD WaitForMultipleObjects(DWORD n, const HANDLE *hs, BOOL waitAll, DWORD ms)
{
    return kwait(n, hs, waitAll != 0, ms);
}

int ltc_close_file_handle(HANDLE h); /* win32_user.cpp */

BOOL CloseHandle(HANDLE h)
{
    if (h == PSEUDO_CURRENT_THREAD || h == PSEUDO_CURRENT_PROCESS) return TRUE;
    if (ltc_close_file_handle(h)) return TRUE;
    KObj *o = kobj(h, 0);
    if (!o) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    pthread_mutex_lock(&g_klock);
    if (o->type == K_THREAD && !((KThread *)o)->started) {
        /* closing a suspended thread's last handle: let it run to completion */
        ((KThread *)o)->started = true;
        pthread_cond_broadcast(&g_kcond);
    }
    kunref_locked(o);
    pthread_mutex_unlock(&g_klock);
    return TRUE;
}

BOOL DuplicateHandle(HANDLE, HANDLE src, HANDLE, HANDLE *dst, DWORD, BOOL, DWORD)
{
    if (!dst) return FALSE;
    if (src == PSEUDO_CURRENT_THREAD) {
        KThread *self = self_thread();
        if (!self) { *dst = src; return TRUE; }
        src = (HANDLE)self;
    }
    KObj *o = kobj(src, 0);
    if (!o) return FALSE;
    pthread_mutex_lock(&g_klock);
    o->refs++;
    pthread_mutex_unlock(&g_klock);
    *dst = src;
    return TRUE;
}

/* ---- threads ----------------------------------------------------------------------------- */
HANDLE CreateThread(LPSECURITY_ATTRIBUTES, SIZE_T stackSize, LPTHREAD_START_ROUTINE start, void *param,
                    DWORD flags, DWORD *threadId)
{
    KThread *t = new (std::nothrow) KThread();
    if (!t) return NULL;
    t->startWin = start;
    t->arg = param;
    if (!spawn(stackSize, (flags & CREATE_SUSPENDED) != 0, t)) return NULL;
    if (threadId) {
        /* the Win32 id is only known once the thread runs; use a stable per-object value */
        uint64_t tid = 0;
        pthread_threadid_np(t->thread, &tid);
        *threadId = (DWORD)tid;
    }
    return (HANDLE)t;
}

uintptr_t _beginthreadex(void *, unsigned stackSize, unsigned (*start)(void *), void *arg, unsigned flags,
                         unsigned *threadId)
{
    KThread *t = new (std::nothrow) KThread();
    if (!t) return 0;
    t->startEx = start;
    t->arg = arg;
    if (!spawn(stackSize, (flags & CREATE_SUSPENDED) != 0, t)) return 0;
    if (threadId) {
        uint64_t tid = 0;
        pthread_threadid_np(t->thread, &tid);
        *threadId = (unsigned)tid;
    }
    return (uintptr_t)t;
}

uintptr_t _beginthread(void (*start)(void *), unsigned stackSize, void *arg)
{
    KThread *t = new (std::nothrow) KThread();
    if (!t) return (uintptr_t)-1;
    t->startPlain = start;
    t->arg = arg;
    if (!spawn(stackSize, false, t)) return (uintptr_t)-1;
    /* _beginthread handles are closed automatically when the thread exits */
    pthread_mutex_lock(&g_klock);
    kunref_locked(t);
    pthread_mutex_unlock(&g_klock);
    return (uintptr_t)t;
}

static void exit_current(DWORD code)
{
    KThread *t = self_thread();
    if (t) {
        pthread_mutex_lock(&g_klock);
        t->exitCode = code;
        t->finished = true;
        kunref_locked(t);
        pthread_cond_broadcast(&g_kcond);
        pthread_mutex_unlock(&g_klock);
    }
    pthread_exit(NULL);
}
void _endthreadex(unsigned code) { exit_current(code); }
void _endthread(void) { exit_current(0); }
void ExitThread(DWORD code) { exit_current(code); }

DWORD ResumeThread(HANDLE h)
{
    KThread *t = (KThread *)kobj(h, K_THREAD);
    if (!t) return (DWORD)-1;
    pthread_mutex_lock(&g_klock);
    DWORD prev = t->started ? 0 : 1;
    t->started = true;
    pthread_cond_broadcast(&g_kcond);
    pthread_mutex_unlock(&g_klock);
    return prev;
}
DWORD SuspendThread(HANDLE) { return (DWORD)-1; }
BOOL TerminateThread(HANDLE, DWORD) { return FALSE; }

BOOL GetExitCodeThread(HANDLE h, DWORD *code)
{
    KThread *t = (KThread *)kobj(h, K_THREAD);
    if (!t || !code) return FALSE;
    pthread_mutex_lock(&g_klock);
    *code = t->finished ? t->exitCode : STILL_ACTIVE;
    pthread_mutex_unlock(&g_klock);
    return TRUE;
}

HANDLE GetCurrentThread(void) { return PSEUDO_CURRENT_THREAD; }
HANDLE GetCurrentProcess(void) { return PSEUDO_CURRENT_PROCESS; }
DWORD GetThreadId(HANDLE h)
{
    if (h == PSEUDO_CURRENT_THREAD) return GetCurrentThreadId();
    KThread *t = (KThread *)kobj(h, K_THREAD);
    if (!t) return 0;
    uint64_t tid = 0;
    pthread_threadid_np(t->thread, &tid);
    return (DWORD)tid;
}

BOOL SetThreadPriority(HANDLE h, int pri)
{
    KThread *t = (h == PSEUDO_CURRENT_THREAD) ? self_thread() : (KThread *)kobj(h, K_THREAD);
    if (t) t->priority = pri;
    return TRUE;
}
int GetThreadPriority(HANDLE h)
{
    KThread *t = (h == PSEUDO_CURRENT_THREAD) ? self_thread() : (KThread *)kobj(h, K_THREAD);
    return t ? t->priority : THREAD_PRIORITY_NORMAL;
}
DWORD_PTR SetThreadAffinityMask(HANDLE, DWORD_PTR) { return 1; }
DWORD SetThreadIdealProcessor(HANDLE, DWORD) { return 0; }
BOOL SwitchToThread(void) { sched_yield(); return TRUE; }
BOOL SetPriorityClass(HANDLE, DWORD) { return TRUE; }
DWORD GetPriorityClass(HANDLE) { return NORMAL_PRIORITY_CLASS; }

/* ---- TLS --------------------------------------------------------------------------------- */
DWORD TlsAlloc(void)
{
    pthread_key_t k;
    if (pthread_key_create(&k, NULL) != 0) return TLS_OUT_OF_INDEXES;
    return (DWORD)k;
}
BOOL TlsFree(DWORD i) { return pthread_key_delete((pthread_key_t)i) == 0; }
void *TlsGetValue(DWORD i) { return pthread_getspecific((pthread_key_t)i); }
BOOL TlsSetValue(DWORD i, void *v) { return pthread_setspecific((pthread_key_t)i, v) == 0; }

/* ========================================================================================== */
/* modules                                                                                    */
/* ========================================================================================== */
/* native port: Windows path -> host path ('\\' separators, case-insensitive names: hostpath.h).
 * A NULL path fails with ERROR_INVALID_PARAMETER (WP-CRT 8). */
static bool to_host_path(char *out, size_t cap, const char *in, int forWrite)
{
    if (!in) { SetLastError(ERROR_INVALID_PARAMETER); return false; }
    if (ltc_resolve_path(in, out, cap, forWrite) != 0) { SetLastError(206 /* ERROR_FILENAME_EXCED_RANGE */); return false; }
    return true;
}

HMODULE LoadLibraryA(const char *name)
{
    char path[PATH_MAX];
    if (!to_host_path(path, sizeof(path), name, 0)) return NULL;
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        /* "foo.dll" -> "foo.dylib" (same directory) */
        char *dot = strrchr(path, '.');
        if (dot && _stricmp(dot, ".dll") == 0 && (size_t)(dot - path) + 7 < sizeof(path)) {
            strcpy(dot, ".dylib");
            char dylib[PATH_MAX];
            h = dlopen(ltc_resolve_path(path, dylib, sizeof(dylib), 0) == 0 ? dylib : path, RTLD_NOW | RTLD_LOCAL);
        }
    }
    if (!h) SetLastError(126 /* ERROR_MOD_NOT_FOUND */);
    return (HMODULE)h;
}
HMODULE LoadLibraryW(const wchar_t *name)
{
    if (!name) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; } /* native port: WP-CRT 8 */
    char buf[PATH_MAX * 3];
    ltc_utf16_to_utf8(buf, sizeof(buf), name, (size_t)-1);
    return LoadLibraryA(buf);
}
BOOL FreeLibrary(HMODULE h) { return h && dlclose((void *)h) == 0; }
FARPROC GetProcAddress(HMODULE h, const char *name)
{
    if (!name || ((uintptr_t)name >> 16) == 0) return NULL; /* ordinals unsupported */
    void *handle = h ? (void *)h : dlopen(NULL, RTLD_NOW);
    return (FARPROC)dlsym(handle, name);
}
HMODULE GetModuleHandleA(const char *name)
{
    if (!name) return (HMODULE)dlopen(NULL, RTLD_NOW);
    char path[PATH_MAX];
    if (!to_host_path(path, sizeof(path), name, 0)) return NULL;
    void *h = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
    if (h) dlclose(h); /* keep the reference count unchanged, like GetModuleHandle */
    return (HMODULE)h;
}
DWORD GetModuleFileNameA(HMODULE h, char *buf, DWORD size)
{
    if (!buf || size == 0) return 0;
    char path[PATH_MAX];
    path[0] = 0;
    if (!h || h == (HMODULE)dlopen(NULL, RTLD_NOW)) {
        uint32_t n = sizeof(path);
        char raw[PATH_MAX];
        if (_NSGetExecutablePath(raw, &n) != 0 || !realpath(raw, path)) path[0] = 0;
    } else {
        /* find the image whose dlopen handle matches */
        for (uint32_t i = 0; i < _dyld_image_count(); ++i) {
            const char *img = _dyld_get_image_name(i);
            void *hi = dlopen(img, RTLD_NOW | RTLD_NOLOAD);
            if (hi) dlclose(hi);
            if (hi == (void *)h) { strncpy(path, img, sizeof(path) - 1); path[sizeof(path) - 1] = 0; break; }
        }
    }
    size_t n = strlen(path);
    if (n >= size) { memcpy(buf, path, size - 1); buf[size - 1] = 0; SetLastError(122); return size; }
    memcpy(buf, path, n + 1);
    return (DWORD)n;
}

/* ========================================================================================== */
/* directories, files                                                                         */
/* ========================================================================================== */
DWORD GetCurrentDirectoryA(DWORD size, char *buf)
{
    char tmp[PATH_MAX];
    if (!getcwd(tmp, sizeof(tmp))) return 0;
    size_t n = strlen(tmp);
    if (!buf || n + 1 > size) return (DWORD)(n + 1);
    memcpy(buf, tmp, n + 1);
    return (DWORD)n;
}
DWORD GetCurrentDirectoryW(DWORD size, wchar_t *buf)
{
    char tmp[PATH_MAX];
    if (!getcwd(tmp, sizeof(tmp))) return 0;
    size_t n = ltc_utf8_to_utf16(NULL, 0, tmp, (size_t)-1);
    if (!buf || n + 1 > size) return (DWORD)(n + 1);
    ltc_utf8_to_utf16(buf, size, tmp, (size_t)-1);
    return (DWORD)n;
}
BOOL SetCurrentDirectoryA(const char *path)
{
    char p[PATH_MAX];
    if (!to_host_path(p, sizeof(p), path, 0)) return FALSE;
    return chdir(p) == 0;
}
DWORD GetTempPathA(DWORD size, char *buf)
{
    const char *t = getenv("TMPDIR");
    if (!t || !*t) t = "/tmp/";
    size_t n = strlen(t);
    bool slash = t[n - 1] == '/';
    size_t need = n + (slash ? 0 : 1);
    if (!buf || need + 1 > size) return (DWORD)(need + 1);
    memcpy(buf, t, n);
    if (!slash) buf[n] = '/';
    buf[need] = 0;
    return (DWORD)need;
}
UINT GetTempFileNameA(const char *path, const char *prefix, UINT unique, char *out)
{
    if (!path || !out) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    char dir[PATH_MAX];
    if (!to_host_path(dir, sizeof(dir), path, 1)) return 0;
    size_t dn = strlen(dir);
    if (dn && dir[dn - 1] != '/') { dir[dn++] = '/'; dir[dn] = 0; }
    char pre[4] = {0, 0, 0, 0};
    for (int i = 0; prefix && i < 3 && prefix[i]; ++i) pre[i] = (prefix[i] == '/' || prefix[i] == '\\') ? '_' : prefix[i];
    if (unique) {
        snprintf(out, MAX_PATH, "%s%s%X.tmp", dir, pre, unique & 0xFFFF);
        return unique;
    }
    for (UINT u = ((UINT)getpid() ^ (UINT)time(NULL)) & 0xFFFF, tries = 0; tries < 0x10000; ++tries, u = (u + 1) & 0xFFFF) {
        if (!u) continue;
        snprintf(out, MAX_PATH, "%s%s%X.tmp", dir, pre, u);
        int fd = open(out, O_CREAT | O_EXCL | O_WRONLY, 0644);
        if (fd >= 0) { close(fd); return u; }
    }
    return 0;
}
BOOL CopyFileA(const char *src, const char *dst, BOOL failIfExists)
{
    char s[PATH_MAX], d[PATH_MAX];
    if (!to_host_path(s, sizeof(s), src, 0) || !to_host_path(d, sizeof(d), dst, 1)) return FALSE;
    FILE *in = fopen(s, "rb");
    if (!in) return FALSE;
    if (failIfExists && access(d, F_OK) == 0) { fclose(in); SetLastError(80); return FALSE; }
    FILE *out = fopen(d, "wb");
    if (!out) { fclose(in); return FALSE; }
    char buf[65536];
    size_t n;
    BOOL ok = TRUE;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { ok = FALSE; break; }
    fclose(in);
    if (fclose(out) != 0) ok = FALSE;
    return ok;
}
BOOL MoveFileA(const char *src, const char *dst)
{
    if (!src || !dst) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    /* compat rename (hostpath.cpp) has MoveFile semantics: resolved paths, no replacement */
    if (rename(src, dst) == 0) return TRUE;
    switch (errno) {
    case EEXIST: SetLastError(ERROR_ALREADY_EXISTS); break;
    case ENOENT: SetLastError(ERROR_FILE_NOT_FOUND); break;
    case ENOTDIR: SetLastError(ERROR_PATH_NOT_FOUND); break;
    case EXDEV: SetLastError(17 /* ERROR_NOT_SAME_DEVICE: MoveFile without MOVEFILE_COPY_ALLOWED */); break;
    default: SetLastError(ERROR_ACCESS_DENIED); break; /* EACCES, EPERM, ... */
    }
    return FALSE;
}
BOOL RemoveDirectoryA(const char *path)
{
    char p[PATH_MAX];
    if (!to_host_path(p, sizeof(p), path, 0)) return FALSE;
    return rmdir(p) == 0;
}

/* ---- FindFirstFile ------------------------------------------------------------------------- */
} /* extern "C" */
namespace {
struct KFind : KObj {
    DIR *dir;
    std::string dirPath, pattern;
    KFind() : KObj(K_FIND), dir(NULL) {}
    ~KFind() { if (dir) closedir(dir); }
};

void kdelete(KObj *o)
{
    uint32_t t = o->type;
    o->type = 0; /* stale handles are rejected by kobj() */
    switch (t) {
    case K_EVENT: delete (KEvent *)o; break;
    case K_MUTEX: delete (KMutex *)o; break;
    case K_SEM: delete (KSem *)o; break;
    case K_THREAD: delete (KThread *)o; break;
    case K_FIND: delete (KFind *)o; break;
    default: break;
    }
}

void unix_to_filetime(time_t t, FILETIME *ft)
{
    uint64_t v = ((uint64_t)t + 11644473600ull) * 10000000ull;
    ft->dwLowDateTime = (DWORD)v;
    ft->dwHighDateTime = (DWORD)(v >> 32);
}

bool find_next(KFind *f, WIN32_FIND_DATAA *d)
{
    struct dirent *e;
    while ((e = readdir(f->dir)) != NULL) {
        const char *pat = f->pattern.c_str();
        bool all = strcmp(pat, "*") == 0 || strcmp(pat, "*.*") == 0;
        if (!all && fnmatch(pat, e->d_name, FNM_CASEFOLD) != 0) continue;
        std::string full = f->dirPath + e->d_name;
        struct stat st;
        if (stat(full.c_str(), &st) != 0) continue;
        memset(d, 0, sizeof(*d));
        d->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        if (e->d_name[0] == '.' && strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
            d->dwFileAttributes |= FILE_ATTRIBUTE_HIDDEN;
        unix_to_filetime(st.st_ctime, &d->ftCreationTime);
        unix_to_filetime(st.st_atime, &d->ftLastAccessTime);
        unix_to_filetime(st.st_mtime, &d->ftLastWriteTime);
        d->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
        d->nFileSizeLow = (DWORD)st.st_size;
        strncpy(d->cFileName, e->d_name, MAX_PATH - 1);
        return true;
    }
    return false;
}
} /* namespace */
extern "C" {

HANDLE FindFirstFileA(const char *spec, WIN32_FIND_DATAA *data)
{
    if (!spec || !data) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
    char p[PATH_MAX];
    size_t i = 0;
    for (; spec[i] && i + 1 < sizeof(p); ++i) p[i] = spec[i] == '\\' ? '/' : spec[i];
    p[i] = 0;
    KFind *f = new (std::nothrow) KFind();
    if (!f) return INVALID_HANDLE_VALUE;
    char *slash = strrchr(p, '/');
    if (slash) {
        /* the directory is a real path (case-insensitive lookup), the pattern is fnmatch'ed */
        f->pattern = slash + 1;
        char dir[PATH_MAX];
        slash[1] = 0;
        f->dirPath = ltc_resolve_path(p, dir, sizeof(dir), 0) == 0 ? dir : p;
        if (f->dirPath.empty() || f->dirPath.back() != '/') f->dirPath += '/';
    }
    else { f->dirPath = ""; f->pattern = p; }
    f->dir = opendir(f->dirPath.empty() ? "." : f->dirPath.c_str());
    if (!f->dir || !find_next(f, data)) { kdelete(f); SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    return (HANDLE)f;
}
BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *data)
{
    KFind *f = (KFind *)kobj(h, K_FIND);
    if (!f || !data) return FALSE;
    if (!find_next(f, data)) { SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
    return TRUE;
}
static void find_a_to_w(const WIN32_FIND_DATAA *a, WIN32_FIND_DATAW *w)
{
    memset(w, 0, sizeof(*w));
    w->dwFileAttributes = a->dwFileAttributes;
    w->ftCreationTime = a->ftCreationTime;
    w->ftLastAccessTime = a->ftLastAccessTime;
    w->ftLastWriteTime = a->ftLastWriteTime;
    w->nFileSizeHigh = a->nFileSizeHigh;
    w->nFileSizeLow = a->nFileSizeLow;
    ltc_utf8_to_utf16(w->cFileName, MAX_PATH, a->cFileName, (size_t)-1);
}
HANDLE FindFirstFileW(const wchar_t *spec, WIN32_FIND_DATAW *data)
{
    if (!spec || !data) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; } /* WP-CRT 8 */
    char p[PATH_MAX * 3];
    ltc_utf16_to_utf8(p, sizeof(p), spec, (size_t)-1);
    WIN32_FIND_DATAA a;
    HANDLE h = FindFirstFileA(p, &a);
    if (h != INVALID_HANDLE_VALUE) find_a_to_w(&a, data);
    return h;
}
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *data)
{
    WIN32_FIND_DATAA a;
    if (!data || !FindNextFileA(h, &a)) return FALSE;
    find_a_to_w(&a, data);
    return TRUE;
}
BOOL FindClose(HANDLE h)
{
    KFind *f = (KFind *)kobj(h, K_FIND);
    if (!f) return FALSE;
    kdelete(f);
    return TRUE;
}

/* ---- .ini files ------------------------------------------------------------------------------ */
} /* extern "C" */
namespace {
std::string trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
bool read_lines(const char *file, std::vector<std::string> &lines)
{
    if (!file) return false;
    FILE *f = fopen(file, "rb"); /* compat fopen resolves the Windows path */
    if (!f) return false;
    char buf[4096];
    while (fgets(buf, sizeof(buf), f)) {
        std::string l(buf);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        lines.push_back(l);
    }
    fclose(f);
    return true;
}
/* finds key in section; returns true and the value */
bool ini_lookup(const char *file, const char *section, const char *key, std::string &value)
{
    std::vector<std::string> lines;
    if (!read_lines(file, lines)) return false;
    bool in = false;
    for (const std::string &raw : lines) {
        std::string l = trim(raw);
        if (l.empty() || l[0] == ';') continue;
        if (l[0] == '[') {
            size_t e = l.find(']');
            in = _stricmp(trim(l.substr(1, e == std::string::npos ? std::string::npos : e - 1)).c_str(), section) == 0;
            continue;
        }
        if (!in) continue;
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        if (_stricmp(trim(l.substr(0, eq)).c_str(), key) == 0) {
            value = trim(l.substr(eq + 1));
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
            return true;
        }
    }
    return false;
}
} /* namespace */
extern "C" {

static std::string w2s(const wchar_t *w)
{
    if (!w) return std::string();
    char tmp[4096];
    ltc_utf16_to_utf8(tmp, sizeof(tmp), w, (size_t)-1);
    return tmp;
}
UINT GetPrivateProfileIntW(const wchar_t *section, const wchar_t *key, int def, const wchar_t *file)
{
    if (!section || !key || !file) return (UINT)def;
    return GetPrivateProfileIntA(w2s(section).c_str(), w2s(key).c_str(), def, w2s(file).c_str());
}
DWORD GetPrivateProfileStringW(const wchar_t *section, const wchar_t *key, const wchar_t *def, wchar_t *out,
                               DWORD size, const wchar_t *file)
{
    if (!out || size == 0) return 0;
    char tmp[4096];
    std::string d = w2s(def);
    GetPrivateProfileStringA(section ? w2s(section).c_str() : NULL, key ? w2s(key).c_str() : NULL, d.c_str(), tmp,
                             sizeof(tmp), file ? w2s(file).c_str() : NULL);
    ltc_utf8_to_utf16(out, size, tmp, (size_t)-1);
    size_t n = 0;
    while (n < size && out[n]) ++n;
    return (DWORD)n;
}

UINT GetPrivateProfileIntA(const char *section, const char *key, int def, const char *file)
{
    std::string v;
    if (!section || !key || !file || !ini_lookup(file, section, key, v)) return (UINT)def;
    return (UINT)strtol(v.c_str(), NULL, 10);
}
DWORD GetPrivateProfileStringA(const char *section, const char *key, const char *def, char *out, DWORD size,
                               const char *file)
{
    if (!out || size == 0) return 0;
    std::string v;
    if (!section || !key || !file || !ini_lookup(file, section, key, v)) v = def ? def : "";
    size_t n = v.size() < size - 1 ? v.size() : size - 1;
    memcpy(out, v.data(), n);
    out[n] = 0;
    return (DWORD)n;
}
BOOL WritePrivateProfileStringA(const char *section, const char *key, const char *value, const char *file)
{
    if (!section || !file) return FALSE;
    std::vector<std::string> lines;
    read_lines(file, lines);
    std::vector<std::string> out;
    bool in = false, done = false, seen = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string l = trim(lines[i]);
        if (!l.empty() && l[0] == '[') {
            if (in && !done && key && value) { out.push_back(std::string(key) + "=" + value); done = true; }
            size_t e = l.find(']');
            in = _stricmp(trim(l.substr(1, e == std::string::npos ? std::string::npos : e - 1)).c_str(), section) == 0;
            if (in) seen = true;
            if (in && !key) continue; /* delete whole section */
            out.push_back(lines[i]);
            continue;
        }
        if (in) {
            if (!key) continue;
            size_t eq = l.find('=');
            if (eq != std::string::npos && _stricmp(trim(l.substr(0, eq)).c_str(), key) == 0) {
                if (value && !done) out.push_back(std::string(key) + "=" + value);
                done = true;
                continue;
            }
        }
        out.push_back(lines[i]);
    }
    if (key && value && !done) {
        if (!seen) out.push_back(std::string("[") + section + "]");
        else if (in) { /* section was last */ }
        out.push_back(std::string(key) + "=" + value);
    }
    FILE *f = fopen(file, "wb"); /* compat fopen resolves the Windows path */
    if (!f) return FALSE;
    for (const std::string &l : out) fprintf(f, "%s\r\n", l.c_str());
    fclose(f);
    return TRUE;
}

/* ========================================================================================== */
/* code pages                                                                                 */
/* ========================================================================================== */
int MultiByteToWideChar(UINT, DWORD, const char *src, int srclen, wchar_t *dst, int dstlen)
{
    if (!src) return 0;
    size_t n = srclen < 0 ? (size_t)-1 : (size_t)srclen;
    /* measure: count includes the terminator only when srclen == -1 (like Win32) */
    size_t need = ltc_utf8_to_utf16(NULL, 0, src, n);
    int total = (int)need + (srclen < 0 ? 1 : 0);
    if (dstlen == 0) return total;
    if (!dst || total > dstlen) { SetLastError(122 /* ERROR_INSUFFICIENT_BUFFER */); return 0; }
    if (srclen < 0) {
        ltc_utf8_to_utf16(dst, (size_t)dstlen, src, n);
    } else {
        /* no terminator is written when an explicit length is given */
        std::vector<wchar_t> tmp(need + 1);
        ltc_utf8_to_utf16(tmp.data(), need + 1, src, n);
        memcpy(dst, tmp.data(), need * sizeof(wchar_t));
    }
    return total;
}
int WideCharToMultiByte(UINT, DWORD, const wchar_t *src, int srclen, char *dst, int dstlen, const char *,
                        BOOL *useddef)
{
    if (useddef) *useddef = FALSE;
    if (!src) return 0;
    size_t n = srclen < 0 ? (size_t)-1 : (size_t)srclen;
    size_t need = ltc_utf16_to_utf8(NULL, 0, src, n);
    int total = (int)need + (srclen < 0 ? 1 : 0);
    if (dstlen == 0) return total;
    if (!dst || total > dstlen) { SetLastError(122); return 0; }
    if (srclen < 0) {
        ltc_utf16_to_utf8(dst, (size_t)dstlen, src, n);
    } else {
        std::vector<char> tmp(need + 1);
        ltc_utf16_to_utf8(tmp.data(), need + 1, src, n);
        memcpy(dst, tmp.data(), need);
    }
    return total;
}
UINT GetACP(void) { return CP_UTF8; }
int lstrlenA(const char *s) { return s ? (int)strlen(s) : 0; }
int lstrlenW(const wchar_t *s) { return s ? (int)wcslen(s) : 0; }
char *lstrcpynA(char *d, const char *s, int n)
{
    if (!d || n <= 0) return d;
    int i = 0;
    for (; s && i < n - 1 && s[i]; ++i) d[i] = s[i];
    d[i] = 0;
    return d;
}
wchar_t *lstrcpynW(wchar_t *d, const wchar_t *s, int n)
{
    if (!d || n <= 0) return d;
    int i = 0;
    for (; s && i < n - 1 && s[i]; ++i) d[i] = s[i];
    d[i] = 0;
    return d;
}
wchar_t *lstrcpyW(wchar_t *d, const wchar_t *s) { return wcscpy(d, s ? s : L""); }
wchar_t *lstrcatW(wchar_t *d, const wchar_t *s) { return wcscat(d, s ? s : L""); }
int lstrcmpW(const wchar_t *a, const wchar_t *b) { return wcscmp(a ? a : L"", b ? b : L""); }
int lstrcmpiW(const wchar_t *a, const wchar_t *b) { return _wcsicmp(a ? a : L"", b ? b : L""); }

/* ========================================================================================== */
/* system information                                                                         */
/* ========================================================================================== */
BOOL GetVersionExA(OSVERSIONINFOA *info)
{
    if (!info) return FALSE;
    DWORD sz = info->dwOSVersionInfoSize;
    info->dwMajorVersion = 6;
    info->dwMinorVersion = 1;
    info->dwBuildNumber = 7601;
    info->dwPlatformId = VER_PLATFORM_WIN32_NT;
    strcpy(info->szCSDVersion, "Service Pack 1");
    if (sz >= sizeof(OSVERSIONINFOEXA)) {
        OSVERSIONINFOEXA *ex = (OSVERSIONINFOEXA *)info;
        ex->wServicePackMajor = 1;
        ex->wServicePackMinor = 0;
        ex->wSuiteMask = 0;
        ex->wProductType = 1;
        ex->wReserved = 0;
    }
    return TRUE;
}

void GetSystemInfo(SYSTEM_INFO *si)
{
    if (!si) return;
    memset(si, 0, sizeof(*si));
    int n = 1;
    size_t len = sizeof(n);
    sysctlbyname("hw.logicalcpu", &n, &len, NULL, 0);
    si->wProcessorArchitecture = 12; /* PROCESSOR_ARCHITECTURE_ARM64 */
    si->dwPageSize = (DWORD)getpagesize();
    si->dwAllocationGranularity = 65536;
    si->dwNumberOfProcessors = (DWORD)n;
    si->dwActiveProcessorMask = n >= (int)(sizeof(DWORD_PTR) * 8) ? ~(DWORD_PTR)0 : (((DWORD_PTR)1 << n) - 1);
    si->lpMinimumApplicationAddress = (void *)0x10000;
    si->lpMaximumApplicationAddress = (void *)0x7FFFFFFEFFFF;
}

void GlobalMemoryStatus(MEMORYSTATUS *ms)
{
    if (!ms) return;
    uint64_t mem = 0;
    size_t len = sizeof(mem);
    sysctlbyname("hw.memsize", &mem, &len, NULL, 0);
    memset(ms, 0, sizeof(*ms));
    ms->dwLength = sizeof(*ms);
    ms->dwMemoryLoad = 50;
    ms->dwTotalPhys = (SIZE_T)mem;
    ms->dwAvailPhys = (SIZE_T)(mem / 2);
    ms->dwTotalPageFile = (SIZE_T)mem;
    ms->dwAvailPageFile = (SIZE_T)(mem / 2);
    ms->dwTotalVirtual = (SIZE_T)0x7FFE0000; /* what a 32-bit large-address-aware process sees */
    ms->dwAvailVirtual = (SIZE_T)0x60000000;
}

/* ========================================================================================== */
/* floating point control word                                                                */
/* ========================================================================================== */
/* The remembered control word lives in a pthread key slot (native port: was __thread, B28);
 * bit 32 marks "set on this thread", otherwise the MSVC default applies. */
static const unsigned int kFpcwDefault = _PC_53 | _RC_NEAR | _MCW_EM; /* MSVC default */

static unsigned int fp_current(void)
{
    uintptr_t slot = ltc_tls_get(LTC_TLS_FPCW);
    unsigned int t_fpcw = slot ? (unsigned int)slot : kFpcwDefault;
    unsigned int rc;
    switch (fegetround()) {
    case FE_DOWNWARD: rc = _RC_DOWN; break;
    case FE_UPWARD: rc = _RC_UP; break;
    case FE_TOWARDZERO: rc = _RC_CHOP; break;
    default: rc = _RC_NEAR; break;
    }
    return (t_fpcw & ~(unsigned)_MCW_RC) | rc;
}
unsigned int _controlfp(unsigned int newval, unsigned int mask)
{
    unsigned int cur = fp_current();
    if (mask) {
        cur = (cur & ~mask) | (newval & mask);
        ltc_tls_set(LTC_TLS_FPCW, (uintptr_t)cur | ((uintptr_t)1 << 32));
        if (mask & _MCW_RC) {
            switch (cur & _MCW_RC) {
            case _RC_DOWN: fesetround(FE_DOWNWARD); break;
            case _RC_UP: fesetround(FE_UPWARD); break;
            case _RC_CHOP: fesetround(FE_TOWARDZERO); break;
            default: fesetround(FE_TONEAREST); break;
            }
        }
    }
    return cur;
}
unsigned int _control87(unsigned int newval, unsigned int mask) { return _controlfp(newval, mask); }
errno_t _controlfp_s(unsigned int *current, unsigned int newval, unsigned int mask)
{
    unsigned int v = _controlfp(newval, mask);
    if (current) *current = v;
    return 0;
}
unsigned int _clearfp(void) { feclearexcept(FE_ALL_EXCEPT); return 0; }
unsigned int _statusfp(void) { return 0; }

} /* extern "C" */
