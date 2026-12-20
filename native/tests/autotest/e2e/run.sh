#!/bin/sh
# tests/autotest/e2e/run.sh - end-to-end milestones of the native client (PLAN_1TO1.md 2.16) against
# a private cae-lobby.
#
#   sh tests/autotest/e2e/run.sh [m1] [m2] [m3] [m4] [m5] [m6] [drop] [mouse] [display]   (from native/;
#                                                           default: all; 1..6 = m1..m6; an unknown name: exit 2)
#   make e2e [M="2 3"]                                      (the same through make; M=drop, M=m2)
#
# For each case: a fresh APFS clone of the game install (mk/test_data.sh; CA_GAME_ROOT, default
# ../MacPort/Client, is never written to), a cae-lobby of its own on two free local ports (so runs
# of several agents / a running Wine session do not clash), CombatArms.cfg [Connection] of the clone
# pointing at it (the cfg wins over -authip/-authport, PLAN_1TO1.md K4), then
#   build/bin/CombatArms -rez Engine.REZ -rez Game -offscreen -autotest tests/autotest/e2e/<case>.txt
# The case passes when the script reaches its end ("autotest: PASS"), the client exits with 0 after
# the script's quit, and the lobby / client logs show the milestone's sequence:
#   m1: the login screen (SCREEN_ID_LOGIN) with the real CShell, no shutdown message, CA_CRCCHECK;
#       the screenshot is within a threshold of the reference (docs/screens/m1_login_native.png
#       until WP-REF's tests/reference exists: expect-diff) and shows the logo and the login panel
#       (expect-color)
#   m2: the typed character name is drawn in its field (expect-diff), then
#       CA_CRCCHECK -> CA_NAUTH (admin) -> CA_CHARCREATE -> CA_SERVER_SELECT -> CL_CHAR_LOGIN ->
#       CL_CHAR_CASH -> CL_CHANNEL_ENTER -> CL_ROOM_LIST (the Game Lobby)
#   m3: m2 + CL_ROOM_CREATE (single play, mode 18, map 18) -> CL_SINGLE_PLAY_START (mode 18, map 18);
#       client: SERVERSHELL_SINGLEPLAY_SETWORLD handled (ServerAppMessageFn nCurMap 18 nMode 18),
#       WORLDS\CabinFever.dat loaded by the server, COOP GAMESTART, the player respawned; the
#       script ends with Cmd+Q in the game (exit code 0)
#   m4: m3's path, then walk / fire / turn and the first AI wave; the script checks each step on
#       its screenshots (expect-diff / expect-color: nothing changes without input, the world moves
#       while W is held and stays moved after it, the ammo counter drops after firing, the view and
#       the minimap heading turn after 'look', the wave counter goes to 1/15, AI markers on the
#       minimap, HP lost to the AI)
#   m5: m3's path, then Esc -> Return To Lobby -> CL_SINGLE_PLAY_END -> waiting room -> a second
#       CL_SINGLE_PLAY_START, world load and respawn -> Cmd+Q in the second match (exit code 0)
#   m6: the game's Bink movies from the .bik files (native decoder, bink_shim/bink_decoder.cpp): the
#       intro logos nelogo/calogo (screenshots during RenderMovie, opened and played to their last
#       frame, calogo with its sound), then m3's path and Cabin Fever's ending cinematic
#       (CabinFever_Ending01..03, sent by the in-process server as the end trigger would:
#       server-cinema), each picture checked on its screenshot, the last one held (PAUSEATLASTFRAME)
#   mouse: m3's path, then Engine2.exe's mouse input: raw high-rate turning with MouseSmoothingEnable 0
#       (the default) is linear (rawlook's per-frame offset / counts within 0.5%) and turns the view;
#       MouseSmoothingEnable 1 (Engine.exe) is measured as the control
#   display: m2's path, then menu -> Option -> Graphic: the resolution list (every mode of the Mac's
#       display), 1728x1080 + Full Screen applied with OK (expect-mode), then a second start of the
#       client on the same data (display2_restart.txt) comes up in that mode (the profile was saved)
#   drop: m2's path, then the runner kills cae-lobby (the script logs "e2e-kill-lobby"): the client
#       logs "Disconnected from server", draws its Error dialog "The connection to the server has
#       ended." (expect-diff / expect-color on the screenshot) and closes after OK with exit code 0
#       (no SIGPIPE exit 141)
#   perf: (development; only when named) m3's path, then frame times while firing and while every AI
#       of a wave dies (frameprof windows fire1 fire2 kill1 kill2: median / p99 / max, the main
#       thread's CPU time per frame, its stacks of each frame >= 8 ms and the window's profile;
#       CSV and folded stacks next to client.log). perfhd: the same at 1728x1117 full screen.
#   perfoma / perfhdoma: (development) One Man Army 1 vs 8 on Two Towers (the bots' own A*),
#       windows omaidle omafight, at 1280x800 / 1728x1117 full screen
#   script: (development) CA_E2E_SCRIPT=<file> [CA_E2E_NAME=<name>], any script
#   perfwave: (development) m3's path, then the server side of a Cabin Fever round without shooting:
#       frameprof windows wave1 (the first wave comes in), allkill1 (all of it dies at once: the first
#       zombie explosions), wave2 (the 30 s after), allkill2
#   postfx: (development) m3's path, then the fullscreen effects (bloom, zoom blur, black and white)
#       turned on in the match: none builds a pipeline (the world load drew them once)
#   tagknife: (only when named) a TAG fight: every bot knife attack is the right-click stab with its
#       damage from the weapon data (see case_tagknife)
#   nadetoggle: (only when named) the grenade throw animation toggle (key X): throws with it off, on
#       and off again in a TAG match (screenshots at the same moments, the view model's visibility per
#       animation, the flying grenade drawn), then a second start that keeps the state (case_nadetoggle)
#   rematch: (only when named) rematchtag rematchoma rematchbdm rematchft: three matches in one
#       single play room (Esc exit, normal end, start), the lobby accepts every start; rematchcrash:
#       Cmd+Q and SIGKILL in a TAG match, the next client start on the same lobby; rematchidle: the idle
#       kick in Fireteam, then the next start (case_rematch)
#   nadebind: (only when named) the toggle as a control of Options > Controls: its row at 1280x800 and
#       1728x1117, rebound to K (K toggles in a TAG match, X does not), K kept by a second start, X
#       taken from it by another command, the default X (case_nadebind)
#   crate: (only when named) six supply cases bought in the shop and opened from My Character >
#       Inbox, their reward screens and prizes, the inventory afterwards (crate_1.txt)
#   crate67: (only when named) error 67 as the user met it, on a copy of a lobby state file
#       (CA_E2E_STATE; crate67_1.txt)
#   items: (only when named) the shop search results of the items the user named, Name Background
#       Change and Player Name Color Change bought, activated and used (items_1.txt)
#   fonts / fontshd: (development) the screens with UI text at 1280x800 windowed / 1728x1117 full
#       screen (login, lobby, shop, room, HUD, scoreboard, chat) with every created font logged
#       (gdi_fonts.txt); the FONTS package's before / after crops come from them
# Output (screenshots, client.log, lobby.log) in $CA_E2E_OUT/<case> (default build/e2e/<case>).
# Environment: CA_GAME_ROOT, CA_E2E_DATA (the clone, default build/test-data/e2e), CA_E2E_OUT,
# CA_CLIENT_BIN, CA_MODULE_DIR (CShell.dylib etc.; passed on to the client), CA_LOBBY_BIN (default
# ../MacPort/cae-lobby/cae-lobby, built when missing),
# CA_E2E_DEBUG=1 (run the client under lldb: a crash prints its backtrace into client.log),
# CA_E2E_LIMIT (seconds a case may run before it is killed, default 600). The runs are muted
# (CA_MUTE=1: the sound mixer runs, the output is silence).
# CA_E2E_SHADER_KEYS (d3d9metal's shader / pipeline key file of the run, default $OUT/d3d9m_keys.bin:
# every run starts from the package seed only, never from what other worktrees' runs saved in the
# user's ~/Library/Caches/CombatArms/d3d9m_keys.bin), CA_E2E_SHADER_SEED (the seed, default
# package/d3d9m_keys.bin; empty: none).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
NATIVE=$(cd "$HERE/../../.." && pwd)
BIN=${CA_CLIENT_BIN:-$NATIVE/build/bin/CombatArms}
GAME_ROOT=${CA_GAME_ROOT:-$NATIVE/../MacPort/Client}
DATA=${CA_E2E_DATA:-$NATIVE/build/test-data/e2e}
OUTROOT=${CA_E2E_OUT:-$NATIVE/build/e2e}
LOBBY_DIR=$NATIVE/../MacPort/cae-lobby
LOBBY=${CA_LOBBY_BIN:-$LOBBY_DIR/cae-lobby}
LIMIT=${CA_E2E_LIMIT:-600}
export CA_MUTE=${CA_MUTE:-1}

[ -x "$BIN" ] || { echo "e2e: $BIN not built (make ENGINE_RENDERER=d3d client game)"; exit 2; }
# the game modules: $CA_MODULE_DIR when set (passed on to the client), else what the client finds
# next to its binary (bin/CShell.dylib or ../game/CShell.dylib, client_app.cpp SetupModuleDirectory)
if [ -n "${CA_MODULE_DIR:-}" ]; then
    [ -f "$CA_MODULE_DIR/CShell.dylib" ] || { echo "e2e: no CShell.dylib in CA_MODULE_DIR=$CA_MODULE_DIR"; exit 2; }
    export CA_MODULE_DIR
else
    BINDIR=$(dirname "$BIN")
    [ -f "$BINDIR/CShell.dylib" ] || [ -f "$BINDIR/../game/CShell.dylib" ] ||
        { echo "e2e: no CShell.dylib next to $BIN or in its ../game (make ENGINE_RENDERER=d3d game, or set CA_MODULE_DIR)"; exit 2; }
fi
if [ ! -x "$LOBBY" ]; then
    [ -z "${CA_LOBBY_BIN:-}" ] && make -C "$LOBBY_DIR" >/dev/null 2>&1
    [ -x "$LOBBY" ] || { echo "e2e: cae-lobby not found ($LOBBY)"; exit 2; }
fi
unset CA_LOG_FILE CA_GAME_ROOT 2>/dev/null || true
FAILS=0

# a free local TCP port (the kernel picks it; another one each call)
freeport() {
    python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])' 2>/dev/null ||
        awk -v s="$$" 'BEGIN { srand(); print 20000 + (int(rand() * 20000) + s) % 20000 }'
}

pass() { echo "PASS $1"; }
fail() { echo "FAIL $1: $2"; FAILS=$((FAILS + 1)); }

# inorder FILE PATTERN... : the extended regexes match lines of FILE in this order
inorder() {
    f=$1; shift
    awk -v n=$# 'BEGIN { for (i = 1; i < ARGC; i++) pat[i] = ARGV[i]; ARGC = 1; k = 1 }
        k <= n && $0 ~ pat[k] { k++ }
        END { if (k <= n) { print "missing (in order): " pat[k]; exit 1 } }' "$@" < "$f"
}

# runcase NAME [SCRIPT] : runs tests/autotest/e2e/NAME*.txt (or SCRIPT); sets OUT, LOG, LLOG, ST
runcase() {
    script=${2:-$(ls "$HERE/$1"_*.txt 2>/dev/null | head -1)}
    [ -n "$script" ] || { echo "e2e: no script $HERE/$1_*.txt"; exit 2; }
    OUT=$OUTROOT/$1; LOG=$OUT/client.log; LLOG=$OUT/lobby.log
    rm -rf "$OUT"; mkdir -p "$OUT"
    if [ -n "${2:-}" ]; then cp "$script" "$OUT/"; script=$OUT/$(basename "$script"); fi
    [ "${KEEP_DATA:-0}" = 1 ] || sh "$NATIVE/mk/test_data.sh" "$GAME_ROOT" "$DATA" > /dev/null || exit 2
    ap=$(freeport); lp=$(freeport)
    while [ "$lp" = "$ap" ]; do lp=$(freeport); done
    printf '[Connection]\r\nAuthIP=127.0.0.1\r\nAuthPort=%s\r\n' "$ap" > "$DATA/CombatArms.cfg"
    # (in a subshell that waits for it: a lobby killed on purpose is not reported as a terminated job)
    rm -f "$OUT/lobby.pid"
    ( "$LOBBY" --auth-port "$ap" --lobby-port "$lp" --log "$LLOG" > "$OUT/lobby.out" 2>&1 &
      echo $! > "$OUT/lobby.pid"; wait ) 2>/dev/null &
    lsub=$!
    n=0; while [ $n -lt 50 ] && [ ! -s "$OUT/lobby.pid" ]; do sleep 0.1; n=$((n + 1)); done
    lpid=$(cat "$OUT/lobby.pid" 2>/dev/null)
    n=0; while [ $n -lt 100 ] && ! grep -q "Waiting for connection (127.0.0.1:$ap)" "$LLOG" 2>/dev/null; do sleep 0.1; n=$((n + 1)); done
    echo "  $1: cae-lobby auth $ap lobby $lp, data $DATA, output $OUT"
    # d3d9metal's shader / pipeline key file (common_init.cpp, R15) is the run's own: the user's
    # default ~/Library/Caches/CombatArms/d3d9m_keys.bin is rewritten at exit by every client of every
    # worktree and build, so what one run found prewarmed (and what it compiled inside its frames)
    # depended on the run that exited last. CA_E2E_SHADER_KEYS=<file>: that file instead (kept between
    # runs: a returning player's set); the seed is the package's (package/d3d9m_keys.bin, what a new
    # install has in its data root), CA_E2E_SHADER_SEED=<file> another one, CA_E2E_SHADER_SEED= none.
    CA_SHADER_KEYS=${CA_E2E_SHADER_KEYS:-$OUT/d3d9m_keys.bin}
    CA_SHADER_KEYS_SEED=${CA_E2E_SHADER_SEED-$NATIVE/package/d3d9m_keys.bin}
    export CA_SHADER_KEYS CA_SHADER_KEYS_SEED
    if [ "${CA_E2E_DEBUG:-0}" = 1 ]; then
        ( cd "$NATIVE" && CA_GAME_DIR="$DATA" CA_AUTOTEST_OUT="$OUT" CA_NO_ALERTS=1 exec lldb --batch \
            -o "process handle SIGPIPE -n true -p true -s false" -o run -k "bt 40" -k quit -- \
            "$BIN" -rez Engine.REZ -rez Game -offscreen -autotest "$script" > "$LOG" 2>&1 ) &
    else
        # CA_E2E_ONSCREEN=1 (development): a real window on the screen instead of -offscreen (the
        # presentation through a CAMetalLayer: D3D9M_PRESENT_TRACE timings, the low-latency pacing)
        offscreen=-offscreen; [ "${CA_E2E_ONSCREEN:-0}" = 1 ] && offscreen=
        ( cd "$NATIVE" && CA_GAME_DIR="$DATA" CA_AUTOTEST_OUT="$OUT" CA_NO_ALERTS=1 \
            exec "$BIN" -rez Engine.REZ -rez Game $offscreen -autotest "$script" > "$LOG" 2>&1 ) &
    fi
    cpid=$!
    # watchdog: a client that hangs (or ignores Cmd+Q) is killed after $LIMIT seconds
    ( n=0; while [ $n -lt "$LIMIT" ]; do sleep 1; kill -0 $cpid 2>/dev/null || exit 0; n=$((n + 1)); done
      echo "e2e: watchdog: killing the client after $LIMIT s" >> "$LOG"; kill -KILL $cpid 2>/dev/null ) &
    wpid=$!
    # a script that logs "e2e-kill-lobby" gets its cae-lobby killed at that point
    kpid=
    if grep -q '^log e2e-kill-lobby' "$script"; then
        ( while kill -0 $cpid 2>/dev/null; do
              grep -q '^autotest: e2e-kill-lobby' "$LOG" 2>/dev/null && { kill $lpid; exit 0; }
              sleep 0.2
          done ) &
        kpid=$!
    fi
    wait $cpid; ST=$?
    [ -n "$kpid" ] && wait $kpid 2>/dev/null
    wait $wpid 2>/dev/null
    if [ "${CA_E2E_DEBUG:-0}" = 1 ]; then
        ST=$(sed -n 's/^Process [0-9]* exited with status = \([0-9]*\).*/\1/p' "$LOG" | tail -1)
        [ -n "$ST" ] || ST=crash
    fi
    grep -q '^e2e: watchdog' "$LOG" && ST=watchdog
    kill $lpid 2>/dev/null; wait $lsub 2>/dev/null
    grep -E '^autotest: (screen |FAIL|PASS)' "$LOG" | sed 's/^/    /'
}

# client checks common to every case: the script ran to its end and quit exits with 0
clientok() {
    if ! grep -q '^autotest: PASS' "$LOG"; then fail "$1" "$(grep -m1 '^autotest: FAIL' "$LOG" || echo "no PASS line, exit $ST") ($LOG)"; return 1; fi
    [ "$ST" = 0 ] || { fail "$1" "client exit $ST after quit ($LOG)"; return 1; }
    return 0
}

# Loading animation and keyboard input remain live during CShell resource initialization.
case_loading() {
    CA_AUTOTEST_INIT_DELAY_MS=3000; export CA_AUTOTEST_INIT_DELAY_MS
    runcase loading
    unset CA_AUTOTEST_INIT_DELAY_MS
    clientok loading || return
    python3 -I - "$LOG" <<'PY_LOADING'
import re, sys
log = open(sys.argv[1], errors='replace').read()
frames = [(int(t), int(sprite), float(y), int(done)) for t, sprite, y, done in
          re.findall(r'loading frame \d+ t=(\d+) sprite=(\d+) y=([\d.]+) init=(\d+)', log)]
busy = [f for f in frames if not f[3]]
assert len(busy) >= 30, 'loading stopped drawing while the worker was busy'
assert len({f[1] for f in busy}) >= 10, 'the running sprite stayed frozen'
assert log.count('CombatArms: loading jump started') >= 2, 'Space did not trigger both jumps'
assert min(f[2] for f in busy) < 625, 'the loading character did not leave the ground'
assert max(b[0] - a[0] for a, b in zip(frames, frames[1:])) < 500, 'loading animation stalled for half a second'
print('    loading: %d busy frames, %d running sprites, Space jumps verified' % (len(busy), len({f[1] for f in busy})))
PY_LOADING
    [ $? = 0 ] || { fail loading 'loading animation or Space jump checks failed'; return; }
    pass loading
}

case_m1() {
    runcase m1
    clientok m1 || return
    grep -q 'closing\.\.\.\]' "$LOG" && { fail m1 "shutdown message: $(grep -m1 'closing\.\.\.\]' "$LOG")"; return; }
    m=$(inorder "$LLOG" 'CA_CRCCHECK') || { fail m1 "lobby log: $m"; return; }
    [ -s "$OUT/m1_login.png" ] || { fail m1 "no screenshot m1_login.png"; return; }
    imagechecks m1 'm1_login_ref\.png / m1_login\.png at 0 0 ' 'm1_login_ref\.png / m1_login\.png at 350 ' \
        'm1_login\.png at 430 ' 'm1_login\.png at 350 ' || return
    pass m1
}

M2_SEQ='CA_CRCCHECK
CA_NAUTH account=.admin.
Client account authenticated
CA_CHARCREATE
CA_SERVER_SELECT
: CL_CHAR_LOGIN
: CL_CHAR_CASH
: CL_CHANNEL_ENTER
: CL_ROOM_LIST'

case_m2() {
    runcase m2
    clientok m2 || return
    m=$(IFS='
'; inorder "$LLOG" $M2_SEQ) || { fail m2 "lobby log: $m"; return; }
    for p in m1_login m2_nickname m2_server_list m2_lobby; do
        [ -s "$OUT/$p.png" ] || { fail m2 "no screenshot $p.png"; return; }
    done
    imagechecks m2 'm2_name_empty\.png / m2_name_typed\.png at 912 ' || return
    pass m2
}

# imagechecks CASE REGEX... : an expect-diff / expect-color line of the client log matches each regex
# (screenshots and rectangle), i.e. that check ran; a failing one already failed the script, this
# catches checks dropped from the script
imagechecks() {
    c=$1; shift
    for r in "$@"; do
        grep -Eq "^autotest: expect-(diff|color) line [0-9]+: $r" "$LOG" || { fail "$c" "no image check on $r ran ($LOG)"; return 1; }
    done
    return 0
}

# m3checks CASE : the M3 sequence in the lobby and client logs of the last run
m3checks() {
    m=$(IFS='
'; inorder "$LLOG" $M2_SEQ ': CL_ROOM_CREATE' 'CL_ROOM_CREATE body=[0-9]+ single_play=true mode=18 map=18' \
        ': CL_SINGLE_PLAY_START' 'CL_SINGLE_PLAY_START mode=18 map=18') || { fail "$1" "lobby log: $m"; return 1; }
    m=$(inorder "$LOG" 'ServerAppMessageFn nCurMap : 18, nMode : 18' 'InitGameType +MissionMode: COOP +GameType: 5' \
        'Loaded world: WORLDS.CabinFever\.dat' 'COOP STATE : GAMESTART' 'CBAPlayerObj::Respawn : MacSoldier') ||
        { fail "$1" "client log: $m"; return 1; }
    return 0
}

case_m3() {
    runcase m3
    clientok m3 || return
    m3checks m3 || return
    for p in m3_waiting_room m3_cabinfever; do
        [ -s "$OUT/$p.png" ] || { fail m3 "no screenshot $p.png"; return; }
    done
    pass m3
}

case_m4() {
    runcase m4
    clientok m4 || return
    m3checks m4 || return
    for p in m4_spawn m4_still m4_walk_mid m4_walk m4_fire m4_turn m4_ai; do
        [ -s "$OUT/$p.png" ] || { fail m4 "no screenshot $p.png"; return; }
    done
    imagechecks m4 'm4_spawn\.png / m4_still\.png at 0 100 ' 'm4_still\.png / m4_walk_mid\.png at 0 100 ' \
        'm4_still\.png / m4_walk\.png at 0 100 ' 'm4_walk\.png / m4_fire\.png at 1135 ' \
        'm4_fire\.png / m4_turn\.png at 0 100 ' 'm4_fire\.png / m4_turn\.png at 1022 ' \
        'm4_spawn\.png / m4_ai\.png at 762 ' 'm4_ai\.png at 1022 ' 'm4_spawn\.png / m4_ai\.png at 120 ' || return
    pass m4
}

case_m5() {
    runcase m5
    clientok m5 || return
    m3checks m5 || return
    m=$(inorder "$LLOG" 'CL_SINGLE_PLAY_START mode=18 map=18' ': CL_SINGLE_PLAY_END' 'CL_SINGLE_PLAY_END end_state=' \
        ': CL_SINGLE_PLAY_START' 'CL_SINGLE_PLAY_START mode=18 map=18') || { fail m5 "lobby log: $m"; return; }
    m=$(inorder "$LOG" 'Loaded world: WORLDS.CabinFever\.dat' 'COOP STATE : GAMESTART' 'screen ScreenWaitingRoom' \
        'Loaded world: WORLDS.CabinFever\.dat' 'COOP STATE : GAMESTART' 'CBAPlayerObj::Respawn : MacSoldier') ||
        { fail m5 "client log (second match): $m"; return; }
    for p in m5_back_in_room m5_second_match; do
        [ -s "$OUT/$p.png" ] || { fail m5 "no screenshot $p.png"; return; }
    done
    pass m5
}

case_m6() {
    runcase m6
    clientok m6 || return
    m=$(inorder "$LOG" 'binkw32: Game.MOVIES.LOGO\.bik: not found' \
        'binkw32: Game.MOVIES.nelogo\.bik -> .*nelogo\.bik: .*BIKi' 'binkw32: close .*nelogo\.bik: frame 29/30 reached' \
        'binkw32: Game.MOVIES.calogo\.bik -> .*calogo\.bik: .*BIKi, sound 44100 Hz 2 ch' 'binkw32: close .*calogo\.bik: frame 94/95 reached' \
        'Loaded world: WORLDS.CabinFever\.dat' 'COOP STATE : GAMESTART' \
        'binkw32: .*CabinFever_Ending01\.bik: 1280x720, 97 frames .*BIKi' \
        'binkw32: .*CabinFever_Ending02\.bik: 1280x720, 132 frames .*BIKi' \
        'binkw32: .*CabinFever_Ending03\.bik: 1280x720, 168 frames .*BIKi') || { fail m6 "client log: $m"; return; }
    for p in m6_nelogo m6_calogo m6_login m6_ingame m6_ending01 m6_ending02 m6_ending03 m6_ending03_last m6_ending03_held; do
        [ -s "$OUT/$p.png" ] || { fail m6 "no screenshot $p.png"; return; }
    done
    imagechecks m6 'm6_nelogo\.png at 440 300 ' 'm6_calogo\.png at 400 ' 'm6_ending01\.png at 0 760 ' 'm6_nelogo\.png / m6_calogo\.png at 400 ' \
        'm6_ingame\.png / m6_ending01\.png at 0 100 ' 'm6_ending01\.png / m6_ending02\.png at 0 100 ' \
        'm6_ending02\.png / m6_ending03\.png at 0 100 ' 'm6_ending03_last\.png / m6_ending03_held\.png at 0 0 ' || return
    pass m6
}

case_mouse() {
    runcase mouse
    clientok mouse || return
    m3checks mouse || return
    for p in mouse_spawn mouse_turned mouse_back; do
        [ -s "$OUT/$p.png" ] || { fail mouse "no screenshot $p.png"; return; }
    done
    imagechecks mouse 'mouse_spawn\.png / mouse_turned\.png at 0 100 ' || return
    m=$(inorder "$LOG" 'rawlook line [0-9]+: MouseSmoothingEnable 0, ' 'rawlook line [0-9]+: MouseSmoothingEnable 1, ' \
        'rawlook line [0-9]+: MouseSmoothingEnable 0, ') || { fail mouse "client log: $m"; return; }
    pass mouse
}

case_display() {
    runcase display
    clientok display || return
    for p in display_option display_list display_chosen display_applied; do
        [ -s "$OUT/$p.png" ] || { fail display "no screenshot $p.png"; return; }
    done
    imagechecks display 'display_option\.png / display_list\.png at 582 ' || return
    m=$(inorder "$LOG" 'expect-mode line [0-9]+: render mode 1280x800, windowed 1' \
        'expect-mode line [0-9]+: render mode 1728x1080, windowed 0') || { fail display "client log: $m"; return; }
    # the second start on the same data (the saved profile)
    KEEP_DATA=1 runcase display2
    clientok display2 || return
    m=$(inorder "$LOG" 'expect-mode line [0-9]+: render mode 1728x1080, windowed 0') ||
        { fail display "second start: $m"; return; }
    pass display
}

# perf (development, not in the default list): frame times while firing and while the AI dies
# (perf_fire.txt); prints the frameprof summaries. With PERF_MAX_P99=<ms> / PERF_MAX_SPIKES=<n>
# the warm windows (fire2, kill2) and all windows must stay below them.
# perfhd: the same at 1728x1117 full screen, the user's setting (perfhd_fire.txt: perf_fire.txt with
# the mode switched in the Game Lobby's Option -> Graphic and the later clicks scaled to it).
perfcase() {
    runcase "$1"
    grep -E '^frameprof: [a-z0-9]+( cpu)?: ' "$LOG" | sed 's/^/    /'
    clientok "$1" || return
    m3checks "$1" || return
    for w in fire1 fire2 kill1 kill2; do
        grep -Eq "^frameprof: $w: [0-9]+ frames" "$LOG" || { fail "$1" "no frameprof summary for $w ($LOG)"; return; }
    done
    if [ -n "${PERF_MAX_P99:-}" ]; then
        for w in fire2 kill2; do
            p=$(sed -n "s/^frameprof: $w: .* p99 \([0-9.]*\),.*/\1/p" "$LOG")
            awk -v p="$p" -v m="$PERF_MAX_P99" 'BEGIN { exit !(p <= m) }' ||
                { fail "$1" "$w: p99 $p ms > $PERF_MAX_P99 ms"; return; }
        done
    fi
    if [ -n "${PERF_MAX_SPIKES:-}" ]; then
        n=$(grep -c '^frameprof: spike' "$LOG")
        [ "$n" -le "$PERF_MAX_SPIKES" ] || { fail "$1" "$n spike frames > $PERF_MAX_SPIKES"; return; }
    fi
    pass "$1"
}
case_perf() { perfcase perf; }
case_perfhd() { perfcase perfhd; }
# perfoma / perfhdoma (development): One Man Army with 8 bots on Two Towers (no AI volumes: the A*
# of native_bot_navigation.h), frameprof windows omaidle omafight (perfoma_twotowers.txt; perfhdoma
# at 1728x1117 full screen)
omacase() {
    runcase "$1"
    grep -E '^frameprof: [a-z0-9]+( cpu)?: |^autotest: log-objects line [0-9]+: [0-9]+ CAIObject' "$LOG" | sed 's/^/    /'
    clientok "$1" || return
    for w in omaidle omafight; do
        grep -Eq "^frameprof: $w: [0-9]+ frames" "$LOG" || { fail "$1" "no frameprof summary for $w ($LOG)"; return; }
    done
    grep -Eq '^autotest: log-objects line [0-9]+: 8 CAIObject' "$LOG" || { fail "$1" "not 8 bots ($LOG)"; return; }
    pass "$1"
}
case_perfoma() { omacase perfoma; }
case_perfhdoma() { omacase perfhdoma; }
# perfwave (development): the server side of a Cabin Fever round without shooting: the first wave
# coming in, every AI of it dying at once (AIALLKILL), the 30 s after, all of them dying again
# (perfwave_cabinfever.txt: frameprof windows wave1 allkill1 wave2 allkill2, with the files each
# frame loaded: "frameprof: <window> loads: ...")
# postfx (development): the fullscreen effects turned on in a Cabin Fever match (postfx_cabinfever.txt:
# PostFXForce bloom / zoom blur / black and white, frameprof window postfx): the world load drew each
# once (the log line), so the window builds no pipeline (with CA_NO_POSTFX_WARM=1 the count is only
# printed: what the warm-up saves)
case_postfx() {
    runcase postfx
    grep -E '^frameprof: postfx( cpu)?: |^native port: fullscreen effects|pipeline built in a draw' "$LOG" | sed 's/^/    /'
    clientok postfx || return
    m3checks postfx || return
    s=$(grep -E '^frameprof: postfx: [0-9]+ frames' "$LOG") || { fail postfx "no frameprof summary ($LOG)"; return; }
    if [ -z "${CA_NO_POSTFX_WARM:-}" ]; then
        grep -q '^native port: fullscreen effects .* drawn once at the world load' "$LOG" || { fail postfx "no warm-up line ($LOG)"; return; }
        echo "$s" | grep -q 'pipelines built 0,' || { fail postfx "pipelines built in the window: $s"; return; }
    fi
    pass postfx
}
case_perfwave() {
    runcase perfwave
    grep -E '^frameprof: [a-z0-9]+( cpu| loads)?: ' "$LOG" | sed 's/^/    /'
    clientok perfwave || return
    m3checks perfwave || return
    for w in wave1 allkill1 wave2 allkill2; do
        grep -Eq "^frameprof: $w: [0-9]+ frames" "$LOG" || { fail perfwave "no frameprof summary for $w ($LOG)"; return; }
    done
    pass perfwave
}
# fireteam: every Fireteam map of the BR client, played alone (single play, mode 18 SCOP). The BR
# server opened Fireteam (COOP, mode 2; CBT_MapOpen) on nine maps, single play Fireteam on six
# (GAMEROOM.TXT GMS_SCOP on maps 13, 18, 25, 34, 48, 53); the client gives Desert Fox (27), NEMEXIS
# Labs (37) and Dead Vacation (64) a GMS_SCOP too (patches/GAME/Shared/GameRoomButeMgr.cpp.patch)
# and cae-lobby's CLR_Mode opens mode 18 on them, so the popup lists all nine (sorted by name). Per
# map (fireteam_map.tmpl + fireteam_<map>.start if there is one + fireteam_drop_<kind>.tmpl, or the
# map's own fireteam_<map>.drop + fireteam_<map>.end -> $OUTROOT/fireteam-scripts/fireteam_<map>.txt):
#   listed  the map list shows all nine maps (log-ui-text), the map's row is clicked by its text
#   loads   room -> start -> the world -> respawn -> GS_PLAYING
#   waves   "wave" maps: AI spawned after the start that comes up to the player (expect-near) and
#           hits him (expect-hurt); "world" maps (objective maps without an AISpawnTable): sector 1's
#           AI, spawned by the touch triggers on the way there (their .start sends them; at the
#           start these worlds hold no AI or only placeholder AI parked out of the way)
#   drops   a kill drops an ammo box / medikit (RechagableItem with an NPC_DROP_ITEM model; live
#           bombs, CGrenade, are reported as well), with aim-ai; on "world" maps the player is put
#           next to the spawned AI first (goto-ai), which hits him (expect-hurt); on Dead Vacation,
#           whose zombies only die to the world's anti-infected guns, he first takes an M590 from the
#           table by the spawn (goto-object, the activate key)
#   ending  the map's end: Cabin Fever and Dead Vacation play their waves to the end (kill-waves:
#           AIALLKILL whenever AI lives; the KillCount events and end triggers are the world's); the
#           others, whose rounds include objectives (Black Lung's generator, Outpost 31's elevator,
#           Infected Ship's decks) or that are objective maps, get the world's own cinematic / end
#           trigger objects (server-trigger; Black Lung and Outpost 31 run their waves for 100 s
#           first; fireteam_<map>.end says which and why); each Bink movie of the end
#           (the field "movies", in order; "-": an in-engine camera ending) opens, then the mission
#           ends (OBJECTPLAY -> OBJECTPREEND), the result screen, CL_SINGLE_PLAY_END; the result is not
#           marked as abuse (no "Abuse Flag [true]": a won single play shorter than 180 s is one)
# Fields: key, the list's text ("_" for blanks), map id, world, kind, difficulty, movies.
# CA_FT_MAPS="cabinfever blacklung" runs a subset. A map takes 4-15 minutes (more on a loaded machine).
FT_MAPS='blacklung Black_Lung 25 WORLDS.BlackLung\.dat wave EXTREME 1_1move,1_2Move,2_move,3_move
cabinfever Cabin_Fever 18 WORLDS.CabinFever\.dat wave EXTREME CabinFever_Ending01,CabinFever_Ending02,CabinFever_Ending03
deadvacation Dead_Vacation 64 WORLDS3.Costarecon_CP\.dat wave NORMAL -
desertthunder Desert_Thunder 13 WORLDS.Sandhog_CP1\.dat world HARD -
desertfox DesertFox 27 WORLDS.DesertFox_CP\.dat world HARD DesertFox_Sector1,DesertFox_Sector4,DesertFox_Ending
infectedship Infected_Ship 48 WORLDS2.InfectedShip_CP\.dat wave HARD Infected_Ship_good
nemexishq NEMEXIS_HQ 34 WORLDS.NemexisHQ\.dat world HARD NemexisHQ01,NemexisHQ02,NemexisHQ03,NemexisHQ04
nemexislabs NEMEXIS_Labs 37 WORLDS.NemexisLab_CP\.dat world NORMAL NemexisLAB_PlayerWin
outpost31 Outpost_31 53 WORLDS3.SnowStorm\.dat wave HARD -'
FT_NAMES='Black Lung|Cabin Fever|Dead Vacation|Desert Thunder|DesertFox|Infected Ship|NEMEXIS HQ|NEMEXIS Labs|Outpost 31'

case_fireteam() {
    gen=$OUTROOT/fireteam-scripts
    mkdir -p "$gen"
    lim=$LIMIT
    [ -n "${CA_E2E_LIMIT:-}" ] || LIMIT=3000
    oldifs=$IFS
    IFS='
'
    for line in $FT_MAPS; do
        IFS=$oldifs
        set -- $line
        key=$1 name=$(echo "$2" | tr _ ' ') id=$3 world=$4 kind=$5 diff=$6 movies=$7
        case " ${CA_FT_MAPS:-$key} " in *" $key "*) ;; *) continue ;; esac
        # (every kind: AI spawned after the start - a world can park placeholder AI out of the way)
        new=new
        drop=$HERE/fireteam_drop_$kind.tmpl; [ -f "$HERE/fireteam_$key.drop" ] && drop=$HERE/fireteam_$key.drop
        { cat "$HERE/fireteam_map.tmpl"; [ -f "$HERE/fireteam_$key.start" ] && cat "$HERE/fireteam_$key.start"
          cat "$drop" "$HERE/fireteam_$key.end"; } |
            sed -e "s/@MAP@/ft_$key/g" -e "s/@MAPNAME@/$name/g" -e "s/@DIFF@/$diff/g" -e "s/@WAVE@/$new/g" > "$gen/fireteam_$key.txt"
        runcase "fireteam_$key" "$gen/fireteam_$key.txt"
        c=fireteam_$key
        grep -E '^autotest: (click-text|kill-waves|expect-near|expect-hurt|server-trigger|show-ai) line|^autotest: aim-ai line [0-9]+: (new |[0-9]+ kill)|^binkw32: .*\.bik: [0-9]+x' "$LOG" |
            grep -v -E 'kill-waves line [0-9]+: [0-9]+ living AI' | sed 's/^/    /'
        echo "    $c: drops: $(grep -c -E '^autotest: aim-ai line [0-9]+: new RechagableItem' "$LOG") RechagableItem," \
            "$(grep -c -E '^autotest: aim-ai line [0-9]+: new CGrenade' "$LOG") CGrenade reported by aim-ai"
        # (the weapon a map hands out - Dead Vacation's anti-infected guns - and the AI's hit points)
        grep -E '^autotest: (goto-object|expect-objects) line [0-9]+: .*WeaponItem|^autotest: log-ai-health line [0-9]+: ' "$LOG" | sed 's/^/    /'
        clientok "$c" || continue
        m=$(IFS='
'; inorder "$LLOG" $M2_SEQ "CL_ROOM_CREATE body=[0-9]+ single_play=true mode=18 map=$id\$" \
            "CL_SINGLE_PLAY_START mode=18 map=$id " ': CL_SINGLE_PLAY_END') || { fail "$c" "lobby log: $m"; continue; }
        # listed: every Fireteam map is a row of the open map list, this one clicked by its text
        n=$(grep -E '^autotest: log-ui-text line [0-9]+: "('"$FT_NAMES"')" .*\(drop list\)' "$LOG" | sed 's/.*: "\([^"]*\)".*/\1/' | sort -u | wc -l)
        [ "$n" -eq 9 ] || { fail "$c" "the map list shows $n of the 9 Fireteam maps ($LOG)"; continue; }
        m=$(inorder "$LOG" '^autotest: click-text line [0-9]+: "Fireteam" .*drop list row' \
            '^autotest: click-text line [0-9]+: "'"$name"'" .*drop list row' '^autotest: click-text line [0-9]+: "'"$diff"'" .*drop list row' \
            "ServerAppMessageFn nCurMap : $id, nMode : 18" "Loaded world: $world" 'COOP STATE : GAMESTART' \
            'CBAPlayerObj::Respawn : MacSoldier' '^autotest: state GS_PLAYING' \
            '^autotest: expect-objects line [0-9]+: [0-9]+ '"${new:+new }"'living CAIObject') || { fail "$c" "client log: $m"; continue; }
        if [ "$kind" = wave ]; then
            m=$(inorder "$LOG" '^autotest: expect-near line [0-9]+: CAIObject at' '^autotest: expect-hurt line [0-9]+: health' \
                '^autotest: aim-ai line [0-9]+: new RechagableItem at .*, [1-9][0-9]* kill\(s\), model .*NPC_DROP_ITEM') ||
                { fail "$c" "waves / drops: $m"; continue; }
        else
            m=$(inorder "$LOG" '^autotest: goto-ai line [0-9]+: player' '^autotest: expect-hurt line [0-9]+: health' \
                '^autotest: aim-ai line [0-9]+: new RechagableItem at .*, [1-9][0-9]* kill\(s\), model .*NPC_DROP_ITEM') ||
                { fail "$c" "waves / drops: $m"; continue; }
        fi
        set --
        if [ "$movies" != - ]; then
            IFS=,; for mv in $movies; do set -- "$@" "binkw32: .*$mv\\.bik: [0-9]+x[0-9]+, [0-9]+ frames .*BIKi"; done; IFS=$oldifs
        fi
        m=$(inorder "$LOG" "$@" 'COOP STAT : OBJECTPLAY -> OBJECTPREEND' '^autotest: wait-screen line [0-9]+: ') ||
            { fail "$c" "ending: $m"; continue; }
        # the result is not marked as abuse (the server's Abuse Flag; the lobby answers a single play
        # won in less than 180 s with E_GR_TIME_LOBBYSERVER_ERROR: the result screen's Invalidation box)
        if grep -q 'Abuse Flag \[true\]' "$LOG"; then
            fail "$c" "the result is marked as abuse: $(grep 'Abuse Flag \[true\]' "$LOG" | head -1) ($LOG)"; continue
        fi
        for p in maplist room_popup waiting_room spawn wave drop result; do
            [ -s "$OUT/ft_${key}_$p.png" ] || { fail "$c" "no screenshot ft_${key}_$p.png"; continue 2; }
        done
        pass "$c"
    done
    IFS=$oldifs
    LIMIT=$lim
}

# ftfail: (only when named) NEMEXIS Labs lost: fireteam_map.tmpl + fireteam_nemexislabs.start +
# fireteam_nemexislabs.fail (the world's FailTrigger, sent directly): NemexisLAB_Fail.bik opens,
# the mission ends, the result screen, CL_SINGLE_PLAY_END. The one ending movie of the nine
# Fireteam maps that the fireteam case does not reach (a second ending of NEMEXIS Labs).
case_ftfail() {
    gen=$OUTROOT/fireteam-scripts
    mkdir -p "$gen"
    { cat "$HERE/fireteam_map.tmpl" "$HERE/fireteam_nemexislabs.start" "$HERE/fireteam_nemexislabs.fail"; } |
        sed -e "s/@MAP@/ft_nemexislabs/g" -e "s/@MAPNAME@/NEMEXIS Labs/g" -e "s/@DIFF@/NORMAL/g" -e "s/@WAVE@/new/g" > "$gen/ftfail_nemexislabs.txt"
    lim=$LIMIT
    [ -n "${CA_E2E_LIMIT:-}" ] || LIMIT=1800
    runcase ftfail "$gen/ftfail_nemexislabs.txt"
    LIMIT=$lim
    clientok ftfail || return
    m=$(IFS='
'; inorder "$LLOG" $M2_SEQ 'CL_SINGLE_PLAY_START mode=18 map=37 ' ': CL_SINGLE_PLAY_END') || { fail ftfail "lobby log: $m"; return; }
    m=$(inorder "$LOG" '^autotest: click-text line [0-9]+: "NEMEXIS Labs" .*drop list row' 'Loaded world: WORLDS.NemexisLab_CP\.dat' \
        '^autotest: state GS_PLAYING' '^autotest: server-trigger FailTrigger \(trigger\)' \
        'binkw32: .*NemexisLAB_Fail\.bik: [0-9]+x[0-9]+, [0-9]+ frames .*BIKi' 'COOP STAT : OBJECTPLAY -> OBJECTPREEND' \
        '^autotest: wait-screen line [0-9]+: ') || { fail ftfail "client log: $m"; return; }
    grep -E '^binkw32: .*NemexisLAB_Fail|CL_SINGLE_PLAY_END end_state' "$LOG" "$LLOG" | sed 's/^/    /'
    for p in cinema1 result; do
        [ -s "$OUT/ft_nemexislabs_$p.png" ] || { fail ftfail "no screenshot ft_nemexislabs_$p.png"; return; }
    done
    pass ftfail
}

case_itemdrop() {
    runcase itemdrop
    clientok itemdrop || return
    m3checks itemdrop || return
    m=$(inorder "$LOG" '^autotest: state GS_PLAYING' '^autotest: steer: ' \
        '^autotest: aim-ai line [0-9]+: new RechagableItem at .*model PROPS.NPC_DROP_ITEM.' \
        '^autotest: aim-ai line [0-9]+: [1-9][0-9]* kill.*, a RechagableItem@NPC_DROP_ITEM' \
        '^autotest: goto-object line [0-9]+: reached the RechagableItem@NPC_DROP_ITEM' \
        '^autotest: goto-object line [0-9]+: the RechagableItem@NPC_DROP_ITEM is gone') || { fail itemdrop "client log: $m"; return; }
    for p in itemdrop_spawn itemdrop_kill itemdrop_item itemdrop_pickedup; do
        [ -s "$OUT/$p.png" ] || { fail itemdrop "no screenshot $p.png"; return; }
    done
    imagechecks itemdrop 'itemdrop_item\.png / itemdrop_pickedup\.png at 5 ' || return
    pass itemdrop
}

# the long cases: their own watchdog limit unless CA_E2E_LIMIT is set
longcase() {
    lim=$LIMIT
    [ -n "${CA_E2E_LIMIT:-}" ] || LIMIT=$2
    runcase "$1"
    LIMIT=$lim
}

case_ftendn() {
    longcase ftendn 1800
    clientok ftendn || return
    m=$(inorder "$LLOG" 'CL_SINGLE_PLAY_START mode=18 map=18 ' ': CL_SINGLE_PLAY_END' 'CL_SINGLE_PLAY_END end_state=') ||
        { fail ftendn "lobby log: $m"; return; }
    m=$(inorder "$LOG" 'Loaded world: WORLDS.CabinFever\.dat' 'COOP STATE : GAMESTART' '^autotest: state GS_PLAYING' \
        'COOP STAT : OBJECTPLAY -> OBJECTPREEND' '^autotest: aim-ai line [0-9]+: until-log matched: .*OBJECTPREEND' \
        '^autotest: wait-screen line [0-9]+: ') || { fail ftendn "client log: $m"; return; }
    [ -s "$OUT/ftendn_result.png" ] || { fail ftendn "no screenshot ftendn_result.png"; return; }
    pass ftendn
}

case_ftend() {
    script=$HERE/ftend_cabinfever.txt
    grep -q '^server-' "$script" && { fail ftend "$script sends server-cinema / server-showhud (not the real path)"; return; }
    longcase ftend 3300
    clientok ftend || return
    m=$(inorder "$LLOG" 'CL_SINGLE_PLAY_START mode=18 map=18 ' ': CL_SINGLE_PLAY_END' 'CL_SINGLE_PLAY_END end_state=') ||
        { fail ftend "lobby log: $m"; return; }
    m=$(inorder "$LOG" 'Loaded world: WORLDS.CabinFever\.dat' 'COOP STATE : GAMESTART' '^autotest: state GS_PLAYING' \
        '^autotest: aim-ai line [0-9]+: until-log matched: .*CabinFever_Ending01' \
        'binkw32: .*CabinFever_Ending01\.bik: 1280x720, 97 frames .*BIKi' \
        'binkw32: .*CabinFever_Ending02\.bik: 1280x720, 132 frames .*BIKi' \
        'binkw32: .*CabinFever_Ending03\.bik: 1280x720, 168 frames .*BIKi' \
        'COOP STAT : OBJECTPLAY -> OBJECTPREEND' '^autotest: wait-screen line [0-9]+: ') || { fail ftend "client log: $m"; return; }
    for p in ftend_spawn ftend_ending01 ftend_ending02 ftend_ending03 ftend_result; do
        [ -s "$OUT/$p.png" ] || { fail ftend "no screenshot $p.png"; return; }
    done
    imagechecks ftend 'ftend_spawn\.png / ftend_ending01\.png at 0 100 ' 'ftend_ending01\.png / ftend_ending02\.png at 0 100 ' \
        'ftend_ending02\.png / ftend_ending03\.png at 0 100 ' || return
    pass ftend
}

case_speed() {
    runcase speed
    clientok speed || return
    awk '/^native training speed:/ { n++; speed=$4+0;
        if (n > 1 && n <= 125 && (speed-prev < .95 || speed-prev > 1.05)) bad=1;
        if (n == 125 && speed <= 100) bad=1;
        if (n == 126 && (prev-speed < .95 || prev-speed > 1.05)) bad=1;
        prev=speed;
    } END { exit(n != 126 || bad) }' "$LOG" || { fail speed 'expected 125 increases above 100%, one decrease, no changes from chat text'; return; }
    grep -Eq 'log-objects line [0-9]+: 3 CAIObject' "$LOG" || { fail speed 'in-game bot addition failed'; return; }
    pass speed
}

# botspeed: (development) the player's and a TAG bot's ground speeds on Junk Flea (botspeed_1.txt):
# bottrack of the player walking, running and sprinting, then of the bot chasing him (its trace:
# CA_BOT_TRACE=1, the "native bot speed:" gait lines); botspeed.py makes the table
case_botspeed() {
    CA_BOT_TRACE=1; export CA_BOT_TRACE
    runcase botspeed
    unset CA_BOT_TRACE
    clientok botspeed || return
    python3 -I "$HERE/botspeed.py" "$OUT" > "$OUT/botspeed.txt" 2>&1
    r=$?
    sed 's/^/    /' "$OUT/botspeed.txt"
    [ $r = 0 ] || { fail botspeed "botspeed.py: $(tail -1 "$OUT/botspeed.txt")"; return; }
    pass botspeed
}

# script (development, only when named): any script, CA_E2E_SCRIPT=<path> (output in $OUTROOT/script,
# or $OUTROOT/$CA_E2E_NAME)
case_script() {
    [ -f "${CA_E2E_SCRIPT:-}" ] || { fail script "CA_E2E_SCRIPT=${CA_E2E_SCRIPT:-} is not a file"; return; }
    sname=${CA_E2E_NAME:-script}
    runcase "$sname" "$CA_E2E_SCRIPT"
    grep -E '^frameprof: [a-z0-9_]+( cpu)?: ' "$LOG" | sed 's/^/    /'
    clientok "$sname" && pass "$sname"
}

# botmove: the local bots' locomotion on competitive maps without AI volumes (One Man Army, the room's
# most bots; botmove_map.tmpl -> $OUTROOT/botmove-scripts/<map>.txt). Per map about 150 s of play with
# CA_BOT_TRACE=1 (native_bot_trace.h writes bottrace.csv), then bottrace.py: the share of samples a
# living bot hangs in the air without falling must stay below BM_MAX_AIR (default 0.5 %), the share
# stuck (no progress for more than 3 s while it has somewhere to go) below BM_MAX_STUCK (default 5 %).
# Fields: key, mode row y in the popup (418 One Man Army, 362 TAG), map list wheel (1: the list's top,
# -26: its bottom), map row y, bot count row y (193 + 17.7 per bot: 228 three, 282 six). Overdose is
# TAG (the TAG list has it where tagoverdose_1.txt clicks; at most 3 bots), the others One Man Army
# with 6 bots. Costa Recon ships AI volumes (402): its bots walk with the shipped AI, not
# native_bot_navigation.h (a check that those maps did not change). CA_BM_MAPS="overdose sandhog" runs a subset.
BM_MAPS='overdose 362 -26 434 228
sandhog 418 -26 434 282
vertigo 418 -26 629 282
darkforest 418 1 531 282
costarecon 418 1 495 282'

case_botmove() {
    gen=$OUTROOT/botmove-scripts
    mkdir -p "$gen"
    oldifs=$IFS
    IFS='
'
    for line in $BM_MAPS; do
        IFS=$oldifs
        set -- $line
        key=$1
        case " ${CA_BM_MAPS:-$key} " in *" $key "*) ;; *) continue ;; esac
        trackopt=; [ "$2" = 362 ] && trackopt=player-only
        sed -e "s/@MODEY@/$2/g" -e "s/@WHEEL@/$3/g" -e "s/@MAPY@/$4/g" -e "s/@BOTY@/$5/g" -e "s/@MAP@/bm_$key/g" \
            -e "s/@TRACKOPT@/$trackopt/g" \
            "$HERE/botmove_map.tmpl" > "$gen/botmove_$key.txt"
        CA_BOT_TRACE=1; export CA_BOT_TRACE
        runcase "botmove_$key" "$gen/botmove_$key.txt"
        unset CA_BOT_TRACE
        c=botmove_$key
        clientok "$c" || continue
        [ -s "$OUT/bottrace.csv" ] || { fail "$c" "no bottrace.csv"; continue; }
        python3 -I "$HERE/bottrace.py" --max-air "${BM_MAX_AIR:-0.5}" --max-stuck "${BM_MAX_STUCK:-5}" "$OUT/bottrace.csv" \
            > "$OUT/bottrace.txt" 2>&1
        r=$?
        sed 's/^/    /' "$OUT/bottrace.txt"
        [ $r = 0 ] || { fail "$c" "bottrace.py: $(tail -1 "$OUT/bottrace.txt")"; continue; }
        pass "$c"
    done
    IFS=$oldifs
}

case_tagoverdose() { runcase tagoverdose; clientok tagoverdose && pass tagoverdose; }

case_oma() { runcase oma; clientok oma && pass oma; }
# ledgedrop: (development; only when named) a TAG bot follows the player down off a ledge on Overdose
case_ledgedrop() { runcase ledgedrop; clientok ledgedrop && pass ledgedrop; }
# ledgefollow: (development) the player jumps down from a platform, the TAG bot follows him (Overdose)
case_ledgefollow() { runcase ledgefollow; clientok ledgefollow && pass ledgefollow; }

# outfits / outfitstag: every bot's outfit logged by the client, close-ups of each bot (show-ai)
case_outfits() {
    runcase outfits
    clientok outfits || return
    awk '/^native bot outfit: / { n++ } END { exit(n < 8) }' "$LOG" || { fail outfits 'fewer than 8 bot outfits logged'; return; }
    pass outfits
}

case_outfitstag() {
    runcase outfitstag
    clientok outfitstag || return
    awk '/^native TAG outfit: / { n++; split($0, a, "speed="); if (a[2]+0 < 20 || a[2]+0 > 25) bad=1 } END { exit(n < 4 || bad) }' "$LOG" || { fail outfitstag 'TAG outfits: fewer than 4, or speed outside 20..25'; return; }
    # what each one wears (the user's list): male, a coloured uniform (camo item 2001..), a Recon Vest,
    # a Cyclops Bandana and a mask of Speed 3 (the 4th of items=a+b+c+d); every bot another uniform;
    # the server put each uniform on its bot ("native TAG uniform: bot=.. camo=<the camo item - 2000>")
    awk '/^native TAG outfit: / { n++
            if ($0 !~ / male=1 / || $0 !~ / vest=3[0-9]+ "[^"]*Recon Vest"/ || $0 !~ / head=4[0-9]+ "[^"]*Cyclops Bandana"/ ||
                $0 !~ / mask=5[0-9]+ "[^"]*[Mm]ask[^"]*"/ || $0 !~ / items=0\+15\+7\+3 /) bad = 1
            s = $0; sub(/.* uniform=/, "", s); sub(/ .*/, "", s); if (s + 0 <= 2000 || s + 0 > 2063 || (s in used)) bad = 1; used[s] = 1
            b = $0; sub(/.* bot=/, "", b); sub(/ .*/, "", b); camo[b] = s - 2000 }
        /native TAG uniform: / { b = $0; sub(/.* bot=/, "", b); sub(/ .*/, "", b); c = $0; sub(/.* camo=/, "", c); sub(/ .*/, "", c); applied[b] = c }
        END { for (b in camo) if (applied[b] != camo[b]) bad = 1; exit(n < 4 || bad) }' "$LOG" ||
        { fail outfitstag 'a TAG outfit is not male / uniform / Recon Vest / Cyclops Bandana / Speed 3 mask, two bots share a uniform, or the server did not apply it'; return; }
    for i in 0 1 2 3; do for v in front back head; do
        [ -s "$OUT/outfitstag_${i}_$v.png" ] || { fail outfitstag "no screenshot outfitstag_${i}_$v.png"; return; }
    done; done
    pass outfitstag
}

case_tagmaps() { runcase tagmaps; clientok tagmaps && pass tagmaps; }
# parkourmeasure: (development) the player's jump physics (bottrack every 20 ms), a top view of Junk
# Flea's floors (dump-heights) and its perches (find-perch); parkourperch: the player on a container top
# that needs jumps, the TAG bot climbs up to him; parkourfollow: the player walks and jumps a route over
# the boxes, the bot follows (Junk Flea, TAG)
case_parkourmeasure() { runcase parkourmeasure; clientok parkourmeasure && pass parkourmeasure; }
case_parkourexplore() { runcase parkourexplore; clientok parkourexplore && pass parkourexplore; }
# (PK_PERCH: the player's place, default the box top at -452 158 4 (feet 107) that find-perch found
# before it checked room to stand at the take-off; PK_PERCH=find: find-perch now, PK_HEIGHT its least
# height above the ground, default 90, PK_MAXJUMP the highest jump up on its way, default 44, 54 with
# crouch jumps; PK_BOT: where the bot waits, "x y z")
case_parkourperch() {
    gen=$OUTROOT/parkour-scripts
    mkdir -p "$gen"
    set -- ${PK_BOT:--404 39 -572}
    perch=${PK_PERCH:--452 158 4}
    if [ "$perch" = find ]; then
        findperch="find-perch ${PK_HEIGHT:-90} ${PK_MAXJUMP:-44} 3000 60 1 isolated"; perch=perch
    else
        findperch="log perch-fixed $perch"
    fi
    sed -e "s/@FINDPERCH@/$findperch/g" -e "s/@PERCH@/$perch/g" -e "s/@HEIGHT@/${PK_HEIGHT:-90}/g" -e "s/@MAXJUMP@/${PK_MAXJUMP:-44}/g" \
        -e "s/@BOTX@/$1/g" -e "s/@BOTY@/$2/g" -e "s/@BOTZ@/$3/g" \
        "$HERE/parkourperch_1.txt" > "$gen/parkourperch.txt"
    CA_BOT_TRACE=1; export CA_BOT_TRACE
    runcase parkourperch "$gen/parkourperch.txt"
    unset CA_BOT_TRACE
    clientok parkourperch && pass parkourperch
}
# (PK_JUMPS: jumps the route should need when there is such a perch, default 1; PK_FROMLEG: the leg of
# the way the player starts from, default -3: he runs the last leg to the take-off and jumps; the bot waits at its spawn 449 51 -1477)
case_parkourfollow() {
    gen=$OUTROOT/parkour-scripts
    mkdir -p "$gen"
    set -- ${PK_BOT:-449 51 -1477}
    from=${PK_FROMLEG:--3}
    place="perch-leg $from"; walk="walk-perch 4000 soft from $((from + 1))"
    # (PK_FROM / PK_TO "x y z": the player starts at PK_FROM (object position) and jumps to PK_TO (feet)
    # instead: walk-to with space 70 before it)
    if [ -n "${PK_TO:-}" ]; then place=$PK_FROM; walk="walk-to $PK_TO 4000 24 jump 70 soft"; fi
    sed -e "s/@HEIGHT@/${PK_HEIGHT:-90}/g" -e "s/@MAXJUMP@/${PK_MAXJUMP:-44}/g" -e "s/@JUMPS@/${PK_JUMPS:-1}/g" -e "s/@BOTX@/$1/g" -e "s/@BOTY@/$2/g" -e "s/@BOTZ@/$3/g" \
        -e "s/@FROMLEG@/$from/g" -e "s/@NEXTLEG@/$((from + 1))/g" -e "s/@PLACE@/$place/g" -e "s/@WALK@/$walk/g" \
        "$HERE/parkourfollow_1.txt" > "$gen/parkourfollow.txt"
    CA_BOT_TRACE=1; export CA_BOT_TRACE
    runcase parkourfollow "$gen/parkourfollow.txt"
    unset CA_BOT_TRACE
    clientok parkourfollow && pass parkourfollow
}

# parkourbattery: (development, only when named) the parkour battery on Junk Flea (TAG, one knife bot).
# parkourbattery_spots.txt lists raised spots the player gets onto with jumps (container tops up stacks
# of crates, crate tops, walkways, roofs, gap jumps) and follow routes; parkourbattery.py gen writes the
# script from parkourbattery_1.txt: per spot the player walks and jumps onto it himself (the proof), then
# PK_TRIALS (default 3) trials with the player on it and the bot let go 500..900 away (30 s to get onto his
# level within 64 of him, or to knife him); per follow route PK_FOLLOW_TRIALS (default 4) trials: the
# player runs the route with the bot let go behind him. parkourbattery.py report prints a
# "parkourbattery:" line per spot and one per trial (summary.txt in the output). PK_ORDER=plan: the
# trials before the player's own walk (only the planned jumps, no trail of his onto the spot);
# PK_ONLY="S1 F1": those entries only. The whole battery runs about 40 minutes (CA_E2E_LIMIT default 3600
# for this case).
case_parkourbattery() {
    gen=$OUTROOT/parkour-scripts
    mkdir -p "$gen"
    only=; [ -n "${PK_ONLY:-}" ] && only="--only $(echo "$PK_ONLY" | tr ' ' ',')"
    python3 -I "$HERE/parkourbattery.py" gen "$HERE/parkourbattery_spots.txt" "$HERE/parkourbattery_1.txt" "$gen/parkourbattery.txt" \
        --trials "${PK_TRIALS:-3}" --follow-trials "${PK_FOLLOW_TRIALS:-4}" --order "${PK_ORDER:-trail}" $only ||
        { fail parkourbattery 'parkourbattery.py gen'; return; }
    [ -n "${CA_E2E_LIMIT:-}" ] || LIMIT=3600
    CA_BOT_TRACE=1; export CA_BOT_TRACE
    runcase parkourbattery "$gen/parkourbattery.txt"
    unset CA_BOT_TRACE
    python3 -I "$HERE/parkourbattery.py" report "$LOG" "$OUT" "$HERE/parkourbattery_spots.txt" > "$OUT/summary.txt" 2>&1
    r=$?
    sed 's/^/    /' "$OUT/summary.txt"
    clientok parkourbattery || return
    [ "$r" = 0 ] || { fail parkourbattery 'one or more strict reach trials failed (see summary.txt)'; return; }
    pass parkourbattery
}

# tagweapons: the TAG weapon rules (tagweapons_1.txt). The server applies no arms option to the player
# (every slot "Arms Option : 1 - 0(1)"); the player selects and fires the primary (weapon class 1)
# and the secondary (class 2), throws the grenade (class 4) at least four times with the same count
# each time (unlimited=1; each throw is a new CGrenade on the server) and selects the knife (class 3);
# the primary's ammo goes down (normal weapons are not unlimited); every bot spawns with knives only
# (others=0) and every knife hit is made with one of those knives.
case_tagweapons() {
    runcase tagweapons
    clientok tagweapons || return
    m=$(inorder "$LOG" 'Arms Option : 1 - 0\(1\) +2 - 0\(1\)' 'native TAG player select: .* class=1 ' \
        '^autotest: state GS_PLAYING' 'native TAG player fire: .* class=1 ' \
        'native TAG player select: .* class=2 ' 'native TAG player fire: .* class=2 ' \
        'native TAG player select: .* class=4 ' 'native TAG player fire: .* class=4 ' \
        'native TAG player select: .* class=3 ') || { fail tagweapons "$m"; return; }
    if grep -Eq 'Arms Option : 1 - [1-9]|Arms Option : .*\(0\)' "$LOG"; then fail tagweapons 'the arms option restricted a player weapon'; return; fi
    awk 'function val(k,  a, b) { split($0, a, " " k "="); split(a[2], b, " "); return b[1] }
        /native TAG player fire: .* class=1 / { p++; if (p == 1) pf = val("ammo"); pl = val("ammo") }
        /native TAG player fire: .* class=4 / { g++; if (g == 1) gf = val("ammo"); else if (val("ammo") != gf) bad = 1; if (val("unlimited") != 1) bad = 1 }
        END { exit(g < 4 || bad || !(pl + 0 < pf + 0)) }' "$LOG" ||
        { fail tagweapons 'grenade count changed (or < 4 throws), or the primary did not use ammo'; return; }
    [ "$(grep -Ec '^autotest: expect-objects line [0-9]+: [1-9][0-9]* new CGrenade' "$LOG")" -ge 4 ] ||
        { fail tagweapons 'fewer than four thrown grenades reached the server world'; return; }
    awk '/native TAG loadout: bot=/ { n++; if ($0 !~ / knives=[1-9][0-9]* others=0 /) bad = 1
            s = $0; sub(/.*weapons=\[/, "", s); sub(/\].*/, "", s); c = split(s, w, ","); for (i = 1; i <= c; i++) { split(w[i], id, ":"); knife[id[1]] = 1 } }
        /native TAG melee:/ { s = $0; sub(/.* weapon=/, "", s); sub(/ .*/, "", s); if (!(s in knife)) bad = 1 }
        END { exit(n < 1 || bad) }' "$LOG" || { fail tagweapons 'a bot held something other than its knife'; return; }
    pass tagweapons
}

# nadetoggle: the grenade throw animation toggle (native_nade_anim.h; nadetoggle_1.txt, then
# nadetoggle2_restart.txt on the same data). Key X is bound to the toggle (scan code 45, unbound in
# the default profiles); three throws in a TAG match with screenshots at the same moments (pin pull,
# throw, grenade in flight): toggle off, on, off. Off: every animation of the throw shows the view
# model; on: the pin pull (prefire) shows it as with the toggle off, it is invisible from the throw
# (fire, the arm swings) through the postfire; in every
# flight the thrown grenade (a world model, not a player-view one) is drawn; the in-game message on
# each toggle; each throw is a new CGrenade on the server and takes as long with the toggle on as
# with it off (prefire start -> fire start -> reload start within NT_MAX_DT ms, default 150). The
# state is stored in the profile: the second start (a new client on the saved data) comes up with
# the animation hidden and, in Fireteam (the normal grenade count, M5's Esc -> Return To Lobby ->
# start), throws hidden without a key press in two matches; X shows it again.
NT='^native nade anim: '
# ntflights LOG [shown|hidden] [MIN] : each "log-client-models" listing after a new CGrenade (the
# grenade in flight; at least MIN, default 3) has the thrown grenade drawn (HH_THROWING visible, not a
# player-view model); while the toggle is on (and the throw is not over: no "view model shown" yet)
# the player-view model of the hand is not
ntflights() {
    awk -v start="${2:-shown}" -v min="${3:-3}" 'BEGIN { on = (start == "hidden") }
        /^native nade anim: toggle message "Grenade throw animation hidden"/ { on = 1 }
        /^native nade anim: toggle message "Grenade throw animation shown"/ { on = 0 }
        /^native nade anim: view model shown/ { over = 1 }
        /^autotest: expect-objects line [0-9]+: 1 new CGrenade/ { want = 1; over = 0; fl = 0; pv = 0; next }
        want && /^autotest: log-client-models line [0-9]+: / {
            if ($0 ~ /HH_THROWING[^ ]* visible, [0-9]+ additional/) fl = 1
            if ($0 ~ /PV_THROWING[^ ]* visible, player-view/) pv = 1
            if ($0 ~ / models(, | matching ).* visible$/ || $0 ~ /: [0-9]+ models, [0-9]+ visible$/) {
                n++; printf "    flight %d (toggle %s): thrown grenade %s, hand %s\n", n, on ? "on" : "off", fl ? "drawn" : "NOT drawn", pv ? "drawn" : "not drawn"
                if (!fl || (on && pv && !over)) bad = 1
                want = 0
            }
        }
        END { exit (n < min || bad) }' "$1"
}
case_nadetoggle() {
    runcase nadetoggle
    clientok nadetoggle || return
    m=$(inorder "$LOG" "${NT}NadeThrowAnimToggle bound to ##45 \(X, command 143\)" \
        "${NT}profile .*: throw animation shown" '^autotest: state GS_PLAYING' \
        "${NT}ani [0-9]+ prefire .*toggle=shown view-model=visible" \
        "${NT}ani [0-9]+ fire .*toggle=shown view-model=visible" \
        "${NT}ani [0-9]+ postfire .*toggle=shown view-model=visible" \
        '^autotest: expect-objects line [0-9]+: 1 new CGrenade' \
        "${NT}toggle message \"Grenade throw animation hidden\"" \
        "${NT}ani [0-9]+ prefire .*toggle=hidden view-model=visible" "${NT}view model hidden" \
        "${NT}ani [0-9]+ fire .*toggle=hidden view-model=invisible" \
        "${NT}ani [0-9]+ postfire .*toggle=hidden view-model=invisible" \
        '^autotest: expect-objects line [0-9]+: 1 new CGrenade' "${NT}view model shown" \
        "${NT}toggle message \"Grenade throw animation shown\"" \
        "${NT}ani [0-9]+ prefire .*toggle=shown view-model=visible" \
        "${NT}ani [0-9]+ fire .*toggle=shown view-model=visible" \
        "${NT}ani [0-9]+ postfire .*toggle=shown view-model=visible" \
        '^autotest: expect-objects line [0-9]+: 1 new CGrenade' \
        "${NT}toggle message \"Grenade throw animation hidden\"") || { fail nadetoggle "client log: $m"; return; }
    # with the toggle on the pin pull is never hidden: no prefire animation starts invisible
    grep -q "${NT}ani [0-9]* prefire .*view-model=invisible" "$LOG" &&
        { fail nadetoggle 'a pin pull (prefire) was hidden'; return; }
    # the toggle off never hides anything: no "view model hidden" before the first toggle
    awk '/^native nade anim: toggle message/ { exit } /^native nade anim: view model hidden/ { bad = 1 } END { exit bad }' "$LOG" ||
        { fail nadetoggle 'the view model was hidden with the toggle off'; return; }
    ntflights "$LOG" || { fail nadetoggle 'a thrown grenade not drawn in flight, or the hand drawn with the toggle on'; return; }
    # the same timing: prefire (pin pull) -> fire -> reload of each throw, off vs on
    awk -v max="${NT_MAX_DT:-150}" 'function tick(  a) { split($0, a, "tick="); return a[2] + 0 }
        /^native nade anim: ani [0-9]+ prefire / { n++; p[n] = tick() }
        /^native nade anim: ani [0-9]+ fire / { f[n] = tick() }
        /^native nade anim: ani [0-9]+ reload / { if (n && !r[n]) r[n] = tick() }
        END { for (i = 1; i <= n; i++) printf "    throw %d: prefire %d ms, fire -> reload %d ms\n", i, f[i] - p[i], r[i] - f[i]
              if (n < 3) exit 1
              for (i = 2; i <= 3; i++) {
                  d1 = (f[1] - p[1]) - (f[i] - p[i]); d2 = (r[1] - f[1]) - (r[i] - f[i])
                  if (d1 > max || -d1 > max || d2 > max || -d2 > max) bad = 1
              }
              exit bad }' "$LOG" ||
        { fail nadetoggle "a throw did not take as long as the first one (NT_MAX_DT ${NT_MAX_DT:-150} ms)"; return; }
    for p in nt_off_pin nt_off_fire nt_off_throw nt_off_flight nt_on_idle nt_on_pin nt_on_fire nt_on_throw nt_on_flight nt_off2_pin nt_off2_throw nt_off2_flight; do
        [ -s "$OUT/$p.png" ] || { fail nadetoggle "no screenshot $p.png"; return; }
    done
    imagechecks nadetoggle 'nt_off_pin\.png / nt_on_pin\.png at 700 420 ' 'nt_off2_pin\.png / nt_on_pin\.png at 700 420 ' \
        'nt_on_pin\.png / nt_on_throw\.png at 700 420 ' 'nt_on_fire\.png / nt_on_throw\.png at 700 420 ' \
        'nt_off_fire\.png / nt_on_fire\.png at 700 0 ' 'nt_off_throw\.png / nt_on_throw\.png at 700 0 ' \
        'nt_off2_throw\.png / nt_on_throw\.png at 700 0 ' || return
    # the second start on the same data (the profile keeps the toggle), then a second match
    KEEP_DATA=1 runcase nadetoggle2
    clientok nadetoggle2 || return
    # (Fireteam: the end of a hidden throw is the next grenade drawn or, after the last one, the
    # weapon switched back)
    nt_end="${NT}(view model shown|throw over, the weapon switched back)"
    m=$(inorder "$LOG" "${NT}profile .*: throw animation hidden" 'Loaded world: WORLDS.CabinFever\.dat' '^autotest: state GS_PLAYING' \
        "${NT}ani [0-9]+ prefire .*toggle=hidden view-model=visible" "${NT}view model hidden" \
        "${NT}ani [0-9]+ postfire .*toggle=hidden view-model=invisible" \
        '^autotest: expect-objects line [0-9]+: 1 new CGrenade' "$nt_end" \
        '^autotest: screen ScreenWaitingRoom' 'Loaded world: WORLDS.CabinFever\.dat' '^autotest: state GS_PLAYING' \
        "${NT}ani [0-9]+ prefire .*toggle=hidden view-model=visible" "${NT}view model hidden" \
        "${NT}ani [0-9]+ postfire .*toggle=hidden view-model=invisible" \
        '^autotest: expect-objects line [0-9]+: 1 new CGrenade' "$nt_end" \
        "${NT}toggle message \"Grenade throw animation shown\"") || { fail nadetoggle "second start: $m"; return; }
    # hidden from the profile: the first toggle of the second start is the one that shows it again
    [ "$(grep -m1 '^native nade anim: toggle message' "$LOG")" = 'native nade anim: toggle message "Grenade throw animation shown"' ] ||
        { fail nadetoggle 'second start: a toggle before the one that shows the animation'; return; }
    ntflights "$LOG" hidden 2 || { fail nadetoggle 'second start: a thrown grenade not drawn in flight, or the hand drawn while hidden'; return; }
    grep -q "${NT}ani [0-9]* prefire .*view-model=invisible" "$LOG" &&
        { fail nadetoggle 'second start: a pin pull (prefire) was hidden'; return; }
    imagechecks nadetoggle 'nt2_m1_pin\.png / nt2_m1_throw\.png at 700 420 ' 'nt2_m2_pin\.png / nt2_m2_throw\.png at 700 420 ' || return
    pass nadetoggle
}

# nadebind: the grenade throw animation toggle as a control (native_nade_anim.h: a command of
# g_CommandArray, its row on Options > Controls made by CXMLScreenOption::NativeAddNadeAnimRow;
# nadebind_1.txt, then nadebind2_restart.txt on the same data). First start, fresh profile: the
# toggle gets its default X, the row shows it; rebound to K and saved with OK; in a TAG match X does
# not toggle (no toggle message between the marks nb-press-x and nb-after-x), K does (a throw with the
# view model hidden from the throw on, the pin pull drawn) and K shows it again. Second start: K from the saved profile; back to X, then X
# given to Radar Map Enlarge while the engine binds X to the toggle (KeyRemappable lets it go, the
# toggle loses it), Cancel reloads it without a key (X is used), K again; at 1728x1117 the row, then
# Load Default gives the toggle X again. "not remappable" (KeyRemappable's refusal) never appears.
nbscreens() {
    c=$1; shift
    for p in "$@"; do
        [ -s "$OUT/$p.png" ] || { fail "$c" "no screenshot $p.png"; return 1; }
    done
    return 0
}
case_nadebind() {
    runcase nadebind
    clientok nadebind || return
    m=$(inorder "$LOG" "${NT}NadeThrowAnimToggle had no key, default ##45 \(X\)" \
        "${NT}NadeThrowAnimToggle bound to ##45 \(X, command 143\)" "${NT}key ##45 \(X\) does NadeThrowAnimToggle \(command 143\)" \
        '^autotest: screen ScreenMapList' "${NT}options row: label .* \"Hide grenade throw animation\", key box " \
        "${NT}NadeThrowAnimToggle bound to ##37 \(K, command 143\)" "${NT}key ##45 \(X\) does nothing" \
        '^autotest: state GS_PLAYING' '^autotest: nb-press-x' '^autotest: nb-after-x' \
        "${NT}toggle message \"Grenade throw animation hidden\"" \
        "${NT}ani [0-9]+ prefire .*toggle=hidden view-model=visible" "${NT}view model hidden" \
        "${NT}ani [0-9]+ postfire .*toggle=hidden view-model=invisible" '^autotest: expect-objects line [0-9]+: 1 new CGrenade' \
        "${NT}toggle message \"Grenade throw animation shown\"") || { fail nadebind "client log: $m"; return; }
    # X pressed in the match after the rebind: no toggle (the first toggle message comes after nb-after-x)
    awk '/^autotest: nb-press-x/ { on = 1 } /^autotest: nb-after-x/ { on = 0 }
        on && /^native nade anim: toggle message/ { bad = 1 } END { exit bad }' "$LOG" ||
        { fail nadebind 'X still toggled the throw animation after the rebind to K'; return; }
    grep -q 'not remappable' "$LOG" && { fail nadebind "a key was refused: $(grep -m1 'not remappable' "$LOG")"; return; }
    nbscreens nadebind nb1_controls_top nb1_row_x nb1_row_k nb1_after_x nb1_k_hidden nb1_k_pin nb1_k_shown || return
    imagechecks nadebind 'nb1_row_x\.png at 600 617 ' 'nb1_row_x\.png at 822 618 ' 'nb1_row_x\.png / nb1_row_k\.png at 820 617 ' || return
    # the second start on the same data (the profile keeps K)
    KEEP_DATA=1 runcase nadebind2
    clientok nadebind2 || return
    first=$(grep -E -m1 "${NT}NadeThrowAnimToggle (bound|had|keeps|not)" "$LOG")
    [ "$first" = 'native nade anim: NadeThrowAnimToggle bound to ##37 (K, command 143)' ] ||
        { fail nadebind "second start: the toggle did not come up on K ($first)"; return; }
    m=$(inorder "$LOG" "${NT}NadeThrowAnimToggle bound to ##37 \(K, command 143\)" '^autotest: screen ScreenMapList' \
        "${NT}NadeThrowAnimToggle bound to ##45 \(X, command 143\)" \
        "${NT}NadeThrowAnimToggle not bound" "${NT}key ##45 \(X\) does IncRadarScale \(command 96\)" \
        "${NT}NadeThrowAnimToggle keeps no key, ##45 \(X\) is used by another command" "${NT}NadeThrowAnimToggle not bound" \
        "${NT}NadeThrowAnimToggle bound to ##37 \(K, command 143\)" "${NT}key ##45 \(X\) does IncRadarScale \(command 96\)" \
        'expect-mode line [0-9]+: render mode 1728x1117, windowed 0' \
        "${NT}NadeThrowAnimToggle had no key, default ##45 \(X\)" "${NT}NadeThrowAnimToggle bound to ##45 \(X, command 143\)" \
        "${NT}NadeThrowAnimToggle bound to ##37 \(K, command 143\)" "${NT}key ##45 \(X\) does IncRadarScale \(command 96\)") ||
        { fail nadebind "second start: $m"; return; }
    grep -q 'not remappable' "$LOG" && { fail nadebind "second start: a key was refused: $(grep -m1 'not remappable' "$LOG")"; return; }
    nbscreens nadebind nb2_row_k nb2_row_x nb2_before_radar nb2_x_radar nb2_unbound nb2_row_k2 nb2_hd_row nb2_hd_default || return
    imagechecks nadebind 'nb2_row_k\.png at 822 618 ' 'nb2_before_radar\.png / nb2_x_radar\.png at 645 523 ' \
        'nb2_before_radar\.png / nb2_x_radar\.png at 820 617 ' 'nb2_hd_row\.png at 1110 863 ' \
        'nb2_hd_row\.png / nb2_hd_default\.png at 1107 861 ' || return
    pass nadebind
}

case_tag() {
    runcase tag
    clientok tag || return
    m=$(inorder "$LOG" 'native TAG gear verified:' 'log-objects line [0-9]+: 2 CAIObject' 'log-objects line [0-9]+: 3 CAIObject') || { fail tag "$m"; return; }
    if grep -q 'GetLowerAnimation.*eDash.*NULL' "$LOG"; then fail tag 'missing sprint animation'; return; fi
    # the outfit's inventory Total Speed (sum of the worn items' Speed, what TAG limits) is 20..25 for each bot
    awk '/native TAG outfit: / { n++; split($0, a, "speed="); if (a[2]+0 < 20 || a[2]+0 > 25) bad=1 } END { exit(n < 3 || bad) }' "$LOG" || { fail tag 'outfit speed must be 20..25 for each bot'; return; }
    awk '/native TAG gear verified:/ { n++ } END { exit(n < 3) }' "$LOG" || { fail tag 'the server did not apply the gear of each bot'; return; }
    pass tag
}

# tagknife: a TAG fight (tagknife_1.txt, 1 vs 4, the player stands): every knife attack of a bot the
# server logs is the knife's right click (attack=right: the stab animation UKRFiS2 at the FIRE key),
# none a left click (the slash) or another animation; at least 3 stabs hit the player, each with the
# stab's damage from the weapon data (damage = Alt_InstDamage x the Alt_Rangedamage of its band: 90 x 1.00
# for the Tracker Knife) and each took HP or armor from him
case_tagknife() {
    runcase tagknife
    clientok tagknife || return
    awk 'function num(k,  a, b) { split($0, a, " " k "="); split(a[2], b, " "); return b[1] }
        /^\[console\] native TAG melee: / { n++
            if ($0 !~ / weapon=354 attack=right anim=UKRFiS2 /) { bad++; print "    not a stab: " $0 }
            if ($0 ~ / result=hit /) { h++
                split(num("hp"), hp, "->"); split(num("armor"), ar, "->")
                if (num("damage") != "90.0" || num("alt_instdamage") != 90 || $0 !~ / x1\.00 / || num("target") != "player" ||
                    hp[1] - hp[2] + ar[1] - ar[2] <= 0) { bad++; print "    not the stab damage: " $0 } } }
        END { printf "    %d bot knife attacks, %d hits, %d wrong\n", n, h, bad; exit(n < 3 || h < 3 || bad) }' "$LOG" ||
        { fail tagknife 'a bot knife attack that is not the right-click stab, or fewer than 3 hits with the stab damage'; return; }
    for p in tagknife_spawn tagknife_hit1 tagknife_hit2 tagknife_hit3 tagknife_end; do
        [ -s "$OUT/$p.png" ] || { fail tagknife "no screenshot $p.png"; return; }
    done
    pass tagknife
}

case_characters() {
    runcase characters
    clientok characters || return
    m=$(inorder "$LLOG" "Bought .* NX.*product 3516 'Codename Viper'" "Activated inbox .*product 3516 'Codename Viper'" 'CL_CHAR_ITEM_EQUIP uitem [0-9]+ -> slot 14 page 0') || { fail characters "$m"; return; }
    pass characters
}

case_allshop() {
    runcase allshop
    clientok allshop || return
    pass allshop
}

# crate: supply cases (crate_1.txt): six cases bought in the shop (MYST-Eternal Gear, MYST-Bronze Item,
# MYST-Advanced Gear Mod, Bubba's Secret Stash, MYST-Hisec Case NX and GP), the five inbox ones opened
# from My Character > Inbox with their prize products; the lobby log has every purchase and opening
# and no refusal (error 67 was ERR_STORE_ITEM_DB_USE_FAIL, reason 0x30043, for MYST-Eternal Gear)
case_crate() {
    runcase crate
    clientok crate || return
    m=$(inorder "$LLOG" "Bought .* NX.*product 18477 'MYST-Eternal Gear'" "Bought .* NX.*product 62108757 'MYST-Bronze Item'" \
        "Bought .* NX.*product 11807 'MYST-Advanced Gear Mod'" "Bought .* NX.*product 68108156 'Bubba's Secret Stash'" \
        "Bought .* NX.*product 18815 'MYST-Hisec Case'" "GachaPop 8944: " "Bought \(4500 GP\) product 18810 'MYST-Hisec Case'" \
        "Activated inbox 5 product 18815 .* 1 supply pop" "Activated inbox 4 product 68108156 .* 3 supply pop" \
        "Activated inbox 3 product 11807 .* 1 supply pop" "Activated inbox 2 product 62108757 .* 1 supply pop" \
        "Activated inbox 1 product 18477 'MYST-Eternal Gear' .* 1 supply pop") || { fail crate "$m"; return; }
    n=$(grep -c 'Activated inbox' "$LLOG")
    [ "$n" -ge 8 ] || { fail crate "$n inbox activations, want 8 (5 cases + 3 prize products)"; return; }
    grep -q 'refused' "$LLOG" && { fail crate "a refusal in $LLOG: $(grep -m1 refused "$LLOG")"; return; }
    for f in crate_20_hisec_gp_after.png crate_32_round1_reward1.png crate_40_round3_reward3.png crate_52_round7_reward1.png crate_71_inventory.png; do
        [ -s "$OUT/$f" ] || { fail crate "no screenshot $f"; return; }
    done
    pass crate
}

# crate67: (only when named) error 67 as the user met it: a copy of a cae-lobby state file
# (CA_E2E_STATE, default the app's ~/Library/Application Support/Combat Arms/Lobby/state.json; the
# original is never written) whose inbox holds MYST-Eternal Gear cases; crate67_1.txt logs the stored
# character in and opens the third inbox element. Passes when the lobby opens the case (with
# CA_LOBBY_BIN set to a lobby from before the fix it fails: "refused: empty supply case (reason 0x30043)")
case_crate67() {
    src=${CA_E2E_STATE:-$HOME/Library/Application Support/Combat Arms/Lobby/state.json}
    [ -f "$src" ] || { fail crate67 "no state file $src (CA_E2E_STATE)"; return; }
    mkdir -p "$OUTROOT"
    w=$OUTROOT/crate67-lobby.sh
    printf '#!/bin/sh\ncp "%s" "%s/crate67-state.json"\nexec "%s" "$@" --state "%s/crate67-state.json"\n' \
        "$src" "$OUTROOT" "$LOBBY" "$OUTROOT" > "$w"
    chmod +x "$w"
    real=$LOBBY; LOBBY=$w; runcase crate67; LOBBY=$real
    clientok crate67 || return
    grep -E 'CL_CHAR_STORE_ITEM_USE|Activated inbox|refused' "$LLOG" | grep -v '\[T\]' | sed 's/^/    lobby: /'
    m=$(inorder "$LLOG" "Activated inbox [0-9]+ product 18477 'MYST-Eternal Gear' .* 1 supply pop") || { fail crate67 "$m"; return; }
    pass crate67
}

# items: the items the user named in the in-game shop (items_1.txt: search results of Magnum, Tracker,
# Tiger, Recon Vest, Gold-Plated, Black Dragon, Guitar Gun, Name Color, Name Background), then Name
# Background Change and Player Name Color Change bought, activated and used (lobby: the outline /
# background and the colour set, no refusal)
case_items() {
    runcase items
    clientok items || return
    m=$(inorder "$LLOG" "Bought .* NX.*product 1472 'Player Name Color Change'" "Bought .* NX.*product 11097 'Name Background Change'" \
        "Activated inbox 2 product 11097 'Name Background Change'" "Name background: outline [0-9]+ background [0-9]+ until" \
        "Activated inbox 1 product 1472 'Player Name Color Change'" "Nickname colour [1-9][0-9]* until") || { fail items "$m"; return; }
    grep -q 'refused' "$LLOG" && { fail items "a refusal in $LLOG: $(grep -m1 refused "$LLOG")"; return; }
    for f in items_01_magnum.png items_02_tracker.png items_03_tiger.png items_04_recon_vest.png items_07_gold_plated.png \
             items_34_name_background_used.png items_43_name_color_used.png items_45_lobby.png; do
        [ -s "$OUT/$f" ] || { fail items "no screenshot $f"; return; }
    done
    pass items
}

case_drop() {
    runcase drop
    clientok drop || return
    grep -q '^Disconnected from server' "$LOG" || { fail drop "no 'Disconnected from server' in $LOG"; return; }
    [ -s "$OUT/drop_connection_ended.png" ] || { fail drop "no screenshot drop_connection_ended.png"; return; }
    imagechecks drop 'drop_lobby\.png / drop_connection_ended\.png at 422 ' 'drop_connection_ended\.png at 422 ' \
        'drop_connection_ended\.png at 520 ' || return
    pass drop
}

# rematch (only when named): a second and a third match in the same single play room, for each
# local mode (rematchtag, rematchoma, rematchbdm, rematchft; "rematch" runs all four and
# rematchcrash). Match 1 is left with Esc -> Return To Lobby -> Yes, match 2 ends normally (TAG has
# no time or kill limit: left with Esc too), match 3 starts. The lobby must see a CL_SINGLE_PLAY_END
# after each match (end_state 0 for Esc, 1 for the normal end, answered with the whole
# CLR_SinglePlayEnd, rewards -1 when not abuse: B29) and accept every CL_SINGLE_PLAY_START (never
# "while a single play game runs", the "Server error (252)" of the client).
# rematchcase NAME MODE END PLAYLOG [SECONDS] : END is the end_state of match 2 (0 Esc, 1 normal
# end), PLAYLOG the server's line at the start of each match's play, SECONDS the watchdog limit
# (default 2400) unless CA_E2E_LIMIT is set
rematchcase() {
    lim=$LIMIT
    [ -n "${CA_E2E_LIMIT:-}" ] || LIMIT=${5:-2400}
    runcase "$1"
    LIMIT=$lim
    clientok "$1" || return
    if grep -q 'CL_SINGLE_PLAY_START while a single play game runs' "$LLOG"; then
        fail "$1" "lobby: $(grep -m1 'CL_SINGLE_PLAY_START while a single play game runs' "$LLOG")"; return
    fi
    n=$(grep -c "CL_SINGLE_PLAY_START mode=$2 " "$LLOG")
    [ "$n" = 3 ] || { fail "$1" "lobby: $n accepted CL_SINGLE_PLAY_START mode=$2, not 3"; return; }
    m=$(inorder "$LLOG" "CL_SINGLE_PLAY_START mode=$2 " ': CL_SINGLE_PLAY_END' 'CL_SINGLE_PLAY_END end_state=0 .*-> result=1 ' \
        "CL_SINGLE_PLAY_START mode=$2 " ': CL_SINGLE_PLAY_END' "CL_SINGLE_PLAY_END end_state=$3 .*-> result=1 " \
        "CL_SINGLE_PLAY_START mode=$2 ") || { fail "$1" "lobby log: $m"; return; }
    m=$(inorder "$LOG" '^autotest: rematch: match 1 start' '^autotest: state GS_PLAYING' '^autotest: rematch: match 1 esc exit' \
        '^autotest: screen ScreenWaitingRoom' '^autotest: rematch: match 2 start' '^autotest: state GS_PLAYING' \
        '^autotest: screen ScreenWaitingRoom' '^autotest: rematch: match 3 start' '^autotest: state GS_PLAYING') ||
        { fail "$1" "client log: $m"; return; }
    # each match's world ran its mission (the line comes before GS_PLAYING in Fireteam, after it in the others)
    m=$(inorder "$LOG" '^autotest: rematch: match 1 start' "$4" '^autotest: rematch: match 2 start' "$4" \
        '^autotest: rematch: match 3 start' "$4") || { fail "$1" "client log: $m"; return; }
    if [ "$3" = 1 ]; then
        m=$(inorder "$LOG" '^autotest: rematch: match 2 played to its end' 'STAT : OBJECTPLAY -> OBJECTPREEND' \
            '^autotest: screen ScreenResult' '^autotest: screen ScreenWaitingRoom' '^autotest: rematch: match 3 start') ||
            { fail "$1" "client log (normal end): $m"; return; }
        # B29: a finished game that is not abuse gets rewards -1 (the client's "no reward"); an abuse
        # (shorter than the server's minimum time) gets the zeroed struct with the abuse code
        e=$(grep 'CL_SINGLE_PLAY_END end_state=1 ' "$LLOG" | head -1)
        case $e in
            *'-> result=1 abuse=0 '*' rewards=-1,-1'*) ;;
            *'-> result=1 abuse=47 '*' rewards=0,0'*) echo "    $1: the normal end was shorter than the lobby's minimum time (abuse 47)" ;;
            *) fail "$1" "lobby: unexpected answer to the normal end: $e"; return ;;
        esac
        echo "    $1: $e" | sed 's/\[[0-9:]*\] \[D\] //'
    fi
    pass "$1"
}

case_rematchtag() { rematchcase rematchtag 22 0 'FFA DMSTAT : OBJECTSTART -> OBJECTPLAY'; }
case_rematchoma() { rematchcase rematchoma 3 1 'FFA DMSTAT : OBJECTSTART -> OBJECTPLAY'; }
case_rematchbdm() { rematchcase rematchbdm 17 1 'TDM DMSTAT : OBJECTSTART -> OBJECTPLAY'; }
case_rematchft() { rematchcase rematchft 18 1 'COOP STATE : GAMESTART' 3600; }

# rematchcrash (only when named): a Cmd+Q and a crash in the middle of a TAG match do not leave the
# lobby stuck on the next start. One cae-lobby serves three client runs on the same data
# (rematchcrash_1..3.txt): 1 creates the character, starts TAG and presses Cmd+Q in the match (exit
# 0); 2 starts TAG again and is killed with SIGKILL in the match (the script logs
# "e2e-crash-client"); 3 starts TAG again and closes the window. Each start must be accepted.
case_rematchcrash() {
    OUT=$OUTROOT/rematchcrash; LLOG=$OUT/lobby.log
    rm -rf "$OUT"; mkdir -p "$OUT"
    sh "$NATIVE/mk/test_data.sh" "$GAME_ROOT" "$DATA" > /dev/null || exit 2
    ap=$(freeport); lp=$(freeport)
    while [ "$lp" = "$ap" ]; do lp=$(freeport); done
    printf '[Connection]\r\nAuthIP=127.0.0.1\r\nAuthPort=%s\r\n' "$ap" > "$DATA/CombatArms.cfg"
    ( "$LOBBY" --auth-port "$ap" --lobby-port "$lp" --log "$LLOG" > "$OUT/lobby.out" 2>&1 &
      echo $! > "$OUT/lobby.pid"; wait ) 2>/dev/null &
    lsub=$!
    n=0; while [ $n -lt 50 ] && [ ! -s "$OUT/lobby.pid" ]; do sleep 0.1; n=$((n + 1)); done
    lpid=$(cat "$OUT/lobby.pid" 2>/dev/null)
    echo "  rematchcrash: cae-lobby auth $ap lobby $lp, data $DATA, output $OUT"
    crashst=
    for part in 1 2 3; do
        # the lobby takes one client per session: wait for its next "Waiting for connection"
        n=0; while [ $n -lt 300 ] && [ "$(grep -c "Waiting for connection (127.0.0.1:$ap)" "$LLOG" 2>/dev/null)" -lt $part ]; do
            sleep 0.1; n=$((n + 1)); done
        script=$HERE/rematchcrash_$part.txt; LOG=$OUT/client$part.log
        ( cd "$NATIVE" && CA_GAME_DIR="$DATA" CA_AUTOTEST_OUT="$OUT" CA_NO_ALERTS=1 \
            exec "$BIN" -rez Engine.REZ -rez Game -offscreen -autotest "$script" > "$LOG" 2>&1 ) &
        cpid=$!
        ( n=0; while [ $n -lt "$LIMIT" ]; do sleep 1; kill -0 $cpid 2>/dev/null || exit 0; n=$((n + 1)); done
          echo "e2e: watchdog: killing the client after $LIMIT s" >> "$LOG"; kill -KILL $cpid 2>/dev/null ) &
        wpid=$!
        kpid=
        if [ $part = 2 ]; then
            ( while kill -0 $cpid 2>/dev/null; do
                  grep -q '^autotest: e2e-crash-client' "$LOG" 2>/dev/null && { kill -KILL $cpid; exit 0; }
                  sleep 0.2
              done ) &
            kpid=$!
        fi
        wait $cpid; ST=$?
        [ -n "$kpid" ] && wait $kpid 2>/dev/null
        wait $wpid 2>/dev/null
        grep -q '^e2e: watchdog' "$LOG" && ST=watchdog
        grep -E '^autotest: (screen |state GS_PLAYING|FAIL|PASS|rematchcrash|e2e-crash)' "$LOG" | sed "s/^/    $part: /"
        if [ $part = 2 ]; then
            grep -q '^autotest: e2e-crash-client' "$LOG" && [ "$ST" = 137 ] ||
                { fail rematchcrash "part 2: not killed in the match (exit $ST, $LOG)"; crashst=1; break; }
        else
            clientok rematchcrash || { crashst=1; break; }
        fi
    done
    kill $lpid 2>/dev/null; wait $lsub 2>/dev/null
    [ -z "$crashst" ] || return
    if grep -q 'CL_SINGLE_PLAY_START while a single play game runs' "$LLOG"; then
        fail rematchcrash "lobby: $(grep -m1 'CL_SINGLE_PLAY_START while a single play game runs' "$LLOG")"; return
    fi
    m=$(inorder "$LLOG" 'CL_SINGLE_PLAY_START mode=22 ' 'Disconnected' 'Session ended' \
        'CL_SINGLE_PLAY_START mode=22 ' 'Disconnected' 'Session ended' 'CL_SINGLE_PLAY_START mode=22 ') ||
        { fail rematchcrash "lobby log: $m"; return; }
    for part in 1 2 3; do
        m=$(inorder "$OUT/client$part.log" "^autotest: rematchcrash: part $part match start" '^autotest: state GS_PLAYING' \
            'FFA DMSTAT : OBJECTSTART -> OBJECTPLAY') || { fail rematchcrash "client log $part: $m"; return; }
    done
    pass rematchcrash
}

# rematchidle (only when named): Fireteam with no input in the match until CCBAPlayerMgr's idle
# kick (300 s: ForceDisconnect + CL_GAMEROOM_RETURN, no CL_SINGLE_PLAY_END). The lobby ends the
# game there (RoomReturn), the client is back in the waiting room and the next start is accepted.
case_rematchidle() {
    lim=$LIMIT
    [ -n "${CA_E2E_LIMIT:-}" ] || LIMIT=2400
    runcase rematchidle
    LIMIT=$lim
    clientok rematchidle || return
    if grep -q 'CL_SINGLE_PLAY_START while a single play game runs' "$LLOG"; then
        fail rematchidle "lobby: $(grep -m1 'CL_SINGLE_PLAY_START while a single play game runs' "$LLOG")"; return
    fi
    m=$(inorder "$LLOG" 'CL_SINGLE_PLAY_START mode=18 ' ': CL_GAMEROOM_RETURN' 'CL_GAMEROOM_RETURN code=0: single play game .* ended' \
        'CL_SINGLE_PLAY_START mode=18 ') || { fail rematchidle "lobby log: $m"; return; }
    m=$(inorder "$LOG" '^autotest: rematch: match 1 idle' 'Disconnect\(\) reason' '^autotest: screen ScreenResult' \
        '^autotest: screen ScreenWaitingRoom' '^autotest: rematch: match 2 start' 'COOP STATE : GAMESTART' '^autotest: state GS_PLAYING') ||
        { fail rematchidle "client log: $m"; return; }
    pass rematchidle
}

case_rematch() { case_rematchtag; case_rematchoma; case_rematchbdm; case_rematchft; case_rematchcrash; case_rematchidle; }

# fonts / fontshd (development, only when named; FONTS package): the screens with UI text (login,
# server list, Game Lobby, shop catalogue, create room, waiting room, Cabin Fever HUD, scoreboard,
# chat) as screenshots, at 1280x800 windowed (fonts_tour.txt) and at 1728x1117 full screen
# (fontshd_tour.txt, then fontshd2_login.txt: the HD login screen on the next start). Every font the
# game creates is logged (LTMAC_GDI_TRACE=1: requested LOGFONT -> face, ppem, metrics, bi-level or
# grey) and summed up in gdi_fonts.txt next to client.log.
fontsummary() {
    grep -a '^gdi: ' "$LOG" | sed 's/ at 0x[0-9a-f]*//' | sort | uniq -c | sort -k2 > "$OUT/gdi_fonts.txt"
    echo "    $(grep -c 'CreateFont' "$OUT/gdi_fonts.txt") distinct fonts ($OUT/gdi_fonts.txt)"
}
case_fonts() {
    LTMAC_GDI_TRACE=${LTMAC_GDI_TRACE:-1}; export LTMAC_GDI_TRACE
    runcase fonts
    unset LTMAC_GDI_TRACE
    fontsummary
    clientok fonts || return
    for p in login lobby shop waiting_room hud scoreboard chat; do
        [ -s "$OUT/fonts_$p.png" ] || { fail fonts "no screenshot fonts_$p.png"; return; }
    done
    pass fonts
}
case_fontshd() {
    LTMAC_GDI_TRACE=${LTMAC_GDI_TRACE:-1}; export LTMAC_GDI_TRACE
    runcase fontshd
    fontsummary
    clientok fontshd || { unset LTMAC_GDI_TRACE; return; }
    KEEP_DATA=1 runcase fontshd2
    fontsummary
    unset LTMAC_GDI_TRACE
    clientok fontshd2 || return
    for p in fontshd/fontshd_lobby fontshd/fontshd_shop fontshd/fontshd_hud fontshd/fontshd_scoreboard fontshd/fontshd_chat fontshd2/fontshd_login; do
        [ -s "$OUTROOT/$p.png" ] || { fail fontshd "no screenshot $p.png"; return; }
    done
    grep -Eq 'expect-mode line [0-9]+: render mode 1728x1117, windowed 0' "$LOG" || { fail fontshd "second start not at 1728x1117 full screen ($LOG)"; return; }
    pass fontshd
}

# case names: m1..m6 (a bare 1..6 means the same), drop, mouse, display, itemdrop, fireteam, ftendn, ftend
# (the last four, and ftfail, only when named: fireteam runs nine maps, ftendn / ftend play whole
# missions, ftfail is NEMEXIS Labs' lost ending); an
# unknown name stops the run before anything starts (exit 2), so a typo never reports a pass
CASES=
for c in ${*:-m1 m2 m3 m4 m5 m6 drop mouse display}; do
    case $c in [1-9]) c=m$c ;; esac
    type "case_$c" > /dev/null 2>&1 || { echo "e2e: unknown case '$c' (cases: m1 m2 m3 m4 m5 m6 drop mouse display perf perfhd perfoma perfhdoma script itemdrop fireteam ftendn ftend ftfail nadetoggle nadebind botspeed parkourbattery postfx perfwave speed)"; exit 2; }
    CASES="${CASES:+$CASES }$c"
done
for c in $CASES; do "case_$c"; done
if [ $FAILS -eq 0 ]; then echo "E2E PASSED ($CASES)"; else echo "E2E: $FAILS failure(s) (output in $OUTROOT)"; fi
exit $FAILS
