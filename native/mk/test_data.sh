#!/bin/sh
# mk/test_data.sh SRC DST - (re)create DST as an APFS clone of the game install SRC for a test run.
#
# The tests that run game code (engine-test's cshell child, client-test) write into their data
# directory: the profile, Game/Etc/*.txt and - until WP-DATA's B3 resolves ButeMgr's backslash
# paths - compat DeleteFile removes Game/Etc/CustomChange{Info,Slot}.txt while ButeMgr rewrites them
# as backslash-named files in the data root. They therefore never run in the install itself
# (PLAN_1TO1.md 2.0 rule 3, Risk 2): every run gets a fresh clone (cp -c = clonefile(2): no data is
# copied, ~0.1 s for the 5.7 GB install).
#
# Safety: DST is only ever deleted when it carries the marker file .ca-test-data, which this script
# writes into every clone it makes; DST may not be SRC, inside SRC, or contain SRC.
# CA_TEST_DATA_KEEP=1 reuses an existing clone (to look at what the previous run wrote).
set -e
src=$1
dst=$2
marker=.ca-test-data
die() { echo "test data: $*" >&2; exit 1; }

[ -n "$src" ] && [ -n "$dst" ] || die "usage: mk/test_data.sh SRC DST"
case "$dst" in /*) ;; *) die "CA_TEST_DATA must be an absolute path ($dst)";; esac
[ -d "$src" ] || die "game install not found: $src (set CA_GAME_ROOT)"
[ -f "$src/Engine.REZ" ] || [ -f "$src/engine.rez" ] || die "$src does not look like the game install (no Engine.REZ)"
srcr=$(cd "$src" && pwd -P)
# resolve DST through its nearest existing ancestor (nothing is created before the checks)
anc=$(dirname "$dst"); rest=$(basename "$dst")
while [ ! -d "$anc" ]; do rest="$(basename "$anc")/$rest"; anc=$(dirname "$anc"); done
dstr="$(cd "$anc" && pwd -P)/$rest"
case "$dstr/" in "$srcr"/*) die "CA_TEST_DATA ($dst) is the game install or inside it";; esac
case "$srcr/" in "$dstr"/*) die "CA_TEST_DATA ($dst) contains the game install";; esac
mkdir -p "$(dirname "$dstr")"

if [ -e "$dstr" ] || [ -L "$dstr" ]; then
	[ -d "$dstr" ] && [ ! -L "$dstr" ] && [ -f "$dstr/$marker" ] ||
		die "$dst exists and is not a test data clone (no $marker) - not touching it"
	if [ "$CA_TEST_DATA_KEEP" = 1 ]; then
		echo "test data: reusing $dst (CA_TEST_DATA_KEEP=1)"
		exit 0
	fi
	rm -rf "$dstr"
fi
if ! cp -cR "$srcr" "$dstr" 2>/dev/null; then
	rm -rf "$dstr"
	die "cp -c (clonefile) from $src failed: CA_TEST_DATA must be on the same APFS volume as the install"
fi
: > "$dstr/$marker"
echo "test data: $dst = fresh clone of $src"
