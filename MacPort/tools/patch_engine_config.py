#!/usr/bin/env python3
"""Inject display settings into a Final-build Engine.exe.

Final builds ignore autoexec.cfg: cc_RunConfigFile() replays the compiled-in
szConfigLines[][256] table instead (ENGINE/runtime/shared/src/concommand.cpp).
This rewrites three single-player-only key bindings in that table with
ScreenWidth / ScreenHeight / windowed lines. Re-running with other values
updates the same slots.

usage: patch_engine_config.py Engine.exe WIDTH HEIGHT [--fullscreen]
"""
import sys

SLOT = 256
# Unused in multiplayer; their slots carry our settings after the first patch.
ORIGINAL = [b"AddAction HelpToggle 63", b"AddAction QuickSave 64", b"AddAction QuickLoad 65"]
TAG = b"\"ScreenWidth\" "


def find_slots(data):
    first = data.find(ORIGINAL[0] + b"\0")
    if first < 0:
        first = data.find(TAG)
    if first < 0:
        raise SystemExit("config table slots not found (already patched with another layout?)")
    return [first + i * SLOT for i in range(3)]


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    path, width, height = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    windowed = 0 if "--fullscreen" in sys.argv else 1
    data = bytearray(open(path, "rb").read())
    lines = [b"\"ScreenWidth\" \"%d\"" % width, b"\"ScreenHeight\" \"%d\"" % height, b"\"windowed\" \"%d\"" % windowed]
    for off, line in zip(find_slots(data), lines):
        data[off:off + SLOT] = line.ljust(SLOT, b"\0")
    open(path, "wb").write(data)
    print(f"{path}: {width}x{height} {'windowed' if windowed else 'fullscreen'}")


if __name__ == "__main__":
    main()
