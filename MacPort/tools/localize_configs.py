#!/usr/bin/env python3
"""Point every server/client config at this Mac (127.0.0.1).

Rewrites the original developer's addresses in the Services INI/cfg files,
handling both ANSI and UTF-16 files. Originals are kept once as *.orig.
"""
import pathlib, re, shutil, sys

ROOT = pathlib.Path(__file__).resolve().parents[2] / "Services"
OLD_IPS = ["26.78.14.104", "10.10.110.90", "10.11.26.223"]
NEW_IP = "127.0.0.1"

def decode(raw):
    if raw[:2] in (b"\xff\xfe", b"\xfe\xff"):
        return raw.decode("utf-16"), "utf-16"
    return raw.decode("cp949", errors="surrogateescape"), "cp949"

def main():
    changed = 0
    for path in sorted(ROOT.rglob("*")):
        if path.suffix.lower() not in (".ini", ".cfg") or "/Game/" in str(path) or " - Copy" in path.name:
            continue
        raw = path.read_bytes()
        text, enc = decode(raw)
        new = text
        for ip in OLD_IPS:
            new = new.replace(ip, NEW_IP)
        if new == text:
            continue
        orig = path.with_name(path.name + ".orig")
        if not orig.exists():
            shutil.copy2(path, orig)
        if enc == "utf-16":
            path.write_bytes(new.encode("utf-16"))
        else:
            path.write_bytes(new.encode("cp949", errors="surrogateescape"))
        n = sum(text.count(ip) for ip in OLD_IPS)
        print(f"{n:3d} -> {NEW_IP}  {path.relative_to(ROOT)}")
        changed += 1
    print(f"{changed} files updated")

if __name__ == "__main__":
    main()
