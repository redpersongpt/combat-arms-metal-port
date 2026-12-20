// sys/mac/host_mac.mm - process-level services of the native client host (WP-HOST, PLAN_1TO1.md 2.3):
//   ltmac_ShowAlert          modal NSAlert on the main thread (MessageBox of Engine.exe)
//   ltmac_PoolPush/Pop       Objective-C autorelease pool around the engine's own loops (R4)
//   ltmac_HostBeginActivity  App Nap off (NSProcessInfo activity)
//   ltmac_HostRedirectLog    stdout/stderr -> ~/Library/Logs/Combat Arms/client.log for Finder launches
// Strong definitions of the ltmac_hooks.h contract (weak defaults: ltmac_hooks_default.cpp).
//
// Objective-C++ with ARC; no engine headers (ltcompat.h's BOOL clashes with Objective-C).
#import <Cocoa/Cocoa.h>

#include "ltmac_hooks.h"
#include "host_mac.h"

#include <fcntl.h>
#include <sys/file.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

// libobjc's pool primitives (what @autoreleasepool compiles to); exported by libobjc.A.dylib.
extern "C" void *objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void *pool);

// ---- autorelease pools (R4) ------------------------------------------------------------------------
// The engine's loops (main loop, movie / loading / splash loops) are not Cocoa run loops, so
// nothing drains the autoreleased Metal / AppKit objects they create: one pool per iteration.
void *ltmac_PoolPush(void)
{
    return objc_autoreleasePoolPush();
}

void ltmac_PoolPop(void *pool)
{
    if (pool)
        objc_autoreleasePoolPop(pool);
}

// ---- alerts ------------------------------------------------------------------------------------------
static int g_alertsInteractive = -1;   // -1: not decided yet (see AlertsInteractive)

static bool AlertsInteractive()
{
    if (g_alertsInteractive < 0)
    {
        const char *pNo = getenv("CA_NO_ALERTS");
        bool bNo = pNo && *pNo && strcmp(pNo, "0") != 0;
        // no window server session (ssh, launchd daemon): NSAlert cannot be shown
        CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        bool bSession = session != NULL;
        if (session)
            CFRelease(session);
        g_alertsInteractive = (!bNo && bSession) ? 1 : 0;
    }
    return g_alertsInteractive == 1;
}

void ltmac_HostSetAlertsInteractive(int interactive)
{
    const char *pNo = getenv("CA_NO_ALERTS");
    if (pNo && *pNo && strcmp(pNo, "0") != 0)
        interactive = 0;
    g_alertsInteractive = interactive ? 1 : 0;
}

static void RunAlert(NSString *title, NSString *text)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        if (NSApp.activationPolicy != NSApplicationActivationPolicyRegular)
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        // a hidden + locked game cursor would leave the alert unusable with the mouse
        CGAssociateMouseAndMouseCursorPosition(true);
        NSAlert *alert = [[NSAlert alloc] init];
        alert.alertStyle = NSAlertStyleCritical;
        alert.messageText = title;
        alert.informativeText = text;
        [alert addButtonWithTitle:@"OK"];
        [NSApp activateIgnoringOtherApps:YES];
        [alert runModal];
    }
}

static NSString *ToNSString(const char *s)
{
    if (!s)
        return @"";
    NSString *r = [NSString stringWithUTF8String:s];
    if (!r)   // not UTF-8: the game's narrow text is CP1252
        r = [[NSString alloc] initWithBytes:s length:strlen(s) encoding:NSWindowsCP1252StringEncoding];
    return r ? r : @"";
}

// MessageBox(MB_OK) of Engine.exe: modal on the main thread. A call from another thread does not
// wait (the main thread may be the one waiting for that thread); its alert is queued instead.
void ltmac_ShowAlert(const char *title, const char *text)
{
    fprintf(stderr, "[alert] %s: %s\n", title ? title : "", text ? text : "");
    fflush(stderr);
    if (!AlertsInteractive())
        return;
    NSString *t = ToNSString(title && *title ? title : "Combat Arms");
    NSString *m = ToNSString(text);
    if ([NSThread isMainThread])
        RunAlert(t, m);
    else
        dispatch_async(dispatch_get_main_queue(), ^{ RunAlert(t, m); });
}

// ---- App Nap -----------------------------------------------------------------------------------------
static id<NSObject> g_activity;

void ltmac_HostBeginActivity(const char *reason)
{
    @autoreleasepool {
        if (g_activity)
            return;
        // UserInitiated without the idle-system-sleep assertion: no App Nap, no timer coalescing,
        // no automatic termination; LatencyCritical keeps the 1 ms Sleep()/network polling precise.
        NSActivityOptions opts = NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical;
        g_activity = [[NSProcessInfo processInfo] beginActivityWithOptions:opts
                                                                    reason:ToNSString(reason ? reason : "Combat Arms")];
    }
}

void ltmac_HostEndActivity(void)
{
    ltmac_HostSetDisplaySleepBlocked(0);
    @autoreleasepool {
        if (g_activity)
            [[NSProcessInfo processInfo] endActivity:g_activity];
        g_activity = nil;
    }
}

static id<NSObject> g_displayActivity;

void ltmac_HostSetDisplaySleepBlocked(int blocked)
{
    if ((g_displayActivity != nil) == (blocked != 0))
        return;
    @autoreleasepool {
        if (blocked)
            g_displayActivity = [[NSProcessInfo processInfo] beginActivityWithOptions:NSActivityIdleDisplaySleepDisabled
                                                                               reason:@"Combat Arms is in front"];
        else {
            [[NSProcessInfo processInfo] endActivity:g_displayActivity];
            g_displayActivity = nil;
        }
    }
}

// ---- log ---------------------------------------------------------------------------------------------
static bool StdoutIsDiscarded()
{
    if (isatty(STDOUT_FILENO))
        return false;
    struct stat st, nul;
    if (fstat(STDOUT_FILENO, &st) != 0)
        return true;   // closed
    return S_ISCHR(st.st_mode) && stat("/dev/null", &nul) == 0 && st.st_rdev == nul.st_rdev;
}

// $HOME (what a Finder / launchd start sets; lets tests use a scratch home), else the account's home.
static std::string HomeDirectory()
{
    const char *pHome = getenv("HOME");
    if (pHome && pHome[0] == '/')
        return pHome;
    @autoreleasepool {
        return NSHomeDirectory().fileSystemRepresentation;
    }
}

// Opens the log for this process. The log may be shared: a second launch (which ends at the
// single-instance lock) or a client of another data root writes to the same file. The client that
// writes to it holds an flock on it; a process that finds it locked appends to it (O_APPEND, so the
// lines of both stay whole) and neither truncates nor rotates it. Only when nobody holds the log does
// a new run start a new one: a non-empty client.log becomes client.prev.log (the default log), or the
// file is truncated ($CA_LOG_FILE, no prev). The
// directory's flock keeps two starting clients from rotating at the same time. The log is 0600: it
// is the client's whole output.
static int OpenLog(const std::string &p, const std::string &prev, bool *pbShared)
{
    *pbShared = false;
    size_t slash = p.rfind('/');
    std::string dir = slash == std::string::npos ? std::string(".") : slash == 0 ? std::string("/") : p.substr(0, slash);
    int dfd = open(dir.c_str(), O_RDONLY | O_DIRECTORY);
    if (dfd >= 0)
        flock(dfd, LOCK_EX);
    int fd = open(p.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0)
    {
        fchmod(fd, 0600);   // a log written by an older build may be 0644
        struct stat st;
        if (flock(fd, LOCK_EX | LOCK_NB) == 0)
        {
            if (!prev.empty() && fstat(fd, &st) == 0 && st.st_size > 0)
            {
                rename(p.c_str(), prev.c_str());
                close(fd);
                fd = open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0600);
                if (fd >= 0)
                {
                    fchmod(fd, 0600);
                    flock(fd, LOCK_EX | LOCK_NB);
                }
            }
            else if (prev.empty())
                ftruncate(fd, 0);
        }
        else
            *pbShared = true;
    }
    if (dfd >= 0)
    {
        flock(dfd, LOCK_UN);
        close(dfd);
    }
    return fd;
}

int ltmac_HostRedirectLog(char *path, unsigned long pathSize)
{
    std::string p, prev;
    if (const char *pForce = getenv("CA_LOG_FILE"))
        p = pForce;
    if (p.empty())
    {
        if (!StdoutIsDiscarded())
            return 0;
        std::string d = HomeDirectory() + "/Library/Logs/Combat Arms";
        @autoreleasepool {
            [[NSFileManager defaultManager] createDirectoryAtPath:[NSString stringWithUTF8String:d.c_str()]
                                      withIntermediateDirectories:YES attributes:nil error:nil];
        }
        p = d + "/client.log";
        prev = d + "/client.prev.log";
    }
    bool bShared = false;
    int fd = OpenLog(p, prev, &bShared);
    if (fd < 0)
        return 0;
    fflush(stdout);
    fflush(stderr);
    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    close(fd);
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (path && pathSize)
        snprintf(path, pathSize, "%s", p.c_str());
    return bShared ? 2 : 1;
}
