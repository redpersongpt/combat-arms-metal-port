// testutil.mm - see testutil.h.
#include "testutil.h"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <cstdarg>
#include <fstream>
#include <climits>
#include <cstdlib>
#include <mach-o/dyld.h>
#include <mach/mach_time.h>
#include <sys/stat.h>
#include <unistd.h>

namespace t {

std::string g_outDir = "tests/out";
int g_pass = 0, g_fail = 0;

bool savePNG(const Image& img, const std::string& name) {
    std::string path = g_outDir + "/" + name;
    std::vector<uint8_t> rgba(img.bgra.size());
    for (size_t i = 0; i < img.bgra.size(); i += 4) {
        rgba[i] = img.bgra[i + 2];
        rgba[i + 1] = img.bgra[i + 1];
        rgba[i + 2] = img.bgra[i];
        rgba[i + 3] = 255;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(rgba.data(), img.w, img.h, 8, (size_t)img.w * 4, cs,
                                             kCGImageAlphaNoneSkipLast | kCGBitmapByteOrder32Big);
    CGImageRef im = CGBitmapContextCreateImage(ctx);
    NSURL* url = [NSURL fileURLWithPath:@(path.c_str())];
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.png"), 1, nullptr);
    bool ok = false;
    if (dst) {
        CGImageDestinationAddImage(dst, im, nullptr);
        ok = CGImageDestinationFinalize(dst);
        CFRelease(dst);
    }
    CGImageRelease(im);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    printf("  wrote %s\n", path.c_str());
    return ok;
}

bool colorNear(uint32_t a, uint32_t b, int tol, bool alpha) {
    for (int s = 0; s < (alpha ? 32 : 24); s += 8)
        if (abs((int)((a >> s) & 0xFF) - (int)((b >> s) & 0xFF)) > tol) return false;
    return true;
}

std::string hex(uint32_t c) {
    char b[16];
    snprintf(b, sizeof b, "%06X", c & 0xFFFFFF);
    return b;
}

void probe(const Image& img, int x, int y, uint32_t expect, int tol, const char* what) {
    const uint32_t got = img.argb(x, y) & 0xFFFFFF;
    check(colorNear(got, expect, tol), "%s @(%d,%d): got %s expect %s (tol %d)", what, x, y, hex(got).c_str(),
          hex(expect).c_str(), tol);
}

D3D9MDevice* createDevice(int w, int h, bool depth) {
    D3D9MCreateParams p;
    p.pp.BackBufferWidth = w;
    p.pp.BackBufferHeight = h;
    p.pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    p.pp.EnableAutoDepthStencil = depth;
    p.pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    p.pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    p.pp.Windowed = TRUE;
    D3D9MDevice* d = nullptr;
    if (FAILED(D3D9MCreateDevice(&p, &d))) {
        fprintf(stderr, "device creation failed\n");
        exit(1);
    }
    return d;
}

static Image fromSurface(D3D9MSurface* s) {
    D3DSURFACE_DESC desc;
    s->GetDesc(&desc);
    Image img;
    img.w = desc.Width;
    img.h = desc.Height;
    img.bgra.resize((size_t)img.w * img.h * 4);
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(s->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
        for (int y = 0; y < img.h; y++) memcpy(&img.bgra[(size_t)y * img.w * 4], (uint8_t*)lr.pBits + y * lr.Pitch, img.w * 4);
        s->UnlockRect();
    }
    return img;
}

Image presentAndCapture(D3D9MDevice* dev) {
    HRCHECK(dev->Present(nullptr, nullptr, nullptr, nullptr));
    D3D9MSurface* bb = nullptr;
    dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    D3DSURFACE_DESC desc;
    bb->GetDesc(&desc);
    bb->Release();
    D3D9MSurface* sys = nullptr;
    HRCHECK(dev->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr));
    HRCHECK(dev->GetFrontBufferData(0, sys));
    Image img = fromSurface(sys);
    sys->Release();
    return img;
}

Image readSurface(D3D9MDevice* dev, D3D9MSurface* rt) {
    D3DSURFACE_DESC desc;
    rt->GetDesc(&desc);
    D3D9MSurface* sys = nullptr;
    HRCHECK(dev->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr));
    HRCHECK(dev->GetRenderTargetData(rt, sys));
    Image img = fromSurface(sys);
    sys->Release();
    return img;
}

// ---- math ----
D3DMATRIX identity() {
    D3DMATRIX m;
    memset(&m, 0, sizeof m);
    m._11 = m._22 = m._33 = m._44 = 1;
    return m;
}
D3DMATRIX mul(const D3DMATRIX& a, const D3DMATRIX& b) {
    D3DMATRIX r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
    return r;
}
D3DMATRIX translation(float x, float y, float z) {
    D3DMATRIX m = identity();
    m._41 = x; m._42 = y; m._43 = z;
    return m;
}
D3DMATRIX scaling(float x, float y, float z) {
    D3DMATRIX m = identity();
    m._11 = x; m._22 = y; m._33 = z;
    return m;
}
D3DMATRIX rotationX(float a) {
    D3DMATRIX m = identity();
    m._22 = cosf(a); m._23 = sinf(a); m._32 = -sinf(a); m._33 = cosf(a);
    return m;
}
D3DMATRIX rotationY(float a) {
    D3DMATRIX m = identity();
    m._11 = cosf(a); m._13 = -sinf(a); m._31 = sinf(a); m._33 = cosf(a);
    return m;
}
D3DMATRIX rotationZ(float a) {
    D3DMATRIX m = identity();
    m._11 = cosf(a); m._12 = sinf(a); m._21 = -sinf(a); m._22 = cosf(a);
    return m;
}
D3DMATRIX perspectiveFovLH(float fovy, float aspect, float zn, float zf) {
    D3DMATRIX m;
    memset(&m, 0, sizeof m);
    const float ys = 1.0f / tanf(fovy / 2), xs = ys / aspect;
    m._11 = xs; m._22 = ys; m._33 = zf / (zf - zn); m._34 = 1; m._43 = -zn * zf / (zf - zn);
    return m;
}
static D3DVECTOR sub(D3DVECTOR a, D3DVECTOR b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static D3DVECTOR cross(D3DVECTOR a, D3DVECTOR b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static float dot(D3DVECTOR a, D3DVECTOR b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static D3DVECTOR norm(D3DVECTOR a) {
    float l = sqrtf(dot(a, a));
    return {a.x / l, a.y / l, a.z / l};
}
D3DMATRIX lookAtLH(D3DVECTOR eye, D3DVECTOR at, D3DVECTOR up) {
    D3DVECTOR z = norm(sub(at, eye)), x = norm(cross(up, z)), y = cross(z, x);
    D3DMATRIX m = identity();
    m._11 = x.x; m._12 = y.x; m._13 = z.x;
    m._21 = x.y; m._22 = y.y; m._23 = z.y;
    m._31 = x.z; m._32 = y.z; m._33 = z.z;
    m._41 = -dot(x, eye); m._42 = -dot(y, eye); m._43 = -dot(z, eye);
    return m;
}
D3DVECTOR transformCoord(D3DVECTOR v, const D3DMATRIX& m) {
    float x = v.x * m._11 + v.y * m._21 + v.z * m._31 + m._41;
    float y = v.x * m._12 + v.y * m._22 + v.z * m._32 + m._42;
    float z = v.x * m._13 + v.y * m._23 + v.z * m._33 + m._43;
    float w = v.x * m._14 + v.y * m._24 + v.z * m._34 + m._44;
    return {x / w, y / w, z / w};
}

// ---- DTX ----
static uint32_t dtxLevelSize(int bpp, uint32_t w, uint32_t h) {
    switch (bpp) {
        case 4: return (w * h) >> 1;
        case 5:
        case 6: return w * h;
        default: return w * h * 4;
    }
}

bool loadDTX(const std::string& path, DTX& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < 164) return false;
    auto u16 = [&](size_t o) { return (uint32_t)(d[o] | d[o + 1] << 8); };
    out.w = u16(4);
    out.h = u16(6);
    const uint32_t nm = u16(12);
    out.bpp = d[26] ? d[26] : 3;
    size_t pos = 164;
    uint32_t w = out.w, h = out.h;
    for (uint32_t i = 0; i < nm; i++) {
        uint32_t sz = dtxLevelSize(out.bpp, w, h);
        if (pos + sz > d.size()) break;
        out.mips.emplace_back(d.begin() + (long)pos, d.begin() + (long)(pos + sz));
        pos += sz;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    return !out.mips.empty();
}

D3D9MTexture* createTextureFromDTX(D3D9MDevice* dev, const DTX& d) {
    D3DFORMAT fmt = d.bpp == 4 ? D3DFMT_DXT1 : d.bpp == 5 ? D3DFMT_DXT3 : d.bpp == 6 ? D3DFMT_DXT5 : D3DFMT_A8R8G8B8;
    D3D9MTexture* tex = nullptr;
    if (FAILED(dev->CreateTexture(d.w, d.h, (UINT)d.mips.size(), 0, fmt, D3DPOOL_MANAGED, &tex, nullptr))) return nullptr;
    uint32_t w = d.w, h = d.h;
    for (size_t l = 0; l < d.mips.size(); l++) {
        D3DLOCKED_RECT lr;
        if (FAILED(tex->LockRect((UINT)l, &lr, nullptr, 0))) break;
        const bool bc = d.bpp >= 4;
        const uint32_t rows = bc ? (h + 3) / 4 : h;
        const uint32_t rowBytes = bc ? ((w + 3) / 4) * (d.bpp == 4 ? 8 : 16) : w * 4;
        for (uint32_t y = 0; y < rows; y++) {
            size_t so = (size_t)y * rowBytes;
            if (so >= d.mips[l].size()) break;
            memcpy((uint8_t*)lr.pBits + (size_t)y * lr.Pitch, d.mips[l].data() + so,
                   std::min<size_t>(rowBytes, d.mips[l].size() - so));
        }
        tex->UnlockRect((UINT)l);
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    return tex;
}

static void rgb565(uint16_t c, uint8_t o[3]) {
    o[0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
    o[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
    o[2] = (uint8_t)((c & 31) * 255 / 31);
}

std::vector<uint8_t> decodeDTX(const DTX& d) {
    const uint32_t w = d.w, h = d.h;
    std::vector<uint8_t> out((size_t)w * h * 4, 255);
    const std::vector<uint8_t>& m = d.mips[0];
    if (d.bpp == 3) return m;   // already B,G,R,A
    const uint32_t bb = d.bpp == 4 ? 8 : 16;
    for (uint32_t by = 0; by < (h + 3) / 4; by++)
        for (uint32_t bx = 0; bx < (w + 3) / 4; bx++) {
            const uint8_t* b = m.data() + ((size_t)by * ((w + 3) / 4) + bx) * bb;
            const uint8_t* cb = d.bpp == 4 ? b : b + 8;
            uint16_t c0 = (uint16_t)(cb[0] | cb[1] << 8), c1 = (uint16_t)(cb[2] | cb[3] << 8);
            uint8_t pal[4][4];
            rgb565(c0, pal[0]);
            rgb565(c1, pal[1]);
            pal[0][3] = pal[1][3] = 255;
            if (c0 > c1 || d.bpp != 4) {
                for (int k = 0; k < 3; k++) {
                    pal[2][k] = (uint8_t)((2 * pal[0][k] + pal[1][k]) / 3);
                    pal[3][k] = (uint8_t)((pal[0][k] + 2 * pal[1][k]) / 3);
                }
                pal[2][3] = pal[3][3] = 255;
            } else {
                for (int k = 0; k < 3; k++) { pal[2][k] = (uint8_t)((pal[0][k] + pal[1][k]) / 2); pal[3][k] = 0; }
                pal[2][3] = 255;
                pal[3][3] = 0;
            }
            uint32_t bits = (uint32_t)cb[4] | (uint32_t)cb[5] << 8 | (uint32_t)cb[6] << 16 | (uint32_t)cb[7] << 24;
            uint8_t alpha[16];
            for (int i = 0; i < 16; i++) alpha[i] = pal[(bits >> (2 * i)) & 3][3];
            if (d.bpp == 5) {
                for (int i = 0; i < 16; i++) alpha[i] = (uint8_t)(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
            } else if (d.bpp == 6) {
                uint8_t a0 = b[0], a1 = b[1], ap[8] = {a0, a1};
                if (a0 > a1) for (int k = 1; k < 7; k++) ap[k + 1] = (uint8_t)(((7 - k) * a0 + k * a1) / 7);
                else {
                    for (int k = 1; k < 5; k++) ap[k + 1] = (uint8_t)(((5 - k) * a0 + k * a1) / 5);
                    ap[6] = 0;
                    ap[7] = 255;
                }
                uint64_t ab = 0;
                for (int k = 0; k < 6; k++) ab |= (uint64_t)b[2 + k] << (8 * k);
                for (int i = 0; i < 16; i++) alpha[i] = ap[(ab >> (3 * i)) & 7];
            }
            for (int i = 0; i < 16; i++) {
                uint32_t x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                if (x >= w || y >= h) continue;
                uint8_t* p = &out[((size_t)y * w + x) * 4];
                const uint8_t* c = pal[(bits >> (2 * i)) & 3];
                p[0] = c[2]; p[1] = c[1]; p[2] = c[0]; p[3] = alpha[i];
            }
        }
    return out;
}

const std::string& gameDir() {
    static const std::string dir = [] {
        if (const char* e = getenv("D3D9M_GAME_DIR")) return std::string(e);
        auto walkUp = [](std::string d) {
            while (!d.empty()) {
                const std::string c = d + "/Services/DServer/Game";
                struct stat st;
                if (stat((c + "/SHADERS").c_str(), &st) == 0 && S_ISDIR(st.st_mode)) return c;
                const size_t slash = d.find_last_of('/');
                if (slash == std::string::npos || slash == 0) break;
                d.resize(slash);
            }
            return std::string();
        };
        char buf[PATH_MAX];
        std::string found = getcwd(buf, sizeof buf) ? walkUp(buf) : std::string();
        uint32_t n = sizeof buf;
        char real[PATH_MAX];
        if (found.empty() && _NSGetExecutablePath(buf, &n) == 0 && realpath(buf, real)) found = walkUp(real);
        return found;
    }();
    return dir;
}

double nowSeconds() {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    return (double)mach_absolute_time() * tb.numer / tb.denom * 1e-9;
}

}  // namespace t
