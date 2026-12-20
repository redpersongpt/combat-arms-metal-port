// win32_shell.cpp - see win32_shell.h.
#include "win32types.h"
#include "wcrt16.h"
#include "crt_compat.h"
#include "win32_kernel.h"
#include "win32_user.h"
#include "win32_shell.h"
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <ctype.h>
#include <dlfcn.h>
#include <limits.h>
#include <time.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_types.h>
#include <net/route.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <mutex>
#include <string>
#include <vector>
#include "hostpath.h"

static std::string ltc_narrow(const wchar_t *w)
{
    std::string s;
    if (!w) return s;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return s;
    s.resize((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, NULL, NULL);
    s.resize(strlen(s.c_str()));
    return s;
}

static std::string ltc_hostpath(const char *p)
{
    std::string s(p ? p : "");
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == '\\') s[i] = '/';
    return s;
}

// ---- ShellExecute: LaunchServices ---------------------------------------------------------------
// CoreFoundation/CoreServices are looked up at run time (like CoreGraphics below), so ltcompat
// does not add frameworks to every link.
namespace {
struct LtcLaunchServices {
    typedef void *(*CreateWithBytesFn)(void *alloc, const unsigned char *bytes, long len, uint32_t enc, void *base);
    typedef void *(*CreateFromPathFn)(void *alloc, const unsigned char *buf, long len, unsigned char isDir);
    typedef void (*ReleaseFn)(const void *);
    typedef unsigned char (*CopyResourcePropertyFn)(void *url, const void *key, void *valuePtr, void **error);
    typedef int32_t (*OpenFn)(void *url, void **launched);
    CreateWithBytesFn createWithBytes;
    CreateFromPathFn createFromPath;
    ReleaseFn release;
    CopyResourcePropertyFn copyResourceProperty;
    const void *const *booleanTrue;     // &kCFBooleanTrue
    const void *const *isApplicationKey; // &kCFURLIsApplicationKey ...
    const void *const *isPackageKey;
    const void *const *isAliasFileKey;
    OpenFn open;
    bool ok;
};

const LtcLaunchServices &ltc_launch_services()
{
    static LtcLaunchServices ls = [] {
        LtcLaunchServices l = {};
        void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY | RTLD_LOCAL);
        void *cs = dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_LAZY | RTLD_LOCAL);
        if (cf) {
            l.createWithBytes = (LtcLaunchServices::CreateWithBytesFn)dlsym(cf, "CFURLCreateWithBytes");
            l.createFromPath = (LtcLaunchServices::CreateFromPathFn)dlsym(cf, "CFURLCreateFromFileSystemRepresentation");
            l.release = (LtcLaunchServices::ReleaseFn)dlsym(cf, "CFRelease");
            l.copyResourceProperty = (LtcLaunchServices::CopyResourcePropertyFn)dlsym(cf, "CFURLCopyResourcePropertyForKey");
            l.booleanTrue = (const void *const *)dlsym(cf, "kCFBooleanTrue");
            l.isApplicationKey = (const void *const *)dlsym(cf, "kCFURLIsApplicationKey");
            l.isPackageKey = (const void *const *)dlsym(cf, "kCFURLIsPackageKey");
            l.isAliasFileKey = (const void *const *)dlsym(cf, "kCFURLIsAliasFileKey");
        }
        if (cs) l.open = (LtcLaunchServices::OpenFn)dlsym(cs, "LSOpenCFURLRef");
        l.ok = l.createWithBytes && l.createFromPath && l.release && l.copyResourceProperty && l.booleanTrue &&
               l.isApplicationKey && l.isPackageKey && l.isAliasFileKey && l.open;
        return l;
    }();
    return ls;
}

const uint32_t kLtcCFStringEncodingUTF8 = 0x08000100;
const uintptr_t kLtcShellOK = 42;   // ShellExecute success: any value > 32

bool ltc_ieq(const char *a, const char *b) { return strcasecmp(a ? a : "", b) == 0; }

// "http:", "https:", "file:" ... (a one-letter scheme is a drive letter: "C:\x")
std::string ltc_url_scheme(const std::string &s)
{
    size_t i = 0;
    while (i < s.size() && (isalnum((unsigned char)s[i]) || s[i] == '+' || s[i] == '-' || s[i] == '.')) ++i;
    if (i < 2 || i >= s.size() || s[i] != ':' || !isalpha((unsigned char)s[0])) return std::string();
    std::string sch = s.substr(0, i);
    for (char &c : sch) c = (char)tolower((unsigned char)c);
    return sch;
}

// file:///path, file://localhost/path, file:/path -> /path (percent-decoded); other hosts (UNC
// shares on Windows) and drive letters ("file:///C:/...") give an empty string
std::string ltc_file_url_path(const std::string &url)
{
    std::string rest = url.substr(5);   // after "file:"
    if (rest.compare(0, 2, "//") == 0) {
        size_t slash = rest.find('/', 2);
        std::string host = rest.substr(2, slash == std::string::npos ? std::string::npos : slash - 2);
        if (!host.empty() && strcasecmp(host.c_str(), "localhost") != 0) return std::string();
        rest = slash == std::string::npos ? std::string("/") : rest.substr(slash);
    }
    size_t cut = rest.find_first_of("?#");
    if (cut != std::string::npos) rest.resize(cut);
    std::string out;
    for (size_t i = 0; i < rest.size(); ++i) {
        if (rest[i] == '%' && i + 2 < rest.size() && isxdigit((unsigned char)rest[i + 1]) && isxdigit((unsigned char)rest[i + 2])) {
            out += (char)strtol(rest.substr(i + 1, 2).c_str(), NULL, 16);
            i += 2;
        } else
            out += rest[i];
    }
    if (out.empty() || out[0] != '/' || out.find('\0') != std::string::npos) return std::string();
    if (out.size() >= 3 && isalpha((unsigned char)out[1]) && out[2] == ':') return std::string();   // /C:/...
    return out;
}

// Would opening this (resolved, existing) local file or folder launch a program? ShellExecute
// here only opens documents and folders: Windows programs cannot run, and macOS ones (application
// bundles and other packages, installers, Terminal scripts, Automator workflows, executables,
// and aliases or location files that could point at one) are never started from game data.
bool ltc_launches_program(const char *abs, const struct stat &st)
{
    static const char *const kExt[] = {
        // Windows programs and shortcuts
        ".exe", ".com", ".bat", ".cmd", ".pif", ".scr", ".lnk", ".msi", ".vbs", ".js", ".url",
        // macOS: applications/packages, Terminal and Automator, installers, Java, profiles, links
        ".app", ".command", ".terminal", ".tool", ".workflow", ".action", ".pkg", ".mpkg", ".jar",
        ".mobileconfig", ".prefpane", ".saver", ".fileloc", ".webloc", ".inetloc" };
    const char *base = strrchr(abs, '/');
    base = base ? base + 1 : abs;
    const char *dot = strrchr(base, '.');
    if (dot && dot != base)
        for (const char *e : kExt)
            if (strcasecmp(dot, e) == 0) return true;
    // what LaunchServices knows: applications, packages (bundles open their application or
    // installer), Finder aliases
    const LtcLaunchServices &ls = ltc_launch_services();
    if (ls.ok) {
        void *url = ls.createFromPath(NULL, (const unsigned char *)abs, (long)strlen(abs), S_ISDIR(st.st_mode) ? 1 : 0);
        if (!url) return true;
        bool hit = false;
        const void *const *keys[] = { ls.isApplicationKey, ls.isPackageKey, ls.isAliasFileKey };
        for (const void *const *k : keys) {
            const void *v = NULL;
            if (ls.copyResourceProperty(url, *k, &v, NULL) && v) {
                hit = hit || v == *ls.booleanTrue;
                ls.release(v);
            }
        }
        ls.release(url);
        if (hit) return true;
    } else if (S_ISDIR(st.st_mode) && dot && dot != base) {
        return true;   // no LaunchServices to ask: a folder with an extension may be a package
    }
    // executables: Terminal runs an extension-less executable file whatever it holds; with an
    // extension, a script (#!) or a Mach-O binary is refused, a document is opened (files on
    // FAT/exFAT volumes all carry execute bits)
    if (S_ISREG(st.st_mode) && (st.st_mode & (S_IXUSR | S_IXGRP | S_IXOTH))) {
        if (!dot || dot == base) return true;
        unsigned char m[4] = { 0 };
        FILE *f = fopen(abs, "rb");
        size_t n = f ? fread(m, 1, sizeof(m), f) : 0;
        if (f) fclose(f);
        if (n >= 2 && m[0] == '#' && m[1] == '!') return true;
        if (n == 4) {
            uint32_t be = ((uint32_t)m[0] << 24) | ((uint32_t)m[1] << 16) | ((uint32_t)m[2] << 8) | m[3];
            if (be == 0xFEEDFACEu || be == 0xFEEDFACFu || be == 0xCEFAEDFEu || be == 0xCFFAEDFEu ||
                be == 0xCAFEBABEu || be == 0xBEBAFECAu)
                return true;
        }
    }
    return false;
}
} // namespace

HINSTANCE ShellExecuteA(HWND, const char *op, const char *file, const char *params, const char *dir, int)
{
    // verbs: "open" (the game's "OPEN"), "explore", or none (the default verb, i.e. open)
    if (op && *op && !ltc_ieq(op, "open") && !ltc_ieq(op, "explore")) {
        fprintf(stderr, "[ltcompat] ShellExecute(%s, %s): verb not supported\n", op, file ? file : "");
        return (HINSTANCE)(uintptr_t)SE_ERR_NOASSOC;
    }
    if (!file || !*file) return (HINSTANCE)(uintptr_t)SE_ERR_FNF;
    std::string target(file), scheme = ltc_url_scheme(target);
    if (!scheme.empty() && scheme != "http" && scheme != "https" && scheme != "file") {
        fprintf(stderr, "[ltcompat] ShellExecute(open, %s): scheme not supported\n", file);
        return (HINSTANCE)(uintptr_t)SE_ERR_NOASSOC;
    }
    // local targets: paths, and file: URLs (which get exactly the same checks)
    bool isLocal = scheme.empty() || scheme == "file";
    bool isDir = false;
    if (isLocal) {
        // a document or folder (relative to lpDirectory, else the working directory); no programs
        std::vector<char> host;
        if (scheme == "file") {
            std::string p = ltc_file_url_path(target);
            if (p.empty()) {
                fprintf(stderr, "[ltcompat] ShellExecute(open, %s): not a local file URL\n", file);
                return (HINSTANCE)(uintptr_t)SE_ERR_FNF;
            }
            host.assign(p.begin(), p.end());
            host.push_back('\0');
        } else {
            std::string p = target;
            if (p.size() >= 2 && p[1] == ':') {
                fprintf(stderr, "[ltcompat] ShellExecute(open, %s): no drive letters\n", file);
                return (HINSTANCE)(uintptr_t)SE_ERR_FNF;
            }
            if (p[0] != '\\' && p[0] != '/' && dir && *dir) p = std::string(dir) + "/" + p;
            host.resize(p.size() + 4096);
            if (ltc_resolve_path(p.c_str(), host.data(), host.size(), 0) != 0) return (HINSTANCE)(uintptr_t)SE_ERR_FNF;
        }
        char abs[PATH_MAX];
        struct stat st;
        if (!realpath(host.data(), abs) || stat(abs, &st) != 0) return (HINSTANCE)(uintptr_t)SE_ERR_FNF;
        isDir = S_ISDIR(st.st_mode);
        if (ltc_launches_program(abs, st)) {
            fprintf(stderr, "[ltcompat] ShellExecute(open, %s): programs are not launched\n", file);
            return (HINSTANCE)(uintptr_t)SE_ERR_NOASSOC;
        }
        target = abs;
    }
    if (params && *params)
        fprintf(stderr, "[ltcompat] ShellExecute(open, %s): parameters \"%s\" ignored\n", file, params);
    const char *dry = getenv("LTCOMPAT_SHELLEXECUTE_DRYRUN");
    if (dry && *dry && strcmp(dry, "0") != 0) {
        fprintf(stderr, "[ltcompat] ShellExecute(open, %s): dry run, not opened\n", target.c_str());
        return (HINSTANCE)kLtcShellOK;
    }
    const LtcLaunchServices &ls = ltc_launch_services();
    if (!ls.ok) return (HINSTANCE)(uintptr_t)SE_ERR_NOASSOC;
    void *url = isLocal ? ls.createFromPath(NULL, (const unsigned char *)target.c_str(), (long)target.size(), isDir ? 1 : 0)
                        : ls.createWithBytes(NULL, (const unsigned char *)target.c_str(), (long)target.size(),
                                             kLtcCFStringEncodingUTF8, NULL);
    if (!url) return (HINSTANCE)(uintptr_t)SE_ERR_FNF;
    int32_t err = ls.open(url, NULL);
    ls.release(url);
    if (err != 0) {
        fprintf(stderr, "[ltcompat] ShellExecute(open, %s): LSOpenCFURLRef error %d\n", target.c_str(), (int)err);
        return (HINSTANCE)(uintptr_t)SE_ERR_NOASSOC;
    }
    return (HINSTANCE)kLtcShellOK;
}

HINSTANCE ShellExecuteW(HWND h, const wchar_t *op, const wchar_t *file, const wchar_t *params, const wchar_t *dir, int show)
{
    return ShellExecuteA(h, ltc_narrow(op).c_str(), ltc_narrow(file).c_str(), ltc_narrow(params).c_str(),
                         ltc_narrow(dir).c_str(), show);
}

BOOL ShellExecuteExA(SHELLEXECUTEINFOA *info)
{
    if (!info) return FALSE;
    info->hInstApp = ShellExecuteA(info->hwnd, info->lpVerb, info->lpFile, info->lpParameters, info->lpDirectory, info->nShow);
    info->hProcess = NULL;   // nothing is a child process of ours
    return (uintptr_t)info->hInstApp > 32;
}

BOOL ShellExecuteExW(SHELLEXECUTEINFOW *info)
{
    if (!info) return FALSE;
    info->hInstApp = ShellExecuteW(info->hwnd, info->lpVerb, info->lpFile, info->lpParameters, info->lpDirectory, info->nShow);
    info->hProcess = NULL;
    return (uintptr_t)info->hInstApp > 32;
}

BOOL PathFileExistsA(const char *path)
{
    return path && access(ltc_hostpath(path).c_str(), F_OK) == 0;
}

BOOL PathFileExistsW(const wchar_t *path) { return path && PathFileExistsA(ltc_narrow(path).c_str()); }

BOOL PathMatchSpecA(const char *file, const char *spec)
{
    if (!file || !spec) return FALSE;
    // spec may be a ';'-separated list; "*.*" matches everything (as in compat _findfirst)
    std::string all(spec);
    size_t pos = 0;
    while (pos <= all.size()) {
        size_t e = all.find(';', pos);
        std::string one = all.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        while (!one.empty() && one[0] == ' ') one.erase(0, 1);
        if (one == "*.*" || fnmatch(one.c_str(), file, FNM_CASEFOLD) == 0) return TRUE;
        if (e == std::string::npos) break;
        pos = e + 1;
    }
    return FALSE;
}

BOOL PathMatchSpecW(const wchar_t *file, const wchar_t *spec)
{
    return PathMatchSpecA(ltc_narrow(file).c_str(), ltc_narrow(spec).c_str());
}

size_t _mbstrlen(const char *s)
{
    // number of characters (UTF-8 code points)
    size_t n = 0;
    for (; s && *s; ++s)
        if (((unsigned char)*s & 0xC0) != 0x80) ++n;
    return n;
}

unsigned char *_mbsncpy(unsigned char *d, const unsigned char *s, size_t n)
{
    return (unsigned char *)strncpy((char *)d, (const char *)s, n);
}


RPC_STATUS UuidCreate(UUID *uuid)
{
    if (!uuid) return 1;
    arc4random_buf(uuid, sizeof(*uuid));
    uuid->Data3 = (unsigned short)((uuid->Data3 & 0x0FFF) | 0x4000);
    uuid->Data4[0] = (unsigned char)((uuid->Data4[0] & 0x3F) | 0x80);
    return RPC_S_OK;
}

// ---- network adapter (GetAdaptersInfo, UuidCreateSequential) -----------------------------------
namespace {
struct LtcAdapter {
    char name[IFNAMSIZ];
    unsigned index;
    unsigned char mac[6];
    bool realMac;         // false: no Ethernet-type interface, fixed locally administered address
    char ip[16], mask[16], gateway[16];
};

// Default IPv4 route's gateway on interface `ifindex` (routing table dump, NET_RT_FLAGS).
bool ltc_default_gateway(unsigned ifindex, char out[16])
{
    int mib[6] = { CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_GATEWAY };
    size_t len = 0;
    if (sysctl(mib, 6, NULL, &len, NULL, 0) != 0 || len == 0) return false;
    std::vector<char> buf(len);
    if (sysctl(mib, 6, buf.data(), &len, NULL, 0) != 0) return false;
    for (size_t off = 0; off + sizeof(rt_msghdr) <= len;) {
        const rt_msghdr *rtm = (const rt_msghdr *)(buf.data() + off);
        if (rtm->rtm_msglen == 0) break;
        const sockaddr *addrs[RTAX_MAX] = {};
        const char *sp = (const char *)(rtm + 1), *end = buf.data() + off + rtm->rtm_msglen;
        for (int i = 0; i < RTAX_MAX && sp < end; ++i) {
            if (!(rtm->rtm_addrs & (1 << i))) continue;
            const sockaddr *sa = (const sockaddr *)sp;
            addrs[i] = sa;
            size_t l = sa->sa_len ? (size_t)((sa->sa_len + 3) & ~3) : 4;   // Darwin: 32-bit aligned
            sp += l;
        }
        off += rtm->rtm_msglen;
        const sockaddr_in *dst = (const sockaddr_in *)addrs[RTAX_DST];
        const sockaddr_in *gw = (const sockaddr_in *)addrs[RTAX_GATEWAY];
        const sockaddr *nm = addrs[RTAX_NETMASK];
        bool zeroMask = !nm || nm->sa_len < 8 || ((const sockaddr_in *)nm)->sin_addr.s_addr == 0;
        if (dst && dst->sin_family == AF_INET && dst->sin_addr.s_addr == 0 && zeroMask &&
            gw && gw->sin_family == AF_INET && rtm->rtm_index == ifindex)
            return inet_ntop(AF_INET, &gw->sin_addr, out, 16) != NULL;
    }
    return false;
}

// The primary network interface's hardware address from IOKit (IOEthernetInterface with
// IOPrimaryInterface = en0, the built-in Ethernet or Wi-Fi port; IOMACAddress of its controller).
// macOS hides link-layer addresses from getifaddrs for ordinary processes (02:00:00:00:00:00), so
// that is only the fallback. IOKit/CoreFoundation are looked up at run time.
bool ltc_iokit_primary_mac(unsigned char mac[6], char bsd[IFNAMSIZ])
{
    typedef unsigned int io_obj;   // io_object_t / io_iterator_t (mach_port_t)
    void *iokit = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_LAZY | RTLD_LOCAL);
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY | RTLD_LOCAL);
    if (!iokit || !cf) return false;
    void *(*serviceMatching)(const char *) = (void *(*)(const char *))dlsym(iokit, "IOServiceMatching");
    int (*getMatching)(unsigned int, void *, io_obj *) = (int (*)(unsigned int, void *, io_obj *))dlsym(iokit, "IOServiceGetMatchingServices");
    io_obj (*iterNext)(io_obj) = (io_obj (*)(io_obj))dlsym(iokit, "IOIteratorNext");
    int (*getParent)(io_obj, const char *, io_obj *) = (int (*)(io_obj, const char *, io_obj *))dlsym(iokit, "IORegistryEntryGetParentEntry");
    void *(*createProp)(io_obj, void *, void *, unsigned int) = (void *(*)(io_obj, void *, void *, unsigned int))dlsym(iokit, "IORegistryEntryCreateCFProperty");
    int (*objRelease)(io_obj) = (int (*)(io_obj))dlsym(iokit, "IOObjectRelease");
    void *(*dictCreate)(void *, long, const void *, const void *) = (void *(*)(void *, long, const void *, const void *))dlsym(cf, "CFDictionaryCreateMutable");
    void (*dictSet)(void *, const void *, const void *) = (void (*)(void *, const void *, const void *))dlsym(cf, "CFDictionarySetValue");
    void *(*strCreate)(void *, const char *, uint32_t) = (void *(*)(void *, const char *, uint32_t))dlsym(cf, "CFStringCreateWithCString");
    bool (*strGet)(const void *, char *, long, uint32_t) = (bool (*)(const void *, char *, long, uint32_t))dlsym(cf, "CFStringGetCString");
    void (*release)(const void *) = (void (*)(const void *))dlsym(cf, "CFRelease");
    unsigned long (*typeOf)(const void *) = (unsigned long (*)(const void *))dlsym(cf, "CFGetTypeID");
    unsigned long (*dataType)(void) = (unsigned long (*)(void))dlsym(cf, "CFDataGetTypeID");
    unsigned long (*stringType)(void) = (unsigned long (*)(void))dlsym(cf, "CFStringGetTypeID");
    long (*dataLen)(const void *) = (long (*)(const void *))dlsym(cf, "CFDataGetLength");
    const unsigned char *(*dataPtr)(const void *) = (const unsigned char *(*)(const void *))dlsym(cf, "CFDataGetBytePtr");
    const void *const *boolTrue = (const void *const *)dlsym(cf, "kCFBooleanTrue");
    const void *keyCB = dlsym(cf, "kCFTypeDictionaryKeyCallBacks");
    const void *valCB = dlsym(cf, "kCFTypeDictionaryValueCallBacks");
    if (!serviceMatching || !getMatching || !iterNext || !getParent || !createProp || !objRelease || !dictCreate ||
        !dictSet || !strCreate || !strGet || !release || !typeOf || !dataType || !stringType || !dataLen || !dataPtr ||
        !boolTrue || !keyCB || !valCB)
        return false;
    const uint32_t utf8 = 0x08000100;   // kCFStringEncodingUTF8
    void *match = serviceMatching("IOEthernetInterface");
    void *prop = dictCreate(NULL, 0, keyCB, valCB);
    void *kPrimary = strCreate(NULL, "IOPrimaryInterface", utf8);
    void *kMatch = strCreate(NULL, "IOPropertyMatch", utf8);
    void *kMac = strCreate(NULL, "IOMACAddress", utf8);
    void *kBsd = strCreate(NULL, "BSD Name", utf8);
    bool found = false;
    if (match && prop && kPrimary && kMatch && kMac && kBsd) {
        dictSet(prop, kPrimary, *boolTrue);
        dictSet(match, kMatch, prop);
        io_obj it = 0;
        int kr = getMatching(0 /* kIOMainPortDefault */, match, &it);   // consumes `match`
        match = NULL;
        if (kr == 0) {
            for (io_obj svc; !found && (svc = iterNext(it)) != 0; objRelease(svc)) {
                io_obj ctrl = 0;
                if (getParent(svc, "IOService", &ctrl) != 0) continue;
                const void *data = createProp(ctrl, kMac, NULL, 0);
                if (data && typeOf(data) == dataType() && dataLen(data) == 6) {
                    memcpy(mac, dataPtr(data), 6);
                    found = (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) != 0;
                }
                if (data) release(data);
                objRelease(ctrl);
                const void *name = createProp(svc, kBsd, NULL, 0);
                if (!name || typeOf(name) != stringType() || !strGet(name, bsd, IFNAMSIZ, utf8)) strlcpy(bsd, "en0", IFNAMSIZ);
                if (name) release(name);
            }
            objRelease(it);
        }
    }
    if (match) release(match);
    if (prop) release(prop);
    if (kPrimary) release(kPrimary);
    if (kMatch) release(kMatch);
    if (kMac) release(kMac);
    if (kBsd) release(kBsd);
    return found;
}

// The adapter's identity, looked up once: IOKit's primary interface, else getifaddrs (en0, else
// the first Ethernet-type interface whose address is not hidden), else a fixed locally
// administered address (then UuidCreateSequential reports RPC_S_UUID_LOCAL_ONLY, like rpcrt4
// without a network card).
struct LtcHwAddr { char name[IFNAMSIZ]; unsigned char mac[6]; bool real; };
const LtcHwAddr &ltc_hw_addr()
{
    static const LtcHwAddr hw = [] {
        LtcHwAddr h = {};
        if (ltc_iokit_primary_mac(h.mac, h.name)) { h.real = true; return h; }
        struct ifaddrs *list = NULL;
        if (getifaddrs(&list) == 0) {
            int best = 0;   // 2: en0, 1: other Ethernet-type
            for (struct ifaddrs *cur = list; cur; cur = cur->ifa_next) {
                if (!cur->ifa_addr || cur->ifa_addr->sa_family != AF_LINK || (cur->ifa_flags & IFF_LOOPBACK)) continue;
                const sockaddr_dl *sdl = (const sockaddr_dl *)cur->ifa_addr;
                if (sdl->sdl_type != IFT_ETHER || sdl->sdl_alen != 6) continue;
                const unsigned char *m = (const unsigned char *)LLADDR(sdl);
                static const unsigned char kHidden[6] = { 0x02, 0, 0, 0, 0, 0 };
                if (!(m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) || memcmp(m, kHidden, 6) == 0) continue;
                int rank = strcmp(cur->ifa_name, "en0") == 0 ? 2 : 1;
                if (rank <= best) continue;
                best = rank;
                strlcpy(h.name, cur->ifa_name, sizeof(h.name));
                memcpy(h.mac, m, 6);
                h.real = true;
            }
            freeifaddrs(list);
        }
        if (!h.real) {
            static const unsigned char kFallback[6] = { 0x02, 0xCA, 0x00, 0x00, 0x00, 0x01 };
            memcpy(h.mac, kFallback, 6);
            strlcpy(h.name, "en0", sizeof(h.name));
        }
        return h;
    }();
    return hw;
}

void ltc_primary_adapter(LtcAdapter *a)
{
    memset(a, 0, sizeof(*a));
    const LtcHwAddr &hw = ltc_hw_addr();
    strlcpy(a->name, hw.name, sizeof(a->name));
    memcpy(a->mac, hw.mac, 6);
    a->realMac = hw.real;
    strcpy(a->ip, "0.0.0.0");
    strcpy(a->mask, "0.0.0.0");
    strcpy(a->gateway, "0.0.0.0");
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) == 0) {
        for (struct ifaddrs *cur = list; cur; cur = cur->ifa_next) {
            if (!cur->ifa_addr || cur->ifa_addr->sa_family != AF_INET || strcmp(cur->ifa_name, a->name) != 0) continue;
            inet_ntop(AF_INET, &((const sockaddr_in *)cur->ifa_addr)->sin_addr, a->ip, sizeof(a->ip));
            if (cur->ifa_netmask)
                inet_ntop(AF_INET, &((const sockaddr_in *)cur->ifa_netmask)->sin_addr, a->mask, sizeof(a->mask));
            break;
        }
        freeifaddrs(list);
    }
    a->index = if_nametoindex(a->name);
    if (a->index) ltc_default_gateway(a->index, a->gateway);
}
} // namespace

DWORD GetAdaptersInfo(PIP_ADAPTER_INFO info, ULONG *len)
{
    if (!len) return ERROR_INVALID_PARAMETER;
    if (!info || *len < sizeof(IP_ADAPTER_INFO)) {
        *len = (ULONG)sizeof(IP_ADAPTER_INFO);
        return ERROR_BUFFER_OVERFLOW;
    }
    LtcAdapter a;
    ltc_primary_adapter(&a);
    memset(info, 0, sizeof(*info));
    info->Next = NULL;
    snprintf(info->AdapterName, sizeof(info->AdapterName), "%s", a.name);
    snprintf(info->Description, sizeof(info->Description), "Ethernet adapter (%s)", a.name);
    info->AddressLength = 6;
    memcpy(info->Address, a.mac, 6);
    info->Index = a.index;
    info->Type = MIB_IF_TYPE_ETHERNET;
    info->CurrentIpAddress = NULL;
    strlcpy(info->IpAddressList.IpAddress.String, a.ip, sizeof(info->IpAddressList.IpAddress.String));
    strlcpy(info->IpAddressList.IpMask.String, a.mask, sizeof(info->IpAddressList.IpMask.String));
    strlcpy(info->GatewayList.IpAddress.String, a.gateway, sizeof(info->GatewayList.IpAddress.String));
    strlcpy(info->GatewayList.IpMask.String, "255.255.255.255", sizeof(info->GatewayList.IpMask.String));
    *len = (ULONG)sizeof(IP_ADAPTER_INFO);
    return ERROR_SUCCESS;
}

// RFC 4122 version 1: 60-bit count of 100 ns intervals since 1582-10-15, a 14-bit clock sequence
// (random per process) and the adapter's MAC as the node, like rpcrt4's UuidCreateSequential
// (whose last 6 bytes the login code reads back as the MAC address).
RPC_STATUS UuidCreateSequential(UUID *uuid)
{
    [[clang::no_destroy]] static std::mutex s_lock;   // native port: usable during static teardown (see wsa_events.cpp g_lock)
    static uint64_t s_last = 0;
    static uint16_t s_clockSeq = 0;
    static bool s_init = false;
    if (!uuid) return 1;
    LtcAdapter a;
    ltc_primary_adapter(&a);
    uint64_t ts;
    uint16_t seq;
    {
        std::lock_guard<std::mutex> g(s_lock);
        if (!s_init) { s_clockSeq = (uint16_t)(arc4random() & 0x3FFF); s_init = true; }
        struct timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        ts = (uint64_t)now.tv_sec * 10000000u + (uint64_t)now.tv_nsec / 100u + 0x01B21DD213814000ull;
        if (ts <= s_last) ts = s_last + 1;   // several per 100 ns tick (or the clock went back)
        s_last = ts;
        seq = s_clockSeq;
    }
    uuid->Data1 = (unsigned int)(ts & 0xFFFFFFFFu);
    uuid->Data2 = (unsigned short)((ts >> 32) & 0xFFFF);
    uuid->Data3 = (unsigned short)(((ts >> 48) & 0x0FFF) | 0x1000);
    uuid->Data4[0] = (unsigned char)(((seq >> 8) & 0x3F) | 0x80);
    uuid->Data4[1] = (unsigned char)(seq & 0xFF);
    memcpy(&uuid->Data4[2], a.mac, 6);
    return a.realMac ? RPC_S_OK : RPC_S_UUID_LOCAL_ONLY;
}

// ---- OLE automation dates ------------------------------------------------------------------
static long ltc_days_from_civil(long y, unsigned m, unsigned d)   // days since 1970-01-01
{
    y -= m <= 2;
    const long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long)doe - 719468;
}

INT SystemTimeToVariantTime(const SYSTEMTIME *st, double *vt)
{
    if (!st || !vt || st->wMonth < 1 || st->wMonth > 12) return FALSE;
    long days = ltc_days_from_civil(st->wYear, st->wMonth, st->wDay) + 25569;   // 1899-12-30 -> 1970-01-01
    double frac = (st->wHour * 3600.0 + st->wMinute * 60.0 + st->wSecond) / 86400.0;
    *vt = days >= 0 ? days + frac : days - frac;
    return TRUE;
}

INT VariantTimeToSystemTime(double vt, SYSTEMTIME *st)
{
    if (!st) return FALSE;
    long days = (long)vt;
    double frac = vt - days;
    if (frac < 0) frac = -frac;
    long z = days - 25569 + 719468;   // civil_from_days
    const long era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    long y = (long)yoe + era * 400 + (m <= 2);
    long secs = (long)(frac * 86400.0 + 0.5);
    memset(st, 0, sizeof(*st));
    st->wYear = (WORD)y; st->wMonth = (WORD)m; st->wDay = (WORD)d;
    st->wDayOfWeek = (WORD)(((days - 25569) % 7 + 11) % 7);   // 1970-01-01 was a Thursday
    st->wHour = (WORD)(secs / 3600); st->wMinute = (WORD)(secs / 60 % 60); st->wSecond = (WORD)(secs % 60);
    return TRUE;
}

// ---- CompareString -------------------------------------------------------------------------------
template <class C> static int ltc_compare(DWORD flags, const C *a, int na, const C *b, int nb)
{
    if (!a || !b) return 0;
    size_t la = 0, lb = 0;
    if (na < 0) { while (a[la]) ++la; } else la = (size_t)na;
    if (nb < 0) { while (b[lb]) ++lb; } else lb = (size_t)nb;
    for (size_t i = 0; i < la && i < lb; ++i) {
        unsigned ca = (unsigned)a[i], cb = (unsigned)b[i];
        if (sizeof(C) == 1) { ca &= 0xFF; cb &= 0xFF; }
        if (flags & NORM_IGNORECASE) {
            if (ca >= 'A' && ca <= 'Z') ca += 32;
            if (cb >= 'A' && cb <= 'Z') cb += 32;
        }
        if (ca != cb) return ca < cb ? CSTR_LESS_THAN : CSTR_GREATER_THAN;
    }
    return la == lb ? CSTR_EQUAL : (la < lb ? CSTR_LESS_THAN : CSTR_GREATER_THAN);
}
int CompareStringA(DWORD, DWORD flags, const char *a, int na, const char *b, int nb) { return ltc_compare(flags, a, na, b, nb); }
int CompareStringW(DWORD, DWORD flags, const wchar_t *a, int na, const wchar_t *b, int nb) { return ltc_compare(flags, a, na, b, nb); }

// ---- misc ------------------------------------------------------------------------------------------
wchar_t *ltcompat_wcstok_s(wchar_t *s, const wchar_t *delim, wchar_t **ctx)
{
    wchar_t *p = s ? s : (ctx ? *ctx : NULL);
    if (!p) return NULL;
    while (*p && wcschr(delim, *p)) ++p;
    if (!*p) { if (ctx) *ctx = p; return NULL; }
    wchar_t *tok = p;
    while (*p && !wcschr(delim, *p)) ++p;
    if (*p) *p++ = 0;
    if (ctx) *ctx = p;
    return tok;
}

int LoadStringW(HINSTANCE, UINT, wchar_t *buf, int max)
{
    if (buf && max > 0) buf[0] = 0;
    return 0;   // no PE string resources
}

static std::wstring ltc_widen(const char *s)
{
    std::wstring w;
    if (!s) return w;
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return w;
    w.resize((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    w.resize(wcslen(w.c_str()));
    return w;
}

static int ltc_out_w(const char *tmp, int r, wchar_t *buf, int n)
{
    if (r <= 0) return 0;
    std::wstring w = ltc_widen(tmp);
    if (n == 0) return (int)w.size() + 1;
    if (!buf || n < (int)w.size() + 1) return 0;
    memcpy(buf, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
    return (int)w.size() + 1;
}

int GetDateFormatW(DWORD locale, DWORD flags, const SYSTEMTIME *st, const wchar_t *fmt, wchar_t *buf, int n)
{
    char tmp[256];
    int r = GetDateFormatA(locale, flags, st, fmt ? ltc_narrow(fmt).c_str() : NULL, tmp, sizeof(tmp));
    return ltc_out_w(tmp, r, buf, n);
}

int GetTimeFormatW(DWORD locale, DWORD flags, const SYSTEMTIME *st, const wchar_t *fmt, wchar_t *buf, int n)
{
    char tmp[256];
    int r = GetTimeFormatA(locale, flags, st, fmt ? ltc_narrow(fmt).c_str() : NULL, tmp, sizeof(tmp));
    return ltc_out_w(tmp, r, buf, n);
}

BOOL WritePrivateProfileStringW(const wchar_t *section, const wchar_t *key, const wchar_t *value, const wchar_t *file)
{
    return WritePrivateProfileStringA(section ? ltc_narrow(section).c_str() : NULL, key ? ltc_narrow(key).c_str() : NULL,
                                      value ? ltc_narrow(value).c_str() : NULL, ltc_narrow(file).c_str());
}

BOOL PostMessageW(HWND wnd, UINT msg, WPARAM w, LPARAM l) { return PostMessageA(wnd, msg, w, l); }

HFILE OpenFile(const char *name, LPOFSTRUCT of, UINT style)
{
    if (of) {
        memset(of, 0, sizeof(*of));
        of->cBytes = (BYTE)sizeof(*of);
        if (name) strncpy(of->szPathName, name, sizeof(of->szPathName) - 1);
    }
    if ((style & OF_EXIST) && name && access(ltc_hostpath(name).c_str(), F_OK) == 0)
        return 0;   // "exists"; the file is not kept open
    if (of) of->nErrCode = 2;
    return HFILE_ERROR;
}

// ---- more kernel32/user32 ------------------------------------------------------------------------------
UINT GetSystemDirectoryA(char *buf, UINT n)
{
    static const char kDir[] = "C:\\Windows\\System32";
    if (!buf || n < sizeof(kDir)) return (UINT)sizeof(kDir);
    memcpy(buf, kDir, sizeof(kDir));
    return (UINT)(sizeof(kDir) - 1);
}

UINT GetSystemDirectoryW(wchar_t *buf, UINT n)
{
    static const wchar_t kDir[] = L"C:\\Windows\\System32";
    UINT len = (UINT)(sizeof(kDir) / sizeof(kDir[0]));
    if (!buf || n < len) return len;
    memcpy(buf, kDir, sizeof(kDir));
    return len - 1;
}

// Section names of an .ini file as a double-NUL-terminated list (GetPrivateProfileSectionNames).
DWORD GetPrivateProfileSectionNamesA(char *buf, DWORD n, const char *file)
{
    if (!buf || n < 2) return 0;
    buf[0] = buf[1] = 0;
    FILE *f = file ? fopen(ltc_hostpath(file).c_str(), "rb") : NULL;
    if (!f) return 0;
    char line[1024];
    DWORD pos = 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p != '[') continue;
        char *e = strchr(p, ']');
        if (!e) continue;
        size_t len = (size_t)(e - p - 1);
        if (pos + len + 2 > n) break;
        memcpy(buf + pos, p + 1, len);
        pos += (DWORD)len;
        buf[pos++] = 0;
    }
    fclose(f);
    buf[pos] = 0;
    return pos;
}

DWORD GetPrivateProfileSectionNamesW(wchar_t *buf, DWORD n, const wchar_t *file)
{
    if (!buf || n < 2) return 0;
    std::string tmp(n * 3 + 2, '\0');
    DWORD len = GetPrivateProfileSectionNamesA(&tmp[0], (DWORD)tmp.size(), ltc_narrow(file).c_str());
    DWORD out = 0;
    for (DWORD i = 0; i < len && out + 2 < n;) {
        const char *s = tmp.c_str() + i;
        std::wstring w = ltc_widen(s);
        if (out + w.size() + 2 > n) break;
        memcpy(buf + out, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
        out += (DWORD)w.size() + 1;
        i += (DWORD)strlen(s) + 1;
    }
    buf[out] = 0;
    return out;
}

int wsprintfW(wchar_t *buf, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnwprintf(buf, 1024, fmt, ap);
    va_end(ap);
    if (r < 0 || r >= 1024) { buf[1023] = 0; r = (int)wcslen(buf); }
    return r;
}

// native port: FormatMessageW moved to compat/wcrt16.cpp (native UTF-16, PLAN_1TO1 WP-0 2 / WP-CRT 4)

BOOL SetWindowTextW(HWND wnd, const wchar_t *text) { return SetWindowTextA(wnd, ltc_narrow(text).c_str()); }

int wprintf_s(const wchar_t *fmt, ...)
{
    wchar_t buf[2048];
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnwprintf(buf, 2047, fmt, ap);
    va_end(ap);
    buf[2047] = 0;
    fputs(ltc_narrow(buf).c_str(), stdout);
    return r;
}

int swscanf_s(const wchar_t *input, const wchar_t *fmt, ...)
{
    if (!input || !fmt) return -1;
    std::string f = ltc_narrow(fmt);
    for (size_t i = 0; i + 1 < f.size(); ++i) {
        if (f[i] != '%') continue;
        size_t j = i + 1;
        if (f[j] == '%') { i = j; continue; }
        while (j < f.size() && strchr("0123456789*hlLqjzt", f[j])) ++j;
        if (j < f.size() && strchr("sScC[", f[j])) return -1;   // string conversions: not supported
        i = j;
    }
    std::string in = ltc_narrow(input);
    va_list ap;
    va_start(ap, fmt);
    int r = vsscanf(in.c_str(), f.c_str(), ap);
    va_end(ap);
    return r;
}

UINT GetWindowsDirectoryA(char *buf, UINT n)
{
    static const char kDir[] = "C:\\Windows";
    if (!buf || n < sizeof(kDir)) return (UINT)sizeof(kDir);
    memcpy(buf, kDir, sizeof(kDir));
    return (UINT)(sizeof(kDir) - 1);
}

#include <sys/mount.h>
BOOL GetDiskFreeSpaceExA(const char *dir, ULARGE_INTEGER *avail, ULARGE_INTEGER *total, ULARGE_INTEGER *free_)
{
    struct statfs st;
    std::string p = dir ? ltc_hostpath(dir) : std::string(".");
    if (p.size() >= 2 && p[1] == ':') p = ".";   // drive letters: the current volume
    if (statfs(p.c_str(), &st) != 0) return FALSE;
    uint64_t bs = (uint64_t)st.f_bsize;
    if (avail) avail->QuadPart = (uint64_t)st.f_bavail * bs;
    if (total) total->QuadPart = (uint64_t)st.f_blocks * bs;
    if (free_) free_->QuadPart = (uint64_t)st.f_bfree * bs;
    return TRUE;
}

// CoreGraphics is looked up at run time, so ltcompat does not add a framework to every link.
#include <dlfcn.h>
BOOL EnumDisplaySettingsA(const char *, DWORD mode, DEVMODEA *dm)
{
    if (!dm) return FALSE;
    if (mode != ENUM_CURRENT_SETTINGS && mode != ENUM_REGISTRY_SETTINGS && mode != 0) return FALSE;
    memset(dm, 0, sizeof(*dm));
    dm->dmSize = (WORD)sizeof(*dm);
    typedef uint32_t (*MainDisplayFn)(void);
    typedef size_t (*PixelsFn)(uint32_t);
    static void *cg = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", RTLD_LAZY | RTLD_LOCAL);
    MainDisplayFn mainDisplay = cg ? (MainDisplayFn)dlsym(cg, "CGMainDisplayID") : NULL;
    PixelsFn wide = cg ? (PixelsFn)dlsym(cg, "CGDisplayPixelsWide") : NULL;
    PixelsFn high = cg ? (PixelsFn)dlsym(cg, "CGDisplayPixelsHigh") : NULL;
    if (mainDisplay && wide && high) {
        uint32_t d = mainDisplay();
        dm->dmPelsWidth = (DWORD)wide(d);
        dm->dmPelsHeight = (DWORD)high(d);
    }
    if (!dm->dmPelsWidth || !dm->dmPelsHeight) { dm->dmPelsWidth = 1280; dm->dmPelsHeight = 800; }
    dm->dmBitsPerPel = 32;
    dm->dmDisplayFrequency = 60;
    dm->dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    return TRUE;
}

BOOL GetVersionExW(OSVERSIONINFOW *info)
{
    if (!info) return FALSE;
    OSVERSIONINFOA a;
    memset(&a, 0, sizeof(a));
    a.dwOSVersionInfoSize = sizeof(a);
    if (!GetVersionExA(&a)) return FALSE;
    info->dwMajorVersion = a.dwMajorVersion;
    info->dwMinorVersion = a.dwMinorVersion;
    info->dwBuildNumber = a.dwBuildNumber;
    info->dwPlatformId = a.dwPlatformId;
    std::wstring w = ltc_widen(a.szCSDVersion);
    size_t n = w.size() < 127 ? w.size() : 127;
    memcpy(info->szCSDVersion, w.c_str(), n * sizeof(wchar_t));
    info->szCSDVersion[n] = 0;
    return TRUE;
}
