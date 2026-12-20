// dtx.cpp - see dtx.h.
#include "dtx.h"

#include <algorithm>
#include <cstring>

#include "util.h"

namespace dtx {

static const size_t kHeaderSize = 164;

const char* bppName(BPPIdent b) {
    switch (b) {
        case BPP_8P: return "BPP_8P";
        case BPP_8: return "BPP_8";
        case BPP_16: return "BPP_16";
        case BPP_32: return "BPP_32";
        case BPP_S3TC_DXT1: return "DXT1";
        case BPP_S3TC_DXT3: return "DXT3";
        case BPP_S3TC_DXT5: return "DXT5";
        case BPP_32P: return "BPP_32P";
    }
    return "?";
}

uint32_t calcImageSize(BPPIdent bpp, uint32_t w, uint32_t h) {
    switch (bpp) {
        case BPP_S3TC_DXT1: return (w * h) >> 1;
        case BPP_S3TC_DXT3:
        case BPP_S3TC_DXT5: return w * h;
        case BPP_8P:
        case BPP_8: return w * h;
        case BPP_16: return w * h * 2;
        default: return w * h * 4;
    }
}

uint32_t blockBytes(BPPIdent bpp) {
    return bpp == BPP_S3TC_DXT1 ? 8 : (bpp == BPP_S3TC_DXT3 || bpp == BPP_S3TC_DXT5) ? 16 : 0;
}

bool loadMemory(const uint8_t* d, size_t size, Image& out, std::string* err) {
    auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
    if (size < kHeaderSize) return fail("file too small");
    auto u16 = [&](size_t o) { uint16_t v; std::memcpy(&v, d + o, 2); return v; };
    auto u32 = [&](size_t o) { uint32_t v; std::memcpy(&v, d + o, 4); return v; };
    uint32_t resType = u32(0);
    uint32_t w = u16(4), h = u16(6);
    int32_t version = (int32_t)u32(8);
    uint32_t nMips = u16(12);
    uint32_t flags = u32(16);
    const uint8_t* extra = d + 24;
    if (resType != 0) return fail("not a DTX (restype " + std::to_string(resType) + ")");
    if (version != -5) return fail("unsupported DTX version " + std::to_string(version));
    if (nMips == 0 || nMips > 8) return fail("bad mip count " + std::to_string(nMips));
    if (!w || !h) return fail("zero size");
    out = Image();
    out.width = w;
    out.height = h;
    out.flags = flags;
    out.textureGroup = extra[0];
    out.bpp = extra[2] == 0 ? BPP_32 : (BPPIdent)extra[2];   // GetBPPIdent()
    out.command.assign((const char*)d + 36, strnlen((const char*)d + 36, 128));
    if (out.bpp == BPP_8P || out.bpp == BPP_32P || out.bpp == BPP_8 || out.bpp == BPP_16)
        return fail(std::string("unsupported pixel format ") + bppName(out.bpp));
    size_t pos = kHeaderSize;
    uint32_t mw = w, mh = h;
    for (uint32_t i = 0; i < nMips; i++) {
        uint32_t sz = calcImageSize(out.bpp, mw, mh);
        if (pos + sz > size) {
            if (i == 0) return fail("truncated mip 0");
            break;
        }
        Mip m;
        m.width = mw;
        m.height = mh;
        m.data.assign(d + pos, d + pos + sz);
        out.mips.push_back(std::move(m));
        pos += sz;
        mw = std::max(1u, mw / 2);
        mh = std::max(1u, mh / 2);
    }
    return true;
}

bool load(const std::string& path, Image& out, std::string* err) {
    std::vector<uint8_t> buf;
    if (!util::readFile(path, buf)) {
        if (err) *err = "cannot read " + path;
        return false;
    }
    return loadMemory(buf.data(), buf.size(), out, err);
}

// ---------------------------------------------------------------------------
// BC decode
static void rgb565(uint16_t c, uint8_t out[3]) {
    out[0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
    out[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
    out[2] = (uint8_t)((c & 31) * 255 / 31);
}

static void decodeColorBlock(const uint8_t* b, bool dxt1, uint8_t px[16][4]) {
    uint16_t c0 = (uint16_t)(b[0] | b[1] << 8), c1 = (uint16_t)(b[2] | b[3] << 8);
    uint8_t pal[4][4];
    rgb565(c0, pal[0]);
    rgb565(c1, pal[1]);
    pal[0][3] = pal[1][3] = 255;
    if (c0 > c1 || !dxt1) {
        for (int k = 0; k < 3; k++) {
            pal[2][k] = (uint8_t)((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = (uint8_t)((pal[0][k] + 2 * pal[1][k]) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; k++) {
            pal[2][k] = (uint8_t)((pal[0][k] + pal[1][k]) / 2);
            pal[3][k] = 0;
        }
        pal[2][3] = 255;
        pal[3][3] = 0;
    }
    uint32_t bits = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    for (int i = 0; i < 16; i++) std::memcpy(px[i], pal[(bits >> (2 * i)) & 3], 4);
}

bool decodeRGBA(const Image& img, size_t mipIndex, std::vector<uint8_t>& rgba) {
    if (mipIndex >= img.mips.size()) return false;
    const Mip& m = img.mips[mipIndex];
    const uint32_t w = m.width, h = m.height;
    rgba.assign((size_t)w * h * 4, 255);
    if (img.bpp == BPP_32) {
        // A8R8G8B8 little endian -> bytes B,G,R,A
        for (size_t i = 0; i < (size_t)w * h; i++) {
            rgba[4 * i + 0] = m.data[4 * i + 2];
            rgba[4 * i + 1] = m.data[4 * i + 1];
            rgba[4 * i + 2] = m.data[4 * i + 0];
            rgba[4 * i + 3] = m.data[4 * i + 3];
        }
        return true;
    }
    if (!img.isCompressed()) return false;
    const uint32_t bb = blockBytes(img.bpp);
    const uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (uint32_t by = 0; by < bh; by++)
        for (uint32_t bx = 0; bx < bw; bx++) {
            size_t off = ((size_t)by * bw + bx) * bb;
            if (off + bb > m.data.size()) return true;   // tiny mips stored short
            const uint8_t* b = m.data.data() + off;
            uint8_t px[16][4];
            if (img.bpp == BPP_S3TC_DXT1) {
                decodeColorBlock(b, true, px);
            } else {
                decodeColorBlock(b + 8, false, px);
                if (img.bpp == BPP_S3TC_DXT3) {
                    for (int i = 0; i < 16; i++) {
                        uint8_t a = (b[i / 2] >> ((i & 1) * 4)) & 15;
                        px[i][3] = (uint8_t)(a * 17);
                    }
                } else {
                    uint8_t a0 = b[0], a1 = b[1], ap[8];
                    ap[0] = a0;
                    ap[1] = a1;
                    if (a0 > a1) {
                        for (int k = 1; k < 7; k++) ap[k + 1] = (uint8_t)(((7 - k) * a0 + k * a1) / 7);
                    } else {
                        for (int k = 1; k < 5; k++) ap[k + 1] = (uint8_t)(((5 - k) * a0 + k * a1) / 5);
                        ap[6] = 0;
                        ap[7] = 255;
                    }
                    uint64_t bits = 0;
                    for (int k = 0; k < 6; k++) bits |= (uint64_t)b[2 + k] << (8 * k);
                    for (int i = 0; i < 16; i++) px[i][3] = ap[(bits >> (3 * i)) & 7];
                }
            }
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++) {
                    uint32_t X = bx * 4 + x, Y = by * 4 + y;
                    if (X < w && Y < h) std::memcpy(&rgba[((size_t)Y * w + X) * 4], px[y * 4 + x], 4);
                }
        }
    return true;
}

}  // namespace dtx
