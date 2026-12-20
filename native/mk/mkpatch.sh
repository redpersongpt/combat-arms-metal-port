#!/bin/sh
# mk/mkpatch.sh REL...   (run from native/)
#   Workflow for source patches: edit the staged copy build/src-utf8/REL directly, then run this
#   to (re)generate patches/REL.patch from the difference to the pristine (transcoded) original.
#   An empty difference removes the patch. REL is the path relative to the source tree root.
# mk/mkpatch.sh --all
#   Checks every staged file and regenerates the patches of those that were edited.
set -e
SRC=../Source/src/CombatArms_UC/CombatArms
STAGE=build/src-utf8
# files staged with CP949 -> UTF-8 transcoding (TRANSCODE_CP949 in mk/libs.mk)
CP949="$(sed -n 's/^TRANSCODE_CP949 *:= *//p' mk/libs.mk) $(cat mk/cp949_game.txt 2>/dev/null)"

mode_of() {
    for f in $CP949; do [ "$f" = "$1" ] && { echo cp949; return; }; done
    echo auto
}

# pristine REL OUT : the staged form of REL without its patch
pristine() { sh mk/stage.sh "$SRC/$1" "$2" "$(mode_of "$1")" /nonexistent; }

if [ "$1" = "--all" ]; then
    find "$STAGE" -type f ! -name '*.tmp.*' | sed "s#^$STAGE/##" | while read -r rel; do
        tmp=$(mktemp -t mkpatch)
        pristine "$rel" "$tmp"
        if [ -f "patches/$rel.patch" ]; then
            patch -s -f "$tmp" < "patches/$rel.patch" >/dev/null 2>&1 || true
            rm -f "$tmp.orig" "$tmp.rej"
        fi
        cmp -s "$tmp" "$STAGE/$rel" || sh mk/mkpatch.sh "$rel"
        rm -f "$tmp"
    done
    exit 0
fi

# Files outside the source tree root, from Source/src (Source/src/Shared: lobby protocol headers)
# are staged to build/src-ext; their patches are patches/_src/<path relative to Source/src>.patch
# and they are named here as _src/<path> (or build/src-ext/<path>).
for rel in "$@"; do
    rel=${rel#$STAGE/}
    case "$rel" in build/src-ext/*) rel="_src/${rel#build/src-ext/}";; esac
    tmp=$(mktemp -t mkpatch)
    out="patches/$rel.patch"
    case "$rel" in
        _src/*) erel=${rel#_src/}; sh mk/stage.sh "../Source/src/$erel" "$tmp" auto /nonexistent; staged="build/src-ext/$erel";;
        *) pristine "$rel" "$tmp"; staged="$STAGE/$rel";;
    esac
    mkdir -p "$(dirname "$out")"
    if diff -u --label "a/$rel" --label "b/$rel" "$tmp" "$staged" > "$out.new"; then
        rm -f "$out.new" "$out"; echo "  (no change) $rel"
    else
        mv "$out.new" "$out"; echo "  PATCH   $rel ($(grep -c '^[-+][^-+]' "$out") lines)"
    fi
    rm -f "$tmp"
    [ -f "$out" ] && touch -r "$out" "$staged" 2>/dev/null || true
done
