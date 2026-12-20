#!/usr/bin/env python3
import test_shop as shop_expectations
"""
Reads the emulator's replies with the NATIVE client's own structs (native/PLAN_1TO1.md 2.14
acceptance: m_ftCreateDate right, every channel listed, _ROOM_VOICE_CHANNELS zero, rewards -1).

tests/native_decode.cpp is compiled with the compile flags and the staged, patched headers of the
native arm64 game build (native/build/src-utf8/GAME/Libs/DoobicClientInterface, flags from
`make -n` of a DoobicClientInterface object), i.e. exactly the struct definitions CShell.dylib
uses. Skipped (exit 0) when the native tree has not been built.
"""
import datetime, os, re, shlex, subprocess, sys, tempfile, time

from wire import Builder, Server, connect, expect, pid, recv_msg, ROOT

REPO = os.path.normpath(os.path.join(ROOT, '..', '..'))
NATIVE = os.path.join(REPO, 'native')
STAGED = os.path.join(NATIVE, 'build', 'src-utf8', 'GAME', 'Libs', 'DoobicClientInterface', 'Protocol_Client_Lobby.h')
UID = 0xCAE00001


def native_flags():
    r = subprocess.run(['make', '-n', '-B', 'build/obj/game/DClient/GAME/Libs/DoobicClientInterface/Msge.o'],
                       cwd=NATIVE, capture_output=True, text=True)
    for line in r.stdout.split('\n'):
        if line.lstrip().startswith('clang++') and ' -c ' in line:
            args = shlex.split(line)[1:]
            out, skip = [], False
            for a in args:
                if re.match(r'^(\d*>|\|\||&&|;|\|)', a):
                    break                   # shell redirection / error handling of the recipe
                if skip:
                    skip = False
                    continue
                if a == '-c':
                    continue
                if a in ('-o', '-MF', '-MT', '-MQ'):
                    skip = True             # option with a separate argument
                    continue
                if a.startswith('-M') or a.endswith('.cpp') or a.endswith('.o'):
                    continue
                out.append(a)
            return out
    return None


def build_decoder(tmp):
    flags = native_flags()
    if not flags:
        sys.exit('could not get the native game compile flags (make -n in native/)')
    exe = os.path.join(tmp, 'native_decode')
    r = subprocess.run(['clang++'] + flags + ['-Wno-everything', '-o', exe, os.path.join(ROOT, 'tests', 'native_decode.cpp')],
                       cwd=NATIVE, capture_output=True, text=True)
    if r.returncode:
        print(r.stdout[-3000:] + r.stderr[-5000:])
        sys.exit('native_decode build failed')
    return exe


def capture(srv, tmp):
    """run auth + lobby + single play and save the message bodies the native client would parse"""
    files = {}

    def save(name, msg):
        p = os.path.join(tmp, name + '.bin')
        open(p, 'wb').write(msg.data)
        files[name] = p

    s = connect(srv.auth_port)
    s.sendall(Builder('CA_NAuthEx').wstr('m_szNexonID', 'admin').wstr('m_szPassword', 'admin').bytes())
    expect(s, 'CAR_NAUTH', 'CAR_NAuth')
    s.sendall(Builder('CA_CharCreate').u32('m_dwFace', 1).wstr('m_szCharName', 'Native').bytes())
    expect(s, 'CAR_CHARCREATE', 'CAR_CharCreate')
    expect(s, 'AC_SERVER_LIST', 'AC_ServerList')
    s.sendall(Builder('CA_ServerSelect').bytes())
    expect(s, 'CAR_SERVER_SELECT', 'CAR_ServerSelect')
    s.close()
    time.sleep(0.2)
    s = connect(srv.lobby_port)
    s.sendall(Builder('CL_CharLogin').u32('m_dwUID', UID).bytes())
    save('CLR_CharLogin', expect(s, 'CLR_CHAR_LOGIN', 'CLR_CharLogin'))
    s.sendall(Builder('CL_ChannelList').bytes())
    save('CLR_ChannelList', expect(s, 'CLR_CHANNEL_LIST', 'CLR_ChannelList'))
    s.sendall(Builder('CL_RoomCreate').u32('m_dwMaxPlayUserNum', 4).u32('m_dwGameMode', 18).u32('m_dwMapID', 18)
              .u8('m_bSinglePlay', 1).bytes())
    save('CLR_RoomCreate', expect(s, 'CLR_ROOM_CREATE', 'CLR_RoomCreate'))
    s.sendall(Builder('CL_SinglePlayStart').u32('m_dwTicketUItemID', 0xFFFFFFFF).u32('m_dwModeID', 18)
              .u32('m_dwMapID', 18).u32('m_dwGoal', 1).u32('m_dwMaxPlayer', 4).bytes())
    expect(s, 'CLR_SINGLE_PLAY_START', 'CLR_SinglePlayStart')
    s.sendall(Builder('CL_SinglePlayEnd').u32('m_dwEndState', 1).u32('m_dwPlayTime', 321000).u32('m_dwWinTeam', 2).bytes())
    save('CLR_SinglePlayEnd', expect(s, 'CLR_SINGLE_PLAY_END', 'CLR_SinglePlayEnd'))
    s.close()
    return files


def main():
    if not os.path.exists(STAGED):
        print('SKIP: native game tree not staged (%s)' % os.path.relpath(STAGED, REPO))
        return 0
    with tempfile.TemporaryDirectory() as tmp:
        exe = build_decoder(tmp)
        srv = Server(os.path.join(ROOT, 'cae-lobby'), 37215, 37216, extra=['--single-play-min-time', '0'])
        try:
            files = capture(srv, tmp)
        finally:
            srv.stop()
        out = subprocess.run([exe] + ['%s=%s' % kv for kv in files.items()], capture_output=True, text=True).stdout
    v = dict(l.split('=', 1) for l in out.split('\n') if '=' in l)
    print(out.rstrip())
    assert v['sizeof.WCHAR'] == '2' and v['sizeof.DWORD'] == '4'
    for n in files:
        assert v[n + '.sizeof'] == v[n + '.bytes'], (n, v[n + '.sizeof'], v[n + '.bytes'])
    ft = int(v['CLR_CharLogin.m_ftCreateDate'])
    created = datetime.datetime(1601, 1, 1, tzinfo=datetime.timezone.utc) + datetime.timedelta(microseconds=ft // 10)
    assert abs((datetime.datetime.now(datetime.timezone.utc) - created).total_seconds()) < 120, created
    assert v['CLR_CharLogin.m_dwCurrentShopViewNo'] == str(shop_expectations.WANT_VERSIONS['CBT_ProductInfo_ShopView'])
    assert v['CLR_ChannelList.m_dwChannelNum'] == '1' and v['CLR_ChannelList.channel0'] == '0,CHANNEL,1,0/10,16', v
    assert v['CLR_RoomCreate.m_nResult'] == '1' and v['CLR_RoomCreate.voice_nonzero'] == '0'
    assert v['CLR_SinglePlayEnd.m_nResult'] == '1' and v['CLR_SinglePlayEnd.m_dwAbuse'] == '0'
    assert v['CLR_SinglePlayEnd.m_dwTimeRecord'] == '321000'
    assert v['CLR_SinglePlayEnd.rewards'] == '-1,' * 10, v['CLR_SinglePlayEnd.rewards']
    print('native client view: m_ftCreateDate %s, all channels listed, _ROOM_VOICE_CHANNELS zero, rewards -1'
          % created.strftime('%Y-%m-%d %H:%M:%SZ'))
    print('PASS')
    return 0


if __name__ == '__main__':
    sys.exit(main())
