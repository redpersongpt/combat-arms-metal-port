// d3dx_compile_check.cpp - compile-only check of the D3DX declarations against the way render_a
// uses them (LTEffectImpl.h forward-declares `struct ID3DXEffect;`, LTEffectInclude derives from
// ID3DXInclude with STDMETHOD, LTEffectImpl passes names as D3DXHANDLE and BOOL* arrays,
// ltpixelshadermgr assembles .psh text, d3d_texture / d3d_surface use the texture helpers).
// `make wrapcheck` (standalone and with native/compat/win32types.h force-included).
struct ID3DXEffect;   // as in LTEffectImpl.h, before any D3DX header

#include "d3d9m_names.h"
#include "d3d9m_d3dx.h"

#ifndef LTCOMPAT_WIN32TYPES_H
typedef int BOOL;
typedef const char* LPCSTR;
typedef const void* LPCVOID;
#endif
typedef ID3DXEffectPool* LPD3DXEFFECTPOOL_T;

class LTEffectIncludeLike : public ID3DXInclude {
public:
    STDMETHOD(Open)(D3DXINCLUDE_TYPE IncludeType, LPCSTR pFileName, LPCVOID pParentData, LPCVOID* ppData, UINT* pBytes) {
        (void)IncludeType; (void)pFileName; (void)pParentData; *ppData = nullptr; *pBytes = 0;
        return E_FAIL;
    }
    STDMETHOD(Close)(LPCVOID pData) { (void)pData; return S_OK; }
};

HRESULT effectSmoke(IDirect3DDevice9* dev, const void* src, UINT len, IDirect3DTexture9* tex, BOOL* bools) {
    LTEffectIncludeLike inc;
    LPD3DXEFFECTPOOL pool = nullptr;
    D3DXCreateEffectPool(&pool);
    ID3DXEffect* fx = nullptr;
    LPD3DXBUFFER err = nullptr;
    HRESULT hr = D3DXCreateEffect(dev, src, len, NULL, &inc, D3DXSHADER_DEBUG | D3DXSHADER_NO_PRESHADER, pool, &fx, &err);
    if (FAILED(hr)) return hr;
    const char* name = "vViewportSize";
    float f[2] = {1, 2};
    fx->SetFloatArray(name, f, 2);
    fx->SetBoolArray("b", (const BOOL*)bools, 2);
    D3DXMATRIX m;
    D3DXMatrixIdentity(&m);
    fx->SetMatrixTranspose("worldMatrix", &m);
    D3DXVECTOR4 v(1, 2, 3, 4);
    fx->SetVector("random_frac", &v);
    fx->SetTexture("texture0", tex);
    D3DXHANDLE h = fx->GetTechniqueByName("Bloom");
    fx->SetTechnique(h);
    D3DXHANDLE next = NULL;
    fx->FindNextValidTechnique(NULL, &next);
    D3DXTECHNIQUE_DESC desc;
    fx->GetTechniqueDesc(next, &desc);
    UINT passes = 0;
    fx->Begin(&passes, 0);
    fx->BeginPass(0);
    fx->CommitChanges();
    fx->EndPass();
    fx->End();
    fx->Release();
    pool->Release();
    if (err) err->Release();
    LPD3DXBUFFER code = nullptr;
    D3DXAssembleShader((const char*)src, len, NULL, NULL, 0, &code, NULL);
    IDirect3DPixelShader9* ps = nullptr;
    if (code) dev->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &ps);
    IDirect3DTexture9* t2 = nullptr;
    D3DXCreateTextureFromFileInMemoryEx(dev, src, len, D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 1, 0, D3DFMT_A8R8G8B8,
                                        D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0, NULL, NULL, &t2);
    D3DXIMAGE_INFO info;
    D3DXGetImageInfoFromFile("x.png", &info);
    IDirect3DSurface9* s = nullptr;
    RECT r = {0, 0, 4, 4};
    D3DXLoadSurfaceFromMemory(s, NULL, NULL, src, D3DFMT_DXT1, 8, NULL, &r, D3DX_FILTER_NONE, 0);
    D3DXSaveSurfaceToFile("shot.jpg", D3DXIFF_JPG, s, NULL, NULL);
    D3DXSaveSurfaceToFileA("dbg.tga", D3DXIFF_TGA, s, NULL, NULL);
    ID3DXBuffer* shot = nullptr;
    D3DXSaveSurfaceToFileInMemory(&shot, D3DXIFF_JPG, s, NULL, NULL);
    D3DXSaveTextureToFileA("t.hdr", D3DXIFF_HDR, t2, NULL);
    return hr;
}
