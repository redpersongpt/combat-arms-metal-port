#!/bin/bash
# Combat Arms macOS launcher: starts the native lobby emulator and runs the
# Windows client through the bundled (patched) Wine.
#
# Layout inside CombatArms.app/Contents/Resources:
#   wine/       Gcenx wine-devel build, wow64cpu.dll patched for Rosetta
#   game/       Client files (Engine.exe, DLLs, Profiles/, Game/*.rez)
#   cae-lobby/  Native arm64 auth/lobby emulator + shop data
#
# Writable state lives in ~/Library/Application Support/CombatArms:
#   prefix/                     Wine prefix (C: drive)
#   prefix/drive_c/CombatArms   Game working dir: small files copied, Game/ symlinked
#   logs/                       Wine and lobby output of each launch

set -u

APP="$(cd "$(dirname "$0")/../.." && pwd)"
RES="$APP/Contents/Resources"
GAME_SRC="$RES/game"
SUPPORT="$HOME/Library/Application Support/CombatArms"
LOGDIR="$SUPPORT/logs"
AUTH_PORT=10002
RESOLUTION="${CA_RESOLUTION:-1280x800}"

export WINEPREFIX="$SUPPORT/prefix"
export PATH="$RES/wine/bin:$PATH"
export WINEDEBUG="${WINEDEBUG:--all,err+module}"
# No Mono/Gecko install prompts; prefer the bundled native d3dx9_43.
export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:-mscoree,mshtml=;d3dx9_43=n,b}"

mkdir -p "$LOGDIR"
LOG="$LOGDIR/launch-$(date +%Y%m%d-%H%M%S).log"
exec >>"$LOG" 2>&1
echo "== Combat Arms launch $(date) from $APP"

notify() {
    /usr/bin/osascript -e "display notification \"$1\" with title \"Combat Arms\"" >/dev/null 2>&1 || true
}

fail() {
    /usr/bin/osascript -e "display alert \"Combat Arms\" message \"$1\n\nLog: $LOG\" as critical" >/dev/null 2>&1 || true
    exit 1
}

if ! /usr/bin/arch -x86_64 /usr/bin/true 2>/dev/null; then
    /usr/sbin/softwareupdate --install-rosetta --agree-to-license || fail "Rosetta 2 gerekli fakat kurulamadı."
fi

# First run: create the Wine prefix.
if [ ! -f "$WINEPREFIX/system.reg" ]; then
    notify "İlk açılış hazırlanıyor (1-2 dk)..."
    wineboot --init || fail "Wine prefix oluşturulamadı."
    # Retina scaling off for a 1:1 game window.
    wine reg add 'HKCU\Software\Wine\Mac Driver' /v RetinaMode /t REG_SZ /d n /f
    # No crash dialog: crashes go to the launch log instead.
    wine reg add 'HKCU\Software\Wine\WineDbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f
    wineserver -w
fi
# Virtual desktop: gives the engine a standard display-mode list and is more stable
# under new-WoW64 + Rosetta than drawing straight onto the Mac display.
wine reg add 'HKCU\Software\Wine\Explorer' /v Desktop /t REG_SZ /d Default /f >/dev/null
wine reg add 'HKCU\Software\Wine\Explorer\Desktops' /v Default /t REG_SZ /d "$RESOLUTION" /f >/dev/null

# Game working dir: copy the small top-level files (the engine writes cfg/logs next to them),
# link the large read-only Game/ data tree back into the bundle.
GAME_DIR="$WINEPREFIX/drive_c/CombatArms"
mkdir -p "$GAME_DIR"
for f in "$GAME_SRC"/*; do
    name="$(basename "$f")"
    [ "$name" = "Game" ] && continue
    case "$name" in
        # User-editable: never overwrite an existing copy.
        *.cfg|Profiles) [ -e "$GAME_DIR/$name" ] || cp -cR "$f" "$GAME_DIR/$name" ;;
        *)              [ "$f" -nt "$GAME_DIR/$name" ] && cp -cR "$f" "$GAME_DIR/$name" ;;
    esac
done
ln -sfn "$GAME_SRC/Game" "$GAME_DIR/Game"

# Local auth + lobby server (native). Account: admin / admin.
LOBBY_PID=""
if [ -x "$RES/cae-lobby/cae-lobby" ] && ! /usr/sbin/lsof -nP -iTCP:$AUTH_PORT -sTCP:LISTEN >/dev/null 2>&1; then
    "$RES/cae-lobby/cae-lobby" --auth-port $AUTH_PORT --data "$RES/cae-lobby/data" \
        --log "$LOGDIR/lobby.log" >>"$LOGDIR/lobby.log" 2>&1 &
    LOBBY_PID=$!
    echo "== lobby pid $LOBBY_PID"
fi
cleanup() { [ -n "$LOBBY_PID" ] && kill "$LOBBY_PID" 2>/dev/null; }
trap cleanup EXIT

cd "$GAME_DIR" || fail "Oyun klasörü bulunamadı."
ARGS=(-windowtitle CombatArms -rez Engine.REZ -rez Game -authip 127.0.0.1 -authport $AUTH_PORT "$@")

# MacPort/tools/patch_wow64cpu.py fixes Rosetta's dropped 32/64-bit mode switches; keep a
# retry for any early wow64cpu fault that still slips through.
for attempt in 1 2 3 4 5; do
    echo "== wine Engine.exe ${ARGS[*]} (attempt $attempt)"
    mark=$(wc -l <"$LOG")
    started=$(date +%s)
    wine Engine.exe "${ARGS[@]}"
    status=$?
    echo "== exit $status"
    elapsed=$(( $(date +%s) - started ))
    if [ $elapsed -lt 60 ] && tail -n +"$mark" "$LOG" | grep -qE 'Unhandled page fault on read access to 0000[0-9A-F]{4} at address 7BF2|unable to dispatch exception'; then
        wineserver -k
        continue
    fi
    break
done
exit $status
