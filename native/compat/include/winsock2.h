/*
 * compat shim for <winsock2.h>: BSD sockets under the Winsock names.
 *   - SOCKET is UINT_PTR (Win64 layout) holding a POSIX fd; INVALID_SOCKET is ~0.
 *   - WSAGetLastError() is errno and the WSAE* codes are the matching errno values, so code
 *     that compares the two keeps working (the numeric values differ from Windows; they are
 *     never sent over the network). Winsock keeps one error slot per thread
 *     (WSAGetLastError() == GetLastError()): WSASetLastError and every failing compat Winsock
 *     call set errno and GetLastError() together, and a succeeding one changes neither. Calls
 *     that are not rerouted (bind, accept, sendto, ...) still set only errno.
 *   - in_addr has no S_un union on BSD: sources use `s_addr` (which is also valid on Windows,
 *     where it is a macro for S_un.S_addr); the engine's few S_un uses are patched.
 *   - socklen_t is unsigned on BSD (int on Windows): `int fromlen` call sites are patched.
 *   - socket/connect/send/recv/shutdown/closesocket go through compat/wsa_events.cpp (see the
 *     end of this file): TCP sockets get SO_NOSIGPIPE (a write to a dead peer fails with an error
 *     instead of killing the process), a failing call also sets GetLastError(), a local shutdown
 *     raises no network event and closesocket ends the socket's WSAEventSelect association.
 */
#pragma once
#include "../ltcompat.h"
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <errno.h>

typedef UINT_PTR SOCKET;               /* Win64 layout; holds a POSIX fd */
#define INVALID_SOCKET  ((SOCKET)~(UINT_PTR)0)
#define SOCKET_ERROR    (-1)
typedef struct sockaddr     SOCKADDR, *PSOCKADDR, *LPSOCKADDR;
typedef struct sockaddr_in  SOCKADDR_IN, *PSOCKADDR_IN, *LPSOCKADDR_IN;
typedef struct in_addr      IN_ADDR, *PIN_ADDR, *LPIN_ADDR;
typedef struct hostent      HOSTENT, *PHOSTENT, *LPHOSTENT;
typedef struct linger       LINGER;
typedef struct timeval      TIMEVAL;
typedef struct fd_set        FD_SET;
/* FIONBIO etc. take a u_long* on Windows; BSD reads an int (little endian: same low bytes) */
#define ioctlsocket(s, c, a) ioctl((int)(s), (c), (a))
static inline int  WSAGetLastError(void) { return errno; }
static inline void WSASetLastError(int e) { errno = e; SetLastError((DWORD)e); }   /* one slot */
#define WSAEINTR            EINTR
#define WSAEBADF            EBADF
#define WSAEACCES           EACCES
#define WSAEFAULT           EFAULT
#define WSAEINVAL           EINVAL
#define WSAEMFILE           EMFILE
#define WSAEWOULDBLOCK      EWOULDBLOCK
#define WSAEINPROGRESS      EINPROGRESS
#define WSAEALREADY         EALREADY
#define WSAENOTSOCK         ENOTSOCK
#define WSAEDESTADDRREQ     EDESTADDRREQ
#define WSAEMSGSIZE         EMSGSIZE
#define WSAEPROTOTYPE       EPROTOTYPE
#define WSAENOPROTOOPT      ENOPROTOOPT
#define WSAEPROTONOSUPPORT  EPROTONOSUPPORT
#define WSAEOPNOTSUPP       EOPNOTSUPP
#define WSAEAFNOSUPPORT     EAFNOSUPPORT
#define WSAEADDRINUSE       EADDRINUSE
#define WSAEADDRNOTAVAIL    EADDRNOTAVAIL
#define WSAENETDOWN         ENETDOWN
#define WSAENETUNREACH      ENETUNREACH
#define WSAENETRESET        ENETRESET
#define WSAECONNABORTED     ECONNABORTED
#define WSAECONNRESET       ECONNRESET
#define WSAENOBUFS          ENOBUFS
#define WSAEISCONN          EISCONN
#define WSAENOTCONN         ENOTCONN
#define WSAESHUTDOWN        ESHUTDOWN
#define WSAETIMEDOUT        ETIMEDOUT
#define WSAECONNREFUSED     ECONNREFUSED
#define WSAEHOSTDOWN        EHOSTDOWN
#define WSAEHOSTUNREACH     EHOSTUNREACH
#define WSASYSNOTREADY      10091
#define WSAVERNOTSUPPORTED  10092
#define WSANOTINITIALISED   10093
#define WSAHOST_NOT_FOUND   11001
#define WSA_INVALID_HANDLE    6     /* ERROR_INVALID_HANDLE (GetLastError() after WSA_WAIT_FAILED) */
#define WSA_INVALID_PARAMETER 87    /* ERROR_INVALID_PARAMETER */
#define SD_RECEIVE          SHUT_RD
#define SD_SEND             SHUT_WR
#define SD_BOTH             SHUT_RDWR
#define WSADESCRIPTION_LEN  256
#define WSASYS_STATUS_LEN   128
typedef struct WSAData {
    WORD  wVersion;
    WORD  wHighVersion;
    unsigned short iMaxSockets;
    unsigned short iMaxUdpDg;
    char *lpVendorInfo;
    char  szDescription[WSADESCRIPTION_LEN + 1];
    char  szSystemStatus[WSASYS_STATUS_LEN + 1];
} WSADATA, *LPWSADATA;
static inline int WSAStartup(WORD ver, WSADATA *d)
{
    if (d) {
        __builtin_memset(d, 0, sizeof(*d));
        d->wVersion = ver;
        d->wHighVersion = 0x0202;
        d->iMaxSockets = 32767;
        d->iMaxUdpDg = 65467;
    }
    return 0;
}
static inline int WSACleanup(void) { return 0; }

/* ---- WSAEventSelect model (compat/wsa_events.cpp) --------------------------------------------
 * Emulated with poll(2): WSAWaitForMultipleEvents blocks in one poll() on the sockets associated
 * with the events plus a wake-up pipe (WSASetEvent, WSAEventSelect, WSACloseEvent, closesocket
 * and a send() that would block wake the waiters), so an idle wait costs no CPU.
 * WSAEnumNetworkEvents reports FD_CONNECT (non-blocking connect finished), FD_READ (data),
 * FD_CLOSE (the peer's close or reset, once) and FD_WRITE (once after the connection is up, like
 * Winsock's first FD_WRITE, and again after a send() failed with WSAEWOULDBLOCK, Winsock's
 * re-enabling rule). A local shutdown() is no network event (Winsock records FD_CLOSE only for
 * the peer's close indication); a half-closed socket is re-checked every 10 ms instead of being
 * polled (its POLLHUP stays up). hEventObject is only reset, as on Windows; a closed socket fails
 * with WSAENOTSOCK, an open one without an association reports nothing.
 * The events are compat manual-reset events (CreateEvent); a plain SetEvent on one does not wake
 * a waiter before its timeout (WSASetEvent does). Handles are taken when the wait starts and a
 * NULL one fails the wait with WSA_INVALID_HANDLE, as on Windows. */
typedef HANDLE WSAEVENT;
#define WSA_INVALID_EVENT     ((WSAEVENT)0)
#define WSA_MAXIMUM_WAIT_EVENTS 64
#define WSA_WAIT_EVENT_0      0
#define WSA_WAIT_TIMEOUT      0x102
#define WSA_WAIT_FAILED       0xFFFFFFFFu
#define WSA_INFINITE          0xFFFFFFFFu
#define FD_READ_BIT      0
#define FD_READ          (1 << FD_READ_BIT)
#define FD_WRITE_BIT     1
#define FD_WRITE         (1 << FD_WRITE_BIT)
#define FD_OOB_BIT       2
#define FD_OOB           (1 << FD_OOB_BIT)
#define FD_ACCEPT_BIT    3
#define FD_ACCEPT        (1 << FD_ACCEPT_BIT)
#define FD_CONNECT_BIT   4
#define FD_CONNECT       (1 << FD_CONNECT_BIT)
#define FD_CLOSE_BIT     5
#define FD_CLOSE         (1 << FD_CLOSE_BIT)
#define FD_MAX_EVENTS    10
typedef struct _WSANETWORKEVENTS {
    LONG lNetworkEvents;
    int  iErrorCode[FD_MAX_EVENTS];
} WSANETWORKEVENTS, *LPWSANETWORKEVENTS;
#ifdef __cplusplus
extern "C" {
#endif
WSAEVENT WSACreateEvent(void);
BOOL     WSACloseEvent(WSAEVENT ev);
BOOL     WSASetEvent(WSAEVENT ev);
BOOL     WSAResetEvent(WSAEVENT ev);
int      WSAEventSelect(SOCKET s, WSAEVENT ev, LONG events);
DWORD    WSAWaitForMultipleEvents(DWORD n, const WSAEVENT *evs, BOOL waitAll, DWORD ms, BOOL alertable);
int      WSAEnumNetworkEvents(SOCKET s, WSAEVENT ev, LPWSANETWORKEVENTS out);
/* SIO_KEEPALIVE_VALS (mstcpip.h) -> SO_KEEPALIVE + TCP_KEEPALIVE/TCP_KEEPINTVL; others fail */
int      WSAIoctl(SOCKET s, DWORD code, void *in, DWORD inLen, void *out, DWORD outLen, DWORD *ret,
                  void *overlapped, void *completion);

/* ---- Winsock calls with Winsock error reporting (compat/wsa_events.cpp) ------------------------
 *   ltc_socket      SOCK_STREAM sockets get SO_NOSIGPIPE (B12: no SIGPIPE when the lobby dies);
 *   ltc_connect     a non-blocking connect in progress fails with WSAEWOULDBLOCK (Winsock), not
 *                   EINPROGRESS;
 *   ltc_send/recv   EPIPE (no Winsock equivalent) is reported as WSAECONNRESET;
 *   ltc_shutdown    records the local shutdown (under the event lock, with the system call): the
 *                   local EOF/POLLHUP it causes is not reported as FD_CLOSE/FD_READ;
 *   all             on failure the error is in errno (WSAGetLastError) and in GetLastError();
 *                   on success neither changes;
 *   ltc_closesocket also drops the socket's WSAEventSelect association (and wakes waiters), so a
 *                   descriptor number reused by the next socket() does not inherit it;
 *   generation      ltc_socket and ltc_closesocket bump a per-descriptor generation that every
 *                   association records: one left over from a socket closed some other way is
 *                   dropped when a new socket gets the number. */
SOCKET   ltc_socket(int af, int type, int protocol);
int      ltc_connect(SOCKET s, const struct sockaddr *name, int namelen);
int      ltc_send(SOCKET s, const void *buf, int len, int flags);
int      ltc_recv(SOCKET s, void *buf, int len, int flags);
int      ltc_shutdown(SOCKET s, int how);
int      ltc_closesocket(SOCKET s);
#ifdef __cplusplus
}
#endif

/* Only calls with the Winsock argument count are rerouted (argument-count dispatch); every other
 * use of these names is left alone (e.g. VoiceChat's member function send(), a `struct socket`).
 * The system declarations were seen above, before the macros exist. */
#define LTC_WS_PICK_(a1, a2, a3, a4, a5, a6, a7, a8, name, ...) name   /* name = list[8 - nargs] */
#define socket(...)  LTC_WS_PICK_(__VA_ARGS__, socket, socket, socket, socket, socket, ltc_socket, socket, socket, socket)(__VA_ARGS__)
#define connect(...) LTC_WS_PICK_(__VA_ARGS__, connect, connect, connect, connect, connect, ltc_connect, connect, connect, connect)(__VA_ARGS__)
#define send(...)    LTC_WS_PICK_(__VA_ARGS__, send, send, send, send, ltc_send, send, send, send, send)(__VA_ARGS__)
#define recv(...)    LTC_WS_PICK_(__VA_ARGS__, recv, recv, recv, recv, ltc_recv, recv, recv, recv, recv)(__VA_ARGS__)
#define shutdown(...) LTC_WS_PICK_(__VA_ARGS__, shutdown, shutdown, shutdown, shutdown, shutdown, shutdown, ltc_shutdown, shutdown, shutdown)(__VA_ARGS__)
#define closesocket(s) ltc_closesocket(s)
