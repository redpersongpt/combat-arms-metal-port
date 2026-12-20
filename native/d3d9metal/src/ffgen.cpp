// ffgen.cpp - MSL generation for the D3D9 fixed-function pipeline.
//
// One vertex function per VSKey and one fragment function per FSKey are generated and compiled
// at runtime (MTLDevice newLibraryWithSource).  The keys only contain what changes the code;
// everything numeric (matrices, colors, fog range, alpha ref, ...) lives in uniform blocks.
#include "ffgen.h"

#include <cstdarg>
#include <cstdio>

namespace d3d9m {

static const char* kPrelude = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct D3D9MLight {
    float4 diffuse, specular, ambient;
    float4 position;
    float4 direction;
    float4 atten;    // range, a0, a1, a2
    float4 spot;     // cos(theta/2), cos(phi/2), falloff, D3DLIGHTTYPE (0: no more lights)
};

struct D3D9MVSUniforms {
    float4x4 proj;
    float4x4 texMat[8];
    float4 matDiffuse, matAmbient, matSpecular, matEmissive;
    float4 globalAmbient;
    float4 fogParams;     // start, end, density, 1/(end-start)
    float4 viewport;      // x, y, 2/w, -2/h
    float4 viewportZ;     // minZ, 1/(maxZ-minZ), 1/w, -1/h
    float4 misc;          // power, depth bias, point size, point scale enable
    float4 pointScale;    // A, B, C, viewport height
    float4 pointMinMax;
    D3D9MLight lights[8];
};

struct D3D9MPSUniforms {
    float4 tfactor;
    float4 fogColor;
    float4 fogParams;
    float4 alphaRef;      // x: 0..255
    float4 stageConst[8];
    float4 bumpMat[8];
    float4 bumpLum[8];
    float4 lodBias[2];    // D3DSAMP_MIPMAPLODBIAS of samplers 0..7 (D3D9M_LODBIAS)
};

// D3DSAMP_MIPMAPLODBIAS of sampler i as an MSL sample option: t.sample(s, uv, D3D9M_BIAS(U, i)).
#define D3D9M_LODBIAS(U, i) ((U).lodBias[(i) / 4][(i) % 4])
#define D3D9M_BIAS(U, i) bias(D3D9M_LODBIAS(U, i))

// Full varying set written by the fixed-function vertex stage for custom fragment functions.
// The position is invariant (R14): every vertex function variant (fixed function, effect ports)
// computes it bit-identically, so D3DCMP_EQUAL depth passes (lightmaps, dynamic lights, shadows)
// cover exactly the pixels of the base pass, as on D3D9 hardware.
struct D3D9MVaryings {
    float4 pos [[position, invariant]];
    float4 diffuse [[user(d3d_diffuse)]];
    float4 specular [[user(d3d_specular)]];
    float fog [[user(d3d_fog)]];
    float4 tc0 [[user(d3d_tc0)]];
    float4 tc1 [[user(d3d_tc1)]];
    float4 tc2 [[user(d3d_tc2)]];
    float4 tc3 [[user(d3d_tc3)]];
    float4 tc4 [[user(d3d_tc4)]];
    float4 tc5 [[user(d3d_tc5)]];
    float4 tc6 [[user(d3d_tc6)]];
    float4 tc7 [[user(d3d_tc7)]];
};

// Applies the D3D9 projective divide (D3DTTFF_PROJECTED | D3DTTFF_COUNTn) to a coordinate.
inline float2 d3d9m_proj2(float4 c, int count) { return c.xy / c[count - 1]; }
)MSL";

const char* mslPrelude() { return kPrelude; }

namespace {

struct Out {
    std::string s;
    void operator()(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        char buf[1024];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof buf, fmt, ap);
        va_end(ap);
        s += buf;
    }
};

void emitVaryingStruct(Out& o, const char* name, uint16_t vm, bool pointSize) {
    o("struct %s {\n    float4 pos [[position, invariant]];\n", name);
    if (vm & VM_DIFFUSE) o("    float4 diffuse [[user(d3d_diffuse)]];\n");
    if (vm & VM_SPECULAR) o("    float4 specular [[user(d3d_specular)]];\n");
    if (vm & VM_FOG) o("    float fog [[user(d3d_fog)]];\n");
    for (int i = 0; i < 8; i++)
        if (vm & (VM_TC0 << i)) o("    float4 tc%d [[user(d3d_tc%d)]];\n", i, i);
    if (pointSize) o("    float psize [[point_size]];\n");
    o("};\n");
}

const char* attrType(uint8_t k) {
    switch (k) {
        case AK_UINT: return "uchar4";
        case AK_SINT: return "short4";
        default: return "float4";
    }
}

// Attribute read as float4 (integer kinds converted).
std::string attrF(const VSKey& k, int slot) {
    char buf[64];
    if (k.attr[slot] == AK_FLOAT) snprintf(buf, sizeof buf, "in.a%d", slot);
    else snprintf(buf, sizeof buf, "float4(in.a%d)", slot);
    return buf;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Vertex stage
// ---------------------------------------------------------------------------------------------
std::string generateVS(const VSKey& k) {
    Out o;
    o.s = kPrelude;
    o("\nstruct VIn {\n");
    for (int i = 0; i < D3D9M_ATTR_COUNT; i++)
        if (k.attr[i]) o("    %s a%d [[attribute(%d)]];\n", attrType(k.attr[i]), i, i);
    o("};\n");
    emitVaryingStruct(o, "VOut", k.varyings, k.pointSize);

    o("vertex VOut ff_vs(VIn in [[stage_in]], constant D3D9MVSUniforms& U [[buffer(0)]],\n"
      "                  constant float4x4* pal [[buffer(1)]]) {\n");
    o("    VOut o;\n");
    const bool hasNormal = k.attr[D3D9M_ATTR_NORMAL] != AK_NONE;
    const bool hasC0 = k.attr[D3D9M_ATTR_COLOR0] != AK_NONE;
    const bool hasC1 = k.attr[D3D9M_ATTR_COLOR1] != AK_NONE;
    o("    float4 vcol0 = %s;\n", hasC0 ? attrF(k, D3D9M_ATTR_COLOR0).c_str() : "float4(1.0)");
    o("    float4 vcol1 = %s;\n", hasC1 ? attrF(k, D3D9M_ATTR_COLOR1).c_str() : "float4(0.0)");
    o("    float3 P = float3(0.0);\n    float3 N = float3(0.0, 0.0, -1.0);\n");

    if (k.rhw) {
        // Pre-transformed vertex: screen-space x,y (D3D pixel centers on integers), z in
        // [MinZ,MaxZ], rhw = 1/w.  Rebuild a clip position whose perspective divide lands on
        // the same pixel in Metal (pixel centers at +0.5): x + 0.5.
        o("    float4 sp = %s;\n", attrF(k, D3D9M_ATTR_POSITION).c_str());
        o("    float w = (sp.w > 0.0 && isfinite(sp.w)) ? 1.0 / sp.w : 1.0;\n");
        o("    float nx = (sp.x + 0.5 - U.viewport.x) * U.viewport.z - 1.0;\n");
        o("    float ny = (sp.y + 0.5 - U.viewport.y) * U.viewport.w + 1.0;\n");
        o("    float nz = (sp.z - U.viewportZ.x) * U.viewportZ.y;\n");
        // native port: D3D9 does not clip pre-transformed vertices against the viewport's
        // [MinZ,MaxZ] - a z in [0,1] is drawn whatever the viewport depth range is. The engine
        // leaves MinZ=0.1 behind after the "really close" (player view model) pass, and every
        // z=0 drawprim quad after it (GUIEditCtrl text and caret on the character creation
        // screen) was depth-clipped by Metal. Clamp into the viewport range instead.
        o("    if (sp.z >= 0.0 && sp.z <= 1.0) nz = saturate(nz);\n");
        o("    o.pos = float4(nx * w, ny * w, nz * w, w);\n");
        o("    P = float3(0.0, 0.0, w);\n");
    } else {
        o("    float4 p = %s;\n", attrF(k, D3D9M_ATTR_POSITION).c_str());
        o("    p = float4(p.xyz, 1.0);\n");
        if (hasNormal) o("    float4 n4 = float4(%s.xyz, 0.0);\n", attrF(k, D3D9M_ATTR_NORMAL).c_str());
        else o("    float4 n4 = float4(0.0);\n");
        if (k.blend == 0) {
            o("    float4 vp = pal[0] * p;\n");
            o("    float3 n = (pal[1] * n4).xyz;\n");
        } else {
            const int nm = k.blendMatrices;
            const bool hasW = k.attr[D3D9M_ATTR_BLENDWEIGHT] != AK_NONE;
            o("    float4 bw = %s;\n", hasW ? attrF(k, D3D9M_ATTR_BLENDWEIGHT).c_str() : "float4(0.0)");
            o("    float wt[4];\n    float wsum = 0.0;\n");
            for (int i = 0; i < nm - 1; i++) o("    wt[%d] = bw[%d]; wsum += wt[%d];\n", i, i, i);
            o("    wt[%d] = 1.0 - wsum;\n", nm - 1);
            if (k.blend == 2) {
                if (k.attr[D3D9M_ATTR_BLENDINDICES] == AK_UINT)
                    o("    uint4 bi = uint4(in.a%d);\n", D3D9M_ATTR_BLENDINDICES);
                else if (k.attr[D3D9M_ATTR_BLENDINDICES] == AK_FLOAT)   // D3DCOLOR indices (BGRA)
                    o("    uint4 bi = uint4(in.a%d.zyxw * 255.0 + 0.5);\n", D3D9M_ATTR_BLENDINDICES);
                else
                    o("    uint4 bi = uint4(0, 1, 2, 3);\n");
            } else {
                o("    uint4 bi = uint4(0, 1, 2, 3);\n");
            }
            o("    float4 vp = float4(0.0);\n    float3 n = float3(0.0);\n");
            for (int i = 0; i < nm; i++) {
                o("    vp += wt[%d] * (pal[bi[%d] * 2] * p);\n", i, i);
                o("    n += wt[%d] * (pal[bi[%d] * 2 + 1] * n4).xyz;\n", i, i);
            }
            o("    vp.w = 1.0;\n");
        }
        o("    P = vp.xyz;\n");
        if (hasNormal) {
            if (k.normalizeNormals || k.blend) o("    N = normalize(n);\n");
            else o("    N = n;\n");
        }
        o("    o.pos = U.proj * vp;\n");
        // D3D9 pixel centers: shift by half a pixel; constant depth bias in NDC units.
        o("    o.pos.xy += U.viewportZ.zw * o.pos.w;\n");
        o("    o.pos.z += U.misc.y * o.pos.w;\n");
    }

    // ---- lighting ----
    if (k.lighting && !k.rhw) {
        auto src = [&](uint8_t s, const char* mat) -> std::string {
            if (s == 1 && hasC0) return "vcol0";
            if (s == 2 && hasC1) return "vcol1";
            return std::string("U.") + mat;
        };
        o("    float4 mD = %s, mA = %s, mS = %s, mE = %s;\n", src(k.diffuseSrc, "matDiffuse").c_str(),
          src(k.ambientSrc, "matAmbient").c_str(), src(k.specularSrc, "matSpecular").c_str(),
          src(k.emissiveSrc, "matEmissive").c_str());
        o("    float3 lAmb = float3(0.0), lDif = float3(0.0), lSpe = float3(0.0);\n");
        if (k.specularEnable) {
            if (k.localViewer) o("    float3 V = -normalize(P);\n");
            else o("    float3 V = float3(0.0, 0.0, -1.0);\n");
        }
        // The enabled lights are uniforms (packed, type in spot.w, 0 ends the list), not part of
        // the key: one function serves every number and mix of lights. Dynamic lights (muzzle
        // flashes, explosions) come and go every frame; with the types in the key each new mix
        // of lights on a model was a new function and pipeline compiled in the middle of a frame.
        o("    for (int li = 0; li < %d; li++) {\n", kMaxLights);
        o("        constant D3D9MLight& Lt = U.lights[li];\n");
        o("        const int lt = int(Lt.spot.w);\n");
        o("        if (lt == 0) break;\n");
        o("        float3 L;\n        float att;\n");
        o("        if (lt == %d) {\n", (int)D3DLIGHT_DIRECTIONAL);
        o("            L = -Lt.direction.xyz;\n            att = 1.0;\n");
        o("        } else {\n");
        o("            float3 Lv = Lt.position.xyz - P;\n            float d = length(Lv);\n");
        o("            L = Lv / max(d, 1e-6);\n");
        o("            att = d <= Lt.atten.x ? 1.0 / max(Lt.atten.y + Lt.atten.z * d + Lt.atten.w * d * d, 1e-6) : 0.0;\n");
        o("            if (lt == %d) {\n", (int)D3DLIGHT_SPOT);
        o("                float rho = dot(-L, Lt.direction.xyz);\n");
        o("                float spotF = rho > Lt.spot.x ? 1.0 : (rho <= Lt.spot.y ? 0.0 :\n"
          "                    pow(saturate((rho - Lt.spot.y) / max(Lt.spot.x - Lt.spot.y, 1e-6)), Lt.spot.z));\n");
        o("                att *= spotF;\n");
        o("            }\n");
        o("        }\n");
        o("        float ndl = max(dot(N, L), 0.0);\n");
        o("        lAmb += Lt.ambient.rgb * att;\n");
        o("        lDif += Lt.diffuse.rgb * (ndl * att);\n");
        if (k.specularEnable)
            o("        if (ndl > 0.0) lSpe += Lt.specular.rgb * (att * pow(max(dot(N, normalize(L + V)), 0.0), U.misc.x));\n");
        o("    }\n");
        o("    float4 oD = float4(saturate(mE.rgb + U.globalAmbient.rgb * mA.rgb + lAmb * mA.rgb + lDif * mD.rgb), mD.a);\n");
        if (k.specularEnable) o("    float4 oS = float4(saturate(lSpe * mS.rgb), vcol1.a);\n");
        else o("    float4 oS = float4(0.0, 0.0, 0.0, vcol1.a);\n");
    } else {
        o("    float4 oD = vcol0;\n    float4 oS = vcol1;\n");
    }
    if (k.varyings & VM_DIFFUSE) o("    o.diffuse = oD;\n");
    if (k.varyings & VM_SPECULAR) o("    o.specular = oS;\n");

    // ---- fog ----
    if (k.varyings & VM_FOG) {
        if (k.fog == 1 && !k.rhw) {
            o("    float fd = %s;\n", k.rangeFog ? "length(P)" : "P.z");
            if (k.fogMode == D3DFOG_LINEAR) o("    o.fog = (U.fogParams.y - fd) * U.fogParams.w;\n");
            else if (k.fogMode == D3DFOG_EXP) o("    o.fog = exp(-U.fogParams.z * fd);\n");
            else if (k.fogMode == D3DFOG_EXP2) o("    o.fog = exp(-(U.fogParams.z * fd) * (U.fogParams.z * fd));\n");
            else o("    o.fog = 1.0;\n");
        } else if (k.fog == 2) {
            o("    o.fog = P.z;\n");
        } else if (k.fog == 3 || (k.fog == 1 && k.rhw)) {
            o("    o.fog = %s;\n", hasC1 ? "vcol1.a" : "1.0");
        } else {
            o("    o.fog = 1.0;\n");
        }
    }

    // ---- texture coordinates ----
    for (int s = 0; s < 8; s++) {
        if (!(k.varyings & (VM_TC0 << s))) continue;
        if (s >= k.numStages) {
            o("    o.tc%d = float4(0.0, 0.0, 0.0, 1.0);\n", s);
            continue;
        }
        const VSStageKey& st = k.stage[s];
        o("    {\n        float4 t;\n");
        if (st.gen == 0 || k.rhw) {
            const int set = st.texIndex;
            const int comps = k.tcComponents[set];
            if (comps == 0 || !k.attr[D3D9M_ATTR_TEXCOORD0 + set]) {
                o("        t = float4(0.0, 0.0, 1.0, 0.0);\n");
            } else {
                // D3D pads a texture coordinate with a 1 right after its last component
                // (u,v -> u,v,1,0), which is where 2D texture matrices keep their translation.
                const std::string a = attrF(k, D3D9M_ATTR_TEXCOORD0 + set);
                switch (comps) {
                    case 1: o("        t = float4(%s.x, 1.0, 0.0, 0.0);\n", a.c_str()); break;
                    case 2: o("        t = float4(%s.xy, 1.0, 0.0);\n", a.c_str()); break;
                    case 3: o("        t = float4(%s.xyz, 1.0);\n", a.c_str()); break;
                    default: o("        t = %s;\n", a.c_str()); break;
                }
            }
        } else if (st.gen == 1) {
            o("        t = float4(N, 1.0);\n");
        } else if (st.gen == 2) {
            o("        t = float4(P, 1.0);\n");
        } else if (st.gen == 3) {
            if (k.localViewer) o("        t = float4(reflect(normalize(P), N), 1.0);\n");
            else o("        t = float4(reflect(float3(0.0, 0.0, 1.0), N), 1.0);\n");
        } else {   // sphere map (approximation)
            o("        float3 r = reflect(normalize(P), N); r.z -= 1.0;\n");
            o("        t = float4(r.xy / (2.0 * max(length(r), 1e-6)) + 0.5, 0.0, 1.0);\n");
        }
        if (st.ttffCount && !k.rhw) o("        t = U.texMat[%d] * t;\n", s);
        o("        o.tc%d = t;\n    }\n", s);
    }

    if (k.pointSize) {
        const bool hasPS = k.attr[D3D9M_ATTR_PSIZE] != AK_NONE;
        o("    float ps = %s;\n", hasPS ? attrF(k, D3D9M_ATTR_PSIZE).append(".x").c_str() : "U.misc.z");
        o("    if (U.misc.w > 0.5) { float de = length(P);\n"
          "        ps = U.pointScale.w * ps * rsqrt(max(U.pointScale.x + U.pointScale.y * de + U.pointScale.z * de * de, 1e-6)); }\n");
        o("    o.psize = clamp(ps, U.pointMinMax.x, U.pointMinMax.y);\n");
    }
    o("    return o;\n}\n");
    return o.s;
}

// ---------------------------------------------------------------------------------------------
// Fragment stage (texture stage cascade)
// ---------------------------------------------------------------------------------------------
bool opUsesArg(uint8_t op, int argIndex) {
    switch (op) {
        case D3DTOP_DISABLE: return false;
        case D3DTOP_SELECTARG1: return argIndex == 1;
        case D3DTOP_SELECTARG2: return argIndex == 2;
        case D3DTOP_MULTIPLYADD:
        case D3DTOP_LERP: return true;
        case D3DTOP_BUMPENVMAP:
        case D3DTOP_BUMPENVMAPLUMINANCE: return false;
        default: return argIndex != 0;
    }
}

bool stageNeedsTexture(const FSStageKey& st) {
    auto isTex = [](uint8_t a) { return (a & D3DTA_SELECTMASK) == D3DTA_TEXTURE; };
    if (st.colorOp == D3DTOP_BLENDTEXTUREALPHA || st.colorOp == D3DTOP_BLENDTEXTUREALPHAPM ||
        st.alphaOp == D3DTOP_BLENDTEXTUREALPHA || st.alphaOp == D3DTOP_BLENDTEXTUREALPHAPM ||
        st.colorOp == D3DTOP_BUMPENVMAP || st.colorOp == D3DTOP_BUMPENVMAPLUMINANCE)
        return true;
    const uint8_t ca[3] = {st.colorArg0, st.colorArg1, st.colorArg2};
    const uint8_t aa[3] = {st.alphaArg0, st.alphaArg1, st.alphaArg2};
    for (int i = 0; i < 3; i++) {
        if (opUsesArg(st.colorOp, i) && isTex(ca[i])) return true;
        if (st.alphaOp != D3DTOP_DISABLE && opUsesArg(st.alphaOp, i) && isTex(aa[i])) return true;
    }
    return false;
}

namespace {

std::string argExpr(uint8_t arg, int stage) {
    std::string base;
    switch (arg & D3DTA_SELECTMASK) {
        case D3DTA_DIFFUSE: base = "diffuse"; break;
        case D3DTA_CURRENT: base = "cur"; break;
        case D3DTA_TEXTURE: base = "tex" + std::to_string(stage); break;
        case D3DTA_TFACTOR: base = "U.tfactor"; break;
        case D3DTA_SPECULAR: base = "specular"; break;
        case D3DTA_TEMP: base = "temp"; break;
        case D3DTA_CONSTANT: base = "U.stageConst[" + std::to_string(stage) + "]"; break;
        default: base = "float4(1.0)"; break;
    }
    if (arg & D3DTA_ALPHAREPLICATE) base = "(" + base + ").aaaa";
    if (arg & D3DTA_COMPLEMENT) base = "(1.0 - " + base + ")";
    return base;
}

// Expression for one texture op; c = ".rgb" or ".a".
std::string opExpr(uint8_t op, const std::string& a0, const std::string& a1, const std::string& a2,
                   const char* c, int stage, bool alpha) {
    auto A = [&](const std::string& a) { return "(" + a + ")" + c; };
    const std::string tex = "tex" + std::to_string(stage);
    switch (op) {
        case D3DTOP_SELECTARG1: return A(a1);
        case D3DTOP_SELECTARG2: return A(a2);
        case D3DTOP_MODULATE: return A(a1) + " * " + A(a2);
        case D3DTOP_MODULATE2X: return A(a1) + " * " + A(a2) + " * 2.0";
        case D3DTOP_MODULATE4X: return A(a1) + " * " + A(a2) + " * 4.0";
        case D3DTOP_ADD: return A(a1) + " + " + A(a2);
        case D3DTOP_ADDSIGNED: return A(a1) + " + " + A(a2) + " - 0.5";
        case D3DTOP_ADDSIGNED2X: return "(" + A(a1) + " + " + A(a2) + " - 0.5) * 2.0";
        case D3DTOP_SUBTRACT: return A(a1) + " - " + A(a2);
        case D3DTOP_ADDSMOOTH: return A(a1) + " + " + A(a2) + " - " + A(a1) + " * " + A(a2);
        case D3DTOP_BLENDDIFFUSEALPHA: return "mix(" + A(a2) + ", " + A(a1) + ", diffuse.a)";
        case D3DTOP_BLENDTEXTUREALPHA: return "mix(" + A(a2) + ", " + A(a1) + ", " + tex + ".a)";
        case D3DTOP_BLENDFACTORALPHA: return "mix(" + A(a2) + ", " + A(a1) + ", U.tfactor.a)";
        case D3DTOP_BLENDTEXTUREALPHAPM: return A(a1) + " + " + A(a2) + " * (1.0 - " + tex + ".a)";
        case D3DTOP_BLENDCURRENTALPHA: return "mix(" + A(a2) + ", " + A(a1) + ", cur.a)";
        case D3DTOP_PREMODULATE: return A(a1);
        case D3DTOP_MODULATEALPHA_ADDCOLOR:
            return alpha ? A(a1) : "(" + a1 + ").rgb + (" + a1 + ").a * (" + a2 + ").rgb";
        case D3DTOP_MODULATECOLOR_ADDALPHA:
            return alpha ? A(a1) : "(" + a1 + ").rgb * (" + a2 + ").rgb + (" + a1 + ").a";
        case D3DTOP_MODULATEINVALPHA_ADDCOLOR:
            return alpha ? A(a1) : "(1.0 - (" + a1 + ").a) * (" + a2 + ").rgb + (" + a1 + ").rgb";
        case D3DTOP_MODULATEINVCOLOR_ADDALPHA:
            return alpha ? A(a1) : "(1.0 - (" + a1 + ").rgb) * (" + a2 + ").rgb + (" + a1 + ").a";
        case D3DTOP_DOTPRODUCT3:
            return std::string(alpha ? "" : "float3") + "(dot(((" + a1 + ").rgb - 0.5) * 2.0, ((" + a2 +
                   ").rgb - 0.5) * 2.0))";
        case D3DTOP_MULTIPLYADD: return A(a0) + " + " + A(a1) + " * " + A(a2);
        case D3DTOP_LERP: return "mix(" + A(a2) + ", " + A(a1) + ", " + A(a0) + ")";
        case D3DTOP_BUMPENVMAP:
        case D3DTOP_BUMPENVMAPLUMINANCE: return std::string("cur") + c;
        default: return std::string("cur") + c;
    }
}

const char* cmpOp(uint8_t f) {
    switch (f) {
        case D3DCMP_LESS: return "<";
        case D3DCMP_EQUAL: return "==";
        case D3DCMP_LESSEQUAL: return "<=";
        case D3DCMP_GREATER: return ">";
        case D3DCMP_NOTEQUAL: return "!=";
        case D3DCMP_GREATEREQUAL: return ">=";
        default: return nullptr;
    }
}

}  // namespace

std::string generateFS(const FSKey& k) {
    Out o;
    o.s = kPrelude;
    emitVaryingStruct(o, "FIn", k.varyings, false);
    o("fragment float4 ff_fs(FIn in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]]");
    bool needTex[kMaxStages] = {};
    for (int s = 0; s < k.numStages; s++) {
        const FSStageKey& st = k.stage[s];
        needTex[s] = st.texType != 0 && stageNeedsTexture(st);
        if (needTex[s])
            o(",\n    %s<float> t%d [[texture(%d)]], sampler s%d [[sampler(%d)]]",
              st.texType == 2 ? "texturecube" : "texture2d", s, s, s, s);
    }
    if (k.pointSprite) o(",\n    float2 pointCoord [[point_coord]]");
    o(") {\n");
    o("    float4 diffuse = %s;\n", (k.varyings & VM_DIFFUSE) ? "in.diffuse" : "float4(1.0)");
    o("    float4 specular = %s;\n", (k.varyings & VM_SPECULAR) ? "in.specular" : "float4(0.0)");
    o("    float4 cur = diffuse;\n    float4 temp = float4(0.0);\n");
    for (int s = 0; s < k.numStages; s++) {
        const FSStageKey& st = k.stage[s];
        o("    // stage %d: colorop %d alphaop %d\n", s, st.colorOp, st.alphaOp);
        o("    float4 tex%d = float4(1.0);\n", s);
        const bool prevBump = s > 0 && (k.stage[s - 1].colorOp == D3DTOP_BUMPENVMAP ||
                                        k.stage[s - 1].colorOp == D3DTOP_BUMPENVMAPLUMINANCE);
        if (needTex[s]) {
            if (k.varyings & (VM_TC0 << s)) o("    {\n        float4 c = in.tc%d;\n", s);
            else o("    {\n        float4 c = float4(0.0);\n");
            if (k.pointSprite) o("        c.xy = pointCoord;\n");
            if (st.projected) {
                if (st.texType == 2) o("        c.xyz /= c[%d];\n", st.projected - 1);
                else o("        c.xy /= c[%d];\n", st.projected - 1);
            }
            if (prevBump) {
                o("        float4 bm = U.bumpMat[%d];\n", s - 1);
                o("        c.xy += float2(bm.x * tex%d.x + bm.z * tex%d.y, bm.y * tex%d.x + bm.w * tex%d.y);\n",
                  s - 1, s - 1, s - 1, s - 1);
            }
            // D3DSAMP_MIPMAPLODBIAS (R2): render_a biases every bound texture (MipMapBias -1)
            if (st.texType == 2) o("        tex%d = t%d.sample(s%d, c.xyz, D3D9M_BIAS(U, %d));\n", s, s, s, s);
            else o("        tex%d = t%d.sample(s%d, c.xy, D3D9M_BIAS(U, %d));\n", s, s, s, s);
            if (prevBump && k.stage[s - 1].colorOp == D3DTOP_BUMPENVMAPLUMINANCE)
                o("        tex%d.rgb *= saturate(tex%d.z * U.bumpLum[%d].x + U.bumpLum[%d].y);\n", s, s - 1,
                  s - 1, s - 1);
            o("    }\n");
        }
        // Stage 0 'current' is the diffuse color (cur is initialised to it).
        const std::string c0 = argExpr(st.colorArg0, s), c1 = argExpr(st.colorArg1, s), c2 = argExpr(st.colorArg2, s);
        const std::string a0 = argExpr(st.alphaArg0, s), a1 = argExpr(st.alphaArg1, s), a2 = argExpr(st.alphaArg2, s);
        o("    {\n");
        if (st.colorOp == D3DTOP_DOTPRODUCT3) {
            o("        float d = saturate(%s);\n", opExpr(st.colorOp, c0, c1, c2, ".rgb", s, true).c_str());
            o("        float4 r = float4(d);\n");
        } else {
            o("        float4 r;\n");
            o("        r.rgb = saturate(%s);\n", opExpr(st.colorOp, c0, c1, c2, ".rgb", s, false).c_str());
            if (st.alphaOp == D3DTOP_DISABLE) o("        r.a = cur.a;\n");
            else o("        r.a = saturate(%s);\n", opExpr(st.alphaOp, a0, a1, a2, ".a", s, true).c_str());
        }
        o("        %s = r;\n    }\n", st.resultTemp ? "temp" : "cur");
    }
    if (k.specularAdd) o("    cur.rgb = saturate(cur.rgb + specular.rgb);\n");
    if (k.fog && (k.varyings & VM_FOG)) {
        if (k.fog == 1) o("    float f = saturate(in.fog);\n");
        else if (k.fog == 2) o("    float f = saturate(exp(-U.fogParams.z * in.fog));\n");
        else if (k.fog == 3) o("    float f = saturate(exp(-(U.fogParams.z * in.fog) * (U.fogParams.z * in.fog)));\n");
        else o("    float f = saturate((U.fogParams.y - in.fog) * U.fogParams.w);\n");
        o("    cur.rgb = mix(U.fogColor.rgb, cur.rgb, f);\n");
    }
    if (k.alphaFunc == D3DCMP_NEVER) {
        o("    discard_fragment();\n");
    } else if (const char* cmp = cmpOp(k.alphaFunc)) {
        o("    if (!(floor(saturate(cur.a) * 255.0 + 0.5) %s U.alphaRef.x)) discard_fragment();\n", cmp);
    }
    o("    return cur;\n}\n");
    return o.s;
}

// ---------------------------------------------------------------------------------------------
// Internal helper pipelines
// ---------------------------------------------------------------------------------------------
static const char* kInternal = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct QOut { float4 pos [[position]]; float2 uv; };

struct QuadParams {
    float4 dst;     // NDC rect: x0, y0, x1, y1
    float4 src;     // UV rect: u0, v0, u1, v1
    float4 color;
    float4 depth;   // x: depth value
};

vertex QOut quad_vs(uint vid [[vertex_id]], constant QuadParams& q [[buffer(0)]]) {
    float2 t = float2(float(vid & 1), float(vid >> 1));
    QOut o;
    o.pos = float4(mix(q.dst.x, q.dst.z, t.x), mix(q.dst.y, q.dst.w, t.y), q.depth.x, 1.0);
    o.uv = float2(mix(q.src.x, q.src.z, t.x), mix(q.src.y, q.src.w, t.y));
    return o;
}

fragment float4 color_fs(QOut in [[stage_in]], constant QuadParams& q [[buffer(0)]]) { return q.color; }

fragment float4 blit_fs(QOut in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) {
    return t.sample(s, in.uv);
}

// Present: back buffer -> drawable with the D3D gamma ramp (256-entry LUT per channel).
fragment float4 gamma_fs(QOut in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]],
                         constant float4* ramp [[buffer(1)]]) {
    float4 c = t.sample(s, in.uv);
    float3 idx = clamp(c.rgb * 255.0, 0.0, 255.0);
    uint3 i0 = uint3(floor(idx));
    uint3 i1 = min(i0 + 1, uint3(255));
    float3 f = idx - float3(i0);
    float3 r;
    r.r = mix(ramp[i0.r].r, ramp[i1.r].r, f.r);
    r.g = mix(ramp[i0.g].g, ramp[i1.g].g, f.g);
    r.b = mix(ramp[i0.b].b, ramp[i1.b].b, f.b);
    return float4(r, 1.0);
}
)MSL";

const char* internalShaderSource() { return kInternal; }

}  // namespace d3d9m
