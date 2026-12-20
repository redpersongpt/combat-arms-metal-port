#!/usr/bin/env python3
"""Print the static DLL imports of a 32-bit PE file (exe/dll/lto/fxd)."""
import struct, sys

def imports(path):
    d = open(path, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    nsec = struct.unpack_from('<H', d, pe + 6)[0]
    optsz = struct.unpack_from('<H', d, pe + 20)[0]
    opt = pe + 24
    imp_rva = struct.unpack_from('<I', d, opt + 104)[0]  # data dir #1 (PE32)
    secs = []
    o = opt + optsz
    for i in range(nsec):
        vs, va, rs, raw = struct.unpack_from('<IIII', d, o + i * 40 + 8)
        secs.append((va, max(vs, rs), raw))
    def off(rva):
        for va, sz, raw in secs:
            if va <= rva < va + sz:
                return rva - va + raw
        raise ValueError(hex(rva))
    p = off(imp_rva)
    out = []
    while True:
        oft, ts, fc, name, ft = struct.unpack_from('<IIIII', d, p)
        if name == 0:
            break
        n = off(name)
        out.append(d[n:d.index(b'\0', n)].decode())
        p += 20
    return out

for f in sys.argv[1:]:
    print(f"{f}: {' '.join(imports(f))}")
