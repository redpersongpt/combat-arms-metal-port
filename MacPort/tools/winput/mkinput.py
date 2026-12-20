#!/usr/bin/env python3
"""Build a tiny 32-bit Windows .exe that replays scripted input inside a Wine prefix.

Lets us drive the game UI (type, press keys, click, take the game's own
screenshots) through wineserver, which keeps working while the Mac screen is
locked. No Windows toolchain needed: the script is compiled to i386 assembly,
assembled with Xcode's clang (ELF object), and wrapped in a hand-built PE with a
fixed image base and import table, so the code needs no relocations.

Script lines (# comments allowed):
  window <title>        find a top-level window by exact title (retries 30 s)
  child <class>         find a child of the current window by class name
  focus                 SetForegroundWindow + SetFocus on the current window
  sleep <ms>
  char <text>           post WM_CHAR for each character
  key <VK> [down|up]    post WM_KEYDOWN/WM_KEYUP (both if omitted); VK = name or number
  send <VK> [down|up]   SendInput keyboard event (hardware-like)
  sendtext <text>       SendInput KEYEVENTF_UNICODE for each character
  click <x> <y>         client-coords left click via WM_MOUSEMOVE/LBUTTONDOWN/UP
  mclick <x> <y>        SendInput absolute mouse move + left click (virtual desktop coords)
  snap                  PrintScreen keyup (the engine saves a .jpg next to Engine.exe)

usage: mkinput.py script.txt out.exe
"""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

BASE = 0x400000
IMPORTS = {
    "kernel32.dll": ["ExitProcess", "Sleep"],
    "user32.dll": ["FindWindowA", "FindWindowExA", "PostMessageA", "SendInput",
                   "SetForegroundWindow", "SetFocus", "ClientToScreen", "GetSystemMetrics"],
}
VK = {"RETURN": 0x0D, "ENTER": 0x0D, "TAB": 0x09, "ESCAPE": 0x1B, "ESC": 0x1B, "BACK": 0x08,
      "SPACE": 0x20, "SNAPSHOT": 0x2C, "LEFT": 0x25, "UP": 0x26, "RIGHT": 0x27, "DOWN": 0x28,
      "OEM_3": 0xC0, "F1": 0x70, "F10": 0x79, "F12": 0x7B}
WM_KEYDOWN, WM_KEYUP, WM_CHAR = 0x100, 0x101, 0x102
WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP = 0x200, 0x201, 0x202


def layout_idata(rva):
    """Return (idata bytes, {func: iat_va}, import_dir_rva, import_dir_size, iat_rva, iat_size)."""
    dlls = list(IMPORTS)
    n_desc = len(dlls) + 1
    desc_size = 20 * n_desc
    # thunk arrays (ILT and IAT) per dll, 4 bytes each + terminator
    off = desc_size
    ilt_off, iat_off = {}, {}
    for d in dlls:
        ilt_off[d] = off
        off += 4 * (len(IMPORTS[d]) + 1)
    iat_start = off
    for d in dlls:
        iat_off[d] = off
        off += 4 * (len(IMPORTS[d]) + 1)
    iat_size = off - iat_start
    names_off = {}
    blob = bytearray()
    strings_start = off
    for d in dlls:
        for f in IMPORTS[d]:
            if len(blob) % 2:
                blob += b"\0"
            names_off[f] = strings_start + len(blob)
            blob += struct.pack("<H", 0) + f.encode() + b"\0"
    dllname_off = {}
    for d in dlls:
        dllname_off[d] = strings_start + len(blob)
        blob += d.encode() + b"\0"
    data = bytearray(strings_start) + blob
    funcs = {}
    for i, d in enumerate(dlls):
        struct.pack_into("<IIIII", data, 20 * i, rva + ilt_off[d], 0, 0, rva + dllname_off[d], rva + iat_off[d])
        for j, f in enumerate(IMPORTS[d]):
            struct.pack_into("<I", data, ilt_off[d] + 4 * j, rva + names_off[f])
            struct.pack_into("<I", data, iat_off[d] + 4 * j, rva + names_off[f])
            funcs[f] = BASE + rva + iat_off[d] + 4 * j
    return bytes(data), funcs, rva, desc_size, rva + iat_start, iat_size


def vk(name):
    return VK[name.upper()] if name.upper() in VK else (int(name, 0) if name[0].isdigit() else ord(name.upper()[0]))


def scaled(x, y):
    """Scripts use 1280x800 client coordinates; WINPUT_RES=WxH rescales them."""
    import os
    res = os.environ.get("WINPUT_RES")
    if not res:
        return x, y
    w, h = (int(v) for v in res.lower().split("x"))
    return round(x * w / 1280), round(y * h / 800)


def compile_script(lines, funcs):
    asm = [".intel_syntax noprefix", ".text", ".globl _start", "_start:",
           "  call base", "base: pop ebp", "  xor edi, edi"]
    strings = []
    n = 0

    def call(fn):
        asm.append(f"  call dword ptr [{funcs[fn]:#x}]")

    def post(msg, wp, lp):
        asm.extend([f"  push {lp:#x}", f"  push {wp:#x}", f"  push {msg:#x}", "  push edi"])
        call("PostMessageA")

    def sendinput(words):
        # INPUT is 28 bytes: build it on the stack from 7 dwords (last pushed = first field)
        for w in reversed(words):
            asm.append(f"  push {w:#x}")
        asm.extend(["  mov eax, esp", "  push 28", "  push eax", "  push 1"])
        call("SendInput")
        asm.append("  add esp, 28")

    def key_input(code, up, unicode=False):
        flags = (0x4 if unicode else 0) | (0x2 if up else 0)
        wvk, scan = (0, code) if unicode else (code, 0)
        sendinput([1, wvk | (scan << 16), flags, 0, 0, 0, 0])

    for raw in lines:
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        cmd, _, arg = line.partition(" ")
        arg = arg.strip()
        n += 1
        if cmd == "window":
            strings.append((f"s{n}", arg))
            asm += [f"  mov esi, 60", f"w{n}:", f"  lea eax, [ebp + o{n}]", "  push eax", "  push 0"]
            call("FindWindowA")
            asm += ["  mov edi, eax", "  test eax, eax", f"  jnz wd{n}", "  push 500"]
            call("Sleep")
            asm += ["  dec esi", f"  jnz w{n}", "  push 2"]
            call("ExitProcess")
            asm.append(f"wd{n}:")
        elif cmd == "child":
            strings.append((f"s{n}", arg))
            asm += ["  push 0", f"  lea eax, [ebp + o{n}]", "  push eax", "  push 0", "  push edi"]
            call("FindWindowExA")
            asm += ["  test eax, eax", f"  jz cd{n}", "  mov edi, eax", f"cd{n}:"]
        elif cmd == "focus":
            asm.append("  push edi"); call("SetForegroundWindow")
            asm.append("  push edi"); call("SetFocus")
        elif cmd == "sleep":
            asm.append(f"  push {int(arg)}"); call("Sleep")
        elif cmd == "char":
            for ch in arg.replace("\\s", " "):
                post(WM_CHAR, ord(ch), 1)
        elif cmd in ("key", "send"):
            name, _, mode = arg.partition(" ")
            code = vk(name)
            for up in ([False, True] if not mode else [mode == "up"]):
                if cmd == "key":
                    post(WM_KEYUP if up else WM_KEYDOWN, code, (0xC0000001 if up else 1))
                else:
                    key_input(code, up)
        elif cmd == "sendtext":
            for ch in arg.replace("\\s", " "):
                key_input(ord(ch), False, True)
                key_input(ord(ch), True, True)
        elif cmd == "click":
            x, y = scaled(*(int(v) for v in arg.split()))
            lp = (y << 16) | x
            post(WM_MOUSEMOVE, 0, lp); post(WM_LBUTTONDOWN, 1, lp); post(WM_LBUTTONUP, 0, lp)
        elif cmd == "mclick":
            x, y = scaled(*(int(v) for v in arg.split()))
            # absolute 0..65535 over the primary (virtual desktop) screen
            asm += ["  push 0"]; call("GetSystemMetrics"); asm.append("  mov ebx, eax")   # SM_CXSCREEN
            asm += ["  push 1"]; call("GetSystemMetrics"); asm.append("  mov ecx, eax")   # SM_CYSCREEN
            asm += [f"  mov eax, {x * 65535}", "  xor edx, edx", "  div ebx", "  mov ebx, eax",
                    "  push ecx", f"  mov eax, {y * 65535}", "  xor edx, edx", "  pop ecx", "  div ecx", "  mov ecx, eax"]
            # ebx/ecx = normalized dx/dy; keep them in esi/ebx across the API calls
            asm.append("  mov esi, ecx")
            for flags in (0x8001, 0x8003, 0x8005):  # MOVE|ABS, +LEFTDOWN, +LEFTUP (all with MOVE|ABS)
                # MOUSEINPUT reversed: dwExtraInfo, time, dwFlags, mouseData, dy, dx, then type=0
                asm += ["  push 0", "  push 0", f"  push {flags:#x}", "  push 0", "  push esi", "  push ebx", "  push 0"]
                asm += ["  mov eax, esp", "  push 28", "  push eax", "  push 1"]
                call("SendInput")
                asm += ["  add esp, 28", "  push 40"]
                call("Sleep")
        elif cmd == "snap":
            post(WM_KEYUP, VK["SNAPSHOT"], 0xC0000001)
            key_input(VK["SNAPSHOT"], False)
            key_input(VK["SNAPSHOT"], True)
        else:
            raise SystemExit(f"unknown command: {line}")
    asm += ["  push 0"]
    call("ExitProcess")
    for label, text in strings:
        asm.append(f"{label}: .asciz \"{text}\"")
        asm.append(f".set o{label[1:]}, {label} - base")
    return "\n".join(asm) + "\n"


def assemble(asm_text):
    with tempfile.TemporaryDirectory() as tmp:
        s, o = Path(tmp, "p.s"), Path(tmp, "p.o")
        s.write_text(asm_text)
        subprocess.run(["clang", "-target", "i386-unknown-linux-gnu", "-c", str(s), "-o", str(o)], check=True)
        elf = o.read_bytes()
    # minimal ELF32 parse: find .text section
    shoff, = struct.unpack_from("<I", elf, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", elf, 0x2E)
    secs = [struct.unpack_from("<IIIIIIIIII", elf, shoff + i * shentsize) for i in range(shnum)]
    strtab = secs[shstrndx]
    for sh in secs:
        name = elf[strtab[4] + sh[0]:].split(b"\0", 1)[0]
        if name == b".rel.text":
            raise SystemExit("unexpected relocations in generated code")
    for sh in secs:
        name = elf[strtab[4] + sh[0]:].split(b"\0", 1)[0]
        if name == b".text":
            return elf[sh[4]:sh[4] + sh[5]]
    raise SystemExit("no .text")


def build_pe(code, idata, imp_rva, imp_size, iat_rva, iat_size):
    falign, salign = 0x200, 0x1000
    text_rva, idata_rva = 0x1000, 0x2000
    def rnd(v, a): return (v + a - 1) // a * a
    text_raw = rnd(len(code), falign)
    idata_raw = rnd(len(idata), falign)
    hdr = bytearray(0x200)
    hdr[0:2] = b"MZ"
    struct.pack_into("<I", hdr, 0x3C, 0x40)
    hdr[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", hdr, 0x44, 0x14C, 2, 0, 0, 0, 0xE0, 0x0102)
    opt = 0x58
    struct.pack_into("<HBBIIIIII", hdr, opt, 0x10B, 1, 0, text_raw, idata_raw, 0, text_rva, text_rva, idata_rva)
    struct.pack_into("<IIIHHHHHHIIIIHHIIIIII", hdr, opt + 28, BASE, salign, falign, 4, 0, 0, 0, 4, 0, 0,
                     rnd(idata_rva + len(idata), salign), 0x200, 0, 2, 0x0000, 0x100000, 0x1000, 0x100000, 0x1000, 0, 16)
    dd = opt + 96
    struct.pack_into("<II", hdr, dd + 8, imp_rva, imp_size)       # import table
    struct.pack_into("<II", hdr, dd + 12 * 8, iat_rva, iat_size)  # IAT
    sh = opt + 0xE0
    struct.pack_into("<8sIIIIIIHHI", hdr, sh, b".text", len(code), text_rva, text_raw, 0x200, 0, 0, 0, 0, 0x60000020)
    struct.pack_into("<8sIIIIIIHHI", hdr, sh + 40, b".idata", len(idata), idata_rva, idata_raw, 0x200 + text_raw, 0, 0, 0, 0, 0xC0000040)
    return bytes(hdr) + code.ljust(text_raw, b"\0") + idata.ljust(idata_raw, b"\0")


def main():
    script, out = sys.argv[1], sys.argv[2]
    idata, funcs, imp_rva, imp_size, iat_rva, iat_size = layout_idata(0x2000)
    asm = compile_script(Path(script).read_text().splitlines(), funcs)
    code = assemble(asm)
    if len(code) > 0x1000:
        raise SystemExit("script too long for one page of code")
    Path(out).write_bytes(build_pe(code, idata, imp_rva, imp_size, iat_rva, iat_size))
    print(f"{out}: {len(code)} bytes of code")


if __name__ == "__main__":
    main()
