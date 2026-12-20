#!/bin/sh
# tests/autotest/e2e/shop_run.sh - WP-LSHOP end-to-end test: the native client buys in the BR shop of
# cae-lobby, then client and cae-lobby are restarted and the purchases are still there.
#
#   CA_GAME_DIR=<an APFS clone of MacPort/Client> sh tests/autotest/e2e/shop_run.sh [OUTDIR]
#
# Needs build/bin/CombatArms + build/game (CA_CLIENT_BIN overrides the client) and
# ../MacPort/cae-lobby/cae-lobby (make -C ../MacPort/cae-lobby; CAE_LOBBY overrides). The client
# runs offscreen against a data root of links into $CA_GAME_DIR with its own CombatArms.cfg, and
# cae-lobby on random private ports (auth 20000-29999, lobby 30000-39999) with a fresh state file
# (wallet = unlimited, inventory = unlimited: the lobby.ini defaults).
#   part 1  shop_1_buy.txt      new character, GP rental (FAMAS), NX purchase (Howa Type 89) to the
#                               inbox, equip the FAMAS, activate the Howa Type 89
#   check   shop_state_check.py the state file
#   part 2  shop_2_restart.txt  cae-lobby and client restarted on the same state file: inventory and
#                               wallet after the restart
#   part 3  shop_3_unlimited.txt  300 rentals added (shop_grow_inventory.py): 308 items reach the
#                               client (CLR_CharItem 250 + LC_IvenItemSupply), one more GP rental
# The client runs with CA_UNLIMITED_INVENTORY=1, as the app's launcher sets it for the default
# lobby.ini (the inventory counter without "/250").
# Screenshots, logs and the state end up in OUTDIR (default: a new directory under $TMPDIR, kept).
# Prints PASS/FAIL lines; the exit code is the number of failures.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
NATIVE=$(cd "$HERE/../../.." && pwd)
REPO=$(cd "$NATIVE/.." && pwd)
BIN=${CA_CLIENT_BIN:-$NATIVE/build/bin/CombatArms}
LOBBY=${CAE_LOBBY:-$REPO/MacPort/cae-lobby/cae-lobby}
LOBBY_DATA=${CAE_LOBBY_DATA:-$REPO/MacPort/cae-lobby/data}
GAME=${CA_GAME_DIR:-}
if [ -z "$GAME" ] || [ ! -d "$GAME/Game" ]; then
    echo "shop_run.sh: set CA_GAME_DIR to a copy of the game data (MacPort/Client clone)"; exit 2
fi
case "$GAME" in */MacPort/Client|*/MacPort/Client/) echo "shop_run.sh: use a clone, not MacPort/Client itself"; exit 2;; esac
[ -x "$BIN" ] || { echo "shop_run.sh: $BIN not built"; exit 2; }
[ -x "$LOBBY" ] || { echo "shop_run.sh: $LOBBY not built (make -C MacPort/cae-lobby)"; exit 2; }

OUT=${1:-$(mktemp -d "${TMPDIR:-/tmp}/ca-shop-e2e.XXXXXX")}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
STATE="$OUT/state"
rm -rf "$STATE" "$OUT/root"
mkdir -p "$STATE"

rnd() { echo $(( $1 + $(od -An -N2 -tu2 /dev/urandom | tr -d ' ') % 10000 )); }
AUTH=$(rnd 20000)
LPORT=$(rnd 30000)

# data root: links into $GAME, our own CombatArms.cfg (AuthPort = the private auth port)
ROOT="$OUT/root"; mkdir -p "$ROOT"
for f in "$GAME"/* ; do
    b=$(basename "$f")
    case "$b" in CombatArms.cfg|Connect.cfg|connect.cfg) continue;; esac
    ln -s "$f" "$ROOT/$b"
done
printf '[Connection]\r\nAuthIP=127.0.0.1\r\nAuthPort=%s\r\n' "$AUTH" > "$ROOT/CombatArms.cfg"

FAILS=0
pass() { echo "PASS $1"; }
fail() { echo "FAIL $1: $2"; FAILS=$((FAILS + 1)); }
want() { grep -qE -- "$2" "$1"; }

LPID=
stop_lobby() { [ -n "$LPID" ] && { kill "$LPID" 2>/dev/null; wait "$LPID" 2>/dev/null; }; LPID=; }
trap 'stop_lobby' EXIT

# phase NAME SCRIPT: cae-lobby + one client run; the client is stopped (SIGKILL) once the script
# printed PASS/FAIL (an orderly quit is not part of this test)
phase() {
    name=$1; script=$2
    log="$OUT/$name-lobby.log"; clog="$OUT/$name-client.log"
    rm -f "$log" "$clog"
    "$LOBBY" --auth-port "$AUTH" --lobby-port "$LPORT" --data "$LOBBY_DATA" --log "$log" \
        --state "$STATE/state.json" --config "$STATE/lobby.ini" > "$OUT/$name-lobby.out" 2>&1 &
    LPID=$!
    n=0; while [ $n -lt 100 ] && ! grep -q "Waiting for connection (127.0.0.1:$AUTH)" "$log" 2>/dev/null; do sleep 0.1; n=$((n + 1)); done
    want "$log" "Waiting for connection" || { fail "$name" "cae-lobby did not start ($OUT/$name-lobby.out)"; stop_lobby; return 1; }
    # CA_UNLIMITED_INVENTORY=1: what the app's launcher sets for lobby.ini "inventory = unlimited"
    ( cd "$NATIVE" && CA_GAME_DIR="$ROOT" CA_AUTOTEST_OUT="$OUT" CA_NO_ALERTS=1 CA_MUTE=1 CA_UNLIMITED_INVENTORY=1 \
        exec "$BIN" -rez Engine.REZ -rez Game -offscreen -autotest "$HERE/$script" ) > "$clog" 2>&1 &
    cpid=$!
    n=0
    while kill -0 $cpid 2>/dev/null; do
        if grep -qE '^autotest: (PASS|FAIL)' "$clog" 2>/dev/null; then sleep 0.5; kill -9 $cpid 2>/dev/null; break; fi
        sleep 0.5; n=$((n + 1))
        if [ $n -gt 1200 ]; then kill -9 $cpid 2>/dev/null; echo "  (watchdog: client stopped after 600 s)"; break; fi
    done
    wait $cpid 2>/dev/null
    stop_lobby
    if want "$clog" '^autotest: PASS'; then pass "$name client script"
    else fail "$name client script" "$(grep -E '^autotest: FAIL' "$clog" | head -1) ($clog)"; return 1; fi
}

# ---- part 1: buy ----
if phase part1 shop_1_buy.txt; then
    l="$OUT/part1-lobby.log"
    want "$l" "Config: .* wallet=unlimited inventory=unlimited" && pass "wallet and inventory unlimited by default" ||
        fail config "no 'Config: ... wallet=unlimited inventory=unlimited' line"
    want "$l" "Processing: CA_CHARCREATE" && pass "character created" || fail charcreate "no CA_CHARCREATE"
    want "$l" "Bought \([0-9]+ GP\) product [0-9]+ 'FAMAS' -> uitem 7 " && pass "GP rental FAMAS bought" ||
        fail "GP rental" "no 'Bought (... GP) product ... FAMAS' line"
    want "$l" "Bought \([0-9]+ NX\) product [0-9]+ 'Howa Type 89' -> inbox " && pass "NX Howa Type 89 bought to the inbox" ||
        fail "NX purchase" "no 'Bought (... NX) product ... Howa Type 89' line"
    want "$l" "CL_CHAR_ITEM_EQUIP uitem 7 -> slot 0 page 0" && pass "FAMAS equipped" || fail equip "no CL_CHAR_ITEM_EQUIP uitem 7"
    want "$l" "Activated inbox [0-9]+ product [0-9]+ 'Howa Type 89'" && pass "Howa Type 89 activated" ||
        fail activate "no 'Activated inbox ... Howa Type 89' line"
    want "$l" "CLR_CharCash NX 999999999 prepaid 999999999 \(GP 999999999, wallet unlimited\)" && pass "unlimited balance sent" ||
        fail cash "no unlimited CLR_CharCash"
    if python3 "$HERE/shop_state_check.py" "$STATE/state.json" > "$OUT/state-check.txt" 2>&1; then pass "state file"
    else fail "state file" "$(grep -E '^FAIL|Error' "$OUT/state-check.txt" | head -3 | tr '\n' ' ')"; fi
    cp "$STATE/state.json" "$OUT/state-after-part1.json" 2>/dev/null
fi

# ---- part 2: restart both, same state file ----
if phase part2 shop_2_restart.txt; then
    l="$OUT/part2-lobby.log"
    want "$l" "State: .* loaded - 1 account\(s\), 8 inventory item\(s\), 0 inbox product\(s\)" && pass "state loaded after the restart" ||
        fail "state load" "no 'State: ... loaded - 1 account(s), 8 inventory item(s), 0 inbox' line"
    want "$l" "Processing: CA_CHARCREATE" && fail "stored character" "nickname screen again" || pass "stored character logged in"
    want "$l" "CL_CHAR_ITEM -> 8 item\(s\)" && pass "8 items after the restart" || fail "inventory" "no 'CL_CHAR_ITEM -> 8 item(s)'"
    want "$l" "CLR_CharCash NX 999999999 prepaid 999999999 \(GP 999999999, wallet unlimited\)" && pass "wallet still unlimited" ||
        fail "wallet" "no unlimited CLR_CharCash after the restart"
    cmp -s "$STATE/state.json" "$OUT/state-after-part1.json" && pass "state unchanged by part 2" || echo "  (state changed in part 2)"
fi

# ---- part 3: inventory = unlimited, 308 items (300 rentals added to the state file) ----
if ! python3 "$HERE/shop_grow_inventory.py" "$LOBBY_DATA/master" "$STATE/state.json" 300 > "$OUT/grow.txt" 2>&1; then
    fail part3 "shop_grow_inventory.py: $(tail -1 "$OUT/grow.txt")"
elif phase part3 shop_3_unlimited.txt; then
    l="$OUT/part3-lobby.log"
    want "$l" "CL_CHAR_ITEM -> 250 item\(s\) in CLR_CharItem, 58 more as LC_IvenItemSupply \(unlimited inventory\)" &&
        pass "308 items: CLR_CharItem 250 + 58 LC_IvenItemSupply" || fail "unlimited inventory" "no 'CL_CHAR_ITEM -> 250 ... 58 more' line"
    want "$l" "Bought \([0-9]+ GP\) product [0-9]+ '[^']+' -> uitem 309 " && pass "GP rental bought with 308 items" ||
        fail "purchase above 250" "no 'Bought (... GP) ... -> uitem 309' line"
    want "$l" "refused" && fail "purchase above 250" "$(grep refused "$l" | head -1)"
fi

for p in shop_01_gp_catalogue shop_03_gp_rented shop_04_gp_equipped shop_05_nx_catalogue shop_07_nx_bought shop_08_inbox shop_09_inventory \
         shop_10_restart_inventory shop_11_restart_shop shop_12_unlimited_inventory shop_13_unlimited_rented shop_14_unlimited_after; do
    [ -s "$OUT/$p.png" ] || fail screenshot "$p.png missing"
done
echo "output: $OUT"
if [ $FAILS -eq 0 ]; then echo "SHOP E2E PASSED"; else echo "SHOP E2E: $FAILS failure(s)"; fi
exit $FAILS
