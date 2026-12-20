// device.mm - D3D9MDevice: state tracking, fixed-function pipeline emulation and submission.
#include "internal.h"
#include "d3d9m_d3dx9.h"
#include "util.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace d3d9m;

namespace {

uint32_t g_rsDirty[256];

void initRsDirty() {
    static bool done = false;
    if (done) return;
    done = true;
    for (uint32_t& d : g_rsDirty) d = 0;
    const int pso[] = {D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP,
                       D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_SRCBLENDALPHA, D3DRS_DESTBLENDALPHA, D3DRS_BLENDOPALPHA,
                       D3DRS_COLORWRITEENABLE, D3DRS_COLORWRITEENABLE1, D3DRS_COLORWRITEENABLE2, D3DRS_COLORWRITEENABLE3,
                       D3DRS_LIGHTING, D3DRS_SPECULARENABLE, D3DRS_FOGENABLE, D3DRS_FOGTABLEMODE,
                       D3DRS_FOGVERTEXMODE, D3DRS_RANGEFOGENABLE, D3DRS_ALPHATESTENABLE, D3DRS_ALPHAFUNC,
                       D3DRS_COLORVERTEX, D3DRS_LOCALVIEWER, D3DRS_NORMALIZENORMALS, D3DRS_DIFFUSEMATERIALSOURCE,
                       D3DRS_SPECULARMATERIALSOURCE, D3DRS_AMBIENTMATERIALSOURCE, D3DRS_EMISSIVEMATERIALSOURCE,
                       D3DRS_VERTEXBLEND, D3DRS_INDEXEDVERTEXBLENDENABLE, D3DRS_POINTSPRITEENABLE};
    // (native port: not D_PALETTE: the palette is world x view, which these do not change; a new
    // vertex blend matrix count sets it in prepareDraw)
    for (int s : pso) g_rsDirty[s] |= D_PSO;
    const int dss[] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_STENCILENABLE, D3DRS_STENCILFAIL,
                       D3DRS_STENCILZFAIL, D3DRS_STENCILPASS, D3DRS_STENCILFUNC, D3DRS_STENCILMASK,
                       D3DRS_STENCILWRITEMASK, D3DRS_TWOSIDEDSTENCILMODE, D3DRS_CCW_STENCILFAIL,
                       D3DRS_CCW_STENCILZFAIL, D3DRS_CCW_STENCILPASS, D3DRS_CCW_STENCILFUNC};
    for (int s : dss) g_rsDirty[s] |= D_DSS;
    g_rsDirty[D3DRS_CULLMODE] |= D_RASTER;
    g_rsDirty[D3DRS_FILLMODE] |= D_RASTER;
    g_rsDirty[D3DRS_SLOPESCALEDEPTHBIAS] |= D_RASTER;
    const int vsu[] = {D3DRS_DEPTHBIAS, D3DRS_AMBIENT, D3DRS_FOGSTART, D3DRS_FOGEND, D3DRS_FOGDENSITY,
                       D3DRS_POINTSIZE, D3DRS_POINTSIZE_MIN, D3DRS_POINTSIZE_MAX, D3DRS_POINTSCALEENABLE,
                       D3DRS_POINTSCALE_A, D3DRS_POINTSCALE_B, D3DRS_POINTSCALE_C};
    for (int s : vsu) g_rsDirty[s] |= D_VSU;
    const int psu[] = {D3DRS_TEXTUREFACTOR, D3DRS_FOGCOLOR, D3DRS_ALPHAREF, D3DRS_FOGSTART, D3DRS_FOGEND,
                       D3DRS_FOGDENSITY};
    for (int s : psu) g_rsDirty[s] |= D_PSU;
    g_rsDirty[D3DRS_STENCILREF] |= D_STENCILREF;
    g_rsDirty[D3DRS_BLENDFACTOR] |= D_BLENDCOLOR;
    g_rsDirty[D3DRS_SCISSORTESTENABLE] |= D_SCISSOR;
}

// Snapshot used by state blocks.
struct StateSnapshot {
    DWORD rs[256];
    DWORD tss[kMaxStages][D3D9M_NUM_TSS];
    DWORD samp[kMaxTextures][D3D9M_NUM_SAMP];
    D3D9MBaseTexture* tex[kMaxTextures];
    D3DMATRIX world[4], view, proj, texMat[kMaxStages];
    D3DVIEWPORT9 viewport;
    RECT scissor;
    D3DMATERIAL9 material;
    std::vector<D3D9MLightSlot> lights;
    DWORD fvf;
    D3D9MVertexDeclaration* decl;
    D3D9MDeviceImpl::Stream streams[kMaxStreams];
    D3D9MIndexBuffer* ib;
    D3D9MVertexShader* vs;
    D3D9MPixelShader* ps;
};

}  // namespace

// =============================================================================================
// submission
// =============================================================================================
void D3D9MDeviceImpl::beginFrame() {
    const CFTimeInterval waitStart = CACurrentMediaTime();
    dispatch_semaphore_wait(frameSem, DISPATCH_TIME_FOREVER);
    stats.frameWaitSeconds += CACurrentMediaTime() - waitStart;
    frameSlot = (frameSlot + 1) % kFramesInFlight;
    ring.beginFrame(frameSlot);
    frameStarted = true;
}

// Autorelease pools (R4): command buffers, encoders, pass descriptors and drawables come back
// autoreleased.  The engine's loops do not necessarily run inside a pool, so every site that
// creates them drains its own pool right away (the device keeps its strong references); a
// leaked pool entry would otherwise keep each frame's AGX encoders alive.
void D3D9MDeviceImpl::ensureCmd() {
    if (cmd) return;
    if (!frameStarted) beginFrame();
    @autoreleasepool {
        cmd = [queue commandBuffer];
    }
    curSerial = ++serialCounter;
}

void D3D9MDeviceImpl::submit(bool wait, bool endOfFrame) {
    if (!cmd) {
        if (!endOfFrame && !wait) return;
        if (endOfFrame && frameStarted) ensureCmd();
        else if (wait) {
            waitSerial(serialCounter);
            return;
        } else return;
    }
    endPass();
    const uint64_t s = curSerial;
    std::atomic<uint64_t>* done = &completedSerial;
    std::atomic<uint64_t>* gpuTime = &gpuNanoseconds;
    std::atomic<uint64_t>* gpuCount = &gpuCompletedBuffers;
    dispatch_semaphore_t sem = endOfFrame ? frameSem : nullptr;
    [cmd addCompletedHandler:^(id<MTLCommandBuffer> cb) {
        @autoreleasepool {   // R4: Metal's completion queue has no pool in place
            if (cb.error) logf("command buffer %llu failed: %s", (unsigned long long)s, cb.error.localizedDescription.UTF8String);
        }
        const double duration = cb.GPUEndTime - cb.GPUStartTime;
        if (cb.GPUStartTime > 0 && duration >= 0) {
            gpuTime->fetch_add((uint64_t)(duration * 1e9), std::memory_order_relaxed);
            gpuCount->fetch_add(1, std::memory_order_relaxed);
        }
        uint64_t prev = done->load();
        while (prev < s && !done->compare_exchange_weak(prev, s)) {}
        if (sem) dispatch_semaphore_signal(sem);
    }];
    [cmd commit];
    id<MTLCommandBuffer> c = cmd;
    inflight.emplace_back(s, c);
    cmd = nil;
    if (endOfFrame) frameStarted = false;
    if (wait) waitSerial(s);
    while (!inflight.empty() && inflight.front().first <= completedSerial.load()) inflight.pop_front();
    reapGraveyard();
}

void D3D9MDeviceImpl::reapGraveyard() {
    const uint64_t done = completedSerial.load();
    auto reapable = [done](const std::pair<uint64_t, id>& e) { return e.first < done; };
    if (std::none_of(graveyard.begin(), graveyard.end(), reapable)) return;
    @autoreleasepool {
        graveyard.erase(std::remove_if(graveyard.begin(), graveyard.end(), reapable), graveyard.end());
    }
}

void D3D9MDeviceImpl::waitSerial(uint64_t s) {
    if (cmd && s >= curSerial) submit(false, false);
    for (auto& p : inflight) {
        if (p.first > s) break;
        [p.second waitUntilCompleted];
        uint64_t prev = completedSerial.load();
        while (prev < p.first && !completedSerial.compare_exchange_weak(prev, p.first)) {}
    }
    while (!inflight.empty() && inflight.front().first <= completedSerial.load()) inflight.pop_front();
    reapGraveyard();
}

void D3D9MDeviceImpl::endPass() {
    if (enc) {
        [enc endEncoding];
        enc = nil;
    }
}

id<MTLBlitCommandEncoder> D3D9MDeviceImpl::blitEncoder() {
    ensureCmd();
    endPass();
    id<MTLBlitCommandEncoder> be;
    @autoreleasepool {
        be = [cmd blitCommandEncoder];
    }
    return be;
}

id<MTLTexture> D3D9MDeviceImpl::depthTextureFor(D3D9MSurface* d, uint32_t w, uint32_t h) {
    if (!d || !d->m_storage || !d->m_storage->tex) return nil;
    id<MTLTexture> t = d->m_storage->tex;
    // D3D9 allows (and the engine uses) a depth buffer larger than the render target; Metal
    // accepts that too (render area = intersection), so the real buffer is shared.
    if (t.width >= w && t.height >= h) return t;
    // A smaller depth buffer is invalid in D3D9; use a per-size scratch buffer instead of failing.
    const uint64_t key = (uint64_t)w << 32 | h;
    auto it = scratchDepth.find(key);
    if (it != scratchDepth.end()) return it->second;
    MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:t.pixelFormat
                                                                                  width:w
                                                                                 height:h
                                                                              mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget;
    td.storageMode = MTLStorageModePrivate;
    id<MTLTexture> s = [dev newTextureWithDescriptor:td];
    scratchDepth[key] = s;
    logf("depth buffer %ux%u used with %ux%u render target: using a scratch depth buffer",
         (unsigned)t.width, (unsigned)t.height, w, h);
    return s;
}

bool D3D9MDeviceImpl::beginPass() {
    D3D9MSurface* r0 = rt[0];
    if (!r0 || !r0->m_storage || !r0->m_storage->tex) return false;
    ensureCmd();
    endPass();
    @autoreleasepool {
    MTLRenderPassDescriptor* pd = [MTLRenderPassDescriptor renderPassDescriptor];
    D3D9MTexStorage* st0 = r0->m_storage;
    passWidth = st0->levelWidth(r0->m_level);
    passHeight = st0->levelHeight(r0->m_level);
    for (int i = 0; i < kMaxRenderTargets; i++) {
        passColorFmt[i] = MTLPixelFormatInvalid;
        D3D9MSurface* s = rt[i];
        if (!s || !s->m_storage || !s->m_storage->tex) continue;
        D3D9MTexStorage* st = s->m_storage;
        MTLRenderPassColorAttachmentDescriptor* ca = pd.colorAttachments[i];
        ca.texture = st->tex;
        ca.level = s->m_level;
        ca.slice = s->m_face;
        ca.loadAction = pendingColorClear ? MTLLoadActionClear : MTLLoadActionLoad;
        ca.clearColor = clearColor;
        ca.storeAction = MTLStoreActionStore;
        passColorFmt[i] = st->tex.pixelFormat;
        st->gpuWritten = true;
        st->level(s->m_face, s->m_level).shadowValid = false;
        st->lastUse = curSerial;
    }
    passRTIsX8 = st0->format == D3DFMT_X8R8G8B8 || st0->format == D3DFMT_X8B8G8R8;
    passDepthFmt = MTLPixelFormatInvalid;
    passHasStencil = false;
    if (ds) {
        id<MTLTexture> dt = depthTextureFor(ds, passWidth, passHeight);
        if (dt) {
            // a new depth-stencil texture is cleared to depth 1.0 / stencil 0 by its first pass
            const bool initClear = ds->m_storage->needsInitClear && dt == ds->m_storage->tex;
            if (initClear) ds->m_storage->needsInitClear = false;
            pd.depthAttachment.texture = dt;
            pd.depthAttachment.loadAction = (pendingDepthClear || initClear) ? MTLLoadActionClear : MTLLoadActionLoad;
            pd.depthAttachment.clearDepth = pendingDepthClear ? clearDepth : 1.0;
            pd.depthAttachment.storeAction = MTLStoreActionStore;
            passDepthFmt = dt.pixelFormat;
            if (dt.pixelFormat == MTLPixelFormatDepth32Float_Stencil8) {
                pd.stencilAttachment.texture = dt;
                pd.stencilAttachment.loadAction = (pendingStencilClear || initClear) ? MTLLoadActionClear : MTLLoadActionLoad;
                pd.stencilAttachment.clearStencil = pendingStencilClear ? clearStencil : 0;
                pd.stencilAttachment.storeAction = MTLStoreActionStore;
                passHasStencil = true;
            }
            ds->m_storage->lastUse = curSerial;
        }
    }
    pendingColorClear = pendingDepthClear = pendingStencilClear = false;
    enc = [cmd renderCommandEncoderWithDescriptor:pd];
    }   // @autoreleasepool
    [enc setFrontFacingWinding:MTLWindingClockwise];   // D3D CCW-cull default => CW is front
    boundPso = nil;
    boundDss = nil;
    for (int i = 0; i < kMaxTextures; i++) { boundTex[i] = nil; boundSamp[i] = nil; }
    dirty = ~0u;
    stats.renderPasses++;
    return true;
}

void D3D9MDeviceImpl::flushPendingClears() {
    if (pendingColorClear || pendingDepthClear || pendingStencilClear) {
        if (beginPass()) endPass();
        pendingColorClear = pendingDepthClear = pendingStencilClear = false;
    }
}

void D3D9MDeviceImpl::resetTargetsState() {
    // D3D9: SetRenderTarget(0, ...) resets the viewport and scissor rect to the full target.
    D3D9MSurface* r0 = rt[0];
    if (!r0 || !r0->m_storage) return;
    viewport.X = viewport.Y = 0;
    viewport.Width = r0->m_storage->levelWidth(r0->m_level);
    viewport.Height = r0->m_storage->levelHeight(r0->m_level);
    viewport.MinZ = 0.0f;
    viewport.MaxZ = 1.0f;
    scissor = RECT{0, 0, (LONG)viewport.Width, (LONG)viewport.Height};
    dirty |= D_VIEWPORT | D_SCISSOR | D_VSU;
}

// ---- internal pipelines (clear quads, blits, gamma) ----
static uint64_t internalKey(int kind, MTLPixelFormat color, MTLPixelFormat depth, bool stencil, uint32_t writeMask) {
    return (uint64_t)kind | (uint64_t)color << 4 | (uint64_t)depth << 20 | (uint64_t)stencil << 36 |
           (uint64_t)writeMask << 40;
}

static MTLRenderPipelineDescriptor* internalDescriptor(id<MTLLibrary> internalLib, int kind, MTLPixelFormat color,
                                                       MTLPixelFormat depth, bool stencil, uint32_t writeMask) {
    MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [internalLib newFunctionWithName:@"quad_vs"];
    pd.fragmentFunction = [internalLib newFunctionWithName:kind == 0 ? @"color_fs" : kind == 1 ? @"blit_fs" : @"gamma_fs"];
    pd.colorAttachments[0].pixelFormat = color;
    MTLColorWriteMask m = MTLColorWriteMaskNone;
    if (writeMask & 1) m |= MTLColorWriteMaskRed;
    if (writeMask & 2) m |= MTLColorWriteMaskGreen;
    if (writeMask & 4) m |= MTLColorWriteMaskBlue;
    if (writeMask & 8) m |= MTLColorWriteMaskAlpha;
    pd.colorAttachments[0].writeMask = m;
    pd.depthAttachmentPixelFormat = depth;
    pd.stencilAttachmentPixelFormat = stencil ? depth : MTLPixelFormatInvalid;
    return pd;
}

id<MTLRenderPipelineState> D3D9MDeviceImpl::internalPipeline(int kind, MTLPixelFormat color, MTLPixelFormat depth,
                                                             bool stencil, uint32_t writeMask) {
    const uint64_t key = internalKey(kind, color, depth, stencil, writeMask);
    auto it = internalPso.find(key);
    if (it != internalPso.end()) return it->second;
    if (internalPrewarm) {
        std::lock_guard<std::mutex> l(internalPrewarm->lock);
        auto p = internalPrewarm->ready.find(key);
        if (p != internalPrewarm->ready.end()) {
            internalPso[key] = p->second;
            return p->second;
        }
    }
    MTLRenderPipelineDescriptor* pd = internalDescriptor(internalLib, kind, color, depth, stencil, writeMask);
    NSError* e = nil;
    const CFTimeInterval t0 = CACurrentMediaTime();
    id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
    const double ms = (CACurrentMediaTime() - t0) * 1000.0;
    if (!ps) logf("internal pipeline: %s", e.localizedDescription.UTF8String);
    else logf("internal pipeline kind %d color %d depth %d stencil %d mask 0x%x built in the frame: %.2f ms", kind,
              (int)color, (int)depth, (int)stencil, writeMask, ms);
    internalPso[key] = ps;
    return ps;
}

// native port: the internal pipelines the game uses (the snapshot blit of refraction effects, the
// clear quads of partial clears, the gamma pass) built on Metal's compiler threads right after the
// device exists. Built at first use, the blit of a heat-haze / explosion particle effect took
// 30-170 ms in the frame of the first explosion of a match.
void D3D9MDeviceImpl::prewarmInternalPipelines() {
    if (getenv("D3D9M_NO_PIPELINE_PREWARM")) return;
    internalPrewarm = std::make_shared<D3D9MInternalPrewarm>();
    struct K { int kind; MTLPixelFormat color, depth; bool stencil; uint32_t mask; };
    const MTLPixelFormat colors[] = {MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA8Unorm};
    std::vector<K> keys;
    for (MTLPixelFormat c : colors) {
        keys.push_back({1, c, MTLPixelFormatInvalid, false, 0xF});   // StretchRect / snapshot blits
        keys.push_back({2, c, MTLPixelFormatInvalid, false, 0xF});   // Present (gamma)
        keys.push_back({0, c, MTLPixelFormatInvalid, false, 0xF});   // ColorFill / clear quads
        keys.push_back({0, c, MTLPixelFormatDepth32Float_Stencil8, true, 0xF});
        keys.push_back({0, c, MTLPixelFormatDepth32Float_Stencil8, true, 0x0});
        keys.push_back({0, c, MTLPixelFormatDepth32Float, false, 0xF});
        keys.push_back({0, c, MTLPixelFormatDepth32Float, false, 0x0});
    }
    std::shared_ptr<D3D9MInternalPrewarm> pw = internalPrewarm;
    for (const K& k : keys) {
        const uint64_t key = internalKey(k.kind, k.color, k.depth, k.stencil, k.mask);
        MTLRenderPipelineDescriptor* pd = internalDescriptor(internalLib, k.kind, k.color, k.depth, k.stencil, k.mask);
        [dev newRenderPipelineStateWithDescriptor:pd
                                completionHandler:^(id<MTLRenderPipelineState> ps, NSError*) {
                                    if (!ps) return;
                                    std::lock_guard<std::mutex> l(pw->lock);
                                    pw->ready[key] = ps;
                                }];
    }
}

// native port: the first blit of each kind and format a frame encodes. The driver compiles its blit
// program inside the encoding call of the first copyFromBuffer:toTexture: (a texture updated while
// the GPU still reads it: the HUD text cache), copyFromTexture:toTexture: (the frame snapshot of
// refraction effects) and generateMipmapsForTexture:, and the 1x1 texture unbound samplers of
// custom shaders read was made at the first such draw. In the frame of the first zombie explosion
// of a match that was about 3.5 ms (frameprof perf kill1, AGX ProgramKey and Objective-C method
// lookups under uploadRegion, StretchRect and nullTexture). Encoded once at device creation instead
// (a few milliseconds, not waited for); D3D9M_NO_PIPELINE_PREWARM=1 leaves it out like the pipelines.
void D3D9MDeviceImpl::warmFirstUseBlits() {
    @autoreleasepool {
        (void)nullTexture();
        id<MTLBlitCommandEncoder> be = blitEncoder();
        id<MTLBuffer> buf = [dev newBufferWithLength:1024 options:MTLResourceStorageModeShared];
        retire(buf, curSerial);   // R4: let go of on the API thread once the command buffer completed
        memset(buf.contents, 0, 1024);
        struct { MTLPixelFormat fmt; NSUInteger rowBytes; bool mips; } kinds[] = {
            {MTLPixelFormatR8Unorm, 8, false},       // A8 / L8 (the text cache)
            {MTLPixelFormatRG8Unorm, 16, false},     // A8L8
            {MTLPixelFormatBGRA8Unorm, 32, true},    // A8R8G8B8 / X8R8G8B8 and the converted formats
            {MTLPixelFormatRGBA8Unorm, 32, true},
            {MTLPixelFormatBC1_RGBA, 16, false},     // DXT1 (2 blocks per row)
            {MTLPixelFormatBC2_RGBA, 32, false},     // DXT3
            {MTLPixelFormatBC3_RGBA, 32, false},     // DXT5
        };
        for (const auto& k : kinds) {
            MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:k.fmt width:8 height:8
                                                                                      mipmapped:k.mips ? YES : NO];
            td.usage = MTLTextureUsageShaderRead;
            td.storageMode = MTLStorageModeShared;
            id<MTLTexture> a = [dev newTextureWithDescriptor:td];
            id<MTLTexture> b = [dev newTextureWithDescriptor:td];
            if (!a || !b) continue;
            retire(a, curSerial);
            retire(b, curSerial);
            const bool bc = k.fmt == MTLPixelFormatBC1_RGBA || k.fmt == MTLPixelFormatBC2_RGBA || k.fmt == MTLPixelFormatBC3_RGBA;
            [be copyFromBuffer:buf
                       sourceOffset:0
                  sourceBytesPerRow:k.rowBytes
                sourceBytesPerImage:k.rowBytes * (bc ? 2 : 8)
                         sourceSize:MTLSizeMake(8, 8, 1)
                          toTexture:a
                   destinationSlice:0
                   destinationLevel:0
                  destinationOrigin:MTLOriginMake(0, 0, 0)];
            [be copyFromTexture:a sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(8, 8, 1)
                      toTexture:b destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
            if (k.mips) [be generateMipmapsForTexture:a];
        }
        [be endEncoding];
        submit(false, false);
    }
}

void D3D9MDeviceImpl::drawQuadInPass(int kind, const float dst[4], const float src[4], const float color[4], float depth,
                                     id<MTLTexture> srcTex, id<MTLSamplerState> smp) {
    struct { float dst[4], src[4], color[4], depth[4]; } q;
    memcpy(q.dst, dst, 16);
    if (src) memcpy(q.src, src, 16);
    else { q.src[0] = 0; q.src[1] = 0; q.src[2] = 1; q.src[3] = 1; }
    if (color) memcpy(q.color, color, 16);
    else memset(q.color, 0, 16);
    q.depth[0] = depth;
    q.depth[1] = q.depth[2] = q.depth[3] = 0;
    [enc setVertexBytes:&q length:sizeof q atIndex:0];
    [enc setFragmentBytes:&q length:sizeof q atIndex:0];
    if (srcTex) {
        [enc setFragmentTexture:srcTex atIndex:0];
        [enc setFragmentSamplerState:smp atIndex:0];
        boundTex[0] = nil;
        boundSamp[0] = nil;
    }
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    boundPso = nil;
    boundDss = nil;
    dirty = ~0u;
}

// =============================================================================================
// creation / destruction
// =============================================================================================
static void setDefaultStates(D3D9MDeviceImpl* I) {
    DWORD* rs = I->rs;
    memset(rs, 0, sizeof I->rs);
    rs[D3DRS_ZENABLE] = I->pp.EnableAutoDepthStencil ? D3DZB_TRUE : D3DZB_FALSE;
    rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
    rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
    rs[D3DRS_ZWRITEENABLE] = TRUE;
    rs[D3DRS_LASTPIXEL] = TRUE;
    rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
    rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
    rs[D3DRS_CULLMODE] = D3DCULL_CCW;
    rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
    rs[D3DRS_FOGEND] = asDword(1.0f);
    rs[D3DRS_FOGDENSITY] = asDword(1.0f);
    rs[D3DRS_STENCILFAIL] = rs[D3DRS_STENCILZFAIL] = rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
    rs[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
    rs[D3DRS_STENCILMASK] = rs[D3DRS_STENCILWRITEMASK] = 0xFFFFFFFF;
    rs[D3DRS_TEXTUREFACTOR] = 0xFFFFFFFF;
    rs[D3DRS_CLIPPING] = TRUE;
    rs[D3DRS_LIGHTING] = TRUE;
    rs[D3DRS_COLORVERTEX] = TRUE;
    rs[D3DRS_LOCALVIEWER] = TRUE;
    rs[D3DRS_DIFFUSEMATERIALSOURCE] = D3DMCS_COLOR1;
    rs[D3DRS_SPECULARMATERIALSOURCE] = D3DMCS_COLOR2;
    rs[D3DRS_AMBIENTMATERIALSOURCE] = D3DMCS_MATERIAL;
    rs[D3DRS_EMISSIVEMATERIALSOURCE] = D3DMCS_MATERIAL;
    rs[D3DRS_POINTSIZE] = asDword(1.0f);
    rs[D3DRS_POINTSIZE_MIN] = asDword(1.0f);
    rs[D3DRS_POINTSIZE_MAX] = asDword(64.0f);
    rs[D3DRS_POINTSCALE_A] = asDword(1.0f);
    rs[D3DRS_MULTISAMPLEANTIALIAS] = TRUE;
    rs[D3DRS_MULTISAMPLEMASK] = 0xFFFFFFFF;
    rs[D3DRS_COLORWRITEENABLE] = rs[D3DRS_COLORWRITEENABLE1] = rs[D3DRS_COLORWRITEENABLE2] =
        rs[D3DRS_COLORWRITEENABLE3] = 0xF;
    rs[D3DRS_BLENDOP] = rs[D3DRS_BLENDOPALPHA] = D3DBLENDOP_ADD;
    rs[D3DRS_CCW_STENCILFAIL] = rs[D3DRS_CCW_STENCILZFAIL] = rs[D3DRS_CCW_STENCILPASS] = D3DSTENCILOP_KEEP;
    rs[D3DRS_CCW_STENCILFUNC] = D3DCMP_ALWAYS;
    rs[D3DRS_BLENDFACTOR] = 0xFFFFFFFF;
    rs[D3DRS_SRCBLENDALPHA] = D3DBLEND_ONE;
    rs[D3DRS_DESTBLENDALPHA] = D3DBLEND_ZERO;
    for (int s = 0; s < kMaxStages; s++) {
        DWORD* t = I->tss[s];
        memset(t, 0, sizeof I->tss[s]);
        t[D3DTSS_COLOROP] = s == 0 ? D3DTOP_MODULATE : D3DTOP_DISABLE;
        t[D3DTSS_COLORARG1] = D3DTA_TEXTURE;
        t[D3DTSS_COLORARG2] = D3DTA_CURRENT;
        t[D3DTSS_ALPHAOP] = s == 0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
        t[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
        t[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
        t[D3DTSS_TEXCOORDINDEX] = (DWORD)s;
        t[D3DTSS_COLORARG0] = t[D3DTSS_ALPHAARG0] = t[D3DTSS_RESULTARG] = D3DTA_CURRENT;
    }
    for (int s = 0; s < kMaxTextures; s++) {
        DWORD* p = I->samp[s];
        memset(p, 0, sizeof I->samp[s]);
        p[D3DSAMP_ADDRESSU] = p[D3DSAMP_ADDRESSV] = p[D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
        p[D3DSAMP_MAGFILTER] = p[D3DSAMP_MINFILTER] = D3DTEXF_POINT;
        p[D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
        p[D3DSAMP_MAXANISOTROPY] = 1;
    }
    for (auto& w : I->world) identity(w);
    identity(I->view);
    identity(I->proj);
    for (auto& t : I->texMat) identity(t);
    I->maxWorldIndex = 0;
    memset(&I->material, 0, sizeof I->material);
    for (int i = 0; i < 256; i++) {
        WORD v = (WORD)(i * 257);
        I->gamma.red[i] = I->gamma.green[i] = I->gamma.blue[i] = v;
    }
    I->gammaIdentity = true;
    I->resetTargetsState();
    I->dirty = ~0u;
}

HRESULT D3D9MCreateDevice(const D3D9MCreateParams* params, D3D9MDevice** ppDevice) {
    if (!params || !ppDevice) return D3DERR_INVALIDCALL;
    initRsDirty();
    *ppDevice = nullptr;
    D3D9MDeviceImpl* I = new D3D9MDeviceImpl;
    I->dev = params->metalDevice ? (__bridge id<MTLDevice>)params->metalDevice : MTLCreateSystemDefaultDevice();
    if (!I->dev) {
        delete I;
        return D3DERR_NOTAVAILABLE;
    }
    I->queue = [I->dev newCommandQueueWithMaxCommandBufferCount:64];
    I->pp = params->pp;
    if (!I->pp.BackBufferWidth) I->pp.BackBufferWidth = 800;
    if (!I->pp.BackBufferHeight) I->pp.BackBufferHeight = 600;
    if (I->pp.BackBufferFormat == D3DFMT_UNKNOWN) I->pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    I->cp.AdapterOrdinal = 0;
    I->cp.DeviceType = D3DDEVTYPE_HAL;
    I->cp.hFocusWindow = I->pp.hDeviceWindow;
    I->cp.BehaviorFlags = params->behaviorFlags;
    I->multithreaded = (params->behaviorFlags & D3DCREATE_MULTITHREADED) != 0;   // R16
    I->frameSem = dispatch_semaphore_create(kFramesInFlight);
    I->ring.init(I->dev);
    D3D9MDevice* d = new D3D9MDevice(I);
    I->self = d;

    NSError* e = nil;
    I->internalLib = [I->dev newLibraryWithSource:@(internalShaderSource()) options:compileOptions(true) error:&e];
    if (!I->internalLib) {
        logf("internal shaders: %s", e.localizedDescription.UTF8String);
        d->Release();
        return D3DERR_DRIVERINTERNALERROR;
    }
    MTLDepthStencilDescriptor* dd = [MTLDepthStencilDescriptor new];
    I->dssDisabled = [I->dev newDepthStencilStateWithDescriptor:dd];
    MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
    sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear;
    I->linearClamp = [I->dev newSamplerStateWithDescriptor:sd];
    sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterNearest;
    I->pointClamp = [I->dev newSamplerStateWithDescriptor:sd];
    I->prewarmInternalPipelines();
    if (!getenv("D3D9M_NO_PIPELINE_PREWARM")) I->warmFirstUseBlits();

    HRESULT hr = D3D_OK;
    I->backBuffer = createStandaloneSurface(d, I->pp.BackBufferWidth, I->pp.BackBufferHeight, D3DUSAGE_RENDERTARGET,
                                            I->pp.BackBufferFormat, D3DPOOL_DEFAULT, &hr);
    if (!I->backBuffer) {
        d->Release();
        return hr;
    }
    if (I->pp.EnableAutoDepthStencil) {
        D3DFORMAT df = I->pp.AutoDepthStencilFormat ? I->pp.AutoDepthStencilFormat : D3DFMT_D24S8;
        I->autoDepth = createStandaloneSurface(d, I->pp.BackBufferWidth, I->pp.BackBufferHeight, D3DUSAGE_DEPTHSTENCIL,
                                               df, D3DPOOL_DEFAULT, &hr);
    }
    setRef(I->rt[0], I->backBuffer);
    setRef(I->ds, I->autoDepth);
    if (params->metalLayer) d->SetMetalLayer(params->metalLayer);
    setDefaultStates(I);
    *ppDevice = d;
    return D3D_OK;
}

D3D9MDevice::~D3D9MDevice() {
    D3D9MDeviceImpl* I = m;
    if (!I) return;
    I->cancelPrewarm();
    {
        D3D9MApiLock lock(I);   // R16: released before the impl (and its mutex) goes away
        I->flushPendingClears();
        I->submit(true, I->frameStarted);   // an unfinished frame still owes its semaphore signal
        I->waitSerial(I->serialCounter);
        // libdispatch traps when a semaphore is destroyed below its initial value: wait until
        // every in-flight frame's completion handler has signalled, then restore the count.
        for (int i = 0; i < kFramesInFlight; i++) dispatch_semaphore_wait(I->frameSem, DISPATCH_TIME_FOREVER);
        for (int i = 0; i < kFramesInFlight; i++) dispatch_semaphore_signal(I->frameSem);
        for (auto& r : I->rt) setRef(r, (D3D9MSurface*)nullptr);
        setRef(I->ds, (D3D9MSurface*)nullptr);
        for (auto& t : I->tex) setRef(t, (D3D9MBaseTexture*)nullptr);
        for (auto& s : I->streams) setRef(s.vb, (D3D9MVertexBuffer*)nullptr);
        setRef(I->ib, (D3D9MIndexBuffer*)nullptr);
        setRef(I->decl, (D3D9MVertexDeclaration*)nullptr);
        setRef(I->vs, (D3D9MVertexShader*)nullptr);
        setRef(I->ps, (D3D9MPixelShader*)nullptr);
        setRef(I->custom, (D3D9MCustomPipeline*)nullptr);
        if (I->backBuffer) I->backBuffer->Release();
        if (I->autoDepth) I->autoDepth->Release();
        if (!I->graveyard.empty()) {
            // R4: one more (empty) command buffer through the completion queue, so it has let go of
            // everything the last real one used, then drop the deferred releases here
            @autoreleasepool {
                id<MTLCommandBuffer> c = [I->queue commandBuffer];
                [c commit];
                [c waitUntilCompleted];
                I->graveyard.clear();
            }
        }
    }
    delete I;
    m = nullptr;
}

void D3D9MDevice::SetMetalLayer(void* layer) {
    D3D9M_API_LOCK(this);
    m->layer = (__bridge CAMetalLayer*)layer;
    m->pendingDrawable = nil;   // (a drawable of the old layer or size is not presented)
    const char* lowLatency = getenv("D3D9M_LOW_LATENCY");
    m->lowLatency = !(lowLatency && !strcmp(lowLatency, "0"));
    const char* lateLatch = getenv("D3D9M_LATE_LATCH");
    m->latch.on = m->lowLatency && !(lateLatch && !strcmp(lateLatch, "0"));
    if (m->layer) {
        m->layer.device = m->dev;
        m->layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        m->layer.framebufferOnly = YES;
        m->layer.maximumDrawableCount = m->lowLatency ? 2 : 3;
        const char* tracePath = getenv("D3D9M_PRESENT_TRACE");
        if (!m->presentTrace && tracePath && *tracePath)
            m->presentTrace = std::make_shared<D3D9MPresentTrace>(tracePath);
        m->layer.displaySyncEnabled = m->pp.PresentationInterval != (UINT)D3DPRESENT_INTERVAL_IMMEDIATE;
    }
}

void* D3D9MDevice::GetMetalDevice() { D3D9M_API_LOCK(this); return (__bridge void*)m->dev; }
void* D3D9MDevice::GetSurfaceMetalTexture(D3D9MSurface* s) { D3D9M_API_LOCK(this); return s && s->m_storage ? (__bridge void*)s->m_storage->tex : nullptr; }
void* D3D9MDevice::GetTextureMetalTexture(D3D9MBaseTexture* t) { D3D9M_API_LOCK(this); return t && t->m_storage ? (__bridge void*)t->m_storage->tex : nullptr; }
void D3D9MDevice::GetStats(D3D9MStats* out) {
    D3D9M_API_LOCK(this);
    m->stats.pipelineCacheSize = m->psoCache.size();
    m->stats.ringBytesThisFrame = m->ring.bytesThisFrame();
    m->stats.prewarmedPipelines = m->prewarm ? m->prewarm->built.load() : 0;
    m->stats.gpuSeconds = m->gpuNanoseconds.load(std::memory_order_relaxed) * 1e-9;
    m->stats.gpuCompletedBuffers = m->gpuCompletedBuffers.load(std::memory_order_relaxed);
    if (out) *out = m->stats;
}
void D3D9MDevice::ResetStats() {
    D3D9M_API_LOCK(this);
    memset(&m->stats, 0, sizeof m->stats);
    m->gpuNanoseconds.store(0, std::memory_order_relaxed);
    m->gpuCompletedBuffers.store(0, std::memory_order_relaxed);
}
void D3D9MDevice::Flush(bool wait) {
    D3D9M_API_LOCK(this);
    m->flushPendingClears();
    m->submit(wait, false);
}
void D3D9MDevice::SetShaderDump(bool on) { D3D9M_API_LOCK(this); m->dumpShaders = on; }

// =============================================================================================
// simple IDirect3DDevice9 methods
// =============================================================================================
HRESULT D3D9MDevice::TestCooperativeLevel() { D3D9M_API_LOCK(this); return D3D_OK; }
UINT D3D9MDevice::GetAvailableTextureMem() {
    D3D9M_API_LOCK(this);
    uint64_t v = m->dev.recommendedMaxWorkingSetSize;
    return (UINT)std::min<uint64_t>(v ? v : (1ull << 31), 0xFFF00000ull);
}
HRESULT D3D9MDevice::EvictManagedResources() { D3D9M_API_LOCK(this); return D3D_OK; }
HRESULT D3D9MDevice::GetDirect3D(D3D9MDirect3D** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = Direct3DCreate9(D3D_SDK_VERSION);
    return D3D_OK;
}

HRESULT D3D9MDevice::GetDeviceCaps(D3DCAPS9* c) {
    D3D9M_API_LOCK(this);
    if (!c) return D3DERR_INVALIDCALL;
    D3D9MFillCaps(c);
    return D3D_OK;
}

void D3D9MFillCaps(D3DCAPS9* c) {
    memset(c, 0, sizeof *c);
    c->DeviceType = D3DDEVTYPE_HAL;
    c->Caps2 = D3DCAPS2_FULLSCREENGAMMA | D3DCAPS2_CANMANAGERESOURCE | D3DCAPS2_DYNAMICTEXTURES | D3DCAPS2_CANAUTOGENMIPMAP;
    c->PresentationIntervals = D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_IMMEDIATE;
    c->DevCaps = D3DDEVCAPS_EXECUTESYSTEMMEMORY | D3DDEVCAPS_EXECUTEVIDEOMEMORY | D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |
                 D3DDEVCAPS_TLVERTEXVIDEOMEMORY | D3DDEVCAPS_TEXTURESYSTEMMEMORY | D3DDEVCAPS_TEXTUREVIDEOMEMORY |
                 D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_CANRENDERAFTERFLIP | D3DDEVCAPS_DRAWPRIMITIVES2 |
                 D3DDEVCAPS_DRAWPRIMITIVES2EX | D3DDEVCAPS_HWTRANSFORMANDLIGHT | D3DDEVCAPS_HWRASTERIZATION |
                 D3DDEVCAPS_PUREDEVICE;
    c->PrimitiveMiscCaps = D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW |
                           D3DPMISCCAPS_COLORWRITEENABLE | D3DPMISCCAPS_CLIPTLVERTS | D3DPMISCCAPS_TSSARGTEMP |
                           D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_PERSTAGECONSTANT | D3DPMISCCAPS_FOGANDSPECULARALPHA |
                           D3DPMISCCAPS_SEPARATEALPHABLEND;
    c->RasterCaps = D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGTABLE |
                    D3DPRASTERCAPS_FOGRANGE | D3DPRASTERCAPS_ANISOTROPY | D3DPRASTERCAPS_WFOG | D3DPRASTERCAPS_ZFOG |
                    D3DPRASTERCAPS_COLORPERSPECTIVE | D3DPRASTERCAPS_SCISSORTEST | D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS |
                    D3DPRASTERCAPS_DEPTHBIAS | D3DPRASTERCAPS_MIPMAPLODBIAS;
    c->ZCmpCaps = c->AlphaCmpCaps = 0xFF;
    c->SrcBlendCaps = c->DestBlendCaps = 0x3FFF;
    c->ShadeCaps = D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB | D3DPSHADECAPS_ALPHAGOURAUDBLEND |
                   D3DPSHADECAPS_FOGGOURAUD;
    c->TextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_PROJECTED |
                     D3DPTEXTURECAPS_CUBEMAP | D3DPTEXTURECAPS_MIPMAP | D3DPTEXTURECAPS_MIPCUBEMAP;
    c->TextureFilterCaps = c->CubeTextureFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR |
                                                      D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MIPFPOINT |
                                                      D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MAGFPOINT |
                                                      D3DPTFILTERCAPS_MAGFLINEAR | D3DPTFILTERCAPS_MAGFANISOTROPIC;
    c->TextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_MIRROR | D3DPTADDRESSCAPS_CLAMP |
                            D3DPTADDRESSCAPS_BORDER | D3DPTADDRESSCAPS_INDEPENDENTUV | D3DPTADDRESSCAPS_MIRRORONCE;
    c->LineCaps = D3DLINECAPS_TEXTURE | D3DLINECAPS_ZTEST | D3DLINECAPS_BLEND | D3DLINECAPS_ALPHACMP | D3DLINECAPS_FOG;
    c->MaxTextureWidth = c->MaxTextureHeight = 16384;
    c->MaxTextureRepeat = 8192;
    c->MaxTextureAspectRatio = 16384;
    c->MaxAnisotropy = 16;
    c->MaxVertexW = 1e10f;
    c->GuardBandLeft = c->GuardBandTop = -32768.0f;
    c->GuardBandRight = c->GuardBandBottom = 32768.0f;
    c->StencilCaps = 0x1FF;
    c->FVFCaps = 8 | D3DFVFCAPS_PSIZE;
    c->TextureOpCaps = 0x03FFFFFF;
    c->MaxTextureBlendStages = kMaxStages;
    c->MaxSimultaneousTextures = kMaxStages;
    c->VertexProcessingCaps = D3DVTXPCAPS_TEXGEN | D3DVTXPCAPS_MATERIALSOURCE7 | D3DVTXPCAPS_DIRECTIONALLIGHTS |
                              D3DVTXPCAPS_POSITIONALLIGHTS | D3DVTXPCAPS_LOCALVIEWER;
    c->MaxActiveLights = kMaxLights;
    c->MaxUserClipPlanes = 0;
    c->MaxVertexBlendMatrices = 4;
    c->MaxVertexBlendMatrixIndex = kMaxPaletteMatrices - 1;
    c->MaxPointSize = 256.0f;
    c->MaxPrimitiveCount = 0xFFFFFF;
    c->MaxVertexIndex = 0xFFFFFF;
    c->MaxStreams = kMaxStreams;
    c->MaxStreamStride = 255;
    c->VertexShaderVersion = D3DVS_VERSION(2, 0);
    c->MaxVertexShaderConst = 256;
    c->PixelShaderVersion = D3DPS_VERSION(2, 0);
    c->PixelShader1xMaxValue = 8.0f;
    c->DevCaps2 = D3DDEVCAPS2_STREAMOFFSET | D3DDEVCAPS2_CAN_STRETCHRECT_FROM_TEXTURES;
    c->NumberOfAdaptersInGroup = 1;
    c->DeclTypes = 0x3FF;
    c->NumSimultaneousRTs = kMaxRenderTargets;
    c->StretchRectFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFPOINT |
                               D3DPTFILTERCAPS_MAGFLINEAR;
    c->VS20Caps.NumTemps = 12;
    c->PS20Caps.NumTemps = 12;
    c->PS20Caps.NumInstructionSlots = 96;
}

HRESULT D3D9MDevice::GetDisplayMode(UINT, D3DDISPLAYMODE* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    p->Width = m->pp.BackBufferWidth;
    p->Height = m->pp.BackBufferHeight;
    p->RefreshRate = 60;
    p->Format = D3DFMT_X8R8G8B8;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    *p = m->cp;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetCursorProperties(UINT, UINT, D3D9MSurface*) { D3D9M_API_LOCK(this); return D3D_OK; }
void D3D9MDevice::SetCursorPosition(int, int, DWORD) { D3D9M_API_LOCK(this);}
D3D9M_BOOL D3D9MDevice::ShowCursor(D3D9M_BOOL) { D3D9M_API_LOCK(this); return FALSE; }
HRESULT D3D9MDevice::CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS*, D3D9MSwapChain** pp) {
    D3D9M_API_LOCK(this);
    if (pp) *pp = nullptr;
    return D3DERR_NOTAVAILABLE;
}
HRESULT D3D9MDevice::GetSwapChain(UINT, D3D9MSwapChain** pp) {
    D3D9M_API_LOCK(this);
    if (pp) *pp = nullptr;
    return D3DERR_NOTAVAILABLE;
}

HRESULT D3D9MDevice::Reset(D3DPRESENT_PARAMETERS* pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    D3D9MDeviceImpl* I = m;
    Flush(true);
    I->pp.BackBufferWidth = pp->BackBufferWidth ? pp->BackBufferWidth : I->pp.BackBufferWidth;
    I->pp.BackBufferHeight = pp->BackBufferHeight ? pp->BackBufferHeight : I->pp.BackBufferHeight;
    if (pp->BackBufferFormat != D3DFMT_UNKNOWN) I->pp.BackBufferFormat = pp->BackBufferFormat;
    I->pp.EnableAutoDepthStencil = pp->EnableAutoDepthStencil;
    I->pp.AutoDepthStencilFormat = pp->AutoDepthStencilFormat;
    I->pp.PresentationInterval = pp->PresentationInterval;
    I->pp.Windowed = pp->Windowed;   // R3: the gamma ramp applies to full-screen swap chains only
    pp->BackBufferWidth = I->pp.BackBufferWidth;
    pp->BackBufferHeight = I->pp.BackBufferHeight;
    // Reset unbinds everything (D3D9 semantics).
    for (auto& r : I->rt) setRef(r, (D3D9MSurface*)nullptr);
    setRef(I->ds, (D3D9MSurface*)nullptr);
    for (auto& t : I->tex) setRef(t, (D3D9MBaseTexture*)nullptr);
    for (auto& s : I->streams) { setRef(s.vb, (D3D9MVertexBuffer*)nullptr); s = {}; }
    setRef(I->ib, (D3D9MIndexBuffer*)nullptr);
    if (I->backBuffer) I->backBuffer->Release();
    if (I->autoDepth) I->autoDepth->Release();
    I->autoDepth = nullptr;
    I->retire(I->frontBuffer, I->serialCounter);   // R4: deferred release
    I->frontBuffer = nil;
    for (auto& kv : I->scratchDepth) I->retire(kv.second, I->serialCounter);
    I->scratchDepth.clear();
    HRESULT hr = D3D_OK;
    I->backBuffer = createStandaloneSurface(this, I->pp.BackBufferWidth, I->pp.BackBufferHeight, D3DUSAGE_RENDERTARGET,
                                            I->pp.BackBufferFormat, D3DPOOL_DEFAULT, &hr);
    if (!I->backBuffer) return hr;
    if (I->pp.EnableAutoDepthStencil)
        I->autoDepth = createStandaloneSurface(this, I->pp.BackBufferWidth, I->pp.BackBufferHeight,
                                               D3DUSAGE_DEPTHSTENCIL, I->pp.AutoDepthStencilFormat, D3DPOOL_DEFAULT, &hr);
    setRef(I->rt[0], I->backBuffer);
    setRef(I->ds, I->autoDepth);
    setDefaultStates(I);
    if (I->layer) SetMetalLayer((__bridge void*)I->layer);
    return D3D_OK;
}

HRESULT D3D9MDevice::GetBackBuffer(UINT, UINT, D3DBACKBUFFER_TYPE, D3D9MSurface** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m->backBuffer;
    m->backBuffer->AddRef();
    return D3D_OK;
}
HRESULT D3D9MDevice::GetRasterStatus(UINT, D3DRASTER_STATUS* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    p->InVBlank = FALSE;
    p->ScanLine = 0;
    return D3D_OK;
}

void D3D9MDevice::SetGammaRamp(UINT, DWORD, CONST D3DGAMMARAMP* r) {
    D3D9M_API_LOCK(this);
    if (!r) return;
    m->gamma = *r;
    bool id = true;
    for (int i = 0; i < 256 && id; i++) {
        const int e = i * 257;
        if (abs((int)r->red[i] - e) > 256 || abs((int)r->green[i] - e) > 256 || abs((int)r->blue[i] - e) > 256) id = false;
    }
    m->gammaIdentity = id;
}
void D3D9MDevice::GetGammaRamp(UINT, D3DGAMMARAMP* r) {
    D3D9M_API_LOCK(this);
    if (r) *r = m->gamma;
}

// =============================================================================================
// resource creation
// =============================================================================================
HRESULT D3D9MDevice::CreateTexture(UINT W, UINT H, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool,
                                   D3D9MTexture** pp, HANDLE*) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = nullptr;
    HRESULT hr;
    D3D9MTexStorage* st = createStorage(this, D3DRTYPE_TEXTURE, W, H, Levels, 1, Usage, Format, Pool, &hr);
    if (!st) return hr;
    D3D9MTexture* t = new D3D9MTexture;
    t->m_device = this;
    t->m_storage = st;
    *pp = t;
    return D3D_OK;
}

HRESULT D3D9MDevice::CreateVolumeTexture(UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, D3D9MVolumeTexture** pp,
                                         HANDLE*) {
    D3D9M_API_LOCK(this);
    if (pp) *pp = nullptr;
    return D3DERR_NOTAVAILABLE;
}

HRESULT D3D9MDevice::CreateCubeTexture(UINT Edge, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool,
                                       D3D9MCubeTexture** pp, HANDLE*) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = nullptr;
    HRESULT hr;
    D3D9MTexStorage* st = createStorage(this, D3DRTYPE_CUBETEXTURE, Edge, Edge, Levels, 6, Usage, Format, Pool, &hr);
    if (!st) return hr;
    D3D9MCubeTexture* t = new D3D9MCubeTexture;
    t->m_device = this;
    t->m_storage = st;
    *pp = t;
    return D3D_OK;
}

HRESULT D3D9MDevice::CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, D3DPOOL Pool, D3D9MVertexBuffer** pp, HANDLE*) {
    D3D9M_API_LOCK(this);
    if (!pp || !Length) return D3DERR_INVALIDCALL;
    D3D9MVertexBuffer* vb = new D3D9MVertexBuffer;
    vb->m_device = this;
    vb->m_buf = createBuffer(this, Length, Usage, Pool);
    vb->m_buf->fvf = FVF;
    vb->m_buf->format = D3DFMT_VERTEXDATA;
    *pp = vb;
    return D3D_OK;
}

HRESULT D3D9MDevice::CreateIndexBuffer(UINT Length, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, D3D9MIndexBuffer** pp, HANDLE*) {
    D3D9M_API_LOCK(this);
    if (!pp || !Length || (Format != D3DFMT_INDEX16 && Format != D3DFMT_INDEX32)) return D3DERR_INVALIDCALL;
    D3D9MIndexBuffer* ib = new D3D9MIndexBuffer;
    ib->m_device = this;
    ib->m_buf = createBuffer(this, Length, Usage, Pool);
    ib->m_buf->format = Format;
    *pp = ib;
    return D3D_OK;
}

HRESULT D3D9MDevice::CreateRenderTarget(UINT W, UINT H, D3DFORMAT Format, D3DMULTISAMPLE_TYPE, DWORD, D3D9M_BOOL Lockable,
                                        D3D9MSurface** pp, HANDLE*) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    HRESULT hr;
    *pp = createStandaloneSurface(this, W, H, D3DUSAGE_RENDERTARGET, Format, D3DPOOL_DEFAULT, &hr);
    if (*pp) (*pp)->m_storage->lockable = Lockable != FALSE || true;
    return *pp ? D3D_OK : hr;
}

HRESULT D3D9MDevice::CreateDepthStencilSurface(UINT W, UINT H, D3DFORMAT Format, D3DMULTISAMPLE_TYPE, DWORD, D3D9M_BOOL,
                                               D3D9MSurface** pp, HANDLE*) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    const FormatInfo* fi = formatInfo(Format);
    if (!fi || !fi->depth) return D3DERR_INVALIDCALL;
    HRESULT hr;
    *pp = createStandaloneSurface(this, W, H, D3DUSAGE_DEPTHSTENCIL, Format, D3DPOOL_DEFAULT, &hr);
    return *pp ? D3D_OK : hr;
}

HRESULT D3D9MDevice::CreateOffscreenPlainSurface(UINT W, UINT H, D3DFORMAT Format, D3DPOOL Pool, D3D9MSurface** pp, HANDLE*) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    HRESULT hr;
    *pp = createStandaloneSurface(this, W, H, 0, Format, Pool, &hr);
    return *pp ? D3D_OK : hr;
}

HRESULT D3D9MDevice::CreateVertexDeclaration(CONST D3DVERTEXELEMENT9* el, D3D9MVertexDeclaration** pp) {
    D3D9M_API_LOCK(this);
    if (!el || !pp) return D3DERR_INVALIDCALL;
    D3D9MVertexDeclaration* d = new D3D9MVertexDeclaration;
    d->m_device = this;
    UINT n = 0;
    while (el[n].Stream != 0xFF && n < MAXD3DDECLLENGTH) n++;
    memcpy(d->m_elements, el, sizeof(D3DVERTEXELEMENT9) * n);
    d->m_elements[n] = D3DVERTEXELEMENT9 D3DDECL_END();
    d->m_count = n;
    *pp = d;
    return D3D_OK;
}

static HRESULT createShader(D3D9MDevice* dev, const DWORD* code, D3D9MShaderBase* s) {
    // Bytecode length: scan to the END token, skipping comment blocks.
    UINT n = 1;
    if (code) {
        while (n < (1u << 20)) {
            DWORD t = code[n];
            if (t == 0x0000FFFF) { n++; break; }
            if ((t & 0xFFFF) == 0xFFFE) n += 1 + ((t >> 16) & 0x7FFF);
            else n++;
        }
    }
    s->m_device = dev;
    s->m_codeSize = code ? n * 4 : 0;
    s->m_code = new DWORD[n];
    if (code) memcpy(s->m_code, code, n * 4);
    uint64_t h = 1469598103934665603ull;
    for (UINT i = 0; i < s->m_codeSize; i++) h = (h ^ ((const uint8_t*)s->m_code)[i]) * 1099511628211ull;
    s->m_hash = h;
    return D3D_OK;
}

HRESULT D3D9MDevice::CreateVertexShader(CONST DWORD* f, D3D9MVertexShader** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    D3D9MVertexShader* s = new D3D9MVertexShader;
    createShader(this, f, s);
    attachShaderReplacement(this, s, false);
    *pp = s;
    return D3D_OK;
}
HRESULT D3D9MDevice::CreatePixelShader(CONST DWORD* f, D3D9MPixelShader** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    D3D9MPixelShader* s = new D3D9MPixelShader;
    createShader(this, f, s);
    attachShaderReplacement(this, s, true);
    *pp = s;
    return D3D_OK;
}

HRESULT D3D9MDevice::CreateQuery(D3DQUERYTYPE Type, D3D9MQuery** pp) {
    D3D9M_API_LOCK(this);
    switch (Type) {
        case D3DQUERYTYPE_EVENT:
        case D3DQUERYTYPE_OCCLUSION:
        case D3DQUERYTYPE_TIMESTAMP:
        case D3DQUERYTYPE_TIMESTAMPDISJOINT:
        case D3DQUERYTYPE_TIMESTAMPFREQ: break;
        default: return D3DERR_NOTAVAILABLE;
    }
    if (!pp) return D3D_OK;   // support check
    D3D9MQuery* q = new D3D9MQuery;
    q->m_device = this;
    q->m_type = Type;
    *pp = q;
    return D3D_OK;
}

// =============================================================================================
// targets
// =============================================================================================
// Debugging render-to-texture: D3D9M_DUMP_RT=<prefix> writes every off-screen render target 0 to
// <prefix>_<n>.png when it stops being the render target (the first 64 times).
static void dumpRenderTarget(D3D9MDevice* d, D3D9MSurface* s) {
    static const char* prefix = getenv("D3D9M_DUMP_RT");
    static int count = 0;
    if (!prefix || !s || s == d->m->backBuffer || count >= 64) return;
    char path[1024];
    snprintf(path, sizeof path, "%s_%02d.png", prefix, count++);
    if (FAILED(D3DXSaveSurfaceToFileA(path, D3DXIFF_PNG, s, nullptr, nullptr))) logf("D3D9M_DUMP_RT: %s failed", path);
}

HRESULT D3D9MDevice::SetRenderTarget(DWORD idx, D3D9MSurface* s) {
    D3D9M_API_LOCK(this);
    if (idx >= (DWORD)kMaxRenderTargets || (idx == 0 && !s)) return D3DERR_INVALIDCALL;
    if (m->rt[idx] == s) {
        if (idx == 0) m->resetTargetsState();
        return D3D_OK;
    }
    m->flushPendingClears();
    m->endPass();
    if (idx == 0) dumpRenderTarget(this, m->rt[0]);
    setRef(m->rt[idx], s);
    if (idx == 0) m->resetTargetsState();
    m->dirty = ~0u;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetRenderTarget(DWORD idx, D3D9MSurface** pp) {
    D3D9M_API_LOCK(this);
    if (!pp || idx >= (DWORD)kMaxRenderTargets) return D3DERR_INVALIDCALL;
    *pp = m->rt[idx];
    if (!*pp) return D3DERR_NOTFOUND;
    (*pp)->AddRef();
    return D3D_OK;
}
HRESULT D3D9MDevice::SetDepthStencilSurface(D3D9MSurface* s) {
    D3D9M_API_LOCK(this);
    if (m->ds == s) return D3D_OK;
    m->flushPendingClears();
    m->endPass();
    setRef(m->ds, s);
    m->dirty = ~0u;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetDepthStencilSurface(D3D9MSurface** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m->ds;
    if (!*pp) return D3DERR_NOTFOUND;
    (*pp)->AddRef();
    return D3D_OK;
}
HRESULT D3D9MDevice::BeginScene() {
    D3D9M_API_LOCK(this);
    if (m->inScene) return D3DERR_INVALIDCALL;
    m->inScene = true;
    return D3D_OK;
}
HRESULT D3D9MDevice::EndScene() {
    D3D9M_API_LOCK(this);
    if (!m->inScene) return D3DERR_INVALIDCALL;
    m->inScene = false;
    return D3D_OK;
}

// =============================================================================================
// state setters
// =============================================================================================
HRESULT D3D9MDevice::SetTransform(D3DTRANSFORMSTATETYPE State, CONST D3DMATRIX* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    const DWORD s = (DWORD)State;
    if (s == D3DTS_VIEW) { m->view = *p; m->dirty |= D_VSU | D_PALETTE; }
    else if (s == D3DTS_PROJECTION) { m->proj = *p; m->dirty |= D_VSU; }
    else if (s >= D3DTS_TEXTURE0 && s <= D3DTS_TEXTURE7) { m->texMat[s - D3DTS_TEXTURE0] = *p; m->dirty |= D_VSU; }
    else if (s >= 256 && s < 256 + (DWORD)kMaxPaletteMatrices) {
        m->world[s - 256] = *p;
        m->maxWorldIndex = std::max<uint32_t>(m->maxWorldIndex, s - 256);
        m->dirty |= D_PALETTE;
    } else return D3DERR_INVALIDCALL;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetTransform(D3DTRANSFORMSTATETYPE State, D3DMATRIX* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    const DWORD s = (DWORD)State;
    if (s == D3DTS_VIEW) *p = m->view;
    else if (s == D3DTS_PROJECTION) *p = m->proj;
    else if (s >= D3DTS_TEXTURE0 && s <= D3DTS_TEXTURE7) *p = m->texMat[s - D3DTS_TEXTURE0];
    else if (s >= 256 && s < 256 + (DWORD)kMaxPaletteMatrices) *p = m->world[s - 256];
    else return D3DERR_INVALIDCALL;
    return D3D_OK;
}
HRESULT D3D9MDevice::MultiplyTransform(D3DTRANSFORMSTATETYPE State, CONST D3DMATRIX* p) {
    D3D9M_API_LOCK(this);
    D3DMATRIX cur;
    HRESULT hr = GetTransform(State, &cur);
    if (FAILED(hr) || !p) return D3DERR_INVALIDCALL;
    mul(*p, cur, cur);
    return SetTransform(State, &cur);
}
HRESULT D3D9MDevice::SetViewport(CONST D3DVIEWPORT9* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    m->viewport = *p;
    m->dirty |= D_VIEWPORT | D_VSU;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetViewport(D3DVIEWPORT9* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    *p = m->viewport;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetMaterial(CONST D3DMATERIAL9* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    m->material = *p;
    m->dirty |= D_VSU;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetMaterial(D3DMATERIAL9* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    *p = m->material;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetLight(DWORD i, CONST D3DLIGHT9* p) {
    D3D9M_API_LOCK(this);
    if (!p || i > 4096) return D3DERR_INVALIDCALL;
    if (m->lights.size() <= i) m->lights.resize(i + 1);
    const bool typeChanged = !m->lights[i].set || m->lights[i].light.Type != p->Type;
    m->lights[i].light = *p;
    m->lights[i].set = true;
    m->dirty |= D_VSU | (typeChanged ? D_PSO : 0);
    return D3D_OK;
}
HRESULT D3D9MDevice::GetLight(DWORD i, D3DLIGHT9* p) {
    D3D9M_API_LOCK(this);
    if (!p || i >= m->lights.size() || !m->lights[i].set) return D3DERR_INVALIDCALL;
    *p = m->lights[i].light;
    return D3D_OK;
}
HRESULT D3D9MDevice::LightEnable(DWORD i, D3D9M_BOOL e) {
    D3D9M_API_LOCK(this);
    if (i > 4096) return D3DERR_INVALIDCALL;
    if (m->lights.size() <= i) m->lights.resize(i + 1);
    D3D9MLightSlot& L = m->lights[i];
    if (!L.set) {   // D3D9 default light: white directional along +Z
        memset(&L.light, 0, sizeof L.light);
        L.light.Type = D3DLIGHT_DIRECTIONAL;
        L.light.Diffuse = {1, 1, 1, 0};
        L.light.Direction = {0, 0, 1};
        L.set = true;
    }
    if (L.enabled != (e != FALSE)) m->dirty |= D_PSO | D_VSU;
    L.enabled = e != FALSE;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetLightEnable(DWORD i, D3D9M_BOOL* p) {
    D3D9M_API_LOCK(this);
    if (!p || i >= m->lights.size() || !m->lights[i].set) return D3DERR_INVALIDCALL;
    *p = m->lights[i].enabled ? 128 : FALSE;   // D3D returns 128 for enabled
    return D3D_OK;
}
HRESULT D3D9MDevice::SetClipPlane(DWORD i, CONST float* p) {
    D3D9M_API_LOCK(this);
    if (i >= D3DMAXUSERCLIPPLANES || !p) return D3DERR_INVALIDCALL;
    memcpy(m->clipPlanes[i], p, 16);
    return D3D_OK;
}
HRESULT D3D9MDevice::GetClipPlane(DWORD i, float* p) {
    D3D9M_API_LOCK(this);
    if (i >= D3DMAXUSERCLIPPLANES || !p) return D3DERR_INVALIDCALL;
    memcpy(p, m->clipPlanes[i], 16);
    return D3D_OK;
}
HRESULT D3D9MDevice::SetRenderState(D3DRENDERSTATETYPE State, DWORD Value) {
    D3D9M_API_LOCK(this);
    const DWORD s = (DWORD)State;
    if (s >= 256) return D3DERR_INVALIDCALL;
    if (m->rs[s] == Value) return D3D_OK;
    m->rs[s] = Value;
    m->dirty |= g_rsDirty[s];
    return D3D_OK;
}
HRESULT D3D9MDevice::GetRenderState(D3DRENDERSTATETYPE State, DWORD* p) {
    D3D9M_API_LOCK(this);
    if (!p || (DWORD)State >= 256) return D3DERR_INVALIDCALL;
    *p = m->rs[State];
    return D3D_OK;
}
HRESULT D3D9MDevice::SetClipStatus(CONST D3DCLIPSTATUS9* p) {
    D3D9M_API_LOCK(this);
    if (p) m->clipStatus = *p;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetClipStatus(D3DCLIPSTATUS9* p) {
    D3D9M_API_LOCK(this);
    if (p) *p = m->clipStatus;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetTexture(DWORD Stage, D3D9MBaseTexture** pp) {
    D3D9M_API_LOCK(this);
    if (!pp || Stage >= (DWORD)kMaxTextures) return D3DERR_INVALIDCALL;
    *pp = m->tex[Stage];
    if (*pp) (*pp)->AddRef();
    return D3D_OK;
}
HRESULT D3D9MDevice::SetTexture(DWORD Stage, D3D9MBaseTexture* p) {
    D3D9M_API_LOCK(this);
    if (Stage >= D3DVERTEXTEXTURESAMPLER0) return D3D_OK;   // vertex textures: ignored
    if (Stage >= (DWORD)kMaxTextures) return D3DERR_INVALIDCALL;
    D3D9MBaseTexture* old = m->tex[Stage];
    if (old == p) return D3D_OK;
    const int oldType = old ? (old->GetType() == D3DRTYPE_CUBETEXTURE ? 2 : 1) : 0;
    const int newType = p ? (p->GetType() == D3DRTYPE_CUBETEXTURE ? 2 : 1) : 0;
    setRef(m->tex[Stage], p);
    m->dirty |= D_TEX | (oldType != newType ? D_PSO : 0);
    return D3D_OK;
}
HRESULT D3D9MDevice::GetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD* p) {
    D3D9M_API_LOCK(this);
    if (!p || Stage >= (DWORD)kMaxStages || (DWORD)Type >= (DWORD)D3D9M_NUM_TSS) return D3DERR_INVALIDCALL;
    *p = m->tss[Stage][Type];
    return D3D_OK;
}
HRESULT D3D9MDevice::SetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD Value) {
    D3D9M_API_LOCK(this);
    if (Stage >= (DWORD)kMaxStages || (DWORD)Type >= (DWORD)D3D9M_NUM_TSS) return D3DERR_INVALIDCALL;
    if (m->tss[Stage][Type] == Value) return D3D_OK;
    m->tss[Stage][Type] = Value;
    switch (Type) {
        case D3DTSS_BUMPENVMAT00: case D3DTSS_BUMPENVMAT01: case D3DTSS_BUMPENVMAT10: case D3DTSS_BUMPENVMAT11:
        case D3DTSS_BUMPENVLSCALE: case D3DTSS_BUMPENVLOFFSET: case D3DTSS_CONSTANT:
            m->dirty |= D_PSU;
            break;
        default: m->dirty |= D_PSO; break;
    }
    return D3D_OK;
}
HRESULT D3D9MDevice::GetSamplerState(DWORD s, D3DSAMPLERSTATETYPE Type, DWORD* p) {
    D3D9M_API_LOCK(this);
    if (!p || s >= (DWORD)kMaxTextures || (DWORD)Type >= (DWORD)D3D9M_NUM_SAMP) return D3DERR_INVALIDCALL;
    *p = m->samp[s][Type];
    return D3D_OK;
}
HRESULT D3D9MDevice::SetSamplerState(DWORD s, D3DSAMPLERSTATETYPE Type, DWORD Value) {
    D3D9M_API_LOCK(this);
    if (s >= D3DDMAPSAMPLER) return D3D_OK;
    if (s >= (DWORD)kMaxTextures || (DWORD)Type >= (DWORD)D3D9M_NUM_SAMP) return D3DERR_INVALIDCALL;
    if (m->samp[s][Type] == Value) return D3D_OK;
    m->samp[s][Type] = Value;
    m->dirty |= Type == D3DSAMP_MIPMAPLODBIAS ? D_PSU : D_TEX;   // the bias is a shader uniform (R2)
    return D3D_OK;
}
HRESULT D3D9MDevice::ValidateDevice(DWORD* p) {
    D3D9M_API_LOCK(this);
    if (p) *p = 1;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetPaletteEntries(UINT, CONST PALETTEENTRY*) { D3D9M_API_LOCK(this); return D3D_OK; }
HRESULT D3D9MDevice::GetPaletteEntries(UINT, PALETTEENTRY* p) {
    D3D9M_API_LOCK(this);
    if (p) memset(p, 0, sizeof(PALETTEENTRY) * 256);
    return D3D_OK;
}
HRESULT D3D9MDevice::SetCurrentTexturePalette(UINT) { D3D9M_API_LOCK(this); return D3D_OK; }
HRESULT D3D9MDevice::GetCurrentTexturePalette(UINT* p) {
    D3D9M_API_LOCK(this);
    if (p) *p = 0;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetScissorRect(CONST RECT* r) {
    D3D9M_API_LOCK(this);
    if (!r) return D3DERR_INVALIDCALL;
    m->scissor = *r;
    m->dirty |= D_SCISSOR;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetScissorRect(RECT* r) {
    D3D9M_API_LOCK(this);
    if (!r) return D3DERR_INVALIDCALL;
    *r = m->scissor;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetSoftwareVertexProcessing(D3D9M_BOOL b) {
    D3D9M_API_LOCK(this);
    m->softwareVP = b;
    return D3D_OK;
}
D3D9M_BOOL D3D9MDevice::GetSoftwareVertexProcessing() { D3D9M_API_LOCK(this); return m->softwareVP; }

HRESULT D3D9MDevice::SetVertexDeclaration(D3D9MVertexDeclaration* d) {
    D3D9M_API_LOCK(this);
    if (m->decl == d && !m->fvf) return D3D_OK;
    setRef(m->decl, d);
    m->fvf = 0;
    m->layoutValid = d && layoutFromDecl(d->m_elements, d->m_count, m->layout);
    m->dirty |= D_PSO;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetVertexDeclaration(D3D9MVertexDeclaration** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m->decl;
    if (*pp) (*pp)->AddRef();
    return D3D_OK;
}
HRESULT D3D9MDevice::SetFVF(DWORD fvf) {
    D3D9M_API_LOCK(this);
    if (m->fvf == fvf && fvf) return D3D_OK;
    m->fvf = fvf;
    setRef(m->decl, (D3D9MVertexDeclaration*)nullptr);
    auto it = m->fvfLayouts.find(fvf);
    if (it == m->fvfLayouts.end()) {
        VertexLayout L;
        if (!layoutFromFVF(fvf, L)) {
            m->layoutValid = false;
            return fvf ? D3DERR_INVALIDCALL : D3D_OK;
        }
        it = m->fvfLayouts.emplace(fvf, L).first;
    }
    m->layout = it->second;
    m->layoutValid = true;
    m->dirty |= D_PSO;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetFVF(DWORD* p) {
    D3D9M_API_LOCK(this);
    if (!p) return D3DERR_INVALIDCALL;
    *p = m->fvf;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetVertexShader(D3D9MVertexShader* s) {
    D3D9M_API_LOCK(this);
    if (m->vs == s) return D3D_OK;
    setRef(m->vs, s);
    m->dirty |= D_PSO;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetVertexShader(D3D9MVertexShader** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m->vs;
    if (*pp) (*pp)->AddRef();
    return D3D_OK;
}
HRESULT D3D9MDevice::SetPixelShader(D3D9MPixelShader* s) {
    D3D9M_API_LOCK(this);
    if (m->ps == s) return D3D_OK;
    setRef(m->ps, s);
    m->dirty |= D_PSO | D_TEX;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetPixelShader(D3D9MPixelShader** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m->ps;
    if (*pp) (*pp)->AddRef();
    return D3D_OK;
}

#define CONST_SETGET(Name, arr, T, count, width)                                                          \
    HRESULT D3D9MDevice::Set##Name(UINT start, CONST T* p, UINT n) {                                      \
        D3D9M_API_LOCK(this);                                                                             \
        if (!p || start + n > (count)) return D3DERR_INVALIDCALL;                                         \
        memcpy(&m->arr[start], p, sizeof(T) * (width) * n);                                               \
        m->dirty |= D_CONSTS;                                                                             \
        return D3D_OK;                                                                                    \
    }                                                                                                     \
    HRESULT D3D9MDevice::Get##Name(UINT start, T* p, UINT n) {                                            \
        D3D9M_API_LOCK(this);                                                                             \
        if (!p || start + n > (count)) return D3DERR_INVALIDCALL;                                         \
        memcpy(p, &m->arr[start], sizeof(T) * (width) * n);                                               \
        return D3D_OK;                                                                                    \
    }
CONST_SETGET(VertexShaderConstantF, vsConstF, float, 256, 4)
CONST_SETGET(VertexShaderConstantI, vsConstI, int, 16, 4)
CONST_SETGET(VertexShaderConstantB, vsConstB, D3D9M_BOOL, 16, 1)
CONST_SETGET(PixelShaderConstantF, psConstF, float, 224, 4)
CONST_SETGET(PixelShaderConstantI, psConstI, int, 16, 4)
CONST_SETGET(PixelShaderConstantB, psConstB, D3D9M_BOOL, 16, 1)
#undef CONST_SETGET

HRESULT D3D9MDevice::SetStreamSource(UINT n, D3D9MVertexBuffer* vb, UINT off, UINT stride) {
    D3D9M_API_LOCK(this);
    if (n >= (UINT)kMaxStreams) return D3DERR_INVALIDCALL;
    D3D9MDeviceImpl::Stream& s = m->streams[n];
    if (s.stride != stride) m->dirty |= D_PSO;
    setRef(s.vb, vb);
    s.offset = off;
    s.stride = stride;
    return D3D_OK;
}
HRESULT D3D9MDevice::GetStreamSource(UINT n, D3D9MVertexBuffer** pp, UINT* off, UINT* stride) {
    D3D9M_API_LOCK(this);
    if (n >= (UINT)kMaxStreams || !pp) return D3DERR_INVALIDCALL;
    *pp = m->streams[n].vb;
    if (*pp) (*pp)->AddRef();
    if (off) *off = m->streams[n].offset;
    if (stride) *stride = m->streams[n].stride;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetStreamSourceFreq(UINT n, UINT f) {
    D3D9M_API_LOCK(this);
    if (n >= (UINT)kMaxStreams) return D3DERR_INVALIDCALL;
    m->streams[n].freq = f;   // instancing is not used by the engine; stored only
    return D3D_OK;
}
HRESULT D3D9MDevice::GetStreamSourceFreq(UINT n, UINT* f) {
    D3D9M_API_LOCK(this);
    if (n >= (UINT)kMaxStreams || !f) return D3DERR_INVALIDCALL;
    *f = m->streams[n].freq;
    return D3D_OK;
}
HRESULT D3D9MDevice::SetIndices(D3D9MIndexBuffer* ib) {
    D3D9M_API_LOCK(this);
    setRef(m->ib, ib);
    return D3D_OK;
}
HRESULT D3D9MDevice::GetIndices(D3D9MIndexBuffer** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m->ib;
    if (*pp) (*pp)->AddRef();
    return D3D_OK;
}
HRESULT D3D9MDevice::DrawRectPatch(UINT, CONST float*, CONST D3DRECTPATCH_INFO*) { D3D9M_API_LOCK(this); return D3DERR_INVALIDCALL; }
HRESULT D3D9MDevice::DrawTriPatch(UINT, CONST float*, CONST D3DTRIPATCH_INFO*) { D3D9M_API_LOCK(this); return D3DERR_INVALIDCALL; }
HRESULT D3D9MDevice::DeletePatch(UINT) { D3D9M_API_LOCK(this); return D3D_OK; }
HRESULT D3D9MDevice::ProcessVertices(UINT, UINT, UINT, D3D9MVertexBuffer*, D3D9MVertexDeclaration*, DWORD) {
    D3D9M_API_LOCK(this);
    return D3DERR_INVALIDCALL;   // software vertex processing to a buffer: not used by the engine
}

// =============================================================================================
// custom pipelines
// =============================================================================================
const char* D3D9MDevice::GetMSLPrelude() { return mslPrelude(); }

HRESULT D3D9MDevice::CreateCustomPipeline(const D3D9MCustomPipelineDesc* desc, D3D9MCustomPipeline** pp, char* err,
                                          size_t errSize) {
    D3D9M_API_LOCK(this);
    const bool hasFS = desc && desc->fragmentEntry && *desc->fragmentEntry;
    const bool hasVS = desc && desc->vertexEntry && *desc->vertexEntry;
    if (!desc || !pp || !desc->mslSource || (!hasFS && !hasVS)) return D3DERR_INVALIDCALL;
    *pp = nullptr;
    // One library per distinct source (effects create one pipeline per pass from the same source).
    id<MTLLibrary> lib = nil;
    auto lit = m->customLibCache.find(desc->mslSource);
    if (lit != m->customLibCache.end()) {
        lib = lit->second;
    } else {
        std::string src = std::string(mslPrelude()) + "\n" + desc->mslSource;
        NSError* e = nil;
        const CFTimeInterval t0 = CACurrentMediaTime();
        lib = [m->dev newLibraryWithSource:@(src.c_str()) options:compileOptions(true) error:&e];
        m->stats.shaderCompileSeconds += CACurrentMediaTime() - t0;
        m->stats.shaderCompiles++;
        if (!lib) {
            logf("custom pipeline '%s': %s", desc->debugName ? desc->debugName : "?", e.localizedDescription.UTF8String);
            if (err && errSize) snprintf(err, errSize, "%s", e.localizedDescription.UTF8String);
            return D3DERR_INVALIDCALL;
        }
        m->customLibCache[desc->mslSource] = lib;
    }
    id<MTLFunction> fs = hasFS ? [lib newFunctionWithName:@(desc->fragmentEntry)] : nil;
    id<MTLFunction> vs = hasVS ? [lib newFunctionWithName:@(desc->vertexEntry)] : nil;
    if ((hasFS && !fs) || (hasVS && !vs)) {
        if (err && errSize)
            snprintf(err, errSize, "entry point not found: %s", hasFS && !fs ? desc->fragmentEntry : desc->vertexEntry);
        return D3DERR_INVALIDCALL;
    }
    D3D9MCustomPipeline* p = new D3D9MCustomPipeline;
    p->m_fragmentFunction = fs ? (void*)CFBridgingRetain(fs) : nullptr;
    p->m_vertexFunction = vs ? (void*)CFBridgingRetain(vs) : nullptr;
    p->m_id = ++m->customIdCounter;
    p->m_vsIdent = vs ? customStageIdent(desc->mslSource, desc->vertexEntry) : 0;
    p->m_fsIdent = fs ? customStageIdent(desc->mslSource, desc->fragmentEntry) : 0;
    snprintf(p->m_name, sizeof p->m_name, "%s", desc->debugName ? desc->debugName : "custom");
    *pp = p;
    return D3D_OK;
}

HRESULT D3D9MDevice::GetCustomPipeline(D3D9MCustomPipeline** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m->custom;
    if (*pp) (*pp)->AddRef();
    return D3D_OK;
}

id<MTLTexture> D3D9MDeviceImpl::nullTexture() {
    if (!nullTex) {
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                      width:1 height:1 mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        nullTex = [dev newTextureWithDescriptor:td];
        const uint8_t px[4] = {0, 0, 0, 255};
        [nullTex replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:px bytesPerRow:4];
    }
    return nullTex;
}

HRESULT D3D9MDevice::SetCustomPipeline(D3D9MCustomPipeline* p) {
    D3D9M_API_LOCK(this);
    if (m->custom == p) return D3D_OK;
    setRef(m->custom, p);
    m->dirty |= D_PSO | D_TEX;
    return D3D_OK;
}

// =============================================================================================
// state blocks (snapshot of the whole state; Begin/EndStateBlock records the state at End)
// =============================================================================================
static void captureState(D3D9MDeviceImpl* I, StateSnapshot* s) {
    memcpy(s->rs, I->rs, sizeof s->rs);
    memcpy(s->tss, I->tss, sizeof s->tss);
    memcpy(s->samp, I->samp, sizeof s->samp);
    for (int i = 0; i < kMaxTextures; i++) setRef(s->tex[i], I->tex[i]);
    memcpy(s->world, I->world, sizeof s->world);
    s->view = I->view;
    s->proj = I->proj;
    memcpy(s->texMat, I->texMat, sizeof s->texMat);
    s->viewport = I->viewport;
    s->scissor = I->scissor;
    s->material = I->material;
    s->lights = I->lights;
    s->fvf = I->fvf;
    setRef(s->decl, I->decl);
    for (int i = 0; i < kMaxStreams; i++) {
        setRef(s->streams[i].vb, I->streams[i].vb);
        s->streams[i].offset = I->streams[i].offset;
        s->streams[i].stride = I->streams[i].stride;
        s->streams[i].freq = I->streams[i].freq;
    }
    setRef(s->ib, I->ib);
    setRef(s->vs, I->vs);
    setRef(s->ps, I->ps);
}

HRESULT D3D9MStateBlock::GetDevice(D3D9MDevice** pp) {
    D3D9M_API_LOCK(m_device);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m_device;
    m_device->AddRef();
    return D3D_OK;
}
HRESULT D3D9MStateBlock::Capture() {
    D3D9M_API_LOCK(m_device);
    if (!m_state) m_state = new StateSnapshot();
    captureState(m_device->m, (StateSnapshot*)m_state);
    return D3D_OK;
}
HRESULT D3D9MStateBlock::Apply() {
    D3D9M_API_LOCK(m_device);
    StateSnapshot* s = (StateSnapshot*)m_state;
    if (!s) return D3DERR_INVALIDCALL;
    D3D9MDevice* d = m_device;
    for (int i = 0; i < 256; i++) d->SetRenderState((D3DRENDERSTATETYPE)i, s->rs[i]);
    for (int st = 0; st < kMaxStages; st++)
        for (int i = 0; i < D3D9M_NUM_TSS; i++) d->SetTextureStageState(st, (D3DTEXTURESTAGESTATETYPE)i, s->tss[st][i]);
    for (int st = 0; st < kMaxTextures; st++) {
        for (int i = 1; i < D3D9M_NUM_SAMP; i++) d->SetSamplerState(st, (D3DSAMPLERSTATETYPE)i, s->samp[st][i]);
        d->SetTexture(st, s->tex[st]);
    }
    for (int i = 0; i < 4; i++) d->SetTransform(D3DTS_WORLDMATRIX(i), &s->world[i]);
    d->SetTransform(D3DTS_VIEW, &s->view);
    d->SetTransform(D3DTS_PROJECTION, &s->proj);
    for (int i = 0; i < kMaxStages; i++) d->SetTransform((D3DTRANSFORMSTATETYPE)(D3DTS_TEXTURE0 + i), &s->texMat[i]);
    d->SetViewport(&s->viewport);
    d->SetScissorRect(&s->scissor);
    d->SetMaterial(&s->material);
    d->m->lights = s->lights;
    d->m->dirty = ~0u;
    if (s->decl) d->SetVertexDeclaration(s->decl);
    else d->SetFVF(s->fvf);
    for (int i = 0; i < kMaxStreams; i++) d->SetStreamSource(i, s->streams[i].vb, s->streams[i].offset, s->streams[i].stride);
    d->SetIndices(s->ib);
    d->SetVertexShader(s->vs);
    d->SetPixelShader(s->ps);
    return D3D_OK;
}
D3D9MStateBlock::~D3D9MStateBlock() {
    D3D9M_API_LOCK(m_device);
    StateSnapshot* s = (StateSnapshot*)m_state;
    if (!s) return;
    for (auto& t : s->tex) setRef(t, (D3D9MBaseTexture*)nullptr);
    setRef(s->decl, (D3D9MVertexDeclaration*)nullptr);
    for (auto& st : s->streams) setRef(st.vb, (D3D9MVertexBuffer*)nullptr);
    setRef(s->ib, (D3D9MIndexBuffer*)nullptr);
    setRef(s->vs, (D3D9MVertexShader*)nullptr);
    setRef(s->ps, (D3D9MPixelShader*)nullptr);
    delete s;
}

HRESULT D3D9MDevice::CreateStateBlock(D3DSTATEBLOCKTYPE, D3D9MStateBlock** pp) {
    D3D9M_API_LOCK(this);
    if (!pp) return D3DERR_INVALIDCALL;
    D3D9MStateBlock* b = new D3D9MStateBlock;
    b->m_device = this;
    b->Capture();
    *pp = b;
    return D3D_OK;
}
HRESULT D3D9MDevice::BeginStateBlock() {
    D3D9M_API_LOCK(this);
    if (m->recording) return D3DERR_INVALIDCALL;
    m->recording = new D3D9MStateBlock;
    m->recording->m_device = this;
    return D3D_OK;
}
HRESULT D3D9MDevice::EndStateBlock(D3D9MStateBlock** pp) {
    D3D9M_API_LOCK(this);
    if (!m->recording || !pp) return D3DERR_INVALIDCALL;
    m->recording->Capture();
    *pp = m->recording;
    m->recording = nullptr;
    return D3D_OK;
}
