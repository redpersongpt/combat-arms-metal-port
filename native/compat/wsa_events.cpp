// wsa_events.cpp - Winsock on BSD sockets (see include/winsock2.h):
//   - the WSAEventSelect model on poll(2): a waiter blocks in one poll() on the associated sockets
//     plus a wake-up pipe of its own (taken from a pool, no thread-local storage: ltcompat is
//     linked into every game dylib and Object.dylib must stay unloadable);
//   - socket/connect/send/recv/shutdown/closesocket with Winsock error reporting, SO_NOSIGPIPE,
//     association cleanup and a per-descriptor generation (a number reused by a new socket never
//     inherits an old association);
//   - errno (WSAGetLastError) and GetLastError() change only when a call fails, together.
#include "win32types.h"
#include "wcrt16.h"
#include "crt_compat.h"
#include "win32_kernel.h"
#include "win32_shell.h"
#include "include/winsock2.h"
#include <fcntl.h>
#include <poll.h>
#include <netinet/tcp_fsm.h>
#include <time.h>
#include <mutex>
#include <map>
#include <vector>

// this file implements the rerouted calls: use the system ones here
#undef socket
#undef connect
#undef send
#undef recv
#undef shutdown
#undef closesocket

namespace {
struct Assoc {
    WSAEVENT ev;
    LONG mask;
    uint32_t gen;       // generation of the descriptor when WSAEventSelect was called
    bool dead;          // the descriptor was closed behind compat's back (poll: POLLNVAL)
    bool connecting;    // non-blocking connect in progress (stream socket, not connected yet)
    bool connDone;      // ... and finished: connErr is its outcome (SO_ERROR reads clear it, so
    int connErr;        //     it is read once and kept until FD_CONNECT is enumerated)
    bool writeReported; // FD_WRITE reported (once after the connection is up / after a WOULDBLOCK send)
    bool closeReported; // FD_CLOSE reported (once)
};
// native port: the state below is never destroyed ([[clang::no_destroy]]). ltcompat is linked
// statically into CShell.dylib, and dlclose(CShell) runs its static destructors in reverse order of
// construction: these globals went before the game's own (CCBAGameClientShell's CAsyncConnection
// members call WSACloseEvent/closesocket from their destructors), so a destroyed g_lock threw
// std::system_error "mutex lock failed" and exit aborted (134). Win32 has no such teardown order.
[[clang::no_destroy]] std::mutex g_lock;
[[clang::no_destroy]] std::map<SOCKET, Assoc> g_assoc;   // keyed by descriptor; closesocket removes the entry

// Per-descriptor state that belongs to the socket rather than to its association:
//   gen   bumped by ltc_socket and ltc_closesocket, so an association made for an earlier socket
//         on the same number (closed without ltc_closesocket) is recognised as stale;
//   shut  local shutdown() directions (SHUT_RD_BIT / SHUT_WR_BIT).
enum { SHUT_RD_BIT = 1, SHUT_WR_BIT = 2 };
struct SockState { uint32_t gen; int shut; };
[[clang::no_destroy]] std::map<SOCKET, SockState> g_sock;   // under g_lock

const SockState &StateLocked(SOCKET s)
{
    static const SockState kNone = { 0, 0 };
    auto it = g_sock.find(s);
    return it == g_sock.end() ? kNone : it->second;
}

bool LiveLocked(SOCKET s, const Assoc &a)
{
    return !a.dead && a.gen == StateLocked(s).gen;
}

// A half-closed socket (local shutdown) keeps POLLHUP raised, so poll() cannot block on it; a
// waiter re-checks it at this interval instead (the game always closes the socket right after
// shutdown(SD_BOTH), so no wait ever sits on one for long).
const int kShutRecheckMs = 10;

// Wake-up pipes: a waiter registers its pipe while it waits; anything that can change what it
// waits for writes one byte to every registered pipe.
struct Waker { int rd, wr; };
[[clang::no_destroy]] std::vector<Waker *> g_waiting;   // under g_lock
[[clang::no_destroy]] std::vector<Waker *> g_idle;      // pool, under g_lock

void WakeAllLocked()
{
    for (Waker *w : g_waiting) {
        char c = 1;
        (void)!write(w->wr, &c, 1);   // non-blocking; a full pipe is already "woken"
    }
}

Waker *TakeWakerLocked()
{
    if (!g_idle.empty()) {
        Waker *w = g_idle.back();
        g_idle.pop_back();
        return w;
    }
    int p[2];
    if (pipe(p) != 0) return NULL;
    for (int i = 0; i < 2; ++i) {
        fcntl(p[i], F_SETFL, fcntl(p[i], F_GETFL, 0) | O_NONBLOCK);
        fcntl(p[i], F_SETFD, FD_CLOEXEC);
    }
    Waker *w = new Waker;
    w->rd = p[0];
    w->wr = p[1];
    return w;
}

void Drain(int fd)
{
    char buf[64];
    while (read(fd, buf, sizeof(buf)) > 0) {}
}

uint64_t NowMs()
{
    return clock_gettime_nsec_np(CLOCK_MONOTONIC) / 1000000u;
}

bool IsConnected(int fd)
{
    sockaddr_storage ss;
    socklen_t len = sizeof(ss);
    return getpeername(fd, (sockaddr *)&ss, &len) == 0;
}

int TcpState(int fd)
{
    tcp_connection_info ci;
    socklen_t len = sizeof(ci);
    memset(&ci, 0, sizeof(ci));
    if (getsockopt(fd, IPPROTO_TCP, TCP_CONNECTION_INFO, &ci, &len) != 0) return -1;
    return ci.tcpi_state;
}

// Computes the pending network events of one socket (non-blocking poll). Caller holds g_lock.
LONG Pending(SOCKET s, Assoc &a, int shut, int *errs, bool consume)
{
    int fd = (int)s;
    pollfd p = { fd, (short)(POLLIN | POLLOUT), 0 };
    if (poll(&p, 1, 0) < 0)
        return 0;
    if (p.revents & POLLNVAL) {
        a.dead = true;   // closed without ltc_closesocket: nothing to report, ever
        return 0;
    }
    LONG ev = 0;
    if (a.connecting) {
        if (!a.connDone && (p.revents & (POLLOUT | POLLERR | POLLHUP))) {
            int soerr = 0;
            socklen_t l = sizeof(soerr);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &l);
            a.connDone = true;
            a.connErr = soerr;
        }
        if (!a.connDone)
            return 0;
        ev |= FD_CONNECT;
        if (errs) errs[FD_CONNECT_BIT] = a.connErr;
        if (a.connErr) {
            // a failed connect reports FD_CONNECT with the error and nothing else (no FD_CLOSE)
            if (consume) { a.connecting = a.connDone = false; a.closeReported = true; }
            return ev & a.mask;
        }
        if (consume) a.connecting = a.connDone = false;
    }
    if (!(shut & SHUT_WR_BIT) && !a.writeReported && (p.revents & POLLOUT) && IsConnected(fd)) {
        ev |= FD_WRITE;
        if (consume) a.writeReported = true;
    }
    if (shut & SHUT_RD_BIT) {
        // after a local shutdown(SD_RECEIVE/SD_BOTH) recv() returns 0 and POLLIN/POLLHUP stay up:
        // that local EOF is no network event (Winsock records FD_CLOSE only for the peer's close
        // indication, TCP CLOSE_WAIT/TIME_WAIT, and nothing can be read any more), so FD_CLOSE
        // comes from the TCP state here: the peer's FIN arrived, or the peer reset the connection
        if (!a.closeReported) {
            int st = TcpState(fd);
            if (st == TCPS_CLOSE_WAIT || st == TCPS_CLOSING || st == TCPS_LAST_ACK || st == TCPS_TIME_WAIT ||
                st == TCPS_CLOSED) {
                ev |= FD_CLOSE;
                if (errs && st == TCPS_CLOSED) {
                    // reset (or timed out): the socket's error, read only when enumerating
                    // (reading SO_ERROR clears it)
                    int soerr = 0;
                    socklen_t l = sizeof(soerr);
                    getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &l);
                    errs[FD_CLOSE_BIT] = soerr ? soerr : ECONNABORTED;
                }
                if (consume) a.closeReported = true;
            }
        }
    } else if (p.revents & POLLIN) {
        char c;
        ssize_t n = recv(fd, &c, 1, MSG_PEEK);
        if (n > 0)
            ev |= FD_READ;
        else if (!a.closeReported) {
            ev |= FD_CLOSE;
            if (errs) errs[FD_CLOSE_BIT] = (n < 0) ? errno : 0;
            if (consume) a.closeReported = true;
        }
    } else if (!(shut & SHUT_WR_BIT) && (p.revents & (POLLHUP | POLLERR)) && !a.closeReported) {
        // (after a local shutdown(SD_SEND) POLLHUP is up at once: the peer's close shows as EOF)
        ev |= FD_CLOSE;
        if (consume) a.closeReported = true;
    }
    return ev & a.mask;
}

// What a blocked waiter has to poll a socket for (0: nothing can be reported any more, the
// descriptor stays out of the poll set so a dead connection does not spin the waiter). A
// half-closed socket is not polled either: *recheck asks for a short timeout instead.
short PollMask(SOCKET s, const Assoc &a, int shut, bool *recheck)
{
    if (a.dead || a.closeReported)
        return 0;
    if (shut) {
        *recheck = true;
        return 0;
    }
    // FD_READ is level-triggered here (Winsock re-enables it with every recv(); the game reads on
    // every FD_READ, so the two agree); POLLHUP/POLLERR are reported without being asked for
    short m = 0;
    if (a.mask & (FD_READ | FD_CLOSE | FD_ACCEPT))
        m |= POLLIN;
    if (a.connecting ? (a.mask & (FD_CONNECT | FD_WRITE)) != 0
                     : (!a.writeReported && (a.mask & FD_WRITE) && IsConnected((int)s)))
        m |= POLLOUT;
    return m;
}

void SetWsaError(int e)
{
    errno = e;
    SetLastError((DWORD)e);   // Winsock: WSAGetLastError() and GetLastError() are the same slot
}

// Winsock leaves the error slot alone when a call succeeds; the system calls made on the way
// (recv peeks, getpeername, the wake-up pipes...) must not leak their errno into
// WSAGetLastError(). Fail() sets both errno and GetLastError() and keeps them until return.
struct WsaCall {
    int saved, err;
    bool failed;
    WsaCall() : saved(errno), err(0), failed(false) {}
    ~WsaCall() { errno = failed ? err : saved; }
    void Fail(int e) { failed = true; err = e; SetWsaError(e); }
};
} // namespace

WSAEVENT WSACreateEvent(void) { return CreateEventA(NULL, TRUE, FALSE, NULL); }
BOOL WSACloseEvent(WSAEVENT ev)
{
    WsaCall call;
    {
        std::lock_guard<std::mutex> g(g_lock);
        for (auto it = g_assoc.begin(); it != g_assoc.end();)
            it = (it->second.ev == ev) ? g_assoc.erase(it) : std::next(it);
        WakeAllLocked();
    }
    return CloseHandle(ev);
}
BOOL WSASetEvent(WSAEVENT ev)
{
    WsaCall call;
    BOOL r = SetEvent(ev);
    std::lock_guard<std::mutex> g(g_lock);
    WakeAllLocked();
    return r;
}
BOOL WSAResetEvent(WSAEVENT ev) { return ResetEvent(ev); }

int WSAEventSelect(SOCKET s, WSAEVENT ev, LONG events)
{
    WsaCall call;
    int fd = (int)s;
    std::lock_guard<std::mutex> g(g_lock);
    if (!ev || events == 0) {
        if (g_assoc.erase(s))
            WakeAllLocked();
        return 0;
    }
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0) { call.Fail(ENOTSOCK); return SOCKET_ERROR; }
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);   // Winsock makes the socket non-blocking too
    int type = 0, listening = 0;
    socklen_t tl = sizeof(type), ll = sizeof(listening);
    getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &tl);
    getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &listening, &ll);
    Assoc a;
    a.ev = ev;
    a.mask = events;
    a.gen = StateLocked(s).gen;
    a.dead = false;
    a.connecting = type == SOCK_STREAM && !listening && !IsConnected(fd) && errno == ENOTCONN;
    a.connDone = false;
    a.connErr = 0;
    a.writeReported = false;
    a.closeReported = false;
    g_assoc[s] = a;
    WakeAllLocked();
    return 0;
}

DWORD WSAWaitForMultipleEvents(DWORD n, const WSAEVENT *evs, BOOL waitAll, DWORD ms, BOOL alertable)
{
    (void)waitAll; (void)alertable;   // waitAll is never used by the game (Winsock semantics: any)
    WsaCall call;
    if (n == 0 || n > WSA_MAXIMUM_WAIT_EVENTS || !evs) {
        call.Fail(WSA_INVALID_PARAMETER);
        return WSA_WAIT_FAILED;
    }
    // Windows takes the handles when the wait starts; an invalid one fails the wait at once
    WSAEVENT h[WSA_MAXIMUM_WAIT_EVENTS];
    for (DWORD i = 0; i < n; ++i) {
        h[i] = evs[i];
        if (h[i] == WSA_INVALID_EVENT) {
            call.Fail(WSA_INVALID_HANDLE);   // WSAGetLastError() == GetLastError(), as on Windows
            return WSA_WAIT_FAILED;
        }
    }
    const uint64_t deadline = (ms == WSA_INFINITE) ? 0 : NowMs() + ms;

    Waker *w;
    {
        std::lock_guard<std::mutex> g(g_lock);
        w = TakeWakerLocked();
        if (w) g_waiting.push_back(w);
    }
    DWORD result = WSA_WAIT_TIMEOUT;
    std::vector<pollfd> fds;
    for (;;) {
        // 1) events signaled already (WSASetEvent, or network events not yet enumerated)
        bool done = false;
        for (DWORD i = 0; i < n && !done; ++i)
            if (WaitForSingleObject(h[i], 0) == WAIT_OBJECT_0) {
                result = WSA_WAIT_EVENT_0 + i;
                done = true;
            }
        // 2) network events of the associated sockets; otherwise collect the poll set
        fds.clear();
        bool recheck = false;
        if (!done) {
            std::lock_guard<std::mutex> g(g_lock);
            for (DWORD i = 0; i < n && !done; ++i)
                for (auto it = g_assoc.begin(); it != g_assoc.end();) {
                    if (it->second.ev != h[i]) { ++it; continue; }
                    // an association left over from an earlier socket on this descriptor number
                    // (or from one closed behind our back) is dropped, never polled
                    if (!LiveLocked(it->first, it->second)) { it = g_assoc.erase(it); continue; }
                    int shut = StateLocked(it->first).shut;
                    if (Pending(it->first, it->second, shut, NULL, false)) {
                        SetEvent(h[i]);
                        result = WSA_WAIT_EVENT_0 + i;
                        done = true;
                        break;
                    }
                    if (it->second.dead) { it = g_assoc.erase(it); continue; }
                    short m = PollMask(it->first, it->second, shut, &recheck);
                    if (m) fds.push_back(pollfd{ (int)it->first, m, 0 });
                    ++it;
                }
        }
        if (done) break;
        // 3) block until a socket is ready, a waker fires or the time is up
        int timeout = -1;
        if (ms != WSA_INFINITE) {
            uint64_t now = NowMs();
            if (now >= deadline) { result = WSA_WAIT_TIMEOUT; break; }
            timeout = (int)(deadline - now);
        }
        if (recheck && (timeout < 0 || timeout > kShutRecheckMs)) timeout = kShutRecheckMs;
        if (w) fds.push_back(pollfd{ w->rd, POLLIN, 0 });
        else if (timeout < 0 || timeout > 5) timeout = 5;   // no pipe (fd exhaustion): poll every 5 ms
        int r = poll(fds.empty() ? NULL : fds.data(), (nfds_t)fds.size(), timeout);
        if (r < 0 && errno != EINTR) {
            call.Fail(WSAENETDOWN);
            result = WSA_WAIT_FAILED;
            break;
        }
        if (w && r > 0 && (fds.back().revents & POLLIN))
            Drain(w->rd);
        // a descriptor closed while we slept was dropped from the associations (and woke us), a
        // reused one is only polled again if it was associated anew: every pass re-reads them
    }
    if (w) {
        std::lock_guard<std::mutex> g(g_lock);
        for (size_t i = 0; i < g_waiting.size(); ++i)
            if (g_waiting[i] == w) { g_waiting.erase(g_waiting.begin() + (long)i); break; }
        Drain(w->rd);
        g_idle.push_back(w);
    }
    return result;
}

int WSAEnumNetworkEvents(SOCKET s, WSAEVENT ev, LPWSANETWORKEVENTS out)
{
    WsaCall call;
    if (!out) { call.Fail(EFAULT); return SOCKET_ERROR; }
    memset(out, 0, sizeof(*out));
    std::lock_guard<std::mutex> g(g_lock);
    auto it = g_assoc.find(s);
    if (it != g_assoc.end() && !LiveLocked(s, it->second)) {
        g_assoc.erase(it);   // made for an earlier socket on this descriptor number
        it = g_assoc.end();
    }
    if (it != g_assoc.end()) {
        out->lNetworkEvents = Pending(s, it->second, StateLocked(s).shut, out->iErrorCode, true);
        if (it->second.dead) {
            g_assoc.erase(it);
            call.Fail(ENOTSOCK);
            return SOCKET_ERROR;
        }
    } else if (fcntl((int)s, F_GETFD) < 0) {
        call.Fail(ENOTSOCK);   // closed (Winsock: not a socket any more)
        return SOCKET_ERROR;
    }
    // an open socket without an association has no network events recorded: success, nothing
    // set; hEventObject is only reset (Windows does not check that it is the associated event)
    if (ev) ResetEvent(ev);
    return 0;
}

int WSAIoctl(SOCKET s, DWORD code, void *in, DWORD inLen, void *out, DWORD outLen, DWORD *ret,
             void *overlapped, void *completion)
{
    (void)out; (void)outLen; (void)overlapped; (void)completion;
    WsaCall call;
    if (ret) *ret = 0;
    if (code == SIO_KEEPALIVE_VALS && in && inLen >= sizeof(tcp_keepalive)) {
        const tcp_keepalive *k = (const tcp_keepalive *)in;
        int fd = (int)s, on = k->onoff ? 1 : 0;
        if (setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on)) != 0) { call.Fail(errno); return SOCKET_ERROR; }
        if (on) {
            int idle = (int)(k->keepalivetime / 1000), intvl = (int)(k->keepaliveinterval / 1000);
            if (idle < 1) idle = 1;
            if (intvl < 1) intvl = 1;
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &idle, sizeof(idle));
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
        }
        return 0;
    }
    call.Fail(EOPNOTSUPP);
    return SOCKET_ERROR;
}

// ---- Winsock calls -----------------------------------------------------------------------------
SOCKET ltc_socket(int af, int type, int protocol)
{
    WsaCall call;
    int fd = socket(af, type, protocol);
    if (fd < 0) { call.Fail(errno); return INVALID_SOCKET; }
    if ((type & 0xFF) == SOCK_STREAM) {
        // B12: a send() to a peer that went away fails with EPIPE instead of raising SIGPIPE
        // (Winsock never raises a signal; the lobby connection dying must not kill the client)
        int on = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
    }
    // a new socket on this number: a new generation, nothing shut down. An association left by
    // a socket that was closed without ltc_closesocket is stale from now on (waiters and
    // WSAEnumNetworkEvents drop it; WSAEventSelect on the new socket replaces it)
    std::lock_guard<std::mutex> g(g_lock);
    SockState &st = g_sock[(SOCKET)fd];
    st.gen++;
    st.shut = 0;
    if (g_assoc.count((SOCKET)fd))
        WakeAllLocked();
    return (SOCKET)fd;
}

int ltc_connect(SOCKET s, const struct sockaddr *name, int namelen)
{
    WsaCall call;
    if (connect((int)s, name, (socklen_t)namelen) == 0) return 0;
    int e = errno;
    if (e == EINPROGRESS) {
        e = EWOULDBLOCK;   // Winsock: a non-blocking connect in progress is WSAEWOULDBLOCK
        std::lock_guard<std::mutex> g(g_lock);
        auto it = g_assoc.find(s);
        if (it != g_assoc.end() && !it->second.connecting) {
            it->second.connecting = true;   // FD_CONNECT will report the outcome
            it->second.connDone = false;
            it->second.connErr = 0;
            WakeAllLocked();
        }
    }
    call.Fail(e);
    return SOCKET_ERROR;
}

int ltc_send(SOCKET s, const void *buf, int len, int flags)
{
    WsaCall call;
    ssize_t r = send((int)s, buf, len < 0 ? 0 : (size_t)len, flags);
    if (r >= 0) return (int)r;
    int e = errno;
    if (e == EPIPE) e = ECONNRESET;   // no WSAEPIPE: Winsock reports the dead connection as reset
    if (e == EWOULDBLOCK) {
        // Winsock re-enables FD_WRITE after a send() failed with WSAEWOULDBLOCK
        std::lock_guard<std::mutex> g(g_lock);
        auto it = g_assoc.find(s);
        if (it != g_assoc.end() && it->second.writeReported) {
            it->second.writeReported = false;
            WakeAllLocked();
        }
    }
    call.Fail(e);
    return SOCKET_ERROR;
}

int ltc_recv(SOCKET s, void *buf, int len, int flags)
{
    WsaCall call;
    ssize_t r = recv((int)s, buf, len < 0 ? 0 : (size_t)len, flags);
    if (r >= 0) return (int)r;
    int e = errno;
    if (e == EPIPE) e = ECONNRESET;
    call.Fail(e);
    return SOCKET_ERROR;
}

int ltc_shutdown(SOCKET s, int how)
{
    WsaCall call;
    int bits = (how == SHUT_RD) ? SHUT_RD_BIT : (how == SHUT_WR) ? SHUT_WR_BIT : (how == SHUT_RDWR) ? (SHUT_RD_BIT | SHUT_WR_BIT) : 0;
    // The local shutdown is recorded together with the system call, under the lock the event
    // code reads the sockets with, so no waiter ever sees the local EOF / POLLHUP it causes
    // without knowing where it came from (shutdown(2) does not block). CConnection::Clean calls
    // shutdown(SD_BOTH) right before closesocket while the AsyncProc thread may sit in a wait.
    std::lock_guard<std::mutex> g(g_lock);
    if (shutdown((int)s, how) != 0) {
        int e = errno;
        call.Fail(e == EBADF ? ENOTSOCK : e);
        return SOCKET_ERROR;
    }
    if (bits) {
        g_sock[s].shut |= bits;
        if (g_assoc.count(s))
            WakeAllLocked();   // waiters stop polling it (POLLHUP stays up from now on)
    }
    return 0;
}

int ltc_closesocket(SOCKET s)
{
    WsaCall call;
    {
        // drop the association first (and wake the waiters, so none keeps polling the number
        // that the next socket() may reuse) and start a new generation for the number
        std::lock_guard<std::mutex> g(g_lock);
        SockState &st = g_sock[s];
        st.gen++;
        st.shut = 0;
        if (g_assoc.erase(s))
            WakeAllLocked();
    }
    if (close((int)s) == 0) return 0;
    call.Fail(errno == EBADF ? ENOTSOCK : errno);
    return SOCKET_ERROR;
}
