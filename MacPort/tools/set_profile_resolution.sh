#!/bin/bash
# Rewrite ScreenWidth/ScreenHeight (and force windowed) in encrypted Combat Arms profiles.
# usage: set_profile_resolution.sh WIDTH HEIGHT profile.txt|*.prf ...
set -e
TOOL="$(cd "$(dirname "$0")" && pwd)/profilecrypt/profilecrypt"
W=$1 H=$2; shift 2
for f in "$@"; do
    tmp=$(mktemp)
    "$TOOL" dec seungho "$f" "$tmp"
    sed -E -i '' "s/^(ScreenWidth[[:space:]]*=[[:space:]]*)[0-9]+/\1$W/; s/^(ScreenHeight[[:space:]]*=[[:space:]]*)[0-9]+/\1$H/; s/^([Ww]indowed[[:space:]]*=[[:space:]]*)[0-9]+/\11/" "$tmp"
    grep -q -i '^windowed' "$tmp" || sed -i '' $'s/^\\[Display\\]\r*$/[Display]\r\\\nwindowed = 1\r/' "$tmp"
    "$TOOL" enc seungho "$tmp" "$f"
    rm -f "$tmp"
    echo "$f: ${W}x${H} windowed"
done
