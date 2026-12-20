#!/usr/bin/env python3
"""Make Wine's wow64cpu.dll tolerate Rosetta dropping the 32->64-bit mode switch.

Symptom (Wine 11 new-WoW64 under Rosetta on macOS 27): every few launches a
32-bit thread crashes with "page fault on read access to 00002DC1/00002EC5 at
wow64cpu+0x1239/0x1135". Those are RIP-relative loads in syscall_32to64 /
unix_call_32to64 being executed in 32-bit mode, i.e. the far jump from the
32-bit thunk (ljmp *m16:32 -> cs64:entry) landed without switching to 64-bit.

Fix: point the thunk at small polyglot trampolines placed in .text slack.
  64-bit decode: mov rdx, imm64 ; jmp entry           (rdx is scratch there)
  32-bit decode: dec edx ; mov edx, imm32 ; jmp fix
  fix (32-bit):  call/pop to find itself, read cs64 from the thunk data,
                 push cs64 ; push trampoline ; retf  -> retry in 64-bit mode.
Only ECX/EDX are touched in 32-bit mode; both entries overwrite them anyway.

The 64->32 fast return (ljmp *m16:32) has the mirror problem (32-bit code then
runs with cs=0x2b and dies with "unable to dispatch exception"), so both fast
returns are routed to Wine's existing full-context iretq path.

Result on this Mac: 8/8 clean 40s launches (before: roughly 1 in 3).

usage: patch_wow64cpu.py path/to/x86_64-windows/wow64cpu.dll   (keeps .orig)
"""
import shutil
import struct
import sys

LEA_SYSCALL = 0x140E   # lea rcx, [rip+disp] -> syscall_32to64 (0x110c)
LEA_UNIXCALL = 0x1430  # lea rdx, [rip+disp] -> unix_call_32to64 (0x1210)
THUNK_CS = 0x500A      # cs64 selector field written into the thunk by BTCpuProcessInit
TRAMPS = {LEA_SYSCALL: (0x1D90, 0x110C), LEA_UNIXCALL: (0x1DC0, 0x1210)}
FAST_RETURN = bytes.fromhex("4987e641ff2e")  # xchg r14,rsp ; ljmp *(%r14)


def trampoline(t_rva, entry_rva):
    code = bytearray()
    code += b"\x4a\xba"                  # 64: REX.WX mov rdx, imm64 | 32: dec edx; mov edx, imm32
    code += b"\x90\x90\x90\x90"          # imm low dword
    code += b"\xeb\x07"                  # imm cont. | 32: jmp short fix (+7 -> t+15)
    code += b"\x90\x90"                  # imm high bytes
    code += b"\xe9" + struct.pack("<i", entry_rva - (t_rva + 15))  # 64: jmp entry
    assert len(code) == 15
    fix = t_rva + 15
    code += b"\xe8\x00\x00\x00\x00"      # call $+5      (pushes fix+5)
    code += b"\x5a"                      # pop edx       edx = fix+5
    code += b"\x83\xea" + bytes([20])    # sub edx, 20   edx = t
    code += b"\x0f\xb7\x8a" + struct.pack("<i", THUNK_CS - t_rva)  # movzx ecx, word [edx+disp]
    code += b"\x51"                      # push ecx (cs64)
    code += b"\x52"                      # push edx (t)
    code += b"\xcb"                      # retf -> cs64:t
    assert fix + 5 - 20 == t_rva
    return bytes(code)


def main(path):
    data = bytearray(open(path, "rb").read())
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    sec = pe + 24 + struct.unpack_from("<H", data, pe + 20)[0]
    name, vsize, va, rsize, raw = struct.unpack_from("<8sIIII", data, sec)
    if name.rstrip(b"\0") != b".text" or va != 0x1000 or raw != 0x1000:
        raise SystemExit("unexpected .text layout; refusing to patch")
    if data[0x1D86:0x1DF0].strip(b"\xcc\x00") and not data[0x1D90:0x1D92] == b"\x4a\xba":
        raise SystemExit("slack area not empty; refusing to patch")
    for lea, (t, entry) in TRAMPS.items():
        disp_off = lea + 3
        cur = struct.unpack_from("<i", data, disp_off)[0]
        target = lea + 7 + cur
        if target not in (entry, t):
            raise SystemExit(f"lea at {lea:#x} points to {target:#x}, expected {entry:#x}")
        code = trampoline(t, entry)
        data[t:t + len(code)] = code
        struct.pack_into("<i", data, disp_off, t - (lea + 7))
    # 64->32: the fast return path (xchg r14,rsp; ljmp *(%r14)) sometimes stays in 64-bit
    # mode under Rosetta (32-bit code then faults with cs=0x2b). Route both copies to the
    # existing full-context iretq path at 0x11af instead.
    for at, jmp in ((0x11A9, b"\xeb\x04\x90\x90\x90\x90"),
                    (0x1292, b"\xe9" + struct.pack("<i", 0x11AF - (0x1292 + 5)) + b"\x90")):
        if data[at:at + 6] not in (FAST_RETURN, jmp):
            raise SystemExit(f"unexpected fast-return bytes at {at:#x}: {data[at:at + 6].hex()}")
        data[at:at + 6] = jmp
    struct.pack_into("<I", data, sec + 8, max(vsize, 0x1000))  # map the slack as part of .text
    orig = path + ".orig"
    try:
        open(orig, "rb").close()
    except FileNotFoundError:
        shutil.copy2(path, orig)
    open(path, "wb").write(data)
    print(f"patched {path}")


if __name__ == "__main__":
    main(sys.argv[1])
