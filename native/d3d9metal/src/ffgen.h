// ffgen.h - fixed-function state keys and MSL generation (pure C++, no Metal).
#pragma once

#include <cstdint>
#include <cstring>
#include <string>

#include "d3d9m.h"

namespace d3d9m {

constexpr int kMaxStages = 8;
constexpr int kMaxLights = 8;
constexpr int kMaxStreams = 4;
constexpr int kVertexBufferBase = 16;   // Metal buffer index of D3D stream 0
constexpr int kMaxPaletteMatrices = 256;

// What the generated shader declares for an attribute slot.
enum AttrKind : uint8_t {
    AK_NONE = 0,
    AK_FLOAT = 1,   // any float / normalized format -> float4
    AK_UINT = 2,    // UBYTE4 -> uchar4
    AK_SINT = 3,    // SHORT2/SHORT4 -> short4 (converted to float)
};

// Varying mask bits (shared by vertex and fragment keys so the stage_in structs match).
enum : uint16_t {
    VM_DIFFUSE = 1u << 0,
    VM_SPECULAR = 1u << 1,
    VM_FOG = 1u << 2,
    VM_TC0 = 1u << 3,   // .. VM_TC0 << 7
};
constexpr uint16_t VM_ALL = 0x7FF;

struct VSStageKey {
    uint8_t texIndex;     // vertex texcoord set (D3DTSS_TEXCOORDINDEX & 7)
    uint8_t gen;          // D3DTSS_TCI_* >> 16
    uint8_t ttffCount;    // 0 = no transform
    uint8_t projected;
};

struct VSKey {
    uint8_t attr[D3D9M_ATTR_COUNT];
    uint8_t tcComponents[8];   // components stored in the vertex for texcoord set i
    uint8_t rhw;               // XYZRHW / POSITIONT
    uint8_t blend;             // 0 none, 1 non-indexed, 2 indexed
    uint8_t blendMatrices;     // 1..4
    uint8_t lighting;
    uint8_t lightTypes[kMaxLights];   // always 0: the lights are uniforms (GPULight::spot[3])
    uint8_t diffuseSrc, ambientSrc, specularSrc, emissiveSrc;   // 0 material, 1 color1, 2 color2
    uint8_t specularEnable, localViewer, normalizeNormals;
    uint8_t fog;               // 0 none, 1 vertex factor (fogVertexMode in fogMode), 2 eye depth (table), 3 from specular alpha
    uint8_t fogMode;           // D3DFOGMODE for fog == 1
    uint8_t rangeFog;
    uint8_t numStages;
    VSStageKey stage[kMaxStages];
    uint8_t pointSize;
    uint8_t pad;
    uint16_t varyings;
};

struct FSStageKey {
    uint8_t colorOp, colorArg0, colorArg1, colorArg2;
    uint8_t alphaOp, alphaArg0, alphaArg1, alphaArg2;
    uint8_t resultTemp;
    uint8_t texType;      // 0 unbound, 1 2D, 2 cube
    uint8_t projected;    // 0, else component count (divide by component [n-1])
    uint8_t pad;
};

struct FSKey {
    FSStageKey stage[kMaxStages];
    uint8_t numStages;
    uint8_t alphaFunc;    // D3DCMPFUNC, 0 = alpha test disabled
    uint8_t fog;          // 0 none, 1 factor in varying, 2..4: table fog EXP/EXP2/LINEAR from eye depth
    uint8_t specularAdd;
    uint8_t pointSprite;
    uint8_t pad[1];
    uint16_t varyings;
};

// Word-at-a-time hash for POD keys (keys are memset to zero before filling, so padding is stable).
template <class T>
inline uint64_t hashBytes(const T& v, uint64_t h = 1469598103934665603ull) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    size_t n = sizeof(T), i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        memcpy(&w, p + i, 8);
        h = (h ^ w) * 0x100000001B3ull;
        h ^= h >> 29;
    }
    for (; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h ^ (h >> 32);
}

// Uniform blocks (layout identical to the MSL in the prelude).
struct alignas(16) GPULight {
    float diffuse[4], specular[4], ambient[4];
    float position[4];    // view space
    float direction[4];   // view space, normalized
    float atten[4];       // range, a0, a1, a2
    float spot[4];        // cos(theta/2), cos(phi/2), falloff, D3DLIGHTTYPE (0: end of the lights)
};

struct alignas(16) VSUniforms {
    float proj[16];
    float texMat[kMaxStages][16];
    float matDiffuse[4], matAmbient[4], matSpecular[4], matEmissive[4];
    float globalAmbient[4];
    float fogParams[4];   // start, end, density, 1/(end-start)
    float viewport[4];    // x, y, 2/w, -2/h
    float viewportZ[4];   // minZ, 1/(maxZ-minZ), 1/w (pixel offset x), -1/h (pixel offset y)
    float misc[4];        // power, depth bias, point size, point scale enable
    float pointScale[4];  // A, B, C, viewport height
    float pointMinMax[4]; // min, max
    GPULight lights[kMaxLights];
};

struct alignas(16) PSUniforms {
    float tfactor[4];
    float fogColor[4];
    float fogParams[4];
    float alphaRef[4];
    float constant[kMaxStages][4];
    float bumpMat[kMaxStages][4];   // m00 m01 m10 m11
    float bumpLum[kMaxStages][4];   // lscale, loffset
    float lodBias[kMaxStages];      // D3DSAMP_MIPMAPLODBIAS per sampler (R2), MSL float4 lodBias[2]
};

const char* mslPrelude();
bool opUsesArg(uint8_t op, int argIndex);
bool stageNeedsTexture(const FSStageKey& st);
std::string generateVS(const VSKey& k);
std::string generateFS(const FSKey& k);
// Small internal pipelines (clear quad, blit/stretch, gamma present).
const char* internalShaderSource();

}  // namespace d3d9m
