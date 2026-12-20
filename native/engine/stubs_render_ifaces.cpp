// engine/stubs_render_ifaces.cpp - render-side symbols the game modules call directly, for the
// HEADLESS engine only (ENGINE_RENDERER=null; linked into ca_engine_headless, mk/game.mk).
//
// CShell calls a few IDirect3DDevice9 methods itself (CInterfaceMgr: stencil state, managed
// resource eviction). With native/d3d9metal these are non-virtual D3D9MDevice members, so the
// game dylib imports them from the executable (-Wl,-U, dynamic lookup). The d3d engine build
// (ca_engine_window, CombatArms) exports the real d3d9metal implementations; the headless engine
// has no device at all (the null renderer hands out none), so these only have to exist.
// Replace / remove when the headless build links d3d9metal.
#include "bdefs.h"
#include <d3d9.h>

HRESULT D3D9MDevice::GetRenderState(D3DRENDERSTATETYPE, DWORD* pValue)
{
	if (pValue)
		*pValue = 0;
	return D3DERR_INVALIDCALL;
}

HRESULT D3D9MDevice::SetRenderState(D3DRENDERSTATETYPE, DWORD)
{
	return D3DERR_INVALIDCALL;
}

HRESULT D3D9MDevice::EvictManagedResources()
{
	return D3D_OK;
}

// ---- ILTRenderMgr ----------------------------------------------------------------------------------
// The engine's implementation (kernel/src/sys/win/ltrendermgr_impl.cpp: effect shaders, render
// targets) needs the D3D renderer and is only built with ENGINE_RENDERER=d3d. CShell calls
// g_pLTCRenderMgr->Init() first thing in OnEngineInitialized, so the headless engine registers a
// null implementation: no effect shaders, no render targets, every operation fails cleanly.
#include "iltrendermgr.h"

class CLTNullRenderMgr : public ILTRenderMgr
{
public:
	declare_interface(CLTNullRenderMgr);

	void Init() {}
	void Term() {}
	LTRESULT AddEffectShader(const char *, int, const uint32 *, uint32, HEFFECTPOOL) { return LT_ERROR; }
	LTEffectShader *GetEffectShader(int) { return LTNULL; }
	LTRESULT CreateEffectPool(HEFFECTPOOL) { return LT_ERROR; }
	LTRESULT CreateRenderTarget(uint32, uint32, ERenderTargetFormat, EStencilBufferFormat, HRENDERTARGET) { return LT_ERROR; }
	LTRESULT InstallRenderTarget(HRENDERTARGET) { return LT_ERROR; }
	LTRESULT RemoveRenderTarget(HRENDERTARGET) { return LT_ERROR; }
	LTRESULT StretchRectRenderTargetToBackBuffer(HRENDERTARGET) { return LT_ERROR; }
	LTRESULT StretchRectRenderTargetFromBackBuffer(HRENDERTARGET) { return LT_ERROR; }
	LTRESULT DrawRenderTarget(HRENDERTARGET, RECT *, RECT *, DWORD) { return LT_ERROR; }
	LTRESULT DrawRect(HRENDERTARGET, RECT *, DWORD) { return LT_ERROR; }
	LTRESULT GetRenderTargetDims(HRENDERTARGET, uint32 &nWidth, uint32) { nWidth = 0; return LT_ERROR; }
	LTRESULT StoreDefaultRenderTarget() { return LT_ERROR; }
	LTRESULT RestoreDefaultRenderTarget() { return LT_ERROR; }
	LTRESULT SnapshotCurrentFrame() { return LT_ERROR; }
	LTRESULT SaveCurrentFrameToPrevious() { return LT_ERROR; }
	LTRESULT UploadCurrentFrameToEffect(LTEffectShader *, const char *) { return LT_ERROR; }
	LTRESULT UploadPreviousFrameToEffect(LTEffectShader *, const char *) { return LT_ERROR; }
	void RecreateRenderTarget(HRENDERTARGET, int, int) {}
};

define_interface(CLTNullRenderMgr, ILTRenderMgr);
