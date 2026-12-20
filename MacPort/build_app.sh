#!/bin/bash
# Builds dist/CombatArms.app (and with --dmg, dist/CombatArms.dmg) from:
#   vendor/devel-11.18/Wine Devel.app   Gcenx wine-devel build
#   Client/                   Windows client files (Engine.exe, DLLs, Game/)
#   cae-lobby/                native auth/lobby emulator (make)
#   app/launcher.sh           bundle entry point
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
DIST="$HERE/dist"
APP="$DIST/CombatArms.app"
# wine-devel: Gcenx staging 11.18 crashes in the WoW64 OpenGL path with this client.
WINE_SRC="$HERE/vendor/devel-11.18/Wine Devel.app/Contents/Resources/wine"
VERSION="1709.01"

[ -x "$WINE_SRC/bin/wine" ] || { echo "Wine not found at $WINE_SRC"; exit 1; }
[ -f "$HERE/Client/Engine.exe" ] || { echo "Client/Engine.exe missing"; exit 1; }
python3 "$HERE/tools/patch_wow64cpu.py" "$WINE_SRC/lib/wine/x86_64-windows/wow64cpu.dll"
# Only matters if the Vulkan renderer is selected (HKCU\Software\Wine\Direct3D renderer=vulkan).
python3 "$HERE/tools/patch_moltenvk.py" "$WINE_SRC/lib/libMoltenVK.dylib"
make -C "$HERE/cae-lobby" >/dev/null

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

cp "$HERE/app/launcher.sh" "$APP/Contents/MacOS/CombatArms"
chmod +x "$APP/Contents/MacOS/CombatArms"
cp "$HERE/assets/CombatArms.icns" "$APP/Contents/Resources/"

# APFS clones: no extra disk space while staging.
cp -cR "$WINE_SRC" "$APP/Contents/Resources/wine"
cp -cR "$HERE/Client" "$APP/Contents/Resources/game"
mkdir -p "$APP/Contents/Resources/cae-lobby"
cp "$HERE/cae-lobby/cae-lobby" "$APP/Contents/Resources/cae-lobby/"
cp -R "$HERE/cae-lobby/data" "$APP/Contents/Resources/cae-lobby/data"

cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>Combat Arms</string>
    <key>CFBundleDisplayName</key><string>Combat Arms</string>
    <key>CFBundleIdentifier</key><string>local.combatarms.wine</string>
    <key>CFBundleVersion</key><string>$VERSION</string>
    <key>CFBundleShortVersionString</key><string>$VERSION</string>
    <key>CFBundleExecutable</key><string>CombatArms</string>
    <key>CFBundleIconFile</key><string>CombatArms</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>LSMinimumSystemVersion</key><string>11.0</string>
    <key>LSArchitecturePriority</key><array><string>x86_64</string></array>
    <key>NSHighResolutionCapable</key><false/>
</dict>
</plist>
EOF

# Ad-hoc sign so Gatekeeper treats it as one bundle (still needs right-click > Open the first time).
codesign --force --deep -s - "$APP" 2>/dev/null || echo "warning: ad-hoc signing failed"
echo "Built $APP ($(du -sh "$APP" | cut -f1))"

if [ "${1:-}" = "--dmg" ]; then
    DMG="$DIST/CombatArms.dmg"
    STAGE="$DIST/dmg-stage"
    rm -rf "$STAGE" "$DMG"
    mkdir -p "$STAGE"
    cp -cR "$APP" "$STAGE/"
    ln -s /Applications "$STAGE/Applications"
    hdiutil create -volname "Combat Arms" -srcfolder "$STAGE" -fs APFS -format ULFO -ov "$DMG"
    rm -rf "$STAGE"
    echo "Built $DMG ($(du -sh "$DMG" | cut -f1))"
fi
