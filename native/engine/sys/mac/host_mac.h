// sys/mac/host_mac.h - process-level services of the native client host (host_mac.mm), plain C.
//
// The contract hooks of ltmac_hooks.h that WP-HOST owns (ltmac_ShowAlert, ltmac_PoolPush/Pop) are
// defined in host_mac.mm as well; this header holds the host-only helpers around them.
#ifndef LTMAC_HOST_MAC_H
#define LTMAC_HOST_MAC_H

#ifdef __cplusplus
extern "C" {
#endif

// App Nap / automatic termination off for the lifetime of the client (NSProcessInfo
// beginActivityWithOptions: user-initiated, latency-critical; the engine paces itself).
void ltmac_HostBeginActivity(const char *reason);
void ltmac_HostEndActivity(void);

// MainWndProc swallows SC_SCREENSAVE / SC_MONITORPOWER while the window is not minimized: no screen
// saver and no display sleep while the game is in front. 1 = block display idle sleep now.
void ltmac_HostSetDisplaySleepBlocked(int blocked);

// ltmac_ShowAlert: 1 = modal NSAlert (+ stderr), 0 = stderr only (offscreen / automated runs).
// Default: modal when the process can reach the window server; CA_NO_ALERTS=1 forces 0.
void ltmac_HostSetAlertsInteractive(int interactive);

// Writes stdout and stderr to $HOME/Library/Logs/Combat Arms/client.log (mode 0600; the previous run
// is kept as client.prev.log) when nobody would see them: stdout closed or /dev/null (Finder /
// launchd). A terminal, a pipe or a redirected file keep their output. $CA_LOG_FILE forces a path
// (truncated instead of rotated). A log another running client still writes to (it holds an flock on
// it) is appended to, never rotated or truncated.
// Returns 0 if the output was not redirected, 1 for a new log, 2 when appending to another client's
// log; the path goes to *path (may be NULL).
int ltmac_HostRedirectLog(char *path, unsigned long pathSize);

#ifdef __cplusplus
}
#endif

#endif
