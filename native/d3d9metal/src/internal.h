// internal.h - Objective-C++ internals of the D3D9-on-Metal layer.
#pragma once

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <cstdio>
#include <memory>
#include <mutex>
#include <os/lock.h>
#include <pthread.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "d3d9m.h"
#include "ffgen.h"

namespace d3d9m {

constexpr int kFramesInFlight = 3;
constexpr int kMaxTextures = 16;
constexpr int kMaxRenderTargets = 4;

void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// The identity of a custom stage function (D3D9MCustomPipeline::m_vsIdent / m_fsIdent): FNV-1a 64
// of the MSL source, a NUL and the entry point, with bit 63 set (never 0, never a pointer value).
uint64_t customStageIdent(const char* msl, const char* entry);

// MSL compile options of every library the layer builds: fast math for the fixed-function and
// effect code, and preserved invariance so [[position, invariant]] outputs (ffgen.cpp prelude) are
// computed identically by every vertex function (R14: D3DCMP_EQUAL multi-pass rendering).
inline MTLCompileOptions* compileOptions(bool fastMath) {
    MTLCompileOptions* opt = [MTLCompileOptions new];
    opt.fastMathEnabled = fastMath ? YES : NO;
    opt.preserveInvariance = YES;
    return opt;
}

// ---------------------------------------------------------------------------------------------
// formats
// ---------------------------------------------------------------------------------------------
enum ConvKind : uint8_t {
    CONV_NONE = 0,      // D3D memory layout == Metal layout
    CONV_BGRA8 = 1,     // decode to BGRA8Unorm on upload (and encode back on readback)
    CONV_RGBA16F = 2,   // decode to RGBA16Float (signed / mixed bump formats)
};

struct FormatInfo {
    D3DFORMAT d3d;
    MTLPixelFormat mtl;
    uint8_t bitsPerPixel;   // D3D layout (0 for block formats)
    uint8_t blockBytes;     // 8 / 16 for BC, 0 otherwise
    ConvKind conv;
    MTLTextureSwizzleChannels swizzle;
    bool depth, stencil, renderable, hasAlpha;
};

const FormatInfo* formatInfo(D3DFORMAT f);
// Bytes per row / number of rows of a level in D3D layout.
UINT d3dPitch(const FormatInfo* fi, UINT width);
UINT d3dRows(const FormatInfo* fi, UINT height);
UINT mtlBytesPerPixel(MTLPixelFormat f);
// Convert one row of `pixels` pixels between D3D layout and the Metal layout of fi->mtl.
void convertRowToMTL(const FormatInfo* fi, const uint8_t* src, uint8_t* dst, UINT pixels);
void convertRowFromMTL(const FormatInfo* fi, const uint8_t* src, uint8_t* dst, UINT pixels);
bool isIdentitySwizzle(const MTLTextureSwizzleChannels& s);

// ---------------------------------------------------------------------------------------------
// storage
// ---------------------------------------------------------------------------------------------
struct LevelData {
    std::vector<uint8_t> shadow;   // D3D layout (CPU copy); authoritative for CPU-only pools
    bool shadowValid = false;      // shadow matches GPU contents
    bool locked = false;
    RECT lockRect = {0, 0, 0, 0};
    DWORD lockFlags = 0;
};

}  // namespace d3d9m

struct D3D9MTexStorage {
    D3D9MDevice* dev = nullptr;
    D3DRESOURCETYPE type = D3DRTYPE_TEXTURE;   // TEXTURE, CUBETEXTURE or SURFACE
    D3DFORMAT format = D3DFMT_UNKNOWN;
    const d3d9m::FormatInfo* fi = nullptr;
    UINT width = 0, height = 0, levels = 1, faces = 1;
    DWORD usage = 0;
    D3DPOOL pool = D3DPOOL_DEFAULT;
    bool cpuOnly = false;   // SYSTEMMEM / SCRATCH: no GPU texture
    bool lockable = true;
    id<MTLTexture> tex = nil;          // GPU texture
    id<MTLTexture> sampleView = nil;   // swizzled view used for sampling (== tex if identity)
    std::vector<d3d9m::LevelData> lv;  // faces * levels
    std::vector<D3D9MSurface*> surfaces;
    uint64_t lastUse = 0;              // command buffer serial of last GPU use
    bool mipsDirty = false;            // AUTOGENMIPMAP: regenerate before next sample
    bool needsInitClear = false;       // new depth-stencil texture: cleared (1.0 / 0) by its first pass
    bool gpuWritten = false;           // rendered to / blitted into since last shadow sync
    // native port: D3D9's dirty region of a 2D texture (level-0 pixels), what UpdateTexture copies
    // from it: the union of the rectangles locked (without D3DLOCK_READONLY / NO_DIRTY_UPDATE) or
    // added since the last UpdateTexture; a new texture is dirty as a whole. The game's text cache
    // (a 2048x2048 texture, StringTextureManager) writes each new string into a small area and
    // calls UpdateTexture: copied whole, every new HUD string moved 8 MB inside the frame.
    bool dirtyAll = true;
    RECT dirty = {0, 0, 0, 0};         // empty: nothing dirty since the last UpdateTexture
    void addDirty(const RECT* r, UINT lvl) {
        if (dirtyAll) return;
        if (!r) { dirtyAll = true; return; }
        // a lower level's rectangle covers its level-0 pixels (D3D9 tracks level 0)
        const RECT s = {r->left << lvl, r->top << lvl, r->right << lvl, r->bottom << lvl};
        if (s.right <= s.left || s.bottom <= s.top) return;
        if (dirty.right <= dirty.left || dirty.bottom <= dirty.top) dirty = s;
        else {
            dirty.left = std::min(dirty.left, s.left);
            dirty.top = std::min(dirty.top, s.top);
            dirty.right = std::max(dirty.right, s.right);
            dirty.bottom = std::max(dirty.bottom, s.bottom);
        }
    }

    d3d9m::LevelData& level(UINT face, UINT l) { return lv[face * levels + l]; }
    UINT levelWidth(UINT l) const { UINT w = width >> l; return w ? w : 1; }
    UINT levelHeight(UINT l) const { UINT h = height >> l; return h ? h : 1; }
};

struct D3D9MBufferData {
    UINT length = 0;
    DWORD usage = 0, fvf = 0;
    D3DFORMAT format = D3DFMT_UNKNOWN;
    D3DPOOL pool = D3DPOOL_DEFAULT;
    id<MTLBuffer> buf = nil;   // current backing
    uint64_t lastUse = 0;
    struct Retired { id<MTLBuffer> buf; uint64_t lastUse; };
    std::vector<Retired> retired;   // renamed backings waiting for the GPU
    bool locked = false;
};

namespace d3d9m {

// ---------------------------------------------------------------------------------------------
// per-frame ring allocator (transient vertex/index/uniform data)
// ---------------------------------------------------------------------------------------------
struct RingAlloc {
    id<MTLBuffer> buf = nil;
    NSUInteger offset = 0;
    uint8_t* ptr = nullptr;
};

class Ring {
public:
    void init(id<MTLDevice> dev) { dev_ = dev; }
    void beginFrame(int slot);
    RingAlloc alloc(size_t size, size_t align);
    size_t bytesThisFrame() const { return frameBytes_; }

private:
    struct Chunk { id<MTLBuffer> buf; size_t size, used; };
    id<MTLDevice> dev_ = nil;
    std::vector<Chunk> chunks_[kFramesInFlight];
    int slot_ = 0;
    size_t cur_ = 0;
    size_t frameBytes_ = 0;
};

// Vertex layout derived from an FVF or a vertex declaration.
struct VertexLayout {
    struct Attr { uint8_t kind, stream; uint16_t offset; uint32_t mtlFormat; };
    Attr attr[D3D9M_ATTR_COUNT];
    uint8_t tcComponents[8];
    uint8_t rhw;
    uint8_t numWeights;       // float weights stored in the vertex
    uint8_t hasIndices;
    uint8_t streamsUsed;      // bit mask
    uint16_t fvfStride;       // stride implied by the FVF (0 for declarations)
};
bool layoutFromFVF(DWORD fvf, VertexLayout& out);
bool layoutFromDecl(const D3DVERTEXELEMENT9* el, UINT count, VertexLayout& out);

}  // namespace d3d9m

// ---------------------------------------------------------------------------------------------
// device
// ---------------------------------------------------------------------------------------------
struct D3D9MLightSlot {
    D3DLIGHT9 light;
    bool set = false;
    bool enabled = false;
};

// Pipelines of earlier runs built on GCD workers after PrecompileShaderKeys (draw.mm): the draw that
// needs one takes it from `ready` instead of building it in the middle of a frame.
struct D3D9MPsoPrewarm {
    std::mutex lock;
    std::unordered_map<std::string, id<MTLRenderPipelineState>> ready;   // FastKey bytes -> pipeline
    std::atomic<bool> cancel{false};
    std::atomic<int> jobs{0};   // background jobs still running (one per PrecompileShaderKeys)
    std::atomic<uint64_t> built{0}, failed{0};
    dispatch_group_t group = nullptr;
};

// Internal pipelines (clear quads, blits, gamma) built by Metal's compiler threads after the device
// is created (prewarmInternalPipelines); internalPipeline takes them from `ready`.
struct D3D9MInternalPrewarm {
    std::mutex lock;
    std::unordered_map<uint64_t, id<MTLRenderPipelineState>> ready;
};

// Optional presentation diagnostics. Shared ownership keeps late drawable callbacks independent
// of the device lifetime; disabled in normal play unless D3D9M_PRESENT_TRACE names a CSV.
struct D3D9MPresentTrace {
    std::mutex lock;
    FILE* file = nullptr;
    explicit D3D9MPresentTrace(const char* path) {
        file = fopen(path, "w");
        if (file) fprintf(file, "frame,submitted_s,presented_s,callback_s,width,height,vsync,frame_start_s\n");
    }
    ~D3D9MPresentTrace() { if (file) fclose(file); }
    // frameStart: when the game's frame began (the end of the Present before: it reads its input
    // then), so presented - frameStart is the frame's input-to-screen time
    void record(uint64_t frame, double submitted, double presented, double callback,
                unsigned width, unsigned height, bool vsync, double frameStart) {
        std::lock_guard<std::mutex> guard(lock);
        if (file) fprintf(file, "%llu,%.9f,%.9f,%.9f,%u,%u,%d,%.9f\n", (unsigned long long)frame,
                          submitted, presented, callback, width, height, (int)vsync, frameStart);
    }
};

struct D3D9MDeviceImpl {
    D3D9MDevice* self = nullptr;
    // D3DCREATE_MULTITHREADED (R16): every IDirect3DDevice9 and resource entry point holds this
    // recursive lock for its duration (D3D9's device critical section), so threads may create,
    // lock and release resources and draw concurrently.  Without the flag nothing is locked.
    // native port: an os_unfair_lock with an owner / depth (D3D9MRecursiveLock) instead of
    // std::recursive_mutex: the engine creates its device MULTITHREADED and makes tens of thousands
    // of device calls a frame (4000+ draws after a wave dies, each with its render / stage / sampler
    // states); pthread's recursive mutex took about 11% of the main thread's time in those frames.
    struct D3D9MRecursiveLock {
        os_unfair_lock lock = OS_UNFAIR_LOCK_INIT;
        std::atomic<uintptr_t> owner{0};
        uint32_t depth = 0;   // (only the owner touches it)
        // the calling thread's identity: its TSD base (what pthread_self reads), in one instruction
        // on arm64 instead of a call into libpthread (2% of the main thread at tens of thousands of
        // device calls a frame); the low 3 bits are not the thread's (libpthread masks them too)
        static uintptr_t self() {
#if defined(__aarch64__)
            uintptr_t tsd;
            __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(tsd));
            return tsd & ~(uintptr_t)7;
#else
            return (uintptr_t)pthread_self();
#endif
        }
        void acquire() {
            const uintptr_t me = self();
            // only this thread ever stores itself here, and it clears it before it unlocks
            if (owner.load(std::memory_order_relaxed) == me) {
                ++depth;
                return;
            }
            os_unfair_lock_lock(&lock);
            owner.store(me, std::memory_order_relaxed);
            depth = 1;
        }
        void release() {
            if (--depth) return;
            owner.store(0, std::memory_order_relaxed);
            os_unfair_lock_unlock(&lock);
        }
    };
    D3D9MRecursiveLock apiMutex;
    bool multithreaded = false;
    id<MTLDevice> dev = nil;
    id<MTLCommandQueue> queue = nil;
    CAMetalLayer* layer = nil;
    // native port: low-latency presentation (D3D9M_LOW_LATENCY, on unless "0"): two drawables, and the
    // next frame's drawable is waited for at the end of Present - before the game reads the mouse for
    // that frame - instead of after it drew the frame. Waiting inside Present after the frame was made
    // put its input 2-3 refreshes behind the screen (three drawables queued behind vsync).
    bool lowLatency = true;
    id<CAMetalDrawable> pendingDrawable = nil;   // the next frame's, taken at the end of Present
    // late latch (D3D9M_LATE_LATCH, on unless "0", low latency only): when the drawable came at a
    // vsync, the next frame starts as late as its recent cost allows before the next one (its input
    // is read that much later); a frame that misses its vsync widens the margin (presented handler)
    struct LateLatch {
        bool on = true;
        double frameStart = 0;               // when the game's frame began (the end of the last Present)
        double costs[32] = {};               // recent frame costs (frame start to Present), s
        int costN = 0;
        double intervals[16] = {};           // recent intervals between vsync-paced drawables, s
        int intervalN = 0;
        double lastVsync = 0;                // when the last drawable came at a vsync
        double margin = 0.004;               // safety on top of the frame cost, s
        std::shared_ptr<std::atomic<int>> misses = std::make_shared<std::atomic<int>>(0);
        std::shared_ptr<std::atomic<double>> lastPresented = std::make_shared<std::atomic<double>>(0.0);
        int seenMisses = 0;
        double slept = 0;                    // total, s (stats)
    } latch;
    std::shared_ptr<D3D9MPresentTrace> presentTrace;
    D3DPRESENT_PARAMETERS pp = {};
    D3DDEVICE_CREATION_PARAMETERS cp = {};
    bool dumpShaders = false;

    // ---- submission ----
    id<MTLCommandBuffer> cmd = nil;
    id<MTLRenderCommandEncoder> enc = nil;
    uint64_t serialCounter = 0;
    uint64_t curSerial = 0;                     // serial of `cmd` (valid while cmd != nil)
    std::atomic<uint64_t> completedSerial{0};
    std::deque<std::pair<uint64_t, id<MTLCommandBuffer>>> inflight;
    // Deferred release (R4). A command buffer lets go of the textures and buffers it used on
    // Metal's completion queue, which has no autorelease pool in place, and IOGPU's dealloc
    // autoreleases (OBJC_DEBUG_MISSING_POOLS: "AGXG14SDevice autoreleased with no pool in place").
    // When a D3D9 resource is released while a command buffer may still hold its Metal objects
    // (lastUse not older than the newest completed command buffer), they keep their last reference
    // here and are dropped on the API thread, in a pool, once a later command buffer has completed:
    // the completion queue handles command buffers in order, so Metal has let go of them by then.
    // Objects no command buffer holds any more are released right away, as before.
    std::vector<std::pair<uint64_t, id>> graveyard;
    void retire(id obj, uint64_t lastUse) {
        if (obj && lastUse && lastUse >= completedSerial.load()) graveyard.emplace_back(lastUse, obj);
    }
    void reapGraveyard();
    dispatch_semaphore_t frameSem = nullptr;
    int frameSlot = 0;
    bool frameStarted = false;
    d3d9m::Ring ring;

    // ---- targets ----
    D3D9MSurface* backBuffer = nullptr;
    D3D9MSurface* autoDepth = nullptr;
    D3D9MSurface* rt[d3d9m::kMaxRenderTargets] = {};
    D3D9MSurface* ds = nullptr;
    id<MTLTexture> frontBuffer = nil;           // offscreen "display" (gamma applied)
    std::unordered_map<uint64_t, id<MTLTexture>> scratchDepth;   // when DS smaller than RT
    bool pendingColorClear = false, pendingDepthClear = false, pendingStencilClear = false;
    MTLClearColor clearColor = {0, 0, 0, 0};
    double clearDepth = 1.0;
    uint32_t clearStencil = 0;
    uint32_t passWidth = 0, passHeight = 0;
    MTLPixelFormat passColorFmt[d3d9m::kMaxRenderTargets] = {};
    MTLPixelFormat passDepthFmt = MTLPixelFormatInvalid;
    bool passHasStencil = false;
    bool passRTIsX8 = false;

    // ---- D3D state ----
    DWORD rs[256] = {};
    DWORD tss[d3d9m::kMaxStages][D3D9M_NUM_TSS] = {};
    DWORD samp[d3d9m::kMaxTextures][D3D9M_NUM_SAMP] = {};
    D3D9MBaseTexture* tex[d3d9m::kMaxTextures] = {};
    D3DMATRIX world[d3d9m::kMaxPaletteMatrices];
    D3DMATRIX view, proj, texMat[d3d9m::kMaxStages];
    uint32_t maxWorldIndex = 0;
    D3DVIEWPORT9 viewport = {};
    RECT scissor = {0, 0, 0, 0};
    D3DMATERIAL9 material = {};
    std::vector<D3D9MLightSlot> lights;
    float clipPlanes[D3DMAXUSERCLIPPLANES][4] = {};
    D3DCLIPSTATUS9 clipStatus = {};
    DWORD fvf = 0;
    D3D9MVertexDeclaration* decl = nullptr;
    struct Stream { D3D9MVertexBuffer* vb = nullptr; UINT offset = 0, stride = 0, freq = 1; } streams[d3d9m::kMaxStreams];
    D3D9MIndexBuffer* ib = nullptr;
    D3D9MVertexShader* vs = nullptr;
    D3D9MPixelShader* ps = nullptr;
    D3D9MCustomPipeline* custom = nullptr;
    float vsConstF[256][4] = {};
    float psConstF[224][4] = {};
    int vsConstI[16][4] = {}, psConstI[16][4] = {};
    D3D9M_BOOL vsConstB[16] = {}, psConstB[16] = {};
    D3DGAMMARAMP gamma = {};
    bool gammaIdentity = true;
    bool inScene = false;
    D3D9M_BOOL softwareVP = FALSE;
    D3D9MStateBlock* recording = nullptr;

    // ---- derived / caches ----
    d3d9m::VertexLayout layout = {};
    bool layoutValid = false;
    std::unordered_map<DWORD, d3d9m::VertexLayout> fvfLayouts;
    std::unordered_map<std::string, id<MTLFunction>> vsCache, fsCache;
    std::unordered_map<std::string, id<MTLRenderPipelineState>> psoCache;
    struct FastPso { std::string key; id<MTLRenderPipelineState> pso; };
    std::unordered_map<uint64_t, FastPso> fastPso;   // hash(VSKey, FSKey, PsoKey) -> pipeline
    std::unordered_set<std::string> savedPsoKeys;    // FastKey bytes of the pipelines built (saved)
    std::atomic<uint64_t> gpuNanoseconds{0}, gpuCompletedBuffers{0};
    std::shared_ptr<D3D9MPsoPrewarm> prewarm;        // background build of the saved pipelines
    id<MTLRenderPipelineState> takePrewarmed(const std::string& fastKey);
    void cancelPrewarm();
    std::unordered_map<uint64_t, id<MTLDepthStencilState>> dssCache;
    std::unordered_map<uint64_t, id<MTLSamplerState>> samplerCache;
    std::unordered_map<uint64_t, id<MTLRenderPipelineState>> internalPso;
    std::shared_ptr<D3D9MInternalPrewarm> internalPrewarm;   // built on Metal's threads (device.mm)
    void prewarmInternalPipelines();
    void warmFirstUseBlits();   // device.mm
    id<MTLLibrary> internalLib = nil;
    id<MTLDepthStencilState> dssDisabled = nil;
    id<MTLSamplerState> linearClamp = nil, pointClamp = nil;
    uint64_t customIdCounter = 0;

    // current derived pipeline state (draw.mm)
    d3d9m::VSKey vk = {};
    d3d9m::FSKey fk = {};
    bool needTex[d3d9m::kMaxTextures] = {};
    int activeLights[d3d9m::kMaxLights] = {};
    int numActiveLights = 0;
    uint32_t psoStrides[d3d9m::kMaxStreams] = {};
    int lastPointMode = -1;
    bool customVS = false;
    bool customFS = false;
    bool customActive = false;
    id<MTLTexture> nullTex = nil;               // 1x1 (0,0,0,1) for unbound samplers of custom shaders
    std::unordered_map<std::string, id<MTLLibrary>> customLibCache;   // MSL source -> library
    id<MTLTexture> nullTexture();

    // bound-on-encoder cache (reset with every new encoder)
    id<MTLRenderPipelineState> boundPso = nil;
    // native port: the FastKey (util.h) of boundPso, so a lookup with the same key returns at once
    alignas(8) unsigned char lastFastKey[640];
    bool lastFastKeyValid = false;
    id<MTLDepthStencilState> boundDss = nil;
    uint32_t dirty = ~0u;
    id<MTLTexture> boundTex[d3d9m::kMaxTextures] = {};
    id<MTLSamplerState> boundSamp[d3d9m::kMaxTextures] = {};

    // ---- stats ----
    D3D9MStats stats = {};

    // methods (device.mm)
    void ensureCmd();
    void beginFrame();
    void submit(bool wait, bool endOfFrame);
    void waitSerial(uint64_t s);
    bool inUse(uint64_t lastUse) const { return lastUse > completedSerial.load(); }
    void endPass();
    bool beginPass();
    void flushPendingClears();
    void resetTargetsState();
    id<MTLBlitCommandEncoder> blitEncoder();
    MTLRenderPassDescriptor* passDescriptorFor(D3D9MSurface* s, bool load);
    id<MTLTexture> depthTextureFor(D3D9MSurface* d, uint32_t w, uint32_t h);
    id<MTLRenderPipelineState> internalPipeline(int kind, MTLPixelFormat color, MTLPixelFormat depth, bool stencil,
                                                uint32_t writeMask);
    void drawQuadInPass(int kind, const float dst[4], const float src[4], const float color[4], float depth,
                        id<MTLTexture> srcTex, id<MTLSamplerState> smp);
    // resources
    void uploadRegion(D3D9MTexStorage* st, UINT face, UINT level, const RECT& r);
    void readbackLevel(D3D9MTexStorage* st, UINT face, UINT level);
    void syncShadowIfNeeded(D3D9MTexStorage* st, UINT face, UINT level);
    void generateMips(D3D9MTexStorage* st);
    // draw path (draw.mm)
    bool prepareDraw(D3DPRIMITIVETYPE pt, UINT upStride, bool* skip);
    bool buildPipeline(bool pointMode, const uint32_t strides[]);
    id<MTLSamplerState> getSampler(int s);
    id<MTLDepthStencilState> getDss();
    id<MTLDepthStencilState> clearDss(bool depth, bool stencil);
    void uploadVSUniforms();
    void uploadPalette();
    void uploadPSUniforms();
};

namespace d3d9m {
// Create a texture/surface storage (resources.mm).
D3D9MTexStorage* createStorage(D3D9MDevice* dev, D3DRESOURCETYPE type, UINT w, UINT h, UINT levels, UINT faces,
                               DWORD usage, D3DFORMAT fmt, D3DPOOL pool, HRESULT* hr);
void destroyStorage(D3D9MTexStorage* st);
D3D9MSurface* storageSurface(D3D9MTexStorage* st, UINT face, UINT level, D3D9MBaseTexture* container);
D3D9MSurface* createStandaloneSurface(D3D9MDevice* dev, UINT w, UINT h, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                                      HRESULT* hr);
D3D9MBufferData* createBuffer(D3D9MDevice* dev, UINT length, DWORD usage, D3DPOOL pool);
void bufferUsed(D3D9MBufferData* b, uint64_t serial);
// Attach the MSL port named by D3DXAssembleShader's comment block (d3dx_effect.mm).
void attachShaderReplacement(D3D9MDevice* dev, D3D9MShaderBase* s, bool pixel);
// MTLTexture slice/level surfaces for render passes.
inline id<MTLTexture> surfTex(D3D9MSurface* s) { return s && s->m_storage ? s->m_storage->tex : nil; }
}  // namespace d3d9m

// ---------------------------------------------------------------------------------------------
// D3DCREATE_MULTITHREADED: the device-wide recursive API lock (R16).  D3D9M_API_LOCK(dev) at the
// top of every public device/resource method; a no-op for devices created without the flag.
// ---------------------------------------------------------------------------------------------
class D3D9MApiLock {
public:
    explicit D3D9MApiLock(D3D9MDeviceImpl* I) : m_mutex(I && I->multithreaded ? &I->apiMutex : nullptr) {
        if (m_mutex) m_mutex->acquire();
    }
    ~D3D9MApiLock() {
        if (m_mutex) m_mutex->release();
    }
    D3D9MApiLock(const D3D9MApiLock&) = delete;
    D3D9MApiLock& operator=(const D3D9MApiLock&) = delete;

private:
    D3D9MDeviceImpl::D3D9MRecursiveLock* m_mutex;
};
#define D3D9M_API_LOCK(dev) D3D9MApiLock d3d9mApiLock_((dev) ? (dev)->m : nullptr)
