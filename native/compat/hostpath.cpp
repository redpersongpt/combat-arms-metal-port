// compat/hostpath.cpp - Windows paths on the host file system (see hostpath.h).
//
// native port (WP-CRT 9): the game and the engine open "Game\ETC\CartList.txt",
// "Profiles\player.txt", "engine.rez", ... with NTFS rules: '\' separators and case-insensitive
// names. ltc_resolve_path maps such a path to the spelling that exists on disk (it supersedes
// resolve_game_path in sound/src/snd_decode.cpp), and fopen/remove/rename below apply it to every
// call made from an image that links ltcompat.
#include "hostpath.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/attr.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// Test hook (tests/test_msvc_crt.cpp): behave as on a case-sensitive volume, where a name that
// differs only by case is a different entry, so the readdir fallback below is exercised on the
// case-insensitive volumes that macOS installs by default.
int g_simulate_case_sensitive = 0;

const size_t kNameMax = NAME_MAX * 3 + 1; // a component in UTF-8 (NAME_MAX counts UTF-16 units on APFS)

enum Lookup { FOUND, MISSING, STOP };

inline bool is_sep(char c) { return c == '/' || c == '\\'; }

// Does `path` exist, and how is its last component (`comp`) spelled on disk? getattrlist's
// ATTR_CMN_NAME returns the stored name even on case-insensitive volumes; FSOPT_NOFOLLOW keeps a
// final symbolic link's own name.
Lookup disk_name(const char *path, const char *comp, char *name, size_t cap)
{
    struct attrlist al;
    memset(&al, 0, sizeof(al));
    al.bitmapcount = ATTR_BIT_MAP_COUNT;
    al.commonattr = ATTR_CMN_NAME;
    struct {
        uint32_t length;
        attrreference_t name;
        char buf[kNameMax];
    } __attribute__((aligned(4), packed)) ab;
    size_t clen = strlen(comp);
    if (getattrlist(path, &al, &ab, sizeof(ab), FSOPT_NOFOLLOW) == 0) {
        const char *n = (const char *)&ab.name + ab.name.attr_dataoffset;
        size_t len = ab.name.attr_length ? strnlen(n, ab.name.attr_length) : 0;
        // A mount point reports its volume name and a hard link any of its names: only accept a
        // spelling that differs from the request by case.
        if (len == clen && len < cap && strncasecmp(n, comp, len) == 0) {
            if (__atomic_load_n(&g_simulate_case_sensitive, __ATOMIC_RELAXED) && strncmp(n, comp, len) != 0)
                return MISSING;
            memcpy(name, n, len);
            name[len] = 0;
        } else {
            memcpy(name, comp, clen + 1);
        }
        return FOUND;
    }
    if (errno == ENOENT) return MISSING;
    if (errno == ENOTSUP || errno == EINVAL) { // file system without ATTR_CMN_NAME
        struct stat st;
        if (lstat(path, &st) == 0) { memcpy(name, comp, clen + 1); return FOUND; }
        return errno == ENOENT ? MISSING : STOP;
    }
    return STOP; // ENOTDIR, EACCES, ELOOP, ...: nothing to resolve below this point
}

// Can directory `dir` hold names that differ only by case? On a case-insensitive volume (the
// macOS default) a failed exact lookup already proves that no case variant exists, so the
// directory scan is skipped there. pathconf is one system call, as cheap as the stat a per-volume
// cache would need. Unknown (-1) counts as case-sensitive.
bool case_sensitive_dir(const char *dir)
{
    if (__atomic_load_n(&g_simulate_case_sensitive, __ATOMIC_RELAXED)) return true;
    return pathconf(dir, _PC_CASE_SENSITIVE) != 0;
}

// Case-insensitive match for `comp` in directory `dir`. Several case variants (possible on a
// case-sensitive volume) resolve to the strcmp-smallest one, independent of readdir order.
bool scan_dir(const char *dir, const char *comp, char *name, size_t cap)
{
    DIR *d = opendir(dir);
    if (!d) return false;
    bool found = false;
    while (struct dirent *e = readdir(d)) {
        if (strcasecmp(e->d_name, comp) != 0) continue;
        if (found && strcmp(e->d_name, name) >= 0) continue;
        size_t len = strlen(e->d_name);
        if (len >= cap) continue;
        memcpy(name, e->d_name, len + 1);
        found = true;
    }
    closedir(d);
    return found;
}

// `cand` = resolved directory prefix (its first `dirlen` bytes, ending in '/' unless empty) +
// `comp`. On FOUND, `name` holds the component's on-disk spelling.
Lookup lookup(const char *cand, size_t dirlen, const char *comp, char *name, size_t cap)
{
    Lookup r = disk_name(cand, comp, name, cap);
    if (r != MISSING) return r;
    char dir[PATH_MAX];
    if (dirlen == 0) {
        dir[0] = '.';
        dir[1] = 0;
    } else {
        memcpy(dir, cand, dirlen);
        if (dirlen > 1) --dirlen; // drop the separator, but keep "/" for the root
        dir[dirlen] = 0;
    }
    return case_sensitive_dir(dir) && scan_dir(dir, comp, name, cap) ? FOUND : STOP;
}

} // namespace

extern "C" __attribute__((visibility("hidden"))) void ltc_hostpath_simulate_case_sensitive(int on)
{
    __atomic_store_n(&g_simulate_case_sensitive, on, __ATOMIC_RELAXED);
}

extern "C" int ltc_resolve_path(const char *in, char *out, size_t n, int forWrite)
{
    (void)forWrite; // reads and writes resolve the same way: see hostpath.h
    if (!in || !out || !n) return -1;

    char res[PATH_MAX];
    size_t r = 0;
    res[0] = 0;
    bool overflow = false;
    auto put = [&](const char *s, size_t len) {
        if (overflow || r + len >= sizeof(res)) { overflow = true; return; }
        memcpy(res + r, s, len);
        r += len;
        res[r] = 0;
    };

    const char *p = in;
    if (is_sep(*p)) {
        put("/", 1);
        while (is_sep(*p)) ++p;
    }
    bool resolving = true;
    while (*p && !overflow) {
        const char *e = p;
        while (*e && !is_sep(*e)) ++e;
        size_t clen = (size_t)(e - p);
        if (r && res[r - 1] != '/') put("/", 1);
        bool dot = (clen == 1 && p[0] == '.') || (clen == 2 && p[0] == '.' && p[1] == '.');
        if (resolving && !dot && clen < kNameMax) {
            char comp[kNameMax], name[kNameMax];
            memcpy(comp, p, clen);
            comp[clen] = 0;
            size_t dirlen = r;
            put(comp, clen); // res = candidate path
            if (overflow) break;
            Lookup l = lookup(res, dirlen, comp, name, sizeof(name));
            r = dirlen;
            res[r] = 0;
            if (l == FOUND) {
                put(name, strlen(name));
            } else {
                put(comp, clen);
                resolving = false; // the rest cannot exist: copy it as given
            }
        } else {
            put(p, clen);
        }
        p = e;
        if (*p) {
            while (is_sep(*p)) ++p;
            if (!*p) put("/", 1); // keep a trailing separator
        }
    }
    if (overflow || r + 1 > n) return -1;
    memcpy(out, res, r + 1);
    return 0;
}

// ---- libc names (MSVC semantics) -----------------------------------------------------------------
// Defined in ltcompat so that every fopen/remove/rename call in an image that links it binds here
// (ltcompat precedes libSystem on all link lines, like the 16-bit wide functions of wcrt16.cpp).
// Hidden: other images (system frameworks) keep libSystem's versions.
extern "C" {

// The NULL-argument diagnostic of crt_compat.cpp's CRT functions (MSVC raises the invalid
// parameter handler; compat reports it and fails with EINVAL).
static void ltc_null_arg(const char *fn)
{
    fprintf(stderr, "[compat] %s: null argument (MSVC would raise the invalid parameter handler)\n", fn);
    errno = EINVAL;
}

// Windows reports a denied operation as ERROR_ACCESS_DENIED, which the CRT maps to EACCES;
// macOS uses EPERM for some of them (sticky directories, immutable files).
static int ltc_fail_errno(void)
{
    if (errno == EPERM) errno = EACCES;
    return -1;
}

typedef FILE *(*ltc_fopen_fn)(const char *, const char *);

static ltc_fopen_fn ltc_libc_fopen(void)
{
    static ltc_fopen_fn s_fn;
    ltc_fopen_fn fn = __atomic_load_n(&s_fn, __ATOMIC_ACQUIRE);
    if (!fn) {
        // RTLD_NEXT from a two-level image searches the libraries it links: libSystem's fopen.
        fn = (ltc_fopen_fn)dlsym(RTLD_NEXT, "fopen");
        __atomic_store_n(&s_fn, fn, __ATOMIC_RELEASE);
    }
    return fn;
}

__attribute__((visibility("hidden"))) FILE *fopen(const char *__restrict path, const char *__restrict mode)
{
    ltc_fopen_fn libc_fopen = ltc_libc_fopen();
    if (!libc_fopen) { errno = ENOSYS; return NULL; }
    if (!path || !mode) { ltc_null_arg("fopen"); return NULL; } // MSVC: invalid parameter, NULL
    char p[PATH_MAX];
    int forWrite = strpbrk(mode, "wa+") != NULL;
    return libc_fopen(ltc_resolve_path(path, p, sizeof(p), forWrite) == 0 ? p : path, mode);
}

// MSVC remove() is DeleteFile + _dosmaperr: files only (a directory is ERROR_ACCESS_DENIED,
// EACCES). MSVC _unlink() is the same function (crt_compat.cpp calls this one).
__attribute__((visibility("hidden"))) int remove(const char *path)
{
    if (!path) { ltc_null_arg("remove"); return -1; }
    char p[PATH_MAX];
    if (ltc_resolve_path(path, p, sizeof(p), 0) != 0) { errno = ENAMETOOLONG; return -1; }
    struct stat st;
    if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode)) { errno = EACCES; return -1; }
    return unlink(p) == 0 ? 0 : ltc_fail_errno();
}

// MSVC rename() is MoveFile + _dosmaperr: it never replaces an existing target
// (ERROR_ALREADY_EXISTS -> EEXIST), but a name that only changes case is allowed.
__attribute__((visibility("hidden"))) int rename(const char *from, const char *to)
{
    if (!from || !to) { ltc_null_arg("rename"); return -1; }
    char a[PATH_MAX], b[PATH_MAX];
    if (ltc_resolve_path(from, a, sizeof(a), 0) != 0 || ltc_resolve_path(to, b, sizeof(b), 1) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (strcmp(a, b) == 0) {
        // the target resolved to the source itself: apply the requested spelling, if different
        const char *want = to + strlen(to);
        while (want > to && !is_sep(want[-1])) --want;
        char *have = strrchr(b, '/');
        have = have ? have + 1 : b;
        if (strcmp(have, want) == 0) return 0;
        if ((size_t)(have - b) + strlen(want) + 1 > sizeof(b)) { errno = ENAMETOOLONG; return -1; }
        strcpy(have, want);
        return renamex_np(a, b, 0) == 0 ? 0 : ltc_fail_errno();
    }
    if (renamex_np(a, b, RENAME_EXCL) == 0) return 0;
    if (errno == ENOTSUP || errno == EINVAL) { // file system without RENAME_EXCL
        struct stat st;
        if (lstat(b, &st) == 0) { errno = EEXIST; return -1; }
        return renameat(AT_FDCWD, a, AT_FDCWD, b) == 0 ? 0 : ltc_fail_errno();
    }
    return ltc_fail_errno(); // EEXIST stays EEXIST
}

} // extern "C"
