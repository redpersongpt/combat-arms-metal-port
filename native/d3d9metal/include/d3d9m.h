// d3d9m.h - Direct3D 9 (fixed-function subset) implemented on Metal.
//
// The classes below mirror the IDirect3D*9 interfaces with identical method names and
// signatures, so render_a's CDirect3DDevice9Wrapper and the raw IDirect3DDevice9 users compile
// against them through the aliases in d3d9m_names.h (IDirect3DDevice9 = D3D9MDevice, ...).
// The header is plain C++ (no Objective-C types) so engine code needs no Objective-C++.
//
// Extensions (not in D3D9): device creation (D3D9MCreateDevice), custom MSL pipelines for the
// hand-ported .fx/.psh effects (D3D9MCustomPipeline), statistics, and Metal handle access.
#ifndef D3D9M_H
#define D3D9M_H

#include "d3d9m_types.h"

#include <atomic>

class D3D9MDevice;
class D3D9MDirect3D;
class D3D9MSwapChain;
class D3D9MSurface;
class D3D9MVolumeTexture;
class D3D9MStateBlock;
class D3D9MCustomPipeline;
struct D3D9MTexStorage;
struct D3D9MBufferData;
struct D3D9MDeviceImpl;

// ---------------------------------------------------------------------------------------------
// IUnknown
// ---------------------------------------------------------------------------------------------
class D3D9MUnknown {
public:
    virtual HRESULT QueryInterface(REFIID riid, void** ppvObj) {
        (void)riid;
        if (ppvObj) *ppvObj = nullptr;
        return E_NOINTERFACE;
    }
    virtual ULONG AddRef() { return ++m_refCount; }
    virtual ULONG Release() {
        ULONG r = --m_refCount;
        if (r == 0) delete this;
        return r;
    }

protected:
    D3D9MUnknown() = default;
    virtual ~D3D9MUnknown() = default;
    D3D9MUnknown(const D3D9MUnknown&) = delete;
    D3D9MUnknown& operator=(const D3D9MUnknown&) = delete;
    std::atomic<ULONG> m_refCount{1};   // interlocked like D3D9's AddRef/Release (R16)
};

// ---------------------------------------------------------------------------------------------
// Resources
// ---------------------------------------------------------------------------------------------
class D3D9MResource : public D3D9MUnknown {
public:
    HRESULT GetDevice(D3D9MDevice** ppDevice);
    DWORD SetPriority(DWORD p) { DWORD o = m_priority; m_priority = p; return o; }
    DWORD GetPriority() { return m_priority; }
    void PreLoad() {}
    virtual D3DRESOURCETYPE GetType() = 0;

    D3D9MDevice* m_device = nullptr;   // not ref-counted: the device must outlive its resources
protected:
    DWORD m_priority = 0;
};

class D3D9MBaseTexture : public D3D9MResource {
public:
    ~D3D9MBaseTexture() override;
    DWORD SetLOD(DWORD lod) { DWORD o = m_lod; m_lod = lod; return o; }
    DWORD GetLOD() { return m_lod; }
    DWORD GetLevelCount();
    HRESULT SetAutoGenFilterType(D3DTEXTUREFILTERTYPE f) { m_autoGenFilter = f; return D3D_OK; }
    D3DTEXTUREFILTERTYPE GetAutoGenFilterType() { return m_autoGenFilter; }
    void GenerateMipSubLevels();

    D3D9MTexStorage* m_storage = nullptr;   // internal (src/internal.h)
protected:
    DWORD m_lod = 0;
    D3DTEXTUREFILTERTYPE m_autoGenFilter = D3DTEXF_LINEAR;
};

class D3D9MTexture : public D3D9MBaseTexture {
public:
    D3DRESOURCETYPE GetType() override { return D3DRTYPE_TEXTURE; }
    HRESULT GetLevelDesc(UINT Level, D3DSURFACE_DESC* pDesc);
    HRESULT GetSurfaceLevel(UINT Level, D3D9MSurface** ppSurfaceLevel);
    HRESULT LockRect(UINT Level, D3DLOCKED_RECT* pLockedRect, CONST RECT* pRect, DWORD Flags);
    HRESULT UnlockRect(UINT Level);
    HRESULT AddDirtyRect(CONST RECT* pDirtyRect);   // (what the next UpdateTexture copies)
};

class D3D9MCubeTexture : public D3D9MBaseTexture {
public:
    D3DRESOURCETYPE GetType() override { return D3DRTYPE_CUBETEXTURE; }
    HRESULT GetLevelDesc(UINT Level, D3DSURFACE_DESC* pDesc);
    HRESULT GetCubeMapSurface(D3DCUBEMAP_FACES FaceType, UINT Level, D3D9MSurface** ppCubeMapSurface);
    HRESULT LockRect(D3DCUBEMAP_FACES FaceType, UINT Level, D3DLOCKED_RECT* pLockedRect, CONST RECT* pRect, DWORD Flags);
    HRESULT UnlockRect(D3DCUBEMAP_FACES FaceType, UINT Level);
    HRESULT AddDirtyRect(D3DCUBEMAP_FACES FaceType, CONST RECT* pDirtyRect) { (void)FaceType; (void)pDirtyRect; return D3D_OK; }
};

// A surface is (storage, face, level).  Surfaces of a texture are owned by it and forward
// AddRef/Release to the container, like D3D9.  Stand-alone surfaces (render targets,
// depth-stencil, offscreen plain, back buffer) own a single-level storage.
class D3D9MSurface : public D3D9MResource {
public:
    ~D3D9MSurface() override;
    ULONG AddRef() override;
    ULONG Release() override;
    D3DRESOURCETYPE GetType() override { return D3DRTYPE_SURFACE; }
    HRESULT GetContainer(REFIID riid, void** ppContainer);
    HRESULT GetDesc(D3DSURFACE_DESC* pDesc);
    HRESULT LockRect(D3DLOCKED_RECT* pLockedRect, CONST RECT* pRect, DWORD Flags);
    HRESULT UnlockRect();
    HRESULT GetDC(HDC* phdc) { (void)phdc; return D3DERR_INVALIDCALL; }
    HRESULT ReleaseDC(HDC hdc) { (void)hdc; return D3DERR_INVALIDCALL; }

    D3D9MTexStorage* m_storage = nullptr;
    UINT m_face = 0, m_level = 0;
    D3D9MBaseTexture* m_container = nullptr;   // non-null for texture levels
};

class D3D9MVertexBuffer : public D3D9MResource {
public:
    ~D3D9MVertexBuffer() override;
    D3DRESOURCETYPE GetType() override { return D3DRTYPE_VERTEXBUFFER; }
    HRESULT Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags);
    HRESULT Unlock();
    HRESULT GetDesc(D3DVERTEXBUFFER_DESC* pDesc);
    D3D9MBufferData* m_buf = nullptr;
};

class D3D9MIndexBuffer : public D3D9MResource {
public:
    ~D3D9MIndexBuffer() override;
    D3DRESOURCETYPE GetType() override { return D3DRTYPE_INDEXBUFFER; }
    HRESULT Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags);
    HRESULT Unlock();
    HRESULT GetDesc(D3DINDEXBUFFER_DESC* pDesc);
    D3D9MBufferData* m_buf = nullptr;
};

class D3D9MVertexDeclaration : public D3D9MUnknown {
public:
    HRESULT GetDevice(D3D9MDevice** ppDevice);
    HRESULT GetDeclaration(D3DVERTEXELEMENT9* pElement, UINT* pNumElements);

    D3D9MDevice* m_device = nullptr;
    D3DVERTEXELEMENT9 m_elements[MAXD3DDECLLENGTH + 1];
    UINT m_count = 0;   // without the END marker
};

// Shader objects keep the D3D bytecode.  D3D9 shader bytecode is NOT translated; a hand-ported
// MSL replacement is attached with SetReplacement() — automatically by Create*Shader for the
// "bytecode" D3DXAssembleShader returns for a registered source (src/d3dx_fxlib.cpp).  A bound
// pixel shader with a replacement makes draws use its fragment function, a bound vertex shader
// with a replacement its vertex function (XYZRHW vertices bypass it, like D3D9).  Without a
// replacement the shader is ignored and the fixed-function stage is used.
class D3D9MShaderBase : public D3D9MUnknown {
public:
    ~D3D9MShaderBase() override;
    HRESULT GetDevice(D3D9MDevice** ppDevice);
    HRESULT GetFunction(void* pData, UINT* pSizeOfData);
    void SetReplacement(D3D9MCustomPipeline* p);
    D3D9MCustomPipeline* GetReplacement() { return m_replacement; }
    uint64_t BytecodeHash() const { return m_hash; }

    D3D9MDevice* m_device = nullptr;
    DWORD* m_code = nullptr;
    UINT m_codeSize = 0;
    uint64_t m_hash = 0;
    D3D9MCustomPipeline* m_replacement = nullptr;
};
class D3D9MVertexShader : public D3D9MShaderBase {};
class D3D9MPixelShader : public D3D9MShaderBase {};

class D3D9MQuery : public D3D9MUnknown {
public:
    HRESULT GetDevice(D3D9MDevice** ppDevice);
    D3DQUERYTYPE GetType() { return m_type; }
    DWORD GetDataSize();
    HRESULT Issue(DWORD dwIssueFlags);
    HRESULT GetData(void* pData, DWORD dwSize, DWORD dwGetDataFlags);

    D3D9MDevice* m_device = nullptr;
    D3DQUERYTYPE m_type = D3DQUERYTYPE_EVENT;
    uint64_t m_serial = 0;
};

class D3D9MStateBlock : public D3D9MUnknown {
public:
    HRESULT GetDevice(D3D9MDevice** ppDevice);
    HRESULT Capture();
    HRESULT Apply();
    D3D9MDevice* m_device = nullptr;
    void* m_state = nullptr;   // internal snapshot
    ~D3D9MStateBlock() override;
};

// ---------------------------------------------------------------------------------------------
// Custom MSL pipelines (ported .fx / .psh effects)
// ---------------------------------------------------------------------------------------------
// Source is compiled together with the prelude returned by D3D9MDevice::GetMSLPrelude(), which
// defines the interface structs:
//   struct D3D9MVaryings   - output of the fixed-function vertex stage (pos, diffuse, specular,
//                            tc0..tc7 (float4, before projective divide), fog)
//   struct D3D9MVSUniforms - fixed-function vertex uniforms (matrices, lights, material, ...)
//   struct D3D9MPSUniforms - fixed-function pixel uniforms (tfactor, fog color, alpha ref, ...)
// Binding convention for custom functions:
//   vertex:   [[buffer(0)]] D3D9MVSUniforms, [[buffer(1)]] float4x4 palette (world-view per
//             world matrix), [[buffer(2)]] float4 c[256] (SetVertexShaderConstantF),
//             vertex attributes [[attribute(N)]] with N = D3D9M_ATTR_* below.
//   fragment: [[buffer(0)]] D3D9MPSUniforms, [[buffer(1)]] float4 c[224]
//             (SetPixelShaderConstantF), [[texture(i)]]/[[sampler(i)]] = SetTexture(i) /
//             SetSamplerState(i, ...).
// If vertexEntry is null/empty the generated fixed-function vertex stage (which then always
// writes every D3D9MVaryings member) is used — the common case for full-screen post effects
// drawn with XYZRHW quads.  If fragmentEntry is null the fixed-function texture stages are used
// (vertex-only pipelines, i.e. a vertex shader replacement).  Like D3D9, pre-transformed
// (XYZRHW) vertices bypass any custom vertex function.  A custom vertex function must write
// every D3D9MVaryings member and apply the D3D9 half-pixel offset
// (pos.xy += U.viewportZ.zw * pos.w) to match D3D9 rasterization.
// Blend/depth/stencil/cull/scissor still come from render states.  Unbound samplers of a custom
// fragment function read (0,0,0,1), like D3D9 shaders sampling a NULL texture.
// Resolution per draw: fragment = SetCustomPipeline's fragment function, else the bound pixel
// shader's replacement; vertex = SetCustomPipeline's vertex function, else the bound vertex
// shader's replacement; else fixed function.
enum {
    D3D9M_ATTR_POSITION = 0, D3D9M_ATTR_BLENDWEIGHT = 1, D3D9M_ATTR_BLENDINDICES = 2,
    D3D9M_ATTR_NORMAL = 3, D3D9M_ATTR_PSIZE = 4, D3D9M_ATTR_COLOR0 = 5, D3D9M_ATTR_COLOR1 = 6,
    D3D9M_ATTR_TEXCOORD0 = 7, /* .. TEXCOORD7 = 14 */ D3D9M_ATTR_TANGENT = 15,
    D3D9M_ATTR_BINORMAL = 16, D3D9M_ATTR_COUNT = 17
};

struct D3D9MCustomPipelineDesc {
    const char* mslSource = nullptr;       // compiled once per device and distinct source text
    const char* vertexEntry = nullptr;     // optional
    const char* fragmentEntry = nullptr;   // optional (at least one of the two entries is required)
    const char* debugName = nullptr;
};

class D3D9MCustomPipeline : public D3D9MUnknown {
public:
    ~D3D9MCustomPipeline() override;
    void* m_vertexFunction = nullptr;     // id<MTLFunction> (retained)
    void* m_fragmentFunction = nullptr;   // id<MTLFunction> (retained)
    uint64_t m_id = 0;
    // native port: what each stage's function is (FNV-1a 64 of the MSL source and the entry point,
    // bit 63 set; 0 = no such stage). Pipelines are keyed by it instead of by the object: objects
    // with the same function (an effect created again after a device reset) share pipelines, and a
    // saved pipeline key names the function of the next run, whose background build compiles it
    // from the effect registry (d3dx_fxlib) before the effect's first draw.
    uint64_t m_vsIdent = 0, m_fsIdent = 0;
    char m_name[64] = {0};
};

// ---------------------------------------------------------------------------------------------
// IDirect3D9 (adapter queries used by render_a's d3d_shell / d3d_texture / d3d_device)
// ---------------------------------------------------------------------------------------------
class D3D9MDirect3D : public D3D9MUnknown {
public:
    UINT GetAdapterCount() { return 1; }
    HRESULT GetAdapterIdentifier(UINT Adapter, DWORD Flags, D3DADAPTER_IDENTIFIER9* pIdentifier);
    UINT GetAdapterModeCount(UINT Adapter, D3DFORMAT Format);
    HRESULT EnumAdapterModes(UINT Adapter, D3DFORMAT Format, UINT Mode, D3DDISPLAYMODE* pMode);
    HRESULT GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE* pMode);
    HRESULT CheckDeviceType(UINT Adapter, D3DDEVTYPE DevType, D3DFORMAT AdapterFormat, D3DFORMAT BackBufferFormat, D3D9M_BOOL bWindowed);
    HRESULT CheckDeviceFormat(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat);
    HRESULT CheckDeviceMultiSampleType(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SurfaceFormat, D3D9M_BOOL Windowed, D3DMULTISAMPLE_TYPE MultiSampleType, DWORD* pQualityLevels);
    HRESULT CheckDepthStencilMatch(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, D3DFORMAT RenderTargetFormat, D3DFORMAT DepthStencilFormat);
    HRESULT CheckDeviceFormatConversion(UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT) { return D3D_OK; }
    HRESULT GetDeviceCaps(UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS9* pCaps);
    HMONITOR GetAdapterMonitor(UINT Adapter) { (void)Adapter; return nullptr; }
    // The window's CAMetalLayer comes from D3D9MSetPresentationLayer() (HWND is not a Cocoa view).
    HRESULT CreateDevice(UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags,
                         D3DPRESENT_PARAMETERS* pPresentationParameters, D3D9MDevice** ppReturnedDeviceInterface);
};

D3D9MDirect3D* Direct3DCreate9(UINT SDKVersion);
// CAMetalLayer used by IDirect3D9::CreateDevice (set by the platform layer before device creation).
void D3D9MSetPresentationLayer(void* caMetalLayer);
void D3D9MFillCaps(D3DCAPS9* caps);

// ---------------------------------------------------------------------------------------------
// Device creation (extension; replaces IDirect3D9::CreateDevice)
// ---------------------------------------------------------------------------------------------
struct D3D9MCreateParams {
    D3DPRESENT_PARAMETERS pp = {};   // BackBufferWidth/Height/Format, EnableAutoDepthStencil,
                                     // AutoDepthStencilFormat, PresentationInterval are used
    void* metalLayer = nullptr;      // CAMetalLayer*; null = offscreen (headless) device
    void* metalDevice = nullptr;     // id<MTLDevice>; null = system default
    DWORD behaviorFlags = 0;
    bool validateShaders = false;    // log generated MSL on compile failure (always logged)
};

struct D3D9MStats {
    uint64_t frames, drawCalls, drawsUP, pipelineCompiles, shaderCompiles, pipelineCacheSize;
    uint64_t renderPasses, ringBytesThisFrame, ringBytesPeak, bufferRenames, textureUploads;
    double shaderCompileSeconds, pipelineCompileSeconds;   // time spent compiling MSL / building PSOs
    // the part of shaderCompiles/shaderCompileSeconds that were fixed-function functions compiled on
    // demand by a draw (a hitch PrecompileShaderKeys avoids), and the functions PrecompileShaderKeys
    // compiled
    uint64_t ffShaderCompiles, precompiledShaders;
    double ffShaderCompileSeconds;
    // pipelines of earlier runs (SaveShaderKeys) built by PrecompileShaderKeys' background job, and
    // the draws that found their pipeline there instead of building it
    uint64_t prewarmedPipelines, prewarmHits;
    // CPU presentation backpressure and completed GPU command-buffer work (cumulative).
    double drawableWaitSeconds, frameWaitSeconds, gpuSeconds;
    uint64_t gpuCompletedBuffers;
    // per-draw state work (cumulative): pipeline key lookups (buildPipeline), uniform blocks sent
    // (vertex, fragment, the world-view palette), texture / sampler bindings changed
    uint64_t pipelineLookups, vsUniformUploads, psUniformUploads, paletteUploads, textureBinds, samplerBinds;
    uint64_t pipelineRepeats;   // lookups whose key was the bound pipeline's (no hash, no table)
};

HRESULT D3D9MCreateDevice(const D3D9MCreateParams* params, D3D9MDevice** ppDevice);

// ---------------------------------------------------------------------------------------------
// Device
// ---------------------------------------------------------------------------------------------
class D3D9MDevice : public D3D9MUnknown {
public:
    explicit D3D9MDevice(D3D9MDeviceImpl* impl) : m(impl) {}
    ~D3D9MDevice() override;

    // --- IDirect3DDevice9 ---
    HRESULT TestCooperativeLevel();
    UINT GetAvailableTextureMem();
    HRESULT EvictManagedResources();
    HRESULT GetDirect3D(D3D9MDirect3D** ppD3D9);
    HRESULT GetDeviceCaps(D3DCAPS9* pCaps);
    HRESULT GetDisplayMode(UINT iSwapChain, D3DDISPLAYMODE* pMode);
    HRESULT GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* pParameters);
    HRESULT SetCursorProperties(UINT XHotSpot, UINT YHotSpot, D3D9MSurface* pCursorBitmap);
    void SetCursorPosition(int X, int Y, DWORD Flags);
    D3D9M_BOOL ShowCursor(D3D9M_BOOL bShow);
    HRESULT CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS* pp, D3D9MSwapChain** pSwapChain);
    HRESULT GetSwapChain(UINT iSwapChain, D3D9MSwapChain** pSwapChain);
    UINT GetNumberOfSwapChains() { return 1; }
    HRESULT Reset(D3DPRESENT_PARAMETERS* pPresentationParameters);
    HRESULT Present(CONST RECT* pSourceRect, CONST RECT* pDestRect, HWND hDestWindowOverride, CONST RGNDATA* pDirtyRegion);
    // (native port: Present's work under the device lock; *sleepFor: the late latch's wait after it)
    HRESULT PresentLocked(CONST RECT* pSourceRect, CONST RECT* pDestRect, HWND hDestWindowOverride, CONST RGNDATA* pDirtyRegion,
                          double* sleepFor);
    HRESULT GetBackBuffer(UINT iSwapChain, UINT iBackBuffer, D3DBACKBUFFER_TYPE Type, D3D9MSurface** ppBackBuffer);
    HRESULT GetRasterStatus(UINT iSwapChain, D3DRASTER_STATUS* pRasterStatus);
    HRESULT SetDialogBoxMode(D3D9M_BOOL bEnableDialogs) { (void)bEnableDialogs; return D3D_OK; }
    void SetGammaRamp(UINT iSwapChain, DWORD Flags, CONST D3DGAMMARAMP* pRamp);
    void GetGammaRamp(UINT iSwapChain, D3DGAMMARAMP* pRamp);
    HRESULT CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, D3D9MTexture** ppTexture, HANDLE* pSharedHandle);
    HRESULT CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, D3D9MVolumeTexture** ppVolumeTexture, HANDLE* pSharedHandle);
    HRESULT CreateCubeTexture(UINT EdgeLength, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, D3D9MCubeTexture** ppCubeTexture, HANDLE* pSharedHandle);
    HRESULT CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, D3DPOOL Pool, D3D9MVertexBuffer** ppVertexBuffer, HANDLE* pSharedHandle);
    HRESULT CreateIndexBuffer(UINT Length, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, D3D9MIndexBuffer** ppIndexBuffer, HANDLE* pSharedHandle);
    HRESULT CreateRenderTarget(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, DWORD MultisampleQuality, D3D9M_BOOL Lockable, D3D9MSurface** ppSurface, HANDLE* pSharedHandle);
    HRESULT CreateDepthStencilSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, DWORD MultisampleQuality, D3D9M_BOOL Discard, D3D9MSurface** ppSurface, HANDLE* pSharedHandle);
    HRESULT UpdateSurface(D3D9MSurface* pSourceSurface, CONST RECT* pSourceRect, D3D9MSurface* pDestinationSurface, CONST POINT* pDestPoint);
    HRESULT UpdateTexture(D3D9MBaseTexture* pSourceTexture, D3D9MBaseTexture* pDestinationTexture);
    HRESULT GetRenderTargetData(D3D9MSurface* pRenderTarget, D3D9MSurface* pDestSurface);
    HRESULT GetFrontBufferData(UINT iSwapChain, D3D9MSurface* pDestSurface);
    HRESULT StretchRect(D3D9MSurface* pSourceSurface, CONST RECT* pSourceRect, D3D9MSurface* pDestSurface, CONST RECT* pDestRect, D3DTEXTUREFILTERTYPE Filter);
    HRESULT ColorFill(D3D9MSurface* pSurface, CONST RECT* pRect, D3DCOLOR color);
    HRESULT CreateOffscreenPlainSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DPOOL Pool, D3D9MSurface** ppSurface, HANDLE* pSharedHandle);
    HRESULT SetRenderTarget(DWORD RenderTargetIndex, D3D9MSurface* pRenderTarget);
    HRESULT GetRenderTarget(DWORD RenderTargetIndex, D3D9MSurface** ppRenderTarget);
    HRESULT SetDepthStencilSurface(D3D9MSurface* pNewZStencil);
    HRESULT GetDepthStencilSurface(D3D9MSurface** ppZStencilSurface);
    HRESULT BeginScene();
    HRESULT EndScene();
    HRESULT Clear(DWORD Count, CONST D3DRECT* pRects, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil);
    HRESULT SetTransform(D3DTRANSFORMSTATETYPE State, CONST D3DMATRIX* pMatrix);
    HRESULT GetTransform(D3DTRANSFORMSTATETYPE State, D3DMATRIX* pMatrix);
    HRESULT MultiplyTransform(D3DTRANSFORMSTATETYPE State, CONST D3DMATRIX* pMatrix);
    HRESULT SetViewport(CONST D3DVIEWPORT9* pViewport);
    HRESULT GetViewport(D3DVIEWPORT9* pViewport);
    HRESULT SetMaterial(CONST D3DMATERIAL9* pMaterial);
    HRESULT GetMaterial(D3DMATERIAL9* pMaterial);
    HRESULT SetLight(DWORD Index, CONST D3DLIGHT9* pLight);
    HRESULT GetLight(DWORD Index, D3DLIGHT9* pLight);
    HRESULT LightEnable(DWORD Index, D3D9M_BOOL Enable);
    HRESULT GetLightEnable(DWORD Index, D3D9M_BOOL* pEnable);
    HRESULT SetClipPlane(DWORD Index, CONST float* pPlane);
    HRESULT GetClipPlane(DWORD Index, float* pPlane);
    HRESULT SetRenderState(D3DRENDERSTATETYPE State, DWORD Value);
    HRESULT GetRenderState(D3DRENDERSTATETYPE State, DWORD* pValue);
    HRESULT CreateStateBlock(D3DSTATEBLOCKTYPE Type, D3D9MStateBlock** ppSB);
    HRESULT BeginStateBlock();
    HRESULT EndStateBlock(D3D9MStateBlock** ppSB);
    HRESULT SetClipStatus(CONST D3DCLIPSTATUS9* pClipStatus);
    HRESULT GetClipStatus(D3DCLIPSTATUS9* pClipStatus);
    HRESULT GetTexture(DWORD Stage, D3D9MBaseTexture** ppTexture);
    HRESULT SetTexture(DWORD Stage, D3D9MBaseTexture* pTexture);
    HRESULT GetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD* pValue);
    HRESULT SetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD Value);
    HRESULT GetSamplerState(DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD* pValue);
    HRESULT SetSamplerState(DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD Value);
    HRESULT ValidateDevice(DWORD* pNumPasses);
    HRESULT SetPaletteEntries(UINT PaletteNumber, CONST PALETTEENTRY* pEntries);
    HRESULT GetPaletteEntries(UINT PaletteNumber, PALETTEENTRY* pEntries);
    HRESULT SetCurrentTexturePalette(UINT PaletteNumber);
    HRESULT GetCurrentTexturePalette(UINT* PaletteNumber);
    HRESULT SetScissorRect(CONST RECT* pRect);
    HRESULT GetScissorRect(RECT* pRect);
    HRESULT SetSoftwareVertexProcessing(D3D9M_BOOL bSoftware);
    D3D9M_BOOL GetSoftwareVertexProcessing();
    HRESULT SetNPatchMode(float nSegments) { (void)nSegments; return D3D_OK; }
    float GetNPatchMode() { return 0.0f; }
    HRESULT DrawPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount);
    HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE PrimitiveType, INT BaseVertexIndex, UINT MinVertexIndex, UINT NumVertices, UINT startIndex, UINT primCount);
    HRESULT DrawPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT PrimitiveCount, CONST void* pVertexStreamZeroData, UINT VertexStreamZeroStride);
    HRESULT DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT MinVertexIndex, UINT NumVertices, UINT PrimitiveCount, CONST void* pIndexData, D3DFORMAT IndexDataFormat, CONST void* pVertexStreamZeroData, UINT VertexStreamZeroStride);
    HRESULT ProcessVertices(UINT SrcStartIndex, UINT DestIndex, UINT VertexCount, D3D9MVertexBuffer* pDestBuffer, D3D9MVertexDeclaration* pVertexDecl, DWORD Flags);
    HRESULT CreateVertexDeclaration(CONST D3DVERTEXELEMENT9* pVertexElements, D3D9MVertexDeclaration** ppDecl);
    HRESULT SetVertexDeclaration(D3D9MVertexDeclaration* pDecl);
    HRESULT GetVertexDeclaration(D3D9MVertexDeclaration** ppDecl);
    HRESULT SetFVF(DWORD FVF);
    HRESULT GetFVF(DWORD* pFVF);
    HRESULT CreateVertexShader(CONST DWORD* pFunction, D3D9MVertexShader** ppShader);
    HRESULT SetVertexShader(D3D9MVertexShader* pShader);
    HRESULT GetVertexShader(D3D9MVertexShader** ppShader);
    HRESULT SetVertexShaderConstantF(UINT StartRegister, CONST float* pConstantData, UINT Vector4fCount);
    HRESULT GetVertexShaderConstantF(UINT StartRegister, float* pConstantData, UINT Vector4fCount);
    HRESULT SetVertexShaderConstantI(UINT StartRegister, CONST int* pConstantData, UINT Vector4iCount);
    HRESULT GetVertexShaderConstantI(UINT StartRegister, int* pConstantData, UINT Vector4iCount);
    HRESULT SetVertexShaderConstantB(UINT StartRegister, CONST D3D9M_BOOL* pConstantData, UINT BoolCount);
    HRESULT GetVertexShaderConstantB(UINT StartRegister, D3D9M_BOOL* pConstantData, UINT BoolCount);
    HRESULT SetStreamSource(UINT StreamNumber, D3D9MVertexBuffer* pStreamData, UINT OffsetInBytes, UINT Stride);
    HRESULT GetStreamSource(UINT StreamNumber, D3D9MVertexBuffer** ppStreamData, UINT* pOffsetInBytes, UINT* pStride);
    HRESULT SetStreamSourceFreq(UINT StreamNumber, UINT Setting);
    HRESULT GetStreamSourceFreq(UINT StreamNumber, UINT* pSetting);
    HRESULT SetIndices(D3D9MIndexBuffer* pIndexData);
    HRESULT GetIndices(D3D9MIndexBuffer** ppIndexData);
    HRESULT CreatePixelShader(CONST DWORD* pFunction, D3D9MPixelShader** ppShader);
    HRESULT SetPixelShader(D3D9MPixelShader* pShader);
    HRESULT GetPixelShader(D3D9MPixelShader** ppShader);
    HRESULT SetPixelShaderConstantF(UINT StartRegister, CONST float* pConstantData, UINT Vector4fCount);
    HRESULT GetPixelShaderConstantF(UINT StartRegister, float* pConstantData, UINT Vector4fCount);
    HRESULT SetPixelShaderConstantI(UINT StartRegister, CONST int* pConstantData, UINT Vector4iCount);
    HRESULT GetPixelShaderConstantI(UINT StartRegister, int* pConstantData, UINT Vector4iCount);
    HRESULT SetPixelShaderConstantB(UINT StartRegister, CONST D3D9M_BOOL* pConstantData, UINT BoolCount);
    HRESULT GetPixelShaderConstantB(UINT StartRegister, D3D9M_BOOL* pConstantData, UINT BoolCount);
    HRESULT DrawRectPatch(UINT Handle, CONST float* pNumSegs, CONST D3DRECTPATCH_INFO* pRectPatchInfo);
    HRESULT DrawTriPatch(UINT Handle, CONST float* pNumSegs, CONST D3DTRIPATCH_INFO* pTriPatchInfo);
    HRESULT DeletePatch(UINT Handle);
    HRESULT CreateQuery(D3DQUERYTYPE Type, D3D9MQuery** ppQuery);

    // --- extensions ---
    // Custom MSL pipeline objects (see D3D9MCustomPipelineDesc).  SetCustomPipeline(p) makes all
    // following draws use p (overrides a bound pixel shader replacement); nullptr = back to
    // fixed function / shader replacements.
    HRESULT CreateCustomPipeline(const D3D9MCustomPipelineDesc* desc, D3D9MCustomPipeline** pp, char* errBuf = nullptr, size_t errBufSize = 0);
    HRESULT SetCustomPipeline(D3D9MCustomPipeline* p);
    HRESULT GetCustomPipeline(D3D9MCustomPipeline** pp);   // AddRef'd (may be null)
    static const char* GetMSLPrelude();
    // Present into a CAMetalLayer later (or change it); nullptr = offscreen.
    void SetMetalLayer(void* caMetalLayer);
    void* GetMetalDevice();                       // id<MTLDevice>
    void* GetSurfaceMetalTexture(D3D9MSurface*);  // id<MTLTexture> (for interop/debug)
    void* GetTextureMetalTexture(D3D9MBaseTexture*);
    void GetStats(D3D9MStats* out);
    void ResetStats();
    // Submit queued GPU work; optionally wait for completion.
    void Flush(bool wait);
    // Debug: dump each generated MSL shader to stderr.
    void SetShaderDump(bool on);
    // Fixed-function shader warm-up.  A cold (first ever) MSL compile costs ~50 ms per function;
    // the OS shader cache makes later runs cheap.  SaveShaderKeys() records every vertex/fragment
    // key compiled so far; PrecompileShaderKeys() compiles a recorded set in parallel (e.g. during
    // the loading screen) so gameplay never compiles.  Returns the number of functions compiled.
    HRESULT SaveShaderKeys(const char* path);
    int PrecompileShaderKeys(const char* path);
    // The pipelines the saved file recorded (the generated ones a run built) are built afterwards
    // on background threads; a draw takes its pipeline from there instead of building it. Returns
    // how many are built so far (*pRunning: the job is still going). D3D9M_NO_PIPELINE_PREWARM=1
    // turns the background build off (comparisons).
    int PrewarmedPipelines(bool* pRunning);

    D3D9MDeviceImpl* m;   // internal
};

#endif  // D3D9M_H
