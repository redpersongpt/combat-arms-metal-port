// sys/mac/nullrender_mac.cpp - completes the null renderer (render_a/src/sys/nulldib/nullrender.cpp)
// for the headless engine: the Windows null renderer predates most RenderStruct entries and left
// them NULL. ltmac_NullRenderFillMissing() (called at the end of rdll_RenderDLLSetup, see
// patches/.../nullrender.cpp.patch) fills every entry the renderer did not set with a no-op that
// returns a neutral value (false / NULL / 0). CreateRenderObject/DestroyRenderObject stay NULL:
// with g_IsHeadlessClient the model loader then uses the default CDIModelDrawable, which skips
// the render data of each LTB piece (model/src/sys/d3d/d3d_model_load.cpp). Textures are kept in their DTX format
// (GetTextureDDFormat2 reports the source format), so dtx_Create works without a device.
#include "bdefs.h"
#include "render.h"
#include "dtxmgr.h"

static bool nrm_GetTextureDDFormat2(BPPIdent BPP, uint32 iFlags, PFormat *pFormat)
{
	dtx_SetupDTXFormat2(BPP, pFormat);
	return true;
}
static D3DFORMAT nrm_GetTextureDDFormat1(BPPIdent BPP, uint32 iFlags) { return D3DFMT_UNKNOWN; }
static bool nrm_QueryDDSupport(PFormat *Format) { return true; }
static int nrm_GetSupportedMSTypes(const RMode *pkMode, int *pnTypes, int nCount) { return 0; }

// generated from shared/src/sys/win/renderstruct.h
static int nrm_Init(RenderStructInit *pInit) { return int(); }
static void nrm_Term(bool bFullTerm) { }
static LTRESULT nrm_rt_SetDialogBoxMode(BOOL bMode) { return LTRESULT(); }
static bool nrm_AssignTexture(SharedTexture * pkST, IDirect3DTexture9 * pkDT) { return bool(); }
static IDirect3DDevice9* nrm_GetD3DDevice() { return NULL; }
static void nrm_BindTexture(SharedTexture *pTexture, bool bTextureChanged) { }
static void nrm_UnbindTexture(SharedTexture *pTexture) { }
static bool nrm_ConvertTexDataToDD(const uint8* pSrcData, PFormat* SrcFormat, uint32 SrcWidth, uint32 SrcHeight, uint8* pDstData, PFormat* DstFormat, BPPIdent eDstType, uint32 nDstFlags, uint32 DstWidth, uint32 DstHeight) { return bool(); }
static void nrm_DrawPrimSetTexture(SharedTexture *pTexture, int nStage) { }
static void nrm_DrawPrimDisableTextures() { }
static HRENDERCONTEXT nrm_CreateContext() { return HRENDERCONTEXT(); }
static void nrm_DeleteContext(HRENDERCONTEXT hContext) { }
static void nrm_Clear(LTRect *pRect, uint32 flags, LTRGBColor& ClearColor) { }
static bool nrm_Start3D() { return bool(); }
static bool nrm_End3D() { return bool(); }
static bool nrm_IsIn3D() { return bool(); }
static bool nrm_StartOptimized2D() { return bool(); }
static void nrm_EndOptimized2D() { }
static bool nrm_IsInOptimized2D() { return bool(); }
static bool nrm_SetOptimized2DBlend(LTSurfaceBlend blend) { return bool(); }
static bool nrm_GetOptimized2DBlend(LTSurfaceBlend &blend) { return bool(); }
static bool nrm_SetOptimized2DColor(HLTCOLOR color) { return bool(); }
static bool nrm_GetOptimized2DColor(HLTCOLOR &color) { return bool(); }
static int nrm_RenderScene(SceneDesc *pScene) { return RENDER_OK; }
static void nrm_RenderCommand(int argc, char **argv) { }
static void nrm_SwapBuffers(uint flags) { }
static bool nrm_GetScreenFormat(PFormat *pFormat) { return bool(); }
static HLTBUFFER nrm_CreateSurface(int width, int height) { return HLTBUFFER(); }
static void nrm_DeleteSurface(HLTBUFFER hSurf) { }
static void nrm_GetSurfaceInfo(HLTBUFFER hSurf, uint32 *pWidth, uint32 *pHeight) { }
static void* nrm_LockSurface(HLTBUFFER hSurf, uint32& Pitch) { return NULL; }
static void nrm_UnlockSurface(HLTBUFFER hSurf) { }
static bool nrm_OptimizeSurface(HLTBUFFER hSurf, uint32 transparentColor) { return bool(); }
static void nrm_UnoptimizeSurface(HLTBUFFER hSurf) { }
static bool nrm_LockScreen(int left, int top, int right, int bottom, void **pData, long *pPitch) { return bool(); }
static void nrm_UnlockScreen() { }
static void nrm_BlitToScreen(BlitRequest *pRequest) { }
static bool nrm_WarpToScreen(BlitRequest *pRequest) { return bool(); }
static void nrm_MakeScreenShot(const char *pFilename) { }
static ID3DXBuffer* nrm_MakeScreenShotD3DXBuffer() { return NULL; }
static void nrm_MakeCubicEnvMap(const char* pszPrefix, uint32 nSize, const SceneDesc& InSceneDesc) { }
static void nrm_ReadConsoleVariables() { }
static void nrm_GetRenderInfo(RenderInfoStruct *pStruct) { }
static void nrm_BlitFromScreen(BlitRequest *pRequest) { }
static bool nrm_LoadWorldData(ILTStream *pStream) { return bool(); }
static bool nrm_SetLightGroupColor(uint32 nID, const LTVector &vColor) { return bool(); }
static LTRESULT nrm_SetOccluderEnabled(uint32 nID, bool bEnabled) { return LTRESULT(); }
static LTRESULT nrm_GetOccluderEnabled(uint32 nID, bool *pEnabled) { return LTRESULT(); }
static uint32 nrm_GetTextureEffectVarID(const char* pszEffectGroup, uint32 nStage) { return uint32(); }
static bool nrm_SetTextureEffectVar(uint32 nVarID, uint32 nVar, float fValue) { return bool(); }
static bool nrm_IsObjectGroupEnabled(uint32 nGroup) { return bool(); }
static void nrm_SetObjectGroupEnabled(uint32 nGroup, bool bEnable) { }
static void nrm_SetAllObjectGroupEnabled() { }
static bool nrm_AddGlowRenderStyleMapping(const char* pszSource, const char* pszMapTo) { return bool(); }
static bool nrm_SetGlowDefaultRenderStyle(const char* pszFile) { return bool(); }
static bool nrm_SetNoGlowRenderStyle(const char* pszFile) { return bool(); }

void ltmac_NullRenderFillMissing(RenderStruct *p)
{
	if (!p->GetTextureDDFormat2) p->GetTextureDDFormat2 = nrm_GetTextureDDFormat2;
	if (!p->GetTextureDDFormat1) p->GetTextureDDFormat1 = nrm_GetTextureDDFormat1;
	if (!p->QueryDDSupport) p->QueryDDSupport = nrm_QueryDDSupport;
	if (!p->GetSupportedMSTypes) p->GetSupportedMSTypes = nrm_GetSupportedMSTypes;
if (!p->Init) p->Init = nrm_Init;
	if (!p->Term) p->Term = nrm_Term;
	if (!p->rt_SetDialogBoxMode) p->rt_SetDialogBoxMode = nrm_rt_SetDialogBoxMode;
	if (!p->AssignTexture) p->AssignTexture = nrm_AssignTexture;
	if (!p->GetD3DDevice) p->GetD3DDevice = nrm_GetD3DDevice;
	if (!p->BindTexture) p->BindTexture = nrm_BindTexture;
	if (!p->UnbindTexture) p->UnbindTexture = nrm_UnbindTexture;
	if (!p->ConvertTexDataToDD) p->ConvertTexDataToDD = nrm_ConvertTexDataToDD;
	if (!p->DrawPrimSetTexture) p->DrawPrimSetTexture = nrm_DrawPrimSetTexture;
	if (!p->DrawPrimDisableTextures) p->DrawPrimDisableTextures = nrm_DrawPrimDisableTextures;
	if (!p->CreateContext) p->CreateContext = nrm_CreateContext;
	if (!p->DeleteContext) p->DeleteContext = nrm_DeleteContext;
	if (!p->Clear) p->Clear = nrm_Clear;
	if (!p->Start3D) p->Start3D = nrm_Start3D;
	if (!p->End3D) p->End3D = nrm_End3D;
	if (!p->IsIn3D) p->IsIn3D = nrm_IsIn3D;
	if (!p->StartOptimized2D) p->StartOptimized2D = nrm_StartOptimized2D;
	if (!p->EndOptimized2D) p->EndOptimized2D = nrm_EndOptimized2D;
	if (!p->IsInOptimized2D) p->IsInOptimized2D = nrm_IsInOptimized2D;
	if (!p->SetOptimized2DBlend) p->SetOptimized2DBlend = nrm_SetOptimized2DBlend;
	if (!p->GetOptimized2DBlend) p->GetOptimized2DBlend = nrm_GetOptimized2DBlend;
	if (!p->SetOptimized2DColor) p->SetOptimized2DColor = nrm_SetOptimized2DColor;
	if (!p->GetOptimized2DColor) p->GetOptimized2DColor = nrm_GetOptimized2DColor;
	if (!p->RenderScene) p->RenderScene = nrm_RenderScene;
	if (!p->RenderCommand) p->RenderCommand = nrm_RenderCommand;
	if (!p->SwapBuffers) p->SwapBuffers = nrm_SwapBuffers;
	if (!p->GetScreenFormat) p->GetScreenFormat = nrm_GetScreenFormat;
	if (!p->CreateSurface) p->CreateSurface = nrm_CreateSurface;
	if (!p->DeleteSurface) p->DeleteSurface = nrm_DeleteSurface;
	if (!p->GetSurfaceInfo) p->GetSurfaceInfo = nrm_GetSurfaceInfo;
	if (!p->LockSurface) p->LockSurface = nrm_LockSurface;
	if (!p->UnlockSurface) p->UnlockSurface = nrm_UnlockSurface;
	if (!p->OptimizeSurface) p->OptimizeSurface = nrm_OptimizeSurface;
	if (!p->UnoptimizeSurface) p->UnoptimizeSurface = nrm_UnoptimizeSurface;
	if (!p->LockScreen) p->LockScreen = nrm_LockScreen;
	if (!p->UnlockScreen) p->UnlockScreen = nrm_UnlockScreen;
	if (!p->BlitToScreen) p->BlitToScreen = nrm_BlitToScreen;
	if (!p->WarpToScreen) p->WarpToScreen = nrm_WarpToScreen;
	if (!p->MakeScreenShot) p->MakeScreenShot = nrm_MakeScreenShot;
	if (!p->MakeScreenShotD3DXBuffer) p->MakeScreenShotD3DXBuffer = nrm_MakeScreenShotD3DXBuffer;
	if (!p->MakeCubicEnvMap) p->MakeCubicEnvMap = nrm_MakeCubicEnvMap;
	if (!p->ReadConsoleVariables) p->ReadConsoleVariables = nrm_ReadConsoleVariables;
	if (!p->GetRenderInfo) p->GetRenderInfo = nrm_GetRenderInfo;
	if (!p->BlitFromScreen) p->BlitFromScreen = nrm_BlitFromScreen;
	if (!p->LoadWorldData) p->LoadWorldData = nrm_LoadWorldData;
	if (!p->SetLightGroupColor) p->SetLightGroupColor = nrm_SetLightGroupColor;
	if (!p->SetOccluderEnabled) p->SetOccluderEnabled = nrm_SetOccluderEnabled;
	if (!p->GetOccluderEnabled) p->GetOccluderEnabled = nrm_GetOccluderEnabled;
	if (!p->GetTextureEffectVarID) p->GetTextureEffectVarID = nrm_GetTextureEffectVarID;
	if (!p->SetTextureEffectVar) p->SetTextureEffectVar = nrm_SetTextureEffectVar;
	if (!p->IsObjectGroupEnabled) p->IsObjectGroupEnabled = nrm_IsObjectGroupEnabled;
	if (!p->SetObjectGroupEnabled) p->SetObjectGroupEnabled = nrm_SetObjectGroupEnabled;
	if (!p->SetAllObjectGroupEnabled) p->SetAllObjectGroupEnabled = nrm_SetAllObjectGroupEnabled;
	if (!p->AddGlowRenderStyleMapping) p->AddGlowRenderStyleMapping = nrm_AddGlowRenderStyleMapping;
	if (!p->SetGlowDefaultRenderStyle) p->SetGlowDefaultRenderStyle = nrm_SetGlowDefaultRenderStyle;
	if (!p->SetNoGlowRenderStyle) p->SetNoGlowRenderStyle = nrm_SetNoGlowRenderStyle;
}
