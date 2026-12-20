#!/usr/bin/env python3
"""Clear IMAGE_DLLCHARACTERISTICS_NX_COMPAT in a PE header so Wine runs the process
without DEP (the client executes ATL window thunks from the heap, which Windows
emulates but Wine's WoW64 mode does not)."""
import struct, sys

for path in sys.argv[1:]:
    with open(path, 'r+b') as f:
        d = bytearray(f.read())
        off = struct.unpack_from('<I', d, 0x3c)[0] + 24 + 70
        dc = struct.unpack_from('<H', d, off)[0]
        struct.pack_into('<H', d, off, dc & ~0x100)
        f.seek(0)
        f.write(d)
    print(f"{path}: DllCharacteristics {dc:#06x} -> {dc & ~0x100:#06x}")
