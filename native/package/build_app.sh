#!/bin/sh
# native/package/build_app.sh - CombatArms.app of the native arm64 client (WP-DATA, PLAN_1TO1.md 2.7).
#
#   sh package/build_app.sh [--data DIR] [--out DIR] [--no-lobby] [--dmg]      (run from native/)
#
# Inputs (build them first: make && make ENGINE_RENDERER=d3d client game):
#   build/bin/CombatArms               native client           -> Contents/MacOS/CombatArmsClient
#   build/game/*.dylib                 CShell, Object, ClientFx -> Contents/Frameworks
#   package/launcher.mm + engine/sys/mac/dataroot_mac.mm        -> Contents/MacOS/CombatArms
#   --data DIR (default $CA_GAME_DIR, else ../MacPort/Client)   -> Contents/Resources/Client
#       read-only game data, APFS clones; .bak files, Windows binaries (*.exe *.dll *.fxd *.lto *.asi
#       *.flt *.aes *.bat, mss/) and Nexon messenger data are left out, and so are the files of the
#       build machine's players: Profiles/*.txt (player.txt: without one CProfileMgr::Init creates
#       the profile from the High/Mid/Low_Default.prf matching the hardware, as on Windows),
#       Game/Etc/<nick>_BlackList.txt and <nick>_Data.dat, the files only a non-Final client writes
#       (Game/Etc/Test*.txt, C_Price.txt, C_PriceVersion.txt) and file names with a '\' (written
#       by a run without host paths). Game/MOVIES/*.bik are copied as they are: the client decodes
#       Bink 1 itself (engine/sys/mac/bink_shim/bink_decoder.cpp, decision K5). CA_TRANSCODE_MOVIES=1
#       still converts them with package/transcode_movies.sh (.bik -> .mov, the old WP-MEDIA path).
#   package/d3d9m_keys.bin (when present) -> Contents/Resources/Client/d3d9m_keys.bin (shader / pipeline
#       warm-up seed, see below)
#   ../MacPort/cae-lobby (make)        -> Contents/Resources/cae-lobby (unless --no-lobby)
#   ../MacPort/assets/CombatArms.icns  -> Contents/Resources (when present)
# Output: --out DIR (default build/package)/CombatArms.app, ad-hoc signed; --dmg adds CombatArms.dmg.
# At run time the launcher keeps all writes in ~/Library/Application Support/Combat Arms (K6).
set -eu

cd "$(dirname "$0")/.."      # native/
DATA="${CA_GAME_DIR:-../MacPort/Client}"
OUT=build/package
LOBBY=1
DMG=0
while [ $# -gt 0 ]; do
    case "$1" in
        --data) DATA="$2"; shift 2;;
        --out) OUT="$2"; shift 2;;
        --no-lobby) LOBBY=0; shift;;
        --dmg) DMG=1; shift;;
        *) echo "usage: $0 [--data DIR] [--out DIR] [--no-lobby] [--dmg]" >&2; exit 2;;
    esac
done

# "VER_EU_1703.01" -> 1703.01
VERSION=$(sed -n 's/^#define *COMBAT_CLIENT_VERSION_NARROW *"[A-Z_]*\([0-9.]*\)".*/\1/p' \
    ../Source/src/CombatArms_UC/CombatArms/SHARED/CombatClientVersion.h 2>/dev/null | head -1)
[ -n "$VERSION" ] || VERSION=1.0
MINOS=13.0

for f in build/bin/CombatArms build/game/CShell.dylib build/game/Object.dylib build/game/ClientFx.dylib; do
    [ -f "$f" ] || { echo "build_app: $f missing (make && make ENGINE_RENDERER=d3d client game)" >&2; exit 1; }
done
[ -f "$DATA/Engine.REZ" ] && [ -d "$DATA/Game" ] || { echo "build_app: $DATA is not a game directory (Engine.REZ, Game/)" >&2; exit 1; }

mkdir -p "$OUT"
APP="$OUT/CombatArms.app"
[ -d "$APP" ] && chmod -R u+w "$APP"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources/Client"

# ---- executables ----
clang++ -std=gnu++17 -arch arm64 -mmacosx-version-min=$MINOS -O2 -fobjc-arc -Wall -Wno-unused-parameter \
    -Iengine/sys/mac package/launcher.mm engine/sys/mac/dataroot_mac.mm \
    -framework Foundation -o "$APP/Contents/MacOS/CombatArms"
cp build/bin/CombatArms "$APP/Contents/MacOS/CombatArmsClient"
cp build/game/CShell.dylib build/game/Object.dylib build/game/ClientFx.dylib "$APP/Contents/Frameworks/"

# ---- game data (read-only) ----
excluded() {   # $1: path relative to the data directory
    case "$1" in
        *.bak|*.BAK|*.exe|*.EXE|*.dll|*.DLL|*.fxd|*.lto|*.lto.k|*.asi|*.flt|*.aes|*.bat) return 0;;
        mss|mss/*|NMDATA.900|NMDATA.900/*|nmconew.cfg|Dist|Dist/*|Log/*|Screenshots/*|.DS_Store|*/.DS_Store) return 0;;
        *\\*) return 0;;
        [Pp][Rr][Oo][Ff][Ii][Ll][Ee][Ss]/*.[Tt][Xx][Tt]) return 0;;
        [Gg][Aa][Mm][Ee]/[Ee][Tt][Cc]/*_[Bb][Ll][Aa][Cc][Kk][Ll][Ii][Ss][Tt].[Tt][Xx][Tt]) return 0;;
        [Gg][Aa][Mm][Ee]/[Ee][Tt][Cc]/*_[Dd][Aa][Tt][Aa].[Dd][Aa][Tt]) return 0;;
        [Gg][Aa][Mm][Ee]/[Ee][Tt][Cc]/[Tt][Ee][Ss][Tt]*.[Tt][Xx][Tt]) return 0;;
        [Gg][Aa][Mm][Ee]/[Ee][Tt][Cc]/[Cc]_[Pp][Rr][Ii][Cc][Ee].[Tt][Xx][Tt]) return 0;;
        [Gg][Aa][Mm][Ee]/[Ee][Tt][Cc]/[Cc]_[Pp][Rr][Ii][Cc][Ee][Vv][Ee][Rr][Ss][Ii][Oo][Nn].[Tt][Xx][Tt]) return 0;;
    esac
    return 1
}
DST="$APP/Contents/Resources/Client"
# whole tree as APFS clones (plain copy elsewhere), then the exclusions are pruned
cp -cRP "$DATA/" "$DST/" 2>/dev/null || cp -RP "$DATA/" "$DST/"
(cd "$DST" && find . -mindepth 1 | sed 's#^\./##' | LC_ALL=C sort -r) | while IFS= read -r rel; do
    [ -e "$DST/$rel" ] || [ -L "$DST/$rel" ] || continue
    drop=0
    if excluded "$rel"; then drop=1; fi
    if [ -L "$DST/$rel" ]; then drop=1; fi      # no links into the build machine
    case "$rel" in Game/MOVIES/*.bik|Game/MOVIES/*.BIK) if [ "${CA_TRANSCODE_MOVIES:-0}" = 1 ]; then drop=1; fi;; esac
    if [ "$drop" = 1 ]; then rm -rf "$DST/$rel"; fi
done
if [ "${CA_TRANSCODE_MOVIES:-0}" = 1 ] && [ -d "$DATA/Game/MOVIES" ]; then
    mkdir -p "$DST/Game/MOVIES"
    sh package/transcode_movies.sh "$DATA/Game/MOVIES" "$DST/Game/MOVIES"
fi
# the seed of the d3d9metal warm-up (common_init.cpp, R15): the fixed-function shader keys and the
# pipelines of the scripted Fireteam runs (tests/autotest/e2e/run.sh perf with CA_SHADER_KEYS=
# package/d3d9m_keys.bin), compiled / built by d3d_Init, so the first game of a new install does not
# build them at the first shot or explosion. Linked into the data root like the other data files;
# a seed of another key layout is skipped by d3d9metal.
if [ -f package/d3d9m_keys.bin ]; then cp package/d3d9m_keys.bin "$DST/d3d9m_keys.bin"; fi
find "$DST" -type f -exec chmod a-w,a+r {} +   # read-only data: a write that misses the data root fails

# ---- local lobby ----
if [ "$LOBBY" = 1 ]; then
    make -C ../MacPort/cae-lobby >/dev/null
    mkdir -p "$APP/Contents/Resources/cae-lobby"
    cp ../MacPort/cae-lobby/cae-lobby "$APP/Contents/Resources/cae-lobby/"
    cp -R ../MacPort/cae-lobby/data "$APP/Contents/Resources/cae-lobby/data"
fi
ICON=""
if [ -f ../MacPort/assets/CombatArms.icns ]; then
    cp ../MacPort/assets/CombatArms.icns "$APP/Contents/Resources/"
    ICON="<key>CFBundleIconFile</key><string>CombatArms</string>"
fi

cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>Combat Arms</string>
    <key>CFBundleDisplayName</key><string>Combat Arms</string>
    <key>CFBundleIdentifier</key><string>local.combatarms.native</string>
    <key>CFBundleVersion</key><string>$VERSION</string>
    <key>CFBundleShortVersionString</key><string>$VERSION</string>
    <key>CFBundleExecutable</key><string>CombatArms</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
    $ICON
    <key>LSMinimumSystemVersion</key><string>$MINOS</string>
    <key>LSArchitecturePriority</key><array><string>arm64</string></array>
    <key>LSApplicationCategoryType</key><string>public.app-category.games</string>
    <key>NSAppSleepDisabled</key><true/>
    <key>NSSupportsAutomaticGraphicsSwitching</key><true/>
</dict>
</plist>
EOF

# ---- ad-hoc signature (inside out) ----
for f in "$APP"/Contents/Frameworks/*.dylib "$APP/Contents/MacOS/CombatArmsClient"; do
    codesign --force -s - "$f"
done
[ "$LOBBY" = 1 ] && codesign --force -s - "$APP/Contents/Resources/cae-lobby/cae-lobby"
codesign --force -s - "$APP"
codesign --verify --strict "$APP" || echo "build_app: warning: signature does not verify" >&2
echo "Built $APP ($(du -sh "$APP" | cut -f1) on disk as clones)"

if [ "$DMG" = 1 ]; then
    STAGE="$OUT/dmg-stage"
    rm -rf "$STAGE" "$OUT/CombatArms.dmg"
    mkdir -p "$STAGE"
    cp -cR "$APP" "$STAGE/"
    ln -s /Applications "$STAGE/Applications"
    hdiutil create -volname "Combat Arms" -srcfolder "$STAGE" -fs APFS -format ULFO -ov "$OUT/CombatArms.dmg"
    rm -rf "$STAGE"
fi
