#!/bin/bash
# Dev loop: sync MacPort/Client into the Wine prefix used by the app and start the game,
# without rebuilding CombatArms.app. Extra args go to Engine.exe.
HERE="$(cd "$(dirname "$0")" && pwd)"
# WINE_APP / WINEPREFIX can be overridden to compare Wine builds side by side.
WINE_APP="${WINE_APP:-$HERE/vendor/devel-11.18/Wine Devel.app}"
export WINEPREFIX="${WINEPREFIX:-$HOME/Library/Application Support/CombatArms/prefix}"
export PATH="$WINE_APP/Contents/Resources/wine/bin:$PATH"
export WINEDEBUG="${WINEDEBUG:--all,err+module}"
export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:-mscoree,mshtml=;d3dx9_43=n,b}"
GAME_DIR="$WINEPREFIX/drive_c/CombatArms"
mkdir -p "$GAME_DIR"
for f in "$HERE/Client"/*; do
    [ "$(basename "$f")" = "Game" ] && continue
    cp -cR "$f" "$GAME_DIR/"
done
ln -sfn "$HERE/Client/Game" "$GAME_DIR/Game"
cd "$GAME_DIR" && exec wine Engine.exe -windowtitle "CombatArms" -rez Engine.REZ -rez Game -authip 127.0.0.1 -authport 10002 "$@"
