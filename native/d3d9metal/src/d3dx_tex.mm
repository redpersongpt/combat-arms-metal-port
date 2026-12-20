// d3dx_tex.mm - D3DX texture I/O on top of d3d9metal: image decoding (ImageIO + own DDS reader),
// D3DXLoadSurfaceFrom* (format conversion, DXT decode/encode, rect scaling, color key),
// D3DXCreateTextureFromFile*, D3DXGetImageInfo*, D3DXFilterTexture, D3DXSave*ToFile*
// (PNG/JPG via ImageIO, BMP/TGA/DDS/HDR written directly).
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "d3d9m_d3dx.h"
#include "internal.h"

using namespace d3d9m;

namespace {

// =============================================================================================
// pixel formats
// =============================================================================================
struct Px { float r, g, b, a; };

struct FmtDesc {
    int bytes;   // bytes per pixel (0 for block formats)
    int block;   // bytes per 4x4 block (DXT)
};

FmtDesc fmtDesc(D3DFORMAT f) {
    switch (f) {
        case D3DFMT_DXT1: return {0, 8};
        case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: return {0, 16};
        case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8:
        case D3DFMT_G16R16: case D3DFMT_A2R10G10B10: case D3DFMT_A2B10G10R10: case D3DFMT_G16R16F:
        case D3DFMT_R32F: case D3DFMT_Q8W8V8U8: case D3DFMT_V16U16: case D3DFMT_X8L8V8U8: return {4, 0};
        case D3DFMT_R8G8B8: return {3, 0};
        case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4:
        case D3DFMT_X4R4G4B4: case D3DFMT_A8R3G3B2: case D3DFMT_A8L8: case D3DFMT_L16: case D3DFMT_V8U8:
        case D3DFMT_R16F: case D3DFMT_L6V5U5: return {2, 0};
        case D3DFMT_A8: case D3DFMT_L8: case D3DFMT_A4L4: case D3DFMT_R3G3B2: return {1, 0};
        case D3DFMT_A16B16G16R16: case D3DFMT_A16B16G16R16F: case D3DFMT_G32R32F: return {8, 0};
        case D3DFMT_A32B32G32R32F: return {16, 0};
        default: return {0, 0};
    }
}
bool isBlock(D3DFORMAT f) { return fmtDesc(f).block != 0; }
bool supported(D3DFORMAT f) { const FmtDesc d = fmtDesc(f); return d.bytes || d.block; }
size_t rowBytes(D3DFORMAT f, UINT w) {
    const FmtDesc d = fmtDesc(f);
    return d.block ? (size_t)((w + 3) / 4) * d.block : (size_t)w * d.bytes;
}

inline float un(uint32_t v, int bits) { return (float)v / (float)((1u << bits) - 1); }
inline uint32_t enc(float v, int bits) {
    const float m = (float)((1u << bits) - 1);
    v = std::min(1.0f, std::max(0.0f, v));
    return (uint32_t)(v * m + 0.5f);
}
inline float sn8(uint8_t v) { return std::max(-1.0f, (int8_t)v / 127.0f); }
inline uint8_t esn8(float v) { v = std::min(1.0f, std::max(-1.0f, v)); return (uint8_t)(int8_t)lrintf(v * 127.0f); }
inline float sn16(uint16_t v) { return std::max(-1.0f, (int16_t)v / 32767.0f); }
inline uint16_t esn16(float v) { v = std::min(1.0f, std::max(-1.0f, v)); return (uint16_t)(int16_t)lrintf(v * 32767.0f); }

float half2f(uint16_t h) {
    const uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
    float v;
    if (e == 0) v = ldexpf((float)m, -24);
    else if (e == 31) v = m ? NAN : INFINITY;
    else v = ldexpf((float)(m | 1024), (int)e - 25);
    return s ? -v : v;
}
uint16_t f2half(float f) {
    __fp16 h = (__fp16)f;
    uint16_t r;
    memcpy(&r, &h, 2);
    return r;
}
inline float lum(const Px& p) { return p.r * 0.2125f + p.g * 0.7154f + p.b * 0.0721f; }

template <class T> T rd(const uint8_t* p) { T v; memcpy(&v, p, sizeof v); return v; }
template <class T> void wr(uint8_t* p, T v) { memcpy(p, &v, sizeof v); }

Px decodePixel(D3DFORMAT f, const uint8_t* p) {
    Px o = {0, 0, 0, 1};
    switch (f) {
        case D3DFMT_A8R8G8B8: o = {p[2] / 255.f, p[1] / 255.f, p[0] / 255.f, p[3] / 255.f}; break;
        case D3DFMT_X8R8G8B8: o = {p[2] / 255.f, p[1] / 255.f, p[0] / 255.f, 1}; break;
        case D3DFMT_A8B8G8R8: o = {p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, p[3] / 255.f}; break;
        case D3DFMT_X8B8G8R8: o = {p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, 1}; break;
        case D3DFMT_R8G8B8: o = {p[2] / 255.f, p[1] / 255.f, p[0] / 255.f, 1}; break;
        case D3DFMT_R5G6B5: { uint16_t v = rd<uint16_t>(p); o = {un(v >> 11, 5), un((v >> 5) & 63, 6), un(v & 31, 5), 1}; break; }
        case D3DFMT_X1R5G5B5: { uint16_t v = rd<uint16_t>(p); o = {un((v >> 10) & 31, 5), un((v >> 5) & 31, 5), un(v & 31, 5), 1}; break; }
        case D3DFMT_A1R5G5B5: { uint16_t v = rd<uint16_t>(p); o = {un((v >> 10) & 31, 5), un((v >> 5) & 31, 5), un(v & 31, 5), (float)(v >> 15)}; break; }
        case D3DFMT_A4R4G4B4: { uint16_t v = rd<uint16_t>(p); o = {un((v >> 8) & 15, 4), un((v >> 4) & 15, 4), un(v & 15, 4), un(v >> 12, 4)}; break; }
        case D3DFMT_X4R4G4B4: { uint16_t v = rd<uint16_t>(p); o = {un((v >> 8) & 15, 4), un((v >> 4) & 15, 4), un(v & 15, 4), 1}; break; }
        case D3DFMT_R3G3B2: { uint8_t v = p[0]; o = {un(v >> 5, 3), un((v >> 2) & 7, 3), un(v & 3, 2), 1}; break; }
        case D3DFMT_A8R3G3B2: { uint16_t v = rd<uint16_t>(p); o = {un((v >> 5) & 7, 3), un((v >> 2) & 7, 3), un(v & 3, 2), un(v >> 8, 8)}; break; }
        case D3DFMT_A8: o = {0, 0, 0, p[0] / 255.f}; break;
        case D3DFMT_L8: o = {p[0] / 255.f, p[0] / 255.f, p[0] / 255.f, 1}; break;
        case D3DFMT_A8L8: o = {p[0] / 255.f, p[0] / 255.f, p[0] / 255.f, p[1] / 255.f}; break;
        case D3DFMT_A4L4: o = {un(p[0] & 15, 4), un(p[0] & 15, 4), un(p[0] & 15, 4), un(p[0] >> 4, 4)}; break;
        case D3DFMT_L16: { float l = un(rd<uint16_t>(p), 16); o = {l, l, l, 1}; break; }
        case D3DFMT_G16R16: { uint32_t v = rd<uint32_t>(p); o = {un(v & 0xFFFF, 16), un(v >> 16, 16), 1, 1}; break; }
        case D3DFMT_A16B16G16R16: {
            o = {un(rd<uint16_t>(p), 16), un(rd<uint16_t>(p + 2), 16), un(rd<uint16_t>(p + 4), 16), un(rd<uint16_t>(p + 6), 16)};
            break;
        }
        case D3DFMT_A2R10G10B10: { uint32_t v = rd<uint32_t>(p); o = {un((v >> 20) & 1023, 10), un((v >> 10) & 1023, 10), un(v & 1023, 10), un(v >> 30, 2)}; break; }
        case D3DFMT_A2B10G10R10: { uint32_t v = rd<uint32_t>(p); o = {un(v & 1023, 10), un((v >> 10) & 1023, 10), un((v >> 20) & 1023, 10), un(v >> 30, 2)}; break; }
        case D3DFMT_R16F: o = {half2f(rd<uint16_t>(p)), 1, 1, 1}; break;
        case D3DFMT_G16R16F: o = {half2f(rd<uint16_t>(p)), half2f(rd<uint16_t>(p + 2)), 1, 1}; break;
        case D3DFMT_A16B16G16R16F:
            o = {half2f(rd<uint16_t>(p)), half2f(rd<uint16_t>(p + 2)), half2f(rd<uint16_t>(p + 4)), half2f(rd<uint16_t>(p + 6))};
            break;
        case D3DFMT_R32F: o = {rd<float>(p), 1, 1, 1}; break;
        case D3DFMT_G32R32F: o = {rd<float>(p), rd<float>(p + 4), 1, 1}; break;
        case D3DFMT_A32B32G32R32F: o = {rd<float>(p), rd<float>(p + 4), rd<float>(p + 8), rd<float>(p + 12)}; break;
        case D3DFMT_V8U8: o = {sn8(p[0]), sn8(p[1]), 1, 1}; break;
        case D3DFMT_Q8W8V8U8: o = {sn8(p[0]), sn8(p[1]), sn8(p[2]), sn8(p[3])}; break;
        case D3DFMT_X8L8V8U8: o = {sn8(p[0]), sn8(p[1]), p[2] / 255.f, 1}; break;
        case D3DFMT_V16U16: o = {sn16(rd<uint16_t>(p)), sn16(rd<uint16_t>(p + 2)), 1, 1}; break;
        default: break;
    }
    return o;
}

void encodePixel(D3DFORMAT f, const Px& c, uint8_t* p) {
    switch (f) {
        case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
            p[0] = (uint8_t)enc(c.b, 8); p[1] = (uint8_t)enc(c.g, 8); p[2] = (uint8_t)enc(c.r, 8);
            p[3] = f == D3DFMT_X8R8G8B8 ? 255 : (uint8_t)enc(c.a, 8);
            break;
        case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8:
            p[0] = (uint8_t)enc(c.r, 8); p[1] = (uint8_t)enc(c.g, 8); p[2] = (uint8_t)enc(c.b, 8);
            p[3] = f == D3DFMT_X8B8G8R8 ? 255 : (uint8_t)enc(c.a, 8);
            break;
        case D3DFMT_R8G8B8: p[0] = (uint8_t)enc(c.b, 8); p[1] = (uint8_t)enc(c.g, 8); p[2] = (uint8_t)enc(c.r, 8); break;
        case D3DFMT_R5G6B5: wr<uint16_t>(p, (uint16_t)(enc(c.r, 5) << 11 | enc(c.g, 6) << 5 | enc(c.b, 5))); break;
        case D3DFMT_X1R5G5B5: wr<uint16_t>(p, (uint16_t)(0x8000 | enc(c.r, 5) << 10 | enc(c.g, 5) << 5 | enc(c.b, 5))); break;
        case D3DFMT_A1R5G5B5: wr<uint16_t>(p, (uint16_t)((c.a >= 0.5f ? 0x8000 : 0) | enc(c.r, 5) << 10 | enc(c.g, 5) << 5 | enc(c.b, 5))); break;
        case D3DFMT_A4R4G4B4: wr<uint16_t>(p, (uint16_t)(enc(c.a, 4) << 12 | enc(c.r, 4) << 8 | enc(c.g, 4) << 4 | enc(c.b, 4))); break;
        case D3DFMT_X4R4G4B4: wr<uint16_t>(p, (uint16_t)(0xF000 | enc(c.r, 4) << 8 | enc(c.g, 4) << 4 | enc(c.b, 4))); break;
        case D3DFMT_R3G3B2: p[0] = (uint8_t)(enc(c.r, 3) << 5 | enc(c.g, 3) << 2 | enc(c.b, 2)); break;
        case D3DFMT_A8R3G3B2: wr<uint16_t>(p, (uint16_t)(enc(c.a, 8) << 8 | enc(c.r, 3) << 5 | enc(c.g, 3) << 2 | enc(c.b, 2))); break;
        case D3DFMT_A8: p[0] = (uint8_t)enc(c.a, 8); break;
        case D3DFMT_L8: p[0] = (uint8_t)enc(lum(c), 8); break;
        case D3DFMT_A8L8: p[0] = (uint8_t)enc(lum(c), 8); p[1] = (uint8_t)enc(c.a, 8); break;
        case D3DFMT_A4L4: p[0] = (uint8_t)(enc(c.a, 4) << 4 | enc(lum(c), 4)); break;
        case D3DFMT_L16: wr<uint16_t>(p, (uint16_t)enc(lum(c), 16)); break;
        case D3DFMT_G16R16: wr<uint32_t>(p, enc(c.r, 16) | enc(c.g, 16) << 16); break;
        case D3DFMT_A16B16G16R16:
            wr<uint16_t>(p, (uint16_t)enc(c.r, 16)); wr<uint16_t>(p + 2, (uint16_t)enc(c.g, 16));
            wr<uint16_t>(p + 4, (uint16_t)enc(c.b, 16)); wr<uint16_t>(p + 6, (uint16_t)enc(c.a, 16));
            break;
        case D3DFMT_A2R10G10B10: wr<uint32_t>(p, enc(c.a, 2) << 30 | enc(c.r, 10) << 20 | enc(c.g, 10) << 10 | enc(c.b, 10)); break;
        case D3DFMT_A2B10G10R10: wr<uint32_t>(p, enc(c.a, 2) << 30 | enc(c.b, 10) << 20 | enc(c.g, 10) << 10 | enc(c.r, 10)); break;
        case D3DFMT_R16F: wr<uint16_t>(p, f2half(c.r)); break;
        case D3DFMT_G16R16F: wr<uint16_t>(p, f2half(c.r)); wr<uint16_t>(p + 2, f2half(c.g)); break;
        case D3DFMT_A16B16G16R16F:
            wr<uint16_t>(p, f2half(c.r)); wr<uint16_t>(p + 2, f2half(c.g));
            wr<uint16_t>(p + 4, f2half(c.b)); wr<uint16_t>(p + 6, f2half(c.a));
            break;
        case D3DFMT_R32F: wr<float>(p, c.r); break;
        case D3DFMT_G32R32F: wr<float>(p, c.r); wr<float>(p + 4, c.g); break;
        case D3DFMT_A32B32G32R32F: wr<float>(p, c.r); wr<float>(p + 4, c.g); wr<float>(p + 8, c.b); wr<float>(p + 12, c.a); break;
        case D3DFMT_V8U8: p[0] = esn8(c.r); p[1] = esn8(c.g); break;
        case D3DFMT_Q8W8V8U8: p[0] = esn8(c.r); p[1] = esn8(c.g); p[2] = esn8(c.b); p[3] = esn8(c.a); break;
        case D3DFMT_X8L8V8U8: p[0] = esn8(c.r); p[1] = esn8(c.g); p[2] = (uint8_t)enc(c.b, 8); p[3] = 255; break;
        case D3DFMT_V16U16: wr<uint16_t>(p, esn16(c.r)); wr<uint16_t>(p + 2, esn16(c.g)); break;
        default: break;
    }
}

// ---- DXT ----
void rgb565(uint16_t v, float c[3]) { c[0] = un(v >> 11, 5); c[1] = un((v >> 5) & 63, 6); c[2] = un(v & 31, 5); }

void decodeColorBlock(const uint8_t* b, Px out[16], bool dxt1) {
    const uint16_t c0 = rd<uint16_t>(b), c1 = rd<uint16_t>(b + 2);
    float p[4][4];
    rgb565(c0, p[0]);
    rgb565(c1, p[1]);
    p[0][3] = p[1][3] = 1;
    if (!dxt1 || c0 > c1) {
        for (int k = 0; k < 3; k++) {
            p[2][k] = (2 * p[0][k] + p[1][k]) / 3;
            p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
        }
        p[2][3] = p[3][3] = 1;
    } else {
        for (int k = 0; k < 3; k++) {
            p[2][k] = (p[0][k] + p[1][k]) / 2;
            p[3][k] = 0;
        }
        p[2][3] = 1;
        p[3][3] = 0;
    }
    const uint32_t idx = rd<uint32_t>(b + 4);
    for (int i = 0; i < 16; i++) {
        const int s = (idx >> (2 * i)) & 3;
        out[i] = {p[s][0], p[s][1], p[s][2], p[s][3]};
    }
}

void decodeBlock(D3DFORMAT f, const uint8_t* b, Px out[16]) {
    if (f == D3DFMT_DXT1) {
        decodeColorBlock(b, out, true);
        return;
    }
    decodeColorBlock(b + 8, out, false);
    if (f == D3DFMT_DXT2 || f == D3DFMT_DXT3) {
        for (int i = 0; i < 16; i++) out[i].a = un((b[i / 2] >> ((i & 1) * 4)) & 15, 4);
    } else {
        float a[8];
        a[0] = b[0] / 255.f;
        a[1] = b[1] / 255.f;
        if (b[0] > b[1]) {
            for (int i = 1; i < 7; i++) a[i + 1] = ((7 - i) * a[0] + i * a[1]) / 7;
        } else {
            for (int i = 1; i < 5; i++) a[i + 1] = ((5 - i) * a[0] + i * a[1]) / 5;
            a[6] = 0;
            a[7] = 1;
        }
        uint64_t bits = 0;
        for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
        for (int i = 0; i < 16; i++) out[i].a = a[(bits >> (3 * i)) & 7];
    }
}

uint16_t to565(const float c[3]) { return (uint16_t)(enc(c[0], 5) << 11 | enc(c[1], 6) << 5 | enc(c[2], 5)); }

// Range-fit encoder: endpoints along the principal axis (power iteration), nearest index.
void encodeColorBlock(const Px in[16], uint8_t* b, bool dxt1) {
    bool transparent = false;
    if (dxt1)
        for (int i = 0; i < 16; i++) transparent |= in[i].a < 0.5f;
    float mean[3] = {0, 0, 0};
    int n = 0;
    for (int i = 0; i < 16; i++) {
        if (transparent && in[i].a < 0.5f) continue;
        mean[0] += in[i].r; mean[1] += in[i].g; mean[2] += in[i].b;
        n++;
    }
    if (n) for (float& m : mean) m /= n;
    float cov[6] = {0};
    for (int i = 0; i < 16; i++) {
        if (transparent && in[i].a < 0.5f) continue;
        const float d[3] = {in[i].r - mean[0], in[i].g - mean[1], in[i].b - mean[2]};
        cov[0] += d[0] * d[0]; cov[1] += d[0] * d[1]; cov[2] += d[0] * d[2];
        cov[3] += d[1] * d[1]; cov[4] += d[1] * d[2]; cov[5] += d[2] * d[2];
    }
    float ax[3] = {1, 1, 1};
    for (int it = 0; it < 8; it++) {
        const float x = cov[0] * ax[0] + cov[1] * ax[1] + cov[2] * ax[2];
        const float y = cov[1] * ax[0] + cov[3] * ax[1] + cov[4] * ax[2];
        const float z = cov[2] * ax[0] + cov[4] * ax[1] + cov[5] * ax[2];
        const float l = sqrtf(x * x + y * y + z * z);
        if (l < 1e-12f) break;
        ax[0] = x / l; ax[1] = y / l; ax[2] = z / l;
    }
    float tmin = 1e9f, tmax = -1e9f;
    for (int i = 0; i < 16; i++) {
        if (transparent && in[i].a < 0.5f) continue;
        const float t = (in[i].r - mean[0]) * ax[0] + (in[i].g - mean[1]) * ax[1] + (in[i].b - mean[2]) * ax[2];
        tmin = std::min(tmin, t);
        tmax = std::max(tmax, t);
    }
    if (!n) tmin = tmax = 0;
    float e0[3], e1[3];
    for (int k = 0; k < 3; k++) {
        e0[k] = std::min(1.0f, std::max(0.0f, mean[k] + ax[k] * tmax));
        e1[k] = std::min(1.0f, std::max(0.0f, mean[k] + ax[k] * tmin));
    }
    uint16_t c0 = to565(e0), c1 = to565(e1);
    if (transparent) {
        if (c0 > c1) std::swap(c0, c1);   // c0 <= c1: 3-colour + transparent mode
    } else {
        if (c0 < c1) std::swap(c0, c1);
        if (c0 == c1) {
            if (c1 > 0) c1--;
            else c0++;
        }
    }
    wr<uint16_t>(b, c0);
    wr<uint16_t>(b + 2, c1);
    // palette as the decoder sees it
    uint8_t tmp[8];
    memcpy(tmp, b, 4);
    memset(tmp + 4, 0, 4);
    Px pal[4];
    for (int s = 0; s < 4; s++) {
        wr<uint32_t>(tmp + 4, (uint32_t)s * 0x55555555u);
        Px blk[16];
        decodeColorBlock(tmp, blk, dxt1);
        pal[s] = blk[0];
    }
    uint32_t idx = 0;
    for (int i = 0; i < 16; i++) {
        int best = 0;
        float bd = 1e9f;
        for (int s = 0; s < 4; s++) {
            if (transparent && s == 3) continue;
            const float dr = in[i].r - pal[s].r, dg = in[i].g - pal[s].g, db = in[i].b - pal[s].b;
            const float d = dr * dr + dg * dg + db * db;
            if (d < bd) { bd = d; best = s; }
        }
        if (transparent && in[i].a < 0.5f) best = 3;
        idx |= (uint32_t)best << (2 * i);
    }
    wr<uint32_t>(b + 4, idx);
}

void encodeBlock(D3DFORMAT f, const Px in[16], uint8_t* b) {
    if (f == D3DFMT_DXT1) {
        encodeColorBlock(in, b, true);
        return;
    }
    encodeColorBlock(in, b + 8, false);
    if (f == D3DFMT_DXT2 || f == D3DFMT_DXT3) {
        memset(b, 0, 8);
        for (int i = 0; i < 16; i++) b[i / 2] |= (uint8_t)(enc(in[i].a, 4) << ((i & 1) * 4));
        return;
    }
    float amin = 1, amax = 0;
    for (int i = 0; i < 16; i++) { amin = std::min(amin, in[i].a); amax = std::max(amax, in[i].a); }
    uint8_t a0 = (uint8_t)enc(amax, 8), a1 = (uint8_t)enc(amin, 8);
    if (a0 == a1) { if (a0 < 255) a0++; else a1--; }
    b[0] = a0;
    b[1] = a1;
    float pal[8];
    pal[0] = a0 / 255.f;
    pal[1] = a1 / 255.f;
    for (int i = 1; i < 7; i++) pal[i + 1] = ((7 - i) * pal[0] + i * pal[1]) / 7;
    uint64_t bits = 0;
    for (int i = 0; i < 16; i++) {
        int best = 0;
        float bd = 1e9f;
        for (int s = 0; s < 8; s++) {
            const float d = fabsf(in[i].a - pal[s]);
            if (d < bd) { bd = d; best = s; }
        }
        bits |= (uint64_t)best << (3 * i);
    }
    for (int i = 0; i < 6; i++) b[2 + i] = (uint8_t)(bits >> (8 * i));
}

// =============================================================================================
// float images
// =============================================================================================
struct FImage {
    UINT w = 0, h = 0;
    std::vector<Px> px;
    Px& at(UINT x, UINT y) { return px[(size_t)y * w + x]; }
    const Px& at(UINT x, UINT y) const { return px[(size_t)y * w + x]; }
};

// Decode the rect r of a memory image (pitch = bytes per row, or per block row for DXT).
bool decodeRect(const uint8_t* src, D3DFORMAT f, UINT pitch, const RECT& r, FImage& out) {
    if (!supported(f) || r.right <= r.left || r.bottom <= r.top) return false;
    out.w = (UINT)(r.right - r.left);
    out.h = (UINT)(r.bottom - r.top);
    out.px.assign((size_t)out.w * out.h, Px{0, 0, 0, 1});
    if (isBlock(f)) {
        const int bb = fmtDesc(f).block;
        for (LONG by = r.top / 4; by * 4 < r.bottom; by++)
            for (LONG bx = r.left / 4; bx * 4 < r.right; bx++) {
                Px blk[16];
                decodeBlock(f, src + (size_t)by * pitch + (size_t)bx * bb, blk);
                for (int i = 0; i < 16; i++) {
                    const LONG x = bx * 4 + (i & 3), y = by * 4 + i / 4;
                    if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) out.at(x - r.left, y - r.top) = blk[i];
                }
            }
        return true;
    }
    const int bp = fmtDesc(f).bytes;
    for (UINT y = 0; y < out.h; y++) {
        const uint8_t* row = src + (size_t)(r.top + y) * pitch + (size_t)r.left * bp;
        for (UINT x = 0; x < out.w; x++) out.at(x, y) = decodePixel(f, row + (size_t)x * bp);
    }
    return true;
}

// Encode img into memory at rect r (block formats: r must be block aligned or reach the edge).
void encodeRect(uint8_t* dst, D3DFORMAT f, UINT pitch, const RECT& r, const FImage& img) {
    if (isBlock(f)) {
        const int bb = fmtDesc(f).block;
        for (LONG by = r.top / 4; by * 4 < r.bottom; by++)
            for (LONG bx = r.left / 4; bx * 4 < r.right; bx++) {
                Px blk[16];
                uint8_t* b = dst + (size_t)by * pitch + (size_t)bx * bb;
                decodeBlock(f, b, blk);   // keep pixels outside the rect
                for (int i = 0; i < 16; i++) {
                    LONG x = bx * 4 + (i & 3), y = by * 4 + i / 4;
                    if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) blk[i] = img.at(x - r.left, y - r.top);
                    else if (x >= r.right || y >= r.bottom) {   // replicate edge pixels into padding
                        x = std::min<LONG>(x, r.right - 1);
                        y = std::min<LONG>(y, r.bottom - 1);
                        if (x >= r.left && y >= r.top) blk[i] = img.at(x - r.left, y - r.top);
                    }
                }
                encodeBlock(f, blk, b);
            }
        return;
    }
    const int bp = fmtDesc(f).bytes;
    for (UINT y = 0; y < img.h; y++) {
        uint8_t* row = dst + (size_t)(r.top + y) * pitch + (size_t)r.left * bp;
        for (UINT x = 0; x < img.w; x++) encodePixel(f, img.at(x, y), row + (size_t)x * bp);
    }
}

Px lerpPx(const Px& a, const Px& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

// D3DX filters: NONE copies 1:1 (outside the source = transparent black), POINT nearest,
// LINEAR bilinear at destination pixel centres, TRIANGLE/BOX area average.
FImage resample(const FImage& s, UINT w, UINT h, DWORD filter) {
    FImage d;
    d.w = w;
    d.h = h;
    d.px.assign((size_t)w * h, Px{0, 0, 0, 0});
    const DWORD type = filter & 0xFFFF;
    if (w == s.w && h == s.h) {
        d.px = s.px;
        return d;
    }
    if (type == D3DX_FILTER_NONE) {
        for (UINT y = 0; y < std::min(h, s.h); y++)
            for (UINT x = 0; x < std::min(w, s.w); x++) d.at(x, y) = s.at(x, y);
        return d;
    }
    const float sx = (float)s.w / w, sy = (float)s.h / h;
    for (UINT y = 0; y < h; y++)
        for (UINT x = 0; x < w; x++) {
            if (type == D3DX_FILTER_POINT) {
                const UINT px = std::min<UINT>(s.w - 1, (UINT)((x + 0.5f) * sx));
                const UINT py = std::min<UINT>(s.h - 1, (UINT)((y + 0.5f) * sy));
                d.at(x, y) = s.at(px, py);
            } else if ((type == D3DX_FILTER_BOX || type == D3DX_FILTER_TRIANGLE) && sx >= 1 && sy >= 1) {
                const float x0 = x * sx, x1 = (x + 1) * sx, y0 = y * sy, y1 = (y + 1) * sy;
                Px acc = {0, 0, 0, 0};
                float wsum = 0;
                for (UINT yy = (UINT)y0; yy < std::min<UINT>(s.h, (UINT)ceilf(y1)); yy++)
                    for (UINT xx = (UINT)x0; xx < std::min<UINT>(s.w, (UINT)ceilf(x1)); xx++) {
                        const float wx = std::min<float>(xx + 1, x1) - std::max<float>(xx, x0);
                        const float wy = std::min<float>(yy + 1, y1) - std::max<float>(yy, y0);
                        const float wgt = wx * wy;
                        if (wgt <= 0) continue;
                        const Px& p = s.at(xx, yy);
                        acc.r += p.r * wgt; acc.g += p.g * wgt; acc.b += p.b * wgt; acc.a += p.a * wgt;
                        wsum += wgt;
                    }
                if (wsum > 0) d.at(x, y) = {acc.r / wsum, acc.g / wsum, acc.b / wsum, acc.a / wsum};
            } else {   // LINEAR (and magnifying TRIANGLE/BOX)
                const float fx = std::max(0.0f, (x + 0.5f) * sx - 0.5f), fy = std::max(0.0f, (y + 0.5f) * sy - 0.5f);
                const UINT ix = std::min<UINT>(s.w - 1, (UINT)fx), iy = std::min<UINT>(s.h - 1, (UINT)fy);
                const UINT jx = std::min<UINT>(s.w - 1, ix + 1), jy = std::min<UINT>(s.h - 1, iy + 1);
                const float tx = fx - ix, ty = fy - iy;
                d.at(x, y) = lerpPx(lerpPx(s.at(ix, iy), s.at(jx, iy), tx), lerpPx(s.at(ix, jy), s.at(jx, jy), tx), ty);
            }
        }
    return d;
}

uint32_t toARGB(const Px& p) {
    return enc(p.a, 8) << 24 | enc(p.r, 8) << 16 | enc(p.g, 8) << 8 | enc(p.b, 8);
}

// =============================================================================================
// surfaces
// =============================================================================================
// Locked read access to a surface; render targets / non-lockable surfaces go through
// GetRenderTargetData into a SYSTEMMEM copy.
struct SurfaceRead {
    D3D9MSurface* s = nullptr;
    D3D9MSurface* tmp = nullptr;
    D3DLOCKED_RECT lr = {};
    D3DSURFACE_DESC desc = {};
    bool ok = false;
    explicit SurfaceRead(D3D9MSurface* surf) : s(surf) {
        if (!s || FAILED(s->GetDesc(&desc))) return;
        const bool rt = (desc.Usage & D3DUSAGE_RENDERTARGET) != 0;
        if (rt && s->m_device &&
            SUCCEEDED(s->m_device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM,
                                                               &tmp, nullptr)) &&
            SUCCEEDED(s->m_device->GetRenderTargetData(s, tmp)) && SUCCEEDED(tmp->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            ok = true;
            return;
        }
        if (tmp) { tmp->Release(); tmp = nullptr; }
        ok = SUCCEEDED(s->LockRect(&lr, nullptr, D3DLOCK_READONLY));
    }
    ~SurfaceRead() {
        if (!ok) { if (tmp) tmp->Release(); return; }
        if (tmp) { tmp->UnlockRect(); tmp->Release(); }
        else s->UnlockRect();
    }
};

HRESULT loadIntoSurface(D3D9MSurface* dst, const RECT* dstRect, const FImage& srcImg, DWORD filter, D3DCOLOR colorKey) {
    D3DSURFACE_DESC dd;
    if (!dst || FAILED(dst->GetDesc(&dd))) return D3DERR_INVALIDCALL;
    if (!supported(dd.Format)) return D3DERR_NOTAVAILABLE;
    RECT dr = dstRect ? *dstRect : RECT{0, 0, (LONG)dd.Width, (LONG)dd.Height};
    if (dr.left < 0 || dr.top < 0 || dr.right > (LONG)dd.Width || dr.bottom > (LONG)dd.Height || dr.right <= dr.left ||
        dr.bottom <= dr.top)
        return D3DERR_INVALIDCALL;
    FImage img = srcImg;
    if (colorKey)
        for (Px& p : img.px)
            if (toARGB(p) == colorKey) p = {0, 0, 0, 0};
    if (filter == D3DX_DEFAULT) filter = D3DX_FILTER_TRIANGLE | D3DX_FILTER_DITHER;
    FImage out = resample(img, (UINT)(dr.right - dr.left), (UINT)(dr.bottom - dr.top), filter);
    // Lock whole blocks for DXT destinations.
    RECT lr = dr;
    if (isBlock(dd.Format)) {
        lr.left &= ~3;
        lr.top &= ~3;
    }
    D3DLOCKED_RECT L;
    if (FAILED(dst->LockRect(&L, &lr, 0))) return D3DERR_INVALIDCALL;
    // encodeRect works in surface coordinates relative to the locked pointer
    uint8_t* base = (uint8_t*)L.pBits;
    RECT rel = {dr.left - lr.left, dr.top - lr.top, dr.right - lr.left, dr.bottom - lr.top};
    encodeRect(base, dd.Format, (UINT)L.Pitch, rel, out);
    dst->UnlockRect();
    return D3D_OK;
}

// =============================================================================================
// file decoding
// =============================================================================================
struct Decoded {
    D3DXIMAGE_INFO info = {};
    // DDS: raw levels in `format`; other images: one level in A8R8G8B8 memory layout.
    D3DFORMAT format = D3DFMT_UNKNOWN;
    std::vector<std::vector<uint8_t>> levels;
    std::vector<UINT> lw, lh;
};

enum : uint32_t {
    DDPF_ALPHAPIXELS = 0x1, DDPF_ALPHA = 0x2, DDPF_FOURCC = 0x4, DDPF_RGB = 0x40, DDPF_LUMINANCE = 0x20000,
    DDSCAPS2_CUBEMAP = 0x200, DDSCAPS2_VOLUME = 0x200000,
};

D3DFORMAT ddsFormat(const uint8_t* pf) {
    const uint32_t flags = rd<uint32_t>(pf + 4), fourcc = rd<uint32_t>(pf + 8), bits = rd<uint32_t>(pf + 12);
    const uint32_t rm = rd<uint32_t>(pf + 16), gm = rd<uint32_t>(pf + 20), bm = rd<uint32_t>(pf + 24),
                   am = rd<uint32_t>(pf + 28);
    if (flags & DDPF_FOURCC) {
        if (fourcc == D3DFMT_DXT1 || fourcc == D3DFMT_DXT2 || fourcc == D3DFMT_DXT3 || fourcc == D3DFMT_DXT4 ||
            fourcc == D3DFMT_DXT5)
            return (D3DFORMAT)fourcc;
        if (fourcc < 256 && supported((D3DFORMAT)fourcc)) return (D3DFORMAT)fourcc;   // D3DFORMAT numbers
        return D3DFMT_UNKNOWN;
    }
    const bool hasA = (flags & DDPF_ALPHAPIXELS) != 0;
    if (flags & DDPF_RGB) {
        if (bits == 32) {
            if (rm == 0xff0000 && gm == 0xff00 && bm == 0xff) return hasA && am ? D3DFMT_A8R8G8B8 : D3DFMT_X8R8G8B8;
            if (rm == 0xff && gm == 0xff00 && bm == 0xff0000) return hasA && am ? D3DFMT_A8B8G8R8 : D3DFMT_X8B8G8R8;
            if (rm == 0xffff && gm == 0xffff0000) return D3DFMT_G16R16;
            if (rm == 0x3ff00000) return D3DFMT_A2R10G10B10;
            if (rm == 0x3ff) return D3DFMT_A2B10G10R10;
        } else if (bits == 24) {
            if (rm == 0xff0000) return D3DFMT_R8G8B8;
        } else if (bits == 16) {
            if (rm == 0xf800) return D3DFMT_R5G6B5;
            if (rm == 0x7c00) return hasA && am ? D3DFMT_A1R5G5B5 : D3DFMT_X1R5G5B5;
            if (rm == 0xf00) return hasA && am ? D3DFMT_A4R4G4B4 : D3DFMT_X4R4G4B4;
            if (rm == 0xe0) return D3DFMT_A8R3G3B2;
        } else if (bits == 8) {
            if (rm == 0xe0) return D3DFMT_R3G3B2;
        }
    }
    if (flags & DDPF_LUMINANCE) {
        if (bits == 8) return hasA ? D3DFMT_A4L4 : D3DFMT_L8;
        if (bits == 16) return hasA ? D3DFMT_A8L8 : D3DFMT_L16;
    }
    if ((flags & DDPF_ALPHA) && bits == 8) return D3DFMT_A8;
    return D3DFMT_UNKNOWN;
}

HRESULT decodeDDS(const uint8_t* d, size_t n, Decoded& out, bool infoOnly) {
    if (n < 128 || rd<uint32_t>(d) != MAKEFOURCC('D', 'D', 'S', ' ') || rd<uint32_t>(d + 4) != 124)
        return D3DXERR_INVALIDDATA;
    const UINT h = rd<uint32_t>(d + 12), w = rd<uint32_t>(d + 16);
    UINT mips = rd<uint32_t>(d + 28);
    if (!mips) mips = 1;
    const uint32_t caps2 = rd<uint32_t>(d + 112);
    const D3DFORMAT f = ddsFormat(d + 76);
    if (f == D3DFMT_UNKNOWN || !w || !h) return D3DXERR_INVALIDDATA;
    if (caps2 & (DDSCAPS2_CUBEMAP | DDSCAPS2_VOLUME)) {
        out.info.ResourceType = caps2 & DDSCAPS2_CUBEMAP ? D3DRTYPE_CUBETEXTURE : D3DRTYPE_VOLUMETEXTURE;
    } else {
        out.info.ResourceType = D3DRTYPE_TEXTURE;
    }
    out.info.Width = w;
    out.info.Height = h;
    out.info.Depth = 1;
    out.info.MipLevels = mips;
    out.info.Format = f;
    out.info.ImageFileFormat = D3DXIFF_DDS;
    out.format = f;
    if (infoOnly) return D3D_OK;
    size_t off = 128;
    for (UINT l = 0; l < mips; l++) {   // 2D: levels; cube: only the first face is kept
        const UINT lw = std::max(1u, w >> l), lh = std::max(1u, h >> l);
        const size_t sz = rowBytes(f, lw) * (isBlock(f) ? (lh + 3) / 4 : lh);
        if (off + sz > n) break;
        out.levels.emplace_back(d + off, d + off + sz);
        out.lw.push_back(lw);
        out.lh.push_back(lh);
        off += sz;
    }
    return out.levels.empty() ? D3DXERR_INVALIDDATA : D3D_OK;
}

D3DXIMAGE_FILEFORMAT fileFormatOf(CFStringRef uti) {
    NSString* u = (__bridge NSString*)uti;
    if ([u isEqualToString:@"public.png"]) return D3DXIFF_PNG;
    if ([u isEqualToString:@"public.jpeg"]) return D3DXIFF_JPG;
    if ([u isEqualToString:@"com.microsoft.bmp"]) return D3DXIFF_BMP;
    if ([u isEqualToString:@"com.truevision.tga-image"]) return D3DXIFF_TGA;
    if ([u isEqualToString:@"public.radiance"]) return D3DXIFF_HDR;
    return D3DXIFF_BMP;
}

// Straight (non-premultiplied) RGBA8 pixels of a CGImage, without colour management.
bool imagePixels(CGImageRef im, std::vector<uint8_t>& rgba, bool& hasAlpha, bool& gray) {
    const size_t w = CGImageGetWidth(im), h = CGImageGetHeight(im);
    const CGImageAlphaInfo ai = (CGImageAlphaInfo)(CGImageGetAlphaInfo(im));
    const CGBitmapInfo bi = CGImageGetBitmapInfo(im);
    const size_t bpc = CGImageGetBitsPerComponent(im), bpp = CGImageGetBitsPerPixel(im);
    CGColorSpaceRef cs = CGImageGetColorSpace(im);
    const CGColorSpaceModel model = cs ? CGColorSpaceGetModel(cs) : kCGColorSpaceModelRGB;
    hasAlpha = ai != kCGImageAlphaNone && ai != kCGImageAlphaNoneSkipLast && ai != kCGImageAlphaNoneSkipFirst;
    gray = model == kCGColorSpaceModelMonochrome;
    rgba.assign(w * h * 4, 255);
    const uint32_t order = bi & kCGBitmapByteOrderMask;
    const bool raw8 = bpc == 8 && (order == kCGBitmapByteOrderDefault || order == kCGBitmapByteOrder32Big) &&
                      !(bi & kCGBitmapFloatComponents);
    CGDataProviderRef dp = CGImageGetDataProvider(im);
    if (raw8 && dp && (model == kCGColorSpaceModelRGB || model == kCGColorSpaceModelMonochrome) &&
        ai != kCGImageAlphaPremultipliedLast && ai != kCGImageAlphaPremultipliedFirst) {
        CFDataRef data = CGDataProviderCopyData(dp);
        if (data) {
            const uint8_t* p = CFDataGetBytePtr(data);
            const size_t stride = CGImageGetBytesPerRow(im), n = bpp / 8;
            bool ok = true;
            for (size_t y = 0; y < h && ok; y++)
                for (size_t x = 0; x < w; x++) {
                    const uint8_t* s = p + y * stride + x * n;
                    uint8_t* o = &rgba[(y * w + x) * 4];
                    if (model == kCGColorSpaceModelMonochrome) {
                        if (n == 1) { o[0] = o[1] = o[2] = s[0]; }
                        else if (n == 2) {
                            const bool first = ai == kCGImageAlphaFirst || ai == kCGImageAlphaNoneSkipFirst;
                            o[0] = o[1] = o[2] = first ? s[1] : s[0];
                            if (hasAlpha) o[3] = first ? s[0] : s[1];
                        } else { ok = false; break; }
                    } else if (n == 3) {
                        o[0] = s[0]; o[1] = s[1]; o[2] = s[2];
                    } else if (n == 4) {
                        const bool first = ai == kCGImageAlphaFirst || ai == kCGImageAlphaNoneSkipFirst;
                        const uint8_t* c = first ? s + 1 : s;
                        o[0] = c[0]; o[1] = c[1]; o[2] = c[2];
                        if (hasAlpha) o[3] = first ? s[0] : s[3];
                    } else { ok = false; break; }
                }
            CFRelease(data);
            if (ok) return true;
        }
    }
    // General path: draw into a premultiplied context in the image's own colour space.
    CGColorSpaceRef dcs = (model == kCGColorSpaceModelRGB && cs) ? CGColorSpaceRetain(cs) : CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(rgba.data(), w, h, 8, w * 4, dcs,
                                             kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(dcs);
    if (!ctx) return false;
    CGContextSetBlendMode(ctx, kCGBlendModeCopy);
    CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), im);
    CGContextRelease(ctx);
    for (size_t i = 0; i < w * h; i++) {
        uint8_t* o = &rgba[i * 4];
        if (o[3] && o[3] < 255)
            for (int k = 0; k < 3; k++) o[k] = (uint8_t)std::min(255, (o[k] * 255 + o[3] / 2) / o[3]);
    }
    return true;
}

HRESULT decodeFile(const void* data, size_t n, Decoded& out, bool infoOnly) {
    if (!data || n < 4) return D3DERR_INVALIDCALL;
    const uint8_t* d = (const uint8_t*)data;
    if (rd<uint32_t>(d) == MAKEFOURCC('D', 'D', 'S', ' ')) return decodeDDS(d, n, out, infoOnly);
    CFDataRef cfd = CFDataCreate(nullptr, d, (CFIndex)n);
    // TGA has no magic: give ImageIO the type hint when the generic sniffing fails.
    CGImageSourceRef src = CGImageSourceCreateWithData(cfd, nullptr);
    if (src && CGImageSourceGetCount(src) == 0) {
        CFRelease(src);
        NSDictionary* opts = @{(id)kCGImageSourceTypeIdentifierHint : @"com.truevision.tga-image"};
        src = CGImageSourceCreateWithData(cfd, (__bridge CFDictionaryRef)opts);
    }
    CFRelease(cfd);
    if (!src) return D3DXERR_INVALIDDATA;
    CGImageRef im = CGImageSourceGetCount(src) ? CGImageSourceCreateImageAtIndex(src, 0, nullptr) : nullptr;
    const D3DXIMAGE_FILEFORMAT ff = CGImageSourceGetType(src) ? fileFormatOf(CGImageSourceGetType(src)) : D3DXIFF_BMP;
    CFRelease(src);
    if (!im) return D3DXERR_INVALIDDATA;
    std::vector<uint8_t> rgba;
    bool hasAlpha = false, gray = false;
    const bool ok = imagePixels(im, rgba, hasAlpha, gray);
    const UINT w = (UINT)CGImageGetWidth(im), h = (UINT)CGImageGetHeight(im);
    const size_t bpp = CGImageGetBitsPerPixel(im);
    CGImageRelease(im);
    if (!ok) return D3DXERR_INVALIDDATA;
    out.info.Width = w;
    out.info.Height = h;
    out.info.Depth = 1;
    out.info.MipLevels = 1;
    out.info.ResourceType = D3DRTYPE_TEXTURE;
    out.info.ImageFileFormat = ff;
    out.info.Format = hasAlpha ? D3DFMT_A8R8G8B8
                      : gray   ? D3DFMT_L8
                      : (ff == D3DXIFF_BMP && bpp == 24) ? D3DFMT_R8G8B8 : D3DFMT_X8R8G8B8;
    out.format = D3DFMT_A8R8G8B8;
    if (infoOnly) return D3D_OK;
    std::vector<uint8_t> argb(rgba.size());
    for (size_t i = 0; i < rgba.size(); i += 4) {
        argb[i] = rgba[i + 2];
        argb[i + 1] = rgba[i + 1];
        argb[i + 2] = rgba[i];
        argb[i + 3] = hasAlpha ? rgba[i + 3] : 255;
    }
    out.levels.push_back(std::move(argb));
    out.lw.push_back(w);
    out.lh.push_back(h);
    return D3D_OK;
}

bool readFile(const char* path, std::vector<uint8_t>& out) {
    FILE* f = path ? fopen(path, "rb") : nullptr;
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    const bool ok = n <= 0 || fread(out.data(), 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    return ok;
}

UINT nextPow2(UINT v) {
    UINT p = 1;
    while (p < v) p <<= 1;
    return p;
}

// =============================================================================================
// encoding (saving)
// =============================================================================================
class Buf final : public ID3DXBuffer {
public:
    std::vector<uint8_t> d;
    void* GetBufferPointer() override { return d.empty() ? nullptr : d.data(); }
    DWORD GetBufferSize() override { return (DWORD)d.size(); }
};

void put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(x & 255); v.push_back(x >> 8); }
void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 255); }

bool formatHasAlpha(D3DFORMAT f) {
    switch (f) {
        case D3DFMT_A8R8G8B8: case D3DFMT_A8B8G8R8: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_A8R3G3B2:
        case D3DFMT_A8: case D3DFMT_A8L8: case D3DFMT_A4L4: case D3DFMT_A16B16G16R16: case D3DFMT_A2R10G10B10:
        case D3DFMT_A2B10G10R10: case D3DFMT_A16B16G16R16F: case D3DFMT_A32B32G32R32F: case D3DFMT_DXT2:
        case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: return true;
        default: return false;
    }
}

HRESULT encodeImage(const FImage& img, D3DFORMAT srcFmt, D3DXIMAGE_FILEFORMAT ff, std::vector<uint8_t>& out) {
    const UINT w = img.w, h = img.h;
    const bool alpha = formatHasAlpha(srcFmt);
    out.clear();
    switch (ff) {
        case D3DXIFF_BMP:
        case D3DXIFF_DIB: {   // 24-bit (32-bit with alpha) bottom-up
            const int bpp = alpha ? 4 : 3;
            const UINT stride = (w * bpp + 3) & ~3u;
            if (ff == D3DXIFF_BMP) {
                out.push_back('B'); out.push_back('M');
                put32(out, 54 + stride * h); put32(out, 0); put32(out, 54);
            }
            put32(out, 40); put32(out, w); put32(out, h); put16(out, 1); put16(out, (uint16_t)(bpp * 8));
            put32(out, 0); put32(out, stride * h); put32(out, 2835); put32(out, 2835); put32(out, 0); put32(out, 0);
            for (int y = (int)h - 1; y >= 0; y--) {
                const size_t start = out.size();
                for (UINT x = 0; x < w; x++) {
                    const uint32_t c = toARGB(img.at(x, (UINT)y));
                    out.push_back(c & 255); out.push_back((c >> 8) & 255); out.push_back((c >> 16) & 255);
                    if (alpha) out.push_back(c >> 24);
                }
                while (out.size() - start < stride) out.push_back(0);
            }
            return D3D_OK;
        }
        case D3DXIFF_TGA: {   // uncompressed true colour, top-left origin
            out.push_back(0); out.push_back(0); out.push_back(2);
            for (int i = 0; i < 5; i++) out.push_back(0);
            put16(out, 0); put16(out, 0); put16(out, (uint16_t)w); put16(out, (uint16_t)h);
            out.push_back(alpha ? 32 : 24);
            out.push_back((alpha ? 8 : 0) | 0x20);
            for (UINT y = 0; y < h; y++)
                for (UINT x = 0; x < w; x++) {
                    const uint32_t c = toARGB(img.at(x, y));
                    out.push_back(c & 255); out.push_back((c >> 8) & 255); out.push_back((c >> 16) & 255);
                    if (alpha) out.push_back(c >> 24);
                }
            return D3D_OK;
        }
        case D3DXIFF_DDS: {   // A8R8G8B8 / X8R8G8B8, single level
            out.insert(out.end(), {'D', 'D', 'S', ' '});
            put32(out, 124); put32(out, 0x1 | 0x2 | 0x4 | 0x8 | 0x1000); put32(out, h); put32(out, w);
            put32(out, w * 4); put32(out, 0); put32(out, 1);
            for (int i = 0; i < 11; i++) put32(out, 0);
            put32(out, 32); put32(out, DDPF_RGB | (alpha ? DDPF_ALPHAPIXELS : 0)); put32(out, 0); put32(out, 32);
            put32(out, 0xff0000); put32(out, 0xff00); put32(out, 0xff); put32(out, alpha ? 0xff000000u : 0);
            put32(out, 0x1000); put32(out, 0); put32(out, 0); put32(out, 0); put32(out, 0);
            for (UINT y = 0; y < h; y++)
                for (UINT x = 0; x < w; x++) put32(out, alpha ? toARGB(img.at(x, y)) : (toARGB(img.at(x, y)) | 0xff000000u));
            return D3D_OK;
        }
        case D3DXIFF_HDR: {   // Radiance RGBE, flat (uncompressed) scanlines
            char hdr[128];
            snprintf(hdr, sizeof hdr, "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y %u +X %u\n", h, w);
            out.insert(out.end(), hdr, hdr + strlen(hdr));
            for (UINT y = 0; y < h; y++)
                for (UINT x = 0; x < w; x++) {
                    const Px& p = img.at(x, y);
                    const float m = std::max(p.r, std::max(p.g, p.b));
                    if (m < 1e-32f) { out.insert(out.end(), {0, 0, 0, 0}); continue; }
                    int e;
                    const float s = frexpf(m, &e) * 256.0f / m;
                    out.push_back((uint8_t)(std::max(0.0f, p.r) * s)); out.push_back((uint8_t)(std::max(0.0f, p.g) * s));
                    out.push_back((uint8_t)(std::max(0.0f, p.b) * s)); out.push_back((uint8_t)(e + 128));
                }
            return D3D_OK;
        }
        case D3DXIFF_PNG:
        case D3DXIFF_JPG: {
            std::vector<uint8_t> rgba((size_t)w * h * 4);
            for (UINT y = 0; y < h; y++)
                for (UINT x = 0; x < w; x++) {
                    const uint32_t c = toARGB(img.at(x, y));
                    uint8_t* o = &rgba[((size_t)y * w + x) * 4];
                    o[0] = (c >> 16) & 255; o[1] = (c >> 8) & 255; o[2] = c & 255;
                    o[3] = (alpha && ff == D3DXIFF_PNG) ? (uint8_t)(c >> 24) : 255;
                }
            const bool keepAlpha = alpha && ff == D3DXIFF_PNG;
            CFDataRef pixels = CFDataCreate(nullptr, rgba.data(), (CFIndex)rgba.size());
            CGDataProviderRef dp = CGDataProviderCreateWithCFData(pixels);
            CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            CGImageRef im = CGImageCreate(w, h, 8, 32, (size_t)w * 4, cs,
                                          (keepAlpha ? kCGImageAlphaLast : kCGImageAlphaNoneSkipLast) |
                                              kCGBitmapByteOrder32Big,
                                          dp, nullptr, false, kCGRenderingIntentDefault);
            CFMutableDataRef md = CFDataCreateMutable(nullptr, 0);
            CGImageDestinationRef dst =
                CGImageDestinationCreateWithData(md, ff == D3DXIFF_PNG ? CFSTR("public.png") : CFSTR("public.jpeg"), 1, nullptr);
            bool ok = false;
            if (dst && im) {
                NSDictionary* props = ff == D3DXIFF_JPG ? @{(id)kCGImageDestinationLossyCompressionQuality : @0.95} : @{};
                CGImageDestinationAddImage(dst, im, (__bridge CFDictionaryRef)props);
                ok = CGImageDestinationFinalize(dst);
            }
            if (ok) out.assign(CFDataGetBytePtr(md), CFDataGetBytePtr(md) + CFDataGetLength(md));
            if (dst) CFRelease(dst);
            CFRelease(md);
            if (im) CGImageRelease(im);
            CGColorSpaceRelease(cs);
            CGDataProviderRelease(dp);
            CFRelease(pixels);
            return ok ? D3D_OK : E_FAIL;
        }
        default: return D3DERR_INVALIDCALL;   // PPM / PFM not supported
    }
}

HRESULT readSurfaceImage(D3D9MSurface* s, const RECT* r, FImage& img, D3DFORMAT* fmt) {
    SurfaceRead sr(s);
    if (!sr.ok) return D3DERR_INVALIDCALL;
    const RECT rr = r ? *r : RECT{0, 0, (LONG)sr.desc.Width, (LONG)sr.desc.Height};
    if (fmt) *fmt = sr.desc.Format;
    return decodeRect((const uint8_t*)sr.lr.pBits, sr.desc.Format, (UINT)sr.lr.Pitch, rr, img) ? D3D_OK
                                                                                                : D3DERR_NOTAVAILABLE;
}

HRESULT saveSurface(std::vector<uint8_t>& out, D3DXIMAGE_FILEFORMAT ff, D3D9MSurface* s, const RECT* r) {
    FImage img;
    D3DFORMAT fmt = D3DFMT_UNKNOWN;
    HRESULT hr = readSurfaceImage(s, r, img, &fmt);
    if (FAILED(hr)) return hr;
    return encodeImage(img, fmt, ff, out);
}

bool writeFile(const char* path, const std::vector<uint8_t>& d) {
    FILE* f = path ? fopen(path, "wb") : nullptr;
    if (!f) return false;
    const bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    fclose(f);
    return ok;
}

}  // namespace

// =============================================================================================
// API
// =============================================================================================
HRESULT D3DXLoadSurfaceFromMemory(D3D9MSurface* dst, const PALETTEENTRY*, const RECT* dstRect, const void* src,
                                  D3DFORMAT srcFmt, UINT srcPitch, const PALETTEENTRY*, const RECT* srcRect,
                                  DWORD filter, D3DCOLOR colorKey) {
    if (!dst || !src || !srcRect) return D3DERR_INVALIDCALL;
    if (!supported(srcFmt)) return D3DERR_NOTAVAILABLE;
    D3DSURFACE_DESC dd;
    if (FAILED(dst->GetDesc(&dd))) return D3DERR_INVALIDCALL;
    const RECT dr = dstRect ? *dstRect : RECT{0, 0, (LONG)dd.Width, (LONG)dd.Height};
    const RECT& sr = *srcRect;
    // Fast path (the DTX upload path of render_a): same format and size, no colour key -> copy.
    if (srcFmt == dd.Format && !colorKey && sr.right - sr.left == dr.right - dr.left &&
        sr.bottom - sr.top == dr.bottom - dr.top && (!isBlock(srcFmt) || ((sr.left | sr.top | dr.left | dr.top) & 3) == 0)) {
        D3DLOCKED_RECT L;
        if (FAILED(dst->LockRect(&L, &dr, 0))) return D3DERR_INVALIDCALL;
        const UINT w = (UINT)(sr.right - sr.left), h = (UINT)(sr.bottom - sr.top);
        const size_t rb = rowBytes(srcFmt, w);
        const UINT rows = isBlock(srcFmt) ? (h + 3) / 4 : h;
        const FmtDesc fd = fmtDesc(srcFmt);
        const uint8_t* s = (const uint8_t*)src + (isBlock(srcFmt) ? (size_t)(sr.top / 4) * srcPitch + (size_t)(sr.left / 4) * fd.block
                                                                   : (size_t)sr.top * srcPitch + (size_t)sr.left * fd.bytes);
        for (UINT y = 0; y < rows; y++) memcpy((uint8_t*)L.pBits + (size_t)y * L.Pitch, s + (size_t)y * srcPitch, rb);
        dst->UnlockRect();
        return D3D_OK;
    }
    FImage img;
    if (!decodeRect((const uint8_t*)src, srcFmt, srcPitch, sr, img)) return D3DERR_INVALIDCALL;
    return loadIntoSurface(dst, dstRect, img, filter, colorKey);
}

HRESULT D3DXLoadSurfaceFromSurface(D3D9MSurface* dst, const PALETTEENTRY*, const RECT* dstRect, D3D9MSurface* src,
                                   const PALETTEENTRY*, const RECT* srcRect, DWORD filter, D3DCOLOR colorKey) {
    if (!dst || !src) return D3DERR_INVALIDCALL;
    FImage img;
    HRESULT hr = readSurfaceImage(src, srcRect, img, nullptr);
    if (FAILED(hr)) return hr;
    return loadIntoSurface(dst, dstRect, img, filter, colorKey);
}

HRESULT D3DXLoadSurfaceFromFileInMemory(D3D9MSurface* dst, const PALETTEENTRY*, const RECT* dstRect, const void* data,
                                        UINT size, const RECT* srcRect, DWORD filter, D3DCOLOR colorKey,
                                        D3DXIMAGE_INFO* info) {
    Decoded dec;
    HRESULT hr = decodeFile(data, size, dec, false);
    if (FAILED(hr)) return hr;
    if (info) *info = dec.info;
    const RECT full = {0, 0, (LONG)dec.lw[0], (LONG)dec.lh[0]};
    return D3DXLoadSurfaceFromMemory(dst, nullptr, dstRect, dec.levels[0].data(), dec.format,
                                     (UINT)rowBytes(dec.format, dec.lw[0]), nullptr, srcRect ? srcRect : &full, filter,
                                     colorKey);
}

HRESULT D3DXGetImageInfoFromFileInMemory(const void* data, UINT size, D3DXIMAGE_INFO* info) {
    if (!info) return D3DERR_INVALIDCALL;
    Decoded dec;
    HRESULT hr = decodeFile(data, size, dec, true);
    if (SUCCEEDED(hr)) *info = dec.info;
    return hr;
}

HRESULT D3DXGetImageInfoFromFileA(const char* path, D3DXIMAGE_INFO* info) {
    std::vector<uint8_t> d;
    if (!readFile(path, d)) return D3DERR_NOTFOUND;
    return D3DXGetImageInfoFromFileInMemory(d.data(), (UINT)d.size(), info);
}

HRESULT D3DXFilterTexture(D3D9MBaseTexture* t, const PALETTEENTRY*, UINT srcLevel, DWORD filter) {
    if (!t || t->GetType() != D3DRTYPE_TEXTURE) return D3DERR_INVALIDCALL;
    D3D9MTexture* tex = static_cast<D3D9MTexture*>(t);
    if (srcLevel == D3DX_DEFAULT) srcLevel = 0;
    if (filter == D3DX_DEFAULT) filter = D3DX_FILTER_BOX;
    const UINT n = tex->GetLevelCount();
    for (UINT l = srcLevel + 1; l < n; l++) {
        D3D9MSurface *s = nullptr, *d = nullptr;
        tex->GetSurfaceLevel(l - 1, &s);
        tex->GetSurfaceLevel(l, &d);
        HRESULT hr = D3DXLoadSurfaceFromSurface(d, nullptr, nullptr, s, nullptr, nullptr, filter, 0);
        s->Release();
        d->Release();
        if (FAILED(hr)) return hr;
    }
    return D3D_OK;
}

HRESULT D3DXCreateTextureFromFileInMemoryEx(D3D9MDevice* dev, const void* data, UINT size, UINT width, UINT height,
                                            UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool, DWORD filter,
                                            DWORD mipFilter, D3DCOLOR colorKey, D3DXIMAGE_INFO* info, PALETTEENTRY*,
                                            D3D9MTexture** pp) {
    if (!dev || !data || !pp) return D3DERR_INVALIDCALL;
    *pp = nullptr;
    Decoded dec;
    HRESULT hr = decodeFile(data, size, dec, false);
    if (FAILED(hr)) return hr;
    if (info) *info = dec.info;
    const UINT fw = dec.info.Width, fh = dec.info.Height;
    auto dim = [](UINT req, UINT file) -> UINT {
        if (req == 0 || req == D3DX_DEFAULT) return nextPow2(file);
        if (req == D3DX_DEFAULT_NONPOW2 || req == D3DX_FROM_FILE) return file;
        return req;
    };
    const UINT w = dim(width, fw), h = dim(height, fh);
    UINT levels = mips;
    if (mips == D3DX_FROM_FILE) levels = dec.info.MipLevels;
    else if (mips == 0 || mips == D3DX_DEFAULT) levels = 0;   // full chain
    D3DFORMAT fmt = format;
    if (fmt == D3DFMT_UNKNOWN || fmt == D3DFMT_FROM_FILE) {
        fmt = dec.info.Format;
        if (fmt == D3DFMT_R8G8B8) fmt = D3DFMT_X8R8G8B8;   // like D3DX on hardware without 24-bit textures
    }
    D3D9MTexture* tex = nullptr;
    hr = dev->CreateTexture(w, h, levels, usage, fmt, pool, &tex, nullptr);
    if (FAILED(hr)) return hr;
    const UINT n = tex->GetLevelCount();
    if (filter == D3DX_DEFAULT) filter = D3DX_FILTER_TRIANGLE | D3DX_FILTER_DITHER;
    UINT filled = 0;
    for (UINT l = 0; l < n && l < dec.levels.size(); l++) {
        // File levels are used as long as they match the texture's level size (D3DX does the same
        // for DDS mip chains); otherwise level 0 is resampled and the rest filtered.
        D3DSURFACE_DESC ld;
        tex->GetLevelDesc(l, &ld);
        if (l > 0 && (ld.Width != dec.lw[l] || ld.Height != dec.lh[l])) break;
        D3D9MSurface* s = nullptr;
        tex->GetSurfaceLevel(l, &s);
        const RECT r = {0, 0, (LONG)dec.lw[l], (LONG)dec.lh[l]};
        hr = D3DXLoadSurfaceFromMemory(s, nullptr, nullptr, dec.levels[l].data(), dec.format,
                                       (UINT)rowBytes(dec.format, dec.lw[l]), nullptr, &r, filter, colorKey);
        s->Release();
        if (FAILED(hr)) {
            tex->Release();
            return hr;
        }
        filled = l + 1;
        if (ld.Width != dec.lw[l] || ld.Height != dec.lh[l]) break;
    }
    if (filled < n && !(usage & D3DUSAGE_AUTOGENMIPMAP)) {
        hr = D3DXFilterTexture(tex, nullptr, filled - 1, mipFilter == D3DX_DEFAULT ? D3DX_FILTER_BOX : mipFilter);
        if (FAILED(hr)) {
            tex->Release();
            return hr;
        }
    }
    *pp = tex;
    return D3D_OK;
}

HRESULT D3DXCreateTextureFromFileInMemory(D3D9MDevice* dev, const void* data, UINT size, D3D9MTexture** pp) {
    return D3DXCreateTextureFromFileInMemoryEx(dev, data, size, D3DX_DEFAULT, D3DX_DEFAULT, D3DX_DEFAULT, 0,
                                               D3DFMT_UNKNOWN, D3DPOOL_MANAGED, D3DX_DEFAULT, D3DX_DEFAULT, 0, nullptr,
                                               nullptr, pp);
}

HRESULT D3DXCreateTextureFromFileExA(D3D9MDevice* dev, const char* path, UINT w, UINT h, UINT mips, DWORD usage,
                                     D3DFORMAT fmt, D3DPOOL pool, DWORD filter, DWORD mipFilter, D3DCOLOR key,
                                     D3DXIMAGE_INFO* info, PALETTEENTRY* pal, D3D9MTexture** pp) {
    std::vector<uint8_t> d;
    if (!readFile(path, d)) return D3DERR_NOTFOUND;
    return D3DXCreateTextureFromFileInMemoryEx(dev, d.data(), (UINT)d.size(), w, h, mips, usage, fmt, pool, filter,
                                               mipFilter, key, info, pal, pp);
}

HRESULT D3DXCreateTextureFromFileA(D3D9MDevice* dev, const char* path, D3D9MTexture** pp) {
    std::vector<uint8_t> d;
    if (!readFile(path, d)) return D3DERR_NOTFOUND;
    return D3DXCreateTextureFromFileInMemory(dev, d.data(), (UINT)d.size(), pp);
}

HRESULT D3DXSaveSurfaceToFileInMemory(LPD3DXBUFFER* pp, D3DXIMAGE_FILEFORMAT ff, D3D9MSurface* s, const PALETTEENTRY*,
                                      const RECT* r) {
    if (!pp || !s) return D3DERR_INVALIDCALL;
    *pp = nullptr;
    Buf* b = new Buf;
    HRESULT hr = saveSurface(b->d, ff, s, r);
    if (FAILED(hr)) {
        b->Release();
        return hr;
    }
    *pp = b;
    return D3D_OK;
}

HRESULT D3DXSaveSurfaceToFileA(const char* path, D3DXIMAGE_FILEFORMAT ff, D3D9MSurface* s, const PALETTEENTRY*,
                               const RECT* r) {
    if (!path || !s) return D3DERR_INVALIDCALL;
    std::vector<uint8_t> d;
    HRESULT hr = saveSurface(d, ff, s, r);
    if (FAILED(hr)) return hr;
    return writeFile(path, d) ? D3D_OK : E_FAIL;
}

static D3D9MSurface* topSurface(D3D9MBaseTexture* t) {
    D3D9MSurface* s = nullptr;
    if (!t) return nullptr;
    if (t->GetType() == D3DRTYPE_TEXTURE) static_cast<D3D9MTexture*>(t)->GetSurfaceLevel(0, &s);
    else if (t->GetType() == D3DRTYPE_CUBETEXTURE)
        static_cast<D3D9MCubeTexture*>(t)->GetCubeMapSurface(D3DCUBEMAP_FACE_POSITIVE_X, 0, &s);
    return s;
}

HRESULT D3DXSaveTextureToFileInMemory(LPD3DXBUFFER* pp, D3DXIMAGE_FILEFORMAT ff, D3D9MBaseTexture* t,
                                      const PALETTEENTRY* pal) {
    D3D9MSurface* s = topSurface(t);
    if (!s) return D3DERR_INVALIDCALL;
    HRESULT hr = D3DXSaveSurfaceToFileInMemory(pp, ff, s, pal, nullptr);
    s->Release();
    return hr;
}

HRESULT D3DXSaveTextureToFileA(const char* path, D3DXIMAGE_FILEFORMAT ff, D3D9MBaseTexture* t, const PALETTEENTRY* pal) {
    D3D9MSurface* s = topSurface(t);
    if (!s) return D3DERR_INVALIDCALL;
    HRESULT hr = D3DXSaveSurfaceToFileA(path, ff, s, pal, nullptr);
    s->Release();
    return hr;
}
