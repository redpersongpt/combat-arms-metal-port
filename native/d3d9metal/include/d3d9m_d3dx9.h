// d3d9m_d3dx9.h - the non-math D3DX9 subset used by render_a / render_b, on top of d3d9metal:
//
//   * ID3DXBuffer, ID3DXInclude, D3DXMACRO
//   * ID3DXEffect / ID3DXEffectPool + D3DXCreateEffect / D3DXCreateEffectPool
//       HLSL is NOT compiled.  D3DXCreateEffect identifies the effect source text (hash of the
//       text with all whitespace removed) in a registry of hand-ported effects (src/d3dx_fxlib.cpp:
//       the 7 Combat Arms .fx files), each with MSL functions, parameter layout, techniques, passes,
//       pass render/sampler states.  Unknown text -> D3DXERR_INVALIDDATA + message in the error
//       buffer.  Begin/BeginPass/CommitChanges/EndPass/End follow D3DX semantics (state saving,
//       parameter upload only at BeginPass/CommitChanges, XYZRHW bypasses the effect vertex shader).
//   * D3DXAssembleShader: recognises the registered ps.1.x sources (SCREENGLOW/ENVBUMPMAP/
//       BLURSHADOW .PSH) and returns D3D9 token-stream "bytecode" carrying a d3d9m comment block;
//       CreatePixelShader/CreateVertexShader attach the matching MSL port automatically.
//   * Texture I/O (ImageIO/CoreGraphics + own DDS reader): D3DXCreateTextureFromFile*(Ex),
//     D3DXGetImageInfoFromFile*, D3DXLoadSurfaceFromMemory/FromSurface (format conversion incl.
//     DXT1-5 decode/encode, rect scaling with POINT/LINEAR/BOX filters), D3DXSaveSurfaceToFile*,
//     D3DXSaveTextureToFile*, D3DXSaveSurfaceToFileInMemory (BMP/JPG/TGA/PNG/DDS).
//
// Declarations only; the implementation lives in libd3d9metal.a (src/d3dx_*.mm/.cpp).
#ifndef D3D9M_D3DX9_H
#define D3D9M_D3DX9_H

#include "d3d9m.h"

// ---------------------------------------------------------------------------------------------
// COM declaration helpers (used by engine code such as LTEffectInclude: STDMETHOD(Open)(...))
// ---------------------------------------------------------------------------------------------
#ifndef STDMETHODCALLTYPE
#define STDMETHODCALLTYPE
#endif
#ifndef STDMETHOD
#define STDMETHOD(method) virtual HRESULT STDMETHODCALLTYPE method
#endif
#ifndef STDMETHOD_
#define STDMETHOD_(type, method) virtual type STDMETHODCALLTYPE method
#endif
#ifndef STDMETHODIMP
#define STDMETHODIMP HRESULT STDMETHODCALLTYPE
#endif
#ifndef PURE
#define PURE = 0
#endif

// ---------------------------------------------------------------------------------------------
// constants
// ---------------------------------------------------------------------------------------------
#define D3DX_DEFAULT ((UINT)-1)
#define D3DX_DEFAULT_NONPOW2 ((UINT)-2)
#define D3DX_FROM_FILE ((UINT)-3)
#define D3DFMT_FROM_FILE ((D3DFORMAT)-3)
#define D3DX_DEFAULT_FLOAT 3.402823466e+38f

#define D3DX_FILTER_NONE (1 << 0)
#define D3DX_FILTER_POINT (2 << 0)
#define D3DX_FILTER_LINEAR (3 << 0)
#define D3DX_FILTER_TRIANGLE (4 << 0)
#define D3DX_FILTER_BOX (5 << 0)
#define D3DX_FILTER_MIRROR_U (1 << 16)
#define D3DX_FILTER_MIRROR_V (2 << 16)
#define D3DX_FILTER_MIRROR_W (4 << 16)
#define D3DX_FILTER_MIRROR (7 << 16)
#define D3DX_FILTER_DITHER (1 << 19)
#define D3DX_FILTER_DITHER_DIFFUSION (2 << 19)
#define D3DX_FILTER_SRGB_IN (1 << 21)
#define D3DX_FILTER_SRGB_OUT (2 << 21)
#define D3DX_FILTER_SRGB (3 << 21)

#define D3DXSHADER_DEBUG (1 << 0)
#define D3DXSHADER_SKIPVALIDATION (1 << 1)
#define D3DXSHADER_SKIPOPTIMIZATION (1 << 2)
#define D3DXSHADER_PACKMATRIX_ROWMAJOR (1 << 3)
#define D3DXSHADER_PACKMATRIX_COLUMNMAJOR (1 << 4)
#define D3DXSHADER_PARTIALPRECISION (1 << 5)
#define D3DXSHADER_FORCE_VS_SOFTWARE_NOOPT (1 << 6)
#define D3DXSHADER_FORCE_PS_SOFTWARE_NOOPT (1 << 7)
#define D3DXSHADER_NO_PRESHADER (1 << 8)
#define D3DXSHADER_AVOID_FLOW_CONTROL (1 << 9)
#define D3DXSHADER_PREFER_FLOW_CONTROL (1 << 10)
#define D3DXSHADER_ENABLE_BACKWARDS_COMPATIBILITY (1 << 12)
#define D3DXSHADER_IEEE_STRICTNESS (1 << 13)
#define D3DXSHADER_USE_LEGACY_D3DX9_31_DLL (1 << 16)

#define D3DXFX_DONOTSAVESTATE (1 << 0)
#define D3DXFX_DONOTSAVESHADERSTATE (1 << 1)
#define D3DXFX_DONOTSAVESAMPLERSTATE (1 << 2)
#define D3DXFX_NOT_CLONEABLE (1 << 11)
#define D3DXFX_LARGEADDRESSAWARE (1 << 17)

#define _FACDD 0x876
#define MAKE_DDHRESULT(code) D3D9M_MAKE_HRESULT(1, _FACDD, code)
#define D3DXERR_CANNOTMODIFYINDEXBUFFER MAKE_DDHRESULT(2900)
#define D3DXERR_INVALIDMESH MAKE_DDHRESULT(2901)
#define D3DXERR_CANNOTATTRSORT MAKE_DDHRESULT(2902)
#define D3DXERR_SKINNINGNOTSUPPORTED MAKE_DDHRESULT(2903)
#define D3DXERR_TOOMANYINFLUENCES MAKE_DDHRESULT(2904)
#define D3DXERR_INVALIDDATA MAKE_DDHRESULT(2905)
#define D3DXERR_LOADEDMESHASNODATA MAKE_DDHRESULT(2906)
#define D3DXERR_DUPLICATENAMEDFRAGMENT MAKE_DDHRESULT(2907)
#define D3DXERR_CANNOTREMOVELASTITEM MAKE_DDHRESULT(2908)

typedef enum _D3DXIMAGE_FILEFORMAT {
    D3DXIFF_BMP = 0, D3DXIFF_JPG = 1, D3DXIFF_TGA = 2, D3DXIFF_PNG = 3, D3DXIFF_DDS = 4,
    D3DXIFF_PPM = 5, D3DXIFF_DIB = 6, D3DXIFF_HDR = 7, D3DXIFF_PFM = 8,
    D3DXIFF_FORCE_DWORD = 0x7fffffff
} D3DXIMAGE_FILEFORMAT;

typedef struct _D3DXIMAGE_INFO {
    UINT Width, Height, Depth, MipLevels;
    D3DFORMAT Format;
    D3DRESOURCETYPE ResourceType;
    D3DXIMAGE_FILEFORMAT ImageFileFormat;
} D3DXIMAGE_INFO;

typedef enum _D3DXINCLUDE_TYPE { D3DXINC_LOCAL, D3DXINC_SYSTEM, D3DXINC_FORCE_DWORD = 0x7fffffff } D3DXINCLUDE_TYPE;

typedef struct _D3DXMACRO {
    const char* Name;
    const char* Definition;
} D3DXMACRO, *LPD3DXMACRO;

typedef const char* D3DXHANDLE;
typedef D3DXHANDLE* LPD3DXHANDLE;

typedef enum _D3DXPARAMETER_CLASS {
    D3DXPC_SCALAR, D3DXPC_VECTOR, D3DXPC_MATRIX_ROWS, D3DXPC_MATRIX_COLUMNS, D3DXPC_OBJECT, D3DXPC_STRUCT,
    D3DXPC_FORCE_DWORD = 0x7fffffff
} D3DXPARAMETER_CLASS;

typedef enum _D3DXPARAMETER_TYPE {
    D3DXPT_VOID, D3DXPT_BOOL, D3DXPT_INT, D3DXPT_FLOAT, D3DXPT_STRING, D3DXPT_TEXTURE, D3DXPT_TEXTURE1D,
    D3DXPT_TEXTURE2D, D3DXPT_TEXTURE3D, D3DXPT_TEXTURECUBE, D3DXPT_SAMPLER, D3DXPT_SAMPLER1D, D3DXPT_SAMPLER2D,
    D3DXPT_SAMPLER3D, D3DXPT_SAMPLERCUBE, D3DXPT_PIXELSHADER, D3DXPT_VERTEXSHADER, D3DXPT_PIXELFRAGMENT,
    D3DXPT_VERTEXFRAGMENT, D3DXPT_UNSUPPORTED, D3DXPT_FORCE_DWORD = 0x7fffffff
} D3DXPARAMETER_TYPE;

typedef struct _D3DXEFFECT_DESC {
    const char* Creator;
    UINT Parameters, Techniques, Functions;
} D3DXEFFECT_DESC;

typedef struct _D3DXPARAMETER_DESC {
    const char* Name;
    const char* Semantic;
    D3DXPARAMETER_CLASS Class;
    D3DXPARAMETER_TYPE Type;
    UINT Rows, Columns, Elements, Annotations, StructMembers;
    DWORD Flags;
    UINT Bytes;
} D3DXPARAMETER_DESC;

typedef struct _D3DXTECHNIQUE_DESC {
    const char* Name;
    UINT Passes, Annotations;
} D3DXTECHNIQUE_DESC;

typedef struct _D3DXPASS_DESC {
    const char* Name;
    UINT Annotations;
    const DWORD* pVertexShaderFunction;
    const DWORD* pPixelShaderFunction;
} D3DXPASS_DESC;

typedef struct _D3DXFUNCTION_DESC {
    const char* Name;
    UINT Annotations;
} D3DXFUNCTION_DESC;

// ---------------------------------------------------------------------------------------------
// interfaces
// ---------------------------------------------------------------------------------------------
struct ID3DXBuffer : public D3D9MUnknown {
    virtual void* GetBufferPointer() = 0;
    virtual DWORD GetBufferSize() = 0;
};
typedef ID3DXBuffer* LPD3DXBUFFER;

// Not ref-counted (like d3dx9shader.h): implemented by the application.
struct ID3DXInclude {
    virtual HRESULT STDMETHODCALLTYPE Open(D3DXINCLUDE_TYPE IncludeType, const char* pFileName, const void* pParentData,
                                           const void** ppData, UINT* pBytes) = 0;
    virtual HRESULT STDMETHODCALLTYPE Close(const void* pData) = 0;
    virtual ~ID3DXInclude() = default;
};
typedef ID3DXInclude* LPD3DXINCLUDE;

// Effect pool: parameters declared `shared` are shared between effects created with the same
// pool.  (None of the ported effects declare shared parameters; the pool is accepted and kept.)
struct ID3DXEffectPool : public D3D9MUnknown {};
typedef ID3DXEffectPool* LPD3DXEFFECTPOOL;

struct ID3DXBaseEffect : public D3D9MUnknown {
    // descs
    virtual HRESULT GetDesc(D3DXEFFECT_DESC* pDesc) = 0;
    virtual HRESULT GetParameterDesc(D3DXHANDLE hParameter, D3DXPARAMETER_DESC* pDesc) = 0;
    virtual HRESULT GetTechniqueDesc(D3DXHANDLE hTechnique, D3DXTECHNIQUE_DESC* pDesc) = 0;
    virtual HRESULT GetPassDesc(D3DXHANDLE hPass, D3DXPASS_DESC* pDesc) = 0;
    virtual HRESULT GetFunctionDesc(D3DXHANDLE hShader, D3DXFUNCTION_DESC* pDesc) = 0;
    // handles
    virtual D3DXHANDLE GetParameter(D3DXHANDLE hParameter, UINT Index) = 0;
    virtual D3DXHANDLE GetParameterByName(D3DXHANDLE hParameter, const char* pName) = 0;
    virtual D3DXHANDLE GetParameterBySemantic(D3DXHANDLE hParameter, const char* pSemantic) = 0;
    virtual D3DXHANDLE GetParameterElement(D3DXHANDLE hParameter, UINT Index) = 0;
    virtual D3DXHANDLE GetTechnique(UINT Index) = 0;
    virtual D3DXHANDLE GetTechniqueByName(const char* pName) = 0;
    virtual D3DXHANDLE GetPass(D3DXHANDLE hTechnique, UINT Index) = 0;
    virtual D3DXHANDLE GetPassByName(D3DXHANDLE hTechnique, const char* pName) = 0;
    virtual D3DXHANDLE GetFunction(UINT Index) = 0;
    virtual D3DXHANDLE GetFunctionByName(const char* pName) = 0;
    virtual D3DXHANDLE GetAnnotation(D3DXHANDLE hObject, UINT Index) = 0;
    virtual D3DXHANDLE GetAnnotationByName(D3DXHANDLE hObject, const char* pName) = 0;
    // values
    virtual HRESULT SetValue(D3DXHANDLE hParameter, const void* pData, UINT Bytes) = 0;
    virtual HRESULT GetValue(D3DXHANDLE hParameter, void* pData, UINT Bytes) = 0;
    virtual HRESULT SetBool(D3DXHANDLE hParameter, D3D9M_BOOL b) = 0;
    virtual HRESULT GetBool(D3DXHANDLE hParameter, D3D9M_BOOL* pb) = 0;
    virtual HRESULT SetBoolArray(D3DXHANDLE hParameter, const D3D9M_BOOL* pb, UINT Count) = 0;
    virtual HRESULT GetBoolArray(D3DXHANDLE hParameter, D3D9M_BOOL* pb, UINT Count) = 0;
    virtual HRESULT SetInt(D3DXHANDLE hParameter, INT n) = 0;
    virtual HRESULT GetInt(D3DXHANDLE hParameter, INT* pn) = 0;
    virtual HRESULT SetIntArray(D3DXHANDLE hParameter, const INT* pn, UINT Count) = 0;
    virtual HRESULT GetIntArray(D3DXHANDLE hParameter, INT* pn, UINT Count) = 0;
    virtual HRESULT SetFloat(D3DXHANDLE hParameter, FLOAT f) = 0;
    virtual HRESULT GetFloat(D3DXHANDLE hParameter, FLOAT* pf) = 0;
    virtual HRESULT SetFloatArray(D3DXHANDLE hParameter, const FLOAT* pf, UINT Count) = 0;
    virtual HRESULT GetFloatArray(D3DXHANDLE hParameter, FLOAT* pf, UINT Count) = 0;
    virtual HRESULT SetVector(D3DXHANDLE hParameter, const struct D3DXVECTOR4* pVector) = 0;
    virtual HRESULT GetVector(D3DXHANDLE hParameter, struct D3DXVECTOR4* pVector) = 0;
    virtual HRESULT SetVectorArray(D3DXHANDLE hParameter, const struct D3DXVECTOR4* pVector, UINT Count) = 0;
    virtual HRESULT GetVectorArray(D3DXHANDLE hParameter, struct D3DXVECTOR4* pVector, UINT Count) = 0;
    virtual HRESULT SetMatrix(D3DXHANDLE hParameter, const struct D3DXMATRIX* pMatrix) = 0;
    virtual HRESULT GetMatrix(D3DXHANDLE hParameter, struct D3DXMATRIX* pMatrix) = 0;
    virtual HRESULT SetMatrixArray(D3DXHANDLE hParameter, const struct D3DXMATRIX* pMatrix, UINT Count) = 0;
    virtual HRESULT GetMatrixArray(D3DXHANDLE hParameter, struct D3DXMATRIX* pMatrix, UINT Count) = 0;
    virtual HRESULT SetMatrixPointerArray(D3DXHANDLE hParameter, const struct D3DXMATRIX** ppMatrix, UINT Count) = 0;
    virtual HRESULT GetMatrixPointerArray(D3DXHANDLE hParameter, struct D3DXMATRIX** ppMatrix, UINT Count) = 0;
    virtual HRESULT SetMatrixTranspose(D3DXHANDLE hParameter, const struct D3DXMATRIX* pMatrix) = 0;
    virtual HRESULT GetMatrixTranspose(D3DXHANDLE hParameter, struct D3DXMATRIX* pMatrix) = 0;
    virtual HRESULT SetMatrixTransposeArray(D3DXHANDLE hParameter, const struct D3DXMATRIX* pMatrix, UINT Count) = 0;
    virtual HRESULT GetMatrixTransposeArray(D3DXHANDLE hParameter, struct D3DXMATRIX* pMatrix, UINT Count) = 0;
    virtual HRESULT SetMatrixTransposePointerArray(D3DXHANDLE hParameter, const struct D3DXMATRIX** ppMatrix,
                                                   UINT Count) = 0;
    virtual HRESULT GetMatrixTransposePointerArray(D3DXHANDLE hParameter, struct D3DXMATRIX** ppMatrix, UINT Count) = 0;
    virtual HRESULT SetString(D3DXHANDLE hParameter, const char* pString) = 0;
    virtual HRESULT GetString(D3DXHANDLE hParameter, const char** ppString) = 0;
    virtual HRESULT SetTexture(D3DXHANDLE hParameter, D3D9MBaseTexture* pTexture) = 0;
    virtual HRESULT GetTexture(D3DXHANDLE hParameter, D3D9MBaseTexture** ppTexture) = 0;
    virtual HRESULT GetPixelShader(D3DXHANDLE hParameter, D3D9MPixelShader** ppPShader) = 0;
    virtual HRESULT GetVertexShader(D3DXHANDLE hParameter, D3D9MVertexShader** ppVShader) = 0;
    virtual HRESULT SetArrayRange(D3DXHANDLE hParameter, UINT uStart, UINT uEnd) = 0;
};
typedef ID3DXBaseEffect* LPD3DXBASEEFFECT;

struct ID3DXEffect : public ID3DXBaseEffect {
    virtual HRESULT GetPool(ID3DXEffectPool** ppPool) = 0;
    virtual HRESULT SetTechnique(D3DXHANDLE hTechnique) = 0;
    virtual D3DXHANDLE GetCurrentTechnique() = 0;
    virtual HRESULT ValidateTechnique(D3DXHANDLE hTechnique) = 0;
    virtual HRESULT FindNextValidTechnique(D3DXHANDLE hTechnique, D3DXHANDLE* pTechnique) = 0;
    virtual D3D9M_BOOL IsParameterUsed(D3DXHANDLE hParameter, D3DXHANDLE hTechnique) = 0;
    // Begin(flags=0) saves every state the technique sets (render/sampler states, textures of the
    // used samplers, shaders and the constant registers) and End() restores it.
    virtual HRESULT Begin(UINT* pPasses, DWORD Flags) = 0;
    virtual HRESULT BeginPass(UINT Pass) = 0;
    virtual HRESULT CommitChanges() = 0;
    virtual HRESULT EndPass() = 0;
    virtual HRESULT End() = 0;
    virtual HRESULT GetDevice(D3D9MDevice** ppDevice) = 0;
    virtual HRESULT OnLostDevice() = 0;
    virtual HRESULT OnResetDevice() = 0;
    virtual HRESULT CloneEffect(D3D9MDevice* pDevice, ID3DXEffect** ppEffect) = 0;
};
typedef ID3DXEffect* LPD3DXEFFECT;

// ---------------------------------------------------------------------------------------------
// functions
// ---------------------------------------------------------------------------------------------
HRESULT D3DXCreateBuffer(DWORD NumBytes, LPD3DXBUFFER* ppBuffer);

HRESULT D3DXCreateEffectPool(LPD3DXEFFECTPOOL* ppPool);
HRESULT D3DXCreateEffect(D3D9MDevice* pDevice, const void* pSrcData, UINT SrcDataLen, const D3DXMACRO* pDefines,
                         LPD3DXINCLUDE pInclude, DWORD Flags, LPD3DXEFFECTPOOL pPool, LPD3DXEFFECT* ppEffect,
                         LPD3DXBUFFER* ppCompilationErrors);
HRESULT D3DXCreateEffectEx(D3D9MDevice* pDevice, const void* pSrcData, UINT SrcDataLen, const D3DXMACRO* pDefines,
                           LPD3DXINCLUDE pInclude, const char* pSkipConstants, DWORD Flags, LPD3DXEFFECTPOOL pPool,
                           LPD3DXEFFECT* ppEffect, LPD3DXBUFFER* ppCompilationErrors);
HRESULT D3DXCreateEffectFromFileA(D3D9MDevice* pDevice, const char* pSrcFile, const D3DXMACRO* pDefines,
                                  LPD3DXINCLUDE pInclude, DWORD Flags, LPD3DXEFFECTPOOL pPool, LPD3DXEFFECT* ppEffect,
                                  LPD3DXBUFFER* ppCompilationErrors);
#define D3DXCreateEffectFromFile D3DXCreateEffectFromFileA

// ps.1.x / vs.1.x assembly.  Only registered sources are accepted (see d3d9m_d3dx9.h header comment).
HRESULT D3DXAssembleShader(const char* pSrcData, UINT SrcDataLen, const D3DXMACRO* pDefines, LPD3DXINCLUDE pInclude,
                           DWORD Flags, LPD3DXBUFFER* ppShader, LPD3DXBUFFER* ppErrorMsgs);
HRESULT D3DXAssembleShaderFromFileA(const char* pSrcFile, const D3DXMACRO* pDefines, LPD3DXINCLUDE pInclude,
                                    DWORD Flags, LPD3DXBUFFER* ppShader, LPD3DXBUFFER* ppErrorMsgs);
#define D3DXAssembleShaderFromFile D3DXAssembleShaderFromFileA
UINT D3DXGetShaderSize(const DWORD* pFunction);
DWORD D3DXGetShaderVersion(const DWORD* pFunction);

// Texture loading (BMP/JPG/PNG/TGA/GIF/TIFF through ImageIO, DDS through an own reader).
HRESULT D3DXGetImageInfoFromFileInMemory(const void* pSrcData, UINT SrcDataSize, D3DXIMAGE_INFO* pSrcInfo);
HRESULT D3DXGetImageInfoFromFileA(const char* pSrcFile, D3DXIMAGE_INFO* pSrcInfo);
#define D3DXGetImageInfoFromFile D3DXGetImageInfoFromFileA
HRESULT D3DXCreateTextureFromFileInMemoryEx(D3D9MDevice* pDevice, const void* pSrcData, UINT SrcDataSize, UINT Width,
                                            UINT Height, UINT MipLevels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool,
                                            DWORD Filter, DWORD MipFilter, D3DCOLOR ColorKey, D3DXIMAGE_INFO* pSrcInfo,
                                            PALETTEENTRY* pPalette, D3D9MTexture** ppTexture);
HRESULT D3DXCreateTextureFromFileInMemory(D3D9MDevice* pDevice, const void* pSrcData, UINT SrcDataSize,
                                          D3D9MTexture** ppTexture);
HRESULT D3DXCreateTextureFromFileExA(D3D9MDevice* pDevice, const char* pSrcFile, UINT Width, UINT Height,
                                     UINT MipLevels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, DWORD Filter,
                                     DWORD MipFilter, D3DCOLOR ColorKey, D3DXIMAGE_INFO* pSrcInfo,
                                     PALETTEENTRY* pPalette, D3D9MTexture** ppTexture);
HRESULT D3DXCreateTextureFromFileA(D3D9MDevice* pDevice, const char* pSrcFile, D3D9MTexture** ppTexture);
#define D3DXCreateTextureFromFileEx D3DXCreateTextureFromFileExA
#define D3DXCreateTextureFromFile D3DXCreateTextureFromFileA

// Surface loading / conversion.
HRESULT D3DXLoadSurfaceFromMemory(D3D9MSurface* pDestSurface, const PALETTEENTRY* pDestPalette, const RECT* pDestRect,
                                  const void* pSrcMemory, D3DFORMAT SrcFormat, UINT SrcPitch,
                                  const PALETTEENTRY* pSrcPalette, const RECT* pSrcRect, DWORD Filter,
                                  D3DCOLOR ColorKey);
HRESULT D3DXLoadSurfaceFromSurface(D3D9MSurface* pDestSurface, const PALETTEENTRY* pDestPalette, const RECT* pDestRect,
                                   D3D9MSurface* pSrcSurface, const PALETTEENTRY* pSrcPalette, const RECT* pSrcRect,
                                   DWORD Filter, D3DCOLOR ColorKey);
HRESULT D3DXLoadSurfaceFromFileInMemory(D3D9MSurface* pDestSurface, const PALETTEENTRY* pDestPalette,
                                        const RECT* pDestRect, const void* pSrcData, UINT SrcDataSize,
                                        const RECT* pSrcRect, DWORD Filter, D3DCOLOR ColorKey,
                                        D3DXIMAGE_INFO* pSrcInfo);
HRESULT D3DXFilterTexture(D3D9MBaseTexture* pBaseTexture, const PALETTEENTRY* pPalette, UINT SrcLevel, DWORD Filter);

// Saving (screenshots).  Render targets / the back buffer are read back with GetRenderTargetData.
HRESULT D3DXSaveSurfaceToFileA(const char* pDestFile, D3DXIMAGE_FILEFORMAT DestFormat, D3D9MSurface* pSrcSurface,
                               const PALETTEENTRY* pSrcPalette, const RECT* pSrcRect);
HRESULT D3DXSaveSurfaceToFileInMemory(LPD3DXBUFFER* ppDestBuf, D3DXIMAGE_FILEFORMAT DestFormat,
                                      D3D9MSurface* pSrcSurface, const PALETTEENTRY* pSrcPalette, const RECT* pSrcRect);
HRESULT D3DXSaveTextureToFileA(const char* pDestFile, D3DXIMAGE_FILEFORMAT DestFormat, D3D9MBaseTexture* pSrcTexture,
                               const PALETTEENTRY* pSrcPalette);
HRESULT D3DXSaveTextureToFileInMemory(LPD3DXBUFFER* ppDestBuf, D3DXIMAGE_FILEFORMAT DestFormat,
                                      D3D9MBaseTexture* pSrcTexture, const PALETTEENTRY* pSrcPalette);
#define D3DXSaveSurfaceToFile D3DXSaveSurfaceToFileA
#define D3DXSaveTextureToFile D3DXSaveTextureToFileA

// ---------------------------------------------------------------------------------------------
// d3d9m extensions
// ---------------------------------------------------------------------------------------------
// Registry lookups (for diagnostics/tests): name of the registered effect / shader that matches
// a source text, or nullptr.  `hash` receives the whitespace-insensitive FNV-1a hash of the text.
const char* D3D9MFindRegisteredEffect(const void* src, UINT len, uint64_t* hash);
const char* D3D9MFindRegisteredShader(const void* src, UINT len, uint64_t* hash);

#endif  // D3D9M_D3DX9_H
