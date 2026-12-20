#!/bin/sh
# mk/abi_check.sh DUMP...   (make abi-check, mk/game.mk)
# Compares clang -fdump-vtable-layouts outputs of mk/abi/abi_probe.cpp: the vtable of every probe
# class (one per SDK interface) must be identical in all dumps (engine vs game flags, Final_BR vs
# Release_BR). Only the "Vtable for 'AbiProbe_*'" blocks are compared (entries with their slot
# numbers); the probe's own key function is the last slot of each.
set -e
[ $# -ge 2 ] || { echo "usage: $0 DUMP DUMP..."; exit 2; }
norm() {
    # keep the AbiProbe vtable blocks: from "Vtable for 'AbiProbe_X'" to the next blank line.
    # ltmac_ prefixes are dropped: in the d3d engine engine/sys/mac/render/gdi_mac.h maps the GDI
    # names (CreateFontA -> ltmac_CreateFontA), which also renames ILTFontManager::CreateFont
    # (compat: CreateFont -> CreateFontA) - same slots, only the spelling differs.
    awk '/^Vtable for .AbiProbe_/ {p=1} p && /^$/ {p=0; print ""} p {print}' "$1" | sed 's/::ltmac_/::/g'
}
ref="$1"; shift
tmp=$(mktemp -d -t abicheck)
norm "$ref" > "$tmp/ref"
nv=$(grep -c '^Vtable for' "$tmp/ref" || true)
ne=$(grep -cE '^ +[0-9]+ \| ' "$tmp/ref" || true)
if [ "$nv" = "0" ]; then echo "abi-check: no vtable layouts in $ref"; rm -rf "$tmp"; exit 1; fi
fail=0
for d in "$@"; do
    norm "$d" > "$tmp/cur"
    if cmp -s "$tmp/ref" "$tmp/cur"; then
        echo "CHECK abi          OK   $(basename "$d") = $(basename "$ref") ($nv vtables, $ne slots)"
    else
        echo "CHECK abi          FAIL $(basename "$d") differs from $(basename "$ref"):"
        diff "$tmp/ref" "$tmp/cur" | head -40
        fail=1
    fi
done
rm -rf "$tmp"
[ "$fail" = "0" ] && echo "ABI CHECK PASSED" || { echo "ABI CHECK FAILED"; exit 1; }
