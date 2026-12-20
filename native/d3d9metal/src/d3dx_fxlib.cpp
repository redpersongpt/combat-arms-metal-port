// d3dx_fxlib.cpp - hand-written MSL ports of the Combat Arms D3DX effects and ps.1.x shaders.
//
// Sources (client SHADERS.rez / PS.rez, identical in Services/DServer/Game):
//   SHADERS/FULLSCREEN/{BLOOM,GBLUR,JITTER,NIGHTVISION,SATURATE,BLACKANDWHITE}.FX,
//   SHADERS/SPRITE/REFRACT.FX, PS/{SCREENGLOW,ENVBUMPMAP,BLURSHADOW}.PSH
//
// Translation rules (exact D3D9 semantics, see d3dx_fxlib.h for the constant register layout):
//   * vertex functions write every D3D9MVaryings member (HLSL TEXCOORDn -> tcN, COLOR0 ->
//     diffuse; unwritten outputs are 0) and add the D3D9 half-pixel offset (fx_pos);
//   * fragment functions take D3D9MVaryings, so they also work behind the fixed-function vertex
//     stage (passes without a VertexShader, and XYZRHW vertices which bypass vertex shaders);
//   * sampler registers follow the HLSL compiler's allocation (declaration order of the
//     samplers a pixel shader uses); states not listed in a sampler_state block are left as
//     the device has them (D3DX only sets the listed ones);
//   * ps_2_0 sqrt(x) is rcp(rsq(|x|)) on D3D9 hardware -> sqrt(abs(x));
//   * ps.1.x: constants clamped to [-1,1], results to [-PixelShader1xMaxValue, +] = [-8,8],
//     _bx2 = (x-0.5)*2, texm3x3pad/texm3x3vspec as in the D3D9 reference rasterizer.
#include "d3dx_fxlib.h"

#include <cstring>

namespace d3d9m {
namespace fx {

uint64_t sourceHash(const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) {
        const uint8_t c = b[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f' || c == 0) continue;
        h = (h ^ c) * 0x100000001b3ull;
    }
    return h;
}

// ---------------------------------------------------------------------------------------------
// MSL
// ---------------------------------------------------------------------------------------------
#define FX_COMMON                                                                                  \
    "inline D3D9MVaryings fx_out() {\n"                                                            \
    "    D3D9MVaryings o;\n"                                                                       \
    "    o.pos = float4(0.0); o.diffuse = float4(0.0); o.specular = float4(0.0); o.fog = 0.0;\n"   \
    "    o.tc0 = o.tc1 = o.tc2 = o.tc3 = o.tc4 = o.tc5 = o.tc6 = o.tc7 = float4(0.0);\n"           \
    "    return o;\n"                                                                              \
    "}\n"                                                                                          \
    "// D3D9 pixel centres are on integer coordinates: shift by half a pixel like the\n"           \
    "// fixed-function stage so clip-space positions cover the same pixels as on D3D9.\n"          \
    "inline float4 fx_pos(float4 p, constant D3D9MVSUniforms& U) {\n"                              \
    "    p.xy += U.viewportZ.zw * p.w;\n"                                                          \
    "    return p;\n"                                                                              \
    "}\n"                                                                                          \
    "// HLSL mul(M, v) for a matrix parameter stored by rows in c[r..r+3].\n"                     \
    "inline float4 fx_mul(constant float4* c, int r, float4 v) {\n"                                \
    "    return float4(dot(c[r], v), dot(c[r + 1], v), dot(c[r + 2], v), dot(c[r + 3], v));\n"     \
    "}\n"

// The CommonVS of GBLUR/JITTER/NIGHTVISION: full-screen quad from sign(position).
#define FX_COMMONVS                                                                                \
    "struct fs_in { float4 pos [[attribute(0)]]; };\n"                                             \
    "vertex D3D9MVaryings common_vs(fs_in in [[stage_in]], constant D3D9MVSUniforms& U [[buffer(0)]]) {\n" \
    "    D3D9MVaryings o = fx_out();\n"                                                            \
    "    float4 outPos = float4(in.pos.xyz, 1.0);\n"                                               \
    "    outPos.xy = sign(outPos.xy);\n"                                                           \
    "    o.pos = fx_pos(float4(outPos.xy, 0.0, 1.0), U);\n"                                        \
    "    float2 tex = 0.5 * outPos.xy + 0.5;\n"                                                    \
    "    tex.y = 1.0 - tex.y;\n"                                                                   \
    "    o.tc0 = float4(tex, 0.0, 0.0);\n"                                                         \
    "    return o;\n"                                                                              \
    "}\n"

// BLOOM.FX  c0 SceneIntensity, c1 GlowIntensity, c2 HighlightThreshold, c3 HighlightIntensity,
//           c4 vViewportSize, c5 downsampleScale, c6 BlurWidth, c7..c13 weights7[7]
static const char* kBloomMSL = FX_COMMON R"MSL(
struct bloom_in { float4 pos [[attribute(0)]]; float4 tc [[attribute(7)]]; };

vertex D3D9MVaryings bloom_vs_downsample(bloom_in in [[stage_in]], constant D3D9MVSUniforms& U [[buffer(0)]],
                                         constant float4* c [[buffer(2)]]) {
    D3D9MVaryings o = fx_out();
    float2 texelSize = c[5].x / c[4].xy;
    float2 s = in.tc.xy;
    o.pos = fx_pos(in.pos, U);
    o.tc0.xy = s;
    o.tc1.xy = s + float2(2, 0) * texelSize;
    o.tc2.xy = s + float2(2, 2) * texelSize;
    o.tc3.xy = s + float2(0, 2) * texelSize;
    return o;
}

static D3D9MVaryings bloom_blur(bloom_in in, constant D3D9MVSUniforms& U, constant float4* c, float2 direction) {
    D3D9MVaryings o = fx_out();   // (VS_OUTPUT_BLUR)0
    o.pos = fx_pos(in.pos, U);
    float2 texelSize = c[6].x / c[4].xy;
    float2 s = in.tc.xy - texelSize * (7 - 1) * 0.5 * direction;
    o.tc0.xy = s + texelSize * 0 * direction;
    o.tc1.xy = s + texelSize * 1 * direction;
    o.tc2.xy = s + texelSize * 2 * direction;
    o.tc3.xy = s + texelSize * 3 * direction;
    o.tc4.xy = s + texelSize * 4 * direction;
    o.tc5.xy = s + texelSize * 5 * direction;
    o.tc6.xy = s + texelSize * 6 * direction;
    return o;
}
vertex D3D9MVaryings bloom_vs_blur_h(bloom_in in [[stage_in]], constant D3D9MVSUniforms& U [[buffer(0)]],
                                     constant float4* c [[buffer(2)]]) {
    return bloom_blur(in, U, c, float2(1, 0));
}
vertex D3D9MVaryings bloom_vs_blur_v(bloom_in in [[stage_in]], constant D3D9MVSUniforms& U [[buffer(0)]],
                                     constant float4* c [[buffer(2)]]) {
    return bloom_blur(in, U, c, float2(0, 1));
}
vertex D3D9MVaryings bloom_vs_quad(bloom_in in [[stage_in]], constant D3D9MVSUniforms& U [[buffer(0)]],
                                   constant float4* c [[buffer(2)]]) {
    D3D9MVaryings o = fx_out();
    float2 texelSize = 1.0 / c[4].xy;
    o.pos = fx_pos(in.pos, U);
    o.tc0.xy = in.tc.xy + texelSize * 0.5;
    o.tc1.xy = in.tc.xy + texelSize * 0.5 / c[5].x;
    return o;
}

fragment float4 bloom_ps_downsample(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                                    constant float4* c [[buffer(1)]],
                                    texture2d<float> tex [[texture(0)]], sampler smp [[sampler(0)]]) {
    float4 r = tex.sample(smp, in.tc0.xy, D3D9M_BIAS(U, 0)) * 0.25;
    r += tex.sample(smp, in.tc1.xy, D3D9M_BIAS(U, 0)) * 0.25;
    r += tex.sample(smp, in.tc2.xy, D3D9M_BIAS(U, 0)) * 0.25;
    r += tex.sample(smp, in.tc3.xy, D3D9M_BIAS(U, 0)) * 0.25;
    // highlights(): smoothstep(HighlightThreshold, 1.0, luminance(c.rgb))
    r.a = smoothstep(c[2].x, 1.0, dot(r.rgb, float3(0.3, 0.59, 0.11)));
    return r;
}

fragment float4 bloom_ps_blur7(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                               constant float4* c [[buffer(1)]],
                               texture2d<float> tex [[texture(0)]], sampler smp [[sampler(0)]]) {
    float4 r = float4(0.0);
    r += tex.sample(smp, in.tc0.xy, D3D9M_BIAS(U, 0)) * c[7].x;
    r += tex.sample(smp, in.tc1.xy, D3D9M_BIAS(U, 0)) * c[8].x;
    r += tex.sample(smp, in.tc2.xy, D3D9M_BIAS(U, 0)) * c[9].x;
    r += tex.sample(smp, in.tc3.xy, D3D9M_BIAS(U, 0)) * c[10].x;
    r += tex.sample(smp, in.tc4.xy, D3D9M_BIAS(U, 0)) * c[11].x;
    r += tex.sample(smp, in.tc5.xy, D3D9M_BIAS(U, 0)) * c[12].x;
    r += tex.sample(smp, in.tc6.xy, D3D9M_BIAS(U, 0)) * c[13].x;
    return r;
}

fragment float4 bloom_ps_comp(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                              constant float4* c [[buffer(1)]],
                              texture2d<float> sceneTex [[texture(0)]], sampler sceneSmp [[sampler(0)]],
                              texture2d<float> blurTex [[texture(1)]], sampler blurSmp [[sampler(1)]]) {
    float4 orig = sceneTex.sample(sceneSmp, in.tc0.xy, D3D9M_BIAS(U, 0));
    float4 blur = blurTex.sample(blurSmp, in.tc1.xy, D3D9M_BIAS(U, 1));
    return c[0].x * orig + c[1].x * blur + c[3].x * blur.a;
}
)MSL";

// GBLUR.FX  c0 vViewportSize
static const char* kGBlurMSL = FX_COMMON FX_COMMONVS R"MSL(
fragment float4 gblur_ps_downsample(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                                    constant float4* c [[buffer(1)]],
                                    texture2d<float> screen [[texture(0)]], sampler smp [[sampler(0)]]) {
    float2 tex = in.tc0.xy;
    float2 pixelSize = 1.0 / float2(c[0].x, c[0].y);
    float4 cOut = screen.sample(smp, float2(tex.x - pixelSize.x, tex.y + pixelSize.y), D3D9M_BIAS(U, 0));
    cOut += screen.sample(smp, float2(tex.x + pixelSize.x, tex.y + pixelSize.y), D3D9M_BIAS(U, 0));
    cOut += screen.sample(smp, float2(tex.x + pixelSize.x, tex.y - pixelSize.y), D3D9M_BIAS(U, 0));
    cOut += screen.sample(smp, float2(tex.x - pixelSize.x, tex.y - pixelSize.y), D3D9M_BIAS(U, 0));
    return cOut * 0.25;
}
fragment float4 gblur_ps_gaussian1(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                                   constant float4* c [[buffer(1)]],
                                   texture2d<float> blur [[texture(0)]], sampler smp [[sampler(0)]]) {
    float2 tex = in.tc0.xy;
    float2 pixelSize = 8.0 / float2(c[0].x, c[0].y);
    float4 cOut = 0.5 * blur.sample(smp, tex, D3D9M_BIAS(U, 0));
    cOut += 0.25 * blur.sample(smp, float2(tex.x, tex.y + pixelSize.y), D3D9M_BIAS(U, 0));
    cOut += 0.25 * blur.sample(smp, float2(tex.x, tex.y - pixelSize.y), D3D9M_BIAS(U, 0));
    return cOut;
}
fragment float4 gblur_ps_gaussian2(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                                   constant float4* c [[buffer(1)]],
                                   texture2d<float> screen [[texture(0)]], sampler smp [[sampler(0)]]) {
    float2 tex = in.tc0.xy;
    float2 pixelSize = 8.0 / float2(c[0].x, c[0].y);
    float4 cOut = 0.5 * screen.sample(smp, tex, D3D9M_BIAS(U, 0));
    cOut += 0.25 * screen.sample(smp, float2(tex.x + pixelSize.x, tex.y), D3D9M_BIAS(U, 0));
    cOut += 0.25 * screen.sample(smp, float2(tex.x - pixelSize.x, tex.y), D3D9M_BIAS(U, 0));
    return cOut;
}
fragment float4 gblur_ps_merge(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                               constant float4* c [[buffer(1)]],
                               texture2d<float> screen [[texture(0)]], sampler screenSmp [[sampler(0)]],
                               texture2d<float> blur [[texture(1)]], sampler blurSmp [[sampler(1)]],
                               texture2d<float> dot_ [[texture(2)]], sampler dotSmp [[sampler(2)]]) {
    float2 tex = in.tc0.xy;
    float4 dotColor = dot_.sample(dotSmp, tex, D3D9M_BIAS(U, 2));
    float4 srcColor = screen.sample(screenSmp, tex, D3D9M_BIAS(U, 0));
    float4 blurColor = blur.sample(blurSmp, tex, D3D9M_BIAS(U, 1));
    float4 cOut = srcColor * dotColor.a;
    cOut += blurColor * (1.0 - dotColor.a);
    return cOut;
}
)MSL";

// JITTER.FX  c0 vViewportSize, c1 depth_modulator, c2 heatBiasScale, c3 random_frac
static const char* kJitterMSL = FX_COMMON FX_COMMONVS R"MSL(
fragment float4 jitter_ps(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                          constant float4* c [[buffer(1)]],
                          texture2d<float> rtt [[texture(0)]], sampler rttSmp [[sampler(0)]],
                          texture2d<float> noise [[texture(1)]], sampler noiseSmp [[sampler(1)]]) {
    float2 tex = in.tc0.xy;
    float4 depth = rtt.sample(rttSmp, tex, D3D9M_BIAS(U, 0));
    float interference = noise.sample(noiseSmp, tex + float2(c[3].x, c[3].y), D3D9M_BIAS(U, 1)).x;   // float4 -> float: .x
    return depth * interference;
}
)MSL";

// NIGHTVISION.FX  c0 vViewportSize, c1 random_frac, c2 vGreenExtrude, c3 vBrightBoost
static const char* kNightVisionMSL = FX_COMMON FX_COMMONVS R"MSL(
fragment float4 nightvision_ps(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                               constant float4* c [[buffer(1)]],
                               texture2d<float> rtt [[texture(0)]], sampler rttSmp [[sampler(0)]],
                               texture2d<float> noise [[texture(1)]], sampler noiseSmp [[sampler(1)]]) {
    float2 tex = in.tc0.xy;
    float4 depth = rtt.sample(rttSmp, tex, D3D9M_BIAS(U, 0));
    depth *= (depth + c[2]);
    depth *= (depth + c[3]);
    float interference = noise.sample(noiseSmp, tex + float2(c[1].x, c[1].y), D3D9M_BIAS(U, 1)).x;
    return depth * interference * 10.0;
}
)MSL";

// SATURATE.FX  c0 Desat
static const char* kSaturateMSL = FX_COMMON R"MSL(
fragment float4 saturate_ps(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                            constant float4* c [[buffer(1)]],
                            texture2d<float> rtt [[texture(0)]], sampler smp [[sampler(0)]]) {
    float3 scnColor = rtt.sample(smp, in.tc0.xy, D3D9M_BIAS(U, 0)).xyz;
    float3 grayXfer = float3(0.3, 0.59, 0.11);
    float3 gray = float3(dot(grayXfer, scnColor));
    float3 result = mix(gray, scnColor, c[0].x);   // HLSL lerp(a, b, t) = a + (b - a) * t
    return float4(result, 1.0);
}
)MSL";

// BLACKANDWHITE.FX  c0 RGB2Y, c1 Alpha
static const char* kBlackWhiteMSL = FX_COMMON R"MSL(
fragment float4 blackwhite_ps(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                              constant float4* c [[buffer(1)]],
                              texture2d<float> src [[texture(0)]], sampler smp [[sampler(0)]]) {
    float3 color = src.sample(smp, in.tc0.xy, D3D9M_BIAS(U, 0)).xyz;
    float3 o = float3(dot(color, c[0].xyz));
    return float4(o, c[1].x);
}
)MSL";

// REFRACT.FX  c0 diffuse, c1 c0, c2 c1, c3..6 worldMatrix, c7..10 viewProjMatrix,
//             c11..14 modelviewproj, c15..18 modelview, c19..22 view
static const char* kRefractMSL = FX_COMMON R"MSL(
struct refract_in {
    float4 pos [[attribute(0)]];
    float4 color [[attribute(5)]];
    float4 tc [[attribute(7)]];
};

vertex D3D9MVaryings refract_vs(refract_in in [[stage_in]], constant D3D9MVSUniforms& U [[buffer(0)]],
                                constant float4* c [[buffer(2)]]) {
    D3D9MVaryings o = fx_out();
    float4 newPos = fx_mul(c, 3, float4(in.pos.xyz, 1.0));   // mul(worldMatrix, pos)
    newPos = fx_mul(c, 7, newPos);                            // mul(viewProjMatrix, newPos)
    o.pos = fx_pos(newPos, U);
    o.diffuse = saturate(in.color);                           // vs_1_1 oD0 is clamped to [0,1]
    o.tc0.xy = in.tc.xy;
    // GetScreenTexCoords
    o.tc1 = float4(newPos.x * 0.5 + newPos.w * 0.5, newPos.w * 0.5 - newPos.y * 0.5, newPos.w, newPos.w);
    return o;
}

fragment float4 refract_ps(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                           constant float4* c [[buffer(1)]],
                           texture2d<float> normalMap [[texture(0)]], sampler normalSmp [[sampler(0)]],
                           texture2d<float> backbuffer [[texture(1)]], sampler backSmp [[sampler(1)]]) {
    float4 color = saturate(in.diffuse);
    float4 normal = normalMap.sample(normalSmp, in.tc0.xy, D3D9M_BIAS(U, 0));
    normal.xy = normal.xy * 2.0 - 1.0;
    normal.z = sqrt(abs(1.0 - dot(normal.xy, normal.xy)));   // ps_2_0: rcp(rsq(|x|))
    normal.xyz = normalize(normal.xyz);
    normal = (normal * color.a) + (float4(0.0, 0.0, 1.0, 0.0) * (1.0 - color.a));
    float4 refr = backbuffer.sample(backSmp, (in.tc1.xy / in.tc1.w) + (0.02 * normal.xy), D3D9M_BIAS(U, 1));
    return refr * color;
}
)MSL";

// ---- ps.1.x ----
#define PS1_COMMON                                                                                 \
    "inline float4 ps1_c(float4 v) { return clamp(v, -1.0, 1.0); }   // ps_1_x constant range\n"   \
    "inline float4 ps1_r(float4 v) { return clamp(v, -8.0, 8.0); }   // PixelShader1xMaxValue\n"

// SCREENGLOW.PSH (ps.1.1): r0 = c0*t0 + c1*t1 + c2*t2 + c3*t3
static const char* kScreenGlowMSL = PS1_COMMON R"MSL(
fragment float4 psh_screenglow(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                               constant float4* c [[buffer(1)]],
                               texture2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]],
                               texture2d<float> tex1 [[texture(1)]], sampler s1 [[sampler(1)]],
                               texture2d<float> tex2 [[texture(2)]], sampler s2 [[sampler(2)]],
                               texture2d<float> tex3 [[texture(3)]], sampler s3 [[sampler(3)]]) {
    float4 t0 = tex0.sample(s0, in.tc0.xy, D3D9M_BIAS(U, 0));
    float4 t1 = tex1.sample(s1, in.tc1.xy, D3D9M_BIAS(U, 1));
    float4 t2 = tex2.sample(s2, in.tc2.xy, D3D9M_BIAS(U, 2));
    float4 t3 = tex3.sample(s3, in.tc3.xy, D3D9M_BIAS(U, 3));
    float4 r0 = ps1_r(ps1_c(c[0]) * t0);
    r0 = ps1_r(ps1_c(c[1]) * t1 + r0);
    r0 = ps1_r(ps1_c(c[2]) * t2 + r0);
    r0 = ps1_r(ps1_c(c[3]) * t3 + r0);
    return r0;
}
)MSL";

// BLURSHADOW.PSH (ps.1.1): def c0 0.25 -> average of the four stages
static const char* kBlurShadowMSL = PS1_COMMON R"MSL(
fragment float4 psh_blurshadow(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                               texture2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]],
                               texture2d<float> tex1 [[texture(1)]], sampler s1 [[sampler(1)]],
                               texture2d<float> tex2 [[texture(2)]], sampler s2 [[sampler(2)]],
                               texture2d<float> tex3 [[texture(3)]], sampler s3 [[sampler(3)]]) {
    const float4 c0 = float4(0.25);   // def c0, 0.25, 0.25, 0.25, 0.25
    float4 t0 = tex0.sample(s0, in.tc0.xy, D3D9M_BIAS(U, 0));
    float4 t1 = tex1.sample(s1, in.tc1.xy, D3D9M_BIAS(U, 1));
    float4 t2 = tex2.sample(s2, in.tc2.xy, D3D9M_BIAS(U, 2));
    float4 t3 = tex3.sample(s3, in.tc3.xy, D3D9M_BIAS(U, 3));
    float4 r0 = ps1_r(c0 * t0);
    r0 = ps1_r(c0 * t1 + r0);
    r0 = ps1_r(c0 * t2 + r0);
    r0 = ps1_r(c0 * t3 + r0);
    return r0;
}
)MSL";

// ENVBUMPMAP.PSH (ps.1.0):
//   tex t0; texm3x3pad t1, t0_bx2; texm3x3pad t2, t0_bx2; texm3x3vspec t3, t0_bx2
//   mul_x2 r0.rgb, v0, t3  +  mul r0.a, c0, v0
static const char* kEnvBumpMapMSL = PS1_COMMON R"MSL(
fragment float4 psh_envbumpmap(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                               constant float4* c [[buffer(1)]],
                               texture2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]],
                               texturecube<float> tex3 [[texture(3)]], sampler s3 [[sampler(3)]]) {
    float4 t0 = tex0.sample(s0, in.tc0.xy, D3D9M_BIAS(U, 0));
    float3 n = (t0.rgb - 0.5) * 2.0;                                   // t0_bx2
    float3 N = float3(dot(in.tc1.xyz, n), dot(in.tc2.xyz, n), dot(in.tc3.xyz, n));
    float3 E = float3(in.tc1.w, in.tc2.w, in.tc3.w);                   // eye vector in the q's
    float3 R = 2.0 * dot(N, E) / dot(N, N) * N - E;                    // texm3x3vspec reflection
    float4 t3 = tex3.sample(s3, R, D3D9M_BIAS(U, 3));
    float4 v0 = saturate(in.diffuse);
    float4 r0;
    r0.rgb = ps1_r(float4(v0.rgb * t3.rgb * 2.0, 0.0)).rgb;              // mul_x2 r0.rgb, v0, t3
    r0.a = ps1_r(ps1_c(c[0]) * v0).a;                                   // + mul r0.a, c0, v0
    return r0;
}
)MSL";

// ---------------------------------------------------------------------------------------------
// tables
// ---------------------------------------------------------------------------------------------
namespace {

ParamDef pFloat(const char* n, int reg, std::vector<float> def = {}) {
    return {n, D3DXPC_SCALAR, D3DXPT_FLOAT, 1, 1, 0, reg, std::move(def)};
}
ParamDef pVec(const char* n, int cols, int reg, std::vector<float> def = {}) {
    return {n, D3DXPC_VECTOR, D3DXPT_FLOAT, 1, cols, 0, reg, std::move(def)};
}
ParamDef pFloatArray(const char* n, int count, int reg, std::vector<float> def = {}) {
    return {n, D3DXPC_SCALAR, D3DXPT_FLOAT, 1, 1, count, reg, std::move(def)};
}
ParamDef pMatrix(const char* n, int reg) { return {n, D3DXPC_MATRIX_COLUMNS, D3DXPT_FLOAT, 4, 4, 0, reg, {}}; }
ParamDef pTexture(const char* n) { return {n, D3DXPC_OBJECT, D3DXPT_TEXTURE, 1, 1, 0, -1, {}}; }

const std::vector<StateDef> kNoZ = {{D3DRS_ZWRITEENABLE, FALSE}, {D3DRS_ZENABLE, FALSE}, {D3DRS_LIGHTING, FALSE}};

std::vector<EffectDef> buildEffects() {
    std::vector<EffectDef> v;
    const std::vector<StateDef> bloomSamp = {{D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP},
                                             {D3DSAMP_ADDRESSW, D3DTADDRESS_CLAMP}, {D3DSAMP_MIPFILTER, D3DTEXF_NONE},
                                             {D3DSAMP_MINFILTER, D3DTEXF_LINEAR}, {D3DSAMP_MAGFILTER, D3DTEXF_LINEAR}};
    const std::vector<StateDef> linClamp = {{D3DSAMP_MINFILTER, D3DTEXF_LINEAR}, {D3DSAMP_MAGFILTER, D3DTEXF_LINEAR},
                                            {D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP}};
    const std::vector<StateDef> clampOnly = {{D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP}};

    {   // ---- BLOOM ----
        EffectDef e;
        e.name = "SHADERS/FULLSCREEN/BLOOM.FX";
        e.hashes = {0x1fbc1ab5f30ba837ull};
        e.msl = kBloomMSL;
        e.params = {pFloat("SceneIntensity", 0, {0.95f}), pFloat("GlowIntensity", 1, {0.5f}),
                    pFloat("HighlightThreshold", 2, {0.8f}), pFloat("HighlightIntensity", 3, {0.0f}),
                    pVec("vViewportSize", 2, 4), pFloat("downsampleScale", 5, {0.25f}), pFloat("BlurWidth", 6, {0.125f}),
                    pTexture("SceneMap"), pTexture("DownsampleMap"), pTexture("HBlurMap"), pTexture("FinalBlurMap"),
                    pFloatArray("weights7", 7, 7, {0.05f, 0.1f, 0.2f, 0.3f, 0.2f, 0.1f, 0.05f})};
        e.samplers = {{"SceneSampler", "SceneMap", bloomSamp}, {"DownsampleSampler", "DownsampleMap", bloomSamp},
                      {"HBlurSampler", "HBlurMap", bloomSamp}, {"FinalBlurSampler", "FinalBlurMap", bloomSamp}};
        TechniqueDef t;
        t.name = "Bloom";
        t.passes = {{"DownSample", "bloom_vs_downsample", "bloom_ps_downsample", kNoZ, {{0, "SceneSampler"}}},
                    {"GlowH", "bloom_vs_blur_h", "bloom_ps_blur7", kNoZ, {{0, "DownsampleSampler"}}},
                    {"GlowV", "bloom_vs_blur_v", "bloom_ps_blur7", kNoZ, {{0, "HBlurSampler"}}},
                    {"FinalComp", "bloom_vs_quad", "bloom_ps_comp",
                     {{D3DRS_CULLMODE, D3DCULL_NONE}, {D3DRS_ZENABLE, FALSE}, {D3DRS_ZWRITEENABLE, FALSE}},
                     {{0, "SceneSampler"}, {1, "FinalBlurSampler"}}}};
        e.techniques = {t};
        e.numRegs = 14;
        v.push_back(e);
    }
    {   // ---- GBLUR ----
        EffectDef e;
        e.name = "SHADERS/FULLSCREEN/GBLUR.FX";
        e.hashes = {0x0833c7f71192a273ull};
        e.msl = kGBlurMSL;
        e.params = {pTexture("tTexture"), pTexture("tBlurTexture"), pTexture("tDotTexture"), pVec("vViewportSize", 2, 0)};
        e.samplers = {{"g_Screen", "tTexture", linClamp}, {"g_BlurScreen", "tBlurTexture", linClamp},
                      {"g_DotTexture", "tDotTexture", linClamp}};
        TechniqueDef t;
        t.name = "Blur";
        t.passes = {{"P0", "common_vs", "gblur_ps_downsample", kNoZ, {{0, "g_Screen"}}},
                    {"P1", "common_vs", "gblur_ps_gaussian1", kNoZ, {{0, "g_BlurScreen"}}},
                    {"P2", "common_vs", "gblur_ps_gaussian2", kNoZ, {{0, "g_Screen"}}},
                    {"P3", "common_vs", "gblur_ps_merge", kNoZ,
                     {{0, "g_Screen"}, {1, "g_BlurScreen"}, {2, "g_DotTexture"}}}};
        e.techniques = {t};
        e.numRegs = 1;
        v.push_back(e);
    }
    {   // ---- JITTER ----
        EffectDef e;
        e.name = "SHADERS/FULLSCREEN/JITTER.FX";
        e.hashes = {0xa108afdb23f62cffull};
        e.msl = kJitterMSL;
        e.params = {pTexture("tRTTexture"), pTexture("tNoiseTexture"), pTexture("tLookupTexture"),
                    pVec("vViewportSize", 2, 0), pVec("depth_modulator", 4, 1), pVec("heatBiasScale", 4, 2),
                    pVec("random_frac", 4, 3)};
        e.samplers = {{"g_RTT", "tRTTexture", clampOnly},
                      {"g_Noise", "tNoiseTexture",
                       {{D3DSAMP_MINFILTER, D3DTEXF_LINEAR}, {D3DSAMP_MAGFILTER, D3DTEXF_LINEAR},
                        {D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP}}},
                      {"g_Lookup", "tLookupTexture", linClamp}};
        e.techniques = {{"Jitter", {{"P0", "common_vs", "jitter_ps", kNoZ, {{0, "g_RTT"}, {1, "g_Noise"}}}}}};
        e.numRegs = 4;
        v.push_back(e);
    }
    {   // ---- NIGHTVISION ----
        EffectDef e;
        e.name = "SHADERS/FULLSCREEN/NIGHTVISION.FX";
        e.hashes = {0xa1940657279a58efull};
        e.msl = kNightVisionMSL;
        e.params = {pTexture("tRTTexture"), pTexture("tNoiseTexture"), pTexture("tLookupTexture"),
                    pVec("vViewportSize", 2, 0), pVec("random_frac", 4, 1),
                    pVec("vGreenExtrude", 4, 2, {0.5f, 1.0f, 0.5f, 0.0f}), pVec("vBrightBoost", 4, 3, {0.9f, 1.0f, 0.9f, 0.0f})};
        e.samplers = {{"g_RTT", "tRTTexture", clampOnly},
                      {"g_Noise", "tNoiseTexture",
                       {{D3DSAMP_MINFILTER, D3DTEXF_POINT}, {D3DSAMP_MAGFILTER, D3DTEXF_POINT},
                        {D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP}}},
                      {"g_Lookup", "tLookupTexture", linClamp}};
        e.techniques = {{"NightVision", {{"P0", "common_vs", "nightvision_ps", kNoZ, {{0, "g_RTT"}, {1, "g_Noise"}}}}}};
        e.numRegs = 4;
        v.push_back(e);
    }
    {   // ---- SATURATE ----
        EffectDef e;
        e.name = "SHADERS/FULLSCREEN/SATURATE.FX";
        e.hashes = {0x5ff458ce219b1979ull};
        e.msl = kSaturateMSL;
        e.params = {pTexture("tRTTexture"), pFloat("Desat", 0, {0.5f})};
        e.samplers = {{"g_RTT", "tRTTexture",
                       {{D3DSAMP_MINFILTER, D3DTEXF_POINT}, {D3DSAMP_MAGFILTER, D3DTEXF_POINT},
                        {D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP}}}};
        e.techniques = {{"Saturate", {{"P0", "", "saturate_ps", kNoZ, {{0, "g_RTT"}}}}}};
        e.numRegs = 1;
        v.push_back(e);
    }
    {   // ---- BLACKANDWHITE ----
        EffectDef e;
        e.name = "SHADERS/FULLSCREEN/BLACKANDWHITE.FX";
        e.hashes = {0x63246b60627386b1ull};
        e.msl = kBlackWhiteMSL;
        e.params = {pTexture("SrcMap"), pVec("RGB2Y", 3, 0, {0.29900f, 0.58700f, 0.11400f}), pFloat("Alpha", 1)};
        e.samplers = {{"SrcSamp", "SrcMap", linClamp}};
        e.techniques = {{"TShader", {{"P0", "", "blackwhite_ps", {}, {{0, "SrcSamp"}}}}}};
        e.numRegs = 2;
        v.push_back(e);
    }
    {   // ---- REFRACT ----
        EffectDef e;
        e.name = "SHADERS/SPRITE/REFRACT.FX";
        e.hashes = {0xbdf5c4f6a71d9bbbull};
        e.msl = kRefractMSL;
        e.params = {pVec("diffuse", 4, 0, {1, 1, 1, 1}), pVec("c0", 4, 1, {0.299f, 0.587f, 0.114f, 0}),
                    pVec("c1", 4, 2, {0.191f, -0.054f, -0.221f, 0}), pMatrix("worldMatrix", 3),
                    pMatrix("viewProjMatrix", 7), pMatrix("modelviewproj", 11), pMatrix("modelview", 15),
                    pMatrix("view", 19), pTexture("texture0"), pTexture("texture1"), pTexture("backbuffer"),
                    pTexture("rendertarget")};
        const std::vector<StateDef> lin3 = {{D3DSAMP_MINFILTER, D3DTEXF_LINEAR}, {D3DSAMP_MAGFILTER, D3DTEXF_LINEAR},
                                            {D3DSAMP_MIPFILTER, D3DTEXF_LINEAR}};
        e.samplers = {{"normalmap_sampler", "texture0", lin3}, {"backbuffer_sampler", "backbuffer", lin3}};
        e.techniques = {
            {"Refraction",
             {{"p0", "refract_vs", "refract_ps", {{D3DRS_CULLMODE, D3DCULL_CCW}, {D3DRS_ALPHABLENDENABLE, FALSE}},
               {{0, "normalmap_sampler"}, {1, "backbuffer_sampler"}}}}},
            {"MultiplyBlend",
             {{"p0", "", "",
               {{D3DRS_CULLMODE, D3DCULL_CCW}, {D3DRS_ALPHABLENDENABLE, TRUE}, {D3DRS_SRCBLEND, D3DBLEND_ZERO},
                {D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR}},
               {}}}}};
        e.numRegs = 23;
        v.push_back(e);
    }
    return v;
}

std::vector<ShaderDef> buildShaders() {
    return {
        {"PS/SCREENGLOW.PSH", {0x559b5f5890a39411ull}, true, 0xFFFF0101u, kScreenGlowMSL, "psh_screenglow"},
        {"PS/BLURSHADOW.PSH", {0xce69b848aa4919fdull}, true, 0xFFFF0101u, kBlurShadowMSL, "psh_blurshadow"},
        {"PS/ENVBUMPMAP.PSH", {0x1fe5c58cd087c2bdull}, true, 0xFFFF0100u, kEnvBumpMapMSL, "psh_envbumpmap"},
    };
}

}  // namespace

const std::vector<EffectDef>& effects() {
    static const std::vector<EffectDef> v = buildEffects();
    return v;
}
const std::vector<ShaderDef>& shaders() {
    static const std::vector<ShaderDef> v = buildShaders();
    return v;
}
const EffectDef* findEffect(uint64_t h) {
    for (const EffectDef& e : effects())
        for (uint64_t x : e.hashes)
            if (x == h) return &e;
    return nullptr;
}
const ShaderDef* findShader(uint64_t h) {
    for (const ShaderDef& s : shaders())
        for (uint64_t x : s.hashes)
            if (x == h) return &s;
    return nullptr;
}
const ShaderDef* findShaderByName(const char* name) {
    for (const ShaderDef& s : shaders())
        if (s.name == name) return &s;
    return nullptr;
}

}  // namespace fx
}  // namespace d3d9m
