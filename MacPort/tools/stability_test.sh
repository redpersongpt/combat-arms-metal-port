#!/bin/bash
# Launch the client N times with a given Wine build and report how each run ended:
# crash / renderer error / still alive after the timeout.
# usage: stability_test.sh "/path/Wine X.app" PREFIX_DIR [runs] [seconds]
HERE="$(cd "$(dirname "$0")/.." && pwd)"
export WINE_APP="$1" WINEPREFIX="$2"
RUNS="${3:-3}" SECS="${4:-40}"
W="$WINE_APP/Contents/Resources/wine/bin"
LOGDIR="${TMPDIR:-/tmp}/ca-stability"; mkdir -p "$LOGDIR"
WINS="$HERE/tools/list_wine_windows.swift"
if [ ! -f "$WINEPREFIX/system.reg" ]; then
    WINEDEBUG=-all "$W/wineboot" --init >/dev/null 2>&1
    WINEDEBUG=-all "$W/wine" reg add 'HKCU\Software\Wine\Mac Driver' /v RetinaMode /t REG_SZ /d n /f >/dev/null 2>&1
    WINEDEBUG=-all "$W/wine" reg add 'HKCU\Software\Wine\WineDbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f >/dev/null 2>&1
    "$W/wineserver" -w
fi
for i in $(seq 1 "$RUNS"); do
    "$W/wineserver" -k 2>/dev/null
    log="$LOGDIR/run$i.log"
    (WINEDEBUG="${WINEDEBUG:-err+all,+debugstr}" "$HERE/dev_run.sh" >"$log" 2>&1; echo "== EXIT" >>"$log") &
    result="alive ${SECS}s"
    for t in $(seq 1 $((SECS / 2))); do
        perl -e 'select(undef,undef,undef,2)'
        if grep -q 'reset the renderer' "$log"; then result="renderer error 484 (${t}x2s)"; break; fi
        if grep -qE 'Unhandled|unable to dispatch' "$log"; then result="CRASH (${t}x2s): $(grep -m1 -oE 'Unhandled[^(]*|unable to dispatch' "$log")"; break; fi
        if grep -q '== EXIT' "$log"; then result="exited (${t}x2s)"; break; fi
    done
    echo "run $i: $result"
    pkill -f 'Engine.exe' 2>/dev/null; "$W/wineserver" -k 2>/dev/null
done
