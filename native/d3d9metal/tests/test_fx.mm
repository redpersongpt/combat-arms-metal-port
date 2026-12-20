// test_fx.mm - Phase 5b: the ported D3DX effects / ps.1.x shaders and the D3DX texture helpers,
// driven only through the D3D9 + D3DX API (like render_a / render_b / the game's CShaderMgr) and
// checked against CPU reference math.
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "d3d9m_d3dx.h"
#include "testutil.h"

using namespace t;

namespace {


std::string readText(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// ---- CPU reference sampling (D3D9 conventions) ----
struct F4 { float r, g, b, a; };
F4 operator+(F4 a, F4 b) { return {a.r + b.r, a.g + b.g, a.b + b.b, a.a + b.a}; }
F4 operator*(F4 a, float s) { return {a.r * s, a.g * s, a.b * s, a.a * s}; }
F4 operator*(F4 a, F4 b) { return {a.r * b.r, a.g * b.g, a.b * b.b, a.a * b.a}; }

struct CImg {
    int w = 0, h = 0;
    std::vector<F4> px;
    bool opaque = false;   // X8 formats: alpha reads 1
    F4 at(int x, int y) const { return px[(size_t)y * w + x]; }
};
CImg toC(const Image& im, bool opaque) {
    CImg c;
    c.w = im.w;
    c.h = im.h;
    c.opaque = opaque;
    c.px.resize((size_t)c.w * c.h);
    for (int i = 0; i < c.w * c.h; i++) {
        const uint8_t* p = &im.bgra[(size_t)i * 4];
        c.px[i] = {p[2] / 255.f, p[1] / 255.f, p[0] / 255.f, opaque ? 1.f : p[3] / 255.f};
    }
    return c;
}
int wrapc(int i, int n, bool wrap) {
    if (wrap) return ((i % n) + n) % n;
    return std::min(n - 1, std::max(0, i));
}
// ambiguous: point sample too close to a texel edge to be deterministic
F4 sampleC(const CImg& im, float u, float v, bool linear, bool wrap, bool* ambiguous = nullptr) {
    if (!linear) {
        const float fx = u * im.w, fy = v * im.h;
        const float ex = fx - floorf(fx), ey = fy - floorf(fy);
        if (ambiguous && (ex < 0.02f || ex > 0.98f || ey < 0.02f || ey > 0.98f)) *ambiguous = true;
        return im.at(wrapc((int)floorf(fx), im.w, wrap), wrapc((int)floorf(fy), im.h, wrap));
    }
    const float fx = u * im.w - 0.5f, fy = v * im.h - 0.5f;
    const int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    const float tx = fx - x0, ty = fy - y0;
    auto P = [&](int x, int y) { return im.at(wrapc(x, im.w, wrap), wrapc(y, im.h, wrap)); };
    return (P(x0, y0) * (1 - tx) + P(x0 + 1, y0) * tx) * (1 - ty) + (P(x0, y0 + 1) * (1 - tx) + P(x0 + 1, y0 + 1) * tx) * ty;
}
int q8(float v) { return (int)lrintf(std::min(1.0f, std::max(0.0f, v)) * 255.0f); }

// Compare an image against a CPU function over a pixel grid; returns the max channel error.
struct CmpResult { int maxErr = 0, checked = 0, bad = 0; int bx = -1, by = -1; uint32_t got = 0, exp = 0; };
CmpResult compare(const Image& got, int step, const std::function<bool(int, int, F4&)>& expect, bool alpha, int tol) {
    CmpResult r;
    for (int y = step / 2; y < got.h; y += step)
        for (int x = step / 2; x < got.w; x += step) {
            F4 e;
            if (!expect(x, y, e)) continue;
            const uint8_t* p = got.px(x, y);
            int err = std::max({abs(p[2] - q8(e.r)), abs(p[1] - q8(e.g)), abs(p[0] - q8(e.b))});
            if (alpha) err = std::max(err, abs(p[3] - q8(e.a)));
            r.checked++;
            if (err > r.maxErr) {
                r.maxErr = err; r.bx = x; r.by = y;
                r.got = got.argb(x, y);
                r.exp = (uint32_t)q8(e.a) << 24 | (uint32_t)q8(e.r) << 16 | (uint32_t)q8(e.g) << 8 | (uint32_t)q8(e.b);
            }
            if (err > tol) r.bad++;
        }
    return r;
}
void report(const char* what, const CmpResult& r, int tol) {
    check(r.checked > 0 && r.bad == 0, "%s: %d pixels vs CPU reference, max error %d (tol %d)%s", what, r.checked,
          r.maxErr, tol, r.bad ? " <- mismatches" : "");
    if (r.bad) printf("      worst at (%d,%d): got %08X expected %08X, %d bad\n", r.bx, r.by, r.got, r.exp, r.bad);
}

// ---- vertices ----
struct TLV { float x, y, z, rhw; D3DCOLOR c; float u, v; };                  // XYZRHW|DIFFUSE|TEX1
struct LVT { float x, y, z; D3DCOLOR c; float u, v; };                       // XYZ|DIFFUSE|TEX1 (drawprim world)
const DWORD kTLV = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;
const DWORD kLVT = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;

void drawTL(D3D9MDevice* d, float x0, float y0, float x1, float y1, float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1,
            D3DCOLOR c = 0xFFFFFFFF) {
    TLV q[4] = {{x0, y0, 0, 1, c, u0, v0}, {x1, y0, 0, 1, c, u1, v0}, {x1, y1, 0, 1, c, u1, v1}, {x0, y1, 0, 1, c, u0, v1}};
    d->SetFVF(kTLV);
    d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(TLV));
}
// CShaderMgr::m_poly: screen-space corners (-0.05 .. W/H) drawn through the XYZ (world) path.
void drawGamePoly(D3D9MDevice* d, float W, float H) {
    LVT q[4] = {{-0.05f, -0.05f, 0, 0xFFFFFFFF, 0, 0}, {W, -0.05f, 0, 0xFFFFFFFF, 1, 0},
                {W, H, 0, 0xFFFFFFFF, 1, 1}, {-0.05f, H, 0, 0xFFFFFFFF, 0, 1}};
    d->SetFVF(kLVT);
    HRCHECK(d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(LVT)));
}
// CShaderMgr::m_poly_bloom (after Restore()): clip-space quad, v = 0 at the top.
void drawBloomPoly(D3D9MDevice* d) {
    LVT q[4] = {{-1, 1, 0, 0xFFFFFFFF, 0, 0}, {1, 1, 0, 0xFFFFFFFF, 1, 0},
                {1, -1, 0, 0xFFFFFFFF, 1, 1}, {-1, -1, 0, 0xFFFFFFFF, 0, 1}};
    d->SetFVF(kLVT);
    d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(LVT));
}

D3D9MTexture* makeRT(D3D9MDevice* d, UINT w, UINT h, D3DFORMAT f = D3DFMT_X8R8G8B8) {
    D3D9MTexture* t = nullptr;
    HRCHECK(d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, f, D3DPOOL_DEFAULT, &t, nullptr));
    return t;
}
void setRT(D3D9MDevice* d, D3D9MTexture* t) {
    D3D9MSurface* s = nullptr;
    t->GetSurfaceLevel(0, &s);
    d->SetRenderTarget(0, s);
    s->Release();
}
Image readTex(D3D9MDevice* d, D3D9MTexture* t) {
    D3D9MSurface* s = nullptr;
    t->GetSurfaceLevel(0, &s);
    Image im = readSurface(d, s);
    s->Release();
    return im;
}

// Runs one pass the way render_b's EFFECT_SHADER_MACRO does.
void runPass(ID3DXEffect* fx, UINT pass, const std::function<void()>& draw) {
    UINT n = 0;
    HRCHECK(fx->Begin(&n, 0));
    HRCHECK(fx->BeginPass(pass));
    HRCHECK(fx->CommitChanges());
    draw();
    HRCHECK(fx->EndPass());
    HRCHECK(fx->End());
}

ID3DXEffect* loadEffect(D3D9MDevice* d, const char* rel) {
    const std::string src = readText(gameDir() + "/" + rel);
    ID3DXEffect* fx = nullptr;
    ID3DXBuffer* err = nullptr;
    HRESULT hr = D3DXCreateEffect(d, src.data(), (UINT)src.size(), nullptr, nullptr, 0, nullptr, &fx, &err);
    check(SUCCEEDED(hr) && fx, "D3DXCreateEffect(%s) [%zu bytes of HLSL]%s%s", rel, src.size(), err ? ": " : "",
          err ? (const char*)err->GetBufferPointer() : "");
    if (err) err->Release();
    return fx;
}

D3D9MTexture* loadDTXTex(D3D9MDevice* d, const char* rel, CImg* cpu) {
    DTX dtx;
    if (!loadDTX(gameDir() + "/" + rel, dtx)) {
        check(false, "load %s", rel);
        return nullptr;
    }
    printf("  %s: %ux%u bpp-id %d, %zu mips\n", rel, dtx.w, dtx.h, dtx.bpp, dtx.mips.size());
    if (cpu) {
        Image im;
        im.w = dtx.w;
        im.h = dtx.h;
        im.bgra = decodeDTX(dtx);
        *cpu = toC(im, false);
    }
    return createTextureFromDTX(d, dtx);
}

const int W = 256, H = 192;

// Scene RT: BG.DTX (main menu background) stretched over a W x H X8R8G8B8 render target (fixed function).
D3D9MTexture* makeScene(D3D9MDevice* d, CImg& cpu) {
    D3D9MTexture* rt = makeRT(d, W, H);
    D3D9MTexture* bg = loadDTXTex(d, "UI_SCR_COMMON/BACKGROUND/BG.DTX", nullptr);
    setRT(d, rt);
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1, 0);
    d->SetTexture(0, bg);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    drawTL(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f);
    // a few saturated bars so the bloom highlights have something to find
    d->SetTexture(0, nullptr);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    drawTL(d, 20, 140, 120, 150, 0, 0, 1, 1, 0xFFFFFFFF);
    drawTL(d, 150, 20, 160, 120, 0, 0, 1, 1, 0xFFFFF0C0);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    if (bg) bg->Release();
    cpu = toC(readTex(d, rt), true);
    return rt;
}

void resetFF(D3D9MDevice* d) {
    for (int s = 0; s < 8; s++) d->SetTexture(s, nullptr);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
}

}  // namespace

// =============================================================================================
// k) the 7 D3DX effects
// =============================================================================================
void testEffects() {
    printf("\n== k) D3DX effects (BLOOM, GBLUR, JITTER, NIGHTVISION, SATURATE, BLACKANDWHITE, REFRACT) ==\n");
    D3D9MDevice* d = createDevice(W, H, false);
    HRCHECK(d->BeginScene());
    resetFF(d);
    CImg scene;
    D3D9MTexture* rt0 = makeScene(d, scene);   // HRENDERTARGET 0 / 4 / 5: the scene copy
    D3D9MTexture* out = makeRT(d, W, H, D3DFMT_A8R8G8B8);
    const float vp[2] = {(float)W, (float)H};

    // ---- registry / error path ----
    {
        const std::string old = readText(gameDir() + "/FX/SHADERS/FULLSCREEN/GBLUR.FX");   // older variant in FX.rez
        ID3DXEffect* fx = nullptr;
        ID3DXBuffer* err = nullptr;
        HRESULT hr = D3DXCreateEffect(d, old.data(), (UINT)old.size(), nullptr, nullptr, 0, nullptr, &fx, &err);
        check(hr == D3DXERR_INVALIDDATA && !fx && err && strstr((const char*)err->GetBufferPointer(), "no MSL port"),
              "unknown effect text rejected with D3DXERR_INVALIDDATA + message");
        if (err) err->Release();
        // whitespace / line endings do not matter
        std::string sat = readText(gameDir() + "/SHADERS/FULLSCREEN/SATURATE.FX");
        std::string lf;
        for (char c : sat)
            if (c != '\r') lf += c;
        lf += "\n\n";
        check(D3D9MFindRegisteredEffect(lf.data(), (UINT)lf.size(), nullptr) != nullptr,
              "registry lookup is whitespace/CRLF insensitive");
    }

    // ---- SATURATE (pixel shader only, XYZRHW like DRAWPRIM_TRANSFORM_SCREEN) ----
    {
        ID3DXEffect* fx = loadEffect(d, "SHADERS/FULLSCREEN/SATURATE.FX");
        if (fx) {
            float def = 0;
            fx->GetFloat("Desat", &def);
            check(fabsf(def - 0.5f) < 1e-6f, "SATURATE: const float Desat default 0.5 (got %g)", def);
            HRCHECK(fx->SetTechnique(fx->GetTechniqueByName("Saturate")));
            HRCHECK(fx->SetFloat("Desat", 0.25f));
            HRCHECK(fx->SetTexture("tRTTexture", rt0));
            d->SetRenderState(D3DRS_ZENABLE, TRUE);
            d->SetRenderState(D3DRS_LIGHTING, TRUE);
            setRT(d, out);
            UINT n = 0;
            HRCHECK(fx->Begin(&n, 0));
            HRCHECK(fx->BeginPass(0));
            DWORD z = 1;
            d->GetRenderState(D3DRS_ZENABLE, &z);
            check(n == 1 && z == FALSE, "SATURATE: 1 pass, pass sets ZEnable=false");
            drawTL(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f);
            fx->EndPass();
            fx->End();
            DWORD z2 = 0, l2 = 0;
            d->GetRenderState(D3DRS_ZENABLE, &z2);
            d->GetRenderState(D3DRS_LIGHTING, &l2);
            check(z2 == TRUE && l2 == TRUE, "SATURATE: End() restores ZEnable/Lighting");
            Image im = readTex(d, out);
            savePNG(im, "k_saturate.png");
            CmpResult r = compare(im, 1, [&](int x, int y, F4& e) {
                F4 s = scene.at(x, y);
                const float g = 0.3f * s.r + 0.59f * s.g + 0.11f * s.b;
                e = {g + (s.r - g) * 0.25f, g + (s.g - g) * 0.25f, g + (s.b - g) * 0.25f, 1};
                return true;
            }, true, 1);
            report("SATURATE lerp(gray, scene, 0.25) (point sampling)", r, 1);
            fx->Release();
        }
    }

    // ---- BLACKANDWHITE (pixel shader only, blended over the frame) ----
    {
        ID3DXEffect* fx = loadEffect(d, "SHADERS/FULLSCREEN/BLACKANDWHITE.FX");
        if (fx) {
            HRCHECK(fx->SetTechnique("TShader"));
            HRCHECK(fx->SetTexture("SrcMap", rt0));
            HRCHECK(fx->SetFloat("Alpha", 0.6f));
            setRT(d, out);
            d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF204060, 1, 0);
            d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);   // DRAWPRIM_BLEND_MOD_SRCALPHA
            d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            runPass(fx, 0, [&] { drawTL(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f); });
            d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            Image im = readTex(d, out);
            savePNG(im, "k_blackandwhite.png");
            const F4 bgc = {0x20 / 255.f, 0x40 / 255.f, 0x60 / 255.f, 1};
            CmpResult r = compare(im, 1, [&](int x, int y, F4& e) {
                F4 s = scene.at(x, y);
                const float Y = 0.299f * s.r + 0.587f * s.g + 0.114f * s.b;
                e = F4{Y, Y, Y, 0} * 0.6f + F4{bgc.r, bgc.g, bgc.b, 0} * 0.4f;
                return true;
            }, false, 2);
            report("BLACKANDWHITE Y*Alpha + dst*(1-Alpha)", r, 2);
            fx->Release();
        }
    }

    // ---- GBLUR: the four passes of CShaderMgr::SetEffectShader/RenderEffectShader(EFFECTSHADER_BLUR) ----
    {
        ID3DXEffect* fx = loadEffect(d, "SHADERS/FULLSCREEN/GBLUR.FX");
        CImg dotC;
        D3D9MTexture* dot = loadDTXTex(d, "SHADERS/IMAGE/SCOPEFOCUS.DTX", &dotC);
        if (fx && dot) {
            D3D9MTexture* r1 = makeRT(d, W / 4, H / 4);
            D3D9MTexture* r2 = makeRT(d, W / 4, H / 4);
            D3D9MTexture* r3 = makeRT(d, W / 4, H / 4);
            HRCHECK(fx->SetFloatArray("vViewportSize", vp, 2));
            HRCHECK(fx->SetTechnique("Blur"));
            const float pw = 1.0f / W, ph = 1.0f / H;
            // pass 0: downsample the scene into RT1
            setRT(d, r1);
            fx->SetTexture("tTexture", rt0);
            runPass(fx, 0, [&] { drawGamePoly(d, W, H); });
            Image i1 = readTex(d, r1);
            const int w1 = W / 4, h1 = H / 4;
            CmpResult c = compare(i1, 1, [&](int x, int y, F4& e) {
                const float u = (float)x / w1, v = (float)y / h1;
                e = (sampleC(scene, u - pw, v + ph, true, false) + sampleC(scene, u + pw, v + ph, true, false) +
                     sampleC(scene, u + pw, v - ph, true, false) + sampleC(scene, u - pw, v - ph, true, false)) * 0.25f;
                return true;
            }, false, 2);
            report("GBLUR P0 DownSamplingPS (4 bilinear taps, VS sign() quad)", c, 2);
            // pass 1: vertical gaussian RT1 -> RT2
            setRT(d, r2);
            fx->SetTexture("tBlurTexture", r1);
            runPass(fx, 1, [&] { drawGamePoly(d, W, H); });
            Image i2 = readTex(d, r2);
            CImg c1 = toC(i1, true);
            c = compare(i2, 1, [&](int x, int y, F4& e) {
                const float u = (float)x / w1, v = (float)y / h1, p = 8.0f / H;
                e = sampleC(c1, u, v, true, false) * 0.5f + sampleC(c1, u, v + p, true, false) * 0.25f +
                    sampleC(c1, u, v - p, true, false) * 0.25f;
                return true;
            }, false, 2);
            report("GBLUR P1 Gaussian1PS (vertical)", c, 2);
            // pass 2: horizontal gaussian RT2 -> RT3
            setRT(d, r3);
            fx->SetTexture("tTexture", r2);
            runPass(fx, 2, [&] { drawGamePoly(d, W, H); });
            Image i3 = readTex(d, r3);
            CImg c2 = toC(i2, true);
            c = compare(i3, 1, [&](int x, int y, F4& e) {
                const float u = (float)x / w1, v = (float)y / h1, p = 8.0f / W;
                e = sampleC(c2, u, v, true, false) * 0.5f + sampleC(c2, u + p, v, true, false) * 0.25f +
                    sampleC(c2, u - p, v, true, false) * 0.25f;
                return true;
            }, false, 2);
            report("GBLUR P2 Gaussian2PS (horizontal)", c, 2);
            // pass 3: merge with the scope focus mask
            setRT(d, out);
            fx->SetTexture("tTexture", rt0);
            fx->SetTexture("tBlurTexture", r3);
            fx->SetTexture("tDotTexture", dot);
            runPass(fx, 3, [&] { drawGamePoly(d, W, H); });
            Image io = readTex(d, out);
            savePNG(io, "k_gblur.png");
            CImg c3 = toC(i3, true);
            c = compare(io, 1, [&](int x, int y, F4& e) {
                const float u = (float)x / W, v = (float)y / H;
                const F4 dc = sampleC(dotC, u, v, true, false);
                e = sampleC(scene, u, v, true, false) * dc.a + sampleC(c3, u, v, true, false) * (1 - dc.a);
                return true;
            }, false, 4);
            report("GBLUR P3 MurgePS (scene*dot.a + blur*(1-dot.a), DXT5 mask)", c, 4);

            // D3D9 rule: pre-transformed (XYZRHW) vertices bypass the effect's vertex shader.
            setRT(d, out);
            fx->SetTexture("tTexture", rt0);
            runPass(fx, 2, [&] { drawTL(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f, 1, 0, 0, 1); });   // u flipped
            Image ib = readTex(d, out);
            c = compare(ib, 3, [&](int x, int y, F4& e) {
                const float u = 1.0f - (x + 0.5f) / W, v = (y + 0.5f) / H, p = 8.0f / W;
                e = sampleC(scene, u, v, true, false) * 0.5f + sampleC(scene, u + p, v, true, false) * 0.25f +
                    sampleC(scene, u - p, v, true, false) * 0.25f;
                return true;
            }, false, 2);
            report("GBLUR P2 with XYZRHW vertices: CommonVS bypassed, texcoords from the vertices", c, 2);
            r1->Release();
            r2->Release();
            r3->Release();
        }
        if (dot) dot->Release();
        if (fx) fx->Release();
    }

    // ---- BLOOM: DownSample -> GlowH -> GlowV -> FinalComp ----
    {
        ID3DXEffect* fx = loadEffect(d, "SHADERS/FULLSCREEN/BLOOM.FX");
        if (fx) {
            const int w1 = W / 4, h1 = H / 4;
            D3D9MTexture* r1 = makeRT(d, w1, h1, D3DFMT_A8R8G8B8);
            D3D9MTexture* r2 = makeRT(d, w1, h1, D3DFMT_A8R8G8B8);
            D3D9MTexture* r3 = makeRT(d, w1, h1, D3DFMT_A8R8G8B8);
            HRCHECK(fx->SetFloatArray("vViewportSize", vp, 2));
            HRCHECK(fx->SetTechnique("Bloom"));
            D3DXTECHNIQUE_DESC td;
            fx->GetTechniqueDesc(fx->GetCurrentTechnique(), &td);
            check(td.Passes == 4 && !strcmp(td.Name, "Bloom"), "BLOOM: technique Bloom with 4 passes");
            d->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
            setRT(d, r1);
            fx->SetTexture("SceneMap", rt0);
            runPass(fx, 0, [&] { drawBloomPoly(d); });
            DWORD cull = 0;
            d->GetRenderState(D3DRS_CULLMODE, &cull);
            check(cull == D3DCULL_CCW, "BLOOM: device cull mode untouched by passes that do not set it");
            d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);   // DRAWPRIM_CULL_NONE
            Image i1 = readTex(d, r1);
            CmpResult c = compare(i1, 1, [&](int x, int y, F4& e) {
                const float u = (float)x / w1, v = (float)y / h1, tx = 0.25f / W, ty = 0.25f / H;
                F4 s = sampleC(scene, u, v, true, false) * 0.25f + sampleC(scene, u + 2 * tx, v, true, false) * 0.25f +
                       sampleC(scene, u + 2 * tx, v + 2 * ty, true, false) * 0.25f +
                       sampleC(scene, u, v + 2 * ty, true, false) * 0.25f;
                const float l = 0.3f * s.r + 0.59f * s.g + 0.11f * s.b;
                const float t = std::min(1.0f, std::max(0.0f, (l - 0.8f) / 0.2f));
                s.a = t * t * (3 - 2 * t);
                e = s;
                return true;
            }, true, 3);
            report("BLOOM DownSample (4 taps + smoothstep highlights in alpha)", c, 3);
            int hl = 0;
            for (int i = 0; i < w1 * h1; i++) hl += i1.bgra[(size_t)i * 4 + 3] > 128;
            check(hl > 10, "BLOOM: highlight alpha present on bright pixels (%d)", hl);

            const float wts[7] = {0.05f, 0.1f, 0.2f, 0.3f, 0.2f, 0.1f, 0.05f};
            auto blur = [&](const CImg& src, int x, int y, float dx, float dy) {
                const float u = (float)x / w1, v = (float)y / h1, tx = 0.125f / W, ty = 0.125f / H;
                const float su = u - tx * 6 * 0.5f * dx, sv = v - ty * 6 * 0.5f * dy;
                F4 r = {0, 0, 0, 0};
                for (int i = 0; i < 7; i++) r = r + sampleC(src, su + tx * i * dx, sv + ty * i * dy, true, false) * wts[i];
                return r;
            };
            setRT(d, r2);
            fx->SetTexture("DownsampleMap", r1);
            runPass(fx, 1, [&] { drawBloomPoly(d); });
            Image i2 = readTex(d, r2);
            CImg c1 = toC(i1, false);
            c = compare(i2, 1, [&](int x, int y, F4& e) { e = blur(c1, x, y, 1, 0); return true; }, true, 2);
            report("BLOOM GlowH (VS_Blur 7 taps x weights7)", c, 2);
            setRT(d, r3);
            fx->SetTexture("HBlurMap", r2);
            runPass(fx, 2, [&] { drawBloomPoly(d); });
            Image i3 = readTex(d, r3);
            CImg c2 = toC(i2, false);
            c = compare(i3, 1, [&](int x, int y, F4& e) { e = blur(c2, x, y, 0, 1); return true; }, true, 2);
            report("BLOOM GlowV", c, 2);
            setRT(d, out);
            fx->SetTexture("SceneMap", rt0);
            fx->SetTexture("FinalBlurMap", r3);
            runPass(fx, 3, [&] { drawBloomPoly(d); });
            Image io = readTex(d, out);
            savePNG(io, "k_bloom.png");
            CImg c3 = toC(i3, false);
            c = compare(io, 1, [&](int x, int y, F4& e) {
                const float u = (float)x / W, v = (float)y / H;
                const F4 o = sampleC(scene, u + 0.5f / W, v + 0.5f / H, true, false);
                const F4 b = sampleC(c3, u + 0.5f / W / 0.25f, v + 0.5f / H / 0.25f, true, false);
                e = o * 0.95f + b * 0.5f;   // + HighlightIntensity(0) * blur.a
                return true;
            }, false, 2);
            report("BLOOM FinalComp 0.95*scene + 0.5*blur", c, 2);
            r1->Release();
            r2->Release();
            r3->Release();
            fx->Release();
        }
    }

    // ---- JITTER / NIGHTVISION (VS + PS, noise textures) ----
    for (int which = 0; which < 2; which++) {
        const bool nv = which == 1;
        ID3DXEffect* fx = loadEffect(d, nv ? "SHADERS/FULLSCREEN/NIGHTVISION.FX" : "SHADERS/FULLSCREEN/JITTER.FX");
        CImg noiseC;
        D3D9MTexture* noise =
            loadDTXTex(d, nv ? "SHADERS/IMAGE/NIGHTNOISE.DTX" : "SHADERS/IMAGE/DEATHNOISE.DTX", &noiseC);
        if (fx && noise) {
            // g_RTT has no filter in its sampler_state: whatever the device has is used.
            d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            const float rf[4] = {0.3f, 0.6f, 0, 0};
            fx->SetFloatArray("vViewportSize", vp, 2);
            fx->SetFloatArray("random_frac", rf, 4);
            HRCHECK(fx->SetTechnique(nv ? "NightVision" : "Jitter"));
            fx->SetTexture("tNoiseTexture", noise);
            setRT(d, out);
            if (!nv) {   // noise alone (white tRTTexture)
                D3D9MTexture* white = nullptr;
                d->CreateTexture(4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &white, nullptr);
                D3DLOCKED_RECT lr;
                white->LockRect(0, &lr, nullptr, 0);
                for (int i = 0; i < 4; i++) memset((uint8_t*)lr.pBits + i * lr.Pitch, 0xFF, 16);
                white->UnlockRect(0);
                fx->SetTexture("tRTTexture", white);
                runPass(fx, 0, [&] { drawGamePoly(d, W, H); });
                Image in = readTex(d, out);
                CmpResult c = compare(in, 1, [&](int x, int y, F4& e) {
                    const float n = sampleC(noiseC, (float)x / W + 0.3f, (float)y / H + 0.6f, true, true).r;
                    e = {n, n, n, n};
                    return true;
                }, true, 4);
                report("JITTER noise term alone (white tRTTexture)", c, 4);
                white->Release();
            }
            fx->SetTexture("tRTTexture", rt0);
            runPass(fx, 0, [&] { drawGamePoly(d, W, H); });
            Image io = readTex(d, out);
            savePNG(io, nv ? "k_nightvision.png" : "k_jitter.png");
            const int tol = 4;
            CmpResult c = compare(io, 1, [&](int x, int y, F4& e) {
                const float u = (float)x / W, v = (float)y / H;
                F4 dep = sampleC(scene, u, v, true, false);
                bool amb = false;
                const float n = sampleC(noiseC, u + 0.3f, v + 0.6f, !nv, true, &amb).r;
                if (nv && amb) return false;
                if (nv) {
                    dep = dep * (dep + F4{0.5f, 1, 0.5f, 0});
                    dep = dep * (dep + F4{0.9f, 1, 0.9f, 0});
                    e = dep * (n * 10.0f);
                } else {
                    e = dep * n;
                }
                return true;
            }, false, tol);
            report(nv ? "NIGHTVISION depth*(depth+green)*(..+boost)*noise*10 (point/wrap noise)"
                      : "JITTER scene*noise.x (bilinear/wrap noise, random_frac offset)",
                   c, tol);
        }
        if (noise) noise->Release();
        if (fx) fx->Release();
    }

    // ---- REFRACT (vertex declaration, matrices via SetMatrixTranspose, frame snapshot) ----
    {
        ID3DXEffect* fx = loadEffect(d, "SHADERS/SPRITE/REFRACT.FX");
        if (fx) {
            D3DXHANDLE first = nullptr;
            HRCHECK(fx->FindNextValidTechnique(nullptr, &first));
            D3DXTECHNIQUE_DESC td = {};
            fx->GetTechniqueDesc(first, &td);
            check(td.Name && !strcmp(td.Name, "Refraction") && td.Passes == 1,
                  "REFRACT: FindNextValidTechnique(NULL) -> Refraction (1 pass)");
            // MultiplyBlend: fixed-function pass, only render states
            HRCHECK(fx->SetTechnique("MultiplyBlend"));
            d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
            UINT n = 0;
            fx->Begin(&n, 0);
            fx->BeginPass(0);
            DWORD ab = 0, sb = 0, db = 0, cm = 0;
            d->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab);
            d->GetRenderState(D3DRS_SRCBLEND, &sb);
            d->GetRenderState(D3DRS_DESTBLEND, &db);
            d->GetRenderState(D3DRS_CULLMODE, &cm);
            fx->EndPass();
            fx->End();
            DWORD ab2 = 1, sb2 = 0;
            d->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab2);
            d->GetRenderState(D3DRS_SRCBLEND, &sb2);
            check(ab == TRUE && sb == D3DBLEND_ZERO && db == D3DBLEND_SRCCOLOR && cm == D3DCULL_CCW && ab2 == FALSE &&
                      sb2 == D3DBLEND_ONE,
                  "REFRACT MultiplyBlend: pass states applied, restored by End()");
            HRCHECK(fx->SetTechnique("Refraction"));

            // frame = scene; snapshot it like SnapshotCurrentFrame()
            setRT(d, out);
            d->SetTexture(0, rt0);
            d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            drawTL(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f);
            d->SetTexture(0, nullptr);
            D3D9MTexture* snap = makeRT(d, W, H, D3DFMT_A8R8G8B8);
            D3D9MSurface *os = nullptr, *ss = nullptr;
            out->GetSurfaceLevel(0, &os);
            snap->GetSurfaceLevel(0, &ss);
            HRCHECK(d->StretchRect(os, nullptr, ss, nullptr, D3DTEXF_NONE));
            CImg snapC = toC(readSurface(d, ss), false);
            os->Release();
            ss->Release();

            // normal map: four quadrants with constant normals
            const uint8_t qn[4][2] = {{200, 128}, {128, 60}, {90, 180}, {150, 150}};
            D3D9MTexture* nm = nullptr;
            HRCHECK(d->CreateTexture(64, 64, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &nm, nullptr));
            D3DLOCKED_RECT lr;
            nm->LockRect(0, &lr, nullptr, 0);
            for (int y = 0; y < 64; y++)
                for (int x = 0; x < 64; x++) {
                    const int q = (y >= 32) * 2 + (x >= 32);
                    *(uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch + x * 4) = 0xFF000000u | qn[q][0] << 16 | qn[q][1] << 8 | 255;
                }
            nm->UnlockRect(0);

            const D3DVERTEXELEMENT9 declSprite[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
                                                    {0, 12, D3DDECLTYPE_D3DCOLOR, 0, D3DDECLUSAGE_COLOR, 0},
                                                    {0, 16, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_TEXCOORD, 0},
                                                    D3DDECL_END()};
            D3D9MVertexDeclaration* decl = nullptr;
            HRCHECK(d->CreateVertexDeclaration(declSprite, &decl));
            struct SV { float x, y, z; D3DCOLOR c; float u, v, w; };
            const D3DCOLOR vc = D3DCOLOR_ARGB(191, 255, 230, 200);
            // sprite in world space, facing the camera at z = 10 (clockwise on screen: CCW culled)
            SV q[4] = {{-3, 2, 10, vc, 0, 0, 0}, {3, 2, 10, vc, 1, 0, 0}, {3, -2, 10, vc, 1, 1, 0}, {-3, -2, 10, vc, 0, 1, 0}};
            const D3DMATRIX world = translation(0.5f, 0.25f, 0);
            const D3DMATRIX view = lookAtLH({0, 0, 0}, {0, 0, 1}, {0, 1, 0});
            const D3DMATRIX proj = perspectiveFovLH(1.0f, (float)W / H, 1, 100);
            const D3DMATRIX vpm = mul(view, proj);
            HRCHECK(fx->SetMatrixTranspose("worldMatrix", (const D3DXMATRIX*)&world));
            HRCHECK(fx->SetMatrixTranspose("viewProjMatrix", (const D3DXMATRIX*)&vpm));
            HRCHECK(fx->SetTexture("texture0", nm));
            HRCHECK(fx->SetTexture("backbuffer", snap));
            d->SetVertexDeclaration(decl);   // LTEffectImpl::UploadVertexDeclaration
            runPass(fx, 0, [&] { d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(SV)); });
            Image io = readTex(d, out);
            savePNG(io, "k_refract.png");
            // corners on screen (D3D conventions)
            const D3DMATRIX wvp = mul(world, vpm);
            const D3DVECTOR c0 = transformCoord({-3, 2, 10}, wvp), c2 = transformCoord({3, -2, 10}, wvp);
            const float X0 = (c0.x + 1) * W / 2, Y0 = (1 - c0.y) * H / 2, X1 = (c2.x + 1) * W / 2, Y1 = (1 - c2.y) * H / 2;
            const float a = 191 / 255.f;
            const F4 col = {1, 230 / 255.f, 200 / 255.f, a};
            CmpResult c = compare(io, 1, [&](int x, int y, F4& e) {
                const float u = (x - X0) / (X1 - X0), v = (y - Y0) / (Y1 - Y0);
                if (u < 0.05f || u > 0.95f || v < 0.05f || v > 0.95f || fabsf(u - 0.5f) < 0.05f || fabsf(v - 0.5f) < 0.05f)
                    return false;
                const int qi = (v >= 0.5f) * 2 + (u >= 0.5f);
                float nx = qn[qi][0] / 255.f * 2 - 1, ny = qn[qi][1] / 255.f * 2 - 1;
                float nz = sqrtf(fabsf(1 - nx * nx - ny * ny));
                const float l = sqrtf(nx * nx + ny * ny + nz * nz);
                nx /= l; ny /= l;
                nx *= a; ny *= a;
                const F4 refr = sampleC(snapC, (float)x / W + 0.02f * nx, (float)y / H + 0.02f * ny, true, false);
                e = refr * col;
                return true;
            }, false, 3);
            report("REFRACT refr(screen uv + 0.02*N.xy*alpha) * diffuse (world*viewProj via SetMatrixTranspose)", c, 3);
            // outside the sprite the frame is untouched
            probe(io, 3, 3, ((int)(snapC.at(3, 3).r * 255 + 0.5f) << 16) | ((int)(snapC.at(3, 3).g * 255 + 0.5f) << 8) |
                               (int)(snapC.at(3, 3).b * 255 + 0.5f), 1, "REFRACT outside sprite");
            d->SetVertexDeclaration(nullptr);
            decl->Release();
            nm->Release();
            snap->Release();
            fx->Release();
        }
    }

    HRCHECK(d->EndScene());
    d->Flush(true);
    out->Release();
    rt0->Release();
    d->Release();
}

// =============================================================================================
// l) ps.1.x shaders through D3DXAssembleShader + CreatePixelShader
// =============================================================================================
namespace {
D3D9MPixelShader* assemblePS(D3D9MDevice* d, const char* rel) {
    const std::string src = readText(gameDir() + "/" + rel);
    ID3DXBuffer* code = nullptr;
    ID3DXBuffer* err = nullptr;
    HRESULT hr = D3DXAssembleShader(src.data(), (UINT)src.size(), nullptr, nullptr, 0, &code, &err);
    D3D9MPixelShader* ps = nullptr;
    if (SUCCEEDED(hr)) hr = d->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &ps);
    check(SUCCEEDED(hr) && ps && ps->GetReplacement(), "%s: D3DXAssembleShader + CreatePixelShader -> MSL port attached", rel);
    if (code) code->Release();
    if (err) err->Release();
    return ps;
}
D3D9MTexture* gradientTex(D3D9MDevice* d, int seed, CImg& cpu) {
    D3D9MTexture* t = nullptr;
    HRCHECK(d->CreateTexture(64, 64, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr));
    D3DLOCKED_RECT lr;
    t->LockRect(0, &lr, nullptr, 0);
    Image im;
    im.w = im.h = 64;
    im.bgra.resize(64 * 64 * 4);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            const uint8_t r = (uint8_t)((x * 4 + seed * 50) & 255), g = (uint8_t)((y * 4 + seed * 30) & 255),
                          b = (uint8_t)(((x + y) * 2 + seed * 70) & 255), a = (uint8_t)(255 - seed * 40);
            const uint32_t c = (uint32_t)a << 24 | r << 16 | g << 8 | b;
            *(uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch + x * 4) = c;
            memcpy(&im.bgra[(y * 64 + x) * 4], &c, 4);
        }
    t->UnlockRect(0);
    cpu = toC(im, false);
    return t;
}
}  // namespace

void testPSH() {
    printf("\n== l) ps.1.x shaders (SCREENGLOW, BLURSHADOW, ENVBUMPMAP) ==\n");
    D3D9MDevice* d = createDevice(64, 64, false);
    HRCHECK(d->BeginScene());
    resetFF(d);
    D3D9MTexture* out = makeRT(d, 64, 64, D3DFMT_A8R8G8B8);
    setRT(d, out);
    {
        const char bad[] = "ps.1.1\ntex t0\nmov r0, t0\n";
        ID3DXBuffer *code = nullptr, *err = nullptr;
        HRESULT hr = D3DXAssembleShader(bad, sizeof bad - 1, nullptr, nullptr, 0, &code, &err);
        check(hr == D3DXERR_INVALIDDATA && !code && err, "unknown ps.1.x source rejected with a message");
        if (err) err->Release();
    }
    CImg tc[4];
    D3D9MTexture* tex[4];
    for (int i = 0; i < 4; i++) {
        tex[i] = gradientTex(d, i, tc[i]);
        d->SetTexture(i, tex[i]);
        d->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        d->SetSamplerState(i, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        d->SetTextureStageState(i, D3DTSS_TEXCOORDINDEX, i);
    }
    struct V4 { float x, y, z, rhw; float uv[4][2]; };
    auto quad4 = [&](float off) {   // stage i samples texel (x + i*off) for variety
        V4 q[4];
        const float px[4] = {-0.5f, 63.5f, 63.5f, -0.5f}, py[4] = {-0.5f, -0.5f, 63.5f, 63.5f};
        for (int k = 0; k < 4; k++) {
            q[k] = {px[k], py[k], 0, 1, {}};
            for (int s = 0; s < 4; s++) {
                q[k].uv[s][0] = (px[k] + 0.5f) / 64 + s * off;
                q[k].uv[s][1] = (py[k] + 0.5f) / 64;
            }
        }
        d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX4);
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(V4));
    };
    for (int s = 0; s < 4; s++) d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
    // SCREENGLOW: r0 = sum c[i] * t[i]  (CScreenGlowMgr sets c0..c3 with the gaussian weights)
    {
        D3D9MPixelShader* ps = assemblePS(d, "PS/SCREENGLOW.PSH");
        const float c[16] = {0.1f, 0.2f, 0.3f, 0.4f, 0.4f, 0.3f, 0.2f, 0.1f, 0.25f, 0.25f, 0.25f, 0.25f, 0.2f, 0.1f, 0.3f, 0.2f};
        d->SetPixelShaderConstantF(0, c, 4);
        d->SetPixelShader(ps);
        quad4(3.0f / 64);
        d->SetPixelShader(nullptr);
        Image im = readTex(d, out);
        savePNG(im, "l_screenglow.png");
        CmpResult r = compare(im, 1, [&](int x, int y, F4& e) {
            e = {0, 0, 0, 0};
            for (int s = 0; s < 4; s++) e = e + tc[s].at((x + 3 * s) & 63, y) * F4{c[s * 4], c[s * 4 + 1], c[s * 4 + 2], c[s * 4 + 3]};
            return true;
        }, true, 1);
        report("SCREENGLOW c0*t0 + c1*t1 + c2*t2 + c3*t3", r, 1);
        if (ps) ps->Release();
    }
    // BLURSHADOW: def c0 = 0.25 (the application constant is ignored)
    {
        D3D9MPixelShader* ps = assemblePS(d, "PS/BLURSHADOW.PSH");
        const float junk[4] = {0.9f, 0.9f, 0.9f, 0.9f};
        d->SetPixelShaderConstantF(0, junk, 1);
        d->SetPixelShader(ps);
        quad4(5.0f / 64);
        d->SetPixelShader(nullptr);
        Image im = readTex(d, out);
        savePNG(im, "l_blurshadow.png");
        CmpResult r = compare(im, 1, [&](int x, int y, F4& e) {
            e = {0, 0, 0, 0};
            for (int s = 0; s < 4; s++) e = e + tc[s].at((x + 5 * s) & 63, y) * 0.25f;
            return true;
        }, true, 1);
        report("BLURSHADOW average of 4 stages (def c0 0.25)", r, 1);
        if (ps) ps->Release();
    }
    for (int i = 0; i < 4; i++) d->SetTexture(i, nullptr);
    // ENVBUMPMAP: tex t0 / texm3x3pad x2 / texm3x3vspec / mul_x2 rgb + mul alpha
    {
        D3D9MPixelShader* ps = assemblePS(d, "PS/ENVBUMPMAP.PSH");
        D3D9MCubeTexture* cube = nullptr;
        HRCHECK(d->CreateCubeTexture(4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &cube, nullptr));
        const uint32_t faceCol[6] = {0xFFC82828, 0xFF28C828, 0xFF2828C8, 0xFFC8C828, 0xFFC828C8, 0xFF28C8C8};
        for (int f = 0; f < 6; f++) {
            D3DLOCKED_RECT lr;
            cube->LockRect((D3DCUBEMAP_FACES)f, 0, &lr, nullptr, 0);
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++) *(uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch + x * 4) = faceCol[f];
            cube->UnlockRect((D3DCUBEMAP_FACES)f, 0);
        }
        // bump map: left half normal (+x-ish), right half (0,0,1)-ish
        D3D9MTexture* bump = nullptr;
        HRCHECK(d->CreateTexture(2, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &bump, nullptr));
        D3DLOCKED_RECT lr;
        bump->LockRect(0, &lr, nullptr, 0);
        ((uint32_t*)lr.pBits)[0] = 0xFFE68080;   // n = (0.804, 0.004, 0.004)
        ((uint32_t*)lr.pBits)[1] = 0xFF8080F0;   // n = (0.004, 0.004, 0.882)
        bump->UnlockRect(0);
        d->SetTexture(0, bump);
        d->SetTexture(3, cube);
        for (int s = 0; s < 4; s++) {
            d->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            d->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        }
        const float c0[4] = {0, 0, 0, 0.6f};
        d->SetPixelShaderConstantF(0, c0, 1);
        struct VB { float x, y, z, rhw; D3DCOLOR c; float t0[2]; float t1[4], t2[4], t3[4]; };
        const D3DCOLOR dif = D3DCOLOR_ARGB(204, 128, 191, 255);
        const float E[3] = {0.3f, 0.2f, 0.9f};   // eye vector (q components)
        // rows of the tangent->cube matrix: a rotation about y by 30 degrees
        const float cs = cosf(0.5236f), sn = sinf(0.5236f);
        const float M[3][3] = {{cs, 0, sn}, {0, 1, 0}, {-sn, 0, cs}};
        VB q[4];
        const float px[4] = {-0.5f, 63.5f, 63.5f, -0.5f}, py[4] = {-0.5f, -0.5f, 63.5f, 63.5f};
        for (int k = 0; k < 4; k++) {
            q[k] = {px[k], py[k], 0, 1, dif, {(px[k] + 0.5f) / 64, 0.5f}, {}, {}, {}};
            for (int i = 0; i < 3; i++) {
                q[k].t1[i] = M[0][i];
                q[k].t2[i] = M[1][i];
                q[k].t3[i] = M[2][i];
            }
            q[k].t1[3] = E[0];
            q[k].t2[3] = E[1];
            q[k].t3[3] = E[2];
        }
        d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX4 | D3DFVF_TEXCOORDSIZE2(0) | D3DFVF_TEXCOORDSIZE4(1) |
                  D3DFVF_TEXCOORDSIZE4(2) | D3DFVF_TEXCOORDSIZE4(3));
        d->SetPixelShader(ps);
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(VB));
        d->SetPixelShader(nullptr);
        Image im = readTex(d, out);
        savePNG(im, "l_envbumpmap.png");
        auto expectFor = [&](uint32_t bc) {
            const float n[3] = {(((bc >> 16) & 255) / 255.f - 0.5f) * 2, (((bc >> 8) & 255) / 255.f - 0.5f) * 2,
                                ((bc & 255) / 255.f - 0.5f) * 2};
            float N[3];
            for (int i = 0; i < 3; i++) N[i] = M[i][0] * n[0] + M[i][1] * n[1] + M[i][2] * n[2];
            const float ne = N[0] * E[0] + N[1] * E[1] + N[2] * E[2], nn = N[0] * N[0] + N[1] * N[1] + N[2] * N[2];
            float R[3];
            for (int i = 0; i < 3; i++) R[i] = 2 * ne / nn * N[i] - E[i];
            int ax = 0;
            for (int i = 1; i < 3; i++)
                if (fabsf(R[i]) > fabsf(R[ax])) ax = i;
            const uint32_t fc = faceCol[ax * 2 + (R[ax] < 0)];
            const F4 v0 = {128 / 255.f, 191 / 255.f, 1, 204 / 255.f};
            return F4{2 * v0.r * ((fc >> 16) & 255) / 255.f, 2 * v0.g * ((fc >> 8) & 255) / 255.f,
                      2 * v0.b * (fc & 255) / 255.f, 0.6f * v0.a};
        };
        const F4 eL = expectFor(0xFFE68080), eR = expectFor(0xFF8080F0);
        CmpResult r = compare(im, 4, [&](int x, int y, F4& e) {
            e = x < 32 ? eL : eR;
            return true;
        }, true, 2);
        report("ENVBUMPMAP 2*v0*texCUBE(reflect(E, M*n_bx2)), a = c0.a*v0.a", r, 2);
        check(!colorNear(im.argb(10, 10), im.argb(50, 10), 8), "ENVBUMPMAP: the two bump normals reflect into different faces");
        d->SetTexture(0, nullptr);
        d->SetTexture(3, nullptr);
        bump->Release();
        cube->Release();
        if (ps) ps->Release();
    }
    for (int i = 0; i < 4; i++) tex[i]->Release();
    HRCHECK(d->EndScene());
    d->Flush(true);
    out->Release();
    d->Release();
}

// =============================================================================================
// m) D3DX texture helpers
// =============================================================================================
namespace {
std::vector<uint8_t> encodeWithImageIO(const std::vector<uint8_t>& rgba, int w, int h, bool alpha, CFStringRef type) {
    CFDataRef pixels = CFDataCreate(nullptr, rgba.data(), (CFIndex)rgba.size());
    CGDataProviderRef dp = CGDataProviderCreateWithCFData(pixels);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGImageRef im = CGImageCreate(w, h, 8, 32, (size_t)w * 4, cs,
                                  (alpha ? kCGImageAlphaLast : kCGImageAlphaNoneSkipLast) | kCGBitmapByteOrder32Big, dp,
                                  nullptr, false, kCGRenderingIntentDefault);
    CFMutableDataRef md = CFDataCreateMutable(nullptr, 0);
    CGImageDestinationRef dst = CGImageDestinationCreateWithData(md, type, 1, nullptr);
    CGImageDestinationAddImage(dst, im, nullptr);
    CGImageDestinationFinalize(dst);
    std::vector<uint8_t> out(CFDataGetBytePtr(md), CFDataGetBytePtr(md) + CFDataGetLength(md));
    CFRelease(dst);
    CFRelease(md);
    CGImageRelease(im);
    CGColorSpaceRelease(cs);
    CGDataProviderRelease(dp);
    CFRelease(pixels);
    return out;
}
uint32_t texel(D3D9MTexture* t, UINT level, int x, int y) {
    D3DLOCKED_RECT lr;
    if (FAILED(t->LockRect(level, &lr, nullptr, D3DLOCK_READONLY))) return 0xDEADBEEF;
    const uint32_t v = *(const uint32_t*)((const uint8_t*)lr.pBits + y * lr.Pitch + x * 4);
    t->UnlockRect(level);
    return v;
}
void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 255); }
std::vector<uint8_t> ddsHeader(UINT w, UINT h, UINT mips, bool fourcc, uint32_t fcOrBits, uint32_t rm, uint32_t gm,
                               uint32_t bm, uint32_t am) {
    std::vector<uint8_t> v = {'D', 'D', 'S', ' '};
    put32(v, 124); put32(v, 0x1 | 0x2 | 0x4 | 0x1000 | (mips > 1 ? 0x20000 : 0)); put32(v, h); put32(v, w);
    put32(v, 0); put32(v, 0); put32(v, mips);
    for (int i = 0; i < 11; i++) put32(v, 0);
    put32(v, 32);
    if (fourcc) {
        put32(v, 0x4); put32(v, fcOrBits); for (int i = 0; i < 5; i++) put32(v, 0);
    } else {
        put32(v, 0x40 | (am ? 0x1 : 0)); put32(v, 0); put32(v, fcOrBits); put32(v, rm); put32(v, gm); put32(v, bm); put32(v, am);
    }
    put32(v, 0x1000 | (mips > 1 ? 0x400008 : 0)); for (int i = 0; i < 4; i++) put32(v, 0);
    return v;
}
}  // namespace

void testD3DXTex() {
    printf("\n== m) D3DX texture helpers (load PNG/JPG/DDS, LoadSurfaceFromMemory, screenshots) ==\n");
    D3D9MDevice* d = createDevice(160, 120, false);

    // ---- PNG with alpha, D3DX_DEFAULT (pow2) vs D3DX_DEFAULT_NONPOW2 ----
    const int iw = 100, ih = 60;
    std::vector<uint8_t> rgba((size_t)iw * ih * 4);
    for (int y = 0; y < ih; y++)
        for (int x = 0; x < iw; x++) {
            uint8_t* p = &rgba[((size_t)y * iw + x) * 4];
            p[0] = (uint8_t)(x * 2); p[1] = (uint8_t)(y * 4); p[2] = (uint8_t)(255 - x); p[3] = (uint8_t)(x < 50 ? 255 : 128 + y);
        }
    auto srcARGB = [&](int x, int y) {
        const uint8_t* p = &rgba[((size_t)y * iw + x) * 4];
        return (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    };
    {
        std::vector<uint8_t> png = encodeWithImageIO(rgba, iw, ih, true, CFSTR("public.png"));
        D3DXIMAGE_INFO info = {};
        HRCHECK(D3DXGetImageInfoFromFileInMemory(png.data(), (UINT)png.size(), &info));
        check(info.Width == 100 && info.Height == 60 && info.Format == D3DFMT_A8R8G8B8 && info.ImageFileFormat == D3DXIFF_PNG,
              "D3DXGetImageInfoFromFileInMemory(PNG): %ux%u fmt %d iff %d", info.Width, info.Height, (int)info.Format,
              (int)info.ImageFileFormat);
        D3D9MTexture* t = nullptr;
        HRCHECK(D3DXCreateTextureFromFileInMemoryEx(d, png.data(), (UINT)png.size(), D3DX_DEFAULT, D3DX_DEFAULT, 1, 0,
                                                    D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0,
                                                    nullptr, nullptr, &t));
        D3DSURFACE_DESC ld = {};
        if (t) t->GetLevelDesc(0, &ld);
        int bad = 0;
        for (int y = 0; y < ih && t; y++)
            for (int x = 0; x < iw; x++) bad += texel(t, 0, x, y) != srcARGB(x, y);
        check(t && ld.Width == 128 && ld.Height == 64 && bad == 0 && texel(t, 0, 110, 10) == 0 && texel(t, 0, 10, 62) == 0,
              "PNG -> D3DX_DEFAULT: 128x64 (pow2), image exact at top-left (%d diffs), FILTER_NONE padding transparent black",
              bad);
        if (t) t->Release();
        t = nullptr;
        HRCHECK(D3DXCreateTextureFromFileInMemoryEx(d, png.data(), (UINT)png.size(), D3DX_DEFAULT_NONPOW2,
                                                    D3DX_DEFAULT_NONPOW2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                                                    D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0, nullptr, nullptr, &t));
        if (t) t->GetLevelDesc(0, &ld);
        check(t && ld.Width == 100 && ld.Height == 60 && texel(t, 0, 99, 59) == srcARGB(99, 59),
              "PNG -> D3DX_DEFAULT_NONPOW2: 100x60 exact (render_a d3d_CreateTextureFromData)");
        if (t) t->Release();
    }
    // ---- JPG ----
    {
        std::vector<uint8_t> blocks((size_t)64 * 64 * 4);
        const uint32_t cols[4] = {0xC03020, 0x20A040, 0x3050D0, 0xE0E0E0};
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                const uint32_t c = cols[(y >= 32) * 2 + (x >= 32)];
                uint8_t* p = &blocks[((size_t)y * 64 + x) * 4];
                p[0] = c >> 16; p[1] = (c >> 8) & 255; p[2] = c & 255; p[3] = 255;
            }
        std::vector<uint8_t> jpg = encodeWithImageIO(blocks, 64, 64, false, CFSTR("public.jpeg"));
        D3DXIMAGE_INFO info = {};
        D3D9MTexture* t = nullptr;
        HRCHECK(D3DXCreateTextureFromFileInMemoryEx(d, jpg.data(), (UINT)jpg.size(), D3DX_DEFAULT, D3DX_DEFAULT, 1, 0,
                                                    D3DFMT_UNKNOWN, D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0,
                                                    &info, nullptr, &t));
        D3DSURFACE_DESC ld = {};
        if (t) t->GetLevelDesc(0, &ld);
        bool ok = t && info.ImageFileFormat == D3DXIFF_JPG && ld.Format == D3DFMT_X8R8G8B8;
        for (int q = 0; q < 4 && t; q++) ok &= colorNear(texel(t, 0, 16 + (q & 1) * 32, 16 + (q >> 1) * 32), cols[q], 8);
        check(ok, "JPG -> X8R8G8B8 texture, block colours within 8");
        if (t) t->Release();
    }
    // ---- DDS: DXT1 with a mip chain (FROM_FILE), A8R8G8B8 with generated mips ----
    {
        std::vector<uint8_t> dds = ddsHeader(8, 8, 3, true, D3DFMT_DXT1, 0, 0, 0, 0);
        std::vector<uint8_t> payload;
        for (int b = 0; b < 4 + 1 + 1; b++) {   // 2x2 blocks, 1, 1
            put32(payload, 0xF800u | (uint32_t)(0x001F << 16) * (b & 1) | (b * 0x0841u << 16));
            put32(payload, 0x1B1B1B1Bu * (uint32_t)(b + 1));
        }
        dds.insert(dds.end(), payload.begin(), payload.end());
        D3DXIMAGE_INFO info = {};
        HRCHECK(D3DXGetImageInfoFromFileInMemory(dds.data(), (UINT)dds.size(), &info));
        check(info.Format == D3DFMT_DXT1 && info.MipLevels == 3 && info.ImageFileFormat == D3DXIFF_DDS,
              "DDS info: DXT1, 3 mips");
        D3D9MTexture* t = nullptr;
        HRCHECK(D3DXCreateTextureFromFileInMemoryEx(d, dds.data(), (UINT)dds.size(), D3DX_DEFAULT, D3DX_DEFAULT,
                                                    D3DX_FROM_FILE, 0, D3DFMT_UNKNOWN, D3DPOOL_MANAGED, D3DX_DEFAULT,
                                                    D3DX_DEFAULT, 0, nullptr, nullptr, &t));
        bool same = t && t->GetLevelCount() == 3;
        size_t off = 0;
        for (UINT l = 0; l < 3 && same; l++) {
            D3DLOCKED_RECT lr;
            t->LockRect(l, &lr, nullptr, D3DLOCK_READONLY);
            const UINT bw = l == 0 ? 2 : 1, bh = bw;
            for (UINT by = 0; by < bh; by++) {
                same &= memcmp((uint8_t*)lr.pBits + by * lr.Pitch, payload.data() + off, bw * 8) == 0;
                off += bw * 8;
            }
            t->UnlockRect(l);
        }
        D3DSURFACE_DESC ld = {};
        if (t) t->GetLevelDesc(0, &ld);
        check(same && ld.Format == D3DFMT_DXT1, "DDS DXT1 -> texture keeps format and all 3 levels byte-exact");
        if (t) t->Release();

        std::vector<uint8_t> a = ddsHeader(4, 4, 1, false, 32, 0xff0000, 0xff00, 0xff, 0xff000000);
        for (int i = 0; i < 16; i++) put32(a, 0xFF000000u | (uint32_t)(i * 16) << 16 | (uint32_t)(255 - i * 16));
        t = nullptr;
        HRCHECK(D3DXCreateTextureFromFileInMemory(d, a.data(), (UINT)a.size(), &t));
        bool ok = t && t->GetLevelCount() == 3 && texel(t, 0, 3, 0) == (0xFF000000u | 48u << 16 | 207u);
        // level 1 (2x2): box of 2x2 texels -> red = mean of i*16 for i in {0,1,4,5}
        if (ok) {
            const uint32_t v = texel(t, 1, 0, 0);
            ok = abs((int)((v >> 16) & 255) - 40) <= 1 && abs((int)(v & 255) - 215) <= 1;
        }
        check(ok, "DDS A8R8G8B8 4x4 -> MANAGED texture with box-filtered mip chain (3 levels)");
        if (t) t->Release();
    }
    // ---- D3DXLoadSurfaceFromMemory conversions ----
    {
        std::vector<uint32_t> src(8 * 8);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) src[y * 8 + x] = 0x80000000u | (uint32_t)(x * 32) << 16 | (uint32_t)(y * 32) << 8 | 0x40;
        const RECT sr = {0, 0, 8, 8};
        auto loadTo = [&](D3DFORMAT f, UINT w, UINT h, const RECT* srcR, const RECT* dstR, DWORD filter, D3DCOLOR key) {
            D3D9MTexture* t = nullptr;
            d->CreateTexture(w, h, 1, 0, f, D3DPOOL_MANAGED, &t, nullptr);
            D3D9MSurface* s = nullptr;
            t->GetSurfaceLevel(0, &s);
            HRESULT hr = D3DXLoadSurfaceFromMemory(s, nullptr, dstR, src.data(), D3DFMT_A8R8G8B8, 32, nullptr, srcR, filter, key);
            s->Release();
            check(SUCCEEDED(hr), "D3DXLoadSurfaceFromMemory -> fmt %d", (int)f);
            return t;
        };
        D3D9MTexture* t = loadTo(D3DFMT_R5G6B5, 8, 8, &sr, nullptr, D3DX_FILTER_NONE, 0);
        D3DLOCKED_RECT lr;
        t->LockRect(0, &lr, nullptr, D3DLOCK_READONLY);
        const uint16_t p565 = *(uint16_t*)((uint8_t*)lr.pBits + 3 * lr.Pitch + 5 * 2);
        t->UnlockRect(0);
        check(p565 == (uint16_t)(((160 * 31 + 127) / 255) << 11 | ((96 * 63 + 127) / 255) << 5 | ((64 * 31 + 127) / 255)),
              "A8R8G8B8 -> R5G6B5 rounding (got 0x%04x)", p565);
        t->Release();
        t = loadTo(D3DFMT_A4R4G4B4, 8, 8, &sr, nullptr, D3DX_FILTER_NONE, 0);
        t->LockRect(0, &lr, nullptr, D3DLOCK_READONLY);
        const uint16_t p4 = *(uint16_t*)((uint8_t*)lr.pBits + 2 * lr.Pitch + 7 * 2);
        t->UnlockRect(0);
        check(p4 == (uint16_t)(8 << 12 | 13 << 8 | 4 << 4 | 4), "A8R8G8B8 -> A4R4G4B4 (got 0x%04x)", p4);
        t->Release();
        t = loadTo(D3DFMT_A8R8G8B8, 4, 4, &sr, nullptr, D3DX_FILTER_LINEAR, 0);   // 2:1 linear = 2x2 average
        const uint32_t l = texel(t, 0, 1, 2);
        check(colorNear(l, 0x80000000u | 80u << 16 | 144u << 8 | 0x40, 1, true), "8x8 -> 4x4 D3DX_FILTER_LINEAR = 2x2 mean (got %08X)", l);
        t->Release();
        const RECT sub = {2, 2, 6, 6}, dst = {4, 4, 8, 8};
        t = loadTo(D3DFMT_A8R8G8B8, 8, 8, &sub, &dst, D3DX_FILTER_NONE, src[3 * 8 + 3]);
        check(texel(t, 0, 5, 5) == 0 && texel(t, 0, 4, 4) == src[2 * 8 + 2] && texel(t, 0, 7, 7) == src[5 * 8 + 5],
              "src/dst rects + colour key (key pixel -> transparent black)");
        t->Release();
        // DXT5 encode then decode back through D3DXLoadSurfaceFromSurface (colours along a line per
        // block, varying alpha: representable by BC3 up to 565/interpolation rounding)
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                src[y * 8 + x] = (uint32_t)(255 - x * 30) << 24 | (uint32_t)(x * 32) << 16 | (uint32_t)(x * 16) << 8 | (uint32_t)(0x40 + y * 2);
        t = loadTo(D3DFMT_DXT5, 8, 8, &sr, nullptr, D3DX_FILTER_NONE, 0);
        D3D9MTexture* back = nullptr;
        d->CreateTexture(8, 8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &back, nullptr);
        D3D9MSurface *s1 = nullptr, *s2 = nullptr;
        t->GetSurfaceLevel(0, &s1);
        back->GetSurfaceLevel(0, &s2);
        HRCHECK(D3DXLoadSurfaceFromSurface(s2, nullptr, nullptr, s1, nullptr, nullptr, D3DX_FILTER_NONE, 0));
        s1->Release();
        s2->Release();
        int maxe = 0;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                const uint32_t a = texel(back, 0, x, y), b = src[y * 8 + x];
                for (int sh = 0; sh < 32; sh += 8) maxe = std::max(maxe, abs((int)((a >> sh) & 255) - (int)((b >> sh) & 255)));
            }
        check(maxe <= 12, "A8R8G8B8 -> DXT5 (own BC3 encoder) -> A8R8G8B8 round trip, max error %d", maxe);
        back->Release();
        t->Release();
    }
    // ---- screenshots: D3DXSaveSurfaceToFile(back buffer) like d3d_MakeScreenShotBMP ----
    {
        HRCHECK(d->BeginScene());
        d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF102030, 1, 0);
        d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        d->SetRenderState(D3DRS_LIGHTING, FALSE);
        d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        for (int i = 0; i < 6; i++) drawTL(d, 10.f + i * 24, 10.f + i * 10, 40.f + i * 24, 100.f, 0, 0, 1, 1, 0xFF000000u | (uint32_t)(i * 40) << 16 | (uint32_t)(255 - i * 40) << 8 | 0x80);
        HRCHECK(d->EndScene());
        D3D9MSurface* bb = nullptr;
        d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
        Image ref = readSurface(d, bb);
        const struct { D3DXIMAGE_FILEFORMAT f; const char* ext; int tol; } fmts[] = {
            {D3DXIFF_PNG, "png", 0}, {D3DXIFF_BMP, "bmp", 0}, {D3DXIFF_TGA, "tga", 0}, {D3DXIFF_JPG, "jpg", 12}};
        for (auto& f : fmts) {
            const std::string path = g_outDir + "/m_screenshot." + f.ext;
            HRESULT hr = D3DXSaveSurfaceToFileA(path.c_str(), f.f, bb, nullptr, nullptr);
            D3D9MTexture* t = nullptr;
            if (SUCCEEDED(hr))
                hr = D3DXCreateTextureFromFileExA(d, path.c_str(), D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 1, 0,
                                                  D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0,
                                                  nullptr, nullptr, &t);
            int maxe = 0;
            long sum = 0;
            if (t) {
                D3DLOCKED_RECT lr;
                t->LockRect(0, &lr, nullptr, D3DLOCK_READONLY);
                for (int y = 0; y < ref.h; y++)
                    for (int x = 0; x < ref.w; x++) {
                        const uint8_t* a = (uint8_t*)lr.pBits + y * lr.Pitch + x * 4;
                        const uint8_t* b = ref.px(x, y);
                        for (int k = 0; k < 3; k++) {
                            const int e = abs(a[k] - b[k]);
                            maxe = std::max(maxe, e);
                            sum += e;
                        }
                    }
                t->UnlockRect(0);
                t->Release();
            }
            const double mean = (double)sum / (ref.w * ref.h * 3);
            check(SUCCEEDED(hr) && (f.tol ? mean < 3.0 : maxe == 0),
                  "D3DXSaveSurfaceToFile(back buffer, %s) -> reload: max error %d, mean %.2f", f.ext, maxe, mean);
        }
        ID3DXBuffer* buf = nullptr;
        HRCHECK(D3DXSaveSurfaceToFileInMemory(&buf, D3DXIFF_JPG, bb, nullptr, nullptr));
        const uint8_t* jp = buf ? (const uint8_t*)buf->GetBufferPointer() : nullptr;
        check(buf && buf->GetBufferSize() > 100 && jp[0] == 0xFF && jp[1] == 0xD8,
              "D3DXSaveSurfaceToFileInMemory(JPG) (d3d_MakeScreenShotD3DXBuffer): %u bytes", buf ? buf->GetBufferSize() : 0);
        if (buf) buf->Release();
        // texture save (PNG keeps alpha)
        D3D9MTexture* at = nullptr;
        d->CreateTexture(16, 16, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &at, nullptr);
        D3DLOCKED_RECT lr;
        at->LockRect(0, &lr, nullptr, 0);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) *(uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch + x * 4) = (uint32_t)(x * 16) << 24 | (uint32_t)(y * 16) << 8 | 0xFF0000;
        at->UnlockRect(0);
        const std::string tp = g_outDir + "/m_texture_alpha.png";
        HRCHECK(D3DXSaveTextureToFileA(tp.c_str(), D3DXIFF_PNG, at, nullptr));
        D3D9MTexture* rt = nullptr;
        HRCHECK(D3DXCreateTextureFromFileExA(d, tp.c_str(), D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 1, 0, D3DFMT_UNKNOWN,
                                             D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0, nullptr, nullptr, &rt));
        check(rt && texel(rt, 0, 5, 7) == texel(at, 0, 5, 7) && texel(rt, 0, 15, 15) == texel(at, 0, 15, 15),
              "D3DXSaveTextureToFile(PNG) keeps straight alpha (%08X)", rt ? texel(rt, 0, 5, 7) : 0);
        if (rt) rt->Release();
        at->Release();
        // load the saved screenshot as an image for the PNG report
        Image shot = ref;
        savePNG(shot, "m_screenshot_ref.png");
        bb->Release();
    }
    d->Release();
}

// =============================================================================================
// k2) effect pipelines saved with the keys and built ahead by the next device
// =============================================================================================
// native port: custom stages are keyed by their function (source + entry point), not by the
// effect object: a second effect object of the same source shares the pipeline, and the next
// device builds a saved effect pipeline in the background before the effect's first draw (the
// refraction effect of the first explosion of a match built its pipeline in that frame).
void testEffectPrewarm() {
    printf("\n== k2) effect pipelines saved with the shader keys, built ahead by the next device ==\n");
    const std::string keys = g_outDir + "/fx_prewarm_keys.bin";
    // SATURATE over the scene, once per effect object; the stats delta of the effect draws only.
    // otherStages: fixed-function texture stage states the effect's pixel function replaces differ
    // (they must not make another pipeline)
    auto run = [&](D3D9MDevice* d, int objects, D3D9MStats* delta, bool otherStages = false) {
        HRCHECK(d->BeginScene());
        resetFF(d);
        CImg scene;
        D3D9MTexture* rt0 = makeScene(d, scene);
        D3D9MTexture* out = makeRT(d, W, H, D3DFMT_A8R8G8B8);
        std::vector<ID3DXEffect*> fxs;
        for (int i = 0; i < objects; i++)
            if (ID3DXEffect* fx = loadEffect(d, "SHADERS/FULLSCREEN/SATURATE.FX")) fxs.push_back(fx);
        if (otherStages) {
            d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_ADD);
            d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
            d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_MODULATE);
        }
        D3D9MStats s0, s1;
        d->GetStats(&s0);
        for (ID3DXEffect* fx : fxs) {
            HRCHECK(fx->SetTechnique(fx->GetTechniqueByName("Saturate")));
            HRCHECK(fx->SetFloat("Desat", 0.25f));
            HRCHECK(fx->SetTexture("tRTTexture", rt0));
            setRT(d, out);
            runPass(fx, 0, [&] { drawTL(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f); });
        }
        d->GetStats(&s1);
        delta->pipelineCompiles = s1.pipelineCompiles - s0.pipelineCompiles;
        delta->prewarmHits = s1.prewarmHits - s0.prewarmHits;
        Image im = readTex(d, out);
        for (ID3DXEffect* fx : fxs) fx->Release();
        out->Release();
        rt0->Release();
        d->EndScene();
        return im;
    };
    D3D9MDevice* a = createDevice(W, H, false);
    D3D9MStats da = {};
    Image cold = run(a, 2, &da);
    check(da.pipelineCompiles == 1, "two SATURATE effect objects (same source): %llu pipeline built for both",
          (unsigned long long)da.pipelineCompiles);
    HRCHECK(a->SaveShaderKeys(keys.c_str()));
    a->Release();

    D3D9MDevice* b = createDevice(W, H, false);
    b->PrecompileShaderKeys(keys.c_str());
    bool running = true;
    int built = 0;
    for (int i = 0; i < 1000 && running; i++) {
        built = b->PrewarmedPipelines(&running);
        if (running) usleep(10000);
    }
    check(!running && built >= 1, "next device: %d saved pipeline(s) built in the background (effect stage from the registry)",
          built);
    D3D9MStats db = {};
    Image warm = run(b, 1, &db);
    check(db.pipelineCompiles == 0 && db.prewarmHits >= 1,
          "next device's effect draw: %llu pipelines built, %llu prewarmed pipeline(s) taken",
          (unsigned long long)db.pipelineCompiles, (unsigned long long)db.prewarmHits);
    check(cold.bgra == warm.bgra && !cold.bgra.empty(), "the prewarmed effect pipeline draws the same pixels");
    D3D9MStats dc = {};
    Image other = run(b, 1, &dc, true);
    check(dc.pipelineCompiles == 0 && other.bgra == cold.bgra,
          "the effect drawn under other texture stage states (replaced by its pixel function): %llu pipelines built, "
          "same pixels", (unsigned long long)dc.pipelineCompiles);
    b->Release();
}
