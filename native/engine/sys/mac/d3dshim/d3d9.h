/*
 * d3dshim/d3d9.h - type-only Direct3D 9 subset for the Phase 3 engine core (see d3d9types.h).
 * Interfaces are incomplete structs: code that calls into D3D is not part of the headless build.
 */
#ifndef LTMAC_D3DSHIM_D3D9_H
#define LTMAC_D3DSHIM_D3D9_H

#include "d3d9types.h"

/* Marks the type-only API (mk/engine.mk also defines DE_HEADLESS_CLIENT in this case). */
#define LTMAC_D3D_TYPES_ONLY 1

#define D3D_OK S_OK

struct IDirect3D9;
struct IDirect3DDevice9;
struct IDirect3DResource9;
struct IDirect3DBaseTexture9;
struct IDirect3DTexture9;
struct IDirect3DCubeTexture9;
struct IDirect3DSurface9;
struct IDirect3DVertexBuffer9;
struct IDirect3DIndexBuffer9;
struct IDirect3DVertexDeclaration9;
struct IDirect3DVertexShader9;
struct IDirect3DPixelShader9;
typedef struct IDirect3D9 *LPDIRECT3D9;
typedef struct IDirect3DDevice9 *LPDIRECT3DDEVICE9;
typedef struct IDirect3DBaseTexture9 *LPDIRECT3DBASETEXTURE9;
typedef struct IDirect3DTexture9 *LPDIRECT3DTEXTURE9;
typedef struct IDirect3DCubeTexture9 *LPDIRECT3DCUBETEXTURE9;
typedef struct IDirect3DSurface9 *LPDIRECT3DSURFACE9;
typedef struct IDirect3DVertexBuffer9 *LPDIRECT3DVERTEXBUFFER9;
typedef struct IDirect3DIndexBuffer9 *LPDIRECT3DINDEXBUFFER9;

#endif /* LTMAC_D3DSHIM_D3D9_H */
