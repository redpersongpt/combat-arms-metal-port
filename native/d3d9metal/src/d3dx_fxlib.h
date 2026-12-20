// d3dx_fxlib.h - registry of hand-ported D3DX effects (.fx) and ps.1.x shaders (.psh).
//
// Every entry describes what the D3DX effect compiler would have produced for the original HLSL:
// the parameter table (names, classes, defaults), samplers (texture parameter + sampler_state),
// techniques and passes (render states, sampler register bindings, shader entry points), plus
// an MSL translation of the vertex/pixel functions.  Pure C++ (no Metal).
//
// Constant register convention of the MSL ports (both stages read the same block):
//   every numeric parameter gets `reg`; element e, row r -> c[reg + e*rows + r].xyzw (cols used)
//   matrices are stored by HLSL rows (row r of the HLSL value in c[reg+r]), so
//   mul(M, v) == float4(dot(c[reg],v), dot(c[reg+1],v), dot(c[reg+2],v), dot(c[reg+3],v)).
//   SetMatrix(M) stores the HLSL value M, SetMatrixTranspose(M) stores M^T (D3DX semantics).
//   vertex: [[buffer(2)]] float4 c[], fragment: [[buffer(1)]] float4 c[].
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "d3d9m_d3dx9.h"

namespace d3d9m {
namespace fx {

struct ParamDef {
    std::string name;
    D3DXPARAMETER_CLASS cls;
    D3DXPARAMETER_TYPE type;
    int rows, cols, elements;     // elements 0 = not an array
    int reg;                      // constant register, -1 = none (textures / unused)
    std::vector<float> defaults;  // rows*cols*max(1,elements) values (missing -> 0)
};

struct StateDef { DWORD state, value; };

struct SamplerDef {
    std::string name;
    std::string texture;              // texture parameter bound by `Texture = <...>`
    std::vector<StateDef> states;     // D3DSAMP_* assignments of the sampler_state block
};

struct SamplerBind {
    int reg;                          // sampler register assigned by the HLSL compiler
    std::string sampler;
};

struct PassDef {
    std::string name;
    std::string vsEntry, psEntry;     // MSL entry points; empty = the pass does not set it
    std::vector<StateDef> renderStates;
    std::vector<SamplerBind> samplers;
};

struct TechniqueDef {
    std::string name;
    std::vector<PassDef> passes;
};

struct EffectDef {
    std::string name;                 // original file
    std::vector<uint64_t> hashes;     // whitespace-insensitive FNV-1a of accepted source texts
    const char* msl;                  // MSL source (compiled with the device prelude)
    std::vector<ParamDef> params;
    std::vector<SamplerDef> samplers;
    std::vector<TechniqueDef> techniques;
    int numRegs;                      // size of the constant block
};

struct ShaderDef {
    std::string name;
    std::vector<uint64_t> hashes;
    bool pixel;
    DWORD version;                    // D3DPS_VERSION / D3DVS_VERSION token
    const char* msl;
    std::string entry;
};

// FNV-1a 64 over the bytes, skipping whitespace and NULs.
uint64_t sourceHash(const void* p, size_t n);
const std::vector<EffectDef>& effects();
const std::vector<ShaderDef>& shaders();
const EffectDef* findEffect(uint64_t hash);
const ShaderDef* findShader(uint64_t hash);
const ShaderDef* findShaderByName(const char* name);

}  // namespace fx
}  // namespace d3d9m
