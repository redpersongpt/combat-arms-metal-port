/* d3d9m_shell/d3dx9.h - D3DX subset of native/d3d9metal: the math of d3d9m_d3dx.h and, in the
 * renderer build (ENGINE_RENDERER=d3d, no DE_HEADLESS_CLIENT), the effect / shader assembler /
 * texture I/O declarations of d3d9m_d3dx9.h (Phase 5b). The headless build only needs the
 * interface names, which it mentions as pointers. */
#ifndef LTMAC_D3D9M_SHELL_D3DX9_H
#define LTMAC_D3D9M_SHELL_D3DX9_H
#include "d3d9.h"
#include "d3d9m_d3dx.h"
#if !defined(DE_HEADLESS_CLIENT) && __has_include("d3d9m_d3dx9.h")
#include "d3d9m_d3dx9.h"
#else
struct ID3DXBuffer;
struct ID3DXEffect;
struct ID3DXEffectPool;
typedef struct ID3DXBuffer *LPD3DXBUFFER;
typedef struct ID3DXEffect *LPD3DXEFFECT;
typedef struct ID3DXEffectPool *LPD3DXEFFECTPOOL;
#endif
#endif
