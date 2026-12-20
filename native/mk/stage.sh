#!/bin/sh
# mk/stage.sh SRCFILE DSTFILE MODE PATCHFILE
#   Copies one source file into build/src-utf8/:
#     - UTF-16 (BOM) files are always converted to UTF-8
#     - MODE=cp949 converts CP949 (Korean ANSI) to UTF-8 (only for files listed in
#       TRANSCODE_CP949 in mk/libs.mk: narrow literals change bytes, so it is opt-in)
#     - CR LF -> LF (so patches are plain LF unified diffs)
#     - applies PATCHFILE (patches/<path relative to SRC>.patch) if it exists
set -e
export LC_ALL=C   # byte-oriented tr/patch on CP949 or Latin-1 sources
src="$1"; dst="$2"; mode="$3"; patch="$4"
mkdir -p "$(dirname "$dst")"
tmp="$dst.tmp.$$"
bom=$(head -c 2 "$src" | od -An -tx1 | tr -d ' \n')
if [ "$bom" = "fffe" ] || [ "$bom" = "feff" ]; then
    iconv -f UTF-16 -t UTF-8 "$src" | tr -d '\r' > "$tmp"
elif [ "$mode" = "cp949" ]; then
    iconv -f CP949 -t UTF-8 "$src" | tr -d '\r' > "$tmp"
else
    tr -d '\r' < "$src" > "$tmp"
fi
if [ -f "$patch" ]; then
    patch -s -f "$tmp" < "$patch" || { echo "stage.sh: $patch does not apply to $src" >&2; rm -f "$tmp" "$tmp.orig" "$tmp.rej"; exit 1; }
    rm -f "$tmp.orig"
fi
mv "$tmp" "$dst"
