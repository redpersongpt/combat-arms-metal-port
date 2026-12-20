#!/bin/sh
# native/package/test_package.sh - acceptance test of the bundle and its data root (WP-DATA, K6).
#
#   sh package/test_package.sh [--data DIR] [--no-build] [--no-client]        (run from native/)
#
# Builds build/package/CombatArms.app from DIR (default $CA_GAME_DIR, else ../MacPort/Client; data
# is cloned, never written) and checks, with a scratch data root ($CA_DATA_ROOT) and no Wine import:
#   0. the bundle has no files of the build machine's players (Profiles/*.txt, <nick>_BlackList.txt,
#      <nick>_Data.dat), no non-Final Game/Etc files and no file names with a backslash;
#   1. the launcher prepares the data root: links into the bundle (Engine.REZ, Game/*.rez), real
#      writable Game/Etc, Profiles, Log, Jukebox, Screenshots, seeded files, .cfg copies, no
#      player.txt (the client creates it from the *_Default.prf);
#   2. a second launch keeps user files (autoexec.cfg), refreshes Profiles/*_Default.prf, removes
#      stale links of an old bundle;
#   3. after the app is moved, every link points into the new location;
#   4. first-launch import from a (fake) Wine install: the user's profile and Game/Etc files;
#   5. a relative $CA_DATA_ROOT comes back absolute; a root of 180 characters or more is replaced
#      by the private per-user fallback ($CA_SHARED_DIR/Combat Arms-<uid>), which fails cleanly
#      when it is too long as well;
#   6. the client started through the launcher (offscreen, no lobby, relative $CA_DATA_ROOT) runs
#      in the data root with the bundle's modules and writes only there, never into the bundle.
#      With ButeMgr host paths (B3, compiled in only with LTCOMPAT_FINAL_KEYS / K1) it writes
#      Game/Etc and Profiles and no file name contains a backslash; without them it must leave
#      Game/Etc and Profiles untouched (PLAN risk 2: the raw names cannot reach the real files).
set -eu
cd "$(dirname "$0")/.."      # native/
DATA="${CA_GAME_DIR:-../MacPort/Client}"
BUILD=1
CLIENT=1
while [ $# -gt 0 ]; do
    case "$1" in
        --data) DATA="$2"; shift 2;;
        --no-build) BUILD=0; shift;;
        --no-client) CLIENT=0; shift;;
        *) echo "usage: $0 [--data DIR] [--no-build] [--no-client]" >&2; exit 2;;
    esac
done

FAIL=0
check() {   # check NAME COMMAND...
    name="$1"; shift
    if "$@" >/dev/null 2>&1; then echo "CHECK $name OK"; else echo "CHECK $name FAILED"; FAIL=$((FAIL + 1)); fi
}
link_to() { [ -L "$1" ] && [ "$(readlink "$1")" = "$2" ] && [ -e "$1" ]; }
real_dir() { [ -d "$1" ] && [ ! -L "$1" ]; }
real_file() { [ -f "$1" ] && [ ! -L "$1" ]; }
no_backslash_names() { [ -z "$(find "$1" -name '*\\*' -print -quit)" ]; }

[ "$BUILD" = 1 ] && sh package/build_app.sh --data "$DATA" --no-lobby >/dev/null
OUT="$(cd build/package && pwd)"
APP="$OUT/CombatArms.app"
BDATA="$APP/Contents/Resources/Client"
[ -x "$APP/Contents/MacOS/CombatArms" ] || { echo "test_package: $APP missing" >&2; exit 1; }

TMP="$(mktemp -d "${TMPDIR:-/tmp}/ca-dataroot.XXXXXX")"
TMP_P="$(cd "$TMP" && pwd -P)"
ROOT="$TMP/Combat Arms"
export CA_DATA_ROOT="$ROOT" CA_IMPORT_DIR="" CA_LOG_FILE=""
unset CA_GAME_DIR CA_MODULE_DIR CA_BUNDLE_DATA CA_SHARED_DIR
LAUNCHER="$APP/Contents/MacOS/CombatArms"
launch() { "$LAUNCHER" "$@"; }
# (VAR=value before a shell function persists after it in POSIX sh: per-call variables use
#  "env VAR=value $LAUNCHER" instead of "VAR=value launch")
none_found() { [ -z "$(find "$@" -print -quit)" ]; }

# ---- 0. bundle contents ----
check bundle-no-player-profiles none_found "$BDATA/Profiles" -iname '*.txt'
check bundle-no-blacklists none_found "$BDATA" -iname '*_BlackList.txt'
check bundle-no-user-data none_found "$BDATA" -iname '*_Data.dat'
check bundle-no-nonfinal-etc none_found "$BDATA/Game" -ipath '*/Etc/*' \( -iname 'Test*.txt' -o -iname 'C_Price.txt' -o -iname 'C_PriceVersion.txt' \)
check bundle-no-backslash-names no_backslash_names "$BDATA"
check bundle-keeps-default-prf test -n "$(find "$BDATA/Profiles" -iname '*_Default.prf' -print -quit)"

# ---- 1. first launch ----
out=$(launch --prepare-only)
check prepare-prints-root test "$out" = "$ROOT"
check link-engine-rez link_to "$ROOT/Engine.REZ" "$BDATA/Engine.REZ"
check game-real-dir real_dir "$ROOT/Game"
check link-game-rez link_to "$ROOT/Game/ATTRIBUTES.rez" "$BDATA/Game/ATTRIBUTES.rez"
check etc-real-dir real_dir "$ROOT/Game/Etc"
for d in Profiles Log Jukebox Screenshots; do check "writable-$d" real_dir "$ROOT/$d"; done
for f in Connect.cfg CombatArms.cfg autoexec.cfg; do check "cfg-copy-$f" real_file "$ROOT/$f"; done
check connect-playalone grep -q 'PlayAlone *= *1' "$ROOT/Connect.cfg"
for f in "$BDATA"/Profiles/*; do check "seed-Profiles/$(basename "$f")" cmp "$f" "$ROOT/Profiles/$(basename "$f")"; done
for f in "$BDATA"/Game/Etc/*; do [ -e "$f" ] || continue; check "seed-Game/Etc/$(basename "$f")" cmp "$f" "$ROOT/Game/Etc/$(basename "$f")"; done
check no-player-profile none_found "$ROOT/Profiles" -iname 'player.txt'

# ---- 2. second launch: user files kept, defaults refreshed, stale links removed ----
echo '"ScreenWidth" "1024"' > "$ROOT/autoexec.cfg"
prf=$(cd "$BDATA/Profiles" && ls | grep -i '_Default.prf$' | head -1)
echo broken > "$ROOT/Profiles/$prf"
ln -s "/Old/CombatArms.app/Contents/Resources/Client/Gone.rez" "$ROOT/Gone.rez"
ln -s "/Old/CombatArms.app/Contents/Resources/Client/Game/Gone2.rez" "$ROOT/Game/Gone2.rez"
launch --prepare-only >/dev/null
check user-cfg-kept grep -q 1024 "$ROOT/autoexec.cfg"
check default-prf-refreshed cmp "$BDATA/Profiles/$prf" "$ROOT/Profiles/$prf"
check stale-link-removed test ! -L "$ROOT/Gone.rez"
check stale-game-link-removed test ! -L "$ROOT/Game/Gone2.rez"

# ---- 3. the app is moved ----
mkdir -p "$OUT/moved"
mv "$APP" "$OUT/moved/"
MAPP="$OUT/moved/CombatArms.app"
"$MAPP/Contents/MacOS/CombatArms" --prepare-only >/dev/null
check moved-link-engine-rez link_to "$ROOT/Engine.REZ" "$MAPP/Contents/Resources/Client/Engine.REZ"
check moved-link-game-rez link_to "$ROOT/Game/ATTRIBUTES.rez" "$MAPP/Contents/Resources/Client/Game/ATTRIBUTES.rez"
check moved-no-old-links test -z "$(find "$ROOT" -maxdepth 2 -type l -exec readlink {} \; | grep -F "$APP/" || true)"
mv "$MAPP" "$OUT/"
rmdir "$OUT/moved"
launch --prepare-only >/dev/null

# ---- 4. first-launch import from the Wine install ----
WINE="$TMP/wine/drive_c/CombatArms"
mkdir -p "$WINE/Profiles" "$WINE/Game/Etc"
printf 'wine profile\r\n' > "$WINE/Profiles/player.txt"
printf 'wine default\r\n' > "$WINE/Profiles/High_Default.prf"
printf '[BlackUserList]\r\n' > "$WINE/Game/Etc/Nick_BlackList.txt"
IROOT="$TMP/Imported Root"
env CA_DATA_ROOT="$IROOT" CA_IMPORT_DIR="$WINE" "$LAUNCHER" --prepare-only >/dev/null
check import-profile cmp "$WINE/Profiles/player.txt" "$IROOT/Profiles/player.txt"
check import-blacklist cmp "$WINE/Game/Etc/Nick_BlackList.txt" "$IROOT/Game/Etc/Nick_BlackList.txt"
check import-not-defaults cmp "$BDATA/Profiles/$prf" "$IROOT/Profiles/$prf"
printf 'played\r\n' > "$IROOT/Profiles/player.txt"
env CA_DATA_ROOT="$IROOT" CA_IMPORT_DIR="$WINE" "$LAUNCHER" --prepare-only >/dev/null
check import-first-launch-only grep -q played "$IROOT/Profiles/player.txt"

# ---- 5. relative data root, 180-character limit ----
out=$(cd "$TMP" && env CA_DATA_ROOT="rel/Combat Arms" "$LAUNCHER" --prepare-only)
check relative-root-absolute test "$out" = "$TMP_P/rel/Combat Arms"
check relative-root-prepared link_to "$TMP_P/rel/Combat Arms/Engine.REZ" "$BDATA/Engine.REZ"
LONG="$TMP/$(printf 'x%.0s' $(seq 1 120))/$(printf 'y%.0s' $(seq 1 60))/Combat Arms"
mkdir -p "$TMP/shared"
out=$(env CA_DATA_ROOT="$LONG" CA_SHARED_DIR="$TMP/shared" "$LAUNCHER" --prepare-only 2>"$TMP/fallback.log" || true)
check long-root-is-long test "$(printf %s "$TMP_P/${LONG#$TMP/}" | wc -c)" -ge 180
check long-root-fallback test "$out" = "$TMP/shared/Combat Arms-$(id -u)"
check long-root-fallback-below-180 test "$(printf %s "$TMP_P/shared/Combat Arms-$(id -u)" | wc -c)" -lt 180
check long-root-fallback-private test "$(stat -f %Lp "$TMP/shared/Combat Arms-$(id -u)")" = 700
check long-root-fallback-prepared link_to "$TMP/shared/Combat Arms-$(id -u)/Engine.REZ" "$BDATA/Engine.REZ"
check long-root-not-created test ! -e "$LONG"
check long-root-logged grep -q 'characters long' "$TMP/fallback.log"
check long-fallback-too-long-fails sh -c '! env CA_DATA_ROOT="$1" CA_SHARED_DIR="$2" "$3" --prepare-only' sh "$LONG" "$(dirname "$LONG")" "$LAUNCHER"

# ---- 6. the client through the launcher ----
# B3 is compiled in only with LTCOMPAT_FINAL_KEYS: then butemgr.o calls ltc_resolve_path
B3=0
if nm -u build/lib/libButeMgr.a 2>/dev/null | grep -q '_ltc_resolve_path$'; then B3=1; fi
if [ "$CLIENT" = 1 ]; then
    ROOT_P="$(cd "$ROOT" && pwd -P)"
    check client-root-has-no-import none_found "$ROOT/Profiles" -iname 'player.txt'
    marker="$TMP/marker"
    touch "$marker"
    sleep 1
    status=0
    (cd "$TMP" && env CA_DATA_ROOT="Combat Arms" "$LAUNCHER" --no-lobby -offscreen -quitafter 120) > "$TMP/client.log" 2>&1 || status=$?
    echo "  client exit status $status (log $TMP/client.log, ButeMgr host paths: $B3)"
    check client-ran-in-data-root grep -qF "game directory $ROOT_P" "$TMP/client.log"
    check client-entered-game-dir test -z "$(grep "can't enter the game directory" "$TMP/client.log" || true)"
    check client-loaded-bundle-cshell test -z "$(grep 'CShell not found' "$TMP/client.log" || true)"
    check client-engine-started grep -q 'LithTech initialized' "$TMP/client.log"
    check bundle-untouched test -z "$(find "$APP" -newer "$marker" -type f ! -path '*/_CodeSignature/*' -print -quit)"
    check writes-in-data-root test -n "$(find "$ROOT" -newer "$marker" -type f -print -quit)"
    if [ "$B3" = 1 ]; then
        check writes-in-etc-or-profiles test -n "$(find "$ROOT/Game/Etc" "$ROOT/Profiles" -newer "$marker" -type f -print -quit)"
        check no-backslash-names no_backslash_names "$ROOT"
    else
        echo "  (non-Final build: ButeMgr keeps the raw Windows names; backslash names in the data root are expected)"
        check raw-names-leave-etc-and-profiles none_found "$ROOT/Game/Etc" "$ROOT/Profiles" -newer "$marker" -type f
    fi
    check bundle-signature codesign --verify --strict "$APP"
fi

if [ "$FAIL" = 0 ]; then
    rm -rf "$TMP"
    echo "PACKAGE TEST PASSED"
else
    echo "PACKAGE TEST: $FAIL check(s) failed (scratch data root kept: $ROOT)"
    exit 1
fi
