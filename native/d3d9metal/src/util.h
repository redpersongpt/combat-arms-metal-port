// util.h - small helpers shared by device.mm and draw.mm.
#pragma once

#include <cmath>
#include <cstring>
#include <string>

#include "internal.h"

namespace d3d9m {

enum : uint32_t {
    D_PSO = 1u << 0,
    D_DSS = 1u << 1,
    D_RASTER = 1u << 2,
    D_VIEWPORT = 1u << 3,
    D_SCISSOR = 1u << 4,
    D_VSU = 1u << 5,
    D_PSU = 1u << 6,
    D_TEX = 1u << 7,
    D_STENCILREF = 1u << 8,
    D_BLENDCOLOR = 1u << 9,
    D_PALETTE = 1u << 10,
    D_CONSTS = 1u << 11,
};


inline float asFloat(DWORD v) {
    float f;
    memcpy(&f, &v, 4);
    return f;
}
inline DWORD asDword(float f) {
    DWORD v;
    memcpy(&v, &f, 4);
    return v;
}

inline void colorToFloat4(D3DCOLOR c, float out[4]) {
    out[0] = ((c >> 16) & 0xFF) / 255.0f;
    out[1] = ((c >> 8) & 0xFF) / 255.0f;
    out[2] = (c & 0xFF) / 255.0f;
    out[3] = ((c >> 24) & 0xFF) / 255.0f;
}

inline void identity(D3DMATRIX& m) {
    memset(&m, 0, sizeof m);
    m._11 = m._22 = m._33 = m._44 = 1.0f;
}

// D3D convention: row vectors, r = a * b.
inline void mul(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& r) {
    D3DMATRIX t;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            t.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
    r = t;
}

// Normal matrix: inverse-transpose of the upper 3x3 (stored as a 4x4 with zero translation).
inline void normalMatrix(const D3DMATRIX& m, float out[16]) {
    const float a = m._11, b = m._12, c = m._13, d = m._21, e = m._22, f = m._23, g = m._31, h = m._32, i = m._33;
    const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    const float D = -(b * i - c * h), E = a * i - c * g, F = -(a * h - b * g);
    const float G = b * f - c * e, H = -(a * f - c * d), I = a * e - b * d;
    float det = a * A + b * B + c * C;
    if (fabsf(det) < 1e-20f) det = 1.0f;
    const float s = 1.0f / det;
    // inverse = adj^T / det; inverse-transpose = cofactor / det
    const float r[3][3] = {{A * s, B * s, C * s}, {D * s, E * s, F * s}, {G * s, H * s, I * s}};
    memset(out, 0, 64);
    for (int row = 0; row < 3; row++)
        for (int col = 0; col < 3; col++) out[row * 4 + col] = r[row][col];
    out[15] = 1.0f;
}

inline void xformPoint(const D3DVECTOR& p, const D3DMATRIX& m, float out[4]) {
    out[0] = p.x * m._11 + p.y * m._21 + p.z * m._31 + m._41;
    out[1] = p.x * m._12 + p.y * m._22 + p.z * m._32 + m._42;
    out[2] = p.x * m._13 + p.y * m._23 + p.z * m._33 + m._43;
    out[3] = 1.0f;
}
inline void xformDir(const D3DVECTOR& p, const D3DMATRIX& m, float out[4]) {
    out[0] = p.x * m._11 + p.y * m._21 + p.z * m._31;
    out[1] = p.x * m._12 + p.y * m._22 + p.z * m._32;
    out[2] = p.x * m._13 + p.y * m._23 + p.z * m._33;
    float l = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (l > 0) { out[0] /= l; out[1] /= l; out[2] /= l; }
    out[3] = 0.0f;
}

inline MTLBlendFactor blendFactor(DWORD b, bool x8Target) {
    switch (b) {
        case D3DBLEND_ZERO: return MTLBlendFactorZero;
        case D3DBLEND_ONE: return MTLBlendFactorOne;
        case D3DBLEND_SRCCOLOR: return MTLBlendFactorSourceColor;
        case D3DBLEND_INVSRCCOLOR: return MTLBlendFactorOneMinusSourceColor;
        case D3DBLEND_SRCALPHA: return MTLBlendFactorSourceAlpha;
        case D3DBLEND_INVSRCALPHA: return MTLBlendFactorOneMinusSourceAlpha;
        case D3DBLEND_DESTALPHA: return x8Target ? MTLBlendFactorOne : MTLBlendFactorDestinationAlpha;
        case D3DBLEND_INVDESTALPHA: return x8Target ? MTLBlendFactorZero : MTLBlendFactorOneMinusDestinationAlpha;
        case D3DBLEND_DESTCOLOR: return MTLBlendFactorDestinationColor;
        case D3DBLEND_INVDESTCOLOR: return MTLBlendFactorOneMinusDestinationColor;
        case D3DBLEND_SRCALPHASAT: return MTLBlendFactorSourceAlphaSaturated;
        case D3DBLEND_BLENDFACTOR: return MTLBlendFactorBlendColor;
        case D3DBLEND_INVBLENDFACTOR: return MTLBlendFactorOneMinusBlendColor;
        case D3DBLEND_SRCCOLOR2: return MTLBlendFactorSource1Color;
        case D3DBLEND_INVSRCCOLOR2: return MTLBlendFactorOneMinusSource1Color;
        default: return MTLBlendFactorOne;
    }
}

inline MTLBlendOperation blendOp(DWORD op) {
    switch (op) {
        case D3DBLENDOP_SUBTRACT: return MTLBlendOperationSubtract;
        case D3DBLENDOP_REVSUBTRACT: return MTLBlendOperationReverseSubtract;
        case D3DBLENDOP_MIN: return MTLBlendOperationMin;
        case D3DBLENDOP_MAX: return MTLBlendOperationMax;
        default: return MTLBlendOperationAdd;
    }
}

inline MTLCompareFunction cmpFunc(DWORD f) {
    switch (f) {
        case D3DCMP_NEVER: return MTLCompareFunctionNever;
        case D3DCMP_LESS: return MTLCompareFunctionLess;
        case D3DCMP_EQUAL: return MTLCompareFunctionEqual;
        case D3DCMP_LESSEQUAL: return MTLCompareFunctionLessEqual;
        case D3DCMP_GREATER: return MTLCompareFunctionGreater;
        case D3DCMP_NOTEQUAL: return MTLCompareFunctionNotEqual;
        case D3DCMP_GREATEREQUAL: return MTLCompareFunctionGreaterEqual;
        default: return MTLCompareFunctionAlways;
    }
}

inline MTLStencilOperation stencilOp(DWORD op) {
    switch (op) {
        case D3DSTENCILOP_ZERO: return MTLStencilOperationZero;
        case D3DSTENCILOP_REPLACE: return MTLStencilOperationReplace;
        case D3DSTENCILOP_INCRSAT: return MTLStencilOperationIncrementClamp;
        case D3DSTENCILOP_DECRSAT: return MTLStencilOperationDecrementClamp;
        case D3DSTENCILOP_INVERT: return MTLStencilOperationInvert;
        case D3DSTENCILOP_INCR: return MTLStencilOperationIncrementWrap;
        case D3DSTENCILOP_DECR: return MTLStencilOperationDecrementWrap;
        default: return MTLStencilOperationKeep;
    }
}

inline MTLSamplerAddressMode addressMode(DWORD a) {
    switch (a) {
        case D3DTADDRESS_MIRROR: return MTLSamplerAddressModeMirrorRepeat;
        case D3DTADDRESS_CLAMP: return MTLSamplerAddressModeClampToEdge;
        case D3DTADDRESS_BORDER: return MTLSamplerAddressModeClampToBorderColor;
        case D3DTADDRESS_MIRRORONCE: return MTLSamplerAddressModeMirrorClampToEdge;
        default: return MTLSamplerAddressModeRepeat;
    }
}

inline UINT vertexCount(D3DPRIMITIVETYPE pt, UINT prims) {
    switch (pt) {
        case D3DPT_POINTLIST: return prims;
        case D3DPT_LINELIST: return prims * 2;
        case D3DPT_LINESTRIP: return prims + 1;
        case D3DPT_TRIANGLELIST: return prims * 3;
        case D3DPT_TRIANGLESTRIP:
        case D3DPT_TRIANGLEFAN: return prims + 2;
        default: return 0;
    }
}

inline MTLPrimitiveType mtlPrim(D3DPRIMITIVETYPE pt) {
    switch (pt) {
        case D3DPT_POINTLIST: return MTLPrimitiveTypePoint;
        case D3DPT_LINELIST: return MTLPrimitiveTypeLine;
        case D3DPT_LINESTRIP: return MTLPrimitiveTypeLineStrip;
        case D3DPT_TRIANGLESTRIP: return MTLPrimitiveTypeTriangleStrip;
        default: return MTLPrimitiveTypeTriangle;
    }
}

template <class T>
void setRef(T*& slot, T* p) {
    if (slot == p) return;
    if (p) p->AddRef();
    if (slot) slot->Release();
    slot = p;
}

inline std::string keyBytes(const void* p, size_t n) { return std::string((const char*)p, n); }

struct PsoKey {
    void* vs;
    void* fs;
    uint32_t attrFmt[D3D9M_ATTR_COUNT];
    uint16_t attrOff[D3D9M_ATTR_COUNT];
    uint8_t attrStream[D3D9M_ATTR_COUNT];
    uint8_t streamsUsed;   // VertexLayout::streamsUsed (vertex buffer layouts of the descriptor)
    uint8_t pad0[2];
    uint32_t stride[kMaxStreams];
    uint32_t colorFmt[kMaxRenderTargets];
    uint32_t depthFmt;
    uint8_t stencil, blendEnable, srcRGB, dstRGB, opRGB, srcA, dstA, opA;
    uint8_t writeMask[kMaxRenderTargets];
    uint8_t x8;
    uint8_t pad1[3];
};

// Everything a pipeline is built from: the fixed-function keys and the pipeline inputs (vs / fs
// are nullptr for generated functions, the custom pipeline's id otherwise). Recorded for generated
// pipelines (SaveShaderKeys) and built again in the background by the next run (PrecompileShaderKeys).
struct FastKey {
    VSKey v;
    FSKey f;
    PsoKey k;
};

struct DssKey {
    uint8_t hasDepth, hasStencil, zenable, zwrite, zfunc, stencil, twoSided;
    uint8_t func, fail, zfail, pass, ccwFunc, ccwFail, ccwZfail, ccwPass;
    uint8_t pad;
    uint32_t readMask, writeMask;
};

struct SampKey {
    uint8_t u, v, w, mag, min, mip, aniso, maxMip, border;
    uint8_t pad[7];
};

}  // namespace d3d9m
