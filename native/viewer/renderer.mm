// renderer.mm - see renderer.h.
#import "renderer.h"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

// MSL is compiled at runtime (the offline `metal` compiler is not installed).
static const char* kShaderSource = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct VIn {
    float3 pos     [[attribute(0)]];
    float3 nrm     [[attribute(1)]];
    float2 uv      [[attribute(2)]];
    ushort4 joints [[attribute(3)]];
    float4 weights [[attribute(4)]];
    float4 color   [[attribute(5)]];
};

struct Uniforms {
    float4x4 viewProj;
    float4 lightDir;   // xyz: direction the light travels
    float4 params;     // x: shade mode, y: has texture, z: alpha test, w: palette size
};

struct VOut {
    float4 pos [[position]];
    float3 nrm;
    float2 uv;
    float4 color;
    float3 wcolor;
};

static float3 jointColor(uint j) {
    return fract(sin(float3(j * 12.9898 + 1.0, j * 78.233 + 2.0, j * 37.719 + 3.0)) * 43758.5453);
}

vertex VOut vs_main(VIn in [[stage_in]],
                    constant Uniforms& u [[buffer(1)]],
                    const device float4x4* pal [[buffer(2)]]) {
    float4x4 m = pal[in.joints.x] * in.weights.x + pal[in.joints.y] * in.weights.y +
                 pal[in.joints.z] * in.weights.z + pal[in.joints.w] * in.weights.w;
    float4 wp = m * float4(in.pos, 1.0);
    VOut o;
    o.pos = u.viewProj * wp;
    o.nrm = (m * float4(in.nrm, 0.0)).xyz;
    o.uv = in.uv;
    o.color = in.color;
    o.wcolor = jointColor(in.joints.x) * in.weights.x + jointColor(in.joints.y) * in.weights.y +
               jointColor(in.joints.z) * in.weights.z + jointColor(in.joints.w) * in.weights.w;
    return o;
}

fragment float4 fs_main(VOut in [[stage_in]],
                        bool front [[front_facing]],
                        constant Uniforms& u [[buffer(1)]],
                        texture2d<float> tex [[texture(0)]],
                        sampler smp [[sampler(0)]]) {
    float3 n = normalize(in.nrm);
    if (!front) n = -n;
    int mode = int(u.params.x);
    float4 base;
    if (mode == 2) return float4(n * 0.5 + 0.5, 1.0);
    if (mode == 0) {
        base = u.params.y > 0.5 ? tex.sample(smp, in.uv) : float4(0.75, 0.75, 0.75, 1.0);
        if (u.params.z > 0.5 && base.a < 0.5) discard_fragment();
    } else if (mode == 3) {
        base = float4(in.wcolor, 1.0);
    } else {
        base = in.color;
    }
    float ndl = max(dot(n, -u.lightDir.xyz), 0.0);
    float3 c = base.rgb * (0.55 + 0.70 * ndl);
    return float4(c, 1.0);
}
)MSL";

namespace {

#pragma pack(push, 1)
struct GPUVertex {
    float pos[3];
    float nrm[3];
    float uv[2];
    uint16_t joints[4];
    float weights[4];
    uint8_t color[4];
};
#pragma pack(pop)
static_assert(sizeof(GPUVertex) == 60, "vertex layout");

struct UniformsCPU {
    float viewProj[16];
    float lightDir[4];
    float params[4];
};

const int kFramesInFlight = 3;

struct GPUPiece {
    const ltb::Mesh* mesh = nullptr;
    id<MTLBuffer> vb[kFramesInFlight] = {nil, nil, nil};   // [1..2] only for VA meshes
    id<MTLBuffer> ib = nil;
    std::vector<GPUVertex> cpu;   // VA meshes: template vertices
    uint32_t indexCount = 0;
    int tex = -1;
    bool visible = true;
    bool alphaTest = false;
    bool va = false;
    int vaSlot = 0;
};

struct GPUModel {
    const ltb::Model* model = nullptr;
    std::vector<GPUPiece> pieces;
    id<MTLBuffer> palette[kFramesInFlight] = {nil, nil, nil};
    uint32_t paletteSize = 1;
    int slot = 0;
};

struct GPUTexture {
    id<MTLTexture> tex = nil;
    std::string path, info;
};

void pieceColor(const std::string& name, uint8_t out[4]) {
    uint32_t h = 2166136261u;
    for (char c : name) h = (h ^ (uint8_t)c) * 16777619u;
    out[0] = (uint8_t)(90 + (h & 0x7f));
    out[1] = (uint8_t)(90 + ((h >> 8) & 0x7f));
    out[2] = (uint8_t)(90 + ((h >> 16) & 0x7f));
    out[3] = 255;
}

}  // namespace

struct Renderer::Impl {
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLLibrary> library = nil;
    std::map<int, id<MTLRenderPipelineState>> pipelines;   // by sample count
    id<MTLDepthStencilState> depthState = nil;
    id<MTLSamplerState> sampler = nil;
    std::vector<GPUTexture> textures;
    std::map<std::string, int> texCache;
    int checker = -1;
    std::vector<GPUModel> models;
    dispatch_semaphore_t inflight;
    int frameSlot = 0;
    // render targets
    id<MTLTexture> winMSAA = nil, winDepth = nil;
    id<MTLTexture> offColor = nil, offMSAA = nil, offDepth = nil;

    id<MTLRenderPipelineState> pipeline(int samples, MTLPixelFormat fmt, std::string* err) {
        auto it = pipelines.find(samples);
        if (it != pipelines.end()) return it->second;
        MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
        struct A { MTLVertexFormat f; size_t off; } attrs[] = {
            {MTLVertexFormatFloat3, offsetof(GPUVertex, pos)},
            {MTLVertexFormatFloat3, offsetof(GPUVertex, nrm)},
            {MTLVertexFormatFloat2, offsetof(GPUVertex, uv)},
            {MTLVertexFormatUShort4, offsetof(GPUVertex, joints)},
            {MTLVertexFormatFloat4, offsetof(GPUVertex, weights)},
            {MTLVertexFormatUChar4Normalized, offsetof(GPUVertex, color)},
        };
        for (int i = 0; i < 6; i++) {
            vd.attributes[i].format = attrs[i].f;
            vd.attributes[i].offset = attrs[i].off;
            vd.attributes[i].bufferIndex = 0;
        }
        vd.layouts[0].stride = sizeof(GPUVertex);
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [library newFunctionWithName:@"vs_main"];
        pd.fragmentFunction = [library newFunctionWithName:@"fs_main"];
        pd.vertexDescriptor = vd;
        pd.colorAttachments[0].pixelFormat = fmt;
        pd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        pd.rasterSampleCount = samples;
        NSError* e = nil;
        id<MTLRenderPipelineState> ps = [device newRenderPipelineStateWithDescriptor:pd error:&e];
        if (!ps) {
            if (err) *err = std::string("pipeline: ") + e.localizedDescription.UTF8String;
            return nil;
        }
        pipelines[samples] = ps;
        return ps;
    }

    id<MTLTexture> makeTarget(MTLPixelFormat fmt, int w, int h, int samples, MTLTextureUsage usage) {
        MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt
                                                                                     width:w
                                                                                    height:h
                                                                                 mipmapped:NO];
        d.textureType = samples > 1 ? MTLTextureType2DMultisample : MTLTextureType2D;
        d.sampleCount = samples;
        d.usage = usage;
        d.storageMode = MTLStorageModePrivate;
        return [device newTextureWithDescriptor:d];
    }
};

Renderer::Renderer() : impl_(new Impl) {}
Renderer::~Renderer() = default;

id<MTLDevice> Renderer::device() const { return impl_->device; }

const char* Renderer::deviceName() const { return impl_->device ? impl_->device.name.UTF8String : "none"; }

bool Renderer::init(std::string* err) {
    Impl& I = *impl_;
    I.device = MTLCreateSystemDefaultDevice();
    if (!I.device) {
        if (err) *err = "no Metal device";
        return false;
    }
    I.queue = [I.device newCommandQueue];
    NSError* e = nil;
    MTLCompileOptions* co = [MTLCompileOptions new];
    I.library = [I.device newLibraryWithSource:@(kShaderSource) options:co error:&e];
    if (!I.library) {
        if (err) *err = std::string("shader compile: ") + e.localizedDescription.UTF8String;
        return false;
    }
    MTLDepthStencilDescriptor* dd = [MTLDepthStencilDescriptor new];
    dd.depthCompareFunction = MTLCompareFunctionLessEqual;
    dd.depthWriteEnabled = YES;
    I.depthState = [I.device newDepthStencilStateWithDescriptor:dd];
    MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
    sd.minFilter = MTLSamplerMinMagFilterLinear;
    sd.magFilter = MTLSamplerMinMagFilterLinear;
    sd.mipFilter = MTLSamplerMipFilterLinear;
    sd.sAddressMode = MTLSamplerAddressModeRepeat;   // D3DTADDRESS_WRAP
    sd.tAddressMode = MTLSamplerAddressModeRepeat;
    sd.maxAnisotropy = 8;
    I.sampler = [I.device newSamplerStateWithDescriptor:sd];
    I.inflight = dispatch_semaphore_create(kFramesInFlight);
    return true;
}

// ---------------------------------------------------------------------------
// textures

static id<MTLTexture> uploadRGBA(id<MTLDevice> dev, id<MTLCommandQueue> q, const std::vector<uint8_t>& rgba,
                                 uint32_t w, uint32_t h, bool mips) {
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                 width:w
                                                                                height:h
                                                                             mipmapped:mips];
    d.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    [t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:rgba.data() bytesPerRow:w * 4];
    if (mips && t.mipmapLevelCount > 1) {
        id<MTLCommandBuffer> cb = [q commandBuffer];
        id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
        [be generateMipmapsForTexture:t];
        [be endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
    }
    return t;
}

int Renderer::loadTexture(const std::string& path, std::string* err, bool cpuDecode) {
    Impl& I = *impl_;
    std::string key = path + (cpuDecode ? "#rgba" : "");
    auto it = I.texCache.find(key);
    if (it != I.texCache.end()) return it->second;
    dtx::Image img;
    if (!dtx::load(path, img, err)) return -1;
    GPUTexture gt;
    gt.path = path;
    bool bc = img.isCompressed() && !cpuDecode && I.device.supportsBCTextureCompression;
    if (bc) {
        MTLPixelFormat fmt = img.bpp == dtx::BPP_S3TC_DXT1   ? MTLPixelFormatBC1_RGBA
                             : img.bpp == dtx::BPP_S3TC_DXT3 ? MTLPixelFormatBC2_RGBA
                                                             : MTLPixelFormatBC3_RGBA;
        const uint32_t bb = dtx::blockBytes(img.bpp);
        // Only levels that hold whole 4x4 blocks: CalcImageSize() stores
        // fewer bytes than one block for 1x1/2x2 mips.
        size_t levels = 0;
        for (auto& m : img.mips) {
            size_t need = (size_t)((m.width + 3) / 4) * ((m.height + 3) / 4) * bb;
            if (m.width < 4 || m.height < 4 || m.data.size() < need) break;
            levels++;
        }
        if (levels == 0) levels = 1;
        MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt
                                                                                     width:img.width
                                                                                    height:img.height
                                                                                 mipmapped:NO];
        d.mipmapLevelCount = levels;
        d.usage = MTLTextureUsageShaderRead;
        gt.tex = [I.device newTextureWithDescriptor:d];
        for (size_t l = 0; l < levels; l++) {
            const dtx::Mip& m = img.mips[l];
            std::vector<uint8_t> padded;
            const uint8_t* src = m.data.data();
            size_t need = (size_t)((m.width + 3) / 4) * ((m.height + 3) / 4) * bb;
            if (m.data.size() < need) {
                padded = m.data;
                padded.resize(need, 0);
                src = padded.data();
            }
            [gt.tex replaceRegion:MTLRegionMake2D(0, 0, m.width, m.height)
                      mipmapLevel:l
                        withBytes:src
                      bytesPerRow:((m.width + 3) / 4) * bb];
        }
        char buf[160];
        snprintf(buf, sizeof buf, "%ux%u %s -> MTLPixelFormatBC%d_RGBA, %zu/%zu mips", img.width, img.height,
                 dtx::bppName(img.bpp), img.bpp == dtx::BPP_S3TC_DXT1 ? 1 : img.bpp == dtx::BPP_S3TC_DXT3 ? 2 : 3,
                 levels, img.mips.size());
        gt.info = buf;
    } else if (img.bpp == dtx::BPP_32 && !cpuDecode) {
        // A8R8G8B8 in memory = B,G,R,A bytes = MTLPixelFormatBGRA8Unorm
        MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                     width:img.width
                                                                                    height:img.height
                                                                                 mipmapped:NO];
        d.mipmapLevelCount = img.mips.size();
        d.usage = MTLTextureUsageShaderRead;
        gt.tex = [I.device newTextureWithDescriptor:d];
        for (size_t l = 0; l < img.mips.size(); l++)
            [gt.tex replaceRegion:MTLRegionMake2D(0, 0, img.mips[l].width, img.mips[l].height)
                      mipmapLevel:l
                        withBytes:img.mips[l].data.data()
                      bytesPerRow:img.mips[l].width * 4];
        char buf[160];
        snprintf(buf, sizeof buf, "%ux%u BPP_32 -> MTLPixelFormatBGRA8Unorm, %zu mips", img.width, img.height,
                 img.mips.size());
        gt.info = buf;
    } else {
        std::vector<uint8_t> rgba;
        if (!dtx::decodeRGBA(img, 0, rgba)) {
            if (err) *err = std::string("cannot decode ") + dtx::bppName(img.bpp);
            return -1;
        }
        gt.tex = uploadRGBA(I.device, I.queue, rgba, img.width, img.height, true);
        char buf[160];
        snprintf(buf, sizeof buf, "%ux%u %s -> CPU decode RGBA8 + generated mips", img.width, img.height,
                 dtx::bppName(img.bpp));
        gt.info = buf;
    }
    I.textures.push_back(gt);
    int id = (int)I.textures.size() - 1;
    I.texCache[key] = id;
    return id;
}

int Renderer::checkerTexture() {
    Impl& I = *impl_;
    if (I.checker >= 0) return I.checker;
    const uint32_t n = 256;
    std::vector<uint8_t> px(n * n * 4);
    for (uint32_t y = 0; y < n; y++)
        for (uint32_t x = 0; x < n; x++) {
            bool a = ((x / 32) + (y / 32)) & 1;
            uint8_t* p = &px[(y * n + x) * 4];
            p[0] = a ? 220 : 60;
            p[1] = a ? 60 : 60;
            p[2] = a ? 220 : 60;
            p[3] = 255;
            if (x < 32 && y < 32) { p[0] = 255; p[1] = 255; p[2] = 0; }   // marks UV (0,0) = top-left
        }
    GPUTexture gt;
    gt.tex = uploadRGBA(I.device, I.queue, px, n, n, true);
    gt.path = "<checker>";
    gt.info = "256x256 checker (yellow square = UV origin)";
    I.textures.push_back(gt);
    I.checker = (int)I.textures.size() - 1;
    return I.checker;
}

std::string Renderer::textureInfo(int tex) const {
    if (tex < 0 || (size_t)tex >= impl_->textures.size()) return "none";
    return impl_->textures[tex].info;
}

// ---------------------------------------------------------------------------
// models

int Renderer::addModel(const ltb::Model* model, int lod) {
    Impl& I = *impl_;
    GPUModel gm;
    gm.model = model;
    // palette = [skin (global * invBind) x N | global x N]; the second half is
    // used by vertex-animated meshes whose frames live in the bone effector's
    // space (rendermodelpiecelist.cpp: GetCachedTransform(GetBoneEffector())).
    gm.paletteSize = std::max<uint32_t>(1, 2 * (uint32_t)model->nodes.size());
    for (int s = 0; s < kFramesInFlight; s++)
        gm.palette[s] = [I.device newBufferWithLength:gm.paletteSize * 64 options:MTLResourceStorageModeShared];
    const uint32_t N = (uint32_t)model->nodes.size();
    for (const ltb::Piece& p : model->pieces) {
        GPUPiece gp;
        if (p.lods.empty()) {
            gm.pieces.push_back(std::move(gp));
            continue;
        }
        const ltb::LOD& l = p.lods[std::min<size_t>(std::max(lod, 0), p.lods.size() - 1)];
        if (!l.hasMesh || l.mesh.vertCount == 0 || l.mesh.indices.empty()) {
            gm.pieces.push_back(std::move(gp));
            continue;
        }
        const ltb::Mesh& m = l.mesh;
        gp.mesh = &m;
        uint8_t col[4];
        pieceColor(p.name, col);
        std::vector<GPUVertex> v(m.vertCount);
        for (uint32_t i = 0; i < m.vertCount; i++) {
            GPUVertex& g = v[i];
            std::memcpy(g.pos, &m.pos[3 * i], 12);
            if (!m.nrm.empty()) std::memcpy(g.nrm, &m.nrm[3 * i], 12);
            else { g.nrm[0] = 0; g.nrm[1] = 1; g.nrm[2] = 0; }
            if (!m.uv.empty()) std::memcpy(g.uv, &m.uv[2 * i], 8);
            else g.uv[0] = g.uv[1] = 0;
            float sum = 0;
            for (int k = 0; k < 4; k++) {
                uint16_t j = m.joints[4 * i + k];
                float w = m.weights[4 * i + k];
                if (j >= N || !(w > 0.0f)) { j = 0; w = 0; }
                g.joints[k] = j;
                g.weights[k] = w;
                sum += w;
            }
            if (sum < 1e-6f) {
                g.joints[0] = (uint16_t)(m.boneEffector < N ? m.boneEffector : 0);
                g.weights[0] = 1;
                g.weights[1] = g.weights[2] = g.weights[3] = 0;
            } else {
                for (float& w : g.weights) w /= sum;
            }
            if (m.kind == ltb::RO_VERTEX_ANIM) {
                g.joints[0] = (uint16_t)(N + (m.boneEffector < N ? m.boneEffector : 0));
                g.weights[0] = 1;
                g.joints[1] = g.joints[2] = g.joints[3] = 0;
                g.weights[1] = g.weights[2] = g.weights[3] = 0;
            }
            std::memcpy(g.color, col, 4);
        }
        gp.va = m.kind == ltb::RO_VERTEX_ANIM;
        int nvb = gp.va ? kFramesInFlight : 1;
        for (int s = 0; s < nvb; s++)
            gp.vb[s] = [I.device newBufferWithBytes:v.data() length:v.size() * sizeof(GPUVertex)
                                            options:MTLResourceStorageModeShared];
        if (gp.va) gp.cpu = v;
        gp.ib = [I.device newBufferWithBytes:m.indices.data() length:m.indices.size() * 2
                                     options:MTLResourceStorageModeShared];
        gp.indexCount = (uint32_t)m.indices.size();
        gm.pieces.push_back(std::move(gp));
    }
    I.models.push_back(std::move(gm));
    return (int)I.models.size() - 1;
}

void Renderer::setPieceAlphaTest(int model, size_t piece, bool on) {
    impl_->models[model].pieces[piece].alphaTest = on;
}

size_t Renderer::pieceCount(int model) const { return impl_->models[model].pieces.size(); }

void Renderer::setPieceTexture(int model, size_t piece, int tex) { impl_->models[model].pieces[piece].tex = tex; }

void Renderer::setPieceVisible(int model, size_t piece, bool visible) {
    impl_->models[model].pieces[piece].visible = visible;
}

void Renderer::setPose(int model, const anim::Pose& pose) {
    Impl& I = *impl_;
    GPUModel& gm = I.models[model];
    gm.slot = I.frameSlot;
    float* dst = (float*)gm.palette[gm.slot].contents;
    const size_t N = gm.model->nodes.size();
    for (size_t i = 0; i < gm.paletteSize; i++) {
        if (i < N && i < pose.skin.size()) vm::toGPU(pose.skin[i], dst + 16 * i);
        else if (i >= N && i - N < pose.global.size()) vm::toGPU(pose.global[i - N], dst + 16 * i);
        else vm::toGPU(vm::Mat4::identity(), dst + 16 * i);
    }
    std::vector<float> vpos;
    for (GPUPiece& gp : gm.pieces) {
        if (!gp.va || !gp.mesh) continue;
        gp.vaSlot = I.frameSlot;
        GPUVertex* v = (GPUVertex*)gp.vb[gp.vaSlot].contents;
        if (anim::vertexAnimPositions(*gp.mesh, pose, vpos)) {
            for (uint32_t i = 0; i < gp.mesh->vertCount; i++) {
                v[i] = gp.cpu[i];
                std::memcpy(v[i].pos, &vpos[3 * i], 12);
            }
        } else {
            std::memcpy(v, gp.cpu.data(), gp.cpu.size() * sizeof(GPUVertex));
        }
    }
}

static void encodeScene(Renderer::Impl& I, id<MTLRenderCommandEncoder> enc, const Camera& cam,
                        const RenderOptions& o, id<MTLRenderPipelineState> ps) {
    [enc setRenderPipelineState:ps];
    [enc setDepthStencilState:I.depthState];
    [enc setFrontFacingWinding:MTLWindingClockwise];   // D3D: clockwise = front
    [enc setCullMode:o.cull == 0 ? MTLCullModeNone : o.cull == 1 ? MTLCullModeBack : MTLCullModeFront];
    if (o.wireframe) [enc setTriangleFillMode:MTLTriangleFillModeLines];
    [enc setFragmentSamplerState:I.sampler atIndex:0];
    UniformsCPU u;
    vm::toGPU(cam.proj * cam.view, u.viewProj);
    vm::Vec3 L = vm::normalize(cam.lightDir);
    u.lightDir[0] = L.x; u.lightDir[1] = L.y; u.lightDir[2] = L.z; u.lightDir[3] = 0;
    for (GPUModel& gm : I.models) {
        [enc setVertexBuffer:gm.palette[gm.slot] offset:0 atIndex:2];
        for (GPUPiece& gp : gm.pieces) {
            if (!gp.visible || !gp.ib) continue;
            id<MTLTexture> t = (gp.tex >= 0 && (size_t)gp.tex < I.textures.size()) ? I.textures[gp.tex].tex : nil;
            u.params[0] = (float)(int)o.shade;
            u.params[1] = t ? 1.0f : 0.0f;
            u.params[2] = (o.alphaTest || gp.alphaTest) ? 1.0f : 0.0f;
            u.params[3] = (float)gm.paletteSize;
            [enc setVertexBytes:&u length:sizeof u atIndex:1];
            [enc setFragmentBytes:&u length:sizeof u atIndex:1];
            [enc setFragmentTexture:t atIndex:0];
            [enc setVertexBuffer:gp.vb[gp.va ? gp.vaSlot : 0] offset:0 atIndex:0];
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                            indexCount:gp.indexCount
                             indexType:MTLIndexTypeUInt16
                           indexBuffer:gp.ib
                     indexBufferOffset:0];
        }
    }
}

bool Renderer::renderOffscreen(int width, int height, std::vector<uint8_t>& rgba, std::string* err) {
    Impl& I = *impl_;
    const int samples = opts_.msaa > 1 ? opts_.msaa : 1;
    id<MTLRenderPipelineState> ps = I.pipeline(samples, MTLPixelFormatBGRA8Unorm, err);
    if (!ps) return false;
    if (!I.offColor || (int)I.offColor.width != width || (int)I.offColor.height != height) {
        I.offColor = I.makeTarget(MTLPixelFormatBGRA8Unorm, width, height, 1, MTLTextureUsageRenderTarget);
        I.offMSAA = samples > 1 ? I.makeTarget(MTLPixelFormatBGRA8Unorm, width, height, samples, MTLTextureUsageRenderTarget) : nil;
        I.offDepth = I.makeTarget(MTLPixelFormatDepth32Float, width, height, samples, MTLTextureUsageRenderTarget);
    }
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    if (samples > 1) {
        rp.colorAttachments[0].texture = I.offMSAA;
        rp.colorAttachments[0].resolveTexture = I.offColor;
        rp.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
    } else {
        rp.colorAttachments[0].texture = I.offColor;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    }
    rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].clearColor =
        MTLClearColorMake(opts_.clearColor[0], opts_.clearColor[1], opts_.clearColor[2], opts_.clearColor[3]);
    rp.depthAttachment.texture = I.offDepth;
    rp.depthAttachment.loadAction = MTLLoadActionClear;
    rp.depthAttachment.storeAction = MTLStoreActionDontCare;
    rp.depthAttachment.clearDepth = 1.0;
    id<MTLCommandBuffer> cb = [I.queue commandBuffer];
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
    encodeScene(I, enc, camera_, opts_, ps);
    [enc endEncoding];
    id<MTLBuffer> rb = [I.device newBufferWithLength:(size_t)width * height * 4 options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
    [be copyFromTexture:I.offColor
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(0, 0, 0)
                      sourceSize:MTLSizeMake(width, height, 1)
                        toBuffer:rb
               destinationOffset:0
          destinationBytesPerRow:(size_t)width * 4
        destinationBytesPerImage:(size_t)width * height * 4];
    [be endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status == MTLCommandBufferStatusError) {
        if (err) *err = std::string("GPU error: ") + cb.error.localizedDescription.UTF8String;
        return false;
    }
    const uint8_t* src = (const uint8_t*)rb.contents;
    rgba.resize((size_t)width * height * 4);
    for (size_t i = 0; i < (size_t)width * height; i++) {   // BGRA -> RGBA
        rgba[4 * i + 0] = src[4 * i + 2];
        rgba[4 * i + 1] = src[4 * i + 1];
        rgba[4 * i + 2] = src[4 * i + 0];
        rgba[4 * i + 3] = 255;
    }
    return true;
}

void Renderer::drawToLayer(CAMetalLayer* layer) {
    Impl& I = *impl_;
    @autoreleasepool {
        id<CAMetalDrawable> drawable = [layer nextDrawable];
        if (!drawable) return;
        const int samples = opts_.msaa > 1 ? opts_.msaa : 1;
        id<MTLRenderPipelineState> ps = I.pipeline(samples, layer.pixelFormat, nullptr);
        if (!ps) return;
        int w = (int)drawable.texture.width, h = (int)drawable.texture.height;
        if (!I.winDepth || (int)I.winDepth.width != w || (int)I.winDepth.height != h) {
            I.winMSAA = samples > 1 ? I.makeTarget(layer.pixelFormat, w, h, samples, MTLTextureUsageRenderTarget) : nil;
            I.winDepth = I.makeTarget(MTLPixelFormatDepth32Float, w, h, samples, MTLTextureUsageRenderTarget);
        }
        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        if (samples > 1) {
            rp.colorAttachments[0].texture = I.winMSAA;
            rp.colorAttachments[0].resolveTexture = drawable.texture;
            rp.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
        } else {
            rp.colorAttachments[0].texture = drawable.texture;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        }
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].clearColor =
            MTLClearColorMake(opts_.clearColor[0], opts_.clearColor[1], opts_.clearColor[2], opts_.clearColor[3]);
        rp.depthAttachment.texture = I.winDepth;
        rp.depthAttachment.loadAction = MTLLoadActionClear;
        rp.depthAttachment.storeAction = MTLStoreActionDontCare;
        rp.depthAttachment.clearDepth = 1.0;
        id<MTLCommandBuffer> cb = [I.queue commandBuffer];
        id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
        encodeScene(I, enc, camera_, opts_, ps);
        [enc endEncoding];
        [cb presentDrawable:drawable];
        dispatch_semaphore_t sem = I.inflight;
        [cb addCompletedHandler:^(id<MTLCommandBuffer>) { dispatch_semaphore_signal(sem); }];
        [cb commit];
    }
}

void Renderer::beginFrame() {
    Impl& I = *impl_;
    dispatch_semaphore_wait(I.inflight, DISPATCH_TIME_FOREVER);
    I.frameSlot = (I.frameSlot + 1) % kFramesInFlight;
}

// ---------------------------------------------------------------------------

bool writePNG(const std::string& path, int width, int height, const std::vector<uint8_t>& rgba) {
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CFDataRef data = CFDataCreate(nullptr, rgba.data(), (CFIndex)rgba.size());
    CGDataProviderRef prov = CGDataProviderCreateWithCFData(data);
    CGImageRef img = CGImageCreate(width, height, 8, 32, (size_t)width * 4, cs,
                                   kCGImageAlphaPremultipliedLast | kCGBitmapByteOrderDefault, prov, nullptr,
                                   false, kCGRenderingIntentDefault);
    NSURL* url = [NSURL fileURLWithPath:@(path.c_str())];
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.png"), 1, nullptr);
    bool ok = false;
    if (dst) {
        CGImageDestinationAddImage(dst, img, nullptr);
        ok = CGImageDestinationFinalize(dst);
        CFRelease(dst);
    }
    CGImageRelease(img);
    CGDataProviderRelease(prov);
    CFRelease(data);
    CGColorSpaceRelease(cs);
    return ok;
}
