#!/bin/bash
# Drive the running game inside the app's Wine prefix (works with the Mac screen locked).
#   session.sh start             launch CombatArms.app, wait for the login screen
#   session.sh login [NAME]      log in as admin and create character NAME (default MacSoldier)
#   session.sh do <script-file>  run a mkinput script (see mkinput.py)
#   session.sh snap [out.jpg]    take an in-game screenshot, copy it to out.jpg
set -u
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
APP="$HERE/dist/CombatArms.app"
export WINEPREFIX="$HOME/Library/Application Support/CombatArms/prefix"
WINE="$APP/Contents/Resources/wine/bin/wine"
G="$WINEPREFIX/drive_c/CombatArms"
L="$HOME/Library/Application Support/CombatArms/logs"

run() {  # run mkinput script text from stdin
    local tmp; tmp=$(mktemp)
    cat >"$tmp"
    python3 "$HERE/tools/winput/mkinput.py" "$tmp" "$G/winput.exe" >/dev/null && WINEDEBUG=-all "$WINE" 'C:\CombatArms\winput.exe' >/dev/null 2>&1
    rm -f "$tmp"
}

wait_lobby_log() {  # wait_lobby_log PATTERN SECONDS
    for _ in $(seq 1 "$2"); do grep -q "$1" "$L/lobby.log" 2>/dev/null && return 0; sleep 1; done
    return 1
}

case "${1:-}" in
start)
    pkill -f cae-lobby; "$APP/Contents/Resources/wine/bin/wineserver" -k 2>/dev/null; sleep 1
    : >"$L/lobby.log"
    ("$APP/Contents/MacOS/CombatArms" &)
    wait_lobby_log CA_CRCCHECK 300 && sleep 3 && echo "login screen ready" || { echo "timeout"; exit 1; }
    ;;
login)
    name="${2:-MacSoldier}"
    printf 'window CombatArms\nfocus\nsleep 800\nkey RETURN\n' | run
    wait_lobby_log 'authenticated' 30 || { echo "login failed"; exit 1; }
    sleep 5
    # character creation: name field, Check, Create (1280x800 client coords)
    printf 'window CombatArms\nfocus\nsleep 300\nmclick 1110 216\nsleep 300\nsendtext %s\nsleep 500\nclick 1010 252\nsleep 1500\nclick 960 690\n' "$name" | run
    wait_lobby_log 'CL_CHAR_CASH' 40 && sleep 3 && echo "in lobby" || { echo "no lobby"; exit 1; }
    ;;
do)
    run <"$2"
    ;;
snap)
    before=$(ls -t "$G"/Combat-Arms_*.jpg 2>/dev/null | head -1)
    printf 'window CombatArms\nsnap\n' | run
    sleep 2
    after=$(ls -t "$G"/Combat-Arms_*.jpg 2>/dev/null | head -1)
    [ "$after" != "$before" ] || { echo "no new screenshot"; exit 1; }
    [ -n "${2:-}" ] && cp "$after" "$2"
    echo "$after"
    ;;
*)
    sed -n '2,6p' "$0"; exit 2 ;;
esac
