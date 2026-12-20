// formats.mm - D3DFORMAT <-> Metal mapping, pixel conversion, vertex layouts, ring allocator.
#include "internal.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace d3d9m {

void logf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[d3d9m] ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
}

// ---------------------------------------------------------------------------------------------
// format table
// ---------------------------------------------------------------------------------------------
#define SW(r, g, b, a) MTLTextureSwizzleChannelsMake(MTLTextureSwizzle##r, MTLTextureSwizzle##g, MTLTextureSwizzle##b, MTLTextureSwizzle##a)
#define SWID SW(Red, Green, Blue, Alpha)

static const FormatInfo kFormats[] = {
    // d3d                  mtl                                 bpp blk conv          swizzle                       depth  stncl  rt     alpha
    {D3DFMT_A8R8G8B8,      MTLPixelFormatBGRA8Unorm,           32, 0, CONV_NONE,    SWID,                          false, false, true,  true},
    {D3DFMT_X8R8G8B8,      MTLPixelFormatBGRA8Unorm,           32, 0, CONV_NONE,    SW(Red, Green, Blue, One),     false, false, true,  false},
    {D3DFMT_A8B8G8R8,      MTLPixelFormatRGBA8Unorm,           32, 0, CONV_NONE,    SWID,                          false, false, true,  true},
    {D3DFMT_X8B8G8R8,      MTLPixelFormatRGBA8Unorm,           32, 0, CONV_NONE,    SW(Red, Green, Blue, One),     false, false, true,  false},
    {D3DFMT_R8G8B8,        MTLPixelFormatBGRA8Unorm,           24, 0, CONV_BGRA8,   SWID,                          false, false, false, false},
    {D3DFMT_R5G6B5,        MTLPixelFormatBGRA8Unorm,           16, 0, CONV_BGRA8,   SWID,                          false, false, true,  false},
    {D3DFMT_X1R5G5B5,      MTLPixelFormatBGRA8Unorm,           16, 0, CONV_BGRA8,   SWID,                          false, false, true,  false},
    {D3DFMT_A1R5G5B5,      MTLPixelFormatBGRA8Unorm,           16, 0, CONV_BGRA8,   SWID,                          false, false, true,  true},
    {D3DFMT_A4R4G4B4,      MTLPixelFormatBGRA8Unorm,           16, 0, CONV_BGRA8,   SWID,                          false, false, false, true},
    {D3DFMT_X4R4G4B4,      MTLPixelFormatBGRA8Unorm,           16, 0, CONV_BGRA8,   SWID,                          false, false, false, false},
    {D3DFMT_R3G3B2,        MTLPixelFormatBGRA8Unorm,            8, 0, CONV_BGRA8,   SWID,                          false, false, false, false},
    {D3DFMT_A8R3G3B2,      MTLPixelFormatBGRA8Unorm,           16, 0, CONV_BGRA8,   SWID,                          false, false, false, true},
    {D3DFMT_A4L4,          MTLPixelFormatBGRA8Unorm,            8, 0, CONV_BGRA8,   SWID,                          false, false, false, true},
    {D3DFMT_A8,            MTLPixelFormatR8Unorm,               8, 0, CONV_NONE,    SW(Zero, Zero, Zero, Red),     false, false, true,  true},
    {D3DFMT_L8,            MTLPixelFormatR8Unorm,               8, 0, CONV_NONE,    SW(Red, Red, Red, One),        false, false, false, false},
    {D3DFMT_A8L8,          MTLPixelFormatRG8Unorm,             16, 0, CONV_NONE,    SW(Red, Red, Red, Green),      false, false, false, true},
    {D3DFMT_L16,           MTLPixelFormatR16Unorm,             16, 0, CONV_NONE,    SW(Red, Red, Red, One),        false, false, false, false},
    {D3DFMT_V8U8,          MTLPixelFormatRG8Snorm,             16, 0, CONV_NONE,    SW(Red, Green, One, One),      false, false, false, false},
    {D3DFMT_Q8W8V8U8,      MTLPixelFormatRGBA8Snorm,           32, 0, CONV_NONE,    SWID,                          false, false, false, true},
    {D3DFMT_V16U16,        MTLPixelFormatRG16Snorm,            32, 0, CONV_NONE,    SW(Red, Green, One, One),      false, false, false, false},
    {D3DFMT_X8L8V8U8,      MTLPixelFormatRGBA16Float,          32, 0, CONV_RGBA16F, SWID,                          false, false, false, false},
    {D3DFMT_L6V5U5,        MTLPixelFormatRGBA16Float,          16, 0, CONV_RGBA16F, SWID,                          false, false, false, false},
    {D3DFMT_A2R10G10B10,   MTLPixelFormatBGR10A2Unorm,         32, 0, CONV_NONE,    SWID,                          false, false, true,  true},
    {D3DFMT_A2B10G10R10,   MTLPixelFormatRGB10A2Unorm,         32, 0, CONV_NONE,    SWID,                          false, false, true,  true},
    {D3DFMT_G16R16,        MTLPixelFormatRG16Unorm,            32, 0, CONV_NONE,    SW(Red, Green, One, One),      false, false, true,  false},
    {D3DFMT_A16B16G16R16,  MTLPixelFormatRGBA16Unorm,          64, 0, CONV_NONE,    SWID,                          false, false, true,  true},
    {D3DFMT_R16F,          MTLPixelFormatR16Float,             16, 0, CONV_NONE,    SW(Red, One, One, One),        false, false, true,  false},
    {D3DFMT_G16R16F,       MTLPixelFormatRG16Float,            32, 0, CONV_NONE,    SW(Red, Green, One, One),      false, false, true,  false},
    {D3DFMT_A16B16G16R16F, MTLPixelFormatRGBA16Float,          64, 0, CONV_NONE,    SWID,                          false, false, true,  true},
    {D3DFMT_R32F,          MTLPixelFormatR32Float,             32, 0, CONV_NONE,    SW(Red, One, One, One),        false, false, true,  false},
    {D3DFMT_G32R32F,       MTLPixelFormatRG32Float,            64, 0, CONV_NONE,    SW(Red, Green, One, One),      false, false, true,  false},
    {D3DFMT_A32B32G32R32F, MTLPixelFormatRGBA32Float,         128, 0, CONV_NONE,    SWID,                          false, false, true,  true},
    {D3DFMT_DXT1,          MTLPixelFormatBC1_RGBA,              0, 8, CONV_NONE,    SWID,                          false, false, false, true},
    {D3DFMT_DXT2,          MTLPixelFormatBC2_RGBA,              0, 16, CONV_NONE,   SWID,                          false, false, false, true},
    {D3DFMT_DXT3,          MTLPixelFormatBC2_RGBA,              0, 16, CONV_NONE,   SWID,                          false, false, false, true},
    {D3DFMT_DXT4,          MTLPixelFormatBC3_RGBA,              0, 16, CONV_NONE,   SWID,                          false, false, false, true},
    {D3DFMT_DXT5,          MTLPixelFormatBC3_RGBA,              0, 16, CONV_NONE,   SWID,                          false, false, false, true},
    // Apple GPUs have no 24-bit depth: every depth format becomes Depth32Float_Stencil8.
    {D3DFMT_D16,           MTLPixelFormatDepth32Float_Stencil8, 16, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
    {D3DFMT_D16_LOCKABLE,  MTLPixelFormatDepth32Float_Stencil8, 16, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
    {D3DFMT_D15S1,         MTLPixelFormatDepth32Float_Stencil8, 16, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
    {D3DFMT_D24S8,         MTLPixelFormatDepth32Float_Stencil8, 32, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
    {D3DFMT_D24X8,         MTLPixelFormatDepth32Float_Stencil8, 32, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
    {D3DFMT_D24X4S4,       MTLPixelFormatDepth32Float_Stencil8, 32, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
    {D3DFMT_D24FS8,        MTLPixelFormatDepth32Float_Stencil8, 32, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
    {D3DFMT_D32,           MTLPixelFormatDepth32Float_Stencil8, 32, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
    {D3DFMT_D32F_LOCKABLE, MTLPixelFormatDepth32Float_Stencil8, 32, 0, CONV_NONE,   SWID,                          true,  true,  true,  false},
};

const FormatInfo* formatInfo(D3DFORMAT f) {
    for (const FormatInfo& fi : kFormats)
        if (fi.d3d == f) return &fi;
    return nullptr;
}

bool isIdentitySwizzle(const MTLTextureSwizzleChannels& s) {
    return s.red == MTLTextureSwizzleRed && s.green == MTLTextureSwizzleGreen && s.blue == MTLTextureSwizzleBlue &&
           s.alpha == MTLTextureSwizzleAlpha;
}

UINT d3dPitch(const FormatInfo* fi, UINT width) {
    if (fi->blockBytes) return ((width + 3) / 4) * fi->blockBytes;
    return (width * fi->bitsPerPixel + 7) / 8;
}

UINT d3dRows(const FormatInfo* fi, UINT height) { return fi->blockBytes ? (height + 3) / 4 : height; }

UINT mtlBytesPerPixel(MTLPixelFormat f) {
    switch (f) {
        case MTLPixelFormatR8Unorm: return 1;
        case MTLPixelFormatRG8Unorm:
        case MTLPixelFormatRG8Snorm:
        case MTLPixelFormatR16Unorm:
        case MTLPixelFormatR16Float: return 2;
        case MTLPixelFormatRGBA16Float:
        case MTLPixelFormatRGBA16Unorm:
        case MTLPixelFormatRG32Float: return 8;
        case MTLPixelFormatRGBA32Float: return 16;
        case MTLPixelFormatDepth32Float_Stencil8: return 8;
        default: return 4;
    }
}

static inline uint8_t ex(uint32_t v, int bits) {
    const uint32_t m = (1u << bits) - 1;
    return (uint8_t)((v & m) * 255 / m);
}

static inline uint16_t toHalf(float f) {
    __fp16 h = (__fp16)f;
    uint16_t r;
    memcpy(&r, &h, 2);
    return r;
}
static inline float fromHalf(uint16_t v) {
    __fp16 h;
    memcpy(&h, &v, 2);
    return (float)h;
}

void convertRowToMTL(const FormatInfo* fi, const uint8_t* s, uint8_t* d, UINT n) {
    if (fi->conv == CONV_NONE) {
        memcpy(d, s, (size_t)n * fi->bitsPerPixel / 8);
        return;
    }
    if (fi->conv == CONV_RGBA16F) {
        uint16_t* o = (uint16_t*)d;
        for (UINT i = 0; i < n; i++) {
            float u, v, l = 1.0f;
            if (fi->d3d == D3DFMT_X8L8V8U8) {
                u = (int8_t)s[4 * i + 0] / 127.0f;
                v = (int8_t)s[4 * i + 1] / 127.0f;
                l = s[4 * i + 2] / 255.0f;
            } else {   // L6V5U5: U 5 bits signed, V 5 bits signed, L 6 bits unsigned
                uint16_t p = (uint16_t)(s[2 * i] | s[2 * i + 1] << 8);
                int uu = (int)(p & 31); if (uu >= 16) uu -= 32;
                int vv = (int)((p >> 5) & 31); if (vv >= 16) vv -= 32;
                u = uu / 15.0f;
                v = vv / 15.0f;
                l = ((p >> 10) & 63) / 63.0f;
            }
            o[4 * i + 0] = toHalf(u);
            o[4 * i + 1] = toHalf(v);
            o[4 * i + 2] = toHalf(l);
            o[4 * i + 3] = toHalf(1.0f);
        }
        return;
    }
    for (UINT i = 0; i < n; i++) {
        uint8_t b = 0, g = 0, r = 0, a = 255;
        switch (fi->d3d) {
            case D3DFMT_R8G8B8: b = s[3 * i]; g = s[3 * i + 1]; r = s[3 * i + 2]; break;
            case D3DFMT_R5G6B5: {
                uint16_t p = (uint16_t)(s[2 * i] | s[2 * i + 1] << 8);
                r = ex(p >> 11, 5); g = ex(p >> 5, 6); b = ex(p, 5);
                break;
            }
            case D3DFMT_X1R5G5B5:
            case D3DFMT_A1R5G5B5: {
                uint16_t p = (uint16_t)(s[2 * i] | s[2 * i + 1] << 8);
                r = ex(p >> 10, 5); g = ex(p >> 5, 5); b = ex(p, 5);
                if (fi->d3d == D3DFMT_A1R5G5B5) a = (p & 0x8000) ? 255 : 0;
                break;
            }
            case D3DFMT_A4R4G4B4:
            case D3DFMT_X4R4G4B4: {
                uint16_t p = (uint16_t)(s[2 * i] | s[2 * i + 1] << 8);
                r = ex(p >> 8, 4); g = ex(p >> 4, 4); b = ex(p, 4);
                if (fi->d3d == D3DFMT_A4R4G4B4) a = ex(p >> 12, 4);
                break;
            }
            case D3DFMT_R3G3B2: {
                uint8_t p = s[i];
                r = ex(p >> 5, 3); g = ex(p >> 2, 3); b = ex(p, 2);
                break;
            }
            case D3DFMT_A8R3G3B2: {
                uint16_t p = (uint16_t)(s[2 * i] | s[2 * i + 1] << 8);
                r = ex(p >> 5, 3); g = ex(p >> 2, 3); b = ex(p, 2); a = (uint8_t)(p >> 8);
                break;
            }
            case D3DFMT_A4L4: {
                uint8_t p = s[i];
                r = g = b = ex(p, 4); a = ex(p >> 4, 4);
                break;
            }
            default: break;
        }
        d[4 * i + 0] = b; d[4 * i + 1] = g; d[4 * i + 2] = r; d[4 * i + 3] = a;
    }
}

void convertRowFromMTL(const FormatInfo* fi, const uint8_t* s, uint8_t* d, UINT n) {
    if (fi->conv == CONV_NONE) {
        memcpy(d, s, (size_t)n * fi->bitsPerPixel / 8);
        return;
    }
    if (fi->conv == CONV_RGBA16F) {
        const uint16_t* h = (const uint16_t*)s;
        for (UINT i = 0; i < n; i++) {
            float u = fromHalf(h[4 * i]), v = fromHalf(h[4 * i + 1]), l = fromHalf(h[4 * i + 2]);
            if (fi->d3d == D3DFMT_X8L8V8U8) {
                d[4 * i + 0] = (uint8_t)(int8_t)lrintf(u * 127.0f);
                d[4 * i + 1] = (uint8_t)(int8_t)lrintf(v * 127.0f);
                d[4 * i + 2] = (uint8_t)lrintf(l * 255.0f);
                d[4 * i + 3] = 0;
            } else {
                int uu = (int)lrintf(u * 15.0f) & 31, vv = (int)lrintf(v * 15.0f) & 31, ll = (int)lrintf(l * 63.0f);
                uint16_t p = (uint16_t)(uu | vv << 5 | ll << 10);
                d[2 * i] = (uint8_t)p; d[2 * i + 1] = (uint8_t)(p >> 8);
            }
        }
        return;
    }
    for (UINT i = 0; i < n; i++) {
        const uint32_t b = s[4 * i], g = s[4 * i + 1], r = s[4 * i + 2], a = s[4 * i + 3];
        switch (fi->d3d) {
            case D3DFMT_R8G8B8: d[3 * i] = (uint8_t)b; d[3 * i + 1] = (uint8_t)g; d[3 * i + 2] = (uint8_t)r; break;
            case D3DFMT_R5G6B5: {
                uint16_t p = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
                d[2 * i] = (uint8_t)p; d[2 * i + 1] = (uint8_t)(p >> 8);
                break;
            }
            case D3DFMT_X1R5G5B5:
            case D3DFMT_A1R5G5B5: {
                uint16_t p = (uint16_t)((a >= 128 ? 0x8000 : 0) | (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3));
                d[2 * i] = (uint8_t)p; d[2 * i + 1] = (uint8_t)(p >> 8);
                break;
            }
            case D3DFMT_A4R4G4B4:
            case D3DFMT_X4R4G4B4: {
                uint16_t p = (uint16_t)((a >> 4) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | (b >> 4));
                d[2 * i] = (uint8_t)p; d[2 * i + 1] = (uint8_t)(p >> 8);
                break;
            }
            case D3DFMT_R3G3B2: d[i] = (uint8_t)((r >> 5) << 5 | (g >> 5) << 2 | (b >> 6)); break;
            case D3DFMT_A8R3G3B2: {
                uint16_t p = (uint16_t)(a << 8 | (r >> 5) << 5 | (g >> 5) << 2 | (b >> 6));
                d[2 * i] = (uint8_t)p; d[2 * i + 1] = (uint8_t)(p >> 8);
                break;
            }
            case D3DFMT_A4L4: d[i] = (uint8_t)((a >> 4) << 4 | (r >> 4)); break;
            default: break;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// vertex layouts
// ---------------------------------------------------------------------------------------------
static void setAttr(VertexLayout& L, int slot, uint8_t kind, uint8_t stream, uint16_t offset, MTLVertexFormat f) {
    L.attr[slot].kind = kind;
    L.attr[slot].stream = stream;
    L.attr[slot].offset = offset;
    L.attr[slot].mtlFormat = (uint32_t)f;
    L.streamsUsed |= (uint8_t)(1u << stream);
}

static MTLVertexFormat floatFormat(int n) {
    switch (n) {
        case 1: return MTLVertexFormatFloat;
        case 2: return MTLVertexFormatFloat2;
        case 3: return MTLVertexFormatFloat3;
        default: return MTLVertexFormatFloat4;
    }
}

bool layoutFromFVF(DWORD fvf, VertexLayout& L) {
    memset(&L, 0, sizeof L);
    uint16_t off = 0;
    const DWORD pos = fvf & D3DFVF_POSITION_MASK;
    int betas = 0;
    switch (pos) {
        case D3DFVF_XYZ: setAttr(L, D3D9M_ATTR_POSITION, AK_FLOAT, 0, off, MTLVertexFormatFloat3); off += 12; break;
        case D3DFVF_XYZW: setAttr(L, D3D9M_ATTR_POSITION, AK_FLOAT, 0, off, MTLVertexFormatFloat4); off += 16; break;
        case D3DFVF_XYZRHW:
            setAttr(L, D3D9M_ATTR_POSITION, AK_FLOAT, 0, off, MTLVertexFormatFloat4);
            off += 16;
            L.rhw = 1;
            break;
        case D3DFVF_XYZB1: case D3DFVF_XYZB2: case D3DFVF_XYZB3: case D3DFVF_XYZB4: case D3DFVF_XYZB5:
            setAttr(L, D3D9M_ATTR_POSITION, AK_FLOAT, 0, off, MTLVertexFormatFloat3);
            off += 12;
            betas = (int)(pos - D3DFVF_XYZRHW) / 2;   // XYZB1 (6) -> 1 ... XYZB5 (14) -> 5
            break;
        default: return false;
    }
    if (betas) {
        const bool lastIdx = (fvf & (D3DFVF_LASTBETA_UBYTE4 | D3DFVF_LASTBETA_D3DCOLOR)) != 0;
        const int weights = lastIdx ? betas - 1 : betas;
        if (weights > 0) {
            setAttr(L, D3D9M_ATTR_BLENDWEIGHT, AK_FLOAT, 0, off, floatFormat(weights > 4 ? 4 : weights));
            L.numWeights = (uint8_t)weights;
            off += (uint16_t)(4 * weights);
        }
        if (lastIdx) {
            if (fvf & D3DFVF_LASTBETA_UBYTE4) setAttr(L, D3D9M_ATTR_BLENDINDICES, AK_UINT, 0, off, MTLVertexFormatUChar4);
            else setAttr(L, D3D9M_ATTR_BLENDINDICES, AK_FLOAT, 0, off, MTLVertexFormatUChar4Normalized);
            L.hasIndices = 1;
            off += 4;
        }
    }
    if (fvf & D3DFVF_NORMAL) { setAttr(L, D3D9M_ATTR_NORMAL, AK_FLOAT, 0, off, MTLVertexFormatFloat3); off += 12; }
    if (fvf & D3DFVF_PSIZE) { setAttr(L, D3D9M_ATTR_PSIZE, AK_FLOAT, 0, off, MTLVertexFormatFloat); off += 4; }
    if (fvf & D3DFVF_DIFFUSE) { setAttr(L, D3D9M_ATTR_COLOR0, AK_FLOAT, 0, off, MTLVertexFormatUChar4Normalized_BGRA); off += 4; }
    if (fvf & D3DFVF_SPECULAR) { setAttr(L, D3D9M_ATTR_COLOR1, AK_FLOAT, 0, off, MTLVertexFormatUChar4Normalized_BGRA); off += 4; }
    const int ntc = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    for (int i = 0; i < ntc && i < 8; i++) {
        static const int kComps[4] = {2, 3, 4, 1};   // D3DFVF_TEXTUREFORMAT2/3/4/1
        const int n = kComps[(fvf >> (16 + 2 * i)) & 3];
        setAttr(L, D3D9M_ATTR_TEXCOORD0 + i, AK_FLOAT, 0, off, floatFormat(n));
        L.tcComponents[i] = (uint8_t)n;
        off += (uint16_t)(4 * n);
    }
    L.fvfStride = off;
    return true;
}

bool layoutFromDecl(const D3DVERTEXELEMENT9* el, UINT count, VertexLayout& L) {
    memset(&L, 0, sizeof L);
    for (UINT i = 0; i < count; i++) {
        const D3DVERTEXELEMENT9& e = el[i];
        if (e.Stream >= kMaxStreams) continue;
        int slot = -1;
        switch (e.Usage) {
            case D3DDECLUSAGE_POSITION: if (e.UsageIndex == 0) slot = D3D9M_ATTR_POSITION; break;
            case D3DDECLUSAGE_POSITIONT: slot = D3D9M_ATTR_POSITION; L.rhw = 1; break;
            case D3DDECLUSAGE_BLENDWEIGHT: slot = D3D9M_ATTR_BLENDWEIGHT; break;
            case D3DDECLUSAGE_BLENDINDICES: slot = D3D9M_ATTR_BLENDINDICES; L.hasIndices = 1; break;
            case D3DDECLUSAGE_NORMAL: if (e.UsageIndex == 0) slot = D3D9M_ATTR_NORMAL; break;
            case D3DDECLUSAGE_PSIZE: slot = D3D9M_ATTR_PSIZE; break;
            case D3DDECLUSAGE_COLOR: if (e.UsageIndex < 2) slot = D3D9M_ATTR_COLOR0 + e.UsageIndex; break;
            case D3DDECLUSAGE_TEXCOORD: if (e.UsageIndex < 8) slot = D3D9M_ATTR_TEXCOORD0 + e.UsageIndex; break;
            case D3DDECLUSAGE_TANGENT: slot = D3D9M_ATTR_TANGENT; break;
            case D3DDECLUSAGE_BINORMAL: slot = D3D9M_ATTR_BINORMAL; break;
            default: break;
        }
        if (slot < 0) continue;
        MTLVertexFormat f;
        uint8_t kind = AK_FLOAT;
        int comps = 4;
        switch (e.Type) {
            case D3DDECLTYPE_FLOAT1: f = MTLVertexFormatFloat; comps = 1; break;
            case D3DDECLTYPE_FLOAT2: f = MTLVertexFormatFloat2; comps = 2; break;
            case D3DDECLTYPE_FLOAT3: f = MTLVertexFormatFloat3; comps = 3; break;
            case D3DDECLTYPE_FLOAT4: f = MTLVertexFormatFloat4; break;
            case D3DDECLTYPE_D3DCOLOR: f = MTLVertexFormatUChar4Normalized_BGRA; break;
            case D3DDECLTYPE_UBYTE4: f = MTLVertexFormatUChar4; kind = AK_UINT; break;
            case D3DDECLTYPE_SHORT2: f = MTLVertexFormatShort2; kind = AK_SINT; comps = 2; break;
            case D3DDECLTYPE_SHORT4: f = MTLVertexFormatShort4; kind = AK_SINT; break;
            case D3DDECLTYPE_UBYTE4N: f = MTLVertexFormatUChar4Normalized; break;
            case D3DDECLTYPE_SHORT2N: f = MTLVertexFormatShort2Normalized; comps = 2; break;
            case D3DDECLTYPE_SHORT4N: f = MTLVertexFormatShort4Normalized; break;
            case D3DDECLTYPE_USHORT2N: f = MTLVertexFormatUShort2Normalized; comps = 2; break;
            case D3DDECLTYPE_USHORT4N: f = MTLVertexFormatUShort4Normalized; break;
            case D3DDECLTYPE_UDEC3: f = MTLVertexFormatUInt1010102Normalized; comps = 3; break;   // approx (normalized)
            case D3DDECLTYPE_DEC3N: f = MTLVertexFormatInt1010102Normalized; comps = 3; break;
            case D3DDECLTYPE_FLOAT16_2: f = MTLVertexFormatHalf2; comps = 2; break;
            case D3DDECLTYPE_FLOAT16_4: f = MTLVertexFormatHalf4; break;
            default: continue;
        }
        setAttr(L, slot, kind, (uint8_t)e.Stream, e.Offset, f);
        if (slot >= D3D9M_ATTR_TEXCOORD0 && slot < D3D9M_ATTR_TEXCOORD0 + 8)
            L.tcComponents[slot - D3D9M_ATTR_TEXCOORD0] = (uint8_t)comps;
        if (slot == D3D9M_ATTR_BLENDWEIGHT) L.numWeights = (uint8_t)comps;
    }
    return L.attr[D3D9M_ATTR_POSITION].kind != AK_NONE;
}

// ---------------------------------------------------------------------------------------------
// ring allocator
// ---------------------------------------------------------------------------------------------
void Ring::beginFrame(int slot) {
    slot_ = slot;
    cur_ = 0;
    frameBytes_ = 0;
    for (Chunk& c : chunks_[slot_]) c.used = 0;
}

RingAlloc Ring::alloc(size_t size, size_t align) {
    std::vector<Chunk>& cs = chunks_[slot_];
    for (;;) {
        if (cur_ < cs.size()) {
            Chunk& c = cs[cur_];
            size_t off = (c.used + align - 1) & ~(align - 1);
            if (off + size <= c.size) {
                c.used = off + size;
                frameBytes_ += size;
                RingAlloc a;
                a.buf = c.buf;
                a.offset = off;
                a.ptr = (uint8_t*)c.buf.contents + off;
                return a;
            }
            cur_++;
            continue;
        }
        size_t sz = 4u << 20;
        while (sz < size) sz *= 2;
        Chunk c;
        c.buf = [dev_ newBufferWithLength:sz options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined];
        c.buf.label = @"d3d9m ring";
        c.size = sz;
        c.used = 0;
        cs.push_back(c);
        cur_ = cs.size() - 1;
    }
}

}  // namespace d3d9m
