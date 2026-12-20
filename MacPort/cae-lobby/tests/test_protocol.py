#!/usr/bin/env python3
import test_shop as shop_expectations
"""
Protocol test of cae-lobby against the BR client's wire structs (tests/wire_win32.json, generated
from the game's own headers by tools/protocol-check/protocol_check.py).

Runs the client's message sequence (native/PLAN_1TO1.md 2.8 / 2.14) and checks every reply's size
and the fields the client reads:
  auth   CA_CRCCHECK, CA_NAUTH (CA_NAuthEx: password read from m_szPassword), CA_CHARCREATE,
         CA_SERVER_SELECT, wrong password -> CAR_ERROR_MSG
  lobby  CL_CHAR_LOGIN (m_ftCreateDate), CL_CHANNEL_LIST (all channels, _CHANNEL_INFO 94 bytes,
         m_dwRoomUserLimit), CL_CHANNEL_ENTER, CL_CHANNEL_USER_INFO, CL_MODE
  room   CL_ROOM_CREATE (B18: whole 816-byte CLR_RoomCreate, _ROOM_VOICE_CHANNELS zero),
         CL_SINGLE_PLAY_START, CL_SINGLE_PLAY_END (B29: whole CLR_SinglePlayEnd: finished game ->
         time record (BDM: kills clamped to the goal), rewards -1; quit / too short -> abuse, zeroed
         rewards; no room / no game / second start -> SendFailResponse), CL_ROOM_LEAVE
  IDs    BR CL_WORD_FILTER (was CL_SA_MIGRATION in CAE's +2-shifted enum)
  TCP    two messages in one segment, one message split over two segments, unfinished auth
         message not carried over into the lobby connection
"""
import argparse, datetime, os, struct, sys, time

from wire import (Builder, Server, connect, expect, field, off, pid, raw_message, recv_msg, size, ROOT)

UID = 0xCAE00001
CID = 0xCAE00000
MODE_BDM, MODE_SCOP = 17, 18


def ok(msg):
    print('  ok  ' + msg)


def auth(port, password='admin', strict=False, trailing=b''):
    s = connect(port)
    s.sendall(Builder('CA_CrcCheck').bytes())
    expect(s, 'CAR_CRCCHECK', 'CAR_CrcCheck')
    ok('CA_CRCCHECK -> CAR_CRCCHECK (%d)' % size('CAR_CrcCheck'))

    if strict:
        s.sendall(Builder('CA_NAuthEx').wstr('m_szNexonID', 'admin').wstr('m_szPassword', 'wrong').bytes())
        r = expect(s, 'CAR_ERROR_MSG', 'CAR_ErrorMsg')
        assert r.wstr('CAR_ErrorMsg', 'm_wszErrorMsg') == 'Wrong password.', r.wstr('CAR_ErrorMsg', 'm_wszErrorMsg')
        ok('CA_NAUTH wrong password -> CAR_ERROR_MSG (%d, "Wrong password.")' % len(r.data))

    s.sendall(Builder('CA_NAuthEx').wstr('m_szNexonID', 'admin').wstr('m_szPassword', password)
              .wstr('m_szMacAddress', '00-11-22-33-44-55').wstr('m_szHWID', '00000000-0000').bytes())
    r = expect(s, 'CAR_NAUTH', 'CAR_NAuth')
    assert r.i32('CAR_NAuth', 'm_nResult') == 0 and r.u32('CAR_NAuth', 'm_nReason') == (3 << 16 | 30)
    assert r.u32('CAR_NAuth', 'm_dwUID') == UID and r.wstr('CAR_NAuth', 'm_szNexonID') == 'admin'
    ok('CA_NAUTH (CA_NAuthEx %d) -> CAR_NAUTH (%d, create nickname)' % (size('CA_NAuthEx'), len(r.data)))

    s.sendall(Builder('CA_CharCreate').u32('m_dwFace', 2).wstr('m_szCharName', 'Tester').bytes())
    r = expect(s, 'CAR_CHARCREATE', 'CAR_CharCreate')
    assert r.u32('CAR_CharCreate', 'm_dwUID') == UID
    r = expect(s, 'AC_SERVER_LIST', 'AC_ServerList')
    assert r.u32('AC_ServerList', 'm_dwServerNum') == 1
    ok('CA_CHARCREATE (%d) -> CAR_CHARCREATE (%d) + AC_SERVER_LIST (%d)'
       % (size('CA_CharCreate'), size('CAR_CharCreate'), size('AC_ServerList')))

    s.sendall(Builder('CA_ServerSelect').u32('m_dwServerID', 0).bytes())
    expect(s, 'CAR_SERVER_SELECT', 'CAR_ServerSelect')
    ok('CA_SERVER_SELECT -> CAR_SERVER_SELECT')
    if trailing:
        s.sendall(trailing)
    s.close()


def lobby(srv):
    time.sleep(0.2)
    s = connect(srv.lobby_port)
    s.sendall(Builder('CL_CharLogin').u32('m_dwUID', UID).bytes())
    r = expect(s, 'CLR_CHAR_LOGIN', 'CLR_CharLogin')
    ft = (r.u32('CLR_CharLogin', 'm_ftCreateDate.dwHighDateTime') << 32) | r.u32('CLR_CharLogin', 'm_ftCreateDate.dwLowDateTime')
    created = datetime.datetime(1601, 1, 1, tzinfo=datetime.timezone.utc) + datetime.timedelta(microseconds=ft // 10)
    assert abs((datetime.datetime.now(datetime.timezone.utc) - created).total_seconds()) < 120, created
    assert r.u32('CLR_CharLogin', 'm_dwCurrentShopViewNo') == shop_expectations.WANT_VERSIONS['CBT_ProductInfo_ShopView']
    assert r.raw('CLR_CharLogin', 'm_ftNationEnddate') == b'\0' * 8      # last field: nothing after it
    ok('CL_CHAR_LOGIN -> CLR_CHAR_LOGIN (%d, m_ftCreateDate %s)' % (len(r.data), created.strftime('%Y-%m-%d %H:%M:%SZ')))

    # all channels, BR _CHANNEL_INFO (94 bytes, with _CHANNEL_PROPERTY)
    s.sendall(Builder('CL_ChannelList').bytes())
    r = expect(s, 'CLR_CHANNEL_LIST', 'CLR_ChannelList')
    n = r.u32('CLR_ChannelList', 'm_dwChannelNum')
    assert n == 1, n
    assert r.wstr('CLR_ChannelList', 'm_ChannelInfo[0].m_szChannelName') == 'CHANNEL'
    assert r.u32('CLR_ChannelList', 'm_ChannelInfo[0].m_dwMaxUserNum') == 10
    assert r.u32('CLR_ChannelList', 'm_ChannelInfo[0].m_ChannelProperty.m_dwRoomUserLimit') == 16
    rest = off('CLR_ChannelList', 'm_ChannelInfo[1]')
    assert r.data[rest:] == b'\0' * (len(r.data) - rest), 'unused channel entries not zero'
    ok('CL_CHANNEL_LIST -> CLR_CHANNEL_LIST (%d, %d channel, room user limit 16)' % (len(r.data), n))

    s.sendall(Builder('CL_ChannelEnter').u32('m_UID', UID).u32('m_dwChannelID', 0).wstr('m_szChannelName', 'CHANNEL').bytes())
    r = expect(s, 'CLR_CHANNEL_ENTER', 'CLR_ChannelEnter')
    assert r.u32('CLR_ChannelEnter', 'm_dwCID') == CID
    r = expect(s, 'LC_CHANNEL_ENTER', 'LC_ChannelEnter')
    assert r.wstr('LC_ChannelEnter', 'm_ChannelUser.m_szCharName') == 'Tester'
    assert r.u32('LC_ChannelEnter', 'm_ChannelUser.m_dwCID') == CID
    ok('CL_CHANNEL_ENTER -> CLR_CHANNEL_ENTER + LC_CHANNEL_ENTER (%d)' % len(r.data))

    # SetCount(0): header incl. m_dwCount, no achievement IDs
    s.sendall(Builder('CL_ChannelUserInfo').u32('m_bOwnInfo', 1).bytes())
    r = expect(s, 'CLR_CHANNEL_USER_INFO', 'CLR_ChannelUserInfo', off('CLR_ChannelUserInfo', 'm_rdwUserAchieveID'))
    assert r.u32('CLR_ChannelUserInfo', 'm_dwCount') == 0
    assert r.wstr('CLR_ChannelUserInfo', 'm_ChannelUserInfo.m_szCharName') == 'Tester'
    ok('CL_CHANNEL_USER_INFO -> CLR_CHANNEL_USER_INFO (%d, SetCount(0))' % len(r.data))

    s.sendall(Builder('CL_Mode').bytes())
    hdr = off('CLR_Mode', 'm_rOpenMode')
    m = recv_msg(s)
    assert m.id == pid('CLR_MODE')
    count = m.u32('CLR_Mode', 'm_dwCount')
    esz = field('CLR_Mode', 'm_rOpenMode')[1]
    assert 0 < count and len(m.data) == hdr + count * esz, (count, len(m.data))
    ok('CL_MODE -> CLR_MODE (%d, SetCount(%d))' % (len(m.data), count))
    return s


def room_create(s, single_play):
    b = Builder('CL_RoomCreate').u32('m_dwMaxPlayUserNum', 4).wstr('m_szRoomName', 'room') \
        .u32('m_dwGameMode', MODE_SCOP).u32('m_dwMapID', 18).u32('m_dwGoalKillCount', 1) \
        .u32('m_dwRestrictItem', 0xFFFFFFFF).u32('m_dwRestrictNation', 0xFFFFFFFF).u8('m_bSinglePlay', 1 if single_play else 0)
    s.sendall(b.bytes())
    return expect(s, 'CLR_ROOM_CREATE', 'CLR_RoomCreate')


# SendFailResponse reason: SetErrorRecord( ERR_ACCESS, detail ) = ERR_ACCESS << 16 | detail
# (Source/src/Shared/GlobalErrorCode.h, DetailErrorEnum.h)
ERR_ACCESS = 1
ERD_SINGLE_PLAY_ALREADY_PLAY, ERD_SINGLE_PLAY_NOT_PLAY, ERD_SINGLE_PLAY_NOT_CREATE_ROOM = 252, 253, 254
ERD_ROOM_INDEX = 5


def single_play_start(s, mode, goal, max_player):
    s.sendall(Builder('CL_SinglePlayStart').u32('m_dwTicketUItemID', 0xFFFFFFFF).u32('m_dwModeID', mode)
              .u32('m_dwMapID', 18).u32('m_dwGoal', goal).u32('m_dwMaxPlayer', max_player)
              .u32('m_dwDifficulty', 1).u32('m_dwTeam', 0).bytes())
    return expect(s, 'CLR_SINGLE_PLAY_START', 'CLR_SinglePlayStart')


def single_play_end(s, end):
    b = Builder('CL_SinglePlayEnd')
    for k, v in end.items():
        b.u32(k, v)
    s.sendall(b.bytes())
    r = expect(s, 'CLR_SINGLE_PLAY_END', 'CLR_SinglePlayEnd')
    S = 'CLR_SinglePlayEnd'
    rewards = [r.i32(S, 'm_nRewardItem[%d]' % i) for i in range(5)] + [r.i32(S, 'm_nTiketRewardItem[%d]' % i) for i in range(5)]
    return r, rewards


def single_play(s, mode, goal, max_player, end):
    assert single_play_start(s, mode, goal, max_player).i32('CLR_SinglePlayStart', 'm_nResult') == 1
    return single_play_end(s, end)


def assert_fail(r, sname, detail):
    """SendFailResponse: the whole default struct, result 0, reason ERR_ACCESS << 16 | detail"""
    assert len(r.data) == size(sname), (len(r.data), size(sname))
    res, reason = r.i32(sname, 'm_nResult'), r.i32(sname, 'm_nReason')
    assert res == 0 and reason == (ERR_ACCESS << 16 | detail), (res, hex(reason))
    rest = off(sname, 'm_nReason') + 4
    assert r.data[rest:] == b'\0' * (len(r.data) - rest), r.data[rest:]


def room(s):
    S = 'CLR_SinglePlayEnd'
    # multiplayer rooms are not emulated: failure, but still the whole struct
    r = room_create(s, single_play=False)
    assert r.i32('CLR_RoomCreate', 'm_nResult') == 0
    ok('CL_ROOM_CREATE (multiplayer) -> CLR_ROOM_CREATE (%d, result 0)' % len(r.data))

    # B18
    r = room_create(s, single_play=True)
    assert r.i32('CLR_RoomCreate', 'm_nResult') == 1
    v = off('CLR_RoomCreate', 'm_RoomVoiceChannels')
    assert r.data[off('CLR_RoomCreate', 'm_dwRID'):] == b'\0' * (len(r.data) - off('CLR_RoomCreate', 'm_dwRID'))
    ok('CL_ROOM_CREATE (single play, CL_RoomCreate %d) -> CLR_ROOM_CREATE (%d, _ROOM_VOICE_CHANNELS @%d zero)'
       % (size('CL_RoomCreate'), len(r.data), v))

    # B29, finished Bot Deathmatch (minimum time ((goal - 1) / max player) * 7 = (3 / 4) * 7 = 0 s)
    r, rewards = single_play(s, MODE_BDM, 4, 4, {'m_dwEndState': 1, 'm_dwPlayTime': 4000, 'm_dwWinTeam': 0,
                                                 'm_dwKill': 4, 'm_dwDeath': 1, 'm_dwScore': 40})
    assert r.i32(S, 'm_nResult') == 1 and r.u32(S, 'm_dwAbuse') == 0
    assert r.u32(S, 'm_dwTimeRecord') == 1000, r.u32(S, 'm_dwTimeRecord')        # play time per kill
    assert r.u32(S, 'm_dwRank') == 0 and r.u32(S, 'm_dwUsedTicketUItemID') == 0
    assert rewards == [-1] * 10, rewards
    ok('CL_SINGLE_PLAY_END (BDM finished) -> CLR_SINGLE_PLAY_END (%d, time record 1000, rewards -1)' % len(r.data))

    # the server clamps the kills to the goal before the division: 4000 / min(4, 1)
    r, rewards = single_play(s, MODE_BDM, 1, 1, {'m_dwEndState': 1, 'm_dwPlayTime': 4000, 'm_dwWinTeam': 0,
                                                 'm_dwKill': 4, 'm_dwDeath': 9})
    assert r.u32(S, 'm_dwAbuse') == 0 and r.u32(S, 'm_dwTimeRecord') == 4000, r.u32(S, 'm_dwTimeRecord')
    ok('CL_SINGLE_PLAY_END (BDM, kills > goal) -> time record = play time / goal (4000)')

    # goal 0: the minimum time wraps negative (never abuse), the kills clamp to 0 -> no time record
    r, rewards = single_play(s, MODE_BDM, 0, 1, {'m_dwEndState': 1, 'm_dwPlayTime': 4000, 'm_dwKill': 4})
    assert r.u32(S, 'm_dwAbuse') == 0 and r.u32(S, 'm_dwTimeRecord') == 0 and rewards == [-1] * 10
    ok('CL_SINGLE_PLAY_END (BDM, goal 0) -> time record 0')

    # SinglePlayRoomEnd without a running game: ERD_SINGLE_PLAY_NOT_PLAY (the last game is gone)
    r, rewards = single_play_end(s, {'m_dwEndState': 1, 'm_dwPlayTime': 4000, 'm_dwWinTeam': 2})
    assert_fail(r, S, ERD_SINGLE_PLAY_NOT_PLAY)
    ok('CL_SINGLE_PLAY_END without a game -> result 0, reason ERR_ACCESS|ERD_SINGLE_PLAY_NOT_PLAY')

    # SinglePlayRoomStart while a game runs: ERD_SINGLE_PLAY_ALREADY_PLAY; the first game stays
    assert single_play_start(s, MODE_BDM, 1, 1).i32('CLR_SinglePlayStart', 'm_nResult') == 1
    assert_fail(single_play_start(s, MODE_SCOP, 1, 4), 'CLR_SinglePlayStart', ERD_SINGLE_PLAY_ALREADY_PLAY)
    r, rewards = single_play_end(s, {'m_dwEndState': 1, 'm_dwPlayTime': 3000, 'm_dwKill': 1})
    assert r.i32(S, 'm_nResult') == 1 and r.u32(S, 'm_dwTimeRecord') == 3000, r.u32(S, 'm_dwTimeRecord')
    ok('second CL_SINGLE_PLAY_START -> result 0, reason ERR_ACCESS|ERD_SINGLE_PLAY_ALREADY_PLAY; first game kept')

    # finished Fireteam (SCOP) faster than SINGLE_PLAY_ABUSE_TIME: the lobby server answers abuse 47
    r, rewards = single_play(s, MODE_SCOP, 1, 4, {'m_dwEndState': 1, 'm_dwPlayTime': 600000, 'm_dwWinTeam': 2})
    assert r.i32(S, 'm_nResult') == 1 and r.u32(S, 'm_dwAbuse') == 47, r.u32(S, 'm_dwAbuse')
    assert r.u32(S, 'm_dwTimeRecord') == 0 and rewards == [0] * 10, rewards
    ok('CL_SINGLE_PLAY_END (SCOP after <180 s) -> abuse 47, zeroed rewards')

    # quit (end state 0) with the client's own abuse code
    r, rewards = single_play(s, MODE_SCOP, 1, 4, {'m_dwEndState': 0, 'm_dwAbuse': 3, 'm_dwPlayTime': 1000})
    assert r.u32(S, 'm_dwAbuse') == 3 and r.u32(S, 'm_dwTimeRecord') == 0 and rewards == [0] * 10
    ok('CL_SINGLE_PLAY_END (quit) -> abuse echoed, zeroed rewards')

    # RoomReturn: CL_GAMEROOM_RETURN during a game ends it (ClearCurSinglePlayRoomInfo) and answers
    # the default CLR_GameroomReturn; the next CL_SINGLE_PLAY_START is accepted (the rematch after
    # an exit that sent no CL_SINGLE_PLAY_END), the end of a game that is gone is refused
    assert single_play_start(s, MODE_BDM, 1, 1).i32('CLR_SinglePlayStart', 'm_nResult') == 1
    s.sendall(Builder('CL_GameroomReturn').u32('code_', 0).bytes())
    rr = expect(s, 'CLR_GAMEROOM_RETURN', 'CLR_GameroomReturn')
    assert len(rr.data) == size('CLR_GameroomReturn') and rr.i32('CLR_GameroomReturn', 'm_nResult') == 1
    r, rewards = single_play_end(s, {'m_dwEndState': 0, 'm_dwPlayTime': 1000})
    assert_fail(r, S, ERD_SINGLE_PLAY_NOT_PLAY)
    assert single_play_start(s, MODE_BDM, 1, 1).i32('CLR_SinglePlayStart', 'm_nResult') == 1
    ok('CL_GAMEROOM_RETURN in a game -> CLR_GAMEROOM_RETURN (%d, result 1), game ended, next start accepted' % len(rr.data))
    r, rewards = single_play_end(s, {'m_dwEndState': 0, 'm_dwPlayTime': 1000})
    assert r.i32(S, 'm_nResult') == 1
    # no game: RoomReturn needs the multiplayer room's RID (ERD_ROOM_INDEX)
    s.sendall(Builder('CL_GameroomReturn').u32('code_', 0).bytes())
    assert_fail(expect(s, 'CLR_GAMEROOM_RETURN', 'CLR_GameroomReturn'), 'CLR_GameroomReturn', ERD_ROOM_INDEX)
    ok('CL_GAMEROOM_RETURN without a game -> result 0, reason ERR_ACCESS|ERD_ROOM_INDEX')

    s.sendall(Builder('CL_RoomLeave').bytes())
    expect(s, 'CLR_ROOM_LEAVE', 'CLR_RoomLeave')
    ok('CL_ROOM_LEAVE -> CLR_ROOM_LEAVE')

    # outside a single play room: ERD_SINGLE_PLAY_NOT_CREATE_ROOM for start and end
    assert_fail(single_play_start(s, MODE_SCOP, 1, 4), 'CLR_SinglePlayStart', ERD_SINGLE_PLAY_NOT_CREATE_ROOM)
    r, _ = single_play_end(s, {'m_dwEndState': 1, 'm_dwPlayTime': 4000, 'm_dwWinTeam': 2})
    assert_fail(r, S, ERD_SINGLE_PLAY_NOT_CREATE_ROOM)
    ok('CL_SINGLE_PLAY_START / END outside a room -> result 0, reason ERR_ACCESS|ERD_SINGLE_PLAY_NOT_CREATE_ROOM')


def scop_finished(srv_bin, ports):
    """Fireteam finished and won, with the minimum game time switched off (--single-play-min-time 0)"""
    srv = Server(srv_bin, *ports, extra=['--single-play-min-time', '0'])
    try:
        auth(srv.auth_port)
        s = lobby_min(srv)
        assert room_create(s, single_play=True).i32('CLR_RoomCreate', 'm_nResult') == 1
        S = 'CLR_SinglePlayEnd'
        r, rewards = single_play(s, MODE_SCOP, 1, 4, {'m_dwEndState': 1, 'm_dwPlayTime': 754321, 'm_dwWinTeam': 2,
                                                      'm_dwKill': 120, 'm_dwScore': 9000})
        assert r.i32(S, 'm_nResult') == 1 and r.u32(S, 'm_dwAbuse') == 0
        assert r.u32(S, 'm_dwTimeRecord') == 754321 and rewards == [-1] * 10, (r.u32(S, 'm_dwTimeRecord'), rewards)
        ok('CL_SINGLE_PLAY_END (SCOP won) -> CLR_SINGLE_PLAY_END (%d, time record = play time, rewards -1)' % len(r.data))
        # lost: no time record
        r, rewards = single_play(s, MODE_SCOP, 1, 4, {'m_dwEndState': 1, 'm_dwPlayTime': 1000, 'm_dwWinTeam': 3})
        assert r.u32(S, 'm_dwAbuse') == 0 and r.u32(S, 'm_dwTimeRecord') == 0 and rewards == [-1] * 10
        ok('CL_SINGLE_PLAY_END (SCOP lost) -> time record 0, rewards -1')
        s.close()
    finally:
        srv.stop()


def stale_auth_bytes(srv_bin, ports):
    """the auth connection ends with an unfinished message: those bytes must not prefix the lobby
    stream (the same c_client is accepted again on the lobby port)"""
    srv = Server(srv_bin, *ports)
    try:
        auth(srv.auth_port, trailing=Builder('CL_CharLogin').bytes()[:5])
        s = lobby_min(srv)
        ok('auth connection closed mid-message -> CL_CHAR_LOGIN still framed from offset 0')
        s.close()
    finally:
        srv.stop()


def lobby_min(srv):
    time.sleep(0.2)
    s = connect(srv.lobby_port)
    s.sendall(Builder('CL_CharLogin').u32('m_dwUID', UID).bytes())
    expect(s, 'CLR_CHAR_LOGIN', 'CLR_CharLogin')
    return s


def ids_and_framing(srv, s):
    # BR CL_WORD_FILTER = 0x3001E: CAE's enum called this CL_SA_MIGRATION (+2 shift)
    s.sendall(raw_message(pid('CL_WORD_FILTER'), b''))
    # two messages in one segment, then one message split in two segments
    s.sendall(Builder('CL_CharCash').bytes() + Builder('CL_SyncItem').bytes())
    r = expect(s, 'CLR_CHAR_CASH', 'CLR_CharCash')
    expect(s, 'CLR_SYNC_ITEM', 'CLR_SyncItem')
    msg = Builder('CL_Chat').wstr('m_szMessage', 'split').bytes()
    s.sendall(msg[:5])
    time.sleep(0.3)
    s.sendall(msg[5:])
    r = recv_msg(s)
    assert r.id == pid('LC_CHAT') and r.wstr('LC_Chat', 'm_szMessage') == 'split'
    ok('two messages in one segment and one split message handled')
    time.sleep(0.2)
    log = srv.log_text()
    assert 'Skipping protocol: CL_WORD_FILTER' in log and 'CL_SA_MIGRATION' not in log, 'CL_WORD_FILTER not recognized'
    ok('BR CL_WORD_FILTER (0x%X) logged by its BR name' % pid('CL_WORD_FILTER'))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--binary', default=os.path.join(ROOT, 'cae-lobby'))
    ap.add_argument('--auth-port', type=int, default=37115)
    ap.add_argument('--lobby-port', type=int, default=37116)
    a = ap.parse_args()
    ports = (a.auth_port, a.lobby_port)

    passed = False
    srv = Server(a.binary, *ports, extra=['--strict-password'])
    try:
        print('[1] auth (CA_NAuthEx, --strict-password)')
        auth(a.auth_port, strict=True)
        print('[2] lobby')
        s = lobby(srv)
        print('[3] single play room')
        room(s)
        print('[4] IDs and TCP framing')
        ids_and_framing(srv, s)
        s.close()
        assert srv.alive(), 'server died'
        passed = True
    finally:
        out = srv.stop()
        if not passed:
            print('---- server output ----'); print(out[-4000:])
            print('(server log: %s)' % srv.log)
    print('[5] Fireteam finished (--single-play-min-time 0)')
    scop_finished(a.binary, ports)
    print('[6] receive state reset between the auth and lobby connections')
    stale_auth_bytes(a.binary, ports)
    print('PASS')
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except AssertionError as e:
        import traceback
        traceback.print_exc()
        print('FAIL')
        sys.exit(1)
