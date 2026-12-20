// d3d9m_names.h - IDirect3D*9 names mapped onto the D3D9-on-Metal classes.
//
// Include this instead of <d3d9.h> in the engine build: render_a's CDirect3DDevice9Wrapper and
// the raw IDirect3DDevice9 users then compile unchanged against D3D9MDevice & co.
#ifndef D3D9M_NAMES_H
#define D3D9M_NAMES_H

#include "d3d9m.h"

typedef D3D9MUnknown IUnknown;
typedef D3D9MDevice IDirect3DDevice9;
typedef D3D9MDevice IDirect3DDevice9Ex;   // Ex-only methods are not provided
typedef D3D9MDirect3D IDirect3D9;
typedef D3D9MSwapChain IDirect3DSwapChain9;
typedef D3D9MResource IDirect3DResource9;
typedef D3D9MBaseTexture IDirect3DBaseTexture9;
typedef D3D9MTexture IDirect3DTexture9;
typedef D3D9MCubeTexture IDirect3DCubeTexture9;
typedef D3D9MVolumeTexture IDirect3DVolumeTexture9;
typedef D3D9MSurface IDirect3DSurface9;
typedef D3D9MVertexBuffer IDirect3DVertexBuffer9;
typedef D3D9MIndexBuffer IDirect3DIndexBuffer9;
typedef D3D9MVertexDeclaration IDirect3DVertexDeclaration9;
typedef D3D9MVertexShader IDirect3DVertexShader9;
typedef D3D9MPixelShader IDirect3DPixelShader9;
typedef D3D9MQuery IDirect3DQuery9;
typedef D3D9MStateBlock IDirect3DStateBlock9;

typedef D3D9MDevice *LPDIRECT3DDEVICE9, *PDIRECT3DDEVICE9;
typedef D3D9MDirect3D *LPDIRECT3D9, *PDIRECT3D9;
typedef D3D9MBaseTexture *LPDIRECT3DBASETEXTURE9, *PDIRECT3DBASETEXTURE9;
typedef D3D9MTexture *LPDIRECT3DTEXTURE9, *PDIRECT3DTEXTURE9;
typedef D3D9MCubeTexture *LPDIRECT3DCUBETEXTURE9, *PDIRECT3DCUBETEXTURE9;
typedef D3D9MSurface *LPDIRECT3DSURFACE9, *PDIRECT3DSURFACE9;
typedef D3D9MVertexBuffer *LPDIRECT3DVERTEXBUFFER9, *PDIRECT3DVERTEXBUFFER9;
typedef D3D9MIndexBuffer *LPDIRECT3DINDEXBUFFER9, *PDIRECT3DINDEXBUFFER9;
typedef D3D9MVertexDeclaration *LPDIRECT3DVERTEXDECLARATION9;
typedef D3D9MVertexShader *LPDIRECT3DVERTEXSHADER9;
typedef D3D9MPixelShader *LPDIRECT3DPIXELSHADER9;
typedef D3D9MQuery *LPDIRECT3DQUERY9;

#endif  // D3D9M_NAMES_H
