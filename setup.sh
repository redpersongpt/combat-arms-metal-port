#!/bin/sh
# setup.sh - hook this checkout up to your own Combat Arms source tree and game files, then build
# and check the Metal layer (native/d3d9metal).
#
#   ./setup.sh --source PATH [--game PATH] [--skip-tests]
#
#   --source  your source tree: the folder that holds ENGINE/ and GAME/ (CombatArms_UC/CombatArms),
#             or any folder above it. It is linked, never copied or changed.
#   --game    your client's Game folder (the one with SHADERS.rez, PS.rez, UI_SCR_Common.rez, ...) or an
#             already extracted copy of it. Needed for the tests that load real shaders and textures.
#
# Everything it creates stays inside this checkout and is ignored by git:
#   Source/src/CombatArms_UC/CombatArms -> your tree (symlink)
#   .cache/game/                          test files extracted from your REZ archives
#   native/d3d9metal/build/               the library, tests, example and d3d9metal.mk
set -eu

ROOT=$(cd "$(dirname "$0")" && pwd)
SRC_ARG=""
GAME_ARG=""
RUN_TESTS=1

usage() {
    sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'
    exit "${1:-0}"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --source) [ $# -ge 2 ] || usage 2; SRC_ARG=$2; shift 2 ;;
        --game) [ $# -ge 2 ] || usage 2; GAME_ARG=$2; shift 2 ;;
        --skip-tests) RUN_TESTS=0; shift ;;
        -h|--help) usage 0 ;;
        *) echo "unknown option: $1" >&2; usage 2 ;;
    esac
done
[ -n "$SRC_ARG" ] || { echo "--source is required" >&2; usage 2; }

step() { printf '\n== %s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

# --- 1. machine ---------------------------------------------------------------------------------
step "Checking the machine"
[ "$(uname -s)" = Darwin ] || die "this needs macOS"
[ "$(sysctl -n hw.optional.arm64 2>/dev/null || echo 0)" = 1 ] || die "this needs an Apple Silicon Mac"
command -v clang++ >/dev/null 2>&1 || die "clang++ not found; run: xcode-select --install"
command -v make >/dev/null 2>&1 || die "make not found; run: xcode-select --install"
command -v python3 >/dev/null 2>&1 || die "python3 not found; run: xcode-select --install"
echo "macOS $(sw_vers -productVersion), $(clang++ --version | head -1)"

# --- 2. source tree -----------------------------------------------------------------------------
step "Finding the source tree"
[ -d "$SRC_ARG" ] || die "not a folder: $SRC_ARG"
WRAPPER_REL=ENGINE/runtime/render_a/src/sys/d3d/d3d_device_wrapper.h
TREE=""
if [ -f "$SRC_ARG/$WRAPPER_REL" ]; then
    TREE=$SRC_ARG
else
    # look for the ENGINE folder a few levels down (Source/src/CombatArms_UC/CombatArms/ENGINE)
    for eng in $(find "$SRC_ARG" -maxdepth 5 -type d -name ENGINE 2>/dev/null | tr ' ' '\001'); do
        eng=$(printf '%s' "$eng" | tr '\001' ' ')
        if [ -f "${eng%/ENGINE}/$WRAPPER_REL" ]; then TREE=${eng%/ENGINE}; break; fi
    done
fi
[ -n "$TREE" ] || die "no $WRAPPER_REL under $SRC_ARG"
TREE=$(cd "$TREE" && pwd)
echo "found $TREE"

LINK="$ROOT/Source/src/CombatArms_UC/CombatArms"
if [ -L "$LINK" ]; then
    rm "$LINK"
elif [ -e "$LINK" ]; then
    # a real tree already sits where the build expects it: use it as is
    [ "$(cd "$LINK" && pwd)" = "$TREE" ] || die "$LINK exists and is not a link; move it away or pass it as --source"
fi
if [ ! -e "$LINK" ]; then
    mkdir -p "$(dirname "$LINK")"
    ln -s "$TREE" "$LINK"
    echo "linked Source/src/CombatArms_UC/CombatArms -> $TREE"
fi

# --- 3. build -----------------------------------------------------------------------------------
JOBS=$(sysctl -n hw.ncpu)
D3D="$ROOT/native/d3d9metal"
step "Building the Metal layer"
make -C "$D3D" -j"$JOBS" all example
echo "built native/d3d9metal/build/libd3d9metal.a"

step "Compiling your render_a device wrapper against it"
make -C "$D3D" wrapcheck

step "Running the example offscreen"
"$D3D/build/hello_d3d9" --png "$D3D/build/hello_d3d9.png" 2>/dev/null

# --- 4. game data and tests ---------------------------------------------------------------------
if [ "$RUN_TESTS" = 1 ]; then
    if [ -z "$GAME_ARG" ]; then
        step "Skipping the render tests"
        echo "30 of them need the game's shaders and textures; pass --game to run them all"
    else
        step "Preparing test data"
        [ -d "$GAME_ARG" ] || die "not a folder: $GAME_ARG"
        if [ -d "$GAME_ARG/SHADERS/FULLSCREEN" ]; then
            DATA=$(cd "$GAME_ARG" && pwd)
            echo "using the extracted files in $DATA"
        else
            DATA="$ROOT/.cache/game"
            mkdir -p "$DATA"
            for rez in SHADERS PS UI_SCR_Common; do
                f=$(find "$GAME_ARG" -maxdepth 1 -iname "$rez.rez" | head -1)
                [ -n "$f" ] || die "no $rez.rez in $GAME_ARG"
                python3 "$ROOT/MacPort/tools/rez.py" extract "$f" "$DATA"
            done
        fi
        step "Running the render tests"
        D3D9M_GAME_DIR="$DATA" make -C "$D3D" test
    fi
fi

# --- 5. flags for your own build ----------------------------------------------------------------
MK="$D3D/build/d3d9metal.mk"
cat > "$MK" <<EOF
# Generated by setup.sh. Include this from your own Makefile.
# Paths are quoted for the shell, so a checkout path with spaces works in recipes.
D3D9METAL_ROOT := "$ROOT/native/d3d9metal"
# <d3d9.h>, <d3dx9.h> and friends resolve to the Metal layer through d3d9m_shell
D3D9METAL_CPPFLAGS := -I"$ROOT/native/engine/sys/mac/d3d9m_shell" -I"$ROOT/native/d3d9metal/include"
D3D9METAL_LIBS := "$ROOT/native/d3d9metal/build/libd3d9metal.a" \\
    -framework Metal -framework QuartzCore -framework Foundation -framework ImageIO \\
    -framework CoreGraphics -framework CoreServices
EOF

step "Done"
echo "flags for your build: native/d3d9metal/build/d3d9metal.mk"
echo "example output:       native/d3d9metal/build/hello_d3d9.png"
echo "try it in a window:   native/d3d9metal/build/hello_d3d9"
