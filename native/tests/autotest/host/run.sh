#!/bin/sh
# tests/autotest/host/run.sh - acceptance checks of the native client host (WP-HOST, PLAN_1TO1.md 2.3).
#
#   CA_GAME_DIR=<an APFS clone of MacPort/Client> sh tests/autotest/host/run.sh [case...]
#
# Runs build/bin/CombatArms (CA_CLIENT_BIN overrides) against throw-away data roots made of symbolic
# links into $CA_GAME_DIR, so CombatArms.cfg / Connect.cfg variants never touch the game data. Most
# cases run the host's no-shell development mode (an empty CA_MODULE_DIR); badshell, noshellenv and
# poolsshell load modules (a broken CShell.dylib / the real one from build/game). Each case prints
# "PASS <case>", "SKIP <case>: <reason>" or "FAIL <case>: <reason>"; the exit code is the number of
# failures.
# Cases (default list): smoke fail cfgwins cmdline default launcher whitelist redact instance nomutex
#   rlimit sigpipe sigterm log logauto logshare badshell noshellenv pools poolswin poolsshell
# Run explicitly: boot (real CShell up to SCREEN_ID_MAIN; needs B3/B4).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
NATIVE=$(cd "$HERE/../../.." && pwd)
BIN=${CA_CLIENT_BIN:-$NATIVE/build/bin/CombatArms}
GAME=${CA_GAME_DIR:-}
if [ -z "$GAME" ] || [ ! -d "$GAME/Game" ]; then
    echo "run.sh: set CA_GAME_DIR to a copy of the game data (MacPort/Client clone)"; exit 2
fi
case "$GAME" in */MacPort/Client|*/MacPort/Client/) echo "run.sh: use a clone, not MacPort/Client itself"; exit 2;; esac
[ -x "$BIN" ] || { echo "run.sh: $BIN not built (make ENGINE_RENDERER=d3d client)"; exit 2; }

TMP=$(mktemp -d "${TMPDIR:-/tmp}/ca-host-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/emptymod" "$TMP/out"
export CA_MODULE_DIR="$TMP/emptymod" CA_NO_ALERTS=1 CA_AUTOTEST_OUT="$TMP/out"
unset CA_LOG_FILE CA_GAME_ROOT 2>/dev/null || true
FAILS=0

# mkroot NAME [keep-cfg]: a data root of links into $GAME without CombatArms.cfg / Connect.cfg
mkroot() {
    r="$TMP/root-$1"; mkdir -p "$r"
    for f in "$GAME"/* ; do
        b=$(basename "$f")
        case "$b" in CombatArms.cfg|Connect.cfg|connect.cfg) continue;; esac
        ln -s "$f" "$r/$b"
    done
    if [ "${2:-}" = keep-cfg ]; then cp "$GAME/CombatArms.cfg" "$r/" 2>/dev/null; fi
    echo "$r"
}

pass() { echo "PASS $1"; }
fail() { echo "FAIL $1: $2"; FAILS=$((FAILS + 1)); }
skip() { echo "SKIP $1: $2"; }
# a window server session (Aqua): visible windows can be created
gui() { [ "$(launchctl managername 2>/dev/null)" = Aqua ]; }

# client ROOT LOG ARGS... : runs offscreen in the foreground, returns its exit status
client() {
    root=$1; log=$2; shift 2
    CA_GAME_DIR="$root" "$BIN" -offscreen "$@" > "$log" 2>&1
}

want() { grep -q -- "$2" "$1"; }

case_smoke() {
    r=$(mkroot smoke keep-cfg); l="$TMP/smoke.log"
    client "$r" "$l" -rez Engine.REZ -rez Game -autotest "$HERE/smoke.txt"; st=$?
    if [ $st -ne 0 ]; then fail smoke "exit $st ($l)"; return; fi
    [ -s "$TMP/out/smoke.png" ] && [ -s "$TMP/out/smoke300.png" ] || { fail smoke "no screenshot"; return; }
    want "$l" "^autotest: screenshot frame 300 -> " || { fail smoke "screenshot 300 not taken at frame 300"; return; }
    d1=$(sips -g pixelWidth -g pixelHeight "$TMP/out/smoke.png" | tail -2 | tr -s ' \n' ' ')
    d2=$(sips -g pixelWidth -g pixelHeight "$TMP/out/smoke300.png" | tail -2 | tr -s ' \n' ' ')
    [ -n "$d1" ] && [ "$d1" = "$d2" ] || { fail smoke "screenshot sizes '$d1' / '$d2'"; return; }
    want "$l" "autotest: PASS" || { fail smoke "no PASS line"; return; }
    pass smoke
}

case_fail() {
    r=$(mkroot fail); l="$TMP/fail.log"
    client "$r" "$l" -rez Engine.REZ -rez Game -autotest "$HERE/fail.txt"; st=$?
    [ $st -eq 101 ] && want "$l" "autotest: FAIL line 3" && pass fail || fail fail "exit $st, expected 101"
}

endpoint() { sed -n 's/^CombatArms: auth endpoint \([^ ]*\) .*/\1/p' "$1" | head -1; }

case_cfgwins() {
    r=$(mkroot cfgwins)
    printf '[Connection]\r\nAuthIP=127.0.0.1\r\nAuthPort=10002\r\n' > "$r/CombatArms.cfg"
    l="$TMP/cfgwins.log"
    client "$r" "$l" -rez Engine.REZ -rez Game -authip 1.2.3.4 -authport 999 -quitafter 3
    e=$(endpoint "$l"); [ "$e" = "127.0.0.1:10002" ] && pass cfgwins || fail cfgwins "endpoint '$e'"
}

case_cmdline() {
    r=$(mkroot cmdline); l="$TMP/cmdline.log"
    client "$r" "$l" -rez Engine.REZ -rez Game -authip 1.2.3.4 --authport=999 -quitafter 3
    e=$(endpoint "$l"); [ "$e" = "1.2.3.4:999" ] && pass cmdline || fail cmdline "endpoint '$e'"
}

case_default() {
    r=$(mkroot default); l="$TMP/default.log"
    client "$r" "$l" -rez Engine.REZ -rez Game -quitafter 3
    e=$(endpoint "$l"); [ "$e" = "26.78.14.104:10002" ] && pass default || fail default "endpoint '$e'"
}

case_launcher() {
    r=$(mkroot launcher keep-cfg); l="$TMP/launcher.log"
    # no Engine.exe argument at all (Finder): the launcher's command line; -quitafter is native-only
    client "$r" "$l" -quitafter 3; st=$?
    want "$l" "^CombatArms: command line (6 arguments): -windowtitle CombatArms -rez Engine.REZ -rez Game$" && [ $st -eq 0 ] &&
        pass launcher || fail launcher "exit $st / command line: $(grep '^CombatArms: command line' "$l")"
}

# -cmdfile, MSDN quoting (one argument with two spaces) and the white list (+cvar / unknown -switch
# dropped, their values kept, as in Engine.exe); the diagnostic line quotes arguments with white space
case_whitelist() {
    r=$(mkroot whitelist); l="$TMP/whitelist.log"
    printf -- '-windowtitle "Combat  Arms" +windowed 1 -bogus x' > "$TMP/args.txt"
    client "$r" "$l" -cmdfile "$TMP/args.txt" -rez Engine.REZ -rez Game -quitafter 3
    want "$l" '^CombatArms: command line (8 arguments): -windowtitle "Combat  Arms" 1 x -rez Engine.REZ -rez Game$' &&
        pass whitelist || fail whitelist "$(grep '^CombatArms: command line' "$l")"
}

# the login values never reach the output (or a log file)
case_redact() {
    r=$(mkroot redact); l="$TMP/redact.log"
    client "$r" "$l" -rez Engine.REZ -rez Game -UserId u1zz -Password p4zz -passport t1zz --npp t2zz -SessionID s7zz \
        -quitafter 3; st=$?
    if grep -q -E 'u1zz|p4zz|t1zz|t2zz|s7zz' "$l"; then fail redact "secret in the output: $(grep -E 'u1zz|p4zz|t1zz|t2zz|s7zz' "$l" | head -1)"
    elif [ $st -eq 0 ] && want "$l" '^CombatArms: command line (13 arguments): -rez Engine.REZ -rez Game -UserId <hidden> -Password <hidden> -passport <hidden> <hidden> -SessionID <hidden>$'
    then pass redact
    else fail redact "exit $st: $(grep '^CombatArms: command line' "$l")"; fi
}

# a client running in the background until it has taken the lock
bgclient() {
    root=$1; log=$2; shift 2
    CA_GAME_DIR="$root" "$BIN" -offscreen "$@" > "$log" 2>&1 &
    BGPID=$!
    n=0; while [ $n -lt 300 ] && ! grep -q '^CombatArms: CShell not found' "$log" 2>/dev/null; do sleep 0.1; n=$((n + 1)); done
}

case_instance() {
    r=$(mkroot instance)
    bgclient "$r" "$TMP/instance-a.log" -rez Engine.REZ -rez Game -quitafter 600
    client "$r" "$TMP/instance-b.log" -rez Engine.REZ -rez Game -quitafter 3; st=$?
    wait $BGPID; sta=$?
    if [ $st -eq 255 ] && want "$TMP/instance-b.log" "apenas uma inst" && [ $sta -eq 0 ]; then pass instance
    else fail instance "second client exit $st, first $sta"; fi
}

case_nomutex() {
    r=$(mkroot nomutex)
    printf '[MutexSetup]\r\nMutexEnable=0\r\n' > "$r/connect.cfg"
    bgclient "$r" "$TMP/nomutex-a.log" -rez Engine.REZ -rez Game -quitafter 600
    client "$r" "$TMP/nomutex-b.log" -rez Engine.REZ -rez Game -quitafter 3; st=$?
    wait $BGPID; sta=$?
    [ $st -eq 0 ] && [ $sta -eq 0 ] && pass nomutex || fail nomutex "exit $st / $sta"
}

case_rlimit() {
    r=$(mkroot rlimit); l="$TMP/rlimit.log"
    ( ulimit -S -n 256 && CA_GAME_DIR="$r" "$BIN" -offscreen -rez Engine.REZ -rez Game -quitafter 3 > "$l" 2>&1 )
    want "$l" "^CombatArms: open file limit 10240 (was 256)" && pass rlimit || fail rlimit "$(grep 'open file limit' "$l")"
}

case_sigpipe() {
    r=$(mkroot sigpipe); l="$TMP/sigpipe.log"
    bgclient "$r" "$l" -rez Engine.REZ -rez Game -quitafter 600
    kill -PIPE $BGPID 2>/dev/null
    wait $BGPID; st=$?
    [ $st -eq 0 ] && want "$l" "closing the window" && pass sigpipe || fail sigpipe "exit $st after SIGPIPE"
}

case_sigterm() {
    r=$(mkroot sigterm); l="$TMP/sigterm.log"
    bgclient "$r" "$l" -rez Engine.REZ -rez Game -quitafter 100000
    kill -TERM $BGPID 2>/dev/null
    wait $BGPID; st=$?
    [ $st -eq 0 ] && want "$l" "SIGINT/SIGTERM - closing the window" && want "$l" "^CombatArms: exit 1" && pass sigterm ||
        fail sigterm "exit $st after SIGTERM"
}

case_log() {
    r=$(mkroot log); f="$TMP/client.log"
    CA_LOG_FILE="$f" CA_GAME_DIR="$r" "$BIN" -offscreen -rez Engine.REZ -rez Game -quitafter 3 > /dev/null 2>&1; st=$?
    m=$(stat -f %Lp "$f" 2>/dev/null)
    [ $st -eq 0 ] && [ "$m" = 600 ] && want "$f" "^CombatArms: native macOS client" && want "$f" "^CombatArms: exit 1" &&
        pass log || fail log "exit $st, mode $m, log $(wc -l < "$f" 2>/dev/null) lines"
}

# Finder-like start: stdout to /dev/null -> $HOME/Library/Logs/Combat Arms/client.log (0600)
case_logauto() {
    r=$(mkroot logauto); h="$TMP/home-auto"; mkdir -p "$h"; d="$h/Library/Logs/Combat Arms"
    HOME="$h" CA_GAME_DIR="$r" "$BIN" -offscreen -rez Engine.REZ -rez Game -quitafter 3 > /dev/null 2>&1; st=$?
    m=$(stat -f %Lp "$d/client.log" 2>/dev/null)
    [ $st -eq 0 ] && [ "$m" = 600 ] && want "$d/client.log" "^CombatArms: output -> $d/client.log (pid" &&
        want "$d/client.log" "^CombatArms: exit 1" && pass logauto || fail logauto "exit $st, mode '$m'"
}

# A runs with the auto log; B (same data root) ends at the single-instance lock: its lines are appended
# to A's log, which is neither rotated nor truncated. C, after A, rotates A's log to client.prev.log.
case_logshare() {
    r=$(mkroot logshare); h="$TMP/home-share"; mkdir -p "$h"; d="$h/Library/Logs/Combat Arms"
    HOME="$h" CA_GAME_DIR="$r" "$BIN" -offscreen -rez Engine.REZ -rez Game -quitafter 600 > /dev/null 2>&1 &
    a=$!
    n=0; while [ $n -lt 300 ] && ! grep -q '^CombatArms: CShell not found' "$d/client.log" 2>/dev/null; do sleep 0.1; n=$((n + 1)); done
    HOME="$h" CA_GAME_DIR="$r" "$BIN" -offscreen -rez Engine.REZ -rez Game -quitafter 3 > /dev/null 2>&1; stb=$?
    wait $a; sta=$?
    ok=1
    want "$d/client.log" "^CombatArms: output -> $d/client.log (pid $a)$" || ok=0
    want "$d/client.log" "(appended: another client writes to it)" || ok=0
    want "$d/client.log" "apenas uma inst" || ok=0
    [ -e "$d/client.prev.log" ] && ok=0
    tail -1 "$d/client.log" | grep -q "^CombatArms: exit 1" || ok=0   # A wrote on after B
    HOME="$h" CA_GAME_DIR="$r" "$BIN" -offscreen -rez Engine.REZ -rez Game -quitafter 3 > /dev/null 2>&1; stc=$?
    want "$d/client.prev.log" "(pid $a)$" || ok=0
    want "$d/client.log" "(pid $a)$" && ok=0
    want "$d/client.log" "^CombatArms: exit 1" || ok=0
    [ $ok -eq 1 ] && [ $sta -eq 0 ] && [ $stb -eq 255 ] && [ $stc -eq 0 ] && pass logshare ||
        fail logshare "exit A $sta B $stb C $stc, ok=$ok (log: $(wc -l < "$d/client.log") lines)"
}

# a CShell.dylib that is there but does not load: Engine.exe's path (exit message, shutdown), not the
# no-shell development mode. The exit message is Engine.exe's (WP-SERVER, dsys_interface.cpp):
# dsi_SetupMessage finds no string for LT_MISSINGSHELLDLL (ltmsg.dll is not loaded and Engine.exe's
# STRINGTABLE has none of the error IDs), so the message box under the "<caption> closing..." title
# says "<invalid resource DLL>"; the native client names the code on stderr. The line "is there but
# could not be loaded" only exists in a development build (Final builds have no no-shell mode).
case_badshell() {
    r=$(mkroot badshell); l="$TMP/badshell.log"; mkdir -p "$TMP/badmod"
    printf 'not a Mach-O image' > "$TMP/badmod/CShell.dylib"
    CA_MODULE_DIR="$TMP/badmod" client "$r" "$l" -rez Engine.REZ -rez Game -quitafter 30; st=$?
    if [ $st -eq 0 ] && want "$l" "LTLibraryLoader: can't load .*/badmod/CShell.dylib" &&
        want "$l" "^CombatArms: CClientMgr::Init failed (29)" &&
        want "$l" "LithTech error 29 (Missing client shell module)" && want "$l" "closing...: <invalid resource DLL>$" &&
        ! want "$l" "running without the client shell"
    then pass badshell; else fail badshell "exit $st: $(grep -E '^CombatArms: (CShell|CClientMgr)|closing\.\.\.' "$l" | head -3 | tr '\n' ' ')"; fi
}

# CA_NO_SHELL=1: the development mode on request, with the real CShell.dylib present
case_noshellenv() {
    r=$(mkroot noshellenv); l="$TMP/noshellenv.log"
    CA_NO_SHELL=1 CA_MODULE_DIR="$NATIVE/build/game" client "$r" "$l" -rez Engine.REZ -rez Game -quitafter 3; st=$?
    [ $st -eq 0 ] && want "$l" "^CombatArms: CShell skipped (CA_NO_SHELL=1)" && pass noshellenv || fail noshellenv "exit $st"
}

# R4: OBJC_DEBUG_MISSING_POOLS=YES, "MISSING POOLS" lines of the main thread - the engine's own loops
# (movie, loading, splash, main loop, start-up and shutdown). Lines of other threads are counted and
# shown, not failed: with a CAMetalLayer, QuartzCore / FramePacing (layer_presented callbacks,
# FPCAMetalLayerState) and AppIntents autorelease on their own GCD queues without a pool (macOS 27;
# WP-RENDER's ca_engine_window --window shows the same lines), which no host pool can reach.
mainpools() { mt=$(sed -n 's/^CombatArms: main thread \(0x[0-9a-f]*\)$/\1/p' "$1" | head -1)
    [ -n "$mt" ] && grep -c "MISSING POOLS: ($mt)" "$1"; }
otherpools() { echo $(( $(grep -c 'MISSING POOLS' "$1") - ${2:-0} )); }

case_pools() {
    r=$(mkroot pools); l="$TMP/pools.log"
    OBJC_DEBUG_MISSING_POOLS=YES CA_GAME_DIR="$r" "$BIN" -offscreen -rez Engine.REZ -rez Game -quitafter 2000 > "$l" 2>&1
    st=$?; n=$(grep -c 'MISSING POOLS' "$l")
    [ $st -eq 0 ] && [ "$n" -eq 0 ] && want "$l" "^CombatArms: 2000 frames in" && pass pools ||
        fail pools "exit $st, $n 'MISSING POOLS' lines"
}

# the same with a visible window (NSApplication, NSWindow, CAMetalLayer, Cocoa events): 2000 frames
case_poolswin() {
    gui || { skip poolswin "no window server session"; return; }
    r=$(mkroot poolswin); l="$TMP/poolswin.log"
    OBJC_DEBUG_MISSING_POOLS=YES CA_GAME_DIR="$r" "$BIN" -rez Engine.REZ -rez Game -quitafter 2000 > "$l" 2>&1
    st=$?; n=$(mainpools "$l"); o=$(otherpools "$l" "${n:-0}")
    [ $st -eq 0 ] && [ "$n" = 0 ] && want "$l" "^CombatArms: 2000 frames in" &&
        { pass poolswin; echo "  (main thread 0 lines; $o lines of system worker threads)"; } ||
        fail poolswin "exit $st, main thread '$n' 'MISSING POOLS' lines ($o on other threads)"
}

# the real CShell.dylib: RenderMovie, the loading screen, InitializeResources, its fade-out,
# PostInitializeResources and - once InitializeResources succeeds (B3/B4) - RenderSplash and 2000
# main-loop frames. Offscreen until B13 is fixed (a visible window's crash at shutdown would open
# the crash reporter). Until then the run ends with RESINIT_FAIL (exit value 4) and the B13 SIGSEGV
# in CInterfaceMgr::Term; that known state is accepted, the pools are checked either way.
case_poolsshell() {
    r=$(mkroot poolsshell keep-cfg); l="$TMP/poolsshell.log"
    OBJC_DEBUG_MISSING_POOLS=YES CA_MODULE_DIR="$NATIVE/build/game" client "$r" "$l" -rez Engine.REZ -rez Game -quitafter 2000
    st=$?; n=$(mainpools "$l"); o=$(otherpools "$l" "${n:-0}")
    if ! want "$l" "LithTech initialized"; then fail poolsshell "exit $st: CShell did not start"; return; fi
    if want "$l" "^CombatArms: leaving the main loop (exit value 4)"; then
        [ "$n" = 0 ] && { pass poolsshell; echo "  (main thread 0 lines, other threads $o; known state: InitializeResources fails (B3/B4), exit $st (B13); splash and main loop not reached)"; } ||
            fail poolsshell "main thread '$n' 'MISSING POOLS' lines through the loading phase"
        return
    fi
    [ $st -eq 0 ] && [ "$n" = 0 ] && want "$l" "^CombatArms: 2000 frames in" && pass poolsshell ||
        fail poolsshell "exit $st, main thread '$n' 'MISSING POOLS' lines ($o on other threads)"
}

# boot (not in the default list): the real CShell.dylib up to SCREEN_ID_MAIN (B5); needs the K1 /
# B3 / B4 fixes so that InitializeResources succeeds
case_boot() {
    r=$(mkroot boot keep-cfg); l="$TMP/boot.log"
    CA_MODULE_DIR="$NATIVE/build/game" client "$r" "$l" -rez Engine.REZ -rez Game -autotest "$HERE/boot.txt"; st=$?
    [ $st -eq 0 ] && [ -s "$TMP/out/boot_main.png" ] && pass boot ||
        fail boot "exit $st: $(grep -E 'autotest: FAIL|ERROR' "$l" | head -2 | tr '\n' ' ')"
}

CASES=${*:-smoke fail cfgwins cmdline default launcher whitelist redact instance nomutex rlimit sigpipe sigterm log logauto logshare badshell noshellenv pools poolswin poolsshell}
for c in $CASES; do "case_$c"; done
if [ $FAILS -eq 0 ]; then echo "HOST TEST PASSED"; else echo "HOST TEST: $FAILS failure(s) (logs in $TMP are removed; rerun one case to inspect)"; fi
exit $FAILS
