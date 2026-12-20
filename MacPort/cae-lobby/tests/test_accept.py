#!/usr/bin/env python3
"""
Smoke test for the macOS cae-lobby port.

Starts ./cae-lobby on spare ports, then:
  1. connects to the auth port and disconnects without sending anything (x3)
  2. sends 3 junk bytes (shorter than a message header)
  3. (unless --no-login) runs the real login flow with admin/admin:
     CA_NAUTH -> CA_CHARCREATE -> CA_SERVER_SELECT -> lobby CL_CHAR_LOGIN -> CL_CHAT
     with the BR client's structs (sizes / offsets from tests/wire_win32.json, generated from the
     game's own headers by tools/protocol-check/protocol_check.py)
After every step the server must still be alive and listening on the auth port.
"""
import argparse, datetime, os, socket, struct, sys, time

from wire import Builder, Server, connect, expect, off, pid, wait_listening, ROOT

UID = 0xCAE00001


def login_flow(auth_port, lobby_port):
    # --- auth server ---------------------------------------------------
    s = connect(auth_port)
    s.sendall(Builder('CA_NAuthEx').wstr('m_szNexonID', 'admin').wstr('m_szPassword', 'admin').bytes())
    r = expect(s, 'CAR_NAUTH', 'CAR_NAuth')            # whole struct, also for result 0
    reason = r.u32('CAR_NAuth', 'm_nReason')
    assert r.i32('CAR_NAuth', 'm_nResult') == 0 and reason == (3 << 16 | 30), hex(reason)
    assert r.u32('CAR_NAuth', 'm_dwUID') == UID and r.wstr('CAR_NAuth', 'm_szNexonID') == 'admin'
    print('  CAR_NAUTH ok (result=0, reason=3/30 "create nickname", %d bytes)' % len(r.data))

    s.sendall(Builder('CA_CharCreate').u32('m_dwFace', 1).wstr('m_szCharName', 'Tester').bytes())
    r = expect(s, 'CAR_CHARCREATE', 'CAR_CharCreate')
    assert r.u32('CAR_CharCreate', 'm_dwUID') == UID, hex(r.u32('CAR_CharCreate', 'm_dwUID'))
    print('  CAR_CHARCREATE ok (%d bytes, uid=0x%X)' % (len(r.data), UID))
    r = expect(s, 'AC_SERVER_LIST', 'AC_ServerList')
    num = r.u32('AC_ServerList', 'm_dwServerNum')
    name = r.wstr('AC_ServerList', 'm_ServerInfo[0].m_szServerName')
    ip = r.wstr('AC_ServerList', 'm_ServerInfo[0].m_szServerIP')
    port = r.u32('AC_ServerList', 'm_ServerInfo[0].m_dwServerPort')
    assert num == 1 and name == 'SERVER' and ip == '127.0.0.1' and port == lobby_port, (num, name, ip, port)
    print('  AC_SERVER_LIST ok (%d bytes, %s %s:%d)' % (len(r.data), name, ip, port))

    s.sendall(Builder('CA_ServerSelect').bytes())
    expect(s, 'CAR_SERVER_SELECT', 'CAR_ServerSelect')
    print('  CAR_SERVER_SELECT ok')
    s.close()

    # --- lobby server --------------------------------------------------
    time.sleep(0.2)
    s = connect(lobby_port)
    s.sendall(Builder('CL_CharLogin').u32('m_dwUID', UID).bytes())
    r = expect(s, 'CLR_CHAR_LOGIN', 'CLR_CharLogin')
    year = r.u16('CLR_CharLogin', 'm_stServerTime.wYear')
    month = r.u16('CLR_CharLogin', 'm_stServerTime.wMonth')
    day = r.u16('CLR_CharLogin', 'm_stServerTime.wDay')
    ft = (r.u32('CLR_CharLogin', 'm_ftCreateDate.dwHighDateTime') << 32) | r.u32('CLR_CharLogin', 'm_ftCreateDate.dwLowDateTime')
    created = datetime.datetime(1601, 1, 1, tzinfo=datetime.timezone.utc) + datetime.timedelta(microseconds=ft // 10)
    now = datetime.datetime.now(datetime.timezone.utc)
    assert (year, month, day) == (now.year, now.month, now.day) or abs(now.day - day) <= 1, (year, month, day)
    assert abs((now - created).total_seconds()) < 120, created
    print('  CLR_CHAR_LOGIN ok (%d bytes, SYSTEMTIME %04d-%02d-%02d, m_ftCreateDate %sZ)'
          % (len(r.data), year, month, day, created.strftime('%Y-%m-%d %H:%M:%S')))

    msg = 'merhaba dünya'
    s.sendall(Builder('CL_Chat').wstr('m_szMessage', msg).bytes())
    # LC_Chat::SetMessageSize: header + message incl. NUL
    r = expect(s, 'LC_CHAT', 'LC_Chat', off('LC_Chat', 'm_szMessage') + 2 * (len(msg) + 1))
    name = r.wstr('LC_Chat', 'm_szCharName')
    assert name == 'Tester' and r.u32('LC_Chat', 'm_dwCharNameLength') == 6, name
    assert r.wstr('LC_Chat', 'm_szMessage') == msg and r.u32('LC_Chat', 'm_dwMessageLength') == len(msg)
    print('  LC_CHAT ok (%d bytes, %s: %r)' % (len(r.data), name, msg))
    s.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--binary', default=os.path.join(ROOT, 'cae-lobby'))
    ap.add_argument('--auth-port', type=int, default=37015)
    ap.add_argument('--lobby-port', type=int, default=37016)
    ap.add_argument('--no-login', action='store_true', help='only run the accept/disconnect checks')
    a = ap.parse_args()

    srv = Server(a.binary, a.auth_port, a.lobby_port)
    ok = False
    try:
        print('[1] connect + immediate disconnect x3')
        for _ in range(3):
            socket.create_connection(('127.0.0.1', a.auth_port), timeout=2).close()
            time.sleep(0.3)
            wait_listening(a.auth_port, srv.proc)
        print('    server alive and listening')

        print('[2] 3 junk bytes (shorter than a header)')
        s = socket.create_connection(('127.0.0.1', a.auth_port), timeout=2)
        s.sendall(b'\x01\x02\x03')
        s.settimeout(3)
        try:
            assert s.recv(16) == b''          # server drops the client
        except ConnectionResetError:
            pass
        s.close()
        time.sleep(0.3)
        wait_listening(a.auth_port, srv.proc)
        print('    server alive and listening')

        if not a.no_login:
            print('[3] full login flow (admin/admin) with the BR wire layout')
            login_flow(a.auth_port, a.lobby_port)
            time.sleep(0.5)
            wait_listening(a.auth_port, srv.proc)
            print('    session ended, server accepting new clients again')

        assert srv.alive(), 'server died'
        ok = True
    finally:
        out = srv.stop()
        if not ok:
            print('---- server output ----'); print(out)
        print('(server log: %s)' % srv.log)
    print('PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
