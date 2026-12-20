// sys/mac/render_link_null.cpp - headless build only (DE_HEADLESS_CLIENT): the render_a symbols
// that the engine core links against directly (on Windows render_a is a static library of the
// engine). Everything here is a no-op; it is replaced by render_a itself once render_a builds
// on d3d9metal (then this file is dropped from mk/engine.mk).
//
// TODO(Phase 5): remove when render_a/render_b are linked.
#include "bdefs.h"

#ifdef DE_HEADLESS_CLIENT

#include "render.h"
#include "ltrendererstats.h"
#include "rendererframestats.h"
#include "ltvertexshadermgr.h"
#include "ltpixelshadermgr.h"

// Renderer console variables (render_a/rendererconsolevars.cpp instantiates them the same way)
#define INSTANTIATE_RENDERER_CONSOLE_VARS
#include "rendererconsolevars.h"
BaseConVar *g_pConVars = NULL;

bool g_bRunWindowed = true;   // render_a/common_stuff.cpp

void d3d_SetGamma(const LTVector &vGamma) {}

bool d3d_AssignTexture(SharedTexture *pkSharedTexture, IDirect3DTexture9 *pkTexture) { return false; }

#ifndef _FINAL
// (Final_BR: rendererframestats.h defines GetFrameStats inline, like the other frame stat stubs -
// render_a's rendererframestats.cpp compiles it under #ifndef _FINAL as well)
int GetFrameStats(LTRendererStats &refStats)
{
	memset(&refStats, 0, sizeof(refStats));
	return 0;
}
#endif

// Shader managers: nothing can be compiled without a device; report failure. (The shader
// objects' out-of-line members are defined because the managers' tables own them.)
void LTVertexShaderImp::Term() {}
bool LTVertexShaderImp::GetConstant(unsigned, float *, float *, float *, float *) { return false; }
bool LTVertexShaderImp::SetConstant(unsigned, float, float, float, float) { return false; }
bool LTVertexShaderImp::SetConstant(unsigned, const LTMatrix &) { return false; }
void LTPixelShaderImp::Term() {}
bool LTPixelShaderImp::GetConstant(unsigned, float *, float *, float *, float *) { return false; }
bool LTPixelShaderImp::SetConstant(unsigned, float, float, float, float) { return false; }
bool LTPixelShaderImp::SetConstant(unsigned, const LTMatrix &) { return false; }

LTVertexShaderMgr::LTVertexShaderMgr() {}
LTVertexShaderMgr::~LTVertexShaderMgr() {}
LTVertexShaderMgr &LTVertexShaderMgr::GetSingleton()
{
	static LTVertexShaderMgr s;
	return s;
}
bool LTVertexShaderMgr::AddVertexShader(ILTStream *, const char *, int, const D3DVERTEXELEMENT9 *, uint32, bool) { return false; }
void LTVertexShaderMgr::RemoveVertexShader(int) {}
void LTVertexShaderMgr::RemoveAllVertexShaders() {}
LTVertexShader *LTVertexShaderMgr::GetVertexShader(int) { return NULL; }

LTPixelShaderMgr::LTPixelShaderMgr() {}
LTPixelShaderMgr::~LTPixelShaderMgr() {}
LTPixelShaderMgr &LTPixelShaderMgr::GetSingleton()
{
	static LTPixelShaderMgr s;
	return s;
}
bool LTPixelShaderMgr::AddPixelShader(ILTStream *, const char *, int, bool) { return false; }
void LTPixelShaderMgr::RemovePixelShader(int) {}
void LTPixelShaderMgr::RemoveAllPixelShaders() {}
LTPixelShader *LTPixelShaderMgr::GetPixelShader(int) { return NULL; }

#endif // DE_HEADLESS_CLIENT
