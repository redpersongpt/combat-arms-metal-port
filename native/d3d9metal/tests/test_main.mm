// test_main.mm - offscreen scenes rendered only through the D3D9-style API.
//   d3d9m_tests [--out DIR] [--only NAME] [--frames N] [--dump-shaders]
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>

#import <QuartzCore/CAMetalLayer.h>

#include "testutil.h"
#include "d3d9m_d3dx.h"

using namespace t;

static int g_stressFrames = 60;
static bool g_dumpShaders = false;

struct TLV {   // D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1
    float x, y, z, rhw;
    D3DCOLOR c;
    float u, v;
};
static const DWORD kFVF_TLV = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

static void quadTL(TLV out[4], float x0, float y0, float x1, float y1, D3DCOLOR c, float u0 = 0, float v0 = 0,
                   float u1 = 1, float v1 = 1, float z = 0.0f) {
    // Fan order top-left, top-right, bottom-right, bottom-left (clockwise on screen).
    out[0] = {x0, y0, z, 1, c, u0, v0};
    out[1] = {x1, y0, z, 1, c, u1, v0};
    out[2] = {x1, y1, z, 1, c, u1, v1};
    out[3] = {x0, y1, z, 1, c, u0, v1};
}

static void drawQuad2D(D3D9MDevice* d, float x0, float y0, float x1, float y1, D3DCOLOR c, float z = 0.0f) {
    TLV v[4];
    quadTL(v, x0, y0, x1, y1, c, 0, 0, 1, 1, z);
    d->SetFVF(kFVF_TLV);
    d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(TLV));
}

static void stage(D3D9MDevice* d, DWORD s, DWORD cop, DWORD c1, DWORD c2, DWORD aop, DWORD a1, DWORD a2) {
    d->SetTextureStageState(s, D3DTSS_COLOROP, cop);
    d->SetTextureStageState(s, D3DTSS_COLORARG1, c1);
    d->SetTextureStageState(s, D3DTSS_COLORARG2, c2);
    d->SetTextureStageState(s, D3DTSS_ALPHAOP, aop);
    d->SetTextureStageState(s, D3DTSS_ALPHAARG1, a1);
    d->SetTextureStageState(s, D3DTSS_ALPHAARG2, a2);
}

static void filter(D3D9MDevice* d, DWORD s, DWORD f, DWORD mip = D3DTEXF_NONE) {
    d->SetSamplerState(s, D3DSAMP_MINFILTER, f);
    d->SetSamplerState(s, D3DSAMP_MAGFILTER, f);
    d->SetSamplerState(s, D3DSAMP_MIPFILTER, mip);
}

static uint32_t rgbOf(const uint8_t* bgra) { return (uint32_t)bgra[2] << 16 | (uint32_t)bgra[1] << 8 | bgra[0]; }

// =============================================================================================
// a) 2D UI: XYZRHW quads, alpha blending, DXT5 + BPP_32 DTX, pixel centres, culling, gamma
// =============================================================================================
static void testUI() {
    printf("== a) 2D UI (XYZRHW, DTX DXT5, alpha blend, half-pixel rules, gamma)\n");
    const int W = 640, H = 480;
    D3D9MDevice* d = createDevice(W, H);
    DTX logo, start;
    const bool haveLogo = loadDTX(gameDir() + "/UI_SCR_COMMON/BACKGROUND/LOGO.DTX", logo);
    const bool haveStart = loadDTX(gameDir() + "/UI_SCR_COMMON/BACKGROUND/BG_START.DTX", start);
    check(haveLogo && logo.bpp == 6, "LOGO.DTX loaded as DXT5 %ux%u", logo.w, logo.h);
    check(haveStart && start.bpp == 3, "BG_START.DTX loaded as BPP_32 %ux%u", start.w, start.h);
    if (!haveLogo || !haveStart) { d->Release(); return; }
    D3D9MTexture* tLogo = createTextureFromDTX(d, logo);
    D3D9MTexture* tStart = createTextureFromDTX(d, start);
    const std::vector<uint8_t> refLogo = decodeDTX(logo), refStart = decodeDTX(start);
    const D3DCOLOR bg = 0xFF203040;

    auto render = [&]() {
        d->BeginScene();
        d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, bg, 1.0f, 0);
        d->SetRenderState(D3DRS_LIGHTING, FALSE);
        d->SetRenderState(D3DRS_ZENABLE, FALSE);
        d->SetFVF(kFVF_TLV);
        // DXT5 logo 1:1 with LINEAR filtering (exact only with correct pixel centres)
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        d->SetTexture(0, tLogo);
        filter(d, 0, D3DTEXF_LINEAR);
        d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        stage(d, 0, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE);
        TLV v[4];
        quadTL(v, 32 - 0.5f, 32 - 0.5f, 32 + 256 - 0.5f, 32 + 256 - 0.5f, 0xFFFFFFFF);
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(TLV));
        // BPP_32 texture, opaque, POINT
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        d->SetTexture(0, tStart);
        filter(d, 0, D3DTEXF_POINT);
        stage(d, 0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
        quadTL(v, 320 - 0.5f, 32 - 0.5f, 384 - 0.5f, 96 - 0.5f, 0xFFFFFFFF);
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(TLV));
        // same texture tinted by TFACTOR (green)
        d->SetRenderState(D3DRS_TEXTUREFACTOR, 0xFF00FF00);
        stage(d, 0, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_TFACTOR, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
        quadTL(v, 400 - 0.5f, 32 - 0.5f, 464 - 0.5f, 96 - 0.5f, 0xFFFFFFFF);
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(TLV));
        // untextured: vertex colour only (texture NULL + default MODULATE = diffuse)
        d->SetTexture(0, nullptr);
        stage(d, 0, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG2, D3DTA_TEXTURE, D3DTA_DIFFUSE);
        // 50% white over background
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        drawQuad2D(d, 480 - 0.5f, 120 - 0.5f, 600 - 0.5f, 200 - 0.5f, 0x80FFFFFF);
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        // gouraud quad
        quadTL(v, 320 - 0.5f, 120 - 0.5f, 460 - 0.5f, 260 - 0.5f, 0);
        v[0].c = 0xFFFF0000; v[1].c = 0xFF00FF00; v[2].c = 0xFF0000FF; v[3].c = 0xFFFFFFFF;
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(TLV));
        // 1-pixel column (x = 100) and 1-pixel row (y = 450)
        drawQuad2D(d, 100 - 0.5f, 300 - 0.5f, 101 - 0.5f, 400 - 0.5f, 0xFFFFFF00);
        drawQuad2D(d, 20 - 0.5f, 450 - 0.5f, 220 - 0.5f, 451 - 0.5f, 0xFF00FFFF);
        // culling: clockwise triangle visible, counter-clockwise culled (D3DCULL_CCW default)
        TLV tri[3] = {{40, 320, 0, 1, 0xFFFF0000, 0, 0}, {90, 320, 0, 1, 0xFFFF0000, 0, 0}, {40, 370, 0, 1, 0xFFFF0000, 0, 0}};
        d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri, sizeof(TLV));
        TLV tri2[3] = {{150, 320, 0, 1, 0xFFFF0000, 0, 0}, {150, 370, 0, 1, 0xFFFF0000, 0, 0}, {200, 320, 0, 1, 0xFFFF0000, 0, 0}};
        d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri2, sizeof(TLV));
        // octagon fan
        TLV fan[10];
        fan[0] = {400, 380, 0, 1, 0xFFFF8000, 0, 0};
        for (int i = 0; i <= 8; i++) {
            float a = (float)i / 8 * 6.2831853f;
            fan[i + 1] = {400 + 60 * cosf(a), 380 + 60 * sinf(a), 0, 1, 0xFFFF8000, 0, 0};
        }
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 8, fan, sizeof(TLV));
        // lines
        TLV ln[2] = {{500, 300, 0, 1, 0xFF00FF00, 0, 0}, {620, 300, 0, 1, 0xFF00FF00, 0, 0}};
        d->DrawPrimitiveUP(D3DPT_LINELIST, 1, ln, sizeof(TLV));
        d->EndScene();
    };
    render();
    Image img = presentAndCapture(d);
    savePNG(img, "a_ui.png");

    // ---- logo: every pixel against the CPU DXT5 decode blended over the clear colour ----
    int bad = 0, worst = 0;
    const int bgc[3] = {0x40, 0x30, 0x20};   // B, G, R
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            const uint8_t* s = &refLogo[((size_t)y * 256 + x) * 4];
            const float a = s[3] / 255.0f;
            const uint8_t* p = img.px(32 + x, 32 + y);
            for (int k = 0; k < 3; k++) {
                int e = (int)lrintf(s[k] * a + bgc[k] * (1 - a));
                int diff = abs(e - p[k]);
                worst = std::max(worst, diff);
                if (diff > 3) { bad++; break; }
            }
        }
    check(bad == 0, "DXT5 logo 1:1 (LINEAR filter) matches CPU decode+blend within 3 (GPU BC rounding): %d/65536 off, max diff %d", bad, worst);
    bad = 0;
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            if (!colorNear(img.argb(320 + x, 32 + y), rgbOf(&refStart[((size_t)y * 64 + x) * 4]), 0)) bad++;
    check(bad == 0, "BPP_32 texture exact (POINT): %d/4096 pixels off", bad);
    bad = 0;
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            if (!colorNear(img.argb(400 + x, 32 + y), rgbOf(&refStart[((size_t)y * 64 + x) * 4]) & 0x00FF00, 1)) bad++;
    check(bad == 0, "TFACTOR modulate (green) : %d/4096 pixels off", bad);
    const float a50 = 128 / 255.0f;
    const uint32_t e50 = (uint32_t)lrintf(255 * a50 + 0x20 * (1 - a50)) << 16 | (uint32_t)lrintf(255 * a50 + 0x30 * (1 - a50)) << 8 |
                         (uint32_t)lrintf(255 * a50 + 0x40 * (1 - a50));
    probe(img, 540, 160, e50, 1, "50% alpha blend");
    probe(img, 100, 350, 0xFFFF00, 0, "1px column covers x=100");
    probe(img, 99, 350, 0x203040, 0, "1px column leaves x=99");
    probe(img, 101, 350, 0x203040, 0, "1px column leaves x=101");
    probe(img, 120, 450, 0x00FFFF, 0, "1px row covers y=450");
    probe(img, 120, 449, 0x203040, 0, "1px row leaves y=449");
    probe(img, 120, 451, 0x203040, 0, "1px row leaves y=451");
    probe(img, 50, 330, 0xFF0000, 0, "clockwise triangle drawn");
    probe(img, 160, 330, 0x203040, 0, "counter-clockwise triangle culled");
    probe(img, 400, 380, 0xFF8000, 0, "triangle fan centre");
    probe(img, 400, 300, 0x203040, 0, "outside fan");
    probe(img, 321, 121, 0xFF0000, 12, "gouraud corner red");
    probe(img, 458, 258, 0x0000FF, 12, "gouraud corner blue");
    probe(img, 560, 300, 0x00FF00, 0, "line list");

    // ---- gamma ramp (inverted): stored but not applied to a windowed swap chain (D3D9, R3) ----
    D3DGAMMARAMP ramp;
    for (int i = 0; i < 256; i++) ramp.red[i] = ramp.green[i] = ramp.blue[i] = (WORD)((255 - i) * 257);
    d->SetGammaRamp(0, D3DSGR_NO_CALIBRATION, &ramp);
    render();
    Image win = presentAndCapture(d);
    int wbad = 0;
    for (int y = 0; y < H; y += 7)
        for (int x = 0; x < W; x += 7)
            if (!colorNear(win.argb(x, y), img.argb(x, y) & 0xFFFFFF, 0)) wbad++;
    D3DGAMMARAMP stored;
    d->GetGammaRamp(0, &stored);
    check(wbad == 0 && memcmp(&stored, &ramp, sizeof ramp) == 0,
          "windowed: gamma ramp stored (GetGammaRamp) but presented image == back buffer (%d sampled pixels off)", wbad);
    // ---- full screen (Reset with Windowed = FALSE): the ramp is applied at Present ----
    D3DPRESENT_PARAMETERS fpp = {};
    fpp.BackBufferWidth = W;
    fpp.BackBufferHeight = H;
    fpp.BackBufferFormat = D3DFMT_X8R8G8B8;
    fpp.EnableAutoDepthStencil = TRUE;
    fpp.AutoDepthStencilFormat = D3DFMT_D24S8;
    fpp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    fpp.Windowed = FALSE;
    check(SUCCEEDED(d->Reset(&fpp)), "Reset to full screen");
    d->SetGammaRamp(0, D3DSGR_NO_CALIBRATION, &ramp);
    render();
    Image inv = presentAndCapture(d);
    savePNG(inv, "a_ui_gamma_inverted.png");
    int gbad = 0;
    for (int y = 0; y < H; y += 7)
        for (int x = 0; x < W; x += 7)
            if (!colorNear(inv.argb(x, y), ~img.argb(x, y) & 0xFFFFFF, 1)) gbad++;
    check(gbad == 0, "full screen: gamma ramp (inverted) applied at Present: %d sampled pixels off", gbad);
    tLogo->Release();
    tStart->Release();
    d->Release();
}

// =============================================================================================
// b) multi-texture lightmap blend + fog
// =============================================================================================
struct LV2 {   // D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2
    float x, y, z;
    D3DCOLOR c;
    float u0, v0, u1, v1;
};

static void testLightmapFog() {
    printf("== b) multi-texture lightmap (stage0 tex*diffuse, stage1 *lightmap via TEXCOORDINDEX 1) + fog\n");
    const int W = 640, H = 480;
    D3D9MDevice* d = createDevice(W, H);
    // base: 64x64 A8R8G8B8 checker with autogenerated mips
    D3D9MTexture* base = nullptr;
    HRCHECK(d->CreateTexture(64, 64, 0, D3DUSAGE_AUTOGENMIPMAP, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &base, nullptr));
    D3DLOCKED_RECT lr;
    HRCHECK(base->LockRect(0, &lr, nullptr, 0));
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            ((uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch))[x] = (((x / 16) + (y / 16)) & 1) ? 0xFFE0C090 : 0xFF907050;
    base->UnlockRect(0);
    check(base->GetLevelCount() == 7, "AUTOGENMIPMAP level count = %u", (unsigned)base->GetLevelCount());
    // lightmap: 32x32 R5G6B5 radial gradient (exercises the 16-bit conversion path)
    D3D9MTexture* lm = nullptr;
    HRCHECK(d->CreateTexture(32, 32, 1, 0, D3DFMT_R5G6B5, D3DPOOL_MANAGED, &lm, nullptr));
    HRCHECK(lm->LockRect(0, &lr, nullptr, 0));
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            float dx = (x + 0.5f) / 32 - 0.5f, dy = (y + 0.5f) / 32 - 0.3f;
            float l = std::max(0.15f, 1.0f - 2.2f * sqrtf(dx * dx + dy * dy));
            int r = (int)(31 * l), g = (int)(63 * l), b = (int)(31 * l * 0.6f);
            ((uint16_t*)((uint8_t*)lr.pBits + y * lr.Pitch))[x] = (uint16_t)(r << 11 | g << 5 | b);
        }
    lm->UnlockRect(0);

    // floor grid in a static VB + IB
    const int NX = 20, NZ = 40;
    std::vector<LV2> verts;
    for (int j = 0; j <= NZ; j++)
        for (int i = 0; i <= NX; i++) {
            float x = -10 + 20.0f * i / NX, z = 40.0f * j / NZ;
            verts.push_back({x, 0, z, 0xFFFFFFFF, x / 4, z / 4, (x + 10) / 20, z / 40});
        }
    std::vector<uint16_t> idx;
    for (int j = 0; j < NZ; j++)
        for (int i = 0; i < NX; i++) {
            uint16_t a = (uint16_t)(j * (NX + 1) + i), b = (uint16_t)(a + 1), c = (uint16_t)(a + NX + 1), e = (uint16_t)(c + 1);
            // clockwise seen from above (camera looks down/forward): a, c, b and b, c, e
            idx.insert(idx.end(), {a, c, b, b, c, e});
        }
    D3D9MVertexBuffer* vb = nullptr;
    D3D9MIndexBuffer* ib = nullptr;
    HRCHECK(d->CreateVertexBuffer((UINT)(verts.size() * sizeof(LV2)), D3DUSAGE_WRITEONLY, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2,
                                  D3DPOOL_MANAGED, &vb, nullptr));
    HRCHECK(d->CreateIndexBuffer((UINT)(idx.size() * 2), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, nullptr));
    void* p;
    vb->Lock(0, 0, &p, 0);
    memcpy(p, verts.data(), verts.size() * sizeof(LV2));
    vb->Unlock();
    ib->Lock(0, 0, &p, 0);
    memcpy(p, idx.data(), idx.size() * 2);
    ib->Unlock();

    const D3DMATRIX view = lookAtLH({0, 3, -2}, {0, 0, 15}, {0, 1, 0});
    const D3DMATRIX proj = perspectiveFovLH(1.0472f, (W / 2.0f) / H, 0.5f, 100.0f);
    const D3DMATRIX world = identity();
    const D3DCOLOR fogColor = 0xFF8090A0;
    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, fogColor, 1.0f, 0);
    d->SetTransform(D3DTS_WORLD, &world);
    d->SetTransform(D3DTS_VIEW, &view);
    d->SetTransform(D3DTS_PROJECTION, &proj);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetTexture(0, base);
    d->SetTexture(1, lm);
    filter(d, 0, D3DTEXF_LINEAR, D3DTEXF_LINEAR);
    filter(d, 1, D3DTEXF_LINEAR);
    d->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    stage(d, 0, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    stage(d, 1, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_CURRENT, D3DTOP_DISABLE, D3DTA_TEXTURE, D3DTA_CURRENT);
    d->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 1);
    d->SetRenderState(D3DRS_FOGENABLE, TRUE);
    d->SetRenderState(D3DRS_FOGCOLOR, fogColor);
    float fs = 10, fe = 35;
    d->SetRenderState(D3DRS_FOGSTART, *(DWORD*)&fs);
    d->SetRenderState(D3DRS_FOGEND, *(DWORD*)&fe);
    d->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2);
    d->SetStreamSource(0, vb, 0, sizeof(LV2));
    d->SetIndices(ib);
    for (int half = 0; half < 2; half++) {
        D3DVIEWPORT9 vp = {(DWORD)(half * W / 2), 0, (DWORD)(W / 2), (DWORD)H, 0, 1};
        d->SetViewport(&vp);
        d->SetRenderState(D3DRS_FOGVERTEXMODE, half == 0 ? D3DFOG_LINEAR : D3DFOG_NONE);
        d->SetRenderState(D3DRS_FOGTABLEMODE, half == 0 ? D3DFOG_NONE : D3DFOG_LINEAR);
        HRCHECK(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, (UINT)verts.size(), 0, (UINT)idx.size() / 3));
    }
    d->EndScene();
    Image img = presentAndCapture(d);
    savePNG(img, "b_lightmap_fog.png");

    // CPU reference at world points: base * lightmap, fogged by view-space z.
    auto expectAt = [&](float x, float z, int half, int* sx, int* sy) -> uint32_t {
        D3DVECTOR s = transformCoord({x, 0, z}, mul(view, proj));
        *sx = (int)((s.x * 0.5f + 0.5f) * (W / 2)) + half * W / 2;
        *sy = (int)((-s.y * 0.5f + 0.5f) * H);
        float u = x / 4, v = z / 4;
        float fu = u - floorf(u), fv = v - floorf(v);
        bool light = (((int)(fu * 64) / 16 + (int)(fv * 64) / 16) & 1);
        uint32_t b = light ? 0xE0C090 : 0x907050;
        float lu = (x + 10) / 20, lv = z / 40;
        float dx = lu - 0.5f, dy = lv - 0.3f;
        float l = std::max(0.15f, 1.0f - 2.2f * sqrtf(dx * dx + dy * dy));
        D3DVECTOR vs = transformCoord({x, 0, z}, view);
        float f = std::min(1.0f, std::max(0.0f, (fe - vs.z) / (fe - fs)));
        uint32_t r = 0;
        for (int sh = 0; sh < 24; sh += 8) {
            float c = ((b >> sh) & 0xFF) * l * (sh == 0 ? 0.6f : 1.0f);
            float fc = (fogColor >> sh) & 0xFF;
            r |= (uint32_t)std::min(255.0f, c * f + fc * (1 - f)) << sh;
        }
        return r;
    };
    // points at the centres of checker squares (u,v fractional = 0.25/0.75 -> square centres)
    const float pts[][2] = {{-1.5f, 5.0f}, {0.5f, 7.0f}, {1.5f, 13.0f}, {-2.5f, 21.0f}};
    for (int half = 0; half < 2; half++)
        for (auto& pt : pts) {
            int sx, sy;
            uint32_t e = expectAt(pt[0], pt[1], half, &sx, &sy);
            char what[96];
            snprintf(what, sizeof what, "%s fog, world (%.1f,0,%.1f)", half ? "table" : "vertex", pt[0], pt[1]);
            probe(img, sx, sy, e, 18, what);
        }
    int sx, sy;
    uint32_t e = expectAt(0.5f, 38.0f, 0, &sx, &sy);
    probe(img, sx, sy, 0x8090A0, 3, "fully fogged far floor");
    (void)e;
    vb->Release();
    ib->Release();
    base->Release();
    lm->Release();
    d->Release();
}

// =============================================================================================
// c) fixed-function lighting
// =============================================================================================
struct NV {
    float x, y, z, nx, ny, nz;
};

static void makeSphere(int slices, int stacks, std::vector<NV>& v, std::vector<uint16_t>& ix) {
    for (int i = 0; i <= stacks; i++) {
        float th = 3.14159265f * i / stacks;
        for (int j = 0; j <= slices; j++) {
            float ph = 6.2831853f * j / slices;
            float x = sinf(th) * cosf(ph), y = cosf(th), z = sinf(th) * sinf(ph);
            v.push_back({x, y, z, x, y, z});
        }
    }
    for (int i = 0; i < stacks; i++)
        for (int j = 0; j < slices; j++) {
            uint16_t a = (uint16_t)(i * (slices + 1) + j), b = (uint16_t)(a + 1), c = (uint16_t)(a + slices + 1), e = (uint16_t)(c + 1);
            uint16_t tri[2][3] = {{a, b, c}, {b, e, c}};
            for (auto& t3 : tri) {
                const NV &A = v[t3[0]], &B = v[t3[1]], &C = v[t3[2]];
                float ux = B.x - A.x, uy = B.y - A.y, uz = B.z - A.z, wx = C.x - A.x, wy = C.y - A.y, wz = C.z - A.z;
                float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
                // D3D front face = clockwise = cross(b-a, c-a) points outwards (left-handed)
                if (nx * (A.x + B.x + C.x) + ny * (A.y + B.y + C.y) + nz * (A.z + B.z + C.z) < 0) std::swap(t3[1], t3[2]);
                ix.insert(ix.end(), {t3[0], t3[1], t3[2]});
            }
        }
}

static float sat(float x) { return std::min(1.0f, std::max(0.0f, x)); }

static void testLighting() {
    printf("== c) fixed-function lighting (directional + point light, material, specular, emissive)\n");
    const int W = 640, H = 480;
    D3D9MDevice* d = createDevice(W, H);
    std::vector<NV> v;
    std::vector<uint16_t> ix;
    makeSphere(48, 32, v, ix);
    D3D9MVertexBuffer* vb = nullptr;
    D3D9MIndexBuffer* ib = nullptr;
    d->CreateVertexBuffer((UINT)(v.size() * sizeof(NV)), 0, D3DFVF_XYZ | D3DFVF_NORMAL, D3DPOOL_DEFAULT, &vb, nullptr);
    d->CreateIndexBuffer((UINT)(ix.size() * 2), 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &ib, nullptr);
    void* p;
    vb->Lock(0, 0, &p, 0);
    memcpy(p, v.data(), v.size() * sizeof(NV));
    vb->Unlock();
    ib->Lock(0, 0, &p, 0);
    memcpy(p, ix.data(), ix.size() * 2);
    ib->Unlock();

    const D3DMATRIX view = lookAtLH({0, 0, -5}, {0, 0, 0}, {0, 1, 0});
    const D3DMATRIX proj = perspectiveFovLH(0.9f, (float)W / H, 0.5f, 50.0f);
    D3DMATERIAL9 mat = {};
    mat.Diffuse = {0.8f, 0.8f, 0.8f, 1};
    mat.Ambient = {1, 1, 1, 1};
    mat.Specular = {1, 1, 1, 1};
    mat.Power = 24;
    D3DLIGHT9 dir = {};
    dir.Type = D3DLIGHT_DIRECTIONAL;
    dir.Diffuse = {1.0f, 0.9f, 0.8f, 1};
    dir.Specular = {0.6f, 0.6f, 0.6f, 1};
    dir.Direction = {0.577f, -0.577f, 0.577f};
    D3DLIGHT9 pt = {};
    pt.Type = D3DLIGHT_POINT;
    pt.Diffuse = {0.2f, 0.4f, 1.0f, 1};
    pt.Position = {-3.2f, -0.8f, -1.6f};
    pt.Range = 20;
    pt.Attenuation0 = 0.2f;
    pt.Attenuation1 = 0.25f;
    const DWORD ambient = 0xFF181818;

    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0);
    d->SetTransform(D3DTS_VIEW, &view);
    d->SetTransform(D3DTS_PROJECTION, &proj);
    d->SetRenderState(D3DRS_LIGHTING, TRUE);
    d->SetRenderState(D3DRS_SPECULARENABLE, TRUE);
    d->SetRenderState(D3DRS_NORMALIZENORMALS, TRUE);
    d->SetRenderState(D3DRS_AMBIENT, ambient);
    d->SetMaterial(&mat);
    d->SetLight(0, &dir);
    d->SetLight(1, &pt);
    d->LightEnable(0, TRUE);
    d->LightEnable(1, TRUE);
    d->SetFVF(D3DFVF_XYZ | D3DFVF_NORMAL);
    d->SetStreamSource(0, vb, 0, sizeof(NV));
    d->SetIndices(ib);
    D3DMATRIX w1 = translation(-1.25f, 0, 0);
    d->SetTransform(D3DTS_WORLD, &w1);
    HRCHECK(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, (UINT)v.size(), 0, (UINT)ix.size() / 3));
    // second sphere: emissive red material, only the directional light, no specular
    D3DMATERIAL9 mat2 = mat;
    mat2.Emissive = {0.35f, 0.0f, 0.0f, 0};
    mat2.Diffuse = {0.3f, 0.6f, 0.3f, 1};
    d->SetMaterial(&mat2);
    d->LightEnable(1, FALSE);
    d->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
    D3DMATRIX w2 = translation(1.25f, 0, 0);
    d->SetTransform(D3DTS_WORLD, &w2);
    HRCHECK(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, (UINT)v.size(), 0, (UINT)ix.size() / 3));
    d->EndScene();
    Image img = presentAndCapture(d);
    savePNG(img, "c_lighting.png");

    // CPU evaluation of the D3D lighting equation at sphere surface points.
    auto shade = [&](float cx, D3DVECTOR n, const D3DMATERIAL9& m, bool usePoint, bool spec) -> uint32_t {
        D3DVECTOR P = {cx + n.x, n.y, n.z};
        float ga = (ambient & 0xFF) / 255.0f;
        float c[3] = {m.Emissive.r + ga * m.Ambient.r, m.Emissive.g + ga * m.Ambient.g, m.Emissive.b + ga * m.Ambient.b};
        float s[3] = {0, 0, 0};
        D3DVECTOR eyeDir;   // vertex -> eye (local viewer), world space (view is a pure translation)
        {
            D3DVECTOR e = {-P.x, -P.y, -5 - P.z};
            float l = sqrtf(e.x * e.x + e.y * e.y + e.z * e.z);
            eyeDir = {e.x / l, e.y / l, e.z / l};
        }
        auto addLight = [&](D3DVECTOR L, float att, const D3DLIGHT9& lt) {
            float ndl = std::max(0.0f, n.x * L.x + n.y * L.y + n.z * L.z);
            c[0] += lt.Diffuse.r * ndl * att * m.Diffuse.r;
            c[1] += lt.Diffuse.g * ndl * att * m.Diffuse.g;
            c[2] += lt.Diffuse.b * ndl * att * m.Diffuse.b;
            if (spec && ndl > 0) {
                D3DVECTOR h = {L.x + eyeDir.x, L.y + eyeDir.y, L.z + eyeDir.z};
                float hl = sqrtf(h.x * h.x + h.y * h.y + h.z * h.z);
                float nh = std::max(0.0f, (n.x * h.x + n.y * h.y + n.z * h.z) / hl);
                float sp = powf(nh, m.Power) * att;
                s[0] += lt.Specular.r * sp;
                s[1] += lt.Specular.g * sp;
                s[2] += lt.Specular.b * sp;
            }
        };
        float dl = sqrtf(dir.Direction.x * dir.Direction.x + dir.Direction.y * dir.Direction.y + dir.Direction.z * dir.Direction.z);
        addLight({-dir.Direction.x / dl, -dir.Direction.y / dl, -dir.Direction.z / dl}, 1.0f, dir);
        if (usePoint) {
            D3DVECTOR L = {pt.Position.x - P.x, pt.Position.y - P.y, pt.Position.z - P.z};
            float dd = sqrtf(L.x * L.x + L.y * L.y + L.z * L.z);
            addLight({L.x / dd, L.y / dd, L.z / dd}, 1.0f / (pt.Attenuation0 + pt.Attenuation1 * dd), pt);
        }
        uint32_t r = 0;
        for (int k = 0; k < 3; k++) {
            float v2 = sat(sat(c[k]) + sat(s[k] * m.Specular.r));
            r |= (uint32_t)lrintf(v2 * 255) << (16 - 8 * k);
        }
        return r;
    };
    auto screenOf = [&](float cx, D3DVECTOR n, int* x, int* y) {
        D3DVECTOR s = transformCoord({cx + n.x, n.y, n.z}, mul(view, proj));
        *x = (int)((s.x * 0.5f + 0.5f) * W);
        *y = (int)((-s.y * 0.5f + 0.5f) * H);
    };
    struct Pt { float cx; D3DVECTOR n; bool point, spec; const D3DMATERIAL9* m; const char* what; };
    const float k = 0.7071f;
    Pt pts[] = {
        {-1.25f, {0, 0, -1}, true, true, &mat, "sphere1 front centre"},
        {-1.25f, {-k, 0, -k}, true, true, &mat, "sphere1 left (point light side)"},
        {-1.25f, {0, k, -k}, true, true, &mat, "sphere1 upper"},
        {-1.25f, {0.5f, -0.5f, -0.7071f}, true, true, &mat, "sphere1 lower right"},
        {1.25f, {0, 0, -1}, false, false, &mat2, "sphere2 front (emissive)"},
        {1.25f, {k, -k * 0.5f, -k}, false, false, &mat2, "sphere2 right/down"},
    };
    for (Pt& q : pts) {
        float l = sqrtf(q.n.x * q.n.x + q.n.y * q.n.y + q.n.z * q.n.z);
        q.n = {q.n.x / l, q.n.y / l, q.n.z / l};
        int x, y;
        screenOf(q.cx, q.n, &x, &y);
        probe(img, x, y, shade(q.cx, q.n, *q.m, q.point, q.spec), 10, q.what);
    }
    probe(img, 320, 40, 0x000000, 0, "background");
    vb->Release();
    ib->Release();
    d->Release();
}

// =============================================================================================
// d) vertex blending (2, 3, 4 world matrices; non-indexed and indexed)
// =============================================================================================
struct BV1 { float x, y, z, w0; D3DCOLOR c; };                       // XYZB1 | DIFFUSE
struct BV2 { float x, y, z, w0, w1; D3DCOLOR c; };                   // XYZB2 | DIFFUSE
struct BV4I { float x, y, z, w0, w1, w2; uint8_t idx[4]; D3DCOLOR c; };   // XYZB4 | LASTBETA_UBYTE4 | DIFFUSE

static void testVertexBlend() {
    printf("== d) vertex blending (D3DRS_VERTEXBLEND + D3DTS_WORLDMATRIX(n), indexed palette)\n");
    const int W = 640, H = 480;
    D3D9MDevice* d = createDevice(W, H);
    const D3DMATRIX view = lookAtLH({0, 0, -8}, {0, 0, 0}, {0, 1, 0});
    const D3DMATRIX proj = perspectiveFovLH(0.9f, (float)W / H, 0.5f, 50.0f);
    const int SEG = 40;
    const float halfW = 0.18f;   // ribbon half height
    // A ribbon along X from -2.5 to 2.5 drawn as a triangle strip.
    auto weightsAt = [](float x, float out[4]) {
        // 4 bones at x = -2.5, -0.8, 0.8, 2.5 with tent weights
        const float bx[4] = {-2.5f, -0.8f, 0.8f, 2.5f};
        float s = 0;
        for (int b = 0; b < 4; b++) { out[b] = std::max(0.0f, 1.0f - fabsf(x - bx[b]) / 1.7f); s += out[b]; }
        for (int b = 0; b < 4; b++) out[b] /= s;
    };
    D3DMATRIX bones[4];
    for (int b = 0; b < 4; b++) bones[b] = identity();
    const D3DMATRIX bend = rotationZ(0.5f);
    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF101010, 1.0f, 0);
    d->SetTransform(D3DTS_VIEW, &view);
    d->SetTransform(D3DTS_PROJECTION, &proj);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetTexture(0, nullptr);

    // Row 1 (y=+2): two matrices: M0 = row translation, M1 = bend * translation
    {
        std::vector<BV1> v;
        for (int i = 0; i <= SEG; i++) {
            float x = -2.5f + 5.0f * i / SEG;
            float w0 = std::min(1.0f, std::max(0.0f, (0.5f - x) / 1.0f));   // 1 left of -0.5, 0 right of 0.5
            v.push_back({x, -halfW, 0, w0, 0xFFFF4040});
            v.push_back({x, halfW, 0, w0, 0xFFFF4040});
        }
        D3DMATRIX m0 = translation(0, 2, 0), m1 = mul(bend, translation(0, 2, 0));
        d->SetTransform(D3DTS_WORLDMATRIX(0), &m0);
        d->SetTransform(D3DTS_WORLDMATRIX(1), &m1);
        d->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_1WEIGHTS);
        d->SetFVF(D3DFVF_XYZB1 | D3DFVF_DIFFUSE);
        HRCHECK(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, (UINT)v.size() - 2, v.data(), sizeof(BV1)));
    }
    // Row 2 (y=0): three matrices, weights from 3 tents
    {
        std::vector<BV2> v;
        for (int i = 0; i <= SEG; i++) {
            float x = -2.5f + 5.0f * i / SEG, w[4];
            weightsAt(x, w);
            // merge bones 2,3 -> matrix 2 (3 matrices)
            v.push_back({x, -halfW, 0, w[0], w[1], 0xFF40FF40});
            v.push_back({x, halfW, 0, w[0], w[1], 0xFF40FF40});
        }
        D3DMATRIX m0 = rotationZ(-0.3f), m1 = identity(), m2 = rotationZ(0.4f);
        d->SetTransform(D3DTS_WORLDMATRIX(0), &m0);
        d->SetTransform(D3DTS_WORLDMATRIX(1), &m1);
        d->SetTransform(D3DTS_WORLDMATRIX(2), &m2);
        d->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_2WEIGHTS);
        d->SetFVF(D3DFVF_XYZB2 | D3DFVF_DIFFUSE);
        HRCHECK(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, (UINT)v.size() - 2, v.data(), sizeof(BV2)));
    }
    // Row 3 (y=-2): four matrices through the indexed palette (indices 10..13)
    D3DMATRIX pal[4] = {mul(rotationZ(0.35f), translation(0, -2, 0)), translation(0, -2, 0), translation(0, -2, 0),
                        mul(rotationZ(-0.6f), translation(0, -2, 0))};
    {
        std::vector<BV4I> v;
        for (int i = 0; i <= SEG; i++) {
            float x = -2.5f + 5.0f * i / SEG, w[4];
            weightsAt(x, w);
            BV4I a = {x, -halfW, 0, w[0], w[1], w[2], {10, 11, 12, 13}, 0xFF4080FF};
            v.push_back(a);
            a.y = halfW;
            v.push_back(a);
        }
        for (int b = 0; b < 4; b++) d->SetTransform(D3DTS_WORLDMATRIX(10 + b), &pal[b]);
        d->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_3WEIGHTS);
        d->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE, TRUE);
        d->SetFVF(D3DFVF_XYZB4 | D3DFVF_LASTBETA_UBYTE4 | D3DFVF_DIFFUSE);
        HRCHECK(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, (UINT)v.size() - 2, v.data(), sizeof(BV4I)));
        d->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE, FALSE);
    }
    d->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_DISABLE);
    d->EndScene();
    Image img = presentAndCapture(d);
    savePNG(img, "d_vertexblend.png");

    const D3DMATRIX vp = mul(view, proj);
    auto scr = [&](D3DVECTOR p, int* x, int* y) {
        D3DVECTOR s = transformCoord(p, vp);
        *x = (int)lrintf((s.x * 0.5f + 0.5f) * W - 0.5f);
        *y = (int)lrintf((-s.y * 0.5f + 0.5f) * H - 0.5f);
    };
    auto blendPoint = [&](D3DVECTOR p, const D3DMATRIX* ms, const float* w, int n) {
        D3DVECTOR r = {0, 0, 0};
        for (int i = 0; i < n; i++) {
            D3DVECTOR q = transformCoord(p, ms[i]);
            r.x += w[i] * q.x; r.y += w[i] * q.y; r.z += w[i] * q.z;
        }
        return r;
    };
    int x, y;
    {   // row 1, right end fully on M1
        D3DMATRIX ms[2] = {translation(0, 2, 0), mul(bend, translation(0, 2, 0))};
        const float w[2] = {0, 1};
        scr(blendPoint({2.3f, 0, 0}, ms, w, 2), &x, &y);
        probe(img, x, y, 0xFF4040, 0, "2-matrix blend: bent end on M1");
        scr({2.3f, 2, 0}, &x, &y);
        probe(img, x, y, 0x101010, 0, "2-matrix blend: unbent position empty");
        const float wm[2] = {0.5f, 0.5f};
        scr(blendPoint({0.0f, 0, 0}, ms, wm, 2), &x, &y);
        probe(img, x, y, 0xFF4040, 0, "2-matrix blend: 50/50 midpoint");
    }
    {
        D3DMATRIX ms[3] = {rotationZ(-0.3f), identity(), rotationZ(0.4f)};
        float w4[4];
        weightsAt(2.2f, w4);
        const float w[3] = {w4[0], w4[1], 1 - w4[0] - w4[1]};
        scr(blendPoint({2.2f, 0, 0}, ms, w, 3), &x, &y);
        probe(img, x, y, 0x40FF40, 0, "3-matrix blend: right end");
        weightsAt(-2.2f, w4);
        const float wl[3] = {w4[0], w4[1], 1 - w4[0] - w4[1]};
        scr(blendPoint({-2.2f, 0, 0}, ms, wl, 3), &x, &y);
        probe(img, x, y, 0x40FF40, 0, "3-matrix blend: left end");
    }
    {
        float w4[4];
        for (float px : {-2.3f, -1.0f, 1.2f, 2.3f}) {
            weightsAt(px, w4);
            scr(blendPoint({px, 0, 0}, pal, w4, 4), &x, &y);
            char what[64];
            snprintf(what, sizeof what, "indexed 4-matrix palette blend x=%.1f", px);
            probe(img, x, y, 0x4080FF, 0, what);
        }
        scr({2.3f, -2, 0}, &x, &y);
        probe(img, x, y, 0x101010, 0, "indexed blend: unblended position empty");
    }
    d->Release();
}

// =============================================================================================
// e) render-to-texture, StretchRect, ColorFill, stencil, depth, custom MSL pipelines
// =============================================================================================
static const char* kCustomMSL = R"MSL(
fragment float4 fs_gray(D3D9MVaryings in [[stage_in]], constant D3D9MPSUniforms& U [[buffer(0)]],
                        constant float4* c [[buffer(1)]], texture2d<float> t0 [[texture(0)]],
                        sampler s0 [[sampler(0)]]) {
    float4 col = t0.sample(s0, in.tc0.xy);
    float g = dot(col.rgb, c[0].rgb);
    return float4(g, g, g, 1.0);
}
fragment float4 fs_invert(D3D9MVaryings in [[stage_in]], texture2d<float> t0 [[texture(0)]],
                          sampler s0 [[sampler(0)]]) {
    float4 col = t0.sample(s0, in.tc0.xy);
    return float4(1.0 - col.rgb, 1.0) * in.diffuse;
}
)MSL";

static void testRTT() {
    printf("== e) render-to-texture + StretchRect + ColorFill + stencil + depth + custom MSL pipelines\n");
    const int W = 640, H = 480;
    D3D9MDevice* d = createDevice(W, H);
    D3D9MTexture* rtTex = nullptr;
    HRCHECK(d->CreateTexture(256, 256, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rtTex, nullptr));
    D3D9MSurface* rtSurf = nullptr;
    rtTex->GetSurfaceLevel(0, &rtSurf);
    D3D9MSurface *bb = nullptr, *zs = nullptr;
    d->GetRenderTarget(0, &bb);
    d->GetDepthStencilSurface(&zs);

    d->BeginScene();
    // ---- pass 1: into the texture ----
    d->SetRenderTarget(0, rtSurf);
    d->SetDepthStencilSurface(nullptr);
    D3DVIEWPORT9 vpCheck;
    d->GetViewport(&vpCheck);
    check(vpCheck.Width == 256 && vpCheck.Height == 256, "SetRenderTarget resets viewport to 256x256 (got %ux%u)",
          (unsigned)vpCheck.Width, (unsigned)vpCheck.Height);
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000040, 1.0f, 0);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    stage(d, 0, D3DTOP_SELECTARG2, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG2, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawQuad2D(d, 0 - 0.5f, 0 - 0.5f, 128 - 0.5f, 128 - 0.5f, 0xFFFF0000);       // red top-left quadrant
    drawQuad2D(d, 128 - 0.5f, 128 - 0.5f, 256 - 0.5f, 256 - 0.5f, 0xFF00FF00);   // green bottom-right
    D3DRECT part = {160, 16, 240, 96};
    d->Clear(1, &part, D3DCLEAR_TARGET, 0xFFFFFFFF, 1.0f, 0);                   // partial clear (rect)
    // the 640x480 depth buffer with the 256x256 render target (D3D allows a larger DS)
    d->SetDepthStencilSurface(zs);
    d->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
    d->SetRenderState(D3DRS_ZENABLE, TRUE);
    drawQuad2D(d, 20, 150, 70, 200, 0xFF00FFFF, 0.3f);    // near
    drawQuad2D(d, 40, 170, 100, 230, 0xFFFF00FF, 0.6f);   // far, partly hidden
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetDepthStencilSurface(nullptr);

    // ---- pass 2: back buffer ----
    d->SetRenderTarget(0, bb);
    d->SetDepthStencilSurface(zs);
    d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0xFF303030, 1.0f, 0);
    d->SetTexture(0, rtTex);
    filter(d, 0, D3DTEXF_POINT);
    stage(d, 0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawQuad2D(d, 16 - 0.5f, 16 - 0.5f, 272 - 0.5f, 272 - 0.5f, 0xFFFFFFFF);
    RECT sr = {300, 16, 428, 144};
    HRCHECK(d->StretchRect(rtSurf, nullptr, bb, &sr, D3DTEXF_LINEAR));
    RECT fr = {450, 16, 500, 66};
    HRCHECK(d->ColorFill(bb, &fr, 0xFFFF00FF));
    // depth: near (z=0.2) then far (z=0.8) overlapping quads
    d->SetTexture(0, nullptr);
    stage(d, 0, D3DTOP_SELECTARG2, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG2, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    d->SetRenderState(D3DRS_ZENABLE, TRUE);
    d->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    drawQuad2D(d, 520, 16, 600, 96, 0xFF00C0C0, 0.2f);
    drawQuad2D(d, 560, 56, 630, 126, 0xFFC0C000, 0.8f);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    // stencil: write 1 inside a circle without colour, then stripes only where stencil == 1
    d->SetRenderState(D3DRS_STENCILENABLE, TRUE);
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
    d->SetRenderState(D3DRS_STENCILREF, 1);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    TLV fan[34];
    fan[0] = {160, 380, 0, 1, 0xFFFFFFFF, 0, 0};
    for (int i = 0; i <= 32; i++) {
        float a = (float)i / 32 * 6.2831853f;
        fan[i + 1] = {160 + 80 * cosf(a), 380 + 80 * sinf(a), 0, 1, 0xFFFFFFFF, 0, 0};
    }
    d->SetFVF(kFVF_TLV);
    d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 32, fan, sizeof(TLV));
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
    for (int s = 0; s < 9; s++) drawQuad2D(d, 0, 290.0f + s * 20, 320, 300.0f + s * 20, 0xFFFFFF00);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    // custom pipeline (ported-effect hook): grayscale with weights from c0
    char err[512] = {0};
    D3D9MCustomPipelineDesc cd;
    cd.mslSource = kCustomMSL;
    cd.fragmentEntry = "fs_gray";
    cd.debugName = "gray";
    D3D9MCustomPipeline *gray = nullptr, *inv = nullptr;
    HRCHECK(d->CreateCustomPipeline(&cd, &gray, err, sizeof err));
    cd.fragmentEntry = "fs_invert";
    cd.debugName = "invert";
    HRCHECK(d->CreateCustomPipeline(&cd, &inv, err, sizeof err));
    const float weights[4] = {0.299f, 0.587f, 0.114f, 0};
    d->SetPixelShaderConstantF(0, weights, 1);
    d->SetTexture(0, rtTex);
    d->SetCustomPipeline(gray);
    drawQuad2D(d, 400 - 0.5f, 250 - 0.5f, 528 - 0.5f, 378 - 0.5f, 0xFFFFFFFF);
    d->SetCustomPipeline(nullptr);
    // pixel shader object with an MSL replacement (how ported .psh shaders plug in)
    const DWORD fakePS[] = {0xFFFF0101, 0x0000FFFF};
    D3D9MPixelShader* ps = nullptr;
    HRCHECK(d->CreatePixelShader(fakePS, &ps));
    ps->SetReplacement(inv);
    d->SetPixelShader(ps);
    drawQuad2D(d, 540 - 0.5f, 250 - 0.5f, 604 - 0.5f, 314 - 0.5f, 0xFFFFFFFF);
    d->SetPixelShader(nullptr);
    stage(d, 0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawQuad2D(d, 540 - 0.5f, 330 - 0.5f, 604 - 0.5f, 394 - 0.5f, 0xFFFFFFFF);   // FF again (unmodified texture)
    d->EndScene();

    Image rtImg = readSurface(d, rtSurf);
    savePNG(rtImg, "e_rendertarget_texture.png");
    probe(rtImg, 10, 10, 0xFF0000, 0, "RT texture: red quadrant");
    probe(rtImg, 200, 200, 0x00FF00, 0, "RT texture: green quadrant");
    probe(rtImg, 200, 50, 0xFFFFFF, 0, "RT texture: partial Clear rect");
    probe(rtImg, 159, 50, 0x000040, 0, "RT texture: outside partial Clear");
    probe(rtImg, 60, 190, 0x00FFFF, 0, "RT + larger depth buffer: near quad wins");
    probe(rtImg, 90, 220, 0xFF00FF, 0, "RT + larger depth buffer: far quad outside overlap");
    Image img = presentAndCapture(d);
    savePNG(img, "e_rtt_stencil_custom.png");
    probe(img, 16 + 10, 16 + 10, 0xFF0000, 0, "RT sampled 1:1 (red)");
    probe(img, 16 + 200, 16 + 200, 0x00FF00, 0, "RT sampled 1:1 (green)");
    probe(img, 16 + 200, 16 + 50, 0xFFFFFF, 0, "RT sampled 1:1 (cleared rect)");
    probe(img, 300 + 20, 16 + 20, 0xFF0000, 2, "StretchRect 0.5x (red)");
    probe(img, 300 + 100, 16 + 100, 0x00FF00, 2, "StretchRect 0.5x (green)");
    probe(img, 300 + 55, 16 + 120, 0x000040, 2, "StretchRect 0.5x (clear colour)");
    probe(img, 475, 40, 0xFF00FF, 0, "ColorFill rect");
    probe(img, 445, 40, 0x303030, 0, "outside ColorFill");
    probe(img, 580, 76, 0x00C0C0, 0, "depth test keeps nearer quad");
    probe(img, 615, 110, 0xC0C000, 0, "far quad visible where not occluded");
    probe(img, 160, 375, 0xFFFF00, 0, "stencil: stripe inside circle");
    probe(img, 160, 385, 0x303030, 0, "stencil: gap between stripes");
    probe(img, 20, 295, 0x303030, 0, "stencil: stripe outside circle masked");
    probe(img, 290, 375, 0x303030, 0, "stencil: stripe right of circle masked");
    const int gr = (int)lrintf(0.299f * 255), gg = (int)lrintf(0.587f * 255);
    probe(img, 400 + 10, 250 + 10, (uint32_t)(gr * 0x010101), 1, "custom MSL pipeline: grayscale red");
    probe(img, 400 + 100, 250 + 100, (uint32_t)(gg * 0x010101), 1, "custom MSL pipeline: grayscale green");
    probe(img, 540 + 10, 250 + 10, 0x00FFFF, 1, "pixel shader replacement: inverted red");
    probe(img, 540 + 10, 330 + 10, 0xFF0000, 0, "after SetPixelShader(NULL): fixed function again");
    gray->Release();
    inv->Release();
    ps->Release();
    rtSurf->Release();
    rtTex->Release();
    bb->Release();
    zs->Release();
    d->Release();
}

// =============================================================================================
// f) TRIANGLEFAN + DrawIndexedPrimitiveUP ring-buffer stress, dynamic VB DISCARD/NOOVERWRITE
// =============================================================================================
static uint32_t rng(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s >> 8;
}

static void testStress() {
    printf("== f) stress: DrawIndexedPrimitiveUP + TRIANGLEFAN UP + dynamic VB (%d frames)\n", g_stressFrames);
    const int W = 1024, H = 768;
    D3D9MDevice* d = createDevice(W, H);
    D3D9MTexture* tex = nullptr;
    d->CreateTexture(16, 16, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr);
    D3DLOCKED_RECT lr;
    tex->LockRect(0, &lr, nullptr, 0);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) ((uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch))[x] = ((x ^ y) & 4) ? 0xFFFFFFFF : 0xFF808080;
    tex->UnlockRect(0);
    const UINT kQuadsPerVB = 1024;
    D3D9MVertexBuffer* dvb = nullptr;
    HRCHECK(d->CreateVertexBuffer(kQuadsPerVB * 4 * sizeof(TLV), D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, kFVF_TLV,
                                  D3DPOOL_DEFAULT, &dvb, nullptr));
    D3D9MIndexBuffer* qib = nullptr;
    HRCHECK(d->CreateIndexBuffer(kQuadsPerVB * 6 * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &qib, nullptr));
    uint16_t* ip;
    qib->Lock(0, 0, (void**)&ip, 0);
    for (UINT q = 0; q < kQuadsPerVB; q++) {
        const uint16_t b = (uint16_t)(q * 4);
        const uint16_t six[6] = {b, (uint16_t)(b + 1), (uint16_t)(b + 2), b, (uint16_t)(b + 2), (uint16_t)(b + 3)};
        memcpy(ip + q * 6, six, sizeof six);
    }
    qib->Unlock();

    const int kIndexedUP = 8000, kFans = 2000, kDynQuads = 4000;
    const uint16_t qidx[6] = {0, 1, 2, 0, 2, 3};
    d->ResetStats();
    double cpu = 0;
    const double t0 = nowSeconds();
    UINT dynPos = 0;
    for (int f = 0; f < g_stressFrames; f++) {
        const double c0 = nowSeconds();
        uint32_t seed = 1234 + (uint32_t)f;
        d->BeginScene();
        d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0);
        d->SetRenderState(D3DRS_LIGHTING, FALSE);
        d->SetRenderState(D3DRS_ZENABLE, FALSE);
        d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        d->SetFVF(kFVF_TLV);
        for (int i = 0; i < kIndexedUP; i++) {
            if (i % 100 == 0) {
                d->SetRenderState(D3DRS_ALPHABLENDENABLE, (i / 100) & 1);
                d->SetTexture(0, ((i / 200) & 1) ? tex : nullptr);
            }
            float x = (float)(rng(seed) % (W - 20)), y = (float)(rng(seed) % (H - 20));
            TLV v[4];
            quadTL(v, x, y, x + 12, y + 12, 0x80000000u | (rng(seed) & 0xFFFFFF));
            d->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST, 0, 4, 2, qidx, D3DFMT_INDEX16, v, sizeof(TLV));
        }
        d->SetTexture(0, nullptr);
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        for (int i = 0; i < kFans; i++) {
            float cx = (float)(rng(seed) % W), cy = (float)(rng(seed) % H);
            D3DCOLOR c = 0xFF000000u | (rng(seed) & 0xFFFFFF);
            TLV fan[8];
            fan[0] = {cx, cy, 0, 1, c, 0, 0};
            for (int k = 0; k < 7; k++) {
                float a = k / 6.0f * 6.2831853f;
                fan[k + 1] = {cx + 8 * cosf(a), cy + 8 * sinf(a), 0, 1, c, 0, 0};
            }
            d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 6, fan, sizeof(TLV));
        }
        // dynamic VB: NOOVERWRITE appends, DISCARD on wrap (classic D3D9 pattern)
        d->SetStreamSource(0, dvb, 0, sizeof(TLV));
        d->SetIndices(qib);
        for (int i = 0; i < kDynQuads; i += 32) {
            const UINT n = 32;
            DWORD flags = D3DLOCK_NOOVERWRITE;
            if (dynPos + n > kQuadsPerVB) { dynPos = 0; flags = D3DLOCK_DISCARD; }
            TLV* v = nullptr;
            dvb->Lock(dynPos * 4 * sizeof(TLV), n * 4 * sizeof(TLV), (void**)&v, flags);
            for (UINT q = 0; q < n; q++) {
                float x = (float)(rng(seed) % (W - 20)), y = (float)(rng(seed) % (H - 20));
                quadTL(v + q * 4, x, y, x + 10, y + 10, 0xFF000000u | (rng(seed) & 0xFFFFFF));
            }
            dvb->Unlock();
            d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, (INT)(dynPos * 4), 0, n * 4, 0, n * 2);
            dynPos += n;
        }
        // deterministic markers from every path (checked on the last frame)
        TLV m[4];
        quadTL(m, 10 - 0.5f, 10 - 0.5f, 40 - 0.5f, 40 - 0.5f, 0xFFFF0000);
        d->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST, 0, 4, 2, qidx, D3DFMT_INDEX16, m, sizeof(TLV));
        quadTL(m, 50 - 0.5f, 10 - 0.5f, 80 - 0.5f, 40 - 0.5f, 0xFF00FF00);
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, m, sizeof(TLV));
        {
            DWORD flags = D3DLOCK_NOOVERWRITE;
            if (dynPos + 1 > kQuadsPerVB) { dynPos = 0; flags = D3DLOCK_DISCARD; }
            TLV* v = nullptr;
            dvb->Lock(dynPos * 4 * sizeof(TLV), 4 * sizeof(TLV), (void**)&v, flags);
            quadTL(v, 90 - 0.5f, 10 - 0.5f, 120 - 0.5f, 40 - 0.5f, 0xFF0000FF);
            dvb->Unlock();
            d->SetStreamSource(0, dvb, 0, sizeof(TLV));
            d->SetIndices(qib);
            d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, (INT)(dynPos * 4), 0, 4, 0, 2);
            dynPos += 1;
        }
        d->EndScene();
        if (f == g_stressFrames - 1) break;   // last frame is presented and captured below
        d->Present(nullptr, nullptr, nullptr, nullptr);
        cpu += nowSeconds() - c0;
    }
    const double c1 = nowSeconds();
    Image img = presentAndCapture(d);   // waits for the GPU
    cpu += nowSeconds() - c1;
    const double total = nowSeconds() - t0;
    D3D9MStats st;
    d->GetStats(&st);
    const int drawsPerFrame = kIndexedUP + kFans + kDynQuads / 32 + 3;
    printf("  %d frames, %d draws/frame (%d DIPUP quads, %d UP fans, %d dynamic-VB batches)\n", g_stressFrames,
           drawsPerFrame, kIndexedUP, kFans, kDynQuads / 32);
    printf("  wall %.3f s -> %.1f FPS, CPU submit %.2f ms/frame (%.0f ns/draw)\n", total, g_stressFrames / total,
           cpu * 1000 / g_stressFrames, cpu * 1e9 / ((double)g_stressFrames * drawsPerFrame));
    printf("  stats: draws=%llu UP=%llu passes=%llu pipelines=%llu (cached %llu) shaders=%llu ring peak=%.2f MB "
           "renames=%llu\n",
           (unsigned long long)st.drawCalls, (unsigned long long)st.drawsUP, (unsigned long long)st.renderPasses,
           (unsigned long long)st.pipelineCompiles, (unsigned long long)st.pipelineCacheSize,
           (unsigned long long)st.shaderCompiles, st.ringBytesPeak / 1048576.0, (unsigned long long)st.bufferRenames);
    savePNG(img, "f_stress.png");
    check(st.drawCalls == (uint64_t)drawsPerFrame * g_stressFrames, "all %d draws issued", drawsPerFrame * g_stressFrames);
    probe(img, 25, 25, 0xFF0000, 0, "marker: DrawIndexedPrimitiveUP");
    probe(img, 65, 25, 0x00FF00, 0, "marker: TRIANGLEFAN DrawPrimitiveUP");
    probe(img, 105, 25, 0x0000FF, 0, "marker: dynamic VB (NOOVERWRITE/DISCARD)");
    check(st.pipelineCompiles < 16, "pipeline cache effective (%llu pipelines built)", (unsigned long long)st.pipelineCompiles);
    // state churn: texture-stage setup + blend + texture changing on every draw (render-style switching)
    {
        const int N = 20000;
        d->BeginScene();
        d->SetFVF(kFVF_TLV);
        const double c0 = nowSeconds();
        for (int i = 0; i < N; i++) {
            const int k = i % 4;
            stage(d, 0, k == 0 ? D3DTOP_MODULATE : k == 1 ? D3DTOP_SELECTARG1 : k == 2 ? D3DTOP_ADD : D3DTOP_MODULATE2X,
                  D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
            d->SetRenderState(D3DRS_ALPHABLENDENABLE, k & 1);
            d->SetTexture(0, (k & 2) ? tex : nullptr);
            TLV v[4];
            quadTL(v, (float)(i % 1000), (float)(i % 700), (float)(i % 1000) + 8, (float)(i % 700) + 8, 0xFFFFFFFF);
            d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(TLV));
        }
        const double c1 = nowSeconds();
        d->EndScene();
        d->Present(nullptr, nullptr, nullptr, nullptr);
        d->Flush(true);
        printf("  state churn: %d draws with stage/blend/texture changes each draw: %.0f ns/draw (CPU)\n", N,
               (c1 - c0) * 1e9 / N);
    }
    dvb->Release();
    qib->Release();
    tex->Release();
    d->Release();
}

// =============================================================================================
// g) texture stage operations / arguments / modifiers, alpha test, texture transforms, texgen,
//    projected coordinates, bump env mapping -- each cell checked against the D3D formula
// =============================================================================================
struct C4 { float r, g, b, a; };
static C4 c4(D3DCOLOR c) { return {((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, (c >> 24) / 255.f}; }
static uint32_t rgbOfC4(C4 c) {
    auto q = [](float v) { return (uint32_t)lrintf(std::min(1.f, std::max(0.f, v)) * 255); };
    return q(c.r) << 16 | q(c.g) << 8 | q(c.b);
}
static C4 opRGB(C4 a, C4 b, const std::function<float(float, float)>& f) { return {f(a.r, b.r), f(a.g, b.g), f(a.b, b.b), 1}; }

struct TLVS {   // XYZRHW | DIFFUSE | SPECULAR | TEX1
    float x, y, z, rhw;
    D3DCOLOR c, s;
    float u, v;
};
struct TLV3 {   // XYZRHW | DIFFUSE | TEX1 | TEXCOORDSIZE3(0)
    float x, y, z, rhw;
    D3DCOLOR c;
    float u, v, w;
};

static D3D9MTexture* solidTex(D3D9MDevice* d, D3DCOLOR c) {
    D3D9MTexture* t = nullptr;
    d->CreateTexture(4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr);
    D3DLOCKED_RECT lr;
    t->LockRect(0, &lr, nullptr, 0);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) ((uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch))[x] = c;
    t->UnlockRect(0);
    return t;
}

static void testOps() {
    printf("== g) texture stage ops/args/modifiers, alpha test, texture transforms, texgen, projection, bump\n");
    const int W = 640, H = 480;
    D3D9MDevice* d = createDevice(W, H);
    const D3DCOLOR T0c = 0x99CC6633, T1c = 0x804080BF, Dc = 0xC0806040, TFc = 0x40FF8000, Sc = 0x00203040, BG = 0xFF101820;
    const C4 T0 = c4(T0c), T1 = c4(T1c), D = c4(Dc), TF = c4(TFc), S = c4(Sc);
    D3D9MTexture* t0 = solidTex(d, T0c);
    D3D9MTexture* t1 = solidTex(d, T1c);
    // left half red, right half blue (8x8), sampled with POINT + CLAMP
    D3D9MTexture* split = nullptr;
    d->CreateTexture(8, 8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &split, nullptr);
    D3DLOCKED_RECT lr;
    split->LockRect(0, &lr, nullptr, 0);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) ((uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch))[x] = x < 4 ? 0xFFFF0000 : 0xFF0000FF;
    split->UnlockRect(0);
    // V8U8 bump map: du = +64/127, dv = 0
    D3D9MTexture* bump = nullptr;
    HRCHECK(d->CreateTexture(4, 4, 1, 0, D3DFMT_V8U8, D3DPOOL_MANAGED, &bump, nullptr));
    bump->LockRect(0, &lr, nullptr, 0);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) { ((int8_t*)lr.pBits)[y * lr.Pitch + 2 * x] = 64; ((int8_t*)lr.pBits)[y * lr.Pitch + 2 * x + 1] = 0; }
    bump->UnlockRect(0);

    auto reset = [&]() {
        for (int s = 0; s < 8; s++) {
            stage(d, s, s == 0 ? D3DTOP_MODULATE : D3DTOP_DISABLE, D3DTA_TEXTURE, D3DTA_CURRENT,
                  s == 0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE, D3DTA_TEXTURE, D3DTA_CURRENT);
            d->SetTextureStageState(s, D3DTSS_COLORARG0, D3DTA_CURRENT);
            d->SetTextureStageState(s, D3DTSS_ALPHAARG0, D3DTA_CURRENT);
            d->SetTextureStageState(s, D3DTSS_RESULTARG, D3DTA_CURRENT);
            d->SetTextureStageState(s, D3DTSS_TEXCOORDINDEX, (DWORD)s);
            d->SetTextureStageState(s, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
            d->SetTexture(s, nullptr);
            filter(d, s, D3DTEXF_POINT);
            d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        }
        d->SetTexture(0, t0);
        d->SetTexture(1, t1);
        d->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
        d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        D3DMATRIX id = identity();
        d->SetTransform(D3DTS_TEXTURE0, &id);
    };
    struct Cell { std::string name; uint32_t expect; int x, y; };
    std::vector<Cell> cells;
    int idx = 0;
    auto cellPos = [&](int i, int* x, int* y) { *x = 12 + (i % 10) * 62; *y = 12 + (i / 10) * 62; };
    auto drawCell = [&](const char* name, uint32_t expect, float u = 0.5f, float v = 0.5f, D3DCOLOR diffuse = Dc) {
        int x, y;
        cellPos(idx++, &x, &y);
        TLVS q[4] = {{x - 0.5f, y - 0.5f, 0, 1, diffuse, Sc, u, v},
                     {x + 50 - 0.5f, y - 0.5f, 0, 1, diffuse, Sc, u, v},
                     {x + 50 - 0.5f, y + 50 - 0.5f, 0, 1, diffuse, Sc, u, v},
                     {x - 0.5f, y + 50 - 0.5f, 0, 1, diffuse, Sc, u, v}};
        d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX1);
        HRCHECK(d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(TLVS)));
        cells.push_back({name, expect, x + 25, y + 25});
    };
    auto colorOp = [&](DWORD s, DWORD op, DWORD a1, DWORD a2) {
        d->SetTextureStageState(s, D3DTSS_COLOROP, op);
        d->SetTextureStageState(s, D3DTSS_COLORARG1, a1);
        d->SetTextureStageState(s, D3DTSS_COLORARG2, a2);
    };

    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET, BG, 1.0f, 0);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_TEXTUREFACTOR, TFc);

    reset(); colorOp(0, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("MODULATE", rgbOfC4(opRGB(T0, D, [](float a, float b) { return a * b; })));
    reset(); colorOp(0, D3DTOP_MODULATE2X, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("MODULATE2X", rgbOfC4(opRGB(T0, D, [](float a, float b) { return 2 * a * b; })));
    reset(); colorOp(0, D3DTOP_MODULATE4X, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("MODULATE4X", rgbOfC4(opRGB(T0, D, [](float a, float b) { return 4 * a * b; })));
    reset(); colorOp(0, D3DTOP_ADD, D3DTA_TEXTURE, D3DTA_TFACTOR);
    drawCell("ADD (saturate) TFACTOR", rgbOfC4(opRGB(T0, TF, [](float a, float b) { return a + b; })));
    reset(); colorOp(0, D3DTOP_ADDSIGNED, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("ADDSIGNED", rgbOfC4(opRGB(T0, D, [](float a, float b) { return a + b - 0.5f; })));
    reset(); colorOp(0, D3DTOP_ADDSIGNED2X, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("ADDSIGNED2X", rgbOfC4(opRGB(T0, D, [](float a, float b) { return 2 * (a + b - 0.5f); })));
    reset(); colorOp(0, D3DTOP_SUBTRACT, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("SUBTRACT", rgbOfC4(opRGB(T0, D, [](float a, float b) { return a - b; })));
    reset(); colorOp(0, D3DTOP_ADDSMOOTH, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("ADDSMOOTH", rgbOfC4(opRGB(T0, D, [](float a, float b) { return a + b - a * b; })));
    reset(); colorOp(0, D3DTOP_BLENDTEXTUREALPHA, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("BLENDTEXTUREALPHA", rgbOfC4(opRGB(T0, D, [&](float a, float b) { return a * T0.a + b * (1 - T0.a); })));
    reset(); colorOp(0, D3DTOP_BLENDDIFFUSEALPHA, D3DTA_TEXTURE, D3DTA_TFACTOR);
    drawCell("BLENDDIFFUSEALPHA", rgbOfC4(opRGB(T0, TF, [&](float a, float b) { return a * D.a + b * (1 - D.a); })));
    reset(); colorOp(0, D3DTOP_BLENDFACTORALPHA, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("BLENDFACTORALPHA", rgbOfC4(opRGB(T0, D, [&](float a, float b) { return a * TF.a + b * (1 - TF.a); })));
    reset(); colorOp(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE); colorOp(1, D3DTOP_BLENDCURRENTALPHA, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); d->SetTextureStageState(1, D3DTSS_ALPHAARG1, D3DTA_CURRENT);
    drawCell("stage1 BLENDCURRENTALPHA", rgbOfC4(opRGB(T1, D, [&](float a, float b) { return a * T0.a + b * (1 - T0.a); })));
    reset(); colorOp(0, D3DTOP_MODULATEALPHA_ADDCOLOR, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("MODULATEALPHA_ADDCOLOR", rgbOfC4(opRGB(T0, D, [&](float a, float b) { return a + T0.a * b; })));
    reset(); colorOp(0, D3DTOP_MODULATEINVALPHA_ADDCOLOR, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("MODULATEINVALPHA_ADDCOLOR", rgbOfC4(opRGB(T0, D, [&](float a, float b) { return a + (1 - T0.a) * b; })));
    reset(); colorOp(0, D3DTOP_DOTPRODUCT3, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    {
        float dp = 4 * ((T0.r - .5f) * (D.r - .5f) + (T0.g - .5f) * (D.g - .5f) + (T0.b - .5f) * (D.b - .5f));
        drawCell("DOTPRODUCT3", rgbOfC4({dp, dp, dp, 1}));
    }
    reset(); colorOp(0, D3DTOP_MODULATE, D3DTA_TEXTURE | D3DTA_COMPLEMENT, D3DTA_DIFFUSE);
    drawCell("COMPLEMENT modifier", rgbOfC4(opRGB(T0, D, [](float a, float b) { return (1 - a) * b; })));
    reset(); colorOp(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE | D3DTA_ALPHAREPLICATE, D3DTA_DIFFUSE);
    drawCell("ALPHAREPLICATE modifier", rgbOfC4({T0.a, T0.a, T0.a, 1}));
    reset(); colorOp(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE); d->SetTextureStageState(0, D3DTSS_RESULTARG, D3DTA_TEMP);
    colorOp(1, D3DTOP_MODULATE, D3DTA_TEMP, D3DTA_TFACTOR); d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(1, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    drawCell("RESULTARG TEMP -> stage1 TEMP*TFACTOR", rgbOfC4(opRGB(T0, TF, [](float a, float b) { return a * b; })));
    reset(); colorOp(0, D3DTOP_LERP, D3DTA_TEXTURE, D3DTA_DIFFUSE); d->SetTextureStageState(0, D3DTSS_COLORARG0, D3DTA_TFACTOR);
    drawCell("LERP (arg0 TFACTOR)", rgbOfC4({TF.r * T0.r + (1 - TF.r) * D.r, TF.g * T0.g + (1 - TF.g) * D.g, TF.b * T0.b + (1 - TF.b) * D.b, 1}));
    reset(); colorOp(0, D3DTOP_MULTIPLYADD, D3DTA_TEXTURE, D3DTA_TFACTOR); d->SetTextureStageState(0, D3DTSS_COLORARG0, D3DTA_DIFFUSE);
    drawCell("MULTIPLYADD", rgbOfC4({D.r + T0.r * TF.r, D.g + T0.g * TF.g, D.b + T0.b * TF.b, 1}));
    reset(); colorOp(0, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE); d->SetRenderState(D3DRS_SPECULARENABLE, TRUE);
    drawCell("SPECULARENABLE adds vertex specular", rgbOfC4({T0.r * D.r + S.r, T0.g * D.g + S.g, T0.b * D.b + S.b, 1}));
    reset(); colorOp(0, D3DTOP_SELECTARG1, D3DTA_SPECULAR, D3DTA_DIFFUSE);
    drawCell("D3DTA_SPECULAR arg", rgbOfC4(S));
    reset(); colorOp(0, D3DTOP_SELECTARG1, D3DTA_CONSTANT, D3DTA_DIFFUSE); d->SetTextureStageState(0, D3DTSS_CONSTANT, 0xFF336699);
    drawCell("D3DTA_CONSTANT (per-stage)", 0x336699);
    reset(); colorOp(0, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE); colorOp(1, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_CURRENT);
    drawCell("2 stages: T0*D*T1", rgbOfC4({T0.r * D.r * T1.r, T0.g * D.g * T1.g, T0.b * D.b * T1.b, 1}));
    // texture transform: 2D coords are padded as (u, v, 1, 0) -> translation lives in row 3
    reset(); d->SetTexture(0, split); colorOp(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    drawCell("no transform: u=0.2 -> red", 0xFF0000, 0.2f, 0.5f);
    reset(); d->SetTexture(0, split); colorOp(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    {
        D3DMATRIX m = identity();
        m._31 = 0.5f;   // u += 0.5
        d->SetTransform(D3DTS_TEXTURE0, &m);
        d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
    }
    drawCell("XYZRHW ignores the texture matrix (like D3D9/wined3d): red", 0xFF0000, 0.2f, 0.5f);
    {   // same matrix on transformed (XYZ) geometry: identity world/view/proj, NDC positions
        int x, y;
        cellPos(idx++, &x, &y);
        D3DMATRIX id = identity();
        d->SetTransform(D3DTS_WORLD, &id);
        d->SetTransform(D3DTS_VIEW, &id);
        d->SetTransform(D3DTS_PROJECTION, &id);
        struct V3T { float x, y, z; D3DCOLOR c; float u, v; };
        auto nx = [&](float px) { return px / W * 2 - 1; };
        auto ny = [&](float py) { return 1 - py / H * 2; };
        V3T q[4] = {{nx(x), ny(y), 0.5f, Dc, 0.2f, 0.5f}, {nx(x + 50), ny(y), 0.5f, Dc, 0.2f, 0.5f},
                    {nx(x + 50), ny(y + 50), 0.5f, Dc, 0.2f, 0.5f}, {nx(x), ny(y + 50), 0.5f, Dc, 0.2f, 0.5f}};
        d->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        HRCHECK(d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(V3T)));
        cells.push_back({"TEXTURE0 matrix (COUNT2, row-3 translation): u 0.2->0.7 blue", 0x0000FF, x + 25, y + 25});
    }
    // bump env map: stage0 V8U8 perturbs stage1 coordinates
    reset(); d->SetTexture(0, bump); d->SetTexture(1, split);
    colorOp(0, D3DTOP_BUMPENVMAP, D3DTA_TEXTURE, D3DTA_CURRENT);
    {
        float one = 1.0f, zero = 0.0f;
        d->SetTextureStageState(0, D3DTSS_BUMPENVMAT00, *(DWORD*)&one);
        d->SetTextureStageState(0, D3DTSS_BUMPENVMAT01, *(DWORD*)&zero);
        d->SetTextureStageState(0, D3DTSS_BUMPENVMAT10, *(DWORD*)&zero);
        d->SetTextureStageState(0, D3DTSS_BUMPENVMAT11, *(DWORD*)&zero);
    }
    colorOp(1, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_CURRENT);
    d->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 0);
    drawCell("BUMPENVMAP (V8U8 du=+0.5): stage1 u 0.2->0.7 blue", 0x0000FF, 0.2f, 0.5f);
    // alpha test: ref 0x80, GREATER
    reset(); colorOp(0, D3DTOP_SELECTARG1, D3DTA_DIFFUSE, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE); d->SetRenderState(D3DRS_ALPHAREF, 0x80); d->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
    drawCell("alpha test GREATER 0x80: alpha 0x80 rejected", BG & 0xFFFFFF, 0.5f, 0.5f, 0x80FFFFFF);
    drawCell("alpha test GREATER 0x80: alpha 0x81 passes", 0xFFFFFF, 0.5f, 0.5f, 0x81FFFFFF);
    d->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_EQUAL);
    drawCell("alpha test EQUAL 0x80", 0xFFFFFF, 0.5f, 0.5f, 0x80FFFFFF);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    // projected texture coordinates (COUNT3 | PROJECTED): (1.4, 1.0, 2) / 2 = (0.7, 0.5)
    reset(); d->SetTexture(0, split); colorOp(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED);
    {
        int x, y;
        cellPos(idx++, &x, &y);
        TLV3 q[4] = {{x - 0.5f, y - 0.5f, 0, 1, Dc, 1.4f, 1.0f, 2.0f}, {x + 50 - 0.5f, y - 0.5f, 0, 1, Dc, 1.4f, 1.0f, 2.0f},
                     {x + 50 - 0.5f, y + 50 - 0.5f, 0, 1, Dc, 1.4f, 1.0f, 2.0f}, {x - 0.5f, y + 50 - 0.5f, 0, 1, Dc, 1.4f, 1.0f, 2.0f}};
        d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0));
        HRCHECK(d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(TLV3)));
        cells.push_back({"PROJECTED (COUNT3): (1.4,1,2)/2 -> blue", 0x0000FF, x + 25, y + 25});
    }
    // texgen: CAMERASPACEPOSITION + texture matrix u = x_view * 0.25 + 0.5 on a 3D quad
    reset(); d->SetTexture(0, split); colorOp(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
    D3DMATRIX tm = identity();
    tm._11 = 0.25f; tm._22 = 0.0f; tm._41 = 0.5f; tm._42 = 0.5f;
    d->SetTransform(D3DTS_TEXTURE0, &tm);
    const D3DMATRIX view = identity();
    const D3DMATRIX proj = perspectiveFovLH(0.9f, (float)W / H, 0.5f, 50.0f);
    const D3DMATRIX world = translation(0, -1.4f, 5);
    d->SetTransform(D3DTS_WORLD, &world);
    d->SetTransform(D3DTS_VIEW, &view);
    d->SetTransform(D3DTS_PROJECTION, &proj);
    struct V3 { float x, y, z; D3DCOLOR c; };
    V3 quad3d[4] = {{-1.5f, 0.5f, 0, Dc}, {1.5f, 0.5f, 0, Dc}, {1.5f, -0.5f, 0, Dc}, {-1.5f, -0.5f, 0, Dc}};
    d->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
    HRCHECK(d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, quad3d, sizeof(V3)));
    d->EndScene();
    Image img = presentAndCapture(d);
    savePNG(img, "g_texture_ops.png");
    for (const Cell& c : cells) probe(img, c.x, c.y, c.expect, 2, c.name.c_str());
    auto scr = [&](D3DVECTOR p, int* x, int* y) {
        D3DVECTOR s = transformCoord(p, mul(mul(world, view), proj));
        *x = (int)((s.x * 0.5f + 0.5f) * W);
        *y = (int)((-s.y * 0.5f + 0.5f) * H);
    };
    int x, y;
    scr({-1.0f, 0, 0}, &x, &y);
    probe(img, x, y, 0xFF0000, 0, "texgen CAMERASPACEPOSITION x_view=-1 -> u=0.25 red");
    scr({1.0f, 0, 0}, &x, &y);
    probe(img, x, y, 0x0000FF, 0, "texgen CAMERASPACEPOSITION x_view=+1 -> u=0.75 blue");
    HRCHECK(d->SaveShaderKeys((g_outDir + "/shader_keys.bin").c_str()));
    D3D9MStats st;
    d->GetStats(&st);
    printf("  runtime compilation: %llu MSL functions in %.1f ms (%.2f ms each), %llu pipelines in %.1f ms\n",
           (unsigned long long)st.shaderCompiles, st.shaderCompileSeconds * 1000,
           st.shaderCompiles ? st.shaderCompileSeconds * 1000 / st.shaderCompiles : 0.0,
           (unsigned long long)st.pipelineCompiles, st.pipelineCompileSeconds * 1000);
    t0->Release();
    t1->Release();
    split->Release();
    bump->Release();
    d->Release();
}

// =============================================================================================
// h) D3DX math subset (CPU)
// =============================================================================================
static void testD3DX() {
    printf("== h) d3d9m_d3dx.h math subset\n");
    auto near = [](const D3DMATRIX& a, const D3DMATRIX& b, float eps) {
        for (int i = 0; i < 16; i++)
            if (fabsf((&a._11)[i] - (&b._11)[i]) > eps) return false;
        return true;
    };
    D3DXMATRIX p, v, w, r, inv, id;
    D3DXMatrixPerspectiveFovLH(&p, 1.0f, 1.333f, 0.5f, 100.0f);
    check(near(p, perspectiveFovLH(1.0f, 1.333f, 0.5f, 100.0f), 1e-6f), "D3DXMatrixPerspectiveFovLH");
    D3DXVECTOR3 eye(1, 2, -3), at(0, 0, 5), up(0, 1, 0);
    D3DXMatrixLookAtLH(&v, &eye, &at, &up);
    check(near(v, lookAtLH({1, 2, -3}, {0, 0, 5}, {0, 1, 0}), 1e-6f), "D3DXMatrixLookAtLH");
    D3DXMatrixRotationY(&w, 0.7f);
    D3DXMATRIX tr;
    D3DXMatrixTranslation(&tr, 3, -1, 2);
    D3DXMatrixMultiply(&w, &w, &tr);
    check(near(w, mul(rotationY(0.7f), translation(3, -1, 2)), 1e-6f), "D3DXMatrixMultiply (aliased output)");
    D3DXMATRIX wvp = w * v * p;
    float det = 0;
    check(D3DXMatrixInverse(&inv, &det, &wvp) != nullptr && det != 0, "D3DXMatrixInverse non-singular");
    D3DXMatrixMultiply(&r, &wvp, &inv);
    check(near(r, *D3DXMatrixIdentity(&id), 1e-4f), "M * inverse(M) = I");
    D3DXMATRIX t1, t2;
    D3DXMatrixTranspose(&t1, &wvp);
    D3DXMatrixTranspose(&t2, &t1);
    check(t2 == wvp, "transpose twice");
    D3DVIEWPORT9 vp = {0, 0, 640, 480, 0, 1};
    D3DXVECTOR3 pt(0.3f, 0.2f, 1.0f), sp;
    D3DXVec3Project(&sp, &pt, &vp, &p, &v, &w);
    D3DVECTOR c = transformCoord({0.3f, 0.2f, 1.0f}, mul(mul(w, v), p));
    check(fabsf(sp.x - (c.x + 1) * 320) < 1e-3f && fabsf(sp.y - (1 - c.y) * 240) < 1e-3f, "D3DXVec3Project");
    const D3DVERTEXELEMENT9 decl[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
                                      {0, 12, D3DDECLTYPE_D3DCOLOR, 0, D3DDECLUSAGE_COLOR, 0},
                                      {0, 16, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0}, D3DDECL_END()};
    check(D3DXGetDeclVertexSize(decl, 0) == 24, "D3DXGetDeclVertexSize = %u", D3DXGetDeclVertexSize(decl, 0));
}

// =============================================================================================
// k) XYZRHW z against the viewport depth range
// =============================================================================================
// D3D9 does not clip pre-transformed vertices against the viewport's MinZ/MaxZ: a z in [0,1] is
// drawn whatever the depth range is. The engine leaves MinZ = 0.1 behind after its "really close"
// (view model) pass, and the character creation screen's z = 0 edit text and caret were clipped
// by Metal until ffgen.cpp clamped the NDC z (the nickname box looked as if it ignored typing).
static void testRhwDepthRange() {
    printf("== k) XYZRHW z in [0,1] under a viewport depth range MinZ 0.1 .. MaxZ 1\n");
    const int W = 64, H = 64;
    D3D9MDevice* d = createDevice(W, H);
    const D3DCOLOR bg = 0xFF203040;
    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, bg, 1.0f, 0);
    D3DVIEWPORT9 vp = {0, 0, (DWORD)W, (DWORD)H, 0.1f, 1.0f};
    d->SetViewport(&vp);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    d->SetTexture(0, nullptr);
    stage(d, 0, D3DTOP_SELECTARG2, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG2, D3DTA_TEXTURE, D3DTA_DIFFUSE);
    // four 16-pixel columns: z 0, 0.05 (both below MinZ), 0.5 (inside), 1.5 (outside [0,1])
    drawQuad2D(d, 0 - 0.5f, 0 - 0.5f, 16 - 0.5f, H - 0.5f, 0xFFFF0000, 0.0f);
    drawQuad2D(d, 16 - 0.5f, 0 - 0.5f, 32 - 0.5f, H - 0.5f, 0xFF00FF00, 0.05f);
    drawQuad2D(d, 32 - 0.5f, 0 - 0.5f, 48 - 0.5f, H - 0.5f, 0xFF0000FF, 0.5f);
    drawQuad2D(d, 48 - 0.5f, 0 - 0.5f, 64 - 0.5f, H - 0.5f, 0xFFFFFFFF, 1.5f);
    // the same z = 0 quad with depth test LESSEQUAL against the cleared 1.0: drawn (z clamps to MinZ)
    d->SetRenderState(D3DRS_ZENABLE, TRUE);
    d->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    drawQuad2D(d, 0 - 0.5f, 48 - 0.5f, 16 - 0.5f, 64 - 0.5f, 0xFFFFFF00, 0.0f);
    d->EndScene();
    Image img = presentAndCapture(d);
    savePNG(img, "k_rhw_depth_range.png");
    probe(img, 8, 24, 0xFF0000, 2, "z 0 (below MinZ 0.1) is drawn, not depth-clipped");
    probe(img, 24, 24, 0x00FF00, 2, "z 0.05 (below MinZ 0.1) is drawn");
    probe(img, 40, 24, 0x0000FF, 2, "z 0.5 (inside the range) is drawn");
    probe(img, 56, 24, 0x203040, 2, "z 1.5 (outside [0,1]) stays clipped");
    probe(img, 8, 56, 0xFFFF00, 2, "z 0 with ZENABLE + LESSEQUAL passes against the cleared depth 1.0");
    d->Release();
}

// =============================================================================================
// i) IDirect3D9 (adapter/format queries + CreateDevice, as d3d_shell.cpp does it)
// =============================================================================================
static void testDirect3D() {
    printf("== i) IDirect3D9 subset (Direct3DCreate9, Check*, EnumAdapterModes, CreateDevice)\n");
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    check(d3d && d3d->GetAdapterCount() == 1, "Direct3DCreate9 + GetAdapterCount");
    D3DADAPTER_IDENTIFIER9 id;
    check(SUCCEEDED(d3d->GetAdapterIdentifier(0, 0, &id)), "GetAdapterIdentifier: %s", id.Description);
    const UINT nm = d3d->GetAdapterModeCount(0, D3DFMT_X8R8G8B8);
    D3DDISPLAYMODE dm = {};
    check(nm > 0 && SUCCEEDED(d3d->EnumAdapterModes(0, D3DFMT_X8R8G8B8, nm - 1, &dm)), "%u display modes, last %ux%u", nm, dm.Width, dm.Height);
    check(d3d->CheckDeviceType(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DFMT_X8R8G8B8, TRUE) == D3D_OK, "CheckDeviceType HAL X8R8G8B8");
    check(d3d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, 0, D3DRTYPE_TEXTURE, D3DFMT_DXT5) == D3D_OK, "DXT5 texture supported");
    check(d3d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, D3DFMT_A8R8G8B8) == D3D_OK, "A8R8G8B8 render target supported");
    check(d3d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, D3DFMT_D24S8) == D3D_OK, "D24S8 depth supported");
    check(d3d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, 0, D3DRTYPE_TEXTURE, D3DFMT_P8) != D3D_OK, "P8 reported unsupported");
    check(d3d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, 0, D3DRTYPE_TEXTURE, D3DFMT_W11V11U10) != D3D_OK, "W11V11U10 reported unsupported");
    D3DPRESENT_PARAMETERS pp = {};
    pp.BackBufferWidth = 320;
    pp.BackBufferHeight = 240;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.Windowed = TRUE;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    IDirect3DDevice9* dev = nullptr;
    HRCHECK(d3d->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev));
    check(dev && pp.BackBufferFormat == D3DFMT_X8R8G8B8, "CreateDevice (offscreen) fills BackBufferFormat");
    if (dev) {
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF336699, 1.0f, 0);
        Image img = presentAndCapture(dev);
        probe(img, 160, 120, 0x336699, 0, "device from IDirect3D9::CreateDevice presents");
        IDirect3D9* d2 = nullptr;
        check(SUCCEEDED(dev->GetDirect3D(&d2)) && d2, "IDirect3DDevice9::GetDirect3D");
        if (d2) d2->Release();
        dev->Release();
    }
    // CAMetalLayer present path (layer not attached to a window: drawables still work headless)
    CAMetalLayer* layer = [CAMetalLayer layer];
    layer.drawableSize = CGSizeMake(400, 300);   // differs from the back buffer: scaled gamma pass
    D3D9MSetPresentationLayer((__bridge void*)layer);
    IDirect3DDevice9* ldev = nullptr;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    HRCHECK(d3d->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, 0, &pp, &ldev));
    if (ldev) {
        bool ok = true;
        for (int i = 0; i < 5; i++) {
            ldev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000 | (uint32_t)(i * 40), 1.0f, 0);
            ok &= SUCCEEDED(ldev->Present(nullptr, nullptr, nullptr, nullptr));
        }
        ldev->Flush(true);
        check(ok && layer.device != nil, "Present to a CAMetalLayer (5 frames, scaled 320x240 -> 400x300)");
        ldev->Release();
    }
    D3D9MSetPresentationLayer(nullptr);
    d3d->Release();
}

// =============================================================================================
// j) shader key precompilation (run after "ops", which records the keys)
// =============================================================================================
static void testPrecompile() {
    printf("== j) parallel precompilation of recorded fixed-function shader keys\n");
    D3D9MDevice* d = createDevice(64, 64);
    const double t0 = nowSeconds();
    const int n = d->PrecompileShaderKeys((g_outDir + "/shader_keys.bin").c_str());
    const double dt = nowSeconds() - t0;
    check(n > 0, "precompiled %d functions from shader_keys.bin in %.1f ms (%.2f ms/function wall)", n, dt * 1000,
          n ? dt * 1000 / n : 0.0);
    // A draw whose keys are in the file must not compile anything.
    D3D9MStats before, after;
    d->GetStats(&before);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    D3D9MTexture* t = solidTex(d, 0xFF808080);
    d->SetTexture(0, t);
    filter(d, 0, D3DTEXF_POINT);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    stage(d, 0, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_CURRENT);
    TLVS q[4] = {{0, 0, 0, 1, 0xFFFFFFFF, 0, 0.5f, 0.5f}, {32, 0, 0, 1, 0xFFFFFFFF, 0, 0.5f, 0.5f},
                 {32, 32, 0, 1, 0xFFFFFFFF, 0, 0.5f, 0.5f}, {0, 32, 0, 1, 0xFFFFFFFF, 0, 0.5f, 0.5f}};
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX1);
    d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, q, sizeof(TLVS));
    d->Present(nullptr, nullptr, nullptr, nullptr);
    d->GetStats(&after);
    check(after.shaderCompiles == before.shaderCompiles && after.ffShaderCompiles == before.ffShaderCompiles,
          "draw after precompile compiled %llu new functions (%llu fixed-function)",
          (unsigned long long)(after.shaderCompiles - before.shaderCompiles),
          (unsigned long long)(after.ffShaderCompiles - before.ffShaderCompiles));
    check(before.precompiledShaders == (uint64_t)n && before.ffShaderCompiles == 0,
          "stats: %llu precompiled, %llu fixed-function compiled on demand before the draw",
          (unsigned long long)before.precompiledShaders, (unsigned long long)before.ffShaderCompiles);
    t->Release();
    d->Release();

    // Dynamic lights (muzzle flashes, explosions) come and go between the draws of a model: the
    // lights are uniforms, so every mix of them uses one vertex function and one pipeline. The
    // pipelines a device built are saved with the keys; the next device builds them in the background
    // and its draws take them from there instead of building them in the frame.
    std::vector<NV> sv;
    std::vector<uint16_t> six;
    makeSphere(12, 8, sv, six);
    D3DLIGHT9 lt[3] = {};
    lt[0].Type = D3DLIGHT_POINT;
    lt[0].Diffuse = {1, 0.5f, 0.2f, 1};
    lt[0].Position = {0, 0, -3};
    lt[0].Range = 10;
    lt[0].Attenuation0 = 1;
    lt[1].Type = D3DLIGHT_DIRECTIONAL;
    lt[1].Diffuse = {0.3f, 0.3f, 0.3f, 1};
    lt[1].Direction = {0, 0, 1};
    lt[2].Type = D3DLIGHT_SPOT;
    lt[2].Diffuse = {0, 1, 0, 1};
    lt[2].Position = {0, 2, -2};
    lt[2].Direction = {0, -0.7f, 0.7f};
    lt[2].Range = 10;
    lt[2].Attenuation0 = 1;
    lt[2].Theta = 0.4f;
    lt[2].Phi = 0.8f;
    lt[2].Falloff = 1;
    // draws the sphere with the lights of each mask (bit i: light i on); returns the stats delta
    auto litDraws = [&](D3D9MDevice* dv, const std::vector<unsigned>& masks, D3D9MStats* delta, std::vector<Image>* images) {
        D3D9MStats s0, s1;
        dv->GetStats(&s0);
        const D3DMATRIX view = lookAtLH({0, 0, -5}, {0, 0, 0}, {0, 1, 0});
        const D3DMATRIX proj = perspectiveFovLH(0.9f, 1.0f, 0.5f, 50.0f);
        const D3DMATRIX w = translation(0, 0, 0);
        D3DMATERIAL9 mat = {};
        mat.Diffuse = mat.Ambient = {1, 1, 1, 1};
        dv->BeginScene();
        dv->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0);
        dv->SetTransform(D3DTS_VIEW, &view);
        dv->SetTransform(D3DTS_PROJECTION, &proj);
        dv->SetTransform(D3DTS_WORLD, &w);
        dv->SetRenderState(D3DRS_LIGHTING, TRUE);
        dv->SetRenderState(D3DRS_ZENABLE, TRUE);
        dv->SetMaterial(&mat);
        dv->SetFVF(D3DFVF_XYZ | D3DFVF_NORMAL);
        for (int i = 0; i < 3; i++) dv->SetLight(i, &lt[i]);
        for (unsigned m : masks) {
            dv->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0);
            for (int i = 0; i < 3; i++) dv->LightEnable(i, (m >> i) & 1);
            dv->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST, 0, (UINT)sv.size(), (UINT)six.size() / 3, six.data(), D3DFMT_INDEX16,
                                       sv.data(), sizeof(NV));
            dv->EndScene();
            images->push_back(presentAndCapture(dv));
            dv->BeginScene();
        }
        dv->EndScene();
        dv->Present(nullptr, nullptr, nullptr, nullptr);
        dv->Flush(true);
        dv->GetStats(&s1);
        delta->pipelineCompiles = s1.pipelineCompiles - s0.pipelineCompiles;
        delta->ffShaderCompiles = s1.ffShaderCompiles - s0.ffShaderCompiles;
        delta->prewarmHits = s1.prewarmHits - s0.prewarmHits;
    };
    const std::vector<unsigned> masks = {1, 3, 7, 6, 4, 2, 5, 0};
    const std::string keys = g_outDir + "/prewarm_keys.bin";
    D3D9MDevice* a = createDevice(64, 64, true);
    D3D9MStats da = {};
    std::vector<Image> coldImages, warmImages;
    litDraws(a, masks, &da, &coldImages);
    check(coldImages[0].bgra != coldImages.back().bgra && coldImages[2].bgra != coldImages.back().bgra,
          "dynamic lights change the rendered pixels; disabling all lights removes their contribution");
    check(da.ffShaderCompiles <= 2 && da.pipelineCompiles <= 1,
          "8 mixes of point / directional / spot lights on one model: %llu functions, %llu pipeline built",
          (unsigned long long)da.ffShaderCompiles, (unsigned long long)da.pipelineCompiles);
    HRCHECK(a->SaveShaderKeys(keys.c_str()));
    a->Release();
    D3D9MDevice* b = createDevice(64, 64, true);
    b->PrecompileShaderKeys(keys.c_str());
    bool running = true;
    int built = 0;
    for (int i = 0; i < 1000 && running; i++) {
        built = b->PrewarmedPipelines(&running);
        if (running) usleep(10000);
    }
    check(!running && built >= 1, "next device: %d pipeline(s) of the saved set built in the background", built);
    D3D9MStats db = {};
    litDraws(b, masks, &db, &warmImages);
    bool samePixels = coldImages.size() == warmImages.size();
    for (size_t i = 0; samePixels && i < coldImages.size(); ++i)
        samePixels = coldImages[i].bgra == warmImages[i].bgra;
    check(samePixels, "prewarmed pipelines preserve every pixel for all eight dynamic-light combinations");
    check(db.pipelineCompiles == 0 && db.ffShaderCompiles == 0 && db.prewarmHits >= 1,
          "its draws built %llu pipelines, compiled %llu functions, took %llu prewarmed pipeline(s)",
          (unsigned long long)db.pipelineCompiles, (unsigned long long)db.ffShaderCompiles,
          (unsigned long long)db.prewarmHits);
    b->Release();
}

void testEffects();   // test_fx.mm
void testPSH();
void testEffectPrewarm();   // test_fx.mm
void testD3DXTex();
void testReview();   // test_review.mm

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    std::string only;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--out" && i + 1 < argc) g_outDir = argv[++i];
        else if (a == "--only" && i + 1 < argc) only = argv[++i];
        else if (a == "--frames" && i + 1 < argc) g_stressFrames = atoi(argv[++i]);
        else if (a == "--dump-shaders") g_dumpShaders = true;
    }
    std::string mk = "mkdir -p '" + g_outDir + "'";
    if (system(mk.c_str()) != 0) return 1;
    struct { const char* name; void (*fn)(); } tests[] = {
        {"ui", testUI}, {"lightmap", testLightmapFog}, {"lighting", testLighting},
        {"blend", testVertexBlend}, {"rtt", testRTT}, {"ops", testOps}, {"d3dx", testD3DX}, {"d3d9", testDirect3D}, {"precompile", testPrecompile}, {"rhwz", testRhwDepthRange}, {"stress", testStress},
        {"fx", testEffects}, {"fxprewarm", testEffectPrewarm}, {"psh", testPSH}, {"d3dxtex", testD3DXTex}, {"review", testReview},
    };
    // each test runs in an autorelease pool, like a frame of the game's main loop (R4: a thread that
    // calls the device provides the pool; d3d9metal's own GCD workers drain their own, so with
    // OBJC_DEBUG_MISSING_POOLS=YES only the framework threads behind the CAMetalLayer test report)
    for (auto& tc : tests)
        if (only.empty() || only == tc.name) {
            @autoreleasepool { tc.fn(); }
        }
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
