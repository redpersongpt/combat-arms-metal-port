// test_review.mm - tests of the renderer review fixes (PLAN_1TO1.md section 3):
//   R1  depth-stencil formats offered like D3D9 hardware + defined contents of new DS surfaces
//   R14 position invariance between fixed-function vertex variants (D3DCMP_EQUAL passes)
//   R2  D3DSAMP_MIPMAPLODBIAS
//   R16 D3DCREATE_MULTITHREADED: concurrent resource creation/locking and drawing
//   R18 IDirect3D9 answers for the reference device type like D3D9 (render_a BuildDeviceList)
#include <atomic>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "d3d9m_d3dx.h"
#include "testutil.h"

using namespace t;

namespace {

struct TLV {   // XYZRHW | DIFFUSE | TEX1
    float x, y, z, rhw;
    D3DCOLOR c;
    float u, v;
};
const DWORD kFVF_TLV = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

void quad(D3D9MDevice* d, float x0, float y0, float x1, float y1, D3DCOLOR c, float z = 0.5f) {
    TLV v[4] = {{x0, y0, z, 1, c, 0, 0}, {x1, y0, z, 1, c, 1, 0}, {x1, y1, z, 1, c, 1, 1}, {x0, y1, z, 1, c, 0, 1}};
    d->SetFVF(kFVF_TLV);
    d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(TLV));
}

void selectDiffuse(D3D9MDevice* d) {
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
}

int countRGB(const Image& img, uint32_t rgb, int tol) {
    int n = 0;
    for (int y = 0; y < img.h; y++)
        for (int x = 0; x < img.w; x++)
            if (colorNear(img.argb(x, y), rgb, tol)) n++;
    return n;
}

Image backBuffer(D3D9MDevice* d) {
    D3D9MSurface* bb = nullptr;
    d->GetRenderTarget(0, &bb);
    Image img = readSurface(d, bb);
    bb->Release();
    return img;
}

// ---------------------------------------------------------------------------------------------
// R1 + R18: IDirect3D9 queries
// ---------------------------------------------------------------------------------------------
void testCaps() {
    printf("== R1/R18) IDirect3D9 depth formats and device types\n");
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    const D3DFORMAT A = D3DFMT_X8R8G8B8;
    struct { D3DFORMAT f; bool offered; const char* name; } ds[] = {
        {D3DFMT_D32, false, "D32"},     {D3DFMT_D24X4S4, false, "D24X4S4"}, {D3DFMT_D15S1, false, "D15S1"},
        {D3DFMT_D24S8, true, "D24S8"},  {D3DFMT_D24X8, true, "D24X8"},      {D3DFMT_D16, true, "D16"},
    };
    for (auto& e : ds) {
        const bool fmt = d3d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, A, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, e.f) == D3D_OK;
        const bool match = d3d->CheckDepthStencilMatch(0, D3DDEVTYPE_HAL, A, A, e.f) == D3D_OK;
        check(fmt == e.offered && match == e.offered, "%s depth-stencil %s (CheckDeviceFormat %d, CheckDepthStencilMatch %d)",
              e.name, e.offered ? "offered" : "not offered (falls back like D3D9 hardware)", fmt, match);
    }
    check(d3d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, A, 0, D3DRTYPE_TEXTURE, D3DFMT_R8G8B8) != D3D_OK,
          "R8G8B8 textures not offered (render_a FORMAT_LIGHTMAP falls back to X8R8G8B8)");
    // R18: render_a BuildDeviceList checks every display format for HAL and REF
    bool ref = d3d->CheckDeviceType(0, D3DDEVTYPE_REF, A, A, FALSE) == D3D_OK &&
               d3d->CheckDeviceType(0, D3DDEVTYPE_REF, A, A, TRUE) == D3D_OK;
    D3DCAPS9 caps = {};
    ref = ref && d3d->GetDeviceCaps(0, D3DDEVTYPE_REF, &caps) == D3D_OK && caps.DeviceType == D3DDEVTYPE_REF;
    ref = ref && d3d->CheckDeviceFormat(0, D3DDEVTYPE_REF, A, 0, D3DRTYPE_TEXTURE, D3DFMT_DXT1) == D3D_OK;
    check(ref, "D3DDEVTYPE_REF: CheckDeviceType (windowed + full screen), GetDeviceCaps, CheckDeviceFormat answer like the HAL");
    check(d3d->CheckDeviceType(0, D3DDEVTYPE_SW, A, A, FALSE) != D3D_OK && d3d->GetDeviceCaps(0, D3DDEVTYPE_SW, &caps) != D3D_OK,
          "D3DDEVTYPE_SW not offered (no RegisterSoftwareDevice)");
    D3DPRESENT_PARAMETERS pp = {};
    pp.BackBufferWidth = 64;
    pp.BackBufferHeight = 64;
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    IDirect3DDevice9* dev = nullptr;
    check(d3d->CreateDevice(0, D3DDEVTYPE_REF, nullptr, 0, &pp, &dev) == D3DERR_NOTAVAILABLE && !dev,
          "CreateDevice(D3DDEVTYPE_REF) -> D3DERR_NOTAVAILABLE (no d3dref9.dll on a player's machine)");
    d3d->Release();
}

// ---------------------------------------------------------------------------------------------
// R1: a new depth-stencil surface starts at depth 1.0 / stencil 0; the stencil is cleared with Z
// ---------------------------------------------------------------------------------------------
void testDepthStencilInit() {
    printf("== R1) new depth-stencil surfaces: defined contents, stencil cleared with Z\n");
    const int W = 128, H = 96;
    D3D9MDevice* d = createDevice(W, H, false);
    D3D9MSurface* ds = nullptr;
    HRCHECK(d->CreateDepthStencilSurface(W, H, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &ds, nullptr));
    d->SetDepthStencilSurface(ds);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    selectDiffuse(d);
    d->SetRenderState(D3DRS_ZENABLE, TRUE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESS);
    d->SetRenderState(D3DRS_STENCILENABLE, TRUE);
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    d->SetRenderState(D3DRS_STENCILMASK, 0xFF);
    d->SetRenderState(D3DRS_STENCILWRITEMASK, 0xFF);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);

    // frame 1, no depth/stencil Clear yet: z 0.99 < 1.0 passes, stencil EQUAL 0 passes, EQUAL 1 fails
    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    d->SetRenderState(D3DRS_STENCILREF, 0);
    quad(d, -0.5f, -0.5f, W / 2 - 0.5f, H - 0.5f, 0xFF00FF00, 0.99f);
    d->SetRenderState(D3DRS_STENCILREF, 1);
    quad(d, W / 2 - 0.5f, -0.5f, W - 0.5f, H - 0.5f, 0xFFFF0000, 0.99f);
    d->EndScene();
    Image f1 = backBuffer(d);
    const int green1 = countRGB(f1, 0x00FF00, 0), red1 = countRGB(f1, 0xFF0000, 0);
    check(green1 == W / 2 * H && red1 == 0,
          "frame 1 (fresh D24S8, never cleared): depth 1.0 + stencil 0 -> EQUAL 0 drew %d/%d pixels, EQUAL 1 drew %d", green1,
          W / 2 * H, red1);
    // write stencil 1 everywhere
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
    d->SetRenderState(D3DRS_STENCILREF, 1);
    quad(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f, 0xFF0000FF, 0.5f);
    d->Present(nullptr, nullptr, nullptr, nullptr);

    // frame 2: render_a clears Z and stencil together (m_bHasStencilBuffer); EQUAL 1 -> 0 pixels
    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0xFF000000, 1.0f, 0);
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
    d->SetRenderState(D3DRS_STENCILREF, 1);
    quad(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f, 0xFFFF0000, 0.5f);
    d->EndScene();
    Image f2 = backBuffer(d);
    check(countRGB(f2, 0xFF0000, 0) == 0, "frame 2 after Clear(ZBUFFER|STENCIL): STENCILFUNC EQUAL 1 drew %d pixels",
          countRGB(f2, 0xFF0000, 0));
    d->Present(nullptr, nullptr, nullptr, nullptr);
    d->SetDepthStencilSurface(nullptr);
    ds->Release();
    d->Release();
}

// ---------------------------------------------------------------------------------------------
// R14: one mesh, a base pass and two other fixed-function vertex variants with ZFUNC EQUAL
// ---------------------------------------------------------------------------------------------
struct MeshV {   // XYZ | NORMAL | DIFFUSE | TEX1
    float x, y, z, nx, ny, nz;
    D3DCOLOR c;
    float u, v;
};

void testInvariance() {
    printf("== R14) position invariance: D3DCMP_EQUAL passes over a base pass with other vertex variants\n");
    const int W = 320, H = 240;
    D3D9MDevice* d = createDevice(W, H);
    // a 48x48 wavy grid, far from axis aligned
    const int N = 48;
    std::vector<MeshV> verts;
    std::vector<uint16_t> idx;
    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++) {
            const float x = -2.0f + 4.0f * i / N, z = -2.0f + 4.0f * j / N;
            const float y = 0.35f * sinf(x * 2.3f) * cosf(z * 1.7f);
            const float dx = 0.35f * 2.3f * cosf(x * 2.3f) * cosf(z * 1.7f), dz = -0.35f * 1.7f * sinf(x * 2.3f) * sinf(z * 1.7f);
            const float l = sqrtf(dx * dx + 1 + dz * dz);
            verts.push_back({x, y, z, -dx / l, 1 / l, -dz / l, 0xFFFF0000, (float)i / N, (float)j / N});
        }
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) {
            const uint16_t a = (uint16_t)(j * (N + 1) + i), b = (uint16_t)(a + 1), c = (uint16_t)(a + N + 1), e = (uint16_t)(c + 1);
            idx.insert(idx.end(), {a, c, b, b, c, e});
        }
    D3D9MVertexBuffer* vb = nullptr;
    D3D9MIndexBuffer* ib = nullptr;
    HRCHECK(d->CreateVertexBuffer((UINT)(verts.size() * sizeof(MeshV)), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &vb, nullptr));
    HRCHECK(d->CreateIndexBuffer((UINT)(idx.size() * 2), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, nullptr));
    void* p = nullptr;
    vb->Lock(0, 0, &p, 0);
    memcpy(p, verts.data(), verts.size() * sizeof(MeshV));
    vb->Unlock();
    ib->Lock(0, 0, &p, 0);
    memcpy(p, idx.data(), idx.size() * 2);
    ib->Unlock();

    const D3DMATRIX world = mul(rotationY(0.37f), rotationX(0.21f));
    const D3DMATRIX view = lookAtLH({0.3f, 1.5f, -3.0f}, {0.0f, -0.1f, 0.0f}, {0.0f, 1.0f, 0.0f});
    const D3DMATRIX proj = perspectiveFovLH(1.05f, (float)W / H, 0.5f, 60.0f);
    d->SetTransform(D3DTS_WORLD, &world);
    d->SetTransform(D3DTS_VIEW, &view);
    d->SetTransform(D3DTS_PROJECTION, &proj);
    d->SetStreamSource(0, vb, 0, sizeof(MeshV));
    d->SetIndices(ib);
    d->SetFVF(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    D3D9MTexture* tex = nullptr;
    d->CreateTexture(4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr);
    D3DLOCKED_RECT lr;
    tex->LockRect(0, &lr, nullptr, 0);
    for (int y = 0; y < 4; y++) memset((uint8_t*)lr.pBits + y * lr.Pitch, 0x80, 16);
    tex->UnlockRect(0);

    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0xFF000000, 1.0f, 0);
    // base pass: no lighting, vertex colour (red), depth write
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    selectDiffuse(d);
    d->SetRenderState(D3DRS_ZENABLE, TRUE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    d->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, (UINT)verts.size(), 0, (UINT)idx.size() / 3);
    d->EndScene();
    Image base = backBuffer(d);
    const int covered = countRGB(base, 0xFF0000, 0);

    // pass 2 (like a lightmap / dynamic light pass): lighting + local viewer + camera
    // space texgen, TFACTOR green, ZFUNC EQUAL without depth write
    d->BeginScene();
    D3DLIGHT9 light = {};
    light.Type = D3DLIGHT_DIRECTIONAL;
    light.Diffuse = {1, 1, 1, 1};
    light.Specular = {1, 1, 1, 1};
    light.Direction = {0.3f, -0.8f, 0.5f};
    d->SetLight(0, &light);
    d->LightEnable(0, TRUE);
    D3DMATERIAL9 mat = {};
    mat.Diffuse = {1, 1, 1, 1};
    mat.Specular = {1, 1, 1, 1};
    mat.Power = 12;
    d->SetMaterial(&mat);
    d->SetRenderState(D3DRS_LIGHTING, TRUE);
    d->SetRenderState(D3DRS_LOCALVIEWER, TRUE);
    d->SetRenderState(D3DRS_NORMALIZENORMALS, TRUE);
    d->SetTexture(0, tex);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
    d->SetRenderState(D3DRS_TEXTUREFACTOR, 0xFF00FF00);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_ZFUNC, D3DCMP_EQUAL);
    d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, (UINT)verts.size(), 0, (UINT)idx.size() / 3);
    d->EndScene();
    Image second = backBuffer(d);
    const int left2 = countRGB(second, 0xFF0000, 0), green2 = countRGB(second, 0x00FF00, 0);

    // pass 3: vertex fog + texture matrix (another vertex function), TFACTOR blue, EQUAL
    d->BeginScene();
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, TRUE);
    d->SetRenderState(D3DRS_FOGVERTEXMODE, D3DFOG_LINEAR);
    d->SetRenderState(D3DRS_FOGTABLEMODE, D3DFOG_NONE);
    d->SetRenderState(D3DRS_FOGCOLOR, 0xFF0000FF);
    float fs = 1000.0f, fe = 2000.0f;   // fog factor 1: no visible fog
    d->SetRenderState(D3DRS_FOGSTART, *(DWORD*)&fs);
    d->SetRenderState(D3DRS_FOGEND, *(DWORD*)&fe);
    const D3DMATRIX tm = scaling(0.5f, 0.5f, 1.0f);
    d->SetTransform(D3DTS_TEXTURE0, &tm);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    d->SetRenderState(D3DRS_TEXTUREFACTOR, 0xFF0000FF);
    d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, (UINT)verts.size(), 0, (UINT)idx.size() / 3);
    d->EndScene();
    Image third = backBuffer(d);
    savePNG(third, "r14_invariance.png");
    const int left3 = countRGB(third, 0xFF0000, 0) + countRGB(third, 0x00FF00, 0), blue3 = countRGB(third, 0x0000FF, 0);
    check(covered > W * H / 4, "base pass covered %d pixels", covered);
    check(left2 == 0 && green2 == covered, "lit + texgen variant, ZFUNC EQUAL: %d/%d pixels (%d base pixels left)", green2,
          covered, left2);
    check(left3 == 0 && blue3 == covered, "fog + texture matrix variant, ZFUNC EQUAL: %d/%d pixels (%d left)", blue3, covered,
          left3);
    d->Present(nullptr, nullptr, nullptr, nullptr);
    d->SetStreamSource(0, nullptr, 0, 0);
    d->SetIndices(nullptr);
    d->SetTexture(0, nullptr);
    tex->Release();
    vb->Release();
    ib->Release();
    d->Release();
}

// ---------------------------------------------------------------------------------------------
// R2: D3DSAMP_MIPMAPLODBIAS
// ---------------------------------------------------------------------------------------------
void testLodBias() {
    printf("== R2) D3DSAMP_MIPMAPLODBIAS (fixed function 2D and cube, effect port)\n");
    const int W = 256, H = 128;
    D3D9MDevice* d = createDevice(W, H, false);
    static const D3DCOLOR kLevel[9] = {0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFF00FFFF,
                                       0xFFFF00FF, 0xFFFFFFFF, 0xFF808080, 0xFF000000};
    D3D9MTexture* t = nullptr;
    HRCHECK(d->CreateTexture(256, 256, 9, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr));
    for (UINT l = 0; l < 9; l++) {
        D3DLOCKED_RECT lr;
        t->LockRect(l, &lr, nullptr, 0);
        const UINT s = 256 >> l;
        for (UINT y = 0; y < s; y++)
            for (UINT x = 0; x < s; x++) ((uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch))[x] = kLevel[l];
        t->UnlockRect(l);
    }
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetTexture(0, t);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    // a 256 texture on a 64x64 quad: LOD 2
    struct Case { float bias; DWORD mip; uint32_t expect; const char* what; } cases[] = {
        {0.0f, D3DTEXF_POINT, kLevel[2] & 0xFFFFFF, "bias 0 -> level 2"},
        {-1.0f, D3DTEXF_POINT, kLevel[1] & 0xFFFFFF, "bias -1 (render_a MipMapBias) -> level 1"},
        {1.0f, D3DTEXF_POINT, kLevel[3] & 0xFFFFFF, "bias +1 -> level 3"},
        {-2.0f, D3DTEXF_POINT, kLevel[0] & 0xFFFFFF, "bias -2 -> level 0"},
        {0.5f, D3DTEXF_LINEAR, 0x808080 /* (blue + yellow) / 2 */, "bias +0.5, LINEAR mip filter -> half level 2, half level 3"},
    };
    int i = 0;
    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF102030, 1.0f, 0);
    for (auto& c : cases) {
        d->SetSamplerState(0, D3DSAMP_MIPFILTER, c.mip);
        d->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, *(const DWORD*)&c.bias);
        const float x0 = (float)(i % 4) * 64, y0 = (float)(i / 4) * 64;
        quad(d, x0 - 0.5f, y0 - 0.5f, x0 + 64 - 0.5f, y0 + 64 - 0.5f, 0xFFFFFFFF);
        i++;
    }
    d->EndScene();
    Image img = backBuffer(d);
    savePNG(img, "r2_lodbias.png");
    i = 0;
    for (auto& c : cases) {
        const int x0 = (i % 4) * 64, y0 = (i / 4) * 64;
        int bad = 0;
        for (int y = y0 + 4; y < y0 + 60; y += 3)
            for (int x = x0 + 4; x < x0 + 60; x += 3)
                if (!colorNear(img.argb(x, y), c.expect, c.mip == D3DTEXF_LINEAR ? 6 : 0)) bad++;
        check(bad == 0, "%s: got %s (%d sampled pixels off)", c.what, hex(img.argb(x0 + 32, y0 + 32) & 0xFFFFFF).c_str(), bad);
        i++;
    }
    // the bias is per sampler: stage 1 keeps its own value
    DWORD v0 = 0, v1 = 0;
    const float b1 = -0.75f;
    d->SetSamplerState(1, D3DSAMP_MIPMAPLODBIAS, *(const DWORD*)&b1);
    d->GetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, &v0);
    d->GetSamplerState(1, D3DSAMP_MIPMAPLODBIAS, &v1);
    check(*(float*)&v0 == 0.5f && *(float*)&v1 == -0.75f, "per-sampler storage (0.5, -0.75)");
    D3DCAPS9 caps;
    d->GetDeviceCaps(&caps);
    check((caps.RasterCaps & D3DPRASTERCAPS_MIPMAPLODBIAS) != 0, "D3DPRASTERCAPS_MIPMAPLODBIAS reported");
    d->Present(nullptr, nullptr, nullptr, nullptr);

    // cube map: each level a colour on every face, TCI_CAMERASPACENORMAL-free path: 3D texcoords
    D3D9MCubeTexture* cube = nullptr;
    HRCHECK(d->CreateCubeTexture(64, 7, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &cube, nullptr));
    for (int f = 0; f < 6; f++)
        for (UINT l = 0; l < 7; l++) {
            D3DLOCKED_RECT lr;
            cube->LockRect((D3DCUBEMAP_FACES)f, l, &lr, nullptr, 0);
            const UINT s = 64 >> l;
            for (UINT y = 0; y < s; y++)
                for (UINT x = 0; x < s; x++) ((uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch))[x] = kLevel[l];
            cube->UnlockRect((D3DCUBEMAP_FACES)f, l);
        }
    struct TLV3 { float x, y, z, rhw; D3DCOLOR c; float u, v, w; };
    auto cubeQuad = [&](float x0, float y0, float sz) {
        // +Z face, the face spans [-1,1] in u and v: 64 texels over sz pixels
        TLV3 v[4] = {{x0, y0, 0.5f, 1, 0xFFFFFFFF, -1, 1, 1}, {x0 + sz, y0, 0.5f, 1, 0xFFFFFFFF, 1, 1, 1},
                     {x0 + sz, y0 + sz, 0.5f, 1, 0xFFFFFFFF, 1, -1, 1}, {x0, y0 + sz, 0.5f, 1, 0xFFFFFFFF, -1, -1, 1}};
        d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0));
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(TLV3));
    };
    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF102030, 1.0f, 0);
    d->SetTexture(0, cube);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
    const float b0 = 0.0f, bm1 = -1.0f;
    d->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, *(const DWORD*)&b0);
    cubeQuad(-0.5f, -0.5f, 16);   // 64 -> 16: LOD 2
    d->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, *(const DWORD*)&bm1);
    cubeQuad(31.5f, -0.5f, 16);
    d->EndScene();
    Image ci = backBuffer(d);
    check(colorNear(ci.argb(8, 8), kLevel[2] & 0xFFFFFF, 0) && colorNear(ci.argb(40, 8), kLevel[1] & 0xFFFFFF, 0),
          "cube map: bias 0 -> level 2 (%s), bias -1 -> level 1 (%s)", hex(ci.argb(8, 8) & 0xFFFFFF).c_str(),
          hex(ci.argb(40, 8) & 0xFFFFFF).c_str());
    d->Present(nullptr, nullptr, nullptr, nullptr);
    d->SetTexture(0, nullptr);

    // effect port: the device's sampler bias applies to an effect's sampling too (SATURATE.FX's
    // sampler_state sets only filters and addressing; render_a leaves MipMapBias on the stages).
    // Desat 1 returns the sampled colour unchanged.
    {
        std::ifstream f(gameDir() + "/SHADERS/FULLSCREEN/SATURATE.FX", std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string src = ss.str();
        ID3DXEffect* fx = nullptr;
        if (!src.empty()) D3DXCreateEffect(d, src.data(), (UINT)src.size(), nullptr, nullptr, 0, nullptr, &fx, nullptr);
        check(fx != nullptr, "SATURATE.FX effect port created (game data: %s)", gameDir().c_str());
        if (fx) {
            fx->SetTechnique(fx->GetTechniqueByName("Saturate"));
            fx->SetFloat("Desat", 1.0f);
            fx->SetTexture("tRTTexture", t);
            d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
            const float fxBias[3] = {0.0f, -1.0f, 1.0f};
            const uint32_t fxExpect[3] = {kLevel[2] & 0xFFFFFF, kLevel[1] & 0xFFFFFF, kLevel[3] & 0xFFFFFF};
            d->BeginScene();
            d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF102030, 1.0f, 0);
            UINT nPasses = 0;
            fx->Begin(&nPasses, 0);
            fx->BeginPass(0);
            for (int k = 0; k < 3; k++) {
                d->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, *(const DWORD*)&fxBias[k]);
                quad(d, k * 64 - 0.5f, -0.5f, k * 64 + 64 - 0.5f, 64 - 0.5f, 0xFFFFFFFF);   // 256 -> 64: LOD 2
            }
            fx->EndPass();
            fx->End();
            d->EndScene();
            Image fi = backBuffer(d);
            savePNG(fi, "r2_lodbias_effect.png");
            for (int k = 0; k < 3; k++) {
                int bad = 0;
                for (int y = 4; y < 60; y += 3)
                    for (int x = k * 64 + 4; x < k * 64 + 60; x += 3)
                        if (!colorNear(fi.argb(x, y), fxExpect[k], 1)) bad++;
                check(bad == 0, "effect port (SATURATE.FX): bias %+.0f -> level %d: got %s (%d sampled pixels off)", fxBias[k],
                      2 + (int)fxBias[k], hex(fi.argb(k * 64 + 32, 32) & 0xFFFFFF).c_str(), bad);
            }
            d->Present(nullptr, nullptr, nullptr, nullptr);
            fx->Release();
        }
    }
    d->SetTexture(0, nullptr);
    cube->Release();
    t->Release();
    d->Release();
}

// ---------------------------------------------------------------------------------------------
// R16: D3DCREATE_MULTITHREADED
// ---------------------------------------------------------------------------------------------
void testMultithreaded() {
    printf("== R16) D3DCREATE_MULTITHREADED: resources created and locked on a second thread while drawing\n");
    const int W = 128, H = 128;
    D3D9MCreateParams cp;
    cp.pp.BackBufferWidth = W;
    cp.pp.BackBufferHeight = H;
    cp.pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    cp.pp.EnableAutoDepthStencil = TRUE;
    cp.pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    cp.pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    cp.pp.Windowed = TRUE;
    cp.behaviorFlags = D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE;   // render_a's flags
    D3D9MDevice* d = nullptr;
    HRCHECK(D3D9MCreateDevice(&cp, &d));
    if (!d) return;
    D3D9MTexture* shared = nullptr;
    d->CreateTexture(8, 8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &shared, nullptr);
    D3DLOCKED_RECT lr;
    shared->LockRect(0, &lr, nullptr, 0);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) ((uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch))[x] = 0xFF20C040;
    shared->UnlockRect(0);

    std::atomic<bool> stop{false};
    std::atomic<int> created{0}, verifyFail{0};
    std::thread worker([&] {
        @autoreleasepool {   // a thread that calls the device provides its pool (R4)
            std::vector<D3D9MTexture*> keep;
            std::vector<D3D9MVertexBuffer*> vbs;
            for (int i = 0; !stop.load() || i < 200; i++) {
                D3D9MTexture* t = nullptr;
                if (FAILED(d->CreateTexture(64, 64, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr))) { verifyFail++; break; }
                D3DLOCKED_RECT r;
                const uint32_t c = 0xFF000000u | (uint32_t)(i * 2654435761u & 0xFFFFFF);
                t->LockRect(0, &r, nullptr, 0);
                for (int y = 0; y < 64; y++)
                    for (int x = 0; x < 64; x++) ((uint32_t*)((uint8_t*)r.pBits + y * r.Pitch))[x] = c;
                t->UnlockRect(0);
                t->LockRect(0, &r, nullptr, D3DLOCK_READONLY);
                if (((uint32_t*)r.pBits)[64 * 0 + 63] != c) verifyFail++;
                t->UnlockRect(0);
                D3D9MVertexBuffer* vb = nullptr;
                if (SUCCEEDED(d->CreateVertexBuffer(4096, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &vb, nullptr))) {
                    for (int k = 0; k < 4; k++) {
                        void* p = nullptr;
                        vb->Lock(0, 0, &p, D3DLOCK_DISCARD);
                        memset(p, k, 4096);
                        vb->Unlock();
                    }
                    vbs.push_back(vb);
                }
                shared->AddRef();
                // rewrite the texture the render thread is drawing with (same contents): the upload
                // goes through the command stream while the GPU uses it (ring + blit encoder)
                D3DLOCKED_RECT sr;
                if (SUCCEEDED(shared->LockRect(0, &sr, nullptr, 0))) {
                    for (int y = 0; y < 8; y++)
                        for (int x = 0; x < 8; x++) ((uint32_t*)((uint8_t*)sr.pBits + y * sr.Pitch))[x] = 0xFF20C040;
                    shared->UnlockRect(0);
                }
                shared->Release();
                keep.push_back(t);
                if (keep.size() > 6) { keep.front()->Release(); keep.erase(keep.begin()); }
                if (vbs.size() > 6) { vbs.front()->Release(); vbs.erase(vbs.begin()); }
                created++;
            }
            for (auto* t : keep) t->Release();
            for (auto* v : vbs) v->Release();
        }
    });

    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetTexture(0, shared);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    const double t0 = nowSeconds();
    int frames = 0;
    for (; frames < 300; frames++) {
        d->BeginScene();
        d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0);
        for (int k = 0; k < 16; k++)
            quad(d, (float)(k % 4) * 32 - 0.5f, (float)(k / 4) * 32 - 0.5f, (float)(k % 4) * 32 + 31.5f, (float)(k / 4) * 32 + 31.5f,
                 0xFFFFFFFF);
        d->EndScene();
        shared->AddRef();
        shared->Release();
        d->Present(nullptr, nullptr, nullptr, nullptr);
    }
    stop = true;
    worker.join();
    const double dt = nowSeconds() - t0;
    d->BeginScene();
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    quad(d, -0.5f, -0.5f, W - 0.5f, H - 0.5f, 0xFFFFFFFF);
    d->EndScene();
    Image img = backBuffer(d);
    const int ok = countRGB(img, 0x20C040, 0);
    check(created.load() >= 200 && verifyFail.load() == 0,
          "worker thread: %d textures (64x64 + mips) and dynamic VBs created/locked/released, %d read-back mismatches",
          created.load(), verifyFail.load());
    check(ok == W * H, "render thread: %d frames x 16 draws + Present in %.0f ms; final frame %d/%d pixels correct", frames,
          dt * 1000, ok, W * H);
    d->SetTexture(0, nullptr);
    const ULONG rc = shared->AddRef();
    shared->Release();
    check(rc == 2, "interlocked AddRef/Release from both threads: reference count %lu (expected 2)", (unsigned long)rc);
    shared->Release();
    d->Release();
}

// native port: UpdateTexture copies the source's dirty region (D3D9), not the whole texture: the
// game's text cache (StringTextureManager, a 2048x2048 SYSTEMMEM -> DEFAULT pair) writes each new
// string into a small locked area and calls UpdateTexture, which copied and uploaded all 4 MB.
void testUpdateTextureDirty() {
    printf("\n== review: UpdateTexture copies the dirty region of the source ==\n");
    D3D9MDevice* d = createDevice(64, 64, false);
    const UINT N = 64;
    for (D3DFORMAT fmt : {D3DFMT_A8R8G8B8, D3DFMT_A8}) {
        const int bpp = fmt == D3DFMT_A8 ? 1 : 4;
        const char* name = fmt == D3DFMT_A8 ? "A8" : "A8R8G8B8";
        D3D9MTexture *src = nullptr, *dst = nullptr;
        HRCHECK(d->CreateTexture(N, N, 1, 0, fmt, D3DPOOL_SYSTEMMEM, &src, nullptr));
        HRCHECK(d->CreateTexture(N, N, 1, 0, fmt, D3DPOOL_DEFAULT, &dst, nullptr));
        if (!src || !dst) continue;
        // fills a rectangle of the source with one value (lock flags as given)
        auto fill = [&](const RECT* r, uint32_t v, DWORD flags) {
            D3DLOCKED_RECT lr;
            HRCHECK(src->LockRect(0, &lr, r, flags));
            const RECT a = r ? *r : RECT{0, 0, (LONG)N, (LONG)N};
            for (LONG y = 0; y < a.bottom - a.top; y++)
                for (LONG x = 0; x < a.right - a.left; x++)
                    memcpy((uint8_t*)lr.pBits + y * lr.Pitch + x * bpp, &v, bpp);
            src->UnlockRect(0);
        };
        // the destination's value at (x, y), read back from the GPU texture
        auto at = [&](int x, int y) -> uint32_t {
            D3D9MSurface* s = nullptr;
            dst->GetSurfaceLevel(0, &s);
            D3D9MSurface* sys = nullptr;
            HRCHECK(d->CreateOffscreenPlainSurface(N, N, fmt, D3DPOOL_SYSTEMMEM, &sys, nullptr));
            HRCHECK(d->GetRenderTargetData(s, sys));
            D3DLOCKED_RECT lr;
            uint32_t v = 0;
            if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
                memcpy(&v, (const uint8_t*)lr.pBits + y * lr.Pitch + x * bpp, bpp);
                sys->UnlockRect();
            }
            sys->Release();
            s->Release();
            return v;
        };
        const uint32_t base = fmt == D3DFMT_A8 ? 0x20 : 0xFF000080, green = fmt == D3DFMT_A8 ? 0x90 : 0xFF00FF00,
                       red = fmt == D3DFMT_A8 ? 0xE0 : 0xFFFF0000;
        fill(nullptr, base, 0);
        HRCHECK(d->UpdateTexture(src, dst));
        check(at(0, 0) == base && at(63, 63) == base, "%s: a new source is copied whole", name);
        const RECT dirty = {8, 8, 24, 16}, quiet = {40, 40, 48, 48};
        fill(&dirty, green, 0);
        fill(&quiet, red, D3DLOCK_NO_DIRTY_UPDATE);
        HRCHECK(d->UpdateTexture(src, dst));
        check(at(10, 10) == green && at(23, 15) == green && at(24, 10) == base && at(0, 0) == base,
              "%s: the locked rectangle is copied, nothing around it", name);
        check(at(42, 42) == base, "%s: an area locked with D3DLOCK_NO_DIRTY_UPDATE is not copied (D3D9)", name);
        HRCHECK(src->AddDirtyRect(&quiet));
        HRCHECK(d->UpdateTexture(src, dst));
        check(at(42, 42) == red && at(10, 10) == green, "%s: AddDirtyRect marks it for the next UpdateTexture", name);
        fill(&quiet, base, D3DLOCK_NO_DIRTY_UPDATE);
        HRCHECK(src->AddDirtyRect(nullptr));
        HRCHECK(d->UpdateTexture(src, dst));
        check(at(42, 42) == base && at(10, 10) == green, "%s: AddDirtyRect(NULL) copies the whole texture again", name);
        src->Release();
        dst->Release();
    }
    d->Release();
}

}  // namespace

void testReview() {
    testCaps();
    testDepthStencilInit();
    testInvariance();
    testLodBias();
    testMultithreaded();
    testUpdateTextureDirty();
}
