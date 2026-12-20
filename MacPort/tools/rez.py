#!/usr/bin/env python3
"""List / extract Combat Arms (LithTech Jupiter EX) .rez archives on macOS.

Format: ENGINE/libs/rezmgr/rezmgr.cpp (FileMainHeaderStruct, FileDirEntry*).
Entries are stored as-is (the rez layer is not encrypted in this client);
attribute .txt files are ButeMgr/TwoFish stream encrypted, which --bute strips
via tools/cafish. --almost additionally applies the "almost" (16-byte prefix)
TwoFish layer that some RezMgr writers use.

usage:
  rez.py list ARCHIVE.rez
  rez.py extract ARCHIVE.rez OUTDIR [--bute] [--almost]
"""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

CAFISH = Path(__file__).resolve().parent / "cafish" / "cafish"
HEADER = struct.Struct("<" + "c" * 2 + "60s" + "c" * 2 + "60s" + "c" * 3 + "B32sBB32sB" + "I" * 10 + "B")


def read_cstr(buf, off):
    end = buf.index(b"\0", off)
    return buf[off:end].decode("latin-1"), end + 1


def ext_from_type(t):
    return struct.pack("<I", t).rstrip(b"\0")[::-1].decode("latin-1")


def walk(data, pos, size, prefix=""):
    buf = data[pos:pos + size]
    off = 0
    while off < len(buf):
        etype, = struct.unpack_from("<I", buf, off)
        off += 4
        if etype == 1:  # directory
            dpos, dsize, _ = struct.unpack_from("<III", buf, off)
            off += 12
            name, off = read_cstr(buf, off)
            yield from walk(data, dpos, dsize, prefix + name + "/")
        else:
            rpos, rsize, _, rid, rtype, nkeys = struct.unpack_from("<IIIIII", buf, off)
            off += 24
            name, off = read_cstr(buf, off)
            _comment, off = read_cstr(buf, off)
            off += 4 * nkeys
            ext = ext_from_type(rtype)
            yield (prefix + name + ("." + ext if ext else "")), rpos, rsize


def entries(path):
    data = Path(path).read_bytes()
    h = HEADER.unpack_from(data, 0)
    root_pos, root_size = h[-10], h[-9]
    return data, list(walk(data, root_pos, root_size))


def cafish(mode, blob):
    with tempfile.TemporaryDirectory() as tmp:
        i, o = Path(tmp, "i"), Path(tmp, "o")
        i.write_bytes(blob)
        subprocess.run([str(CAFISH), mode, str(i), str(o)], check=True)
        return o.read_bytes()


def main():
    cmd, archive = sys.argv[1], sys.argv[2]
    data, items = entries(archive)
    if cmd == "list":
        for name, pos, size in items:
            print(f"{size:10d}  {name}")
        print(f"{len(items)} files")
        return
    out = Path(sys.argv[3])
    almost, bute = "--almost" in sys.argv, "--bute" in sys.argv
    for name, pos, size in items:
        blob = data[pos:pos + size]
        if almost:
            blob = cafish("almost-dec", blob)
        if bute and name.lower().endswith((".txt", ".xml")) and size > 16:
            try:
                blob = cafish("stream-dec", blob)
            except subprocess.CalledProcessError:
                pass
        dest = out / name.replace("\\", "/")
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(blob)
    print(f"extracted {len(items)} files to {out}")


if __name__ == "__main__":
    main()
