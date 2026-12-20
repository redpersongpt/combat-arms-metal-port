// testutil.h - helpers for the d3d9metal offscreen tests (math, PNG, probes, DTX loading).
#pragma once

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "d3d9m_names.h"

namespace t {

extern std::string g_outDir;
extern int g_pass, g_fail;

// ---- checks ----
inline void check(bool ok, const char* what, ...) __attribute__((format(printf, 2, 3)));
inline void check(bool ok, const char* what, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, what);
    vsnprintf(buf, sizeof buf, what, ap);
    va_end(ap);
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", buf);
    (ok ? g_pass : g_fail)++;
}
#define HRCHECK(expr)                                                                   \
    do {                                                                                \
        HRESULT hr_ = (expr);                                                           \
        if (FAILED(hr_)) { t::check(false, "%s -> 0x%08x", #expr, (unsigned)hr_); }     \
    } while (0)

// ---- image (BGRA8, as D3DFMT_A8R8G8B8 memory) ----
struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> bgra;
    const uint8_t* px(int x, int y) const { return &bgra[((size_t)y * w + x) * 4]; }
    // returns 0xAARRGGBB
    uint32_t argb(int x, int y) const {
        const uint8_t* p = px(x, y);
        return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
    }
};

bool savePNG(const Image& img, const std::string& name);   // into g_outDir
bool colorNear(uint32_t a, uint32_t b, int tol, bool alpha = false);
std::string hex(uint32_t c);
// Probe one pixel against an expected 0xRRGGBB (alpha ignored) with a tolerance.
void probe(const Image& img, int x, int y, uint32_t expectRGB, int tol, const char* what);

// ---- device helpers ----
D3D9MDevice* createDevice(int w, int h, bool depth = true);
// Present() and read what was displayed (gamma applied) via GetFrontBufferData.
Image presentAndCapture(D3D9MDevice* dev);
// Read a render target through GetRenderTargetData (no gamma).
Image readSurface(D3D9MDevice* dev, D3D9MSurface* rt);

// ---- math (D3DX conventions: left handed, row vectors) ----
D3DMATRIX identity();
D3DMATRIX mul(const D3DMATRIX& a, const D3DMATRIX& b);
D3DMATRIX translation(float x, float y, float z);
D3DMATRIX scaling(float x, float y, float z);
D3DMATRIX rotationX(float a);
D3DMATRIX rotationY(float a);
D3DMATRIX rotationZ(float a);
D3DMATRIX perspectiveFovLH(float fovy, float aspect, float zn, float zf);
D3DMATRIX lookAtLH(D3DVECTOR eye, D3DVECTOR at, D3DVECTOR up);
D3DVECTOR transformCoord(D3DVECTOR v, const D3DMATRIX& m);   // with perspective divide

// ---- DTX (LithTech texture) ----
struct DTX {
    uint32_t w = 0, h = 0;
    int bpp = 0;   // 3 = BPP_32, 4 = DXT1, 5 = DXT3, 6 = DXT5
    std::vector<std::vector<uint8_t>> mips;
};
bool loadDTX(const std::string& path, DTX& out);
// Like render_a: CreateTexture + LockRect per level.
D3D9MTexture* createTextureFromDTX(D3D9MDevice* dev, const DTX& d);
// CPU reference decode of mip 0 to BGRA8.
std::vector<uint8_t> decodeDTX(const DTX& d);

double nowSeconds();

// The extracted game data (SHADERS/, UI_SCR_COMMON/, ...): D3D9M_GAME_DIR, else the first
// Services/DServer/Game found walking up from the working directory or from the test binary (the
// main checkout holds it; a git worktree below the checkout finds the same one). Empty if none.
const std::string& gameDir();

}  // namespace t
