// test_net - compat network layer (WP-NET): Winsock calls with Winsock error reporting and
// SO_NOSIGPIPE (B12), the WSAEventSelect model on poll(2) + wake-up pipes (blocking waits, FD_*
// one-shot rules, local shutdown raising no event, closesocket ending the association, the
// per-descriptor generation), one Winsock error slot (WSAGetLastError() == GetLastError()),
// GetAdaptersInfo / UuidCreateSequential (one Ethernet adapter, the hardware MAC), ShellExecute
// (LaunchServices; dry run here; no programs).
#include <windows.h>
#include <winsock2.h>
#include <iphlpapi.h>
#include <rpc.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <signal.h>
#include <ifaddrs.h>
#include <net/if_dl.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

static int g_fail = 0, g_ok = 0;
#define CHECK(c) do { if (c) ++g_ok; else { ++g_fail; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static long NowMs()
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}

static SOCKET Listener(sockaddr_in *addr)
{
    SOCKET l = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    memset(addr, 0, sizeof(*addr));
    addr->sin_family = AF_INET;
    addr->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind((int)l, (sockaddr *)addr, sizeof(*addr));
    listen((int)l, 8);
    socklen_t len = sizeof(*addr);
    getsockname((int)l, (sockaddr *)addr, &len);
    return l;
}

// a connected pair: *client (compat socket) and *server (accepted end)
static void Pair(SOCKET l, const sockaddr_in &addr, SOCKET *client, SOCKET *server)
{
    *client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (connect(*client, (const sockaddr *)&addr, sizeof(addr)) != 0)
        CHECK(!"connect to the test listener");   // (setup: counted only when it fails)
    *server = (SOCKET)accept((int)l, NULL, NULL);
}

// a new compat socket on exactly descriptor number `fd` (which must be free): POSIX hands out the
// lowest free number, so the holes below it are filled first and given back afterwards
static SOCKET SocketOn(int fd)
{
    std::vector<SOCKET> holes;
    SOCKET s;
    while ((s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)) != INVALID_SOCKET && (int)s < fd)
        holes.push_back(s);
    for (SOCKET h : holes) closesocket(h);
    return s;
}

static long CpuUs()
{
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1000000L + r.ru_utime.tv_usec + r.ru_stime.tv_usec;
}

static void SetNonBlocking(SOCKET s)
{
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}

static void MacOfEn0(unsigned char mac[6], bool *found)
{
    *found = false;
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) return;
    for (struct ifaddrs *cur = list; cur; cur = cur->ifa_next)
        if (cur->ifa_addr && cur->ifa_addr->sa_family == AF_LINK && strcmp(cur->ifa_name, "en0") == 0) {
            const sockaddr_dl *sdl = (const sockaddr_dl *)cur->ifa_addr;
            if (sdl->sdl_alen == 6) { memcpy(mac, LLADDR(sdl), 6); *found = true; }
        }
    freeifaddrs(list);
}

int main()
{
    // SIGPIPE keeps its default action (terminate): B12 must hold without the host's SIG_IGN
    signal(SIGPIPE, SIG_DFL);
    sockaddr_in addr;
    SOCKET l = Listener(&addr);
    CHECK(l != INVALID_SOCKET);

    // ---- socket(): SO_NOSIGPIPE on TCP sockets -----------------------------------------------------
    {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        int v = 0;
        socklen_t vl = sizeof(v);
        CHECK(getsockopt((int)s, SOL_SOCKET, SO_NOSIGPIPE, &v, &vl) == 0 && v != 0);
        CHECK(closesocket(s) == 0);
    }

    // ---- send() to a dead peer: an error (WSAECONNRESET in GetLastError()), no SIGPIPE --------------
    {
        SOCKET c, a;
        Pair(l, addr, &c, &a);
        CHECK(closesocket(a) == 0);
        usleep(20000);
        char buf[512] = { 0 };
        int r = 0, wsaErr = 0;
        DWORD lastErr = 0;
        for (int i = 0; i < 50; ++i) {
            r = send(c, buf, sizeof(buf), 0);
            if (r == SOCKET_ERROR) { wsaErr = WSAGetLastError(); lastErr = GetLastError(); break; }
            usleep(2000);
        }
        CHECK(r == SOCKET_ERROR);
        printf("  send to a dead peer: error %u (%s), process alive\n", (unsigned)lastErr, strerror((int)lastErr));
        CHECK(lastErr == WSAECONNRESET && wsaErr == WSAECONNRESET);
        closesocket(c);
    }

    // ---- connect/recv errors land in GetLastError() (Connection.cpp / AsyncConnection.cpp read it) --
    {
        sockaddr_in dead;
        SOCKET t = Listener(&dead);
        closesocket(t);   // nothing listens there now
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        SetLastError(0);
        CHECK(connect(s, (const sockaddr *)&dead, sizeof(dead)) == SOCKET_ERROR);
        CHECK(GetLastError() == WSAECONNREFUSED);
        closesocket(s);

        SOCKET c, a;
        Pair(l, addr, &c, &a);
        SetNonBlocking(c);
        char b[8];
        SetLastError(0);
        CHECK(recv(c, b, sizeof(b), 0) == SOCKET_ERROR);
        CHECK(GetLastError() == WSAEWOULDBLOCK);
        SetLastError(1234);
        CHECK(send(c, "x", 1, 0) == 1);
        CHECK(GetLastError() == 1234);   // success leaves the error slot alone (Winsock)
        closesocket(c);
        closesocket(a);

        SOCKET n = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        SetNonBlocking(n);
        int r = connect(n, (const sockaddr *)&addr, sizeof(addr));
        CHECK(r == SOCKET_ERROR && GetLastError() == WSAEWOULDBLOCK && WSAGetLastError() == WSAEWOULDBLOCK);
        SOCKET na = (SOCKET)accept((int)l, NULL, NULL);
        closesocket(n);
        closesocket(na);
    }

    // ---- WSAEventSelect model --------------------------------------------------------------------------
    {
        SOCKET c, a;
        Pair(l, addr, &c, &a);
        WSAEVENT ev = WSACreateEvent();
        CHECK(WSAEventSelect(c, ev, FD_CONNECT | FD_CLOSE | FD_READ | FD_WRITE) == 0);
        WSANETWORKEVENTS ne;
        // the first FD_WRITE once the connection is up
        CHECK(WSAWaitForMultipleEvents(1, &ev, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(c, ev, &ne) == 0 && ne.lNetworkEvents == FD_WRITE);
        // ... and only once: a quiet socket times out
        long t0 = NowMs();
        CHECK(WSAWaitForMultipleEvents(1, &ev, FALSE, 60, FALSE) == WSA_WAIT_TIMEOUT);
        CHECK(NowMs() - t0 >= 55);

        // an idle wait blocks (one poll) instead of sleeping in 5 ms steps
        struct rusage r0, r1;
        getrusage(RUSAGE_SELF, &r0);
        CHECK(WSAWaitForMultipleEvents(1, &ev, FALSE, 300, FALSE) == WSA_WAIT_TIMEOUT);
        getrusage(RUSAGE_SELF, &r1);
        long switches = r1.ru_nvcsw - r0.ru_nvcsw;
        long cpuUs = (r1.ru_utime.tv_sec - r0.ru_utime.tv_sec) * 1000000L + (r1.ru_utime.tv_usec - r0.ru_utime.tv_usec) +
                     (r1.ru_stime.tv_sec - r0.ru_stime.tv_sec) * 1000000L + (r1.ru_stime.tv_usec - r0.ru_stime.tv_usec);
        printf("  idle 300 ms wait: %ld voluntary context switches, %ld us CPU\n", switches, cpuUs);
        CHECK(switches < 10);   // 5 ms polling: ~60
        CHECK(cpuUs < 5000);

        // data from the peer wakes a blocked (INFINITE) waiter at once
        std::atomic<long> woke(0);
        std::atomic<DWORD> res(0);
        std::thread waiter([&] {
            res = WSAWaitForMultipleEvents(1, &ev, FALSE, WSA_INFINITE, FALSE);
            woke = NowMs();
        });
        usleep(50000);
        long sent = NowMs();
        ::send((int)a, "hello", 5, 0);
        waiter.join();
        CHECK(res == WSA_WAIT_EVENT_0);
        CHECK(woke - sent < 40);
        CHECK(WSAEnumNetworkEvents(c, ev, &ne) == 0 && ne.lNetworkEvents == FD_READ);
        char b[16];
        CHECK(recv(c, b, sizeof(b), 0) == 5 && memcmp(b, "hello", 5) == 0);

        // WSASetEvent wakes a blocked waiter
        WSAEVENT ev2 = WSACreateEvent();
        WSAEVENT both[2] = { ev, ev2 };
        std::thread waiter2([&] {
            res = WSAWaitForMultipleEvents(2, both, FALSE, 5000, FALSE);
            woke = NowMs();
        });
        usleep(50000);
        sent = NowMs();
        WSASetEvent(ev2);
        waiter2.join();
        CHECK(res == WSA_WAIT_EVENT_0 + 1);
        CHECK(woke - sent < 40);
        WSAResetEvent(ev2);

        // FD_WRITE again after a send() that would block (Winsock's re-enabling rule)
        char big[65536];
        memset(big, 'x', sizeof(big));
        int r = 0, total = 0;
        for (int i = 0; i < 1000 && r != SOCKET_ERROR; ++i) {
            r = send(c, big, sizeof(big), 0);
            if (r > 0) total += r;
        }
        CHECK(r == SOCKET_ERROR && GetLastError() == WSAEWOULDBLOCK);
        // one error slot: WSASetLastError lands in GetLastError() too (CConnection::Send(CMsge*)
        // retries while GetLastError() == WSAEWOULDBLOCK; Send(char*) on a closed connection
        // answers WSASetLastError(WSAEBADF), which must end that loop)
        WSASetLastError(WSAEBADF);
        CHECK(GetLastError() == WSAEBADF && WSAGetLastError() == WSAEBADF);
        // ... and a call that succeeds (or times out) leaves both alone (the wait drains its
        // wake-up pipe down to EAGAIN on the way out)
        WSASetLastError(1234);
        CHECK(WSAWaitForMultipleEvents(1, &ev2, FALSE, 1, FALSE) == WSA_WAIT_TIMEOUT);
        CHECK(WSAGetLastError() == 1234 && GetLastError() == 1234);
        std::thread drain([&] {
            char sink[65536];
            int got = 0;
            usleep(30000);
            while (got < total) {
                ssize_t n = ::recv((int)a, sink, sizeof(sink), 0);
                if (n <= 0) break;
                got += (int)n;
            }
        });
        CHECK(WSAWaitForMultipleEvents(1, &ev, FALSE, 2000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(c, ev, &ne) == 0 && (ne.lNetworkEvents & FD_WRITE));
        drain.join();

        // the peer closes: FD_CLOSE once, then the dead socket does not spin the waiter
        ::close((int)a);
        CHECK(WSAWaitForMultipleEvents(1, &ev, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(c, ev, &ne) == 0 && (ne.lNetworkEvents & FD_CLOSE) && ne.iErrorCode[FD_CLOSE_BIT] == 0);
        getrusage(RUSAGE_SELF, &r0);
        CHECK(WSAWaitForMultipleEvents(1, &ev, FALSE, 150, FALSE) == WSA_WAIT_TIMEOUT);
        getrusage(RUSAGE_SELF, &r1);
        CHECK(r1.ru_nvcsw - r0.ru_nvcsw < 10);

        // closesocket ends the association: enumerating it fails like a closed Winsock socket, and
        // the next socket on the same descriptor number does not inherit the event
        int oldfd = (int)c;
        CHECK(closesocket(c) == 0);
        CHECK(WSAEnumNetworkEvents(c, ev, &ne) == SOCKET_ERROR && WSAGetLastError() == WSAENOTSOCK &&
              GetLastError() == WSAENOTSOCK);
        SOCKET d = SocketOn(oldfd);
        CHECK((int)d == oldfd);   // the number really is reused
        CHECK(connect(d, (const sockaddr *)&addr, sizeof(addr)) == 0);
        SOCKET da = (SOCKET)accept((int)l, NULL, NULL);
        ::send((int)da, "z", 1, 0);
        CHECK(WSAWaitForMultipleEvents(1, &ev, FALSE, 100, FALSE) == WSA_WAIT_TIMEOUT);
        // an open socket without an association has nothing recorded (Windows: success, no events)
        CHECK(WSAEnumNetworkEvents(d, ev, &ne) == 0 && ne.lNetworkEvents == 0);
        WSAEVENT ev3 = WSACreateEvent();
        CHECK(WSAEventSelect(d, ev3, FD_READ | FD_CLOSE) == 0);
        CHECK(WSAWaitForMultipleEvents(1, &ev3, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WaitForSingleObject(ev3, 0) == WAIT_OBJECT_0);
        // hEventObject is only reset, whichever event it is (Windows does not compare it with the
        // associated one): the socket's events are reported, the associated event stays set
        SetEvent(ev);
        CHECK(WSAEnumNetworkEvents(d, ev, &ne) == 0 && ne.lNetworkEvents == FD_READ);
        CHECK(WaitForSingleObject(ev, 0) == WAIT_TIMEOUT && WaitForSingleObject(ev3, 0) == WAIT_OBJECT_0);
        CHECK(WSAEnumNetworkEvents(d, ev3, &ne) == 0 && ne.lNetworkEvents == FD_READ);   // level: still unread
        CHECK(WaitForSingleObject(ev3, 0) == WAIT_TIMEOUT);
        closesocket(d);
        closesocket(da);

        // generation: an association whose socket was closed behind compat's back (plain close())
        // is stale once a new socket gets the number; and before that, the closed descriptor
        // (poll: POLLNVAL) does not spin a waiter
        {
            SOCKET x, xa;
            Pair(l, addr, &x, &xa);
            WSAEVENT evx = WSACreateEvent();
            CHECK(WSAEventSelect(x, evx, FD_READ | FD_WRITE | FD_CLOSE) == 0);
            CHECK(WSAWaitForMultipleEvents(1, &evx, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
            CHECK(WSAEnumNetworkEvents(x, evx, &ne) == 0 && ne.lNetworkEvents == FD_WRITE);
            int xfd = (int)x;
            ::close(xfd);
            long cpu0 = CpuUs();
            CHECK(WSAWaitForMultipleEvents(1, &evx, FALSE, 100, FALSE) == WSA_WAIT_TIMEOUT);
            CHECK(CpuUs() - cpu0 < 20000);
            CHECK(WSAEnumNetworkEvents(x, evx, &ne) == SOCKET_ERROR && WSAGetLastError() == WSAENOTSOCK);
            closesocket(xa);

            Pair(l, addr, &x, &xa);
            CHECK(WSAEventSelect(x, evx, FD_READ | FD_WRITE | FD_CLOSE) == 0);
            CHECK(WSAWaitForMultipleEvents(1, &evx, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
            CHECK(WSAEnumNetworkEvents(x, evx, &ne) == 0 && ne.lNetworkEvents == FD_WRITE);
            xfd = (int)x;
            ::close(xfd);                     // no ltc_closesocket: the association survives ...
            SOCKET y = SocketOn(xfd);         // ... until a new socket gets the number
            CHECK((int)y == xfd);
            CHECK(connect(y, (const sockaddr *)&addr, sizeof(addr)) == 0);
            SOCKET ya = (SOCKET)accept((int)l, NULL, NULL);
            ::send((int)ya, "q", 1, 0);
            usleep(10000);
            CHECK(WSAWaitForMultipleEvents(1, &evx, FALSE, 100, FALSE) == WSA_WAIT_TIMEOUT);   // not y's event
            CHECK(WSAEnumNetworkEvents(y, evx, &ne) == 0 && ne.lNetworkEvents == 0);
            WSAEVENT evy = WSACreateEvent();
            CHECK(WSAEventSelect(y, evy, FD_READ | FD_CLOSE) == 0);
            CHECK(WSAWaitForMultipleEvents(1, &evy, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
            CHECK(WSAEnumNetworkEvents(y, evy, &ne) == 0 && ne.lNetworkEvents == FD_READ);
            closesocket(y);
            closesocket(ya);
            closesocket(xa);
            WSACloseEvent(evy);
            WSACloseEvent(evx);
        }

        // a NULL handle fails the wait (Windows: WSA_INVALID_HANDLE); AsyncProc relies on it
        WSAEVENT none = WSA_INVALID_EVENT;
        CHECK(WSAWaitForMultipleEvents(1, &none, FALSE, 100, FALSE) == WSA_WAIT_FAILED);
        CHECK(GetLastError() == WSA_INVALID_HANDLE && WSAGetLastError() == WSA_INVALID_HANDLE);

        // non-blocking connect: FD_CONNECT (+ the first FD_WRITE), and a refused one
        SOCKET n = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        WSAEVENT evc = WSACreateEvent();
        WSASetLastError(1234);
        CHECK(WSAEventSelect(n, evc, FD_CONNECT | FD_WRITE | FD_READ | FD_CLOSE) == 0);
        CHECK(WSAGetLastError() == 1234 && GetLastError() == 1234);   // (its getpeername failed: ENOTCONN)
        CHECK(WSAWaitForMultipleEvents(1, &evc, FALSE, 50, FALSE) == WSA_WAIT_TIMEOUT);   // nothing yet
        int cr = connect(n, (const sockaddr *)&addr, sizeof(addr));
        CHECK(cr == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK);
        CHECK(WSAWaitForMultipleEvents(1, &evc, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(n, evc, &ne) == 0 && (ne.lNetworkEvents & FD_CONNECT) && ne.iErrorCode[FD_CONNECT_BIT] == 0);
        SOCKET na = (SOCKET)accept((int)l, NULL, NULL);
        closesocket(n);
        closesocket(na);
        sockaddr_in dead;
        SOCKET t = Listener(&dead);
        closesocket(t);
        n = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        CHECK(WSAEventSelect(n, evc, FD_CONNECT | FD_WRITE | FD_READ | FD_CLOSE) == 0);
        connect(n, (const sockaddr *)&dead, sizeof(dead));
        CHECK(WSAWaitForMultipleEvents(1, &evc, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(n, evc, &ne) == 0 && (ne.lNetworkEvents & FD_CONNECT) &&
              ne.iErrorCode[FD_CONNECT_BIT] == WSAECONNREFUSED);
        closesocket(n);
        WSACloseEvent(evc);
        WSACloseEvent(ev3);
        WSACloseEvent(ev2);
        WSACloseEvent(ev);
    }

    // ---- local shutdown() is no network event ----------------------------------------------------------
    {
        // CConnection::Clean: shutdown(SD_BOTH) + closesocket while the AsyncProc thread waits on the
        // socket (blocked in poll). Winsock records FD_CLOSE only for the peer's close; a spurious one
        // here would post WM_DISCON_MESSAGE right after the server selection. The thread below runs
        // AsyncProc's loop; the gap between shutdown and closesocket is none, a yield or 1 ms.
        int spurious = 0, runs = 0;
        for (int i = 0; i < 300; ++i) {
            SOCKET c, a;
            Pair(l, addr, &c, &a);
            WSAEVENT e = WSACreateEvent();
            if (WSAEventSelect(c, e, FD_CONNECT | FD_CLOSE | FD_READ | FD_WRITE) != 0) break;
            std::atomic<SOCKET> sock(c);
            std::atomic<bool> run(true), ready(false);
            std::atomic<int> closes(0);
            std::thread t([&] {
                while (run) {
                    DWORD r = WSAWaitForMultipleEvents(1, &e, FALSE, 100, FALSE);
                    if (r == WSA_WAIT_TIMEOUT) continue;
                    if (r != WSA_WAIT_EVENT_0 || !run) break;
                    WSANETWORKEVENTS ne;
                    if (WSAEnumNetworkEvents(sock, e, &ne) == SOCKET_ERROR) break;
                    if (ne.lNetworkEvents & FD_WRITE) ready = true;
                    if (ne.lNetworkEvents & FD_CLOSE) { ++closes; break; }
                }
            });
            for (int k = 0; k < 2000 && !ready; ++k) usleep(100);
            usleep(200);   // the thread is back in its wait
            shutdown(c, SD_BOTH);
            if (i % 3 == 1) sched_yield();
            else if (i % 3 == 2) usleep(1000);
            closesocket(c);
            sock = INVALID_SOCKET;
            run = false;
            WSASetEvent(e);
            t.join();
            spurious += closes;
            ++runs;
            closesocket(a);
            WSACloseEvent(e);
        }
        printf("  shutdown(SD_BOTH) + closesocket under a waiting thread: %d spurious FD_CLOSE in %d runs\n", spurious, runs);
        CHECK(spurious == 0 && runs == 300);

        // SD_SEND: no FD_CLOSE (POLLHUP is up at once), no spinning; data and the peer's close still arrive
        SOCKET c, a;
        Pair(l, addr, &c, &a);
        WSAEVENT e = WSACreateEvent();
        WSANETWORKEVENTS ne;
        CHECK(WSAEventSelect(c, e, FD_CLOSE | FD_READ | FD_WRITE) == 0);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(c, e, &ne) == 0 && ne.lNetworkEvents == FD_WRITE);
        CHECK(shutdown(c, SD_SEND) == 0);
        long cpu0 = CpuUs();
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 150, FALSE) == WSA_WAIT_TIMEOUT);
        long cpu = CpuUs() - cpu0;
        printf("  half-closed (SD_SEND) socket, 150 ms wait: %ld us CPU\n", cpu);
        CHECK(cpu < 20000);
        ::send((int)a, "after", 5, 0);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(c, e, &ne) == 0 && ne.lNetworkEvents == FD_READ);
        char b[16];
        CHECK(recv(c, b, sizeof(b), 0) == 5);
        ::close((int)a);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(c, e, &ne) == 0 && ne.lNetworkEvents == FD_CLOSE && ne.iErrorCode[FD_CLOSE_BIT] == 0);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 50, FALSE) == WSA_WAIT_TIMEOUT);   // once
        closesocket(c);

        // SD_BOTH: nothing while the peer stays; its close (the close indication) is FD_CLOSE, once
        Pair(l, addr, &c, &a);
        CHECK(WSAEventSelect(c, e, FD_CLOSE | FD_READ | FD_WRITE) == 0);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(c, e, &ne) == 0 && ne.lNetworkEvents == FD_WRITE);
        ::send((int)a, "lost", 4, 0);
        usleep(10000);
        CHECK(shutdown(c, SD_BOTH) == 0);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 100, FALSE) == WSA_WAIT_TIMEOUT);   // no FD_READ/FD_CLOSE
        CHECK(WSAEnumNetworkEvents(c, e, &ne) == 0 && ne.lNetworkEvents == 0);
        long t0 = NowMs();
        ::close((int)a);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        long dt = NowMs() - t0;
        CHECK(WSAEnumNetworkEvents(c, e, &ne) == 0 && ne.lNetworkEvents == FD_CLOSE && ne.iErrorCode[FD_CLOSE_BIT] == 0);
        printf("  peer close after shutdown(SD_BOTH): FD_CLOSE after %ld ms\n", dt);
        CHECK(dt < 100);
        cpu0 = CpuUs();
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 100, FALSE) == WSA_WAIT_TIMEOUT);   // once, no spin
        CHECK(CpuUs() - cpu0 < 20000);
        closesocket(c);
        // ... and a reset by the peer is FD_CLOSE with WSAECONNRESET
        Pair(l, addr, &c, &a);
        CHECK(WSAEventSelect(c, e, FD_CLOSE | FD_READ) == 0);
        CHECK(shutdown(c, SD_BOTH) == 0);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 50, FALSE) == WSA_WAIT_TIMEOUT);
        struct linger lg = { 1, 0 };
        setsockopt((int)a, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
        ::close((int)a);
        CHECK(WSAWaitForMultipleEvents(1, &e, FALSE, 1000, FALSE) == WSA_WAIT_EVENT_0);
        CHECK(WSAEnumNetworkEvents(c, e, &ne) == 0 && ne.lNetworkEvents == FD_CLOSE && ne.iErrorCode[FD_CLOSE_BIT] == WSAECONNRESET);
        closesocket(c);
        WSACloseEvent(e);

        // shutdown() errors are Winsock errors in both slots
        SOCKET u = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        SetLastError(0);
        CHECK(shutdown(u, SD_BOTH) == SOCKET_ERROR && GetLastError() == WSAENOTCONN && WSAGetLastError() == WSAENOTCONN);
        closesocket(u);
    }
    closesocket(l);

    // ---- GetAdaptersInfo: one Ethernet adapter with the hardware MAC (IOKit primary interface) ----------
    unsigned char mac0[6] = { 0 };
    {
        ULONG len = 0;
        CHECK(GetAdaptersInfo(NULL, &len) == ERROR_BUFFER_OVERFLOW && len == sizeof(IP_ADAPTER_INFO));
        IP_ADAPTER_INFO info[16];
        memset(info, 0xAB, sizeof(info));   // the login code walks the list without checking the result
        DWORD dwBufLen = sizeof(info);
        CHECK(GetAdaptersInfo(info, &dwBufLen) == ERROR_SUCCESS);
        CHECK(info[0].Next == NULL);
        CHECK(info[0].Type == MIB_IF_TYPE_ETHERNET && info[0].AddressLength == 6);
        memcpy(mac0, info[0].Address, 6);
        CHECK((mac0[0] | mac0[1] | mac0[2] | mac0[3] | mac0[4] | mac0[5]) != 0);
        // the hardware address (IOKit primary interface): getifaddrs only shows 02:00:00:00:00:00
        // to ordinary processes on current macOS, and a private Wi-Fi address otherwise
        static const unsigned char kHidden[6] = { 0x02, 0, 0, 0, 0, 0 };
        CHECK(memcmp(mac0, kHidden, 6) != 0 && (mac0[0] & 1) == 0);
        unsigned char en0[6];
        bool haveEn0;
        MacOfEn0(en0, &haveEn0);
        if (haveEn0)
            printf("  getifaddrs en0: %02X-%02X-%02X-%02X-%02X-%02X\n", en0[0], en0[1], en0[2], en0[3], en0[4], en0[5]);
        printf("  adapter %s \"%s\" %02X-%02X-%02X-%02X-%02X-%02X ip %s mask %s gateway %s\n", info[0].AdapterName,
               info[0].Description, mac0[0], mac0[1], mac0[2], mac0[3], mac0[4], mac0[5],
               info[0].IpAddressList.IpAddress.String, info[0].IpAddressList.IpMask.String,
               info[0].GatewayList.IpAddress.String);
        IP_ADAPTER_INFO again;
        ULONG l2 = sizeof(again);
        CHECK(GetAdaptersInfo(&again, &l2) == ERROR_SUCCESS && memcmp(again.Address, mac0, 6) == 0);
        // CXMLScreenLogin::GetLocalMacAddress2's walk
        BYTE orig[16] = { 0 };
        PIP_ADAPTER_INFO p = info;
        int adapters = 0;
        do {
            ++adapters;
            if (p->Type == MIB_IF_TYPE_ETHERNET) {
                BOOL use = TRUE;
                for (int j = 0; j < 6 && use; j++) {
                    if (p->Address[j] > orig[j]) break;
                    else if (p->Address[j] < orig[j]) use = FALSE;
                }
                if (use) memcpy(orig, p->Address, 6);
            }
            p = p->Next;
        } while (p);
        CHECK(adapters == 1 && memcmp(orig, mac0, 6) == 0);
    }

    // ---- UuidCreateSequential: version 1, node = the adapter's MAC ------------------------------------
    {
        UUID u1, u2;
        RPC_STATUS s1 = UuidCreateSequential(&u1);
        RPC_STATUS s2 = UuidCreateSequential(&u2);
        CHECK(s1 == RPC_S_OK || s1 == RPC_S_UUID_LOCAL_ONLY);
        CHECK(s2 == s1);
        CHECK((u1.Data3 >> 12) == 1 && (u1.Data4[0] & 0xC0) == 0x80);
        CHECK(memcmp(&u1.Data4[2], mac0, 6) == 0 && memcmp(&u2.Data4[2], mac0, 6) == 0);
        uint64_t t1 = ((uint64_t)(u1.Data3 & 0x0FFF) << 48) | ((uint64_t)u1.Data2 << 32) | u1.Data1;
        uint64_t t2 = ((uint64_t)(u2.Data3 & 0x0FFF) << 48) | ((uint64_t)u2.Data2 << 32) | u2.Data1;
        CHECK(t2 > t1);
        long long unixSec = (long long)((t1 - 0x01B21DD213814000ull) / 10000000ull);
        CHECK(llabs(unixSec - (long long)time(NULL)) < 5);
        CHECK(u1.Data4[0] == u2.Data4[0] && u1.Data4[1] == u2.Data4[1]);   // same clock sequence
        // ScreenXMLLogin.cpp GetMACaddress: bytes 2..7 of Data4
        char a1[32], a2[32];
        sprintf(a1, "%02X-%02X-%02X-%02X-%02X-%02X", u1.Data4[2], u1.Data4[3], u1.Data4[4], u1.Data4[5], u1.Data4[6], u1.Data4[7]);
        sprintf(a2, "%02X-%02X-%02X-%02X-%02X-%02X", mac0[0], mac0[1], mac0[2], mac0[3], mac0[4], mac0[5]);
        CHECK(strcmp(a1, a2) == 0);
    }

    // ---- ShellExecute (dry run: nothing is opened) -------------------------------------------------------
    {
        setenv("LTCOMPAT_SHELLEXECUTE_DRYRUN", "1", 1);
        CHECK((uintptr_t)ShellExecute(GetDesktopWindow(), "OPEN", "http://games.levelupgames.com.br/", NULL, NULL, SW_SHOWNORMAL) > 32);
        CHECK((uintptr_t)ShellExecute(NULL, NULL, "https://example.com/a?b=c", NULL, NULL, SW_SHOWNORMAL) > 32);
        CHECK((uintptr_t)ShellExecuteW(NULL, L"open", L"https://example.com/", NULL, NULL, SW_SHOWNORMAL) > 32);
        CHECK((uintptr_t)ShellExecute(NULL, "open", ".", NULL, NULL, SW_SHOW) > 32);          // a folder (Finder)
        CHECK((uintptr_t)ShellExecute(NULL, "open", "tests", NULL, ".", SW_SHOW) > 32);       // relative to lpDirectory
        CHECK((uintptr_t)ShellExecute(NULL, "open", "no\\such\\file.txt", NULL, NULL, SW_SHOW) == SE_ERR_FNF);
        CHECK((uintptr_t)ShellExecute(NULL, "print", "http://example.com/", NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
        CHECK((uintptr_t)ShellExecute(NULL, "open", "mailto:a@b.c", NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
        CHECK((uintptr_t)ShellExecute(NULL, "open", "C:\\Windows\\notepad.exe", NULL, NULL, SW_SHOW) == SE_ERR_FNF);
        char exe[] = "/tmp/ltc_shellexec_XXXXXX.exe";
        int fd = mkstemps(exe, 4);
        if (fd >= 0) close(fd);
        CHECK((uintptr_t)ShellExecute(NULL, "open", exe, NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);   // no programs
        unlink(exe);
        // file: URLs get the same checks as paths
        CHECK((uintptr_t)ShellExecute(NULL, "open", "file:///tmp", NULL, NULL, SW_SHOW) > 32);   // a folder
        CHECK((uintptr_t)ShellExecute(NULL, "open", "file://localhost/tmp/", NULL, NULL, SW_SHOW) > 32);
        CHECK((uintptr_t)ShellExecute(NULL, "open", "file:///no/such/ltc_file.txt", NULL, NULL, SW_SHOW) == SE_ERR_FNF);
        CHECK((uintptr_t)ShellExecute(NULL, "open", "file://server/share/a.txt", NULL, NULL, SW_SHOW) == SE_ERR_FNF);
        CHECK((uintptr_t)ShellExecute(NULL, "open", "file:///C:/Windows/notepad.exe", NULL, NULL, SW_SHOW) == SE_ERR_FNF);
        // macOS programs: application bundles (path or file: URL), Terminal scripts, executables
        const char *app = access("/System/Applications/Calculator.app", F_OK) == 0 ? "/System/Applications/Calculator.app"
                                                                                  : "/Applications/Safari.app";
        CHECK((uintptr_t)ShellExecute(NULL, "open", app, NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
        CHECK((uintptr_t)ShellExecute(NULL, "open", (std::string("file://") + app).c_str(), NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
        CHECK((uintptr_t)ShellExecute(NULL, "open", "file:///System/Applications/Utilities/Terminal.app/", NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
        char tdir[] = "/tmp/ltc_shellexec_XXXXXX";
        if (mkdtemp(tdir)) {
            std::string d(tdir);
            std::string bundle = d + "/Fake.app";   // by extension even without Contents/
            mkdir(bundle.c_str(), 0755);
            CHECK((uintptr_t)ShellExecute(NULL, "open", bundle.c_str(), NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
            std::string pkg = d + "/Plugin.bundle";  // not on the extension list: LaunchServices says package
            mkdir(pkg.c_str(), 0755);
            CHECK((uintptr_t)ShellExecute(NULL, "open", pkg.c_str(), NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
            rmdir(pkg.c_str());
            std::string script = d + "/run_me";      // extension-less executable: Terminal would run it
            FILE *f = fopen(script.c_str(), "w");
            if (f) { fputs("#!/bin/sh\necho hi\n", f); fclose(f); }
            chmod(script.c_str(), 0755);
            CHECK((uintptr_t)ShellExecute(NULL, "open", script.c_str(), NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
            CHECK((uintptr_t)ShellExecute(NULL, "open", ("file://" + script).c_str(), NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
            std::string sh = d + "/run me.sh";       // a +x script with an extension (and a %20 in its URL)
            rename(script.c_str(), sh.c_str());
            CHECK((uintptr_t)ShellExecute(NULL, "open", ("file://" + d + "/run%20me.sh").c_str(), NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
            std::string cmd = d + "/x.command";      // Terminal runs .command files
            f = fopen(cmd.c_str(), "w");
            if (f) { fputs("echo hi\n", f); fclose(f); }
            CHECK((uintptr_t)ShellExecute(NULL, "open", cmd.c_str(), NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
            std::string link = d + "/innocent.txt";  // a symlink is judged by its target
            symlink(bundle.c_str(), link.c_str());
            CHECK((uintptr_t)ShellExecute(NULL, "open", link.c_str(), NULL, NULL, SW_SHOW) == SE_ERR_NOASSOC);
            std::string doc = d + "/ConsoleHelp.html";   // documents still open, +x or not (FAT volumes)
            f = fopen(doc.c_str(), "w");
            if (f) { fputs("<html></html>\n", f); fclose(f); }
            CHECK((uintptr_t)ShellExecute(NULL, "open", doc.c_str(), NULL, NULL, SW_SHOW) > 32);
            chmod(doc.c_str(), 0777);
            CHECK((uintptr_t)ShellExecute(NULL, "open", doc.c_str(), NULL, NULL, SW_SHOW) > 32);
            CHECK((uintptr_t)ShellExecute(NULL, "open", ("file://" + doc).c_str(), NULL, NULL, SW_SHOW) > 32);
            unlink(doc.c_str());
            unlink(link.c_str());
            unlink(cmd.c_str());
            unlink(sh.c_str());
            rmdir(bundle.c_str());
            rmdir(tdir);
        }
        SHELLEXECUTEINFOA sei;
        memset(&sei, 0, sizeof(sei));
        sei.cbSize = sizeof(sei);
        sei.lpVerb = "open";
        sei.lpFile = "http://example.com/";
        CHECK(ShellExecuteEx(&sei) && (uintptr_t)sei.hInstApp > 32);
        unsetenv("LTCOMPAT_SHELLEXECUTE_DRYRUN");
    }

    printf("test_net: %d checks passed, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
