/*
 * win32_user.cpp - implementation of win32_user.h (C linkage).
 */
#include "crt_compat.h"
#include "win32_kernel.h"
#include "win32_user.h"
#include "win32_backend.h"

#include <deque>
#include <dlfcn.h>
#include <string>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <fcntl.h>
#include <limits.h>
#include <new>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <malloc/malloc.h>

namespace {
void to_posix(char *out, size_t cap, const char *in)
{
    size_t i = 0;
    for (; in[i] && i + 1 < cap; ++i) out[i] = in[i] == '\\' ? '/' : in[i];
    out[i] = 0;
}

/* File handles are tagged heap objects (distinct from the kernel objects of win32_kernel.cpp,
 * which only ever see them through CloseHandle -> see ltc_close_file_handle below). */
const uint32_t FILE_MAGIC = 0x46494c45; /* "FILE" */
struct FileH { uint32_t magic; int fd; };

FileH g_std[3] = { { FILE_MAGIC, 0 }, { FILE_MAGIC, 1 }, { FILE_MAGIC, 2 } };

FileH *fileh(HANDLE h)
{
    if (!h || h == INVALID_HANDLE_VALUE) return NULL;
    FileH *f = (FileH *)h;
    return f->magic == FILE_MAGIC ? f : NULL;
}

void unix_to_ft(time_t t, FILETIME *ft)
{
    uint64_t v = ((uint64_t)t + 11644473600ull) * 10000000ull;
    ft->dwLowDateTime = (DWORD)v;
    ft->dwHighDateTime = (DWORD)(v >> 32);
}

pthread_mutex_t g_msglock = PTHREAD_MUTEX_INITIALIZER;
std::deque<MSG> *g_msgs;
} /* namespace */

extern "C" {

/* Called by CloseHandle (win32_kernel.cpp) for handles it does not own. */
int ltc_close_file_handle(HANDLE h)
{
    FileH *f = fileh(h);
    if (!f) return 0;
    if (f >= &g_std[0] && f <= &g_std[2]) return 1; /* standard handles stay open */
    close(f->fd);
    f->magic = 0;
    delete f;
    return 1;
}

/* ========================================================================================== */
/* files                                                                                      */
/* ========================================================================================== */
HANDLE CreateFileA(const char *name, DWORD access, DWORD, void *, DWORD disp, DWORD, HANDLE)
{
    if (!name) return INVALID_HANDLE_VALUE;
    char p[PATH_MAX];
    to_posix(p, sizeof(p), name);
    int fl = 0;
    if ((access & GENERIC_READ) && (access & GENERIC_WRITE)) fl = O_RDWR;
    else if (access & GENERIC_WRITE) fl = O_WRONLY;
    else fl = O_RDONLY;
    switch (disp) {
    case CREATE_NEW: fl |= O_CREAT | O_EXCL; break;
    case CREATE_ALWAYS: fl |= O_CREAT | O_TRUNC; break;
    case OPEN_ALWAYS: fl |= O_CREAT; break;
    case TRUNCATE_EXISTING: fl |= O_TRUNC; break;
    default: break;
    }
    int fd = open(p, fl, 0644);
    if (fd < 0) { SetLastError(errno == ENOENT ? ERROR_FILE_NOT_FOUND : ERROR_ACCESS_DENIED); return INVALID_HANDLE_VALUE; }
    FileH *f = new (std::nothrow) FileH;
    if (!f) { close(fd); return INVALID_HANDLE_VALUE; }
    f->magic = FILE_MAGIC;
    f->fd = fd;
    return (HANDLE)f;
}
HANDLE CreateFileW(const wchar_t *name, DWORD access, DWORD share, void *sa, DWORD disp, DWORD flags, HANDLE t)
{
    if (!name) return INVALID_HANDLE_VALUE;
    char buf[PATH_MAX * 3];
    ltc_utf16_to_utf8(buf, sizeof(buf), name, (size_t)-1);
    return CreateFileA(buf, access, share, sa, disp, flags, t);
}
HANDLE GetStdHandle(DWORD which)
{
    switch (which) {
    case STD_INPUT_HANDLE: return (HANDLE)&g_std[0];
    case STD_OUTPUT_HANDLE: return (HANDLE)&g_std[1];
    case STD_ERROR_HANDLE: return (HANDLE)&g_std[2];
    default: return INVALID_HANDLE_VALUE;
    }
}
BOOL WriteConsoleA(HANDLE h, const void *buf, DWORD n, DWORD *written, void *)
{
    return WriteFile(h, buf, n, written, NULL);
}
BOOL WriteConsoleW(HANDLE h, const void *buf, DWORD n, DWORD *written, void *)
{
    std::wstring w((const wchar_t *)buf, n);
    char tmp[4096];
    size_t len = ltc_utf16_to_utf8(tmp, sizeof(tmp), w.c_str(), (size_t)-1);
    if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
    DWORD dummy;
    BOOL ok = WriteFile(h, tmp, (DWORD)len, &dummy, NULL);
    if (written) *written = ok ? n : 0;
    return ok;
}
HANDLE CreateFileMappingA(HANDLE, void *, DWORD, DWORD, DWORD, const char *) { SetLastError(50 /* ERROR_NOT_SUPPORTED */); return NULL; }
HANDLE CreateFileMappingW(HANDLE, void *, DWORD, DWORD, DWORD, const wchar_t *) { SetLastError(50); return NULL; }
HANDLE OpenFileMappingA(DWORD, BOOL, const char *) { SetLastError(2); return NULL; }
HANDLE OpenFileMappingW(DWORD, BOOL, const wchar_t *) { SetLastError(2); return NULL; }
void *MapViewOfFile(HANDLE, DWORD, DWORD, DWORD, SIZE_T) { return NULL; }
BOOL UnmapViewOfFile(const void *) { return FALSE; }

BOOL ReadFile(HANDLE h, void *buf, DWORD n, DWORD *nread, LPOVERLAPPED)
{
    FileH *f = fileh(h);
    if (nread) *nread = 0;
    if (!f) return FALSE;
    ssize_t r = read(f->fd, buf, n);
    if (r < 0) return FALSE;
    if (nread) *nread = (DWORD)r;
    return TRUE;
}
BOOL WriteFile(HANDLE h, const void *buf, DWORD n, DWORD *nwritten, LPOVERLAPPED)
{
    FileH *f = fileh(h);
    if (nwritten) *nwritten = 0;
    if (!f) return FALSE;
    ssize_t r = write(f->fd, buf, n);
    if (r < 0) return FALSE;
    if (nwritten) *nwritten = (DWORD)r;
    return TRUE;
}
DWORD GetFileSize(HANDLE h, DWORD *high)
{
    FileH *f = fileh(h);
    struct stat st;
    if (!f || fstat(f->fd, &st) != 0) return INVALID_FILE_SIZE;
    if (high) *high = (DWORD)((uint64_t)st.st_size >> 32);
    return (DWORD)st.st_size;
}
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER *size)
{
    FileH *f = fileh(h);
    struct stat st;
    if (!f || !size || fstat(f->fd, &st) != 0) return FALSE;
    size->QuadPart = st.st_size;
    return TRUE;
}
DWORD SetFilePointer(HANDLE h, LONG dist, LONG *high, DWORD method)
{
    FileH *f = fileh(h);
    if (!f) return INVALID_SET_FILE_POINTER;
    int64_t d = high ? (((int64_t)*high << 32) | (uint32_t)dist) : (int64_t)dist;
    int wh = method == FILE_CURRENT ? SEEK_CUR : method == FILE_END ? SEEK_END : SEEK_SET;
    off_t r = lseek(f->fd, d, wh);
    if (r < 0) return INVALID_SET_FILE_POINTER;
    if (high) *high = (LONG)((uint64_t)r >> 32);
    return (DWORD)r;
}
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER dist, LARGE_INTEGER *newpos, DWORD method)
{
    FileH *f = fileh(h);
    if (!f) return FALSE;
    int wh = method == FILE_CURRENT ? SEEK_CUR : method == FILE_END ? SEEK_END : SEEK_SET;
    off_t r = lseek(f->fd, dist.QuadPart, wh);
    if (r < 0) return FALSE;
    if (newpos) newpos->QuadPart = r;
    return TRUE;
}
BOOL SetEndOfFile(HANDLE h)
{
    FileH *f = fileh(h);
    if (!f) return FALSE;
    off_t pos = lseek(f->fd, 0, SEEK_CUR);
    return pos >= 0 && ftruncate(f->fd, pos) == 0;
}
BOOL FlushFileBuffers(HANDLE h)
{
    FileH *f = fileh(h);
    return f && fsync(f->fd) == 0;
}
BOOL GetFileTime(HANDLE h, FILETIME *c, FILETIME *a, FILETIME *w)
{
    FileH *f = fileh(h);
    struct stat st;
    if (!f || fstat(f->fd, &st) != 0) return FALSE;
    if (c) unix_to_ft(st.st_ctime, c);
    if (a) unix_to_ft(st.st_atime, a);
    if (w) unix_to_ft(st.st_mtime, w);
    return TRUE;
}
BOOL GetFileAttributesExA(const char *name, GET_FILEEX_INFO_LEVELS, void *info)
{
    if (!name || !info) return FALSE;
    char p[PATH_MAX];
    to_posix(p, sizeof(p), name);
    struct stat st;
    if (stat(p, &st) != 0) { SetLastError(ERROR_FILE_NOT_FOUND); return FALSE; }
    WIN32_FILE_ATTRIBUTE_DATA *d = (WIN32_FILE_ATTRIBUTE_DATA *)info;
    d->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    if (!(st.st_mode & S_IWUSR)) d->dwFileAttributes |= FILE_ATTRIBUTE_READONLY;
    unix_to_ft(st.st_ctime, &d->ftCreationTime);
    unix_to_ft(st.st_atime, &d->ftLastAccessTime);
    unix_to_ft(st.st_mtime, &d->ftLastWriteTime);
    d->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
    d->nFileSizeLow = (DWORD)st.st_size;
    return TRUE;
}
static void w2u(char *out, size_t cap, const wchar_t *in) { ltc_utf16_to_utf8(out, cap, in, (size_t)-1); }
BOOL GetFileAttributesExW(const wchar_t *name, GET_FILEEX_INFO_LEVELS lvl, void *info)
{
    if (!name) return FALSE;
    char b[PATH_MAX * 3];
    w2u(b, sizeof(b), name);
    return GetFileAttributesExA(b, lvl, info);
}
DWORD GetFileAttributesW(const wchar_t *name)
{
    if (!name) return INVALID_FILE_ATTRIBUTES;
    char b[PATH_MAX * 3];
    w2u(b, sizeof(b), name);
    return GetFileAttributesA(b);
}
BOOL CreateDirectoryW(const wchar_t *path, void *sa)
{
    if (!path) return FALSE;
    char b[PATH_MAX * 3];
    w2u(b, sizeof(b), path);
    return CreateDirectoryA(b, sa);
}
BOOL DeleteFileW(const wchar_t *path)
{
    if (!path) return FALSE;
    char b[PATH_MAX * 3];
    w2u(b, sizeof(b), path);
    return DeleteFileA(b);
}
BOOL FileTimeToSystemTime(const FILETIME *ft, SYSTEMTIME *st)
{
    if (!ft || !st) return FALSE;
    uint64_t v = ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
    uint64_t ms = v / 10000ull;
    time_t t = (time_t)(v / 10000000ull) - (time_t)11644473600ll;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    st->wYear = (WORD)(tmv.tm_year + 1900);
    st->wMonth = (WORD)(tmv.tm_mon + 1);
    st->wDayOfWeek = (WORD)tmv.tm_wday;
    st->wDay = (WORD)tmv.tm_mday;
    st->wHour = (WORD)tmv.tm_hour;
    st->wMinute = (WORD)tmv.tm_min;
    st->wSecond = (WORD)tmv.tm_sec;
    st->wMilliseconds = (WORD)(ms % 1000);
    return TRUE;
}
BOOL SystemTimeToFileTime(const SYSTEMTIME *st, FILETIME *ft)
{
    if (!st || !ft) return FALSE;
    struct tm tmv = {};
    tmv.tm_year = st->wYear - 1900;
    tmv.tm_mon = st->wMonth - 1;
    tmv.tm_mday = st->wDay;
    tmv.tm_hour = st->wHour;
    tmv.tm_min = st->wMinute;
    tmv.tm_sec = st->wSecond;
    time_t t = timegm(&tmv);
    uint64_t v = ((uint64_t)t + 11644473600ull) * 10000000ull + (uint64_t)st->wMilliseconds * 10000ull;
    ft->dwLowDateTime = (DWORD)v;
    ft->dwHighDateTime = (DWORD)(v >> 32);
    return TRUE;
}
BOOL FileTimeToLocalFileTime(const FILETIME *ft, FILETIME *local)
{
    if (!ft || !local) return FALSE;
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    int64_t v = (int64_t)(((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime) + (int64_t)lt.tm_gmtoff * 10000000ll;
    local->dwLowDateTime = (DWORD)v;
    local->dwHighDateTime = (DWORD)((uint64_t)v >> 32);
    return TRUE;
}
void GetSystemTimeAsFileTime(FILETIME *ft)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    uint64_t v = ((uint64_t)tv.tv_sec + 11644473600ull) * 10000000ull + (uint64_t)tv.tv_usec * 10ull;
    ft->dwLowDateTime = (DWORD)v;
    ft->dwHighDateTime = (DWORD)(v >> 32);
}
LONG CompareFileTime(const FILETIME *a, const FILETIME *b)
{
    uint64_t x = ((uint64_t)a->dwHighDateTime << 32) | a->dwLowDateTime;
    uint64_t y = ((uint64_t)b->dwHighDateTime << 32) | b->dwLowDateTime;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* ========================================================================================== */
/* memory                                                                                     */
/* ========================================================================================== */
static int prot_of(DWORD protect)
{
    switch (protect & 0xFF) {
    case PAGE_NOACCESS: return PROT_NONE;
    case PAGE_READONLY: return PROT_READ;
    case PAGE_EXECUTE: case PAGE_EXECUTE_READ: return PROT_READ | PROT_EXEC;
    case PAGE_EXECUTE_READWRITE: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: return PROT_READ | PROT_WRITE;
    }
}
void *VirtualAlloc(void *addr, SIZE_T size, DWORD type, DWORD protect)
{
    if (size == 0) return NULL;
    if (addr && (type & MEM_COMMIT) && !(type & MEM_RESERVE)) {
        /* commit inside an earlier reservation */
        return mprotect(addr, size, prot_of(protect)) == 0 ? addr : NULL;
    }
    int prot = (type & MEM_COMMIT) ? prot_of(protect) : PROT_NONE;
    void *p = mmap(addr, size, prot, MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
BOOL VirtualFree(void *addr, SIZE_T size, DWORD type)
{
    if (!addr) return FALSE;
    if (type & MEM_RELEASE) {
        /* Win32 requires size 0 (whole reservation); we do not track reservation sizes, so
         * callers must free what they allocated - query the VM region size instead. */
        if (size == 0) {
            mach_vm_size_t sz = 0;
            mach_vm_address_t a = (mach_vm_address_t)addr;
            vm_region_basic_info_data_64_t info;
            mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64;
            mach_port_t obj;
            if (mach_vm_region(mach_task_self(), &a, &sz, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &cnt, &obj) != KERN_SUCCESS)
                return FALSE;
            size = (SIZE_T)sz;
        }
        return munmap(addr, size) == 0;
    }
    if (type & MEM_DECOMMIT) return mprotect(addr, size, PROT_NONE) == 0 && madvise(addr, size, MADV_FREE) == 0;
    return FALSE;
}
BOOL VirtualProtect(void *addr, SIZE_T size, DWORD protect, DWORD *old)
{
    if (old) *old = PAGE_READWRITE;
    return mprotect(addr, size, prot_of(protect)) == 0;
}

HANDLE GetProcessHeap(void) { return (HANDLE)(intptr_t)0x48454150; /* "HEAP" */ }
HANDLE HeapCreate(DWORD, SIZE_T, SIZE_T) { return GetProcessHeap(); }
BOOL HeapDestroy(HANDLE) { return TRUE; }
void *HeapAlloc(HANDLE, DWORD flags, SIZE_T size)
{
    return (flags & HEAP_ZERO_MEMORY) ? calloc(1, size ? size : 1) : malloc(size ? size : 1);
}
void *HeapReAlloc(HANDLE, DWORD, void *p, SIZE_T size) { return realloc(p, size); }
BOOL HeapFree(HANDLE, DWORD, void *p) { free(p); return TRUE; }
SIZE_T HeapSize(HANDLE, DWORD, const void *p) { return p ? malloc_size(p) : (SIZE_T)-1; }
SIZE_T HeapCompact(HANDLE, DWORD) { return 0x7FFFFFFF; }
HLOCAL LocalAlloc(UINT flags, SIZE_T size) { return (flags & LMEM_ZEROINIT) ? calloc(1, size) : malloc(size); }
HLOCAL LocalFree(HLOCAL p) { free(p); return NULL; }
HGLOBAL GlobalAlloc(UINT flags, SIZE_T size) { return (flags & GMEM_ZEROINIT) ? calloc(1, size) : malloc(size); }
HGLOBAL GlobalFree(HGLOBAL p) { free(p); return NULL; }
void *GlobalLock(HGLOBAL p) { return p; }
BOOL GlobalUnlock(HGLOBAL) { return TRUE; }

/* ========================================================================================== */
/* process / errors / resources                                                               */
/* ========================================================================================== */
DWORD GetProcessId(HANDLE) { return (DWORD)getpid(); }
int MulDiv(int a, int b, int c)
{
    if (c == 0) return -1;
    int64_t r = (int64_t)a * b;
    /* round half away from zero, like Win32 */
    int64_t q = r / c, rem = r % c;
    if (2 * (rem < 0 ? -rem : rem) >= (c < 0 ? -(int64_t)c : (int64_t)c)) q += ((r < 0) == (c < 0)) ? 1 : -1;
    return (int)q;
}
static int fmt_datetime(const SYSTEMTIME *in, const char *fmt, char *buf, int n)
{
    SYSTEMTIME st;
    if (in) st = *in; else GetLocalTime(&st);
    std::string out;
    char tmp[16];
    for (const char *p = fmt; *p;) {
        char c = *p;
        int k = 1;
        while (p[k] == c) ++k;
        if (c == '\'') {
            const char *e = strchr(p + 1, '\'');
            if (!e) break;
            out.append(p + 1, e - p - 1);
            p = e + 1;
            continue;
        }
        tmp[0] = 0;
        switch (c) {
        case 'd': snprintf(tmp, sizeof(tmp), k >= 2 ? "%02u" : "%u", st.wDay); break;
        case 'M': snprintf(tmp, sizeof(tmp), k >= 2 ? "%02u" : "%u", st.wMonth); break;
        case 'y': snprintf(tmp, sizeof(tmp), k >= 3 ? "%04u" : "%02u", k >= 3 ? st.wYear : st.wYear % 100); break;
        case 'H': snprintf(tmp, sizeof(tmp), k >= 2 ? "%02u" : "%u", st.wHour); break;
        case 'h': snprintf(tmp, sizeof(tmp), k >= 2 ? "%02u" : "%u", st.wHour % 12 ? st.wHour % 12 : 12); break;
        case 'm': snprintf(tmp, sizeof(tmp), k >= 2 ? "%02u" : "%u", st.wMinute); break;
        case 's': snprintf(tmp, sizeof(tmp), k >= 2 ? "%02u" : "%u", st.wSecond); break;
        case 't': snprintf(tmp, sizeof(tmp), "%s", k >= 2 ? (st.wHour < 12 ? "AM" : "PM") : (st.wHour < 12 ? "A" : "P")); break;
        default: out.append(p, k); p += k; continue;
        }
        out += tmp;
        p += k;
    }
    if (n == 0) return (int)out.size() + 1;
    if (!buf || (int)out.size() + 1 > n) return 0;
    memcpy(buf, out.c_str(), out.size() + 1);
    return (int)out.size() + 1;
}
int GetDateFormatA(DWORD, DWORD flags, const SYSTEMTIME *st, const char *fmt, char *buf, int n)
{
    return fmt_datetime(st, fmt ? fmt : ((flags & DATE_LONGDATE) ? "dd MMMM yyyy" : "MM/dd/yyyy"), buf, n);
}
int GetTimeFormatA(DWORD, DWORD flags, const SYSTEMTIME *st, const char *fmt, char *buf, int n)
{
    return fmt_datetime(st, fmt ? fmt : ((flags & TIME_NOSECONDS) ? "HH:mm" : "HH:mm:ss"), buf, n);
}
BOOL IsDebuggerPresent(void) { return FALSE; }

DWORD FormatMessageA(DWORD flags, const void *source, DWORD msgId, DWORD, char *buf, DWORD size, va_list *args)
{
    std::string out;
    if (flags & FORMAT_MESSAGE_FROM_STRING) {
        const char *f = (const char *)source;
        DWORD_PTR argv[10] = {0};
        if (args && !(flags & FORMAT_MESSAGE_IGNORE_INSERTS)) {
            if (flags & FORMAT_MESSAGE_ARGUMENT_ARRAY) {
                const DWORD_PTR *arr = (const DWORD_PTR *)args;
                for (int i = 0; i < 9; ++i) argv[i + 1] = arr[i];
            } else {
                va_list ap;
                va_copy(ap, *args);
                for (int i = 0; i < 9 && f && strchr(f, '%'); ++i) {
                    /* only as many as the highest insert present */
                    char tag[3] = {'%', (char)('1' + i), 0};
                    if (!strstr(f, tag)) break;
                    argv[i + 1] = va_arg(ap, DWORD_PTR);
                }
                va_end(ap);
            }
        }
        for (const char *p = f; p && *p; ++p) {
            if (*p == '%' && p[1] >= '1' && p[1] <= '9') {
                int n = p[1] - '0';
                p += 1;
                const char *spec = "s";
                std::string fmtbuf;
                if (p[1] == '!') {
                    const char *e = strchr(p + 2, '!');
                    if (e) { fmtbuf.assign(p + 2, e - (p + 2)); spec = fmtbuf.c_str(); p = e; }
                }
                char tmp[512];
                std::string f2 = std::string("%") + spec;
                if (strchr(spec, 's')) snprintf(tmp, sizeof(tmp), f2.c_str(), argv[n] ? (const char *)argv[n] : "(null)");
                else snprintf(tmp, sizeof(tmp), f2.c_str(), (int)argv[n]);
                out += tmp;
            } else if (*p == '%' && p[1] == 'n') {
                out += "\r\n"; ++p;
            } else if (*p == '%' && p[1]) {
                out += p[1]; ++p;
            } else {
                out += *p;
            }
        }
    } else if (flags & FORMAT_MESSAGE_FROM_SYSTEM) {
        char tmp[256];
        snprintf(tmp, sizeof(tmp), "error %u", (unsigned)msgId);
        out = tmp;
    } else {
        return 0;
    }
    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) {
        char *p = (char *)malloc(out.size() + 1);
        if (!p) return 0;
        memcpy(p, out.c_str(), out.size() + 1);
        *(char **)buf = p;
        return (DWORD)out.size();
    }
    if (!buf || size == 0) return 0;
    size_t n = out.size() < size - 1 ? out.size() : size - 1;
    memcpy(buf, out.data(), n);
    buf[n] = 0;
    return (DWORD)n;
}

HRSRC FindResourceA(HMODULE, const char *, const char *) { return NULL; }
HGLOBAL LoadResource(HMODULE, HRSRC) { return NULL; }
void *LockResource(HGLOBAL) { return NULL; }
DWORD SizeofResource(HMODULE, HRSRC) { return 0; }
int LoadStringA(HINSTANCE, UINT, char *buf, int max)
{
    if (buf && max > 0) buf[0] = 0;
    return 0;
}

void RaiseException(DWORD code, DWORD, DWORD, const ULONG_PTR *)
{
    fprintf(stderr, "RaiseException(0x%08X): no SEH on this platform, aborting\n", (unsigned)code);
    abort();
}

/* ========================================================================================== */
/* user32: stubs (no window system) unless the executable provides a backend (win32_backend.h)  */
/* ========================================================================================== */
static const LTCompatUser32Backend *ltc_lookup_backend(void)
{
    const LTCompatUser32Backend *b = (const LTCompatUser32Backend *)dlsym(RTLD_DEFAULT, "ltcompat_user32_backend");
    /* any version >= 1 whose v1 part is complete; newer entries are checked one by one
     * (LTCOMPAT_USER32_BACKEND_HAS). (Images built before v2 required version == 1 exactly: they
     * reject a v2 backend - see win32_backend.h.) */
    if (b && (b->version < 1 || b->size < offsetof(LTCompatUser32Backend, ReleaseCapture) + sizeof(b->ReleaseCapture)))
        b = NULL;
    return b;
}
const LTCompatUser32Backend *ltcompat_GetUser32Backend(void)
{
    static const LTCompatUser32Backend *s_backend = ltc_lookup_backend();   /* (thread-safe init) */
    return s_backend;
}
/* forward to the backend entry `fn` if there is one */
#define LTC_FWD(fn, args) do { const LTCompatUser32Backend *b_ = ltcompat_GetUser32Backend(); \
                               if (LTCOMPAT_USER32_BACKEND_HAS(b_, fn)) return b_->fn args; } while (0)

BOOL PeekMessageA(MSG *msg, HWND wnd, UINT min, UINT max, UINT remove)
{
    LTC_FWD(PeekMessageA, (msg, wnd, min, max, remove));
    pthread_mutex_lock(&g_msglock);
    BOOL found = FALSE;
    if (g_msgs) {
        for (size_t i = 0; i < g_msgs->size(); ++i) {
            const MSG &m = (*g_msgs)[i];
            if ((min == 0 && max == 0) || (m.message >= min && m.message <= max)) {
                if (msg) *msg = m;
                if (remove & PM_REMOVE) g_msgs->erase(g_msgs->begin() + (long)i);
                found = TRUE;
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_msglock);
    return found;
}
BOOL GetMessageA(MSG *msg, HWND wnd, UINT min, UINT max)
{
    while (!PeekMessageA(msg, wnd, min, max, PM_REMOVE)) usleep(1000);
    return msg->message != WM_QUIT;
}
BOOL TranslateMessage(const MSG *msg) { LTC_FWD(TranslateMessage, (msg)); return FALSE; }
LRESULT DispatchMessageA(const MSG *msg) { LTC_FWD(DispatchMessageA, (msg)); return 0; }
BOOL PostMessageA(HWND wnd, UINT message, WPARAM w, LPARAM l)
{
    LTC_FWD(PostMessageA, (wnd, message, w, l));
    pthread_mutex_lock(&g_msglock);
    if (!g_msgs) g_msgs = new std::deque<MSG>();
    MSG m = {};
    m.hwnd = wnd;
    m.message = message;
    m.wParam = w;
    m.lParam = l;
    m.time = GetTickCount();
    g_msgs->push_back(m);
    pthread_mutex_unlock(&g_msglock);
    return TRUE;
}
BOOL PostThreadMessageA(DWORD, UINT message, WPARAM w, LPARAM l) { return PostMessageA(NULL, message, w, l); }
LRESULT SendMessageA(HWND wnd, UINT msg, WPARAM w, LPARAM l) { LTC_FWD(SendMessageA, (wnd, msg, w, l)); return 0; }
void PostQuitMessage(int code) { PostMessageA(NULL, WM_QUIT, (WPARAM)code, 0); }

BOOL ShowWindow(HWND wnd, int cmd) { LTC_FWD(ShowWindow, (wnd, cmd)); return FALSE; }
BOOL IsIconic(HWND wnd) { LTC_FWD(IsIconic, (wnd)); return FALSE; }
BOOL IsWindow(HWND wnd) { return wnd != NULL; }
BOOL IsWindowVisible(HWND wnd) { LTC_FWD(IsWindowVisible, (wnd)); return wnd != NULL; }
BOOL SetWindowPos(HWND wnd, HWND after, int x, int y, int cx, int cy, UINT flags)
{
    LTC_FWD(SetWindowPos, (wnd, after, x, y, cx, cy, flags));
    return TRUE;
}
BOOL MoveWindow(HWND wnd, int x, int y, int w, int h, BOOL)
{
    return SetWindowPos(wnd, NULL, x, y, w, h, 0x0004 /* SWP_NOZORDER */);
}
BOOL AdjustWindowRect(RECT *, DWORD, BOOL) { return TRUE; }
BOOL AdjustWindowRectEx(RECT *, DWORD, BOOL, DWORD) { return TRUE; }
BOOL GetClientRect(HWND wnd, RECT *r) { LTC_FWD(GetClientRect, (wnd, r)); if (r) memset(r, 0, sizeof(*r)); return FALSE; }
BOOL GetWindowRect(HWND wnd, RECT *r) { LTC_FWD(GetWindowRect, (wnd, r)); if (r) memset(r, 0, sizeof(*r)); return FALSE; }
BOOL ClientToScreen(HWND wnd, POINT *p) { LTC_FWD(ClientToScreen, (wnd, p)); return TRUE; }
BOOL ScreenToClient(HWND wnd, POINT *p) { LTC_FWD(ScreenToClient, (wnd, p)); return TRUE; }
HWND GetForegroundWindow(void) { LTC_FWD(GetForegroundWindow, ()); return NULL; }
HWND GetActiveWindow(void) { LTC_FWD(GetForegroundWindow, ()); return NULL; }
HWND GetFocus(void) { LTC_FWD(GetForegroundWindow, ()); return NULL; }
HWND SetFocus(HWND wnd) { LTC_FWD(SetFocus, (wnd)); return NULL; }
BOOL SetForegroundWindow(HWND wnd) { const LTCompatUser32Backend *b = ltcompat_GetUser32Backend(); if (LTCOMPAT_USER32_BACKEND_HAS(b, SetFocus)) { b->SetFocus(wnd); return TRUE; } return FALSE; }
BOOL UpdateWindow(HWND) { return TRUE; }
BOOL InvalidateRect(HWND, const RECT *, BOOL) { return TRUE; }
HDC BeginPaint(HWND, PAINTSTRUCT *ps) { if (ps) memset(ps, 0, sizeof(*ps)); return NULL; }
BOOL EndPaint(HWND, const PAINTSTRUCT *) { return TRUE; }
BOOL DestroyWindow(HWND wnd) { LTC_FWD(DestroyWindow, (wnd)); return TRUE; }
BOOL SetWindowTextA(HWND wnd, const char *text) { LTC_FWD(SetWindowTextA, (wnd, text)); return TRUE; }
int GetSystemMetrics(int index)
{
    LTC_FWD(GetSystemMetrics, (index));
    if (index == SM_CXSCREEN) return 1280;
    if (index == SM_CYSCREEN) return 800;
    return 0;
}
LONG_PTR GetWindowLongPtrA(HWND wnd, int index) { LTC_FWD(GetWindowLongPtrA, (wnd, index)); return 0; }
LONG_PTR SetWindowLongPtrA(HWND wnd, int index, LONG_PTR value) { LTC_FWD(SetWindowLongPtrA, (wnd, index, value)); return 0; }
/* 32-bit variants: fine for styles; a window procedure needs the LONG_PTR ones on LP64. */
LONG GetWindowLongA(HWND wnd, int index) { return (LONG)GetWindowLongPtrA(wnd, index); }
LONG SetWindowLongA(HWND wnd, int index, LONG value) { return (LONG)SetWindowLongPtrA(wnd, index, (LONG_PTR)value); }
LRESULT CallWindowProcA(WNDPROC proc, HWND wnd, UINT msg, WPARAM w, LPARAM l)
{
    return proc ? proc(wnd, msg, w, l) : DefWindowProcA(wnd, msg, w, l);
}
LRESULT DefWindowProcA(HWND wnd, UINT msg, WPARAM w, LPARAM l) { LTC_FWD(DefWindowProcA, (wnd, msg, w, l)); return 0; }
BOOL RegisterHotKey(HWND, int, UINT, UINT) { return FALSE; }
BOOL UnregisterHotKey(HWND, int) { return TRUE; }
SHORT GetAsyncKeyState(int vk) { LTC_FWD(GetAsyncKeyState, (vk)); return 0; }
SHORT GetKeyState(int vk) { LTC_FWD(GetKeyState, (vk)); return 0; }
BOOL GetKeyboardState(BYTE *state) { LTC_FWD(GetKeyboardState, (state)); if (state) memset(state, 0, 256); return TRUE; }
BOOL GetCursorPos(POINT *p) { LTC_FWD(GetCursorPos, (p)); if (p) { p->x = 0; p->y = 0; } return TRUE; }
BOOL SetCursorPos(int x, int y) { LTC_FWD(SetCursorPos, (x, y)); return TRUE; }
int ShowCursor(BOOL show) { LTC_FWD(ShowCursor, (show)); return show ? 0 : -1; }
HCURSOR SetCursor(HCURSOR) { return NULL; }
HCURSOR LoadCursorA(HINSTANCE, const char *) { return NULL; }
BOOL ClipCursor(const RECT *r) { LTC_FWD(ClipCursor, (r)); return TRUE; }
HWND SetCapture(HWND wnd) { LTC_FWD(SetCapture, (wnd)); return NULL; }
BOOL ReleaseCapture(void) { LTC_FWD(ReleaseCapture, ()); return TRUE; }

/* timers: without a message loop there is nothing that could deliver WM_TIMER -> fail */
UINT_PTR SetTimer(HWND wnd, UINT_PTR id, UINT elapse, TIMERPROC fn) { LTC_FWD(SetTimer, (wnd, id, elapse, fn)); return 0; }
BOOL KillTimer(HWND wnd, UINT_PTR id) { LTC_FWD(KillTimer, (wnd, id)); return FALSE; }

/* clipboard: without a backend there is none (OpenClipboard fails, so callers skip it) */
BOOL OpenClipboard(HWND wnd) { LTC_FWD(OpenClipboard, (wnd)); return FALSE; }
BOOL CloseClipboard(void) { LTC_FWD(CloseClipboard, ()); return FALSE; }
BOOL EmptyClipboard(void) { LTC_FWD(EmptyClipboard, ()); return FALSE; }
HANDLE GetClipboardData(UINT fmt) { LTC_FWD(GetClipboardData, (fmt)); return NULL; }
HANDLE SetClipboardData(UINT fmt, HANDLE data) { LTC_FWD(SetClipboardData, (fmt, data)); return NULL; }
BOOL IsClipboardFormatAvailable(UINT fmt) { LTC_FWD(IsClipboardFormatAvailable, (fmt)); return FALSE; }

/* keyboard layout */
UINT MapVirtualKeyA(UINT code, UINT type) { LTC_FWD(MapVirtualKeyA, (code, type)); return 0; }
int ToUnicode(UINT vk, UINT scan, const BYTE *state, wchar_t *out, int n, UINT flags)
{
    LTC_FWD(ToUnicode, (vk, scan, state, out, n, flags));
    return 0;
}
#undef LTC_FWD

/* UTF-16 unit -> the single-byte "ANSI" character ToAscii reports (Windows: the layout's code
 * page; Western layouts = CP1252, a superset of Latin-1 in 0xA0..0xFF). '?' if unmappable, like
 * WideCharToMultiByte's default character. */
static BYTE ltc_to_cp1252(unsigned c)
{
    static const unsigned short k80[32] = {   /* CP1252 0x80..0x9F */
        0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
        0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };
    if (c < 0x80 || (c >= 0xA0 && c <= 0xFF)) return (BYTE)c;
    for (int i = 0; i < 32; ++i)
        if (k80[i] && k80[i] == c) return (BYTE)(0x80 + i);
    return '?';
}
int ToAscii(UINT vk, UINT scan, const BYTE *state, WORD *out, UINT flags)
{
    wchar_t buf[4];
    int n = ToUnicode(vk, scan, state, buf, 4, flags);
    if (n == 0) return 0;
    /* Windows writes the characters as bytes into the WORD buffer (at most 2) */
    BYTE *b = (BYTE *)out;
    int count = n < 0 ? 1 : (n > 2 ? 2 : n);
    for (int i = 0; i < count; ++i) b[i] = ltc_to_cp1252((unsigned)(unsigned short)buf[i]);
    return n < 0 ? -1 : count;   /* dead key: -1 (spacing accent in out[0]) */
}

/* ========================================================================================== */
/* gdi32 (failing stubs)                                                                      */
/* ========================================================================================== */
HDC GetDC(HWND) { return NULL; }
int ReleaseDC(HWND, HDC) { return 1; }
HDC CreateCompatibleDC(HDC) { return NULL; }
BOOL DeleteDC(HDC) { return TRUE; }
HGDIOBJ SelectObject(HDC, HGDIOBJ) { return NULL; }
BOOL DeleteObject(HGDIOBJ) { return TRUE; }
HBITMAP CreateDIBSection(HDC, const BITMAPINFO *, UINT, void **bits, HANDLE, DWORD)
{
    if (bits) *bits = NULL;
    return NULL;
}
BOOL BitBlt(HDC, int, int, int, int, HDC, int, int, DWORD) { return FALSE; }
HFONT CreateFontIndirectA(const LOGFONTA *) { return NULL; }
HFONT CreateFontA(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, const char *) { return NULL; }
int AddFontResourceA(const char *) { return 0; }
int AddFontResourceExA(const char *, DWORD, void *) { return 0; }
BOOL RemoveFontResourceA(const char *) { return FALSE; }
BOOL RemoveFontResourceExA(const char *, DWORD, void *) { return FALSE; }
BOOL GetTextMetricsA(HDC, TEXTMETRICA *tm) { if (tm) memset(tm, 0, sizeof(*tm)); return FALSE; }
COLORREF SetTextColor(HDC, COLORREF) { return 0; }
COLORREF SetBkColor(HDC, COLORREF) { return 0; }
int SetBkMode(HDC, int) { return 0; }
BOOL TextOutA(HDC, int, int, const char *, int) { return FALSE; }
BOOL GetTextExtentPoint32A(HDC, const char *, int, SIZE *sz) { if (sz) { sz->cx = 0; sz->cy = 0; } return FALSE; }
BOOL GetTextExtentPoint32W(HDC, const wchar_t *, int, SIZE *sz) { if (sz) { sz->cx = 0; sz->cy = 0; } return FALSE; }
BOOL GetCharABCWidthsA(HDC, UINT, UINT, ABC *) { return FALSE; }
BOOL GetTextMetricsW(HDC, TEXTMETRICW *tm) { if (tm) memset(tm, 0, sizeof(*tm)); return FALSE; }
int GetTextFaceA(HDC, int n, char *name) { if (name && n > 0) name[0] = 0; return 0; }
int SetMapMode(HDC, int) { return 0; }
BOOL GdiFlush(void) { return TRUE; }
int StretchDIBits(HDC, int, int, int, int, int, int, int, int, const void *, const BITMAPINFO *, UINT, DWORD) { return 0; }
int SetDIBitsToDevice(HDC, int, int, DWORD, DWORD, int, int, UINT, UINT, const void *, const BITMAPINFO *, UINT) { return 0; }
DWORD GetGlyphOutlineA(HDC, UINT, UINT, GLYPHMETRICS *, DWORD, void *, const MAT2 *) { return GDI_ERROR; }
DWORD GetGlyphOutlineW(HDC, UINT, UINT, GLYPHMETRICS *, DWORD, void *, const MAT2 *) { return GDI_ERROR; }

} /* extern "C" */

/* ---- locale info (win32_ime.h): one fixed locale, US English, code page = ACP (UTF-8) ---------- */
static const char *ltcompat_locale_str(LCTYPE type)
{
    switch (type & 0xffff) {
    case LOCALE_SLANGUAGE:            return "English (United States)";
    case LOCALE_SABBREVLANGNAME:      return "ENU";
    case LOCALE_IDEFAULTANSICODEPAGE: return "65001";
    case LOCALE_IDEFAULTCODEPAGE:     return "437";
    case LOCALE_SISO639LANGNAME:      return "en";
    case LOCALE_SISO3166CTRYNAME:     return "US";
    default:                          return NULL;
    }
}

int GetLocaleInfoA(DWORD lcid, LCTYPE type, char *data, int cch)
{
    (void)lcid;
    const char *s = ltcompat_locale_str(type);
    if (!s) return 0;
    int n = (int)strlen(s) + 1;
    if (cch == 0) return n;
    if (!data || cch < n) return 0;
    memcpy(data, s, n);
    return n;
}

int GetLocaleInfoW(DWORD lcid, LCTYPE type, wchar_t *data, int cch)
{
    (void)lcid;
    const char *s = ltcompat_locale_str(type);
    if (!s) return 0;
    int n = (int)strlen(s) + 1;
    if (cch == 0) return n;
    if (!data || cch < n) return 0;
    for (int i = 0; i < n; ++i) data[i] = (wchar_t)(unsigned char)s[i];
    return n;
}
