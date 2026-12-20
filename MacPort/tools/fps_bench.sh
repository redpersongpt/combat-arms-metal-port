#!/bin/bash
# Measure in-game FPS for a set of profile overrides (Basic Training, ~35 s).
#   fps_bench.sh [Key=Value ...]     e.g. fps_bench.sh Shader=0 TripleBuffering=0
# Keys are replaced wherever they appear in Profiles/player.txt (any section).
# Prints the median/mean of wined3d's "@ approx N fps" samples once in the map.
set -u
HERE="$(cd "$(dirname "$0")/.." && pwd)"
PREFIX="$HOME/Library/Application Support/CombatArms/prefix"
P="$PREFIX/drive_c/CombatArms/Profiles/player.txt"
L="$HOME/Library/Application Support/CombatArms/logs"
TOOL="$HERE/tools/profilecrypt/profilecrypt"

if [ $# -gt 0 ]; then
    tmp=$(mktemp)
    "$TOOL" dec seungho "$P" "$tmp"
    for kv in "$@"; do
        k=${kv%%=*}; v=${kv#*=}
        sed -E -i '' "s/^(${k}[[:space:]]*=[[:space:]]*).*$/\1${v}\r/" "$tmp"
    done
    "$TOOL" enc seungho "$tmp" "$P"
    rm -f "$tmp"
fi

export WINEDEBUG="-all,+fps"
"$HERE/tools/winput/session.sh" start >/dev/null && "$HERE/tools/winput/session.sh" login MacSoldier >/dev/null || { echo "launch failed"; exit 1; }
F=$(ls -t "$L"/launch-*.log | head -1)
mark=$(grep -c 'approx' "$F")
printf 'window CombatArms\nfocus\nsleep 500\nclick 818 238\nsleep 60000\n' > /tmp/fpsbench.txt
"$HERE/tools/winput/session.sh" do /tmp/fpsbench.txt
grep -oE '@ approx [0-9.]+fps' "$F" | tail -n +$((mark + 1)) | awk '{gsub("fps","",$3); print $3}' | awk 'NR%2==0' |
    tail -12 | sort -n | awk '{a[NR]=$1; s+=$1} END {if (NR==0) {print "no samples"; exit} printf "fps median=%.1f mean=%.1f min=%.1f max=%.1f (n=%d)  [%s]\n", a[int((NR+1)/2)], s/NR, a[1], a[NR], NR, ENVIRON["BENCH_LABEL"]}'
