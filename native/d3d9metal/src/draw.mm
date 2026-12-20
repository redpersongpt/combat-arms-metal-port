// draw.mm - draw calls, fixed-function key building, pipeline/state caches, clears, blits,
// readbacks and Present.
#include "internal.h"
#include "util.h"
#include "d3dx_fxlib.h"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <unistd.h>

using namespace d3d9m;

// =============================================================================================
// shader / pipeline caches
// =============================================================================================
static id<MTLFunction> compileFunction(D3D9MDeviceImpl* I, const std::string& srcIn, NSString* name) {
    // D3D9M_SHADER_SALT=<text> appends a comment so the OS shader cache misses (cold-compile timing).
    static const char* salt = getenv("D3D9M_SHADER_SALT");
    const std::string src = salt ? srcIn + "\n// salt " + salt + "\n" : srcIn;
    NSError* e = nil;
    MTLCompileOptions* opt = compileOptions(true);
    const CFTimeInterval t0 = CACurrentMediaTime();
    id<MTLLibrary> lib = [I->dev newLibraryWithSource:@(src.c_str()) options:opt error:&e];
    const CFTimeInterval dt = CACurrentMediaTime() - t0;
    I->stats.shaderCompileSeconds += dt;
    I->stats.shaderCompiles++;
    I->stats.ffShaderCompileSeconds += dt;   // only the fixed-function VS/FS come through here
    I->stats.ffShaderCompiles++;
    if (I->dumpShaders) fprintf(stderr, "---- generated %s ----\n%s\n", name.UTF8String, src.c_str());
    if (!lib) {
        logf("shader compile failed: %s\n%s", e.localizedDescription.UTF8String, src.c_str());
        return nil;
    }
    return [lib newFunctionWithName:name];
}

id<MTLSamplerState> D3D9MDeviceImpl::getSampler(int s) {
    const DWORD* p = samp[s];
    SampKey k = {};
    k.u = (uint8_t)p[D3DSAMP_ADDRESSU];
    k.v = (uint8_t)p[D3DSAMP_ADDRESSV];
    k.w = (uint8_t)p[D3DSAMP_ADDRESSW];
    k.mag = (uint8_t)p[D3DSAMP_MAGFILTER];
    k.min = (uint8_t)p[D3DSAMP_MINFILTER];
    k.mip = (uint8_t)p[D3DSAMP_MIPFILTER];
    k.aniso = (uint8_t)std::min<DWORD>(std::max<DWORD>(p[D3DSAMP_MAXANISOTROPY], 1), 16);
    k.maxMip = (uint8_t)std::min<DWORD>(p[D3DSAMP_MAXMIPLEVEL], 15);
    const DWORD bc = p[D3DSAMP_BORDERCOLOR];
    k.border = (bc >> 24) < 128 ? 0 : ((bc & 0xFFFFFF) > 0x7F7F7F ? 2 : 1);
    if (k.min != D3DTEXF_ANISOTROPIC && k.mag != D3DTEXF_ANISOTROPIC) k.aniso = 1;
    const uint64_t h = hashBytes(k);
    auto it = samplerCache.find(h);
    if (it != samplerCache.end()) return it->second;
    MTLSamplerDescriptor* d = [MTLSamplerDescriptor new];
    d.sAddressMode = addressMode(k.u);
    d.tAddressMode = addressMode(k.v);
    d.rAddressMode = addressMode(k.w);
    d.magFilter = k.mag == D3DTEXF_POINT || k.mag == D3DTEXF_NONE ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
    d.minFilter = k.min == D3DTEXF_POINT || k.min == D3DTEXF_NONE ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
    d.mipFilter = k.mip == D3DTEXF_NONE ? MTLSamplerMipFilterNotMipmapped
                  : k.mip == D3DTEXF_POINT ? MTLSamplerMipFilterNearest : MTLSamplerMipFilterLinear;
    d.maxAnisotropy = k.aniso;
    d.lodMinClamp = k.maxMip;
    d.borderColor = k.border == 0 ? MTLSamplerBorderColorTransparentBlack
                    : k.border == 1 ? MTLSamplerBorderColorOpaqueBlack : MTLSamplerBorderColorOpaqueWhite;
    id<MTLSamplerState> st = [dev newSamplerStateWithDescriptor:d];
    samplerCache[h] = st;
    return st;
}

id<MTLDepthStencilState> D3D9MDeviceImpl::getDss() {
    DssKey k = {};
    k.hasDepth = passDepthFmt != MTLPixelFormatInvalid;
    k.hasStencil = passHasStencil;
    if (k.hasDepth) {
        k.zenable = rs[D3DRS_ZENABLE] != D3DZB_FALSE;
        k.zwrite = k.zenable && rs[D3DRS_ZWRITEENABLE];
        k.zfunc = (uint8_t)rs[D3DRS_ZFUNC];
    }
    if (k.hasStencil && rs[D3DRS_STENCILENABLE]) {
        k.stencil = 1;
        k.twoSided = rs[D3DRS_TWOSIDEDSTENCILMODE] != 0;
        k.func = (uint8_t)rs[D3DRS_STENCILFUNC];
        k.fail = (uint8_t)rs[D3DRS_STENCILFAIL];
        k.zfail = (uint8_t)rs[D3DRS_STENCILZFAIL];
        k.pass = (uint8_t)rs[D3DRS_STENCILPASS];
        if (k.twoSided) {
            k.ccwFunc = (uint8_t)rs[D3DRS_CCW_STENCILFUNC];
            k.ccwFail = (uint8_t)rs[D3DRS_CCW_STENCILFAIL];
            k.ccwZfail = (uint8_t)rs[D3DRS_CCW_STENCILZFAIL];
            k.ccwPass = (uint8_t)rs[D3DRS_CCW_STENCILPASS];
        }
        k.readMask = rs[D3DRS_STENCILMASK] & 0xFF;
        k.writeMask = rs[D3DRS_STENCILWRITEMASK] & 0xFF;
    }
    if (!k.hasDepth && !k.stencil) return dssDisabled;
    const uint64_t h = hashBytes(k);
    auto it = dssCache.find(h);
    if (it != dssCache.end()) return it->second;
    MTLDepthStencilDescriptor* d = [MTLDepthStencilDescriptor new];
    d.depthCompareFunction = k.zenable ? cmpFunc(k.zfunc) : MTLCompareFunctionAlways;
    d.depthWriteEnabled = k.zwrite;
    if (k.stencil) {
        auto make = [&](uint8_t f, uint8_t fail, uint8_t zfail, uint8_t pass) {
            MTLStencilDescriptor* s = [MTLStencilDescriptor new];
            s.stencilCompareFunction = cmpFunc(f);
            s.stencilFailureOperation = stencilOp(fail);
            s.depthFailureOperation = stencilOp(zfail);
            s.depthStencilPassOperation = stencilOp(pass);
            s.readMask = k.readMask;
            s.writeMask = k.writeMask;
            return s;
        };
        // D3D "clockwise" faces are Metal front faces (front winding = clockwise).
        d.frontFaceStencil = make(k.func, k.fail, k.zfail, k.pass);
        d.backFaceStencil = k.twoSided ? make(k.ccwFunc, k.ccwFail, k.ccwZfail, k.ccwPass)
                                       : make(k.func, k.fail, k.zfail, k.pass);
    }
    id<MTLDepthStencilState> st = [dev newDepthStencilStateWithDescriptor:d];
    dssCache[h] = st;
    return st;
}

id<MTLDepthStencilState> D3D9MDeviceImpl::clearDss(bool depth, bool stencil) {
    const uint64_t h = 0xC1EA000000000000ull | (depth ? 1 : 0) | (stencil ? 2 : 0) | ((uint64_t)passHasStencil << 2) |
                       ((uint64_t)(passDepthFmt != MTLPixelFormatInvalid) << 3);
    auto it = dssCache.find(h);
    if (it != dssCache.end()) return it->second;
    MTLDepthStencilDescriptor* d = [MTLDepthStencilDescriptor new];
    d.depthCompareFunction = MTLCompareFunctionAlways;
    d.depthWriteEnabled = depth && passDepthFmt != MTLPixelFormatInvalid;
    if (stencil && passHasStencil) {
        MTLStencilDescriptor* s = [MTLStencilDescriptor new];
        s.stencilCompareFunction = MTLCompareFunctionAlways;
        s.stencilFailureOperation = s.depthFailureOperation = s.depthStencilPassOperation = MTLStencilOperationReplace;
        s.readMask = s.writeMask = 0xFF;
        d.frontFaceStencil = d.backFaceStencil = s;
    }
    id<MTLDepthStencilState> st = [dev newDepthStencilStateWithDescriptor:d];
    dssCache[h] = st;
    return st;
}

// The pipeline descriptor of a key (the draw path and the background prewarm build the same one).
static MTLRenderPipelineDescriptor* pipelineDescriptor(const FastKey& fk, id<MTLFunction> vsFn, id<MTLFunction> fsFn) {
    const PsoKey& k = fk.k;
    MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = vsFn;
    pd.fragmentFunction = fsFn;
    MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
    for (int i = 0; i < D3D9M_ATTR_COUNT; i++) {
        if (!fk.v.attr[i]) continue;
        vd.attributes[i].format = (MTLVertexFormat)k.attrFmt[i];
        vd.attributes[i].offset = k.attrOff[i];
        vd.attributes[i].bufferIndex = kVertexBufferBase + k.attrStream[i];
    }
    for (int s = 0; s < kMaxStreams; s++) {
        if (!(k.streamsUsed & (1u << s))) continue;
        MTLVertexBufferLayoutDescriptor* ld = vd.layouts[kVertexBufferBase + s];
        if (k.stride[s] == 0) {   // D3D stride 0: every vertex reads the same element
            ld.stride = 4;
            ld.stepFunction = MTLVertexStepFunctionConstant;
            ld.stepRate = 0;
        } else {
            ld.stride = k.stride[s];
        }
    }
    pd.vertexDescriptor = vd;
    for (int i = 0; i < kMaxRenderTargets; i++) {
        if ((MTLPixelFormat)k.colorFmt[i] == MTLPixelFormatInvalid) continue;
        MTLRenderPipelineColorAttachmentDescriptor* ca = pd.colorAttachments[i];
        ca.pixelFormat = (MTLPixelFormat)k.colorFmt[i];
        MTLColorWriteMask m = MTLColorWriteMaskNone;
        if (k.writeMask[i] & D3DCOLORWRITEENABLE_RED) m |= MTLColorWriteMaskRed;
        if (k.writeMask[i] & D3DCOLORWRITEENABLE_GREEN) m |= MTLColorWriteMaskGreen;
        if (k.writeMask[i] & D3DCOLORWRITEENABLE_BLUE) m |= MTLColorWriteMaskBlue;
        if (k.writeMask[i] & D3DCOLORWRITEENABLE_ALPHA) m |= MTLColorWriteMaskAlpha;
        ca.writeMask = m;
        if (k.blendEnable) {
            ca.blendingEnabled = YES;
            ca.sourceRGBBlendFactor = blendFactor(k.srcRGB, k.x8);
            ca.destinationRGBBlendFactor = blendFactor(k.dstRGB, k.x8);
            ca.rgbBlendOperation = blendOp(k.opRGB);
            ca.sourceAlphaBlendFactor = blendFactor(k.srcA, k.x8);
            ca.destinationAlphaBlendFactor = blendFactor(k.dstA, k.x8);
            ca.alphaBlendOperation = blendOp(k.opA);
        }
    }
    pd.depthAttachmentPixelFormat = (MTLPixelFormat)k.depthFmt;
    pd.stencilAttachmentPixelFormat = k.stencil ? (MTLPixelFormat)k.depthFmt : MTLPixelFormatInvalid;
    if (fk.v.pointSize) pd.inputPrimitiveTopology = MTLPrimitiveTopologyClassPoint;
    return pd;
}

id<MTLRenderPipelineState> D3D9MDeviceImpl::takePrewarmed(const std::string& key) {
    if (!prewarm) return nil;
    std::lock_guard<std::mutex> g(prewarm->lock);
    auto it = prewarm->ready.find(key);
    if (it == prewarm->ready.end()) return nil;
    id<MTLRenderPipelineState> pso = it->second;
    prewarm->ready.erase(it);
    return pso;
}

void D3D9MDeviceImpl::cancelPrewarm() {
    if (!prewarm) return;
    prewarm->cancel = true;
    if (prewarm->group) dispatch_group_wait(prewarm->group, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC));
    prewarm.reset();
}

// Builds the fixed-function keys from the current D3D state and binds the matching pipeline.
bool D3D9MDeviceImpl::buildPipeline(bool pointMode, const uint32_t strides[]) {
    stats.pipelineLookups++;
    const VertexLayout& L = layout;
    // Programmable stages, D3D9 rules: an effect pass (SetCustomPipeline) overrides the bound
    // shader objects' replacements stage by stage; pre-transformed (XYZRHW / POSITIONT) vertices
    // bypass any vertex shader and go through the fixed-function stage.
    D3D9MCustomPipeline* fsP = custom && custom->m_fragmentFunction ? custom
                               : (ps && ps->m_replacement && ps->m_replacement->m_fragmentFunction ? ps->m_replacement
                                                                                                  : nullptr);
    D3D9MCustomPipeline* vsP = nullptr;
    if (!L.rhw)
        vsP = custom && custom->m_vertexFunction ? custom
              : (vs && vs->m_replacement && vs->m_replacement->m_vertexFunction ? vs->m_replacement : nullptr);
    const bool cp = fsP || vsP;
    customActive = cp;
    customVS = vsP != nullptr;
    VSKey v;
    FSKey f;
    memset(&v, 0, sizeof v);
    memset(&f, 0, sizeof f);

    // ---- texture stages ----
    int nst = 0;
    while (nst < kMaxStages && tss[nst][D3DTSS_COLOROP] != D3DTOP_DISABLE) nst++;
    bool usesSpecularArg = false;
    for (int s = 0; s < kMaxTextures; s++) needTex[s] = false;
    for (int s = 0; s < nst; s++) {
        FSStageKey& st = f.stage[s];
        const DWORD* t = tss[s];
        st.colorOp = (uint8_t)t[D3DTSS_COLOROP];
        st.alphaOp = (uint8_t)t[D3DTSS_ALPHAOP];
        const uint8_t ca[3] = {(uint8_t)(t[D3DTSS_COLORARG0] & 0x3F), (uint8_t)(t[D3DTSS_COLORARG1] & 0x3F),
                               (uint8_t)(t[D3DTSS_COLORARG2] & 0x3F)};
        const uint8_t aa[3] = {(uint8_t)(t[D3DTSS_ALPHAARG0] & 0x3F), (uint8_t)(t[D3DTSS_ALPHAARG1] & 0x3F),
                               (uint8_t)(t[D3DTSS_ALPHAARG2] & 0x3F)};
        // Unused arguments are normalised so they do not create shader permutations.
        st.colorArg0 = opUsesArg(st.colorOp, 0) ? ca[0] : 0;
        st.colorArg1 = opUsesArg(st.colorOp, 1) ? ca[1] : 0;
        st.colorArg2 = opUsesArg(st.colorOp, 2) ? ca[2] : 0;
        const bool alphaOn = st.alphaOp != D3DTOP_DISABLE && st.colorOp != D3DTOP_DOTPRODUCT3;
        if (!alphaOn && st.colorOp == D3DTOP_DOTPRODUCT3) st.alphaOp = D3DTOP_DISABLE;
        st.alphaArg0 = alphaOn && opUsesArg(st.alphaOp, 0) ? aa[0] : 0;
        st.alphaArg1 = alphaOn && opUsesArg(st.alphaOp, 1) ? aa[1] : 0;
        st.alphaArg2 = alphaOn && opUsesArg(st.alphaOp, 2) ? aa[2] : 0;
        for (uint8_t a : {st.colorArg0, st.colorArg1, st.colorArg2, st.alphaArg0, st.alphaArg1, st.alphaArg2})
            if ((a & D3DTA_SELECTMASK) == D3DTA_SPECULAR) usesSpecularArg = true;
        st.resultTemp = (t[D3DTSS_RESULTARG] & D3DTA_SELECTMASK) == D3DTA_TEMP;
        st.texType = tex[s] ? (tex[s]->GetType() == D3DRTYPE_CUBETEXTURE ? 2 : 1) : 0;
        const DWORD ttff = t[D3DTSS_TEXTURETRANSFORMFLAGS];
        const uint8_t count = (uint8_t)std::min<DWORD>(ttff & 0xFF, 4);
        st.projected = (ttff & D3DTTFF_PROJECTED) && count ? count : 0;
        needTex[s] = st.texType != 0 && stageNeedsTexture(st);
    }
    f.numStages = (uint8_t)nst;
    f.alphaFunc = rs[D3DRS_ALPHATESTENABLE] && rs[D3DRS_ALPHAFUNC] != D3DCMP_ALWAYS ? (uint8_t)rs[D3DRS_ALPHAFUNC] : 0;
    f.specularAdd = rs[D3DRS_SPECULARENABLE] ? 1 : 0;
    f.pointSprite = pointMode && rs[D3DRS_POINTSPRITEENABLE];

    // ---- fog ----
    const bool rhw = L.rhw != 0;
    if (rs[D3DRS_FOGENABLE]) {
        const DWORD table = rs[D3DRS_FOGTABLEMODE], vmode = rs[D3DRS_FOGVERTEXMODE];
        if (table != D3DFOG_NONE) {
            v.fog = 2;
            f.fog = (uint8_t)(1 + table);   // 2 exp, 3 exp2, 4 linear
        } else if (vmode != D3DFOG_NONE && !rhw) {
            v.fog = 1;
            v.fogMode = (uint8_t)vmode;
            f.fog = 1;
        } else {
            v.fog = 3;   // fog factor from specular alpha
            f.fog = 1;
        }
        v.rangeFog = rs[D3DRS_RANGEFOGENABLE] ? 1 : 0;
    }

    // ---- varyings ----
    uint16_t vm = VM_DIFFUSE;
    if (f.specularAdd || usesSpecularArg) vm |= VM_SPECULAR;
    if (f.fog) vm |= VM_FOG;
    for (int s = 0; s < nst; s++)
        if (needTex[s]) vm |= (uint16_t)(VM_TC0 << s);
    customFS = fsP != nullptr;
    if (cp) vm = VM_ALL;
    // A custom fragment function may sample any of the 8 samplers; unbound ones get a 1x1
    // (0,0,0,1) texture like D3D9 (sampling a NULL texture in a shader returns 0,0,0,1).
    if (fsP)
        for (int s = 0; s < kMaxStages; s++) needTex[s] = true;
    v.varyings = f.varyings = vm;

    // ---- vertex key ----
    for (int i = 0; i < D3D9M_ATTR_COUNT; i++) v.attr[i] = L.attr[i].kind;
    memcpy(v.tcComponents, L.tcComponents, sizeof v.tcComponents);
    v.rhw = L.rhw;
    const DWORD vb = rs[D3DRS_VERTEXBLEND];
    if (!rhw && vb != D3DVBF_DISABLE && vb != D3DVBF_TWEENING) {
        v.blend = rs[D3DRS_INDEXEDVERTEXBLENDENABLE] && L.hasIndices ? 2 : 1;
        int nm = vb == D3DVBF_0WEIGHTS ? 1 : (int)std::min<DWORD>(vb, 3) + 1;
        if (v.blend == 1 && nm - 1 > L.numWeights) nm = L.numWeights + 1;
        v.blendMatrices = (uint8_t)nm;
    }
    numActiveLights = 0;
    if (rs[D3DRS_LIGHTING] && !rhw) {
        v.lighting = 1;
        for (size_t i = 0; i < lights.size() && numActiveLights < kMaxLights; i++) {
            if (!lights[i].enabled) continue;
            activeLights[numActiveLights++] = (int)i;   // (the types are uniforms: uploadVSUniforms)
        }
        if (rs[D3DRS_COLORVERTEX]) {
            v.diffuseSrc = (uint8_t)rs[D3DRS_DIFFUSEMATERIALSOURCE];
            v.ambientSrc = (uint8_t)rs[D3DRS_AMBIENTMATERIALSOURCE];
            v.specularSrc = (uint8_t)rs[D3DRS_SPECULARMATERIALSOURCE];
            v.emissiveSrc = (uint8_t)rs[D3DRS_EMISSIVEMATERIALSOURCE];
        }
        v.specularEnable = rs[D3DRS_SPECULARENABLE] ? 1 : 0;
        v.localViewer = rs[D3DRS_LOCALVIEWER] ? 1 : 0;
        v.normalizeNormals = rs[D3DRS_NORMALIZENORMALS] ? 1 : 0;
    }
    if (v.fog == 0 && (vm & VM_FOG)) v.fog = 0;
    const int vstages = cp ? kMaxStages : nst;
    v.numStages = (uint8_t)vstages;
    for (int s = 0; s < vstages; s++) {
        const DWORD tci = tss[s][D3DTSS_TEXCOORDINDEX];
        v.stage[s].texIndex = (uint8_t)(tci & 7);
        v.stage[s].gen = (uint8_t)((tci >> 16) & 0xF);
        const DWORD ttff = tss[s][D3DTSS_TEXTURETRANSFORMFLAGS];
        v.stage[s].ttffCount = (uint8_t)std::min<DWORD>(ttff & 0xFF, 4);
        v.stage[s].projected = (ttff & D3DTTFF_PROJECTED) ? 1 : 0;
    }
    v.pointSize = pointMode ? 1 : 0;
    vk = v;
    fk = f;

    // ---- pipeline state ----
    PsoKey k;
    memset(&k, 0, sizeof k);
    // Custom stages are identified by what their function is (m_vsIdent / m_fsIdent: the MSL source
    // and entry point, bit 63 set), never by the object's address (a released pipeline's address can
    // be reused by a new one). native port: they were keyed by the object's id, so their pipelines
    // could not be saved for the next run (the refraction effect of the first explosion of a match
    // built its pipeline in that frame); generated functions live forever in vsCache/fsCache.
    k.vs = vsP ? (void*)(uintptr_t)vsP->m_vsIdent : nullptr;
    k.fs = fsP ? (void*)(uintptr_t)fsP->m_fsIdent : nullptr;
    for (int i = 0; i < D3D9M_ATTR_COUNT; i++) {
        if (!L.attr[i].kind) continue;
        k.attrFmt[i] = L.attr[i].mtlFormat;
        k.attrOff[i] = L.attr[i].offset;
        k.attrStream[i] = L.attr[i].stream;
    }
    k.streamsUsed = L.streamsUsed;
    for (int s = 0; s < kMaxStreams; s++) k.stride[s] = (L.streamsUsed & (1u << s)) ? strides[s] : 0;
    for (int i = 0; i < kMaxRenderTargets; i++) k.colorFmt[i] = (uint32_t)passColorFmt[i];
    k.depthFmt = (uint32_t)passDepthFmt;
    k.stencil = passHasStencil;
    k.x8 = passRTIsX8;
    k.blendEnable = rs[D3DRS_ALPHABLENDENABLE] ? 1 : 0;
    if (k.blendEnable) {
        DWORD src = rs[D3DRS_SRCBLEND], dst = rs[D3DRS_DESTBLEND];
        if (src == D3DBLEND_BOTHSRCALPHA) { src = D3DBLEND_SRCALPHA; dst = D3DBLEND_INVSRCALPHA; }
        if (src == D3DBLEND_BOTHINVSRCALPHA) { src = D3DBLEND_INVSRCALPHA; dst = D3DBLEND_SRCALPHA; }
        k.srcRGB = (uint8_t)src;
        k.dstRGB = (uint8_t)dst;
        k.opRGB = (uint8_t)rs[D3DRS_BLENDOP];
        if (rs[D3DRS_SEPARATEALPHABLENDENABLE]) {
            k.srcA = (uint8_t)rs[D3DRS_SRCBLENDALPHA];
            k.dstA = (uint8_t)rs[D3DRS_DESTBLENDALPHA];
            k.opA = (uint8_t)rs[D3DRS_BLENDOPALPHA];
        } else {
            k.srcA = k.srcRGB;
            k.dstA = k.dstRGB;
            k.opA = k.opRGB;
        }
    }
    static const D3DRENDERSTATETYPE wm[4] = {D3DRS_COLORWRITEENABLE, D3DRS_COLORWRITEENABLE1, D3DRS_COLORWRITEENABLE2,
                                             D3DRS_COLORWRITEENABLE3};
    for (int i = 0; i < kMaxRenderTargets; i++) k.writeMask[i] = (uint8_t)(rs[wm[i]] & 0xF);
    for (int s = 0; s < kMaxStreams; s++) psoStrides[s] = strides[s];


    // ---- fast path: one hash over (vertex key, fragment key, pipeline inputs) ----
    FastKey fkey;
    memset(&fkey, 0, sizeof fkey);
    fkey.v = v;
    fkey.f = f;
    fkey.k = k;
    // native port: the fixed-function key of a stage a custom function replaces is left out (only
    // the vertex attributes and the point topology of the vertex key go into the descriptor):
    // otherwise every fog, lighting or texture stage state an effect is drawn under was another
    // key, and a saved effect pipeline missed its prewarmed copy and was built in the frame again.
    if (vsP) {
        VSKey n;
        memset(&n, 0, sizeof n);
        memcpy(n.attr, v.attr, sizeof n.attr);
        n.pointSize = v.pointSize;
        fkey.v = n;
    }
    if (fsP) memset(&fkey.f, 0, sizeof fkey.f);
    // native port: the same key as the pipeline bound now (a state set and set back, a texture of the
    // same kind): nothing to look up
    static_assert(sizeof(FastKey) <= sizeof(lastFastKey), "lastFastKey too small");
    if (boundPso && lastFastKeyValid && memcmp(lastFastKey, &fkey, sizeof fkey) == 0) {
        stats.pipelineRepeats++;
        return true;
    }
    const uint64_t fh = hashBytes(fkey);
    {
        auto fit = fastPso.find(fh);
        if (fit != fastPso.end() && fit->second.key.size() == sizeof fkey &&
            memcmp(fit->second.key.data(), &fkey, sizeof fkey) == 0) {
            id<MTLRenderPipelineState> pso = fit->second.pso;
            if (pso != boundPso) {
                [enc setRenderPipelineState:pso];
                boundPso = pso;
            }
            memcpy(lastFastKey, &fkey, sizeof fkey);
            lastFastKeyValid = true;
            return true;
        }
    }

    // ---- a pipeline an earlier run used: built in the background (PrecompileShaderKeys) ----
    std::string fkeyBytes = keyBytes(&fkey, sizeof fkey);
    if (id<MTLRenderPipelineState> pso = takePrewarmed(fkeyBytes)) {
        stats.prewarmHits++;
        savedPsoKeys.insert(fkeyBytes);
        fastPso[fh] = {std::move(fkeyBytes), pso};
        if (pso != boundPso) {
            [enc setRenderPipelineState:pso];
            boundPso = pso;
        }
        memcpy(lastFastKey, &fkey, sizeof fkey);
        lastFastKeyValid = true;
        return true;
    }

    // ---- functions ----
    id<MTLFunction> vsFn = nil, fsFn = nil;
    if (customVS) {
        vsFn = (__bridge id<MTLFunction>)vsP->m_vertexFunction;
    } else {
        std::string key = keyBytes(&v, sizeof v);
        auto it = vsCache.find(key);
        if (it != vsCache.end()) vsFn = it->second;
        else {
            vsFn = compileFunction(this, generateVS(v), @"ff_vs");
            vsCache[key] = vsFn;
        }
    }
    if (fsP) {
        fsFn = (__bridge id<MTLFunction>)fsP->m_fragmentFunction;
    } else {
        std::string key = keyBytes(&f, sizeof f);
        auto it = fsCache.find(key);
        if (it != fsCache.end()) fsFn = it->second;
        else {
            fsFn = compileFunction(this, generateFS(f), @"ff_fs");
            fsCache[key] = fsFn;
        }
    }
    if (!vsFn || !fsFn) return false;

    k.vs = vsP ? (void*)(uintptr_t)vsP->m_vsIdent : (__bridge void*)vsFn;
    k.fs = fsP ? (void*)(uintptr_t)fsP->m_fsIdent : (__bridge void*)fsFn;
    const std::string pkey = keyBytes(&k, sizeof k);
    id<MTLRenderPipelineState> pso = nil;
    auto pit = psoCache.find(pkey);
    if (pit != psoCache.end()) {
        pso = pit->second;
    } else {
        MTLRenderPipelineDescriptor* pd = pipelineDescriptor(fkey, vsFn, fsFn);
        NSError* e = nil;
        const CFTimeInterval t0 = CACurrentMediaTime();
        pso = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
        const double dt = CACurrentMediaTime() - t0;
        stats.pipelineCompileSeconds += dt;
        stats.pipelineCompiles++;
        if (!pso) logf("pipeline creation failed: %s", e.localizedDescription.UTF8String);
        // native port: every pipeline a draw has to build itself (none of the saved set had it)
        else logf("pipeline built in a draw: %.2f ms (vertex %s, fragment %s, %d stages, blend %d %d/%d, color %u, depth %u)",
                  dt * 1000.0, vsP ? vsP->m_name : "fixed function", fsP ? fsP->m_name : "fixed function", (int)f.numStages,
                  (int)k.blendEnable, (int)k.srcRGB, (int)k.dstRGB, k.colorFmt[0], k.depthFmt);
        psoCache[pkey] = pso;
    }
    if (!pso) return false;
    savedPsoKeys.insert(fkeyBytes);
    fastPso[fh] = {std::move(fkeyBytes), pso};
    if (pso != boundPso) {
        [enc setRenderPipelineState:pso];
        boundPso = pso;
    }
    memcpy(lastFastKey, &fkey, sizeof fkey);
    lastFastKeyValid = true;
    return true;
}

// =============================================================================================
// uniforms
// =============================================================================================
void D3D9MDeviceImpl::uploadVSUniforms() {
    stats.vsUniformUploads++;
    VSUniforms u;
    memset(&u, 0, sizeof u);
    memcpy(u.proj, &proj, 64);
    for (int s = 0; s < kMaxStages; s++) memcpy(u.texMat[s], &texMat[s], 64);
    memcpy(u.matDiffuse, &material.Diffuse, 16);
    memcpy(u.matAmbient, &material.Ambient, 16);
    memcpy(u.matSpecular, &material.Specular, 16);
    memcpy(u.matEmissive, &material.Emissive, 16);
    colorToFloat4(rs[D3DRS_AMBIENT], u.globalAmbient);
    const float fs = asFloat(rs[D3DRS_FOGSTART]), fe = asFloat(rs[D3DRS_FOGEND]);
    u.fogParams[0] = fs;
    u.fogParams[1] = fe;
    u.fogParams[2] = asFloat(rs[D3DRS_FOGDENSITY]);
    u.fogParams[3] = fe != fs ? 1.0f / (fe - fs) : 0.0f;
    const float vw = (float)std::max<DWORD>(viewport.Width, 1), vh = (float)std::max<DWORD>(viewport.Height, 1);
    u.viewport[0] = (float)viewport.X;
    u.viewport[1] = (float)viewport.Y;
    u.viewport[2] = 2.0f / vw;
    u.viewport[3] = -2.0f / vh;
    const float zr = viewport.MaxZ - viewport.MinZ;
    u.viewportZ[0] = viewport.MinZ;
    u.viewportZ[1] = zr != 0.0f ? 1.0f / zr : 0.0f;
    u.viewportZ[2] = 1.0f / vw;    // half a pixel in NDC (D3D9 pixel centres)
    u.viewportZ[3] = -1.0f / vh;
    u.misc[0] = material.Power;
    u.misc[1] = asFloat(rs[D3DRS_DEPTHBIAS]) / (zr != 0.0f ? zr : 1.0f);
    u.misc[2] = asFloat(rs[D3DRS_POINTSIZE]);
    u.misc[3] = rs[D3DRS_POINTSCALEENABLE] ? 1.0f : 0.0f;
    u.pointScale[0] = asFloat(rs[D3DRS_POINTSCALE_A]);
    u.pointScale[1] = asFloat(rs[D3DRS_POINTSCALE_B]);
    u.pointScale[2] = asFloat(rs[D3DRS_POINTSCALE_C]);
    u.pointScale[3] = vh;
    u.pointMinMax[0] = asFloat(rs[D3DRS_POINTSIZE_MIN]);
    u.pointMinMax[1] = asFloat(rs[D3DRS_POINTSIZE_MAX]);
    for (int i = 0; i < numActiveLights; i++) {
        const D3DLIGHT9& L = lights[activeLights[i]].light;
        GPULight& g = u.lights[i];
        memcpy(g.diffuse, &L.Diffuse, 16);
        memcpy(g.specular, &L.Specular, 16);
        memcpy(g.ambient, &L.Ambient, 16);
        xformPoint(L.Position, view, g.position);
        xformDir(L.Direction, view, g.direction);
        g.atten[0] = L.Range > 0 ? L.Range : 1e30f;
        g.atten[1] = L.Attenuation0;
        g.atten[2] = L.Attenuation1;
        g.atten[3] = L.Attenuation2;
        g.spot[0] = cosf(L.Theta * 0.5f);
        g.spot[1] = cosf(L.Phi * 0.5f);
        g.spot[2] = L.Falloff;
        g.spot[3] = (float)L.Type;   // the generated lighting loop ends at the first 0
    }
    [enc setVertexBytes:&u length:sizeof u atIndex:0];
}

void D3D9MDeviceImpl::uploadPalette() {
    stats.paletteUploads++;
    uint32_t count = 1;
    if (vk.blend == 2) count = maxWorldIndex + 1;
    else if (vk.blend == 1) count = vk.blendMatrices;
    const size_t bytes = (size_t)count * 128;
    float tmp[4 * 32];
    float* dst;
    RingAlloc a;
    if (bytes <= sizeof tmp) dst = tmp;
    else {
        a = ring.alloc(bytes, 256);
        dst = (float*)a.ptr;
    }
    for (uint32_t i = 0; i < count; i++) {
        D3DMATRIX wv;
        mul(world[i], view, wv);
        memcpy(dst + i * 32, &wv, 64);
        normalMatrix(wv, dst + i * 32 + 16);
    }
    if (bytes <= sizeof tmp) [enc setVertexBytes:tmp length:bytes atIndex:1];
    else [enc setVertexBuffer:a.buf offset:a.offset atIndex:1];
}

void D3D9MDeviceImpl::uploadPSUniforms() {
    stats.psUniformUploads++;
    PSUniforms u;
    memset(&u, 0, sizeof u);
    colorToFloat4(rs[D3DRS_TEXTUREFACTOR], u.tfactor);
    colorToFloat4(rs[D3DRS_FOGCOLOR], u.fogColor);
    const float fs = asFloat(rs[D3DRS_FOGSTART]), fe = asFloat(rs[D3DRS_FOGEND]);
    u.fogParams[0] = fs;
    u.fogParams[1] = fe;
    u.fogParams[2] = asFloat(rs[D3DRS_FOGDENSITY]);
    u.fogParams[3] = fe != fs ? 1.0f / (fe - fs) : 0.0f;
    u.alphaRef[0] = (float)(rs[D3DRS_ALPHAREF] & 0xFF);
    for (int s = 0; s < kMaxStages; s++) {
        colorToFloat4(tss[s][D3DTSS_CONSTANT], u.constant[s]);
        u.bumpMat[s][0] = asFloat(tss[s][D3DTSS_BUMPENVMAT00]);
        u.bumpMat[s][1] = asFloat(tss[s][D3DTSS_BUMPENVMAT01]);
        u.bumpMat[s][2] = asFloat(tss[s][D3DTSS_BUMPENVMAT10]);
        u.bumpMat[s][3] = asFloat(tss[s][D3DTSS_BUMPENVMAT11]);
        u.bumpLum[s][0] = asFloat(tss[s][D3DTSS_BUMPENVLSCALE]);
        u.bumpLum[s][1] = asFloat(tss[s][D3DTSS_BUMPENVLOFFSET]);
        u.lodBias[s] = asFloat(samp[s][D3DSAMP_MIPMAPLODBIAS]);
    }
    [enc setFragmentBytes:&u length:sizeof u atIndex:0];
}

// =============================================================================================
// draw preparation
// =============================================================================================
bool D3D9MDeviceImpl::prepareDraw(D3DPRIMITIVETYPE pt, UINT upStride, bool* skip) {
    *skip = false;
    if (!layoutValid) return false;
    // Pending mip generation must be encoded before the render pass.
    for (int s = 0; s < kMaxStages; s++)
        if (tex[s] && tex[s]->m_storage && tex[s]->m_storage->mipsDirty) generateMips(tex[s]->m_storage);
    if (!enc && !beginPass()) return false;

    const int pointMode = pt == D3DPT_POINTLIST;
    if (pointMode != lastPointMode) {
        dirty |= D_PSO;
        lastPointMode = pointMode;
    }
    uint32_t strides[kMaxStreams];
    for (int s = 0; s < kMaxStreams; s++) strides[s] = streams[s].stride;
    if (upStride) strides[0] = upStride;
    for (int s = 0; s < kMaxStreams; s++)
        if ((layout.streamsUsed & (1u << s)) && strides[s] != psoStrides[s]) dirty |= D_PSO;

    if (dirty & D_PSO) {
        const bool wasCustom = customActive;
        const uint8_t oldBlend = vk.blend, oldBlendMatrices = vk.blendMatrices;
        const int oldNumLights = numActiveLights;
        int oldLights[kMaxLights];
        memcpy(oldLights, activeLights, sizeof oldLights);
        if (!buildPipeline(pointMode != 0, strides)) return false;
        if (numActiveLights != oldNumLights || memcmp(oldLights, activeLights, sizeof oldLights) != 0) dirty |= D_VSU;
        // Encoder bindings survive pipeline changes; only re-send what the new keys depend on.
        dirty |= D_TEX;
        if (vk.blend != oldBlend || vk.blendMatrices != oldBlendMatrices) dirty |= D_PALETTE;
        if (customActive && !wasCustom) dirty |= D_CONSTS;
    }
    if (dirty & D_DSS) {
        id<MTLDepthStencilState> d = getDss();
        if (d != boundDss) {
            [enc setDepthStencilState:d];
            boundDss = d;
        }
    }
    if (dirty & D_STENCILREF) [enc setStencilReferenceValue:rs[D3DRS_STENCILREF] & 0xFF];
    if (dirty & D_BLENDCOLOR) {
        float c[4];
        colorToFloat4(rs[D3DRS_BLENDFACTOR], c);
        [enc setBlendColorRed:c[0] green:c[1] blue:c[2] alpha:c[3]];
    }
    if (dirty & D_RASTER) {
        const DWORD cull = rs[D3DRS_CULLMODE];
        [enc setCullMode:cull == D3DCULL_NONE ? MTLCullModeNone : cull == D3DCULL_CW ? MTLCullModeFront : MTLCullModeBack];
        [enc setTriangleFillMode:rs[D3DRS_FILLMODE] == D3DFILL_SOLID ? MTLTriangleFillModeFill : MTLTriangleFillModeLines];
        [enc setDepthBias:0.0f slopeScale:asFloat(rs[D3DRS_SLOPESCALEDEPTHBIAS]) clamp:0.0f];
    }
    if (dirty & D_VIEWPORT) {
        MTLViewport vp;
        vp.originX = viewport.X;
        vp.originY = viewport.Y;
        vp.width = std::min<double>(viewport.Width, (double)passWidth - viewport.X);
        vp.height = std::min<double>(viewport.Height, (double)passHeight - viewport.Y);
        vp.znear = viewport.MinZ;
        vp.zfar = viewport.MaxZ;
        [enc setViewport:vp];
    }
    if (dirty & D_SCISSOR) {
        RECT r = {0, 0, (LONG)passWidth, (LONG)passHeight};
        if (rs[D3DRS_SCISSORTESTENABLE]) {
            r.left = std::max<LONG>(r.left, scissor.left);
            r.top = std::max<LONG>(r.top, scissor.top);
            r.right = std::min<LONG>(r.right, scissor.right);
            r.bottom = std::min<LONG>(r.bottom, scissor.bottom);
        }
        if (r.right <= r.left || r.bottom <= r.top) {
            *skip = true;   // empty scissor: nothing to draw (state stays dirty)
            return true;
        }
        MTLScissorRect sr = {(NSUInteger)r.left, (NSUInteger)r.top, (NSUInteger)(r.right - r.left),
                             (NSUInteger)(r.bottom - r.top)};
        [enc setScissorRect:sr];
    }
    if (dirty & D_VSU) uploadVSUniforms();
    // (native port: only when world x view changed - SetTransform world / view, a new blend matrix
    // count, a new pass; a material, fog or light change re-sent it on half the draws)
    if (dirty & D_PALETTE) uploadPalette();
    if (dirty & D_PSU) uploadPSUniforms();
    if (customActive && (dirty & D_CONSTS)) {
        RingAlloc a = ring.alloc(sizeof vsConstF, 256);
        memcpy(a.ptr, vsConstF, sizeof vsConstF);
        [enc setVertexBuffer:a.buf offset:a.offset atIndex:2];
        [enc setFragmentBytes:psConstF length:sizeof psConstF atIndex:1];
    }
    if (dirty & D_TEX) {
        for (int s = 0; s < kMaxStages; s++) {
            if (!needTex[s]) continue;
            if (!tex[s]) {
                if (!customFS) continue;
                id<MTLTexture> t = nullTexture();
                if (t != boundTex[s]) {
                    [enc setFragmentTexture:t atIndex:s];
                    boundTex[s] = t;
                }
                if (pointClamp != boundSamp[s]) {
                    [enc setFragmentSamplerState:pointClamp atIndex:s];
                    boundSamp[s] = pointClamp;
                }
                continue;
            }
            D3D9MTexStorage* st = tex[s]->m_storage;
            id<MTLTexture> t = st->sampleView;
            if (t != boundTex[s]) {
                [enc setFragmentTexture:t atIndex:s];
                boundTex[s] = t;
                stats.textureBinds++;
            }
            id<MTLSamplerState> smp = getSampler(s);
            if (smp != boundSamp[s]) {
                [enc setFragmentSamplerState:smp atIndex:s];
                boundSamp[s] = smp;
                stats.samplerBinds++;
            }
        }
    }
    for (int s = 0; s < kMaxStages; s++)
        if (needTex[s] && tex[s]) tex[s]->m_storage->lastUse = curSerial;
    dirty = 0;
    return true;
}

static bool bindStreams(D3D9MDeviceImpl* I, bool skipStream0) {
    for (int s = 0; s < kMaxStreams; s++) {
        if (!(I->layout.streamsUsed & (1u << s)) || (skipStream0 && s == 0)) continue;
        D3D9MVertexBuffer* vb = I->streams[s].vb;
        if (!vb) return false;
        [I->enc setVertexBuffer:vb->m_buf->buf offset:I->streams[s].offset atIndex:kVertexBufferBase + s];
        vb->m_buf->lastUse = I->curSerial;
    }
    return true;
}

// Triangle fan -> triangle list indices (32-bit).
static RingAlloc fanIndices(D3D9MDeviceImpl* I, UINT prims, const void* src, bool src32, UINT first) {
    RingAlloc a = I->ring.alloc((size_t)prims * 3 * 4, 4);
    uint32_t* o = (uint32_t*)a.ptr;
    auto idx = [&](UINT i) -> uint32_t {
        if (!src) return first + i;
        return src32 ? ((const uint32_t*)src)[i] : ((const uint16_t*)src)[i];
    };
    const uint32_t c = idx(0);
    for (UINT i = 0; i < prims; i++) {
        o[3 * i] = c;
        o[3 * i + 1] = idx(i + 1);
        o[3 * i + 2] = idx(i + 2);
    }
    return a;
}

// =============================================================================================
// draw calls
// =============================================================================================
HRESULT D3D9MDevice::DrawPrimitive(D3DPRIMITIVETYPE pt, UINT start, UINT prims) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    const UINT n = vertexCount(pt, prims);
    if (!n) return D3D_OK;
    bool skip;
    if (!I->prepareDraw(pt, 0, &skip)) return D3DERR_INVALIDCALL;
    if (skip) return D3D_OK;
    if (!bindStreams(I, false)) return D3DERR_INVALIDCALL;
    I->stats.drawCalls++;
    if (pt == D3DPT_TRIANGLEFAN) {
        RingAlloc a = fanIndices(I, prims, nullptr, false, start);
        [I->enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:prims * 3 indexType:MTLIndexTypeUInt32
                          indexBuffer:a.buf indexBufferOffset:a.offset];
        return D3D_OK;
    }
    [I->enc drawPrimitives:mtlPrim(pt) vertexStart:start vertexCount:n];
    return D3D_OK;
}

HRESULT D3D9MDevice::DrawIndexedPrimitive(D3DPRIMITIVETYPE pt, INT base, UINT, UINT, UINT startIndex, UINT prims) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    const UINT n = vertexCount(pt, prims);
    if (!n) return D3D_OK;
    if (!I->ib) return D3DERR_INVALIDCALL;
    bool skip;
    if (!I->prepareDraw(pt, 0, &skip)) return D3DERR_INVALIDCALL;
    if (skip) return D3D_OK;
    if (!bindStreams(I, false)) return D3DERR_INVALIDCALL;
    I->stats.drawCalls++;
    D3D9MBufferData* b = I->ib->m_buf;
    const bool i32 = b->format == D3DFMT_INDEX32;
    const UINT isz = i32 ? 4 : 2;
    NSUInteger off = (NSUInteger)startIndex * isz;
    if (off + (NSUInteger)n * isz > b->length) return D3DERR_INVALIDCALL;
    b->lastUse = I->curSerial;
    if (pt == D3DPT_TRIANGLEFAN) {
        RingAlloc a = fanIndices(I, prims, (const uint8_t*)b->buf.contents + off, i32, 0);
        [I->enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:prims * 3 indexType:MTLIndexTypeUInt32
                          indexBuffer:a.buf indexBufferOffset:a.offset instanceCount:1 baseVertex:base baseInstance:0];
        return D3D_OK;
    }
    id<MTLBuffer> ibuf = b->buf;
    if (off & 3) {   // Metal wants 4-byte aligned index offsets
        RingAlloc a = I->ring.alloc((size_t)n * isz, 4);
        memcpy(a.ptr, (const uint8_t*)b->buf.contents + off, (size_t)n * isz);
        ibuf = a.buf;
        off = a.offset;
    }
    [I->enc drawIndexedPrimitives:mtlPrim(pt) indexCount:n indexType:i32 ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16
                      indexBuffer:ibuf indexBufferOffset:off instanceCount:1 baseVertex:base baseInstance:0];
    return D3D_OK;
}

HRESULT D3D9MDevice::DrawPrimitiveUP(D3DPRIMITIVETYPE pt, UINT prims, CONST void* data, UINT stride) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    const UINT n = vertexCount(pt, prims);
    if (!n || !data || !stride) return D3DERR_INVALIDCALL;
    bool skip;
    if (!I->prepareDraw(pt, stride, &skip)) return D3DERR_INVALIDCALL;
    // D3D9: the UP call leaves stream 0 unset.
    setRef(I->streams[0].vb, (D3D9MVertexBuffer*)nullptr);
    I->streams[0].offset = 0;
    I->streams[0].stride = stride;
    if (skip) return D3D_OK;
    if (!bindStreams(I, true)) return D3DERR_INVALIDCALL;
    RingAlloc v = I->ring.alloc((size_t)n * stride, 16);
    memcpy(v.ptr, data, (size_t)n * stride);
    [I->enc setVertexBuffer:v.buf offset:v.offset atIndex:kVertexBufferBase];
    I->stats.drawCalls++;
    I->stats.drawsUP++;
    if (pt == D3DPT_TRIANGLEFAN) {
        RingAlloc a = fanIndices(I, prims, nullptr, false, 0);
        [I->enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:prims * 3 indexType:MTLIndexTypeUInt32
                          indexBuffer:a.buf indexBufferOffset:a.offset];
        return D3D_OK;
    }
    [I->enc drawPrimitives:mtlPrim(pt) vertexStart:0 vertexCount:n];
    return D3D_OK;
}

HRESULT D3D9MDevice::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE pt, UINT minIndex, UINT numVerts, UINT prims,
                                            CONST void* idx, D3DFORMAT fmt, CONST void* data, UINT stride) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    const UINT n = vertexCount(pt, prims);
    if (!n || !idx || !data || !stride) return D3DERR_INVALIDCALL;
    bool skip;
    if (!I->prepareDraw(pt, stride, &skip)) return D3DERR_INVALIDCALL;
    setRef(I->streams[0].vb, (D3D9MVertexBuffer*)nullptr);
    I->streams[0].offset = 0;
    I->streams[0].stride = stride;
    setRef(I->ib, (D3D9MIndexBuffer*)nullptr);
    if (skip) return D3D_OK;
    if (!bindStreams(I, true)) return D3DERR_INVALIDCALL;
    const size_t vbytes = (size_t)(minIndex + numVerts) * stride;
    RingAlloc v = I->ring.alloc(vbytes, 16);
    memcpy(v.ptr, data, vbytes);
    [I->enc setVertexBuffer:v.buf offset:v.offset atIndex:kVertexBufferBase];
    I->stats.drawCalls++;
    I->stats.drawsUP++;
    const bool i32 = fmt == D3DFMT_INDEX32;
    if (pt == D3DPT_TRIANGLEFAN) {
        RingAlloc a = fanIndices(I, prims, idx, i32, 0);
        [I->enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:prims * 3 indexType:MTLIndexTypeUInt32
                          indexBuffer:a.buf indexBufferOffset:a.offset];
        return D3D_OK;
    }
    const size_t ibytes = (size_t)n * (i32 ? 4 : 2);
    RingAlloc a = I->ring.alloc(ibytes, 4);
    memcpy(a.ptr, idx, ibytes);
    [I->enc drawIndexedPrimitives:mtlPrim(pt) indexCount:n indexType:i32 ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16
                      indexBuffer:a.buf indexBufferOffset:a.offset];
    return D3D_OK;
}

// =============================================================================================
// Clear / StretchRect / ColorFill
// =============================================================================================
HRESULT D3D9MDevice::Clear(DWORD count, CONST D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    D3D9MSurface* r0 = I->rt[0];
    if (!r0) return D3DERR_INVALIDCALL;
    if (!I->ds) flags &= ~(DWORD)(D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL);
    if (!flags) return D3D_OK;
    const LONG W = (LONG)r0->m_storage->levelWidth(r0->m_level), H = (LONG)r0->m_storage->levelHeight(r0->m_level);
    RECT clip = {std::max<LONG>(0, (LONG)I->viewport.X), std::max<LONG>(0, (LONG)I->viewport.Y),
                 std::min<LONG>(W, (LONG)(I->viewport.X + I->viewport.Width)),
                 std::min<LONG>(H, (LONG)(I->viewport.Y + I->viewport.Height))};
    if (I->rs[D3DRS_SCISSORTESTENABLE]) {
        clip.left = std::max(clip.left, I->scissor.left);
        clip.top = std::max(clip.top, I->scissor.top);
        clip.right = std::min(clip.right, I->scissor.right);
        clip.bottom = std::min(clip.bottom, I->scissor.bottom);
    }
    std::vector<RECT> list;
    if (!count || !rects) list.push_back(clip);
    else
        for (DWORD i = 0; i < count; i++) {
            RECT r = {std::max(clip.left, rects[i].x1), std::max(clip.top, rects[i].y1),
                      std::min(clip.right, rects[i].x2), std::min(clip.bottom, rects[i].y2)};
            list.push_back(r);
        }
    list.erase(std::remove_if(list.begin(), list.end(), [](const RECT& r) { return r.right <= r.left || r.bottom <= r.top; }),
               list.end());
    if (list.empty()) return D3D_OK;
    float c[4];
    colorToFloat4(color, c);
    const bool full = list.size() == 1 && list[0].left == 0 && list[0].top == 0 && list[0].right == W && list[0].bottom == H;
    if (full) {
        I->endPass();
        if (flags & D3DCLEAR_TARGET) {
            I->pendingColorClear = true;
            I->clearColor = MTLClearColorMake(c[0], c[1], c[2], c[3]);
        }
        if (flags & D3DCLEAR_ZBUFFER) {
            I->pendingDepthClear = true;
            I->clearDepth = std::min(std::max(z, 0.0f), 1.0f);
        }
        if (flags & D3DCLEAR_STENCIL) {
            I->pendingStencilClear = true;
            I->clearStencil = stencil & 0xFF;
        }
        return D3D_OK;
    }
    if (!I->enc && !I->beginPass()) return D3DERR_INVALIDCALL;
    id<MTLRenderPipelineState> pso = I->internalPipeline(0, I->passColorFmt[0], I->passDepthFmt, I->passHasStencil,
                                                         (flags & D3DCLEAR_TARGET) ? 0xF : 0);
    if (!pso) return D3DERR_INVALIDCALL;
    [I->enc setRenderPipelineState:pso];
    [I->enc setDepthStencilState:I->clearDss((flags & D3DCLEAR_ZBUFFER) != 0, (flags & D3DCLEAR_STENCIL) != 0)];
    [I->enc setStencilReferenceValue:stencil & 0xFF];
    [I->enc setCullMode:MTLCullModeNone];
    [I->enc setTriangleFillMode:MTLTriangleFillModeFill];
    [I->enc setDepthBias:0 slopeScale:0 clamp:0];
    MTLViewport vp = {0, 0, (double)W, (double)H, 0.0, 1.0};
    [I->enc setViewport:vp];
    const float dst[4] = {-1, 1, 1, -1};
    for (const RECT& r : list) {
        MTLScissorRect sr = {(NSUInteger)r.left, (NSUInteger)r.top, (NSUInteger)(r.right - r.left), (NSUInteger)(r.bottom - r.top)};
        [I->enc setScissorRect:sr];
        I->drawQuadInPass(0, dst, nullptr, c, std::min(std::max(z, 0.0f), 1.0f), nil, nil);
    }
    return D3D_OK;
}

static id<MTLTexture> levelView(D3D9MTexStorage* st, UINT face, UINT level) {
    id<MTLTexture> base = st->sampleView ? st->sampleView : st->tex;
    if (face == 0 && level == 0 && st->faces == 1) return base;
    return [st->tex newTextureViewWithPixelFormat:st->tex.pixelFormat
                                      textureType:MTLTextureType2D
                                           levels:NSMakeRange(level, 1)
                                           slices:NSMakeRange(face, 1)
                                          swizzle:st->fi->swizzle];
}

// Renders `srcTex` (or a solid color) into a rectangle of `dst`.
static bool renderToSurface(D3D9MDeviceImpl* I, D3D9MSurface* dst, const RECT& dr, bool loadExisting, int kind,
                            id<MTLTexture> srcTex, const float uv[4], const float color[4], id<MTLSamplerState> smp) {
    D3D9MTexStorage* ds = dst->m_storage;
    if (!ds->tex || !(ds->tex.usage & MTLTextureUsageRenderTarget)) return false;
    I->ensureCmd();
    I->endPass();
    @autoreleasepool {   // R4: descriptor + encoder
    MTLRenderPassDescriptor* pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = ds->tex;
    pd.colorAttachments[0].level = dst->m_level;
    pd.colorAttachments[0].slice = dst->m_face;
    pd.colorAttachments[0].loadAction = loadExisting ? MTLLoadActionLoad : MTLLoadActionDontCare;
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    I->enc = [I->cmd renderCommandEncoderWithDescriptor:pd];
    I->passColorFmt[0] = ds->tex.pixelFormat;
    for (int i = 1; i < kMaxRenderTargets; i++) I->passColorFmt[i] = MTLPixelFormatInvalid;
    I->passDepthFmt = MTLPixelFormatInvalid;
    I->passHasStencil = false;
    id<MTLRenderPipelineState> pso = I->internalPipeline(kind, ds->tex.pixelFormat, MTLPixelFormatInvalid, false, 0xF);
    [I->enc setRenderPipelineState:pso];
    MTLViewport vp = {(double)dr.left, (double)dr.top, (double)(dr.right - dr.left), (double)(dr.bottom - dr.top), 0, 1};
    [I->enc setViewport:vp];
    const float ndc[4] = {-1, 1, 1, -1};
    I->drawQuadInPass(kind, ndc, uv, color, 0.0f, srcTex, smp);
    I->endPass();
    }   // @autoreleasepool
    ds->gpuWritten = true;
    ds->level(dst->m_face, dst->m_level).shadowValid = false;
    ds->lastUse = I->curSerial;
    return true;
}

HRESULT D3D9MDevice::StretchRect(D3D9MSurface* src, CONST RECT* sr, D3D9MSurface* dst, CONST RECT* dr, D3DTEXTUREFILTERTYPE filter) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    if (!src || !dst || !src->m_storage || !dst->m_storage) return D3DERR_INVALIDCALL;
    D3D9MTexStorage* ss = src->m_storage;
    D3D9MTexStorage* ds = dst->m_storage;
    if (!ss->tex || !ds->tex || ss->fi->depth || ds->fi->depth) return D3DERR_INVALIDCALL;
    const UINT sw = ss->levelWidth(src->m_level), sh = ss->levelHeight(src->m_level);
    const UINT dw = ds->levelWidth(dst->m_level), dh = ds->levelHeight(dst->m_level);
    RECT s = sr ? *sr : RECT{0, 0, (LONG)sw, (LONG)sh};
    RECT d = dr ? *dr : RECT{0, 0, (LONG)dw, (LONG)dh};
    if (s.right <= s.left || s.bottom <= s.top || d.right <= d.left || d.bottom <= d.top) return D3DERR_INVALIDCALL;
    I->flushPendingClears();
    ss->lastUse = I->curSerial;
    const bool sameSize = (s.right - s.left) == (d.right - d.left) && (s.bottom - s.top) == (d.bottom - d.top);
    if (sameSize && ss->tex.pixelFormat == ds->tex.pixelFormat) {
        id<MTLBlitCommandEncoder> be = I->blitEncoder();
        [be copyFromTexture:ss->tex
                 sourceSlice:src->m_face
                 sourceLevel:src->m_level
                sourceOrigin:MTLOriginMake(s.left, s.top, 0)
                  sourceSize:MTLSizeMake(s.right - s.left, s.bottom - s.top, 1)
                   toTexture:ds->tex
            destinationSlice:dst->m_face
            destinationLevel:dst->m_level
           destinationOrigin:MTLOriginMake(d.left, d.top, 0)];
        [be endEncoding];
        ds->gpuWritten = true;
        ds->level(dst->m_face, dst->m_level).shadowValid = false;
        ds->lastUse = I->curSerial;
        return D3D_OK;
    }
    const float uv[4] = {(float)s.left / sw, (float)s.top / sh, (float)s.right / sw, (float)s.bottom / sh};
    const bool full = d.left == 0 && d.top == 0 && d.right == (LONG)dw && d.bottom == (LONG)dh;
    id<MTLSamplerState> smp = (filter == D3DTEXF_POINT || filter == D3DTEXF_NONE) ? I->pointClamp : I->linearClamp;
    id<MTLTexture> view = levelView(ss, src->m_face, src->m_level);
    const bool ok = renderToSurface(I, dst, d, !full, 1, view, uv, nullptr, smp);
    if (view != ss->tex && view != ss->sampleView) I->retire(view, I->serialCounter);   // R4: deferred release
    return ok ? D3D_OK : D3DERR_INVALIDCALL;
}

HRESULT D3D9MDevice::ColorFill(D3D9MSurface* surf, CONST RECT* pr, D3DCOLOR color) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    if (!surf || !surf->m_storage) return D3DERR_INVALIDCALL;
    D3D9MTexStorage* st = surf->m_storage;
    const UINT w = st->levelWidth(surf->m_level), h = st->levelHeight(surf->m_level);
    RECT r = pr ? *pr : RECT{0, 0, (LONG)w, (LONG)h};
    float c[4];
    colorToFloat4(color, c);
    I->flushPendingClears();
    if (st->tex && (st->tex.usage & MTLTextureUsageRenderTarget)) {
        const bool full = r.left == 0 && r.top == 0 && r.right == (LONG)w && r.bottom == (LONG)h;
        return renderToSurface(I, surf, r, !full, 0, nil, nullptr, c, nil) ? D3D_OK : D3DERR_INVALIDCALL;
    }
    // CPU path (non render-target surfaces).
    if (st->fi->blockBytes) return D3DERR_INVALIDCALL;
    D3DLOCKED_RECT lr;
    if (FAILED(surf->LockRect(&lr, &r, 0))) return D3DERR_INVALIDCALL;
    const uint8_t bgra[4] = {(uint8_t)(color & 0xFF), (uint8_t)((color >> 8) & 0xFF), (uint8_t)((color >> 16) & 0xFF),
                             (uint8_t)(color >> 24)};
    const UINT bpp = st->fi->bitsPerPixel / 8;
    uint8_t px[16];
    if (st->fi->conv == CONV_BGRA8) convertRowFromMTL(st->fi, bgra, px, 1);
    else if (st->fi->mtl == MTLPixelFormatBGRA8Unorm) memcpy(px, bgra, 4);
    else memset(px, 0, sizeof px);
    for (LONG y = 0; y < r.bottom - r.top; y++)
        for (LONG x = 0; x < r.right - r.left; x++) memcpy((uint8_t*)lr.pBits + y * lr.Pitch + x * bpp, px, bpp);
    surf->UnlockRect();
    return D3D_OK;
}

// =============================================================================================
// readbacks / updates
// =============================================================================================
static HRESULT copyShadow(D3D9MTexStorage* ss, UINT sf, UINT sl, const RECT& r, D3D9MTexStorage* dsS, UINT df, UINT dl,
                          POINT p) {
    const FormatInfo* fi = ss->fi;
    LevelData& S = ss->level(sf, sl);
    LevelData& D = dsS->level(df, dl);
    const UINT sp = d3dPitch(fi, ss->levelWidth(sl)), dp = d3dPitch(fi, dsS->levelWidth(dl));
    const UINT bw = fi->blockBytes ? 4 : 1;
    const UINT rows = (UINT)(r.bottom - r.top + bw - 1) / bw;
    const UINT rowBytes = fi->blockBytes ? (UINT)((r.right - r.left + 3) / 4) * fi->blockBytes
                                         : (UINT)(r.right - r.left) * fi->bitsPerPixel / 8;
    const size_t sOff = (size_t)(r.top / bw) * sp + (size_t)(r.left / bw) * (fi->blockBytes ? fi->blockBytes : fi->bitsPerPixel / 8);
    const size_t dOff = (size_t)(p.y / bw) * dp + (size_t)(p.x / bw) * (fi->blockBytes ? fi->blockBytes : fi->bitsPerPixel / 8);
    for (UINT y = 0; y < rows; y++) {
        if (sOff + (size_t)y * sp + rowBytes > S.shadow.size() || dOff + (size_t)y * dp + rowBytes > D.shadow.size())
            return D3DERR_INVALIDCALL;
        memcpy(D.shadow.data() + dOff + (size_t)y * dp, S.shadow.data() + sOff + (size_t)y * sp, rowBytes);
    }
    return D3D_OK;
}

static void ensureShadow(D3D9MDeviceImpl* I, D3D9MTexStorage* st, UINT f, UINT l, bool needContents) {
    LevelData& L = st->level(f, l);
    if (L.shadowValid) return;
    if (needContents) I->syncShadowIfNeeded(st, f, l);
    else {
        L.shadow.resize((size_t)d3dPitch(st->fi, st->levelWidth(l)) * d3dRows(st->fi, st->levelHeight(l)));
        L.shadowValid = true;
    }
}

HRESULT D3D9MDevice::GetRenderTargetData(D3D9MSurface* rtS, D3D9MSurface* dst) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    if (!rtS || !dst || !rtS->m_storage || !dst->m_storage) return D3DERR_INVALIDCALL;
    D3D9MTexStorage* s = rtS->m_storage;
    D3D9MTexStorage* d = dst->m_storage;
    if (s->format != d->format && !(s->fi->mtl == d->fi->mtl && s->fi->conv == d->fi->conv)) return D3DERR_INVALIDCALL;
    I->readbackLevel(s, rtS->m_face, rtS->m_level);
    ensureShadow(I, d, dst->m_face, dst->m_level, false);
    RECT r = {0, 0, (LONG)s->levelWidth(rtS->m_level), (LONG)s->levelHeight(rtS->m_level)};
    HRESULT hr = copyShadow(s, rtS->m_face, rtS->m_level, r, d, dst->m_face, dst->m_level, POINT{0, 0});
    if (SUCCEEDED(hr) && !d->cpuOnly) I->uploadRegion(d, dst->m_face, dst->m_level, r);
    return hr;
}

HRESULT D3D9MDevice::GetFrontBufferData(UINT, D3D9MSurface* dst) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    if (!dst || !dst->m_storage) return D3DERR_INVALIDCALL;
    if (!I->frontBuffer) return GetRenderTargetData(I->backBuffer, dst);
    D3D9MTexStorage* d = dst->m_storage;
    if (d->fi->mtl != MTLPixelFormatBGRA8Unorm || d->fi->conv != CONV_NONE) return D3DERR_INVALIDCALL;
    const UINT w = (UINT)I->frontBuffer.width, h = (UINT)I->frontBuffer.height;
    if (d->levelWidth(dst->m_level) < w || d->levelHeight(dst->m_level) < h) return D3DERR_INVALIDCALL;
    id<MTLBuffer> buf = [I->dev newBufferWithLength:(NSUInteger)w * h * 4 options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> be = I->blitEncoder();
    [be copyFromTexture:I->frontBuffer sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                 sourceSize:MTLSizeMake(w, h, 1) toBuffer:buf destinationOffset:0 destinationBytesPerRow:w * 4
        destinationBytesPerImage:(NSUInteger)w * h * 4];
    [be endEncoding];
    I->submit(true, false);
    ensureShadow(I, d, dst->m_face, dst->m_level, false);
    LevelData& L = d->level(dst->m_face, dst->m_level);
    const UINT pitch = d3dPitch(d->fi, d->levelWidth(dst->m_level));
    for (UINT y = 0; y < h; y++) memcpy(L.shadow.data() + (size_t)y * pitch, (const uint8_t*)buf.contents + (size_t)y * w * 4, w * 4);
    I->retire(buf, I->serialCounter);   // R4: the completion queue may still hold it (deferred release)
    return D3D_OK;
}

HRESULT D3D9MDevice::UpdateSurface(D3D9MSurface* src, CONST RECT* sr, D3D9MSurface* dst, CONST POINT* dp) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    if (!src || !dst || !src->m_storage || !dst->m_storage) return D3DERR_INVALIDCALL;
    D3D9MTexStorage* s = src->m_storage;
    D3D9MTexStorage* d = dst->m_storage;
    if (s->fi->mtl != d->fi->mtl || s->fi->conv != d->fi->conv || s->fi->depth) return D3DERR_INVALIDCALL;
    RECT r = sr ? *sr : RECT{0, 0, (LONG)s->levelWidth(src->m_level), (LONG)s->levelHeight(src->m_level)};
    POINT p = dp ? *dp : POINT{0, 0};
    ensureShadow(I, s, src->m_face, src->m_level, true);
    const bool coversAll = p.x == 0 && p.y == 0 && (UINT)(r.right - r.left) >= d->levelWidth(dst->m_level) &&
                           (UINT)(r.bottom - r.top) >= d->levelHeight(dst->m_level);
    ensureShadow(I, d, dst->m_face, dst->m_level, !coversAll);
    HRESULT hr = copyShadow(s, src->m_face, src->m_level, r, d, dst->m_face, dst->m_level, p);
    if (FAILED(hr)) return hr;
    if (!d->cpuOnly) {
        RECT dr = {p.x, p.y, p.x + (r.right - r.left), p.y + (r.bottom - r.top)};
        I->uploadRegion(d, dst->m_face, dst->m_level, dr);
    }
    return D3D_OK;
}

HRESULT D3D9MDevice::UpdateTexture(D3D9MBaseTexture* src, D3D9MBaseTexture* dst) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    if (!src || !dst || !src->m_storage || !dst->m_storage) return D3DERR_INVALIDCALL;
    D3D9MTexStorage* s = src->m_storage;
    D3D9MTexStorage* d = dst->m_storage;
    if (s->faces != d->faces || s->fi->mtl != d->fi->mtl || s->fi->conv != d->fi->conv) return D3DERR_INVALIDCALL;
    // Match levels by size (the source may have more, larger levels).
    UINT sl0 = 0;
    while (sl0 < s->levels && s->levelWidth(sl0) > d->width) sl0++;
    const bool autogen = (d->usage & D3DUSAGE_AUTOGENMIPMAP) != 0;
    // Only the source's dirty region (D3D9; level 0 pixels, scaled per level). native port: a
    // source with no dirty region is copied whole, as before (D3D9 copies nothing; a destination
    // created again after a reset keeps its contents this way).
    const bool partial = s->type == D3DRTYPE_TEXTURE && !s->dirtyAll && s->dirty.right > s->dirty.left &&
                         s->dirty.bottom > s->dirty.top;
    for (UINT f = 0; f < s->faces; f++)
        for (UINT dl = 0; dl < d->levels && sl0 + dl < s->levels; dl++) {
            if (autogen && dl > 0) break;
            const UINT sl = sl0 + dl;
            ensureShadow(I, s, f, sl, true);
            ensureShadow(I, d, f, dl, false);
            const LONG lw = (LONG)s->levelWidth(sl), lh = (LONG)s->levelHeight(sl);
            RECT r = {0, 0, lw, lh};
            if (partial) {
                const LONG a = (1 << sl) - 1;
                r = {s->dirty.left >> sl, s->dirty.top >> sl, (s->dirty.right + a) >> sl, (s->dirty.bottom + a) >> sl};
                if (s->fi->blockBytes) {   // whole blocks
                    r.left &= ~3;
                    r.top &= ~3;
                    r.right = (r.right + 3) & ~3;
                    r.bottom = (r.bottom + 3) & ~3;
                }
                r.left = std::max<LONG>(0, std::min(r.left, lw));
                r.top = std::max<LONG>(0, std::min(r.top, lh));
                r.right = std::min(r.right, lw);
                r.bottom = std::min(r.bottom, lh);
                if (r.right <= r.left || r.bottom <= r.top) continue;
            }
            if (FAILED(copyShadow(s, f, sl, r, d, f, dl, POINT{r.left, r.top}))) return D3DERR_INVALIDCALL;
            if (!d->cpuOnly) I->uploadRegion(d, f, dl, r);
        }
    if (autogen) d->mipsDirty = true;
    s->dirtyAll = false;
    s->dirty = {0, 0, 0, 0};
    return D3D_OK;
}

// =============================================================================================
// Present
// =============================================================================================
HRESULT D3D9MDevice::Present(CONST RECT* src, CONST RECT* dst, HWND wnd, CONST RGNDATA* dirty) {
    // native port: the late latch's wait happens here, outside the device lock (a loading thread
    // creating textures meanwhile is not held up), and the game's next frame starts after it
    double sleepFor = 0;
    const HRESULT hr = PresentLocked(src, dst, wnd, dirty, &sleepFor);
    if (sleepFor > 0) {
        struct timespec ts = {0, (long)(sleepFor * 1e9)};
        nanosleep(&ts, nullptr);
    }
    {
        D3D9M_API_LOCK(this);
        m->latch.slept += sleepFor;
        m->latch.frameStart = CACurrentMediaTime();
    }
    return hr;
}

HRESULT D3D9MDevice::PresentLocked(CONST RECT*, CONST RECT*, HWND, CONST RGNDATA*, double* sleepFor) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    // (late latch: what this frame cost the game, from its start to here)
    if (I->latch.frameStart > 0) {
        D3D9MDeviceImpl::LateLatch& L = I->latch;
        L.costs[L.costN++ % 32] = CACurrentMediaTime() - L.frameStart;
    }
    I->flushPendingClears();
    I->ensureCmd();
    I->endPass();
    @autoreleasepool {   // R4: drawable, descriptor, encoder
    D3D9MTexStorage* bb = I->backBuffer->m_storage;
    id<CAMetalDrawable> drawable = nil;
    id<MTLTexture> target = nil;
    if (I->layer) {
        const CFTimeInterval waitStart = CACurrentMediaTime();
        // (low latency: the one taken at the end of the last Present, unless the layer's size changed)
        drawable = I->pendingDrawable;
        I->pendingDrawable = nil;
        const CGSize ds = I->layer.drawableSize;
        if (drawable && (drawable.texture.width != (NSUInteger)ds.width || drawable.texture.height != (NSUInteger)ds.height))
            drawable = nil;
        if (!drawable) drawable = [I->layer nextDrawable];
        I->stats.drawableWaitSeconds += CACurrentMediaTime() - waitStart;
        target = drawable.texture;
    }
    if (!target) {
        if (!I->frontBuffer || I->frontBuffer.width != bb->width || I->frontBuffer.height != bb->height) {
            MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                          width:bb->width
                                                                                         height:bb->height
                                                                                      mipmapped:NO];
            td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            td.storageMode = MTLStorageModePrivate;
            I->retire(I->frontBuffer, I->serialCounter);   // R4: deferred release
            I->frontBuffer = [I->dev newTextureWithDescriptor:td];
        }
        target = I->frontBuffer;
    }
    // Gamma ramp LUT (identity when no ramp is set).  D3D9 applies the device gamma ramp only to a
    // full-screen swap chain; in windowed mode SetGammaRamp is stored but has no visible effect (R3).
    RingAlloc lut = I->ring.alloc(256 * 16, 256);
    float* l = (float*)lut.ptr;
    const bool applyRamp = !I->pp.Windowed;
    for (int i = 0; i < 256; i++) {
        l[4 * i + 0] = applyRamp ? I->gamma.red[i] / 65535.0f : i / 255.0f;
        l[4 * i + 1] = applyRamp ? I->gamma.green[i] / 65535.0f : i / 255.0f;
        l[4 * i + 2] = applyRamp ? I->gamma.blue[i] / 65535.0f : i / 255.0f;
        l[4 * i + 3] = 1.0f;
    }
    MTLRenderPassDescriptor* pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = target;
    pd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    I->enc = [I->cmd renderCommandEncoderWithDescriptor:pd];
    [I->enc setRenderPipelineState:I->internalPipeline(2, target.pixelFormat, MTLPixelFormatInvalid, false, 0xF)];
    [I->enc setFragmentBuffer:lut.buf offset:lut.offset atIndex:1];
    const float ndc[4] = {-1, 1, 1, -1};
    const bool scaled = target.width != bb->width || target.height != bb->height;
    I->drawQuadInPass(2, ndc, nullptr, nullptr, 0.0f, bb->tex, scaled ? I->linearClamp : I->pointClamp);
    I->endPass();
    bb->lastUse = I->curSerial;
    if (drawable) {
        if (I->presentTrace) {
            const auto trace = I->presentTrace;
            const uint64_t frame = I->stats.frames;
            const double submitted = CACurrentMediaTime();
            const unsigned width = (unsigned)target.width, height = (unsigned)target.height;
            const bool vsync = I->layer.displaySyncEnabled;
            const double frameStart = I->latch.frameStart;
            [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
                trace->record(frame, submitted, shown.presentedTime, CACurrentMediaTime(), width, height, vsync, frameStart);
            }];
        }
        if (I->latch.on && I->lowLatency && I->layer.displaySyncEnabled) {
            // a frame shown more than a refresh and a half after the one before missed its vsync
            const auto misses = I->latch.misses;
            const auto last = I->latch.lastPresented;
            double interval = 0;
            {
                const D3D9MDeviceImpl::LateLatch& L = I->latch;
                const int n = std::min(L.intervalN, 16);
                if (n >= 8) {
                    double v[16];
                    std::copy(L.intervals, L.intervals + n, v);
                    std::nth_element(v, v + n / 2, v + n);
                    interval = v[n / 2];
                }
            }
            [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
                const double t = shown.presentedTime;
                if (t <= 0) return;
                const double prev = last->exchange(t);
                if (interval > 0 && prev > 0 && t - prev > 1.5 * interval) misses->fetch_add(1);
            }];
        }
        [I->cmd presentDrawable:drawable];
    }
    I->submit(false, true);
    // native port: low latency - the next frame waits for its drawable here, before the game reads
    // its input, so what it reads is on screen one refresh later (see lowLatency)
    if (drawable && I->lowLatency) {
        const CFTimeInterval waitStart = CACurrentMediaTime();
        I->pendingDrawable = [I->layer nextDrawable];
        const CFTimeInterval got = CACurrentMediaTime();
        I->stats.drawableWaitSeconds += got - waitStart;
        // late latch: the drawable came at a vsync (it was waited for): start the next frame as late
        // as the frame's recent cost and the margin allow before the next vsync
        D3D9MDeviceImpl::LateLatch& L = I->latch;
        if (L.on && I->layer.displaySyncEnabled) {
            const bool paced = got - waitStart > 0.0005;
            if (paced) {
                if (L.lastVsync > 0 && got - L.lastVsync < 0.05) L.intervals[L.intervalN++ % 16] = got - L.lastVsync;
                L.lastVsync = got;
            } else
                L.lastVsync = 0;
            // a missed vsync since the last frame: a wider margin; otherwise it narrows slowly
            const int missed = L.misses->load();
            if (missed != L.seenMisses) {
                L.seenMisses = missed;
                L.margin = std::min(L.margin + 0.002, 0.02);
            } else
                L.margin = std::max(L.margin - 0.000002, 0.003);   // (2 ms back in about 10 s at 100 Hz)
            const int n = std::min(L.intervalN, 16), c = std::min(L.costN, 32);
            if (paced && n >= 8 && c >= 8) {
                double v[16];
                std::copy(L.intervals, L.intervals + n, v);
                std::nth_element(v, v + n / 2, v + n);
                const double refresh = v[n / 2];
                const double cost = *std::max_element(L.costs, L.costs + c);   // (the worst of the last frames)
                const double sleep = refresh - cost - L.margin - (CACurrentMediaTime() - got);
                if (sleep > 0.0005 && sleep < refresh) *sleepFor = sleep;
            }
        }
    }
    }   // @autoreleasepool
    I->stats.frames++;
    I->stats.ringBytesPeak = std::max<uint64_t>(I->stats.ringBytesPeak, I->ring.bytesThisFrame());
    return D3D_OK;
}

// =============================================================================================
// shader key recording / parallel precompilation
// =============================================================================================
namespace {
// "D9M2": the vertex keys, the fragment keys, then the FastKeys of the generated pipelines.
// ("D9MK" files, before the lights became uniforms, are stale: their light-type keys are ignored.)
struct KeyFileHeader {
    char magic[4];
    uint32_t vsKeySize, fsKeySize, vsCount, fsCount;
    uint32_t psoKeySize, psoCount;
};
}

HRESULT D3D9MDevice::SaveShaderKeys(const char* path) {
    D3D9M_API_LOCK(this);
    // native port: written next to the file and renamed over it. Truncated in place, a client
    // starting at that moment (a second instance, an automated run) read a short file, rejected it
    // as stale and prewarmed nothing: every pipeline compiled again in the middle of its frames.
    const std::string tmp = std::string(path) + ".tmp" + std::to_string((long)getpid());
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return D3DERR_INVALIDCALL;
    KeyFileHeader h = {{'D', '9', 'M', '2'}, (uint32_t)sizeof(VSKey), (uint32_t)sizeof(FSKey),
                       (uint32_t)m->vsCache.size(), (uint32_t)m->fsCache.size(),
                       (uint32_t)sizeof(FastKey), (uint32_t)m->savedPsoKeys.size()};
    fwrite(&h, sizeof h, 1, f);
    for (auto& kv : m->vsCache) fwrite(kv.first.data(), 1, kv.first.size(), f);
    for (auto& kv : m->fsCache) fwrite(kv.first.data(), 1, kv.first.size(), f);
    for (auto& k : m->savedPsoKeys) fwrite(k.data(), 1, k.size(), f);
    const bool ok = !ferror(f);
    if (fclose(f) != 0 || !ok || rename(tmp.c_str(), path) != 0) {
        unlink(tmp.c_str());
        return D3DERR_INVALIDCALL;
    }
    return D3D_OK;
}

uint64_t d3d9m::customStageIdent(const char* msl, const char* entry) {
    uint64_t h = 1469598103934665603ull;
    for (const char* p = msl ? msl : ""; *p; ++p) h = (h ^ (uint8_t)*p) * 1099511628211ull;
    h = (h ^ 0) * 1099511628211ull;
    for (const char* p = entry ? entry : ""; *p; ++p) h = (h ^ (uint8_t)*p) * 1099511628211ull;
    return h | (1ull << 63);
}

// The registry's function of a custom stage identity (d3dx_fxlib: every effect pass's vertex and
// pixel entry points, every ps.1.x / vs.1.x replacement); false for any other (a custom pipeline
// made from other MSL text). Thread-safe (built once).
static bool customStageSource(uint64_t ident, const char** msl, std::string* entry) {
    struct Src { const char* msl; std::string entry; };
    static const std::unordered_map<uint64_t, Src> table = [] {
        std::unordered_map<uint64_t, Src> t;
        for (const fx::EffectDef& e : fx::effects())
            for (const fx::TechniqueDef& tq : e.techniques)
                for (const fx::PassDef& p : tq.passes)
                    for (const std::string* en : {&p.vsEntry, &p.psEntry})
                        if (!en->empty()) t[customStageIdent(e.msl, en->c_str())] = {e.msl, *en};
        for (const fx::ShaderDef& s : fx::shaders()) t[customStageIdent(s.msl, s.entry.c_str())] = {s.msl, s.entry};
        return t;
    }();
    auto it = table.find(ident);
    if (it == table.end()) return false;
    if (msl) *msl = it->second.msl;
    if (entry) *entry = it->second.entry;
    return true;
}

static id<MTLFunction> compileKeyFunction(id<MTLDevice> dev, bool vs, const std::string& key) {
    std::string src;
    if (vs) { VSKey k; memcpy(&k, key.data(), sizeof k); src = generateVS(k); }
    else { FSKey k; memcpy(&k, key.data(), sizeof k); src = generateFS(k); }
    static const char* salt = getenv("D3D9M_SHADER_SALT");
    if (salt) src += std::string("\n// salt ") + salt + "\n";
    MTLCompileOptions* opt = compileOptions(true);
    NSError* e = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:@(src.c_str()) options:opt error:&e];
    return lib ? [lib newFunctionWithName:vs ? @"ff_vs" : @"ff_fs"] : nil;
}

int D3D9MDevice::PrecompileShaderKeys(const char* path) {
    D3D9M_API_LOCK(this);
    D3D9MDeviceImpl* I = m;
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    KeyFileHeader h;
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "D9M2", 4) != 0 || h.vsKeySize != sizeof(VSKey) ||
        h.fsKeySize != sizeof(FSKey) || h.psoKeySize != sizeof(FastKey)) {
        fclose(f);
        return 0;   // missing or stale (key layout changed)
    }
    struct Job { bool vs; std::string key; id<MTLFunction> fn; };
    std::vector<Job> jobs;
    for (uint32_t i = 0; i < h.vsCount + h.fsCount; i++) {
        const bool vs = i < h.vsCount;
        std::string k(vs ? sizeof(VSKey) : sizeof(FSKey), '\0');
        if (fread(&k[0], 1, k.size(), f) != k.size()) break;
        if ((vs ? I->vsCache : I->fsCache).count(k)) continue;
        jobs.push_back({vs, std::move(k), nil});
    }
    std::vector<std::string> psoKeys;
    for (uint32_t i = 0; i < h.psoCount; i++) {
        std::string k(sizeof(FastKey), '\0');
        if (fread(&k[0], 1, k.size(), f) != k.size()) break;
        if (I->savedPsoKeys.insert(k).second) psoKeys.push_back(std::move(k));
    }
    fclose(f);
    const CFTimeInterval t0 = CACurrentMediaTime();
    Job* jp = jobs.data();
    id<MTLDevice> dev = I->dev;
    // R4: global-queue workers run blocks without an autorelease pool, and the NSString source, the
    // compile options and Metal's compiler reply data are autoreleased - each block drains its own.
    dispatch_apply(jobs.size(), dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t i) {
        @autoreleasepool {
            Job& j = jp[i];
            j.fn = compileKeyFunction(dev, j.vs, j.key);
        }
    });
    int n = 0;
    for (Job& j : jobs) {
        if (!j.fn) continue;
        (j.vs ? I->vsCache : I->fsCache)[j.key] = j.fn;
        n++;
    }
    I->stats.shaderCompiles += (uint64_t)n;
    I->stats.precompiledShaders += (uint64_t)n;
    I->stats.shaderCompileSeconds += CACurrentMediaTime() - t0;

    // The pipelines of earlier runs are built on GCD workers while the game goes on (menus, lobby,
    // world loading); a draw that needs one before it is ready builds it itself as before. Their
    // functions were compiled above (or are compiled by the job); Metal's pipeline creation is
    // thread-safe and the job touches no device state but the prewarm's own map.
    if (!psoKeys.empty() && !getenv("D3D9M_NO_PIPELINE_PREWARM")) {
        // A custom stage (k.vs / k.fs: customStageIdent) is one of the registry's effect / shader
        // functions: the job compiles its source itself (the effect creating the same library on
        // the API thread finds it in Metal's shader cache); one the registry lacks is skipped.
        struct PsoJob { std::string key; id<MTLFunction> vs, fs; uint64_t vsIdent, fsIdent; };
        auto pjobs = std::make_shared<std::vector<PsoJob>>();
        pjobs->reserve(psoKeys.size());
        for (std::string& k : psoKeys) {
            FastKey fk;
            memcpy(&fk, k.data(), sizeof fk);
            const uint64_t vi = (uint64_t)(uintptr_t)fk.k.vs, fi = (uint64_t)(uintptr_t)fk.k.fs;
            if ((vi && !customStageSource(vi, nullptr, nullptr)) || (fi && !customStageSource(fi, nullptr, nullptr)))
                continue;
            auto vc = vi ? I->vsCache.end() : I->vsCache.find(keyBytes(&fk.v, sizeof fk.v));
            auto fc = fi ? I->fsCache.end() : I->fsCache.find(keyBytes(&fk.f, sizeof fk.f));
            pjobs->push_back({std::move(k), vc != I->vsCache.end() ? vc->second : nil,
                              fc != I->fsCache.end() ? fc->second : nil, vi, fi});
        }
        if (!I->prewarm) I->prewarm = std::make_shared<D3D9MPsoPrewarm>();
        std::shared_ptr<D3D9MPsoPrewarm> pw = I->prewarm;
        if (!pw->group) pw->group = dispatch_group_create();
        pw->jobs++;
        dispatch_group_async(pw->group, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            const CFTimeInterval t1 = CACurrentMediaTime();
            // the custom functions first (one library per source), then every pipeline in parallel
            std::unordered_map<uint64_t, id<MTLFunction>> customFns;
            {
                std::unordered_map<const char*, id<MTLLibrary>> libs;
                for (const PsoJob& j : *pjobs)
                    for (uint64_t ident : {j.vsIdent, j.fsIdent}) {
                        if (!ident || customFns.count(ident) || pw->cancel) continue;
                        @autoreleasepool {
                            const char* msl = nullptr;
                            std::string entry;
                            customStageSource(ident, &msl, &entry);
                            auto li = libs.find(msl);
                            if (li == libs.end()) {
                                NSError* e = nil;
                                const std::string src = std::string(mslPrelude()) + "\n" + msl;
                                li = libs.emplace(msl, [dev newLibraryWithSource:@(src.c_str()) options:compileOptions(true)
                                                                            error:&e]).first;
                            }
                            customFns[ident] = li->second ? [li->second newFunctionWithName:@(entry.c_str())] : nil;
                        }
                    }
            }
            PsoJob* js = pjobs->data();
            const std::unordered_map<uint64_t, id<MTLFunction>>* cfn = &customFns;
            dispatch_apply(pjobs->size(), dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^(size_t i) {
                if (pw->cancel) return;
                @autoreleasepool {
                    PsoJob& j = js[i];
                    FastKey fk;
                    memcpy(&fk, j.key.data(), sizeof fk);
                    auto custom = [cfn](uint64_t ident) -> id<MTLFunction> {
                        auto it = cfn->find(ident);
                        return it != cfn->end() ? it->second : nil;
                    };
                    id<MTLFunction> vsFn = j.vsIdent ? custom(j.vsIdent)
                                           : j.vs    ? j.vs
                                                     : compileKeyFunction(dev, true, keyBytes(&fk.v, sizeof fk.v));
                    id<MTLFunction> fsFn = j.fsIdent ? custom(j.fsIdent)
                                           : j.fs    ? j.fs
                                                     : compileKeyFunction(dev, false, keyBytes(&fk.f, sizeof fk.f));
                    NSError* e = nil;
                    id<MTLRenderPipelineState> pso =
                        vsFn && fsFn ? [dev newRenderPipelineStateWithDescriptor:pipelineDescriptor(fk, vsFn, fsFn) error:&e] : nil;
                    if (!pso) {
                        pw->failed++;
                        return;
                    }
                    std::lock_guard<std::mutex> g(pw->lock);
                    pw->ready.emplace(std::move(j.key), pso);
                    pw->built++;
                }
            });
            pw->jobs--;
            if (!pw->cancel)
                logf("%llu pipelines of earlier runs built in the background in %.0f ms (%llu failed)",
                     (unsigned long long)pw->built.load(), (CACurrentMediaTime() - t1) * 1000.0,
                     (unsigned long long)pw->failed.load());
        });
    }
    return n;
}

int D3D9MDevice::PrewarmedPipelines(bool* pRunning) {
    D3D9M_API_LOCK(this);
    if (pRunning) *pRunning = m->prewarm && m->prewarm->jobs > 0;
    return m->prewarm ? (int)m->prewarm->built.load() : 0;
}
