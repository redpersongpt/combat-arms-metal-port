#!/usr/bin/env python3
"""Merge compatible D9M2 shader/pipeline captures into a deterministic package seed.

Usage: merge_shader_keys.py OUTPUT INPUT [INPUT ...]
The layout is KeyFileHeader in d3d9metal/src/draw.mm; inputs must share key sizes.
"""
import struct
import sys
from pathlib import Path

HEADER = struct.Struct('<4s6I')


def read_keys(path):
    data = Path(path).read_bytes()
    if len(data) < HEADER.size:
        raise ValueError(f'{path}: truncated header')
    magic, vs, fs, nv, nf, pso, np = HEADER.unpack_from(data)
    if magic != b'D9M2' or not all(0 < n <= 4096 for n in (vs, fs, pso)):
        raise ValueError(f'{path}: unsupported key format')
    if HEADER.size + vs * nv + fs * nf + pso * np != len(data):
        raise ValueError(f'{path}: truncated keys or trailing data')
    offset = HEADER.size
    groups = []
    for size, count in ((vs, nv), (fs, nf), (pso, np)):
        groups.append({data[i:i + size] for i in range(offset, offset + size * count, size)})
        offset += size * count
    return (vs, fs, pso), groups


def merge(output, inputs):
    sizes, groups = None, [set(), set(), set()]
    for path in inputs:
        current, keys = read_keys(path)
        if sizes is not None and current != sizes:
            raise ValueError(f'{path}: incompatible key sizes {current}, expected {sizes}')
        sizes = current
        for merged, captured in zip(groups, keys):
            merged.update(captured)
    vs, fs, pso = sizes
    nv, nf, np = map(len, groups)
    data = HEADER.pack(b'D9M2', vs, fs, nv, nf, pso, np)
    data += b''.join(key for group in groups for key in sorted(group))
    target = Path(output)
    temporary = target.with_name(target.name + '.merge-tmp')
    temporary.write_bytes(data)
    temporary.replace(target)
    print(f'{len(inputs)} captures: {nv} vertex, {nf} fragment, {np} pipeline keys -> {target}')


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    try:
        merge(sys.argv[1], sys.argv[2:])
    except (OSError, ValueError) as error:
        sys.exit(str(error))
