#!/usr/bin/env python3
"""Let MoltenVK accept host-allocation external buffers (needed by Wine's WoW64 Vulkan).

Wine's 32-bit (WoW64) winevulkan creates buffers/images with VkExternalMemory*CreateInfo
(handle type HOST_ALLOCATION) so it can import memory that lives below 4 GB.
MoltenVK's MVKBuffer/MVKImage::initExternalMemory() only accept MTLBUFFER/MTLTEXTURE/
MTLHEAP handle types and fail creation with VK_ERROR_FEATURE_NOT_PRESENT otherwise, even
though the later vkAllocateMemory(VkImportMemoryHostPointerInfoEXT) path works.
This makes unknown handle types a no-op instead of an error (x86_64 slice only;
Wine runs under Rosetta). Re-signs the dylib ad hoc afterwards.

usage: patch_moltenvk.py path/to/libMoltenVK.dylib   (keeps .orig)
"""
import shutil
import struct
import subprocess
import sys

CPU_TYPE_X86_64 = 0x01000007
# MVKBuffer::initExternalMemory, MoltenVK 1.4.0 x86_64 (Gcenx wine-devel 11.18)
JNE_ADDR = 0x75C1B          # jne -> error path at 0x75c65
ERROR_REL, RETURN_REL = 0x48, 0x67   # 0x75c65 - 0x75c1d, 0x75c84 - 0x75c1d
# MVKImage::initExternalMemory: replace the error path's `lea rdx,[msg]` with `jmp return`
IMG_ERR_ADDR = 0x4E0F1
IMG_ERR_ORIG = bytes.fromhex("488d15fbf33400")
IMG_ERR_NEW = b"\xe9" + struct.pack("<i", 0x4E209 - (IMG_ERR_ADDR + 5)) + b"\x90\x90"


def x86_64_slice_offset(data):
    magic = struct.unpack_from(">I", data, 0)[0]
    if magic != 0xCAFEBABE:
        raise SystemExit("not a universal binary")
    n = struct.unpack_from(">I", data, 4)[0]
    for i in range(n):
        cpu, _sub, off, _size, _align = struct.unpack_from(">IIIII", data, 8 + i * 20)
        if cpu == CPU_TYPE_X86_64:
            return off
    raise SystemExit("no x86_64 slice")


def main(path):
    data = bytearray(open(path, "rb").read())
    base = x86_64_slice_offset(data)  # __TEXT starts at vmaddr 0 / fileoff 0 in the slice
    at = base + JNE_ADDR
    op, rel = data[at], data[at + 1]
    if op != 0x75 or rel not in (ERROR_REL, RETURN_REL):
        raise SystemExit(f"unexpected bytes {op:#x} {rel:#x} at {at:#x}; MoltenVK version differs")
    img = base + IMG_ERR_ADDR
    if bytes(data[img:img + 7]) not in (IMG_ERR_ORIG, IMG_ERR_NEW):
        raise SystemExit(f"unexpected image-path bytes at {img:#x}; MoltenVK version differs")
    if rel == RETURN_REL and bytes(data[img:img + 7]) == IMG_ERR_NEW:
        print("already patched")
        return
    try:
        open(path + ".orig", "rb").close()
    except FileNotFoundError:
        shutil.copy2(path, path + ".orig")
    data[at + 1] = RETURN_REL
    data[img:img + 7] = IMG_ERR_NEW
    open(path, "wb").write(data)
    subprocess.run(["codesign", "--force", "-s", "-", path], check=True)
    print(f"patched {path}")


if __name__ == "__main__":
    main(sys.argv[1])
