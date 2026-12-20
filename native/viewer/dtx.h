// dtx.h - LithTech DTX texture loader (Combat Arms variant).
//
// Header (164 bytes, shared/src/dtxmgr.h; Combat Arms moved Width/Height
// before Version):
//   0  u32 ResType (0)          4  u16 BaseWidth   6 u16 BaseHeight
//   8  i32 Version (-5)        12  u16 nMipmaps   14 u16 nSections
//  16  i32 IFlags (DTX_*)      20  i32 UserFlags
//  24  u8  Extra[12]: [0] texture group, [1] mips to use, [2] BPPIdent,
//                     [3] non-S3TC mip offset, [4] UI mip offset, [5] priority,
//                     [6..9] detail scale, [10..11] detail angle
//  36  char CommandString[128]
// Then mip levels largest-first, CalcImageSize() bytes each (DXT1: w*h/2,
// DXT3/5: w*h, BPP_32: w*h*4), rows top-to-bottom (D3D order; Metal uses
// the same top-left texture origin, so no flip is needed).  Cube maps
// (DTX_CUBEMAP) store 6 faces, each followed by its mip chain.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace dtx {

enum BPPIdent : uint8_t {
    BPP_8P = 0, BPP_8 = 1, BPP_16 = 2, BPP_32 = 3,
    BPP_S3TC_DXT1 = 4, BPP_S3TC_DXT3 = 5, BPP_S3TC_DXT5 = 6, BPP_32P = 7,
};

enum : uint32_t {
    DTX_FULLBRITE = 1u << 0, DTX_PREFER16BIT = 1u << 1, DTX_MIPSALLOCED = 1u << 2,
    DTX_SECTIONSFIXED = 1u << 3, DTX_NOSYSCACHE = 1u << 6, DTX_PREFER4444 = 1u << 7,
    DTX_PREFER5551 = 1u << 8, DTX_32BITSYSCOPY = 1u << 9, DTX_CUBEMAP = 1u << 10,
    DTX_BUMPMAP = 1u << 11, DTX_LUMBUMPMAP = 1u << 12, DTX_ALPHAONLY = 1u << 13,
};

struct Mip {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> data;   // raw bytes as stored (BC blocks or B,G,R,A)
};

struct Image {
    uint32_t width = 0, height = 0;
    BPPIdent bpp = BPP_32;
    uint32_t flags = 0;
    uint32_t textureGroup = 0;
    std::string command;
    std::vector<Mip> mips;   // face 0 only
    bool isCompressed() const { return bpp == BPP_S3TC_DXT1 || bpp == BPP_S3TC_DXT3 || bpp == BPP_S3TC_DXT5; }
    bool hasAlpha() const { return bpp != BPP_S3TC_DXT1; }
};

const char* bppName(BPPIdent b);
uint32_t calcImageSize(BPPIdent bpp, uint32_t w, uint32_t h);   // CalcImageSize()
uint32_t blockBytes(BPPIdent bpp);                              // 8 / 16 for BC, 0 otherwise

bool load(const std::string& path, Image& out, std::string* err);
bool loadMemory(const uint8_t* data, size_t size, Image& out, std::string* err);

// CPU decode of a mip level to tightly packed RGBA8 (for PNG dumps and
// fallback paths).  Supports DXT1/3/5 and BPP_32.
bool decodeRGBA(const Image& img, size_t mip, std::vector<uint8_t>& rgba);

}  // namespace dtx
