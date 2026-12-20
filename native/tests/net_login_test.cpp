// net_login_test - WP-NET integration test (make net-test): the game's own network library,
// GAME/Libs/DoobicClientInterface (CAuthServer / CLobbyServer on CAsyncConnection, as compiled into
// CShell.dylib: build/lib/game/libgame_DClient.a) on the compat Winsock layer, against cae-lobby.
//
// It replays what the client does from the CRC check to the lobby channel (the steps of
// CCBAGameClientShell::HandleStartUpFromLauncher / AuthCRCAck / LogInAuthSvr, CXMLScreenLogin,
// CXMLScreenCharacterCreate and CXMLScreenServerSelect, with the same request functions):
//   CA_CRCCHECK -> CAR_CRCCHECK, CA_NAUTH (admin/admin, MID from GetAdaptersInfo like
//   GetLocalMacAddress2) -> CAR_NAUTH [-> CA_CHARCREATE -> CAR_CHARCREATE] -> AC_SERVER_LIST,
//   CA_SERVER_SELECT -> CAR_SERVER_SELECT, auth Stop() (B30: waits until the AsyncProc thread has finished),
//   lobby connect, CL_CHAR_LOGIN -> CLR_CHAR_LOGIN, CL_CHANNEL_LIST -> CLR_CHANNEL_LIST,
//   CL_CHANNEL_ENTER -> CLR_CHANNEL_ENTER (before all this, NMWrapper::Init must succeed offline:
//   B7, K2 - in the client it runs between CAR_CRCCHECK and the login screen);
// then: 3 s idle in the lobby (AsyncProc CPU < 1%), cae-lobby killed (WM_DISCON_MESSAGE, sends
// afterwards fail without SIGPIPE: SIGPIPE keeps its default action here), lobby Stop() waits for its thread.
// Finally the server log must show the protocols in this order.
//
//   net_login_test --lobby PATH/cae-lobby --data DIR [--auth-port N] [--lobby-port N] [--log FILE]
#include "StdAfx.h"
#include <iclientshell.h>   // (LobbyServer.cpp includes it first too)
#include "AuthServer.h"
#include "LobbyServer.h"
#include "Msge.h"
#include "ClientIface.h"
#include "win32_backend.h"
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <string>
#include <vector>

extern char **environ;

// CShell provides this (CBAGameClientShell.cpp, empty); AsyncProc calls it first thing.
void DClientInterface_OnThreadStart() {}

// B7: NMWrapper::Init (tests/net_nmwrapper_check.cpp, built with the NMWrapper flags). The messages
// it sends to the callback window are recorded through a user32 backend that only implements
// SendMessage (everything else keeps the compat fallbacks: PostMessage/PeekMessage queue).
extern "C" int net_nmwrapper_init(void *hwnd, unsigned *wmMessenger, unsigned *nmLog, unsigned *nmInitFailed,
                                  unsigned *idsInitOk);
struct SentMsg { UINT msg; WPARAM w; LPARAM l; };
static std::vector<SentMsg> g_sent;
static LRESULT RecordSendMessage(HWND, UINT msg, WPARAM w, LPARAM l)
{
    g_sent.push_back(SentMsg{ msg, w, l });
    return 0;
}
extern "C" __attribute__((used, visibility("default"))) const LTCompatUser32Backend ltcompat_user32_backend = [] {
    LTCompatUser32Backend b;
    memset(&b, 0, sizeof(b));
    b.version = LTCOMPAT_USER32_BACKEND_VERSION;
    b.size = sizeof(b);
    b.SendMessageA = RecordSendMessage;
    return b;
}();

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { printf("  ok   " __VA_ARGS__); printf("\n"); } \
                           else { ++g_fail; printf("  FAIL %s:%d: %s -- ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); printf("\n"); } } while (0)

static long NowMs()
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}

static std::string Narrow(const wchar_t *w)
{
    std::string s;
    for (; w && *w; ++w) s += (*w < 0x80) ? (char)*w : '?';
    return s;
}

// One received protocol (WM_RECV_MESSAGE carries a new[]'d copy of the packet; CShell parses it
// with CMsge::SetMsgBody exactly like this).
struct Packet { DWORD id; size_t size; std::vector<char> body; };

// Pumps the (process-wide) compat message queue until a packet with `want` arrives (or any packet
// if want == 0), WM_DISCON_MESSAGE counts are kept; returns false on timeout.
static int g_discon = 0;
static std::vector<DWORD> g_seen;
static bool WaitPacket(DWORD want, Packet *out, long timeoutMs)
{
    long end = NowMs() + timeoutMs;
    while (NowMs() < end) {
        MSG m;
        if (!PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { usleep(2000); continue; }
        if (m.message == WM_DISCON_MESSAGE) { ++g_discon; continue; }
        if (m.message != WM_RECV_MESSAGE || !m.lParam) continue;
        CMsge in;
        int remain = 0;
        in.SetMsgBody((void *)m.lParam, &remain);
        Packet p;
        p.id = (DWORD)in.GetMsgID();
        // like CShell, read the protocol structs from CMsge's MAX_MSG_LENGTH buffer (a short body
        // from the server leaves the rest zero here)
        const char *data = (const char *)in.GetData();
        size_t size = in.pMsgHead.m_nSize > 0 && in.pMsgHead.m_nSize <= MAX_MSG_LENGTH ? (size_t)in.pMsgHead.m_nSize : 0;
        p.body.assign(MAX_MSG_LENGTH, 0);
        memcpy(p.body.data(), data, size);
        p.size = size;
        delete[] (char *)m.lParam;
        g_seen.push_back(p.id);
        if (!want || p.id == want) { if (out) *out = p; return true; }
    }
    return false;
}

static bool WaitDiscon(long timeoutMs)
{
    long end = NowMs() + timeoutMs;
    while (NowMs() < end && !g_discon) WaitPacket(0xFFFFFFFF, NULL, 20);
    return g_discon > 0;
}

static std::string ReadFile(const std::string &path)
{
    std::string s;
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return s;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

static long CpuUs()
{
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1000000L + r.ru_utime.tv_usec + r.ru_stime.tv_usec;
}

// the "MID" CXMLScreenLogin::GetLocalMacAddress2 sends: highest Ethernet MAC + volume serial
static std::wstring LocalMid()
{
    IP_ADAPTER_INFO info[16];
    DWORD len = sizeof(info);
    BYTE orig[16] = { 0 };
    if (GetAdaptersInfo(info, &len) == ERROR_SUCCESS)
        for (PIP_ADAPTER_INFO p = info; p; p = p->Next)
            if (p->Type == MIB_IF_TYPE_ETHERNET) memcpy(orig, p->Address, 6);
    DWORD serial = 0, maxComp, flags;
    char vol[64], fs[64];
    if (GetVolumeInformation("C:\\", vol, sizeof(vol), &serial, &maxComp, &flags, fs, sizeof(fs)))
        memcpy(&orig[6], &serial, 4);
    wchar_t mid[64];
    _snwprintf(mid, 64, L"%02X%02X%02X%02X%02X%02X_%02X%02X%02X%02X", orig[0], orig[1], orig[2], orig[3], orig[4], orig[5],
             orig[6], orig[7], orig[8], orig[9]);
    return mid;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_DFL);   // B12 must hold without the host's SIG_IGN
    std::string lobbyBin, dataDir, logPath = "net_login_test-cae-lobby.log";
    int authPort = 21002, lobbyPort = 28016;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string k = argv[i], v = argv[i + 1];
        if (k == "--lobby") lobbyBin = v;
        else if (k == "--data") dataDir = v;
        else if (k == "--auth-port") authPort = atoi(v.c_str());
        else if (k == "--lobby-port") lobbyPort = atoi(v.c_str());
        else if (k == "--log") logPath = v;
    }
    if (lobbyBin.empty()) { fprintf(stderr, "usage: %s --lobby PATH [--data DIR] [--auth-port N] [--lobby-port N] [--log FILE]\n", argv[0]); return 2; }

    // ---- cae-lobby on private ports ----------------------------------------------------------------
    unlink(logPath.c_str());
    std::string ap = std::to_string(authPort), lp = std::to_string(lobbyPort);
    std::vector<const char *> args = { lobbyBin.c_str(), "--auth-port", ap.c_str(), "--lobby-port", lp.c_str(), "--log", logPath.c_str() };
    if (!dataDir.empty()) { args.push_back("--data"); args.push_back(dataDir.c_str()); }
    args.push_back(NULL);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    pid_t server = 0;
    if (posix_spawn(&server, lobbyBin.c_str(), &fa, NULL, (char *const *)args.data(), environ) != 0) {
        perror("posix_spawn cae-lobby");
        return 2;
    }
    std::string waitLine = "Waiting for connection (127.0.0.1:" + ap + ")";
    for (int i = 0; i < 200 && ReadFile(logPath).find(waitLine) == std::string::npos; ++i) usleep(50000);
    printf("cae-lobby pid %d, auth %d, lobby %d, log %s\n", (int)server, authPort, lobbyPort, logPath.c_str());

    // ---- B7: the messenger initialises offline (K2) -------------------------------------------------
    unsigned wmMessenger = 0, nmLog = 0, nmInitFailed = 0, idsInitOk = 0;
    int nmOk = net_nmwrapper_init((void *)0x1234, &wmMessenger, &nmLog, &nmInitFailed, &idsInitOk);
    bool initFailedSent = false, initOkLogged = false;
    for (const SentMsg &m : g_sent) {
        if (m.msg != wmMessenger) continue;
        if (m.w == nmInitFailed) initFailedSent = true;
        if (m.w == nmLog && (unsigned)m.l == idsInitOk) initOkLogged = true;
    }
    CHECK(nmOk && initOkLogged && !initFailedSent,
          "NMWrapper::Init -> %s, NM_LOG(IDS_NMLOG_INIT_OK) %s, NM_INIT_FAILED %s (%u messenger messages)",
          nmOk ? "TRUE" : "FALSE", initOkLogged ? "sent" : "missing", initFailedSent ? "SENT" : "not sent", (unsigned)g_sent.size());

    // ---- auth server ---------------------------------------------------------------------------------
    CAuthServer auth;
    CLobbyServer lobby;
    Packet p;
    auth.Init(NULL);
    auth.SetPeer("127.0.0.1", authPort);
    CHECK(auth.Connect() >= 0, "auth Connect 127.0.0.1:%d", authPort);
    CHECK(auth.Start() == 1, "auth Start (AsyncProc thread)");
    DWORD crc[eHashFile_Max] = { 0 };   // GenerateHash: hashes are 0 on this platform (no file mapping)
    CHECK(auth.AuthCRCReq(crc) > 0, "CA_CRCCHECK sent");
    bool got = WaitPacket(CAR_CRCCHECK, &p, 5000);
    CHECK(got && ((CAR_CrcCheck *)p.body.data())->m_nResult != 0, "CAR_CRCCHECK result %d", got ? ((CAR_CrcCheck *)p.body.data())->m_nResult : -1);

    std::wstring mid = LocalMid();
    CA_NAuthEx nauth;
    memset(&nauth, 0, sizeof(nauth));
    nauth.Init();
    wcscpy(nauth.m_szNexonID, L"admin");
    wcscpy(nauth.m_szMacAddress, mid.c_str());
    wcscpy(nauth.m_szPassword, L"admin");
    wcscpy(nauth.m_szHWID, L"0000-0000-0000-0000-0000-0000-0000-0000");   // K3: Release_BR HWID after the watermark
    nauth.m_dwPartnerCode = 0;
    CHECK(auth.LogInAuthSvr(&nauth) > 0, "CA_NAUTH sent (%u bytes, MID %s)", (unsigned)sizeof(nauth), Narrow(mid.c_str()).c_str());
    got = WaitPacket(CAR_NAUTH, &p, 5000);
    CAR_NAuth *na = got ? (CAR_NAuth *)p.body.data() : NULL;
    CHECK(got, "CAR_NAUTH result %d reason %d/%d", na ? na->m_nResult : -1, na ? HIWORD(na->m_nReason) : -1, na ? LOWORD(na->m_nReason) : -1);
    DWORD uid = na ? na->m_dwUID : 0;
    if (na && na->m_nResult == 0 && HIWORD(na->m_nReason) == 3 && LOWORD(na->m_nReason) == 30) {
        // ERR "create nickname": CXMLScreenCharacterCreate -> AuthCharNewReq
        CHECK(auth.AuthCharNewReq(L"Tester", 1, L"BR") > 0, "CA_CHARCREATE sent");
        got = WaitPacket(CAR_CHARCREATE, &p, 5000);
        CAR_CharCreate *cc = got ? (CAR_CharCreate *)p.body.data() : NULL;
        CHECK(cc && cc->m_nResult, "CAR_CHARCREATE result %d uid 0x%X", cc ? cc->m_nResult : -1, cc ? (unsigned)cc->m_dwUID : 0u);
        if (cc) uid = cc->m_dwUID;
    }
    got = WaitPacket(AC_SERVER_LIST, &p, 5000);
    AC_ServerList *sl = got ? (AC_ServerList *)p.body.data() : NULL;
    CHECK(sl && sl->m_dwServerNum >= 1, "AC_SERVER_LIST %u server(s)", sl ? (unsigned)sl->m_dwServerNum : 0u);
    _SERVER_INFO srv;
    memset(&srv, 0, sizeof(srv));
    if (sl && sl->m_dwServerNum >= 1) srv = sl->m_ServerInfo[0];
    printf("       server %u \"%s\" %s:%u\n", (unsigned)srv.m_dwServerID, Narrow(srv.m_szServerName).c_str(),
           Narrow(srv.m_szServerIP).c_str(), (unsigned)srv.m_dwServerPort);
    CHECK(auth.AuthLobbySelect(srv.m_dwServerID) > 0, "CA_SERVER_SELECT sent");
    got = WaitPacket(CAR_SERVER_SELECT, &p, 5000);
    CAR_ServerSelect *ss = got ? (CAR_ServerSelect *)p.body.data() : NULL;
    CHECK(ss && ss->m_nResult, "CAR_SERVER_SELECT result %d", ss ? ss->m_nResult : -1);
    SESSION session;
    session.Initialize();
    if (ss) session = ss->m_MoveSession;

    // CXMLScreenServerSelect::AuthServerSelectAck: GetAuthServer().Stop() (B30), then the lobby
    long t0 = NowMs();
    auth.Stop();
    long stopMs = NowMs() - t0;
    CHECK(auth.m_hThread != INVALID_HANDLE_VALUE && WaitForSingleObject(auth.m_hThread, 0) == WAIT_OBJECT_0,
          "auth Stop(): AsyncProc thread finished in %ld ms", stopMs);

    std::string ip = Narrow(srv.m_szServerIP);
    lobby.Init(NULL);
    lobby.SetPeer(ip.c_str(), srv.m_dwServerPort);
    CHECK(lobby.Connect() >= 0, "lobby Connect %s:%u", ip.c_str(), (unsigned)srv.m_dwServerPort);
    CHECK(lobby.Start() == 1, "lobby Start (AsyncProc thread)");
    CHECK(lobby.CLLoginLobbyReq((int)uid, session) > 0, "CL_CHAR_LOGIN sent (uid 0x%X)", (unsigned)uid);
    got = WaitPacket(CLR_CHAR_LOGIN, &p, 5000);
    CLR_CharLogin *cl = got ? (CLR_CharLogin *)p.body.data() : NULL;
    CHECK(cl && cl->m_nResult, "CLR_CHAR_LOGIN result %d, server time %04u-%02u-%02u %02u:%02u", cl ? cl->m_nResult : -1,
          cl ? cl->m_stServerTime.wYear : 0, cl ? cl->m_stServerTime.wMonth : 0, cl ? cl->m_stServerTime.wDay : 0,
          cl ? cl->m_stServerTime.wHour : 0, cl ? cl->m_stServerTime.wMinute : 0);
    CHECK(lobby.CLChannelListReq() > 0, "CL_CHANNEL_LIST sent");
    got = WaitPacket(CLR_CHANNEL_LIST, &p, 5000);
    CLR_ChannelList *chl = got ? (CLR_ChannelList *)p.body.data() : NULL;
    CHECK(chl && chl->m_dwChannelNum >= 1, "CLR_CHANNEL_LIST %u channel(s), body %u bytes (struct %u)",
          chl ? (unsigned)chl->m_dwChannelNum : 0u, (unsigned)p.size, (unsigned)sizeof(CLR_ChannelList));
    _CHANNEL_INFO ch;
    memset(&ch, 0, sizeof(ch));
    if (chl && chl->m_dwChannelNum >= 1) ch = chl->m_ChannelInfo[0];
    printf("       channel %u \"%s\" users %u/%u\n", (unsigned)ch.m_dwChannelID, Narrow(ch.m_szChannelName).c_str(),
           (unsigned)ch.m_dwUserNum, (unsigned)ch.m_dwMaxUserNum);
    CHECK(lobby.EnterChannelReq(ch.m_szChannelName, ch.m_dwChannelID, uid) > 0, "CL_CHANNEL_ENTER sent");
    got = WaitPacket(CLR_CHANNEL_ENTER, &p, 5000);
    CLR_ChannelEnter *ce = got ? (CLR_ChannelEnter *)p.body.data() : NULL;
    CHECK(ce && ce->m_nResult, "CLR_CHANNEL_ENTER result %d cid %u", ce ? ce->m_nResult : -1, ce ? (unsigned)ce->m_dwCID : 0u);

    // ---- idle in the lobby: the AsyncProc thread blocks (100 ms WSAWaitForMultipleEvents) -------------
    long cpu0 = CpuUs(), w0 = NowMs();
    sleep(3);   // the main thread does nothing: the process CPU is the network threads'
    long cpu = CpuUs() - cpu0, wall = NowMs() - w0;
    CHECK(cpu * 100 < wall * 1000, "idle in the lobby: %ld us CPU in %ld ms (%.2f%%)", cpu, wall, cpu / (wall * 10.0));
    WaitPacket(0xFFFFFFFF, NULL, 100);   // drain what arrived meanwhile
    // the auth Stop() (shutdown(SD_BOTH) + closesocket under its waiting thread) is no disconnect:
    // a WM_DISCON_MESSAGE here would make the client ShutDownWithMessage(IDS_DISCON_CONNECTTERM)
    CHECK(g_discon == 0, "no WM_DISCON_MESSAGE from the auth Stop() or in the lobby (%d)", g_discon);

    // ---- the lobby dies --------------------------------------------------------------------------------
    kill(server, SIGKILL);
    int st = 0;
    waitpid(server, &st, 0);
    for (int i = 0; i < 20; ++i) lobby.CLChannelListReq();   // writes to the dead connection: errors, no SIGPIPE
    CHECK(WaitDiscon(3000), "cae-lobby killed: WM_DISCON_MESSAGE posted (connection lost)");
    WaitPacket(0xFFFFFFFF, NULL, 300);
    printf("       WM_DISCON_MESSAGE count %d\n", g_discon);
    int r = lobby.CLChannelListReq();
    CHECK(r <= 0, "send after the disconnect fails (%d, GetLastError %u), process alive", r, (unsigned)GetLastError());
    t0 = NowMs();
    lobby.Stop();
    stopMs = NowMs() - t0;
    CHECK(WaitForSingleObject(lobby.m_hThread, 0) == WAIT_OBJECT_0 && stopMs < 500, "lobby Stop(): AsyncProc thread finished in %ld ms", stopMs);

    // ---- what the server saw ---------------------------------------------------------------------------
    std::string log = ReadFile(logPath);
    static const char *const kOrder[] = { "Processing: CA_CRCCHECK", "CA_NAUTH account='admin'", "Processing: CA_SERVER_SELECT",
                                          ": CL_CHAR_LOGIN", ": CL_CHANNEL_LIST", ": CL_CHANNEL_ENTER" };
    size_t pos = 0;
    std::string seq;
    bool inOrder = true;
    for (const char *k : kOrder) {
        size_t f = log.find(k, pos);
        if (f == std::string::npos) { inOrder = false; seq += std::string(" [missing ") + k + "]"; continue; }
        pos = f;
        seq += std::string(" -> ") + k;
    }
    CHECK(inOrder, "cae-lobby log:%s", seq.c_str());
    printf("%s (%d failure%s)\n", g_fail ? "NET LOGIN TEST FAILED" : "NET LOGIN TEST PASSED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
