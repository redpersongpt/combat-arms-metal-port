// ca_engine_window - Phase 5 test of the native LithTech engine with its own D3D9 renderer
// (render_a + render_b) on native/d3d9metal, in a Cocoa window (or offscreen).
//
// Start-up follows ca_engine_headless (WinMain/RunClientApp/StartClient of kernel/src/sys/win/
// client.cpp) with g_IsHeadlessClient = false and a main window from engine/sys/mac/window_mac.mm.
// CClientMgr::Init stops before CShell (no native client shell yet); the program then:
//   1. runs autoexec.cfg, forces windowed 1280x800 and starts the renderer through the engine
//      (StartRenderFromGlobals -> r_InitRender -> render_a d3d_Init -> IDirect3D9::CreateDevice
//      on d3d9metal, presenting into the window's CAMetalLayer)
//   2. loads a game DTX through ILTTexInterface (render_b d3dtexinterface) and draws it with
//      ILTDrawPrim (render_b d3ddrawprim) inside ILTClient Start3D/End3D/FlipScreen
//   3. loads an LTB model as a client object and draws it with ILTClient::RenderObjects
//      (render_a's model path: CD3DSkelMesh/CD3DRigidMesh, render styles)
//   4. draws text with a CUIFont (engine/ui CUIVectorFont; glyphs rasterised by CoreText) and checks
//      ILTClient::CreateSurfaceFromString (kernel text_mgr.cpp on gdi_coretext.cpp, WP-TEXT R11)
//   5. reads the back buffer back and saves a PNG, then runs N frames and reports the FPS.
//
// usage: ca_engine_window [--game DIR] [--dtx NAME] [--ltb NAME] [--skin DTX] [--frames N]
//                         [--png PATH] [--window] [--quiet] [engine args...]
//   Offscreen by default (no visible window; d3d9metal renders into its offscreen front buffer).
//   --window shows a Cocoa window and presents into it.
#include "bdefs.h"

#include "clientmgr.h"
#include "client_filemgr.h"
#include "consolecommands.h"
#include "console.h"
#include "render.h"
#include "dtxmgr.h"
#include "sysfile.h"
#include "model.h"
#include "model_manager.h"
#include "icommandlineargs.h"
#include "CA_LocaleLanguageCode.h"
#include "iltclient.h"
#include "iltdrawprim.h"
#include "ilttexinterface.h"
#include "iltfontmanager.h"
#include "iltcursor.h"
#include "iltcommon.h"
#include "ltobjectcreate.h"
#include "de_objects.h"
#include "cuipolystring.h"
#include "sys/mac/client_mac.h"
#include "window_mac.h"
#include "image_mac.h"
#include "ltmac_hooks.h"
// world test (--world): the client shell / world loading of CClientShell::DoLoadWorld and the
// render_a world (statistics of the loaded render data)
#include "clientshell.h"
#include "setupobject.h"
#include "de_world.h"
#include "world_client_bsp.h"
#include "world_shared_bsp.h"
#include "world_blind_object_data.h"
#include "d3d_device.h"
#include "d3d_renderworld.h"
#include "d3d_utils.h"
#include "iltphysics.h"
#include "iltrenderstyles.h"
#include "iltrendermgr.h"
#include "iclientshell.h"
#include "d3dx9.h"

#include <map>
#include <string>
#include <vector>

static ICommandLineArgs *command_line_args;
define_holder(ICommandLineArgs, command_line_args);

static ILTClient *ilt_client;
define_holder(ILTClient, ilt_client);

static ILTDrawPrim *ilt_drawprim;
define_holder(ILTDrawPrim, ilt_drawprim);

static ILTTexInterface *ilt_texinterface;
define_holder(ILTTexInterface, ilt_texinterface);

static ILTFontManager *ilt_fontmanager;
define_holder(ILTFontManager, ilt_fontmanager);

static ILTCursor *ilt_cursor;
define_holder(ILTCursor, ilt_cursor);

static IWorldClientBSP *world_bsp_client;
define_holder(IWorldClientBSP, world_bsp_client);

static IWorldSharedBSP *world_bsp_shared;
define_holder(IWorldSharedBSP, world_bsp_shared);

static IClientFileMgr *client_file_mgr;
define_holder(IClientFileMgr, client_file_mgr);

static IWorldBlindObjectData *g_iWorldBlindObjectData = LTNULL;
define_holder(IWorldBlindObjectData, g_iWorldBlindObjectData);

static ILTRenderStyles *ilt_renderstyles;
define_holder(ILTRenderStyles, ilt_renderstyles);

static ILTRenderMgr *ilt_rendermgr;
define_holder(ILTRenderMgr, ilt_rendermgr);

// --dump-rs NAME[;NAME...]: print what render_a loaded from render style .LTB files (debugging).
static void DumpRenderStyles(const std::string &list)
{
	std::string rest = list;
	while (!rest.empty())
	{
		size_t p = rest.find(';');
		std::string name = rest.substr(0, p);
		rest = p == std::string::npos ? std::string() : rest.substr(p + 1);
		CRenderStyle *pRS = ilt_renderstyles ? ilt_renderstyles->LoadRenderStyle(name.c_str()) : NULL;
		if (!pRS)
		{
			printf("rs %s: not loaded\n", name.c_str());
			continue;
		}
		LightingMaterial mat;
		pRS->GetLightingMaterial(&mat);
		RSD3DOptions opt;
		memset(&opt, 0, sizeof(opt));
		bool bOpt = pRS->GetDirect3D_Options(&opt);
		printf("rs %s: %u passes, material ambient (%g %g %g %g) diffuse (%g %g %g %g) emissive (%g %g %g %g) specular (%g %g %g %g) "
			"power %g, effect shader %d/%d\n", name.c_str(), (unsigned)pRS->GetRenderPassCount(), mat.Ambient.r, mat.Ambient.g,
			mat.Ambient.b, mat.Ambient.a, mat.Diffuse.r, mat.Diffuse.g, mat.Diffuse.b, mat.Diffuse.a, mat.Emissive.r,
			mat.Emissive.g, mat.Emissive.b, mat.Emissive.a, mat.Specular.r, mat.Specular.g, mat.Specular.b, mat.Specular.a,
			mat.SpecularPower, bOpt ? (int)opt.bUseEffectShader : -1, opt.EffectShaderID);
		for (uint32 i = 0; i < pRS->GetRenderPassCount(); ++i)
		{
			RenderPassOp op;
			pRS->GetRenderPass(i, &op);
			RSD3DRenderPass d3d;
			memset(&d3d, 0, sizeof(d3d));
			pRS->GetRenderPass_D3DOptions(i, &d3d);
			printf("  pass %u: blend %d zmode %d ztest %d cull %d tfactor %08x alpharef %u alphatest %d dynlight %d fill %d "
				"bumpenv %d/%u vs %d/%d ps %d/%d\n", (unsigned)i, (int)op.BlendMode, (int)op.ZBufferMode, (int)op.ZBufferTestMode,
				(int)op.CullMode, (unsigned)op.TextureFactor, (unsigned)op.AlphaRef, (int)op.AlphaTestMode, (int)op.DynamicLight,
				(int)op.FillMode, (int)op.bUseBumpEnvMap, (unsigned)op.BumpEnvMapStage, (int)d3d.bUseVertexShader,
				d3d.VertexShaderID, (int)d3d.bUsePixelShader, d3d.PixelShaderID);
			for (int t = 0; t < 4; ++t)
			{
				const TextureStageOps &ts = op.TextureStages[t];
				printf("    stage %d: tex %d color %d(%d,%d) alpha %d(%d,%d) uv %d addr %d/%d filter %d xform %d proj %d count %u\n", t,
					(int)ts.TextureParam, (int)ts.ColorOp, (int)ts.ColorArg1, (int)ts.ColorArg2, (int)ts.AlphaOp,
					(int)ts.AlphaArg1, (int)ts.AlphaArg2, (int)ts.UVSource, (int)ts.UAddress, (int)ts.VAddress, (int)ts.TexFilter,
					(int)ts.UVTransform_Enable, (int)ts.ProjectTexCoord, (unsigned)ts.TexCoordCount);
			}
		}
		ilt_renderstyles->FreeRenderStyle(pRS);
	}
}

static int g_nFailures = 0;

static void Check(const char *pName, bool bOk, const char *pFmt = "", ...)
{
	char detail[512];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(detail, sizeof(detail), pFmt, ap);
	va_end(ap);
	printf("CHECK %-12s %s %s\n", pName, bOk ? "OK  " : "FAIL", detail);
	fflush(stdout);
	if (!bOk)
		++g_nFailures;
}

// Same tree list as ca_engine_headless / client.cpp StartClient (Release_BR).
static const char *g_GameRezFiles[] = {
	"GMS", "ATTACH_M", "ATTACH_T", "CHARS_M_BODY", "CHARS_M_FACE", "CHARS_M_HAND", "CHARS_M_HEAD",
	"CHARS_T_FACE", "CHARS_T_HAND", "CHARS_T_HEAD", "ClanMark0", "CLASSICONS", "CLIENTFX", "FONTS", "FX",
	"GUNS_M_HH", "GUNS_M_PV_OPTION", "GUNS_PT", "GUNS_SC", "GUNS_SND_AR", "GUNS_SND_ETC", "GUNS_SND_IMPACTS",
	"GUNS_SND_LAUNCHER", "GUNS_SND_MELEE", "GUNS_SND_MG", "GUNS_SND_OPTION", "GUNS_SND_Pistol", "GUNS_SND_SG",
	"GUNS_SND_SHELLS", "GUNS_SND_SMG", "GUNS_SND_SR", "GUNS_SND_Throwing", "GUNS_T_HH", "GUNS_T_PV_AR",
	"GUNS_T_PV_ETC", "GUNS_T_PV_HAND", "GUNS_T_PV_LAUNCHER", "GUNS_T_PV_MELEE", "GUNS_T_PV_MG",
	"GUNS_T_PV_OPTION", "GUNS_T_PV_Pistol", "GUNS_T_PV_SG", "GUNS_T_PV_SMG", "GUNS_T_PV_SR",
	"GUNS_T_PV_Throwing", "LOGO", "MODELS", "PREFABS", "PROPS", "PS", "SND", "TEXFX", "UI_SCR_Clan",
	"UI_SCR_Common", "UI_SCR_Create", "UI_SCR_Gameroom", "UI_SCR_Inventory", "UI_SCR_ItemImage",
	"UI_SCR_Loading", "UI_SCR_Lobby", "UI_SCR_Messenger", "UI_SCR_Modification", "UI_SCR_Popup",
	"UI_SCR_Result", "UI_SCR_ServerList", "UI_SCR_Shop", "UI_SND", "WORLDS", "UI_HUD_Weapon",
	"UI_HUD_ScoreBoard", "UI_HUD_RadarMap", "UI_HUD_Message", "UI_HUD_Map", "UI_HUD_KillCam",
	"UI_HUD_Indicator", "UI_HUD_Common", "UI_HUD_Character", "GUNSMITH_NPC", "UI_SCR_Gunsmith", "Sprites",
	"GMS", "GUNS_M_PV_OPTION", "TEXTURESCRIPTS", "TEXTUREEFFECTGROUPS", "WORLDS2", "WORLDS3",
	"CHARS_SND", "ATTRIBUTES", "CHARS_T_BODY", "GUNS_M_PV_AR", "GUNS_M_PV_ETC", "GUNS_M_PV_LAUNCHER",
	"GUNS_M_PV_MELEE", "GUNS_M_PV_MG", "GUNS_M_PV_Pistol", "GUNS_M_PV_SG", "GUNS_M_PV_SMG", "GUNS_M_PV_SR",
	"GUNS_M_PV_Throwing", "RS", "SHADERS", "TEXTURES", "XML",
};

// ---- ILTClient::CreateSurfaceFromString (WP-TEXT R11) ---------------------------------------------
// The engine's text_mgr.cpp: tmgr_CreateFont (CreateFont, DEFAULT_QUALITY), a 16 bpp DIB section
// cleared with Rectangle (tmgr_Init's BLACK_BRUSH + the default black pen), TextOut in white, and
// tmgr_RasterizeText copying every non-zero 16-bit pixel as the foreground colour into a CisSurface.
// The surface must be the string's extent (+ extraPixelsX/Y) and hold exactly the pixels a direct GDI
// TextOut of the same request sets in a 16 bpp DIB. The OPAQUE TextOut repaints the extent black
// itself; the extra pixels show the clear: the old FillRect(WHITE_BRUSH) made them foreground.
struct TextSurface { uint32 w, h; int sx, sy, fg, bg, mismatch; bool ok; };

static TextSurface CheckTextSurface(const char *pFace, int nWidth, int nHeight, bool bBold, const char *pText,
	int nExtraX = 0, int nExtraY = 0)
{
	TextSurface r;
	memset(&r, 0, sizeof(r));
	HLTFONT hFont = ilt_client->CreateFont(pFace, nWidth, nHeight, false, false, bBold);
	HSTRING hStr = ilt_client->CreateString(pText);
	HSURFACE hSurf = NULL;
	if (hFont && hStr)
	{
		ilt_client->GetStringDimensions(hFont, hStr, &r.sx, &r.sy);
		hSurf = ilt_client->CreateSurfaceFromString(hFont, hStr, SETRGB(255, 255, 255), SETRGB(0, 0, 0), nExtraX, nExtraY);
	}
	if (hSurf)
	{
		ilt_client->GetSurfaceDims(hSurf, &r.w, &r.h);
		HDC dc = CreateCompatibleDC(NULL);
		BITMAPINFO bmi;
		memset(&bmi, 0, sizeof(bmi));
		bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		bmi.bmiHeader.biWidth = (LONG)r.w;
		bmi.bmiHeader.biHeight = -(LONG)r.h;
		bmi.bmiHeader.biPlanes = 1;
		bmi.bmiHeader.biBitCount = 16;
		bmi.bmiHeader.biCompression = BI_RGB;
		uint8 *bits = NULL;
		HBITMAP hBmp = r.w && r.h ? CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
		HFONT hRef = CreateFont(nHeight, nWidth, 0, 0, bBold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
			OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, pFace);
		if (hBmp && bits && hRef)
		{
			const uint32 pitch = (r.w * 2 + 3) & ~3u;
			memset(bits, 0, (size_t)pitch * r.h);
			HGDIOBJ oldBmp = SelectObject(dc, hBmp), oldFont = SelectObject(dc, hRef);
			SetTextColor(dc, RGB(255, 255, 255));
			SetBkMode(dc, TRANSPARENT);
			TextOut(dc, 0, 0, pText, (int)strlen(pText));
			for (uint32 y = 0; y < r.h; ++y)
				for (uint32 x = 0; x < r.w; ++x)
				{
					HLTCOLOR c = 0;
					ilt_client->GetPixel(hSurf, x, y, &c);
					const bool bFg = GETR(c) > 127 && GETG(c) > 127 && GETB(c) > 127;
					const bool bBg = GETR(c) < 64 && GETG(c) < 64 && GETB(c) < 64;
					const uint16 v = (uint16)(bits[y * pitch + x * 2] | (bits[y * pitch + x * 2 + 1] << 8));
					r.fg += bFg;
					r.bg += bBg;
					if (bFg != (v != 0) || (!bFg && !bBg)) ++r.mismatch;
				}
			SelectObject(dc, oldFont);
			SelectObject(dc, oldBmp);
		}
		else
			r.mismatch = -1;
		if (hRef) DeleteObject(hRef);
		if (hBmp) DeleteObject(hBmp);
		DeleteDC(dc);
		ilt_client->DeleteSurface(hSurf);
	}
	if (hStr) ilt_client->FreeString(hStr);
	if (hFont) ilt_client->DeleteFont(hFont);
	r.ok = hSurf && r.w == (uint32)(r.sx + nExtraX) && r.h == (uint32)(r.sy + nExtraY) && r.sx > 0 && r.fg > 0 && r.bg > 0 &&
		r.mismatch == 0;
	return r;
}

// ---- the scene ---------------------------------------------------------------------------------
struct Scene
{
	HTEXTURE hBackground;   // full-screen background (BPP_32)
	HTEXTURE hLogo;         // DXT5 logo with alpha
	HTEXTURE hTitle;        // the --dtx texture (default: the login TITLE.DTX bar)
	uint32 nTitleW, nTitleH, nBgW, nBgH, nLogoW, nLogoH;
	HLOCALOBJ hCamera;
	HLOCALOBJ hModel;
	CUIFont *pFont;
	CUIPolyString *pText;
	float fModelYaw;
};

static void DrawQuad(HTEXTURE hTex, float x, float y, float w, float h, uint32 argb)
{
	LT_POLYGT4 quad;
	ilt_drawprim->SetXYWH(&quad, x, y, w, h);
	ilt_drawprim->SetUVWH(&quad, 0.0f, 0.0f, 1.0f, 1.0f);
	ilt_drawprim->SetRGBA(&quad, argb);
	ilt_drawprim->SetTexture(hTex);
	ilt_drawprim->DrawPrim(&quad, 1);
}

static void Draw2D(Scene &s, uint32 nFrame)
{
	ilt_drawprim->BeginDrawPrim();
	ilt_drawprim->SetTransformType(DRAWPRIM_TRANSFORM_SCREEN);
	ilt_drawprim->SetZBufferMode(DRAWPRIM_NOZ);
	ilt_drawprim->SetClipMode(DRAWPRIM_NOCLIP);
	ilt_drawprim->SetFillMode(DRAWPRIM_FILL);
	ilt_drawprim->SetCullMode(DRAWPRIM_CULL_NONE);
	ilt_drawprim->SetAlphaTestMode(DRAWPRIM_NOALPHATEST);
	ilt_drawprim->SetColorOp(DRAWPRIM_MODULATE);
	ilt_drawprim->SetAlphaBlendMode(DRAWPRIM_BLEND_MOD_SRCALPHA);

	float sw = (float)g_RMode.m_Width, sh = (float)g_RMode.m_Height;
	if (s.hBackground)
		DrawQuad(s.hBackground, 0.0f, 0.0f, sw, sh, 0xFFFFFFFF);
	if (s.hLogo)
		DrawQuad(s.hLogo, sw - (float)s.nLogoW - 40.0f, sh - (float)s.nLogoH - 90.0f, (float)s.nLogoW, (float)s.nLogoH, 0xFFFFFFFF);
	if (s.hTitle)
	{
		// the logo strip, 1:1 and 2x, centred near the top
		float w = (float)s.nTitleW, h = (float)s.nTitleH;
		DrawQuad(s.hTitle, (sw - w) * 0.5f, 40.0f, w, h, 0xFFFFFFFF);
		DrawQuad(s.hTitle, (sw - 2 * w) * 0.5f, 90.0f, 2 * w, 2 * h, 0xFFFFFFFF);
	}
	// an untextured gradient bar (Gouraud) at the bottom, animated
	LT_POLYG4 bar;
	ilt_drawprim->SetXYWH(&bar, 40.0f, sh - 60.0f, (sw - 80.0f) * (float)((nFrame % 120) + 1) / 120.0f, 20.0f);
	bar.verts[0].rgba.r = 255; bar.verts[0].rgba.g = 40;  bar.verts[0].rgba.b = 40;  bar.verts[0].rgba.a = 255;
	bar.verts[1].rgba.r = 255; bar.verts[1].rgba.g = 200; bar.verts[1].rgba.b = 40;  bar.verts[1].rgba.a = 255;
	bar.verts[2].rgba.r = 40;  bar.verts[2].rgba.g = 200; bar.verts[2].rgba.b = 255; bar.verts[2].rgba.a = 255;
	bar.verts[3].rgba.r = 40;  bar.verts[3].rgba.g = 40;  bar.verts[3].rgba.b = 255; bar.verts[3].rgba.a = 255;
	ilt_drawprim->SetTexture(NULL);
	ilt_drawprim->DrawPrim(&bar, 1);

	// CA's DrawPrim(LT_POLYGT4) no longer opens its own state block: UI text renders inside one
	if (s.pText)
		s.pText->Render();
	ilt_drawprim->EndDrawPrim();
}

static void DrawModel(Scene &s, float fFrameTime)
{
	if (!s.hCamera || !s.hModel)
		return;
	s.fModelYaw += fFrameTime * 1.5f;
	LTRotation rRot(0.0f, s.fModelYaw, 0.0f);
	ilt_client->SetObjectRotation(s.hModel, &rRot);
	HLOCALOBJ objs[1] = { s.hModel };
	ilt_client->RenderObjects(s.hCamera, objs, 1, fFrameTime);
}

static bool RenderFrame(Scene &s, uint32 nFrame, float fFrameTime)
{
	LTRGB clear = { 30, 18, 12, 0 };   // b, g, r order is engine-defined; just a dark colour
	ilt_client->ClearScreen(NULL, CLEARSCREEN_SCREEN | CLEARSCREEN_RENDER, &clear);
	if (ilt_client->Start3D() != LT_OK)
		return false;
	Draw2D(s, nFrame);
	DrawModel(s, fFrameTime);
	ilt_client->End3D(END3D_CANDRAWCONSOLE);
	return true;
}

// Back buffer -> PNG (IDirect3DDevice9::GetRenderTargetData into a SYSTEMMEM surface).
static bool SaveBackBuffer(const char *pPath, uint32 &nNonBlack, uint32 &nColors)
{
	IDirect3DDevice9 *pDev = r_GetRenderStruct()->GetD3DDevice();
	if (!pDev)
		return false;
	IDirect3DSurface9 *pRT = NULL, *pSys = NULL;
	if (FAILED(pDev->GetRenderTarget(0, &pRT)) || !pRT)
		return false;
	D3DSURFACE_DESC desc;
	pRT->GetDesc(&desc);
	bool bOk = false;
	if (SUCCEEDED(pDev->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &pSys, NULL)) &&
		SUCCEEDED(pDev->GetRenderTargetData(pRT, pSys)))
	{
		D3DLOCKED_RECT lr;
		if (SUCCEEDED(pSys->LockRect(&lr, NULL, D3DLOCK_READONLY)))
		{
			// statistics: non-black pixels and (coarse) distinct colours
			std::vector<uint8> seen(4096, 0);
			nNonBlack = 0;
			nColors = 0;
			for (uint32 y = 0; y < desc.Height; ++y)
			{
				const uint32 *pRow = (const uint32 *)((const uint8 *)lr.pBits + y * lr.Pitch);
				for (uint32 x = 0; x < desc.Width; ++x)
				{
					uint32 c = pRow[x] & 0xFFFFFF;
					if (c > 0x080808) ++nNonBlack;
					uint32 k = ((c >> 12) & 0xF00) | ((c >> 8) & 0xF0) | ((c >> 4) & 0xF);
					if (!seen[k]) { seen[k] = 1; ++nColors; }
				}
			}
			bOk = ltmac_WritePNG(pPath, lr.pBits, (int)desc.Width, (int)desc.Height, (int)lr.Pitch, 0) != 0;
			pSys->UnlockRect();
		}
	}
	if (pSys) pSys->Release();
	pRT->Release();
	return bOk;
}

// ================================================================================================
// World test (--world NAME): loads a world .DAT from the game's resource trees the way a client
// joining a remote game does (CClientShell::DoLoadWorld, non-local branch: shared BSP + render data
// + blind object data, BindWorlds, poly textures, vis containers) and renders it with
// ILTClient::RenderCamera from fixed cameras. There is no server here, so the few server objects the
// renderer depends on are reproduced from the world's object list exactly as their game classes do:
//   WorldProperties   -> server con vars (WorldProperties::ReadProps) mirrored into the client's
//                        console the way CGameClientShell::ResetDynamicWorldProperties does
//   DemoSkyWorldModel -> sky world model object + SkyDef + sky object slot (ltengineobjects.cpp)
//   WorldModel & co   -> world model objects at their geometry's translation (se_InitWorldModel)
// ================================================================================================
struct DatProp
{
	uint8 m_Code;
	std::string m_String;
	LTVector m_Vec;
	float m_Float;
	bool m_Bool;
};

struct DatObject
{
	std::string m_Type;
	std::map<std::string, DatProp> m_Props;

	const DatProp *Get(const char *pName) const
	{
		std::map<std::string, DatProp>::const_iterator it = m_Props.find(pName);
		return it == m_Props.end() ? NULL : &it->second;
	}
	bool Has(const char *pName) const { return Get(pName) != NULL; }
	std::string Str(const char *pName) const { const DatProp *p = Get(pName); return p ? p->m_String : std::string(); }
	LTVector Vec(const char *pName) const { const DatProp *p = Get(pName); return p ? p->m_Vec : LTVector(0.0f, 0.0f, 0.0f); }
	float Real(const char *pName, float fDef = 0.0f) const { const DatProp *p = Get(pName); return p ? p->m_Float : fDef; }
	bool Bool(const char *pName, bool bDef = false) const { const DatProp *p = Get(pName); return p ? p->m_Bool : bDef; }
};

// The object list of a world file (format of LoadObjects, server/src/s_object.cpp).
static bool ReadDatObjects(ILTStream *pStream, uint32 nPos, std::vector<DatObject> &aObjects)
{
	pStream->SeekTo(nPos);
	uint32 nObjects = 0;
	*pStream >> nObjects;
	std::vector<char> aData;
	for (uint32 i = 0; i < nObjects && pStream->ErrorStatus() == LT_OK; ++i)
	{
		uint16 nObjDataLen;
		*pStream >> nObjDataLen;
		char szType[256];
		pStream->ReadString(szType, sizeof(szType));
		DatObject obj;
		obj.m_Type = szType;
		uint32 nProps = 0;
		*pStream >> nProps;
		for (uint32 k = 0; k < nProps && pStream->ErrorStatus() == LT_OK; ++k)
		{
			char szName[256];
			pStream->ReadString(szName, sizeof(szName));
			uint8 nCode;
			uint32 nFlags;
			uint16 nLen;
			*pStream >> nCode >> nFlags >> nLen;
			DatProp prop;
			prop.m_Code = nCode;
			prop.m_Vec.Init();
			prop.m_Float = 0.0f;
			prop.m_Bool = false;
			aData.assign((size_t)nLen + 2, 0);
			if (nCode == LT_PT_STRING)
			{
				pStream->ReadString(&aData[0], nLen);
				prop.m_String = &aData[0];
			}
			else
			{
				if (nLen)
					pStream->Read(&aData[0], nLen);
				switch (nCode)
				{
				case LT_PT_VECTOR: case LT_PT_COLOR: case LT_PT_ROTATION:
					if (nLen >= sizeof(LTVector)) memcpy(&prop.m_Vec, &aData[0], sizeof(LTVector));
					break;
				case LT_PT_REAL: case LT_PT_LONGINT: case LT_PT_FLAGS:
					if (nLen >= sizeof(float)) memcpy(&prop.m_Float, &aData[0], sizeof(float));
					break;
				case LT_PT_BOOL:
					prop.m_Bool = nLen && aData[0];
					break;
				}
			}
			obj.m_Props[szName] = prop;
		}
		aObjects.push_back(obj);
	}
	return pStream->ErrorStatus() == LT_OK;
}

// Independent scan of the render data (format of CD3D_RenderWorld/CD3D_RenderBlock::Load with the
// 32-bit child indices of the Win32 file), to check what the engine's loader must have consumed.
struct RenderDataInfo
{
	uint32 m_nBlocks, m_nSections, m_nTriangles, m_nLightmaps, m_nWorldModels, m_nEnd;
	std::vector<std::string> m_WorldModelNames;
};

static void SkipStream(ILTStream *pStream, uint32 nBytes) { pStream->SeekTo(pStream->GetPos() + nBytes); }

static void SkipGeometryPoly(ILTStream *pStream)
{
	uint8 nVerts = 0;
	*pStream >> nVerts;
	SkipStream(pStream, nVerts * sizeof(LTVector) + sizeof(LTVector) + sizeof(float));
}

static void ScanRenderWorld(ILTStream *pStream, RenderDataInfo &info, bool bTop)
{
	char szName[1024];
	uint32 nBlocks = 0;
	*pStream >> nBlocks;
	info.m_nBlocks += nBlocks;
	for (uint32 b = 0; b < nBlocks && pStream->ErrorStatus() == LT_OK; ++b)
	{
		SkipStream(pStream, 2 * sizeof(LTVector));
		uint32 nSections = 0;
		*pStream >> nSections;
		info.m_nSections += nSections;
		for (uint32 s = 0; s < nSections; ++s)
		{
			pStream->ReadString(szName, sizeof(szName));
			pStream->ReadString(szName, sizeof(szName));
			uint8 nShader;
			uint32 nTris, nW, nH, nSize;
			*pStream >> nShader >> nTris;
			pStream->ReadString(szName, sizeof(szName));
			*pStream >> nW >> nH >> nSize;
			SkipStream(pStream, nSize);
			if (nSize) ++info.m_nLightmaps;
		}
		uint32 nVerts = 0, nTris = 0, n = 0;
		*pStream >> nVerts;
		SkipStream(pStream, nVerts * 68);                     // SRBVertex
		*pStream >> nTris;
		SkipStream(pStream, nTris * 16);                      // 3 indices + poly index
		info.m_nTriangles += nTris;
		*pStream >> n;                                        // sky portals
		for (; n; --n) SkipGeometryPoly(pStream);
		*pStream >> n;                                        // occluders
		for (; n; --n) { SkipGeometryPoly(pStream); SkipStream(pStream, sizeof(uint32)); }
		*pStream >> n;                                        // light groups
		for (; n; --n)
		{
			uint16 nLen = 0;
			uint32 nData = 0, nSectionLMs = 0;
			*pStream >> nLen;
			SkipStream(pStream, nLen + sizeof(LTVector));
			*pStream >> nData;
			SkipStream(pStream, nData);
			*pStream >> nSectionLMs;
			for (; nSectionLMs; --nSectionLMs)
			{
				uint32 nSubLMs = 0;
				*pStream >> nSubLMs;
				for (; nSubLMs; --nSubLMs)
				{
					uint32 nSubData = 0;
					SkipStream(pStream, 4 * sizeof(uint32));
					*pStream >> nSubData;
					SkipStream(pStream, nSubData);
				}
			}
		}
		SkipStream(pStream, 1 + 2 * sizeof(uint32));         // child flags + two 32-bit child indices
	}
	uint32 nWorldModels = 0;
	*pStream >> nWorldModels;
	for (uint32 w = 0; w < nWorldModels && pStream->ErrorStatus() == LT_OK; ++w)
	{
		pStream->ReadString(szName, sizeof(szName));
		if (bTop)
		{
			info.m_WorldModelNames.push_back(szName);
			++info.m_nWorldModels;
		}
		ScanRenderWorld(pStream, info, false);
	}
}

struct WorldCamera
{
	std::string m_Name;
	LTVector m_Pos;
	LTVector m_Euler;   // pitch, yaw, roll (radians, as stored in the world file)
	float m_FovX, m_FovY;   // degrees
	bool m_bProps;      // the props scene is created in front of this camera before its shot
};

static void ConsoleF(const char *pFmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(buf, sizeof(buf), pFmt, ap);
	va_end(ap);
	c_CommandHandler(buf);
}

// WorldProperties::ReadProps (server con vars) -> CGameClientShell::ResetDynamicWorldProperties
// (client console), with the default game options (fog on: the client keeps its own FogEnable).
static void ApplyWorldProperties(const DatObject &wp, const LTVector &vWorldMin, const LTVector &vWorldMax)
{
	float fFarZ = 100000.0f;
	if (wp.Has("FarZ"))
		fFarZ = wp.Real("FarZ");
	float fClientFarZ = fFarZ;
	bool bFogEnable = wp.Bool("FogEnable");
	float fFogFarZ = wp.Real("FogFarZ");
	if (wp.Bool("ClampFarZ", true))
	{
		if (bFogEnable && ((fFogFarZ * 2.0f) < fFarZ))
			fClientFarZ = fFogFarZ * 2.0f;
		float fMaxFarZ = (vWorldMin - vWorldMax).Mag();
		if (fFarZ > fMaxFarZ)
			fClientFarZ = fMaxFarZ;
	}
	if ((int)fClientFarZ > 50)                        // CGameClientShell::SetFarZ
		ConsoleF("FarZ %d", (int)fClientFarZ);
	ConsoleF("AllSkyPortals %f", wp.Bool("AllSkyPortals") ? 1.0f : 0.0f);
	ConsoleF("FogNearZ %f", wp.Real("FogNearZ"));
	ConsoleF("FogFarZ %f", fFogFarZ);
	ConsoleF("LMAnimStatic %f", wp.Bool("LMAnimStatic") ? 1.0f : 0.0f);
	LTVector vFog = wp.Vec("FogColor");
	ConsoleF("FogR %f", vFog.x);
	ConsoleF("FogG %f", vFog.y);
	ConsoleF("FogB %f", vFog.z);
	ConsoleF("SkyFogEnable %f", wp.Bool("SkyFogEnable") ? 1.0f : 0.0f);
	ConsoleF("SkyFogNearZ %f", wp.Real("SkyFogNearZ"));
	ConsoleF("SkyFogFarZ %f", wp.Real("SkyFogFarZ"));
	ConsoleF("VFog %f", wp.Bool("VFog") ? 1.0f : 0.0f);
	ConsoleF("VFogMinY %f", wp.Real("VFogMinY"));
	ConsoleF("VFogMaxY %f", wp.Real("VFogMaxY"));
	ConsoleF("VFogDensity %f", wp.Real("VFogDensity"));
	ConsoleF("VFogMax %f", wp.Real("VFogMax"));
	ConsoleF("VFogMaxYVal %f", wp.Real("VFogMaxYVal"));
	ConsoleF("VFogMinYVal %f", wp.Real("VFogMinYVal"));
	ConsoleF("DrawAllModelShadows %f", wp.Real("DrawAllModelShadows"));
	// LightmapTFactor: "255 255 255 255" by default (WorldProperties constructor), "255 R G B" from
	// the property (A R G B; render_a's console var parses it into a D3DCOLOR)
	if (wp.Has("LightmapTFactor"))
	{
		LTVector v = wp.Vec("LightmapTFactor");
		ConsoleF("LightmapTFactor 255 %d %d %d", (int)(uint8)v.x, (int)(uint8)v.y, (int)(uint8)v.z);
	}
	else
		ConsoleF("LightmapTFactor 255 255 255 255");
}

// One world model object, placed like se_InitWorldModel does (object at the geometry's translation).
static LTObject *AddWorldModelObject(const char *pName, uint32 nFlags, uint32 nFlags2, uint16 nObjectID)
{
	ObjectCreateStruct ocs;
	ocs.Clear();
	ocs.m_ObjectType = OT_WORLDMODEL;
	ocs.m_Flags = nFlags;
	ocs.m_Flags2 = nFlags2;
	LTStrCpy(ocs.m_Filename, pName, sizeof(ocs.m_Filename));
	for (uint32 i = 0; i < world_bsp_client->NumWorldModels(); ++i)
	{
		const WorldData *pData = world_bsp_client->GetWorldModel(i);
		if (pData && pData->m_pValidBsp && stricmp(pData->m_pValidBsp->m_WorldName, pName) == 0)
		{
			ocs.m_Pos = pData->OriginalBSP()->m_WorldTranslation;
			break;
		}
	}
	InternalObjectSetup setup;
	setup.m_pSetup = &ocs;
	setup.m_Filename[0].m_FileType = FILE_CLIENTFILE;
	setup.m_Filename[0].m_pFilename = ocs.m_Filename;
	LTObject *pObject = NULL;
	if (g_pClientMgr->AddObjectToClientWorld(nObjectID, &setup, &pObject, true, true) != LT_OK)
		return NULL;
	return pObject;
}

struct WorldTestArgs
{
	std::string m_World;
	std::vector<WorldCamera> m_Cameras;   // --camera
	std::string m_PngPrefix;
	std::string m_Expect;                 // blocks,worldmodels,sections,end
	std::string m_DumpClass;              // --dump-class: print the properties of these objects ("*": all)
	std::string m_Model, m_Skins;         // the props scene's lit skeletal model (--world-model/--world-skin)
	std::string m_RenderStyles;           // its render styles (--world-rs, ';'-separated)
	bool m_bProps;                        // add the "props" shot (--no-props: only the world's own views)
	int m_nStarts;                        // GameStartPoint views (--starts, default 2)
	std::vector<std::string> m_Console;   // --console CMD: console commands after the world properties
	std::string m_RefImage;               // --ref JPG: the Windows client's view of the "reference" camera
	bool m_bPostFX;                       // post FX shots of the reference view (--no-postfx)
	float m_fEye;                         // eye height above a GameStartPoint
	int m_nFrames;
	bool m_bWarm;                         // --warm: d3d_Init precompiled every shader the frames need (R15)
	bool m_bCold;                         // --cold: no saved keys, the frames compile the fixed-function shaders
};

// LightGroup (LightGroup::ReadProp / UpdateClients -> CLightGroupFXMgr::ChangeLGColor): the group's
// colour in the lightmaps is scaled by StartColor/255, or by 0 when it starts off.
static bool ApplyLightGroup(const DatObject &o)
{
	uint32 nID = 0;
	ilt_client->GetLightGroupID(o.Str("Name").c_str(), &nID);
	LTVector vAdj(0.0f, 0.0f, 0.0f);
	if (o.Bool("StartOn", true))
		vAdj = o.Has("StartColor") ? o.Vec("StartColor") / 255.0f : LTVector(1.0f, 1.0f, 1.0f);
	LTVector vBase;
	if (ilt_client->GetLightGroupColor(nID, &vBase) != LT_OK)
		return false;
	LTVector vNew(vBase.x * vAdj.x, vBase.y * vAdj.y, vBase.z * vAdj.z);
	return ilt_client->SetLightGroupColor(nID, vNew) == LT_OK;
}

// ---- props scene: one object of each kind render_a draws in a game, in front of a camera --------
// (models with render styles and projected shadows, sprites, particles, a poly grid, lines; the
// shot also turns on the screen glow). The objects are set up through ILTClient the way the
// game's special FX classes do (PolyGridFX, ParticleSystemFX, the character / weapon models).
static LTVector PropsPos(const WorldCamera &c, float fEye, float fForward, float fRight, float fUp)
{
	LTRotation rYaw(0.0f, c.m_Euler.y, 0.0f);
	return c.m_Pos - LTVector(0.0f, fEye, 0.0f) + rYaw.Forward() * fForward + rYaw.Right() * fRight + LTVector(0.0f, fUp, 0.0f);
}

static HLOCALOBJ PropsModel(const char *pModel, const char *pSkins, const char *pRenderStyle, const LTVector &vPos,
	const LTRotation &rRot, uint32 nFlags)
{
	ObjectCreateStruct ocs;
	ocs.Clear();
	ocs.m_ObjectType = OT_MODEL;
	ocs.m_Flags = nFlags;
	LTStrCpy(ocs.m_Filename, pModel, sizeof(ocs.m_Filename));
	std::string rest = pSkins ? pSkins : "";
	for (int k = 0; k < MAX_MODEL_TEXTURES && !rest.empty(); ++k)
	{
		size_t p = rest.find(';');
		LTStrCpy(ocs.m_SkinNames[k], rest.substr(0, p).c_str(), sizeof(ocs.m_SkinNames[k]));
		rest = p == std::string::npos ? std::string() : rest.substr(p + 1);
	}
	rest = pRenderStyle ? pRenderStyle : "";
	for (int k = 0; k < MAX_MODEL_RENDERSTYLES && !rest.empty(); ++k)
	{
		size_t p = rest.find(';');
		LTStrCpy(ocs.m_RenderStyleNames[k], rest.substr(0, p).c_str(), sizeof(ocs.m_RenderStyleNames[k]));
		rest = p == std::string::npos ? std::string() : rest.substr(p + 1);
	}
	ocs.m_Pos = vPos;
	ocs.m_Rotation = rRot;
	return ilt_client->CreateObject(&ocs);
}

// A volume effect like SnowFX's rain airspaces (OT_VOLUMEEFFECT, dynamic particles: the object fills
// the engine's vertex buffer with one triangle per streak, SnowFXFillVertexBuffer's layout).
struct PropsVolumeVertex
{
	float x, y, z;
	uint32 color;
	float u, v;
};

struct PropsVolume
{
	LTVector m_vPos, m_vDims;
	uint32 m_nParticles;
};

static bool PropsVolumeFill(void *pUser, void *pVertexBufferData, void *, uint32 nVBNumVerts, uint32 nPrevFilledVerts,
	uint32 &nNumFilledVerts)
{
	const PropsVolume *pVol = (const PropsVolume *)pUser;
	PropsVolumeVertex *pVert = (PropsVolumeVertex *)pVertexBufferData;
	uint32 nTris = nVBNumVerts / 3, nPrev = nPrevFilledVerts / 3;
	if (nTris > pVol->m_nParticles - nPrev)
		nTris = pVol->m_nParticles - nPrev;
	for (uint32 i = nPrev; i < nPrev + nTris; ++i)
	{
		// deterministic pseudo-random streak positions inside the volume
		uint32 h = i * 2654435761u;
		float fx = ((h & 0x3FF) / 1023.0f) * 2.0f - 1.0f, fy = (((h >> 10) & 0x3FF) / 1023.0f) * 2.0f - 1.0f;
		float fz = (((h >> 20) & 0x3FF) / 1023.0f) * 2.0f - 1.0f;
		LTVector p(pVol->m_vPos.x + fx * pVol->m_vDims.x, pVol->m_vPos.y + fy * pVol->m_vDims.y, pVol->m_vPos.z + fz * pVol->m_vDims.z);
		const float fSize = 6.0f;
		const uint32 nColor = 0xC0FFFFFF;
		PropsVolumeVertex v[3] = { { p.x - 0.5f, p.y + fSize, p.z, nColor, 0.0f, -1.0f },
			{ p.x - 0.5f, p.y - fSize, p.z, nColor, 0.0f, 1.0f }, { p.x + 0.5f, p.y - fSize, p.z, nColor, 2.0f, 1.0f } };
		memcpy(pVert, v, sizeof(v));
		pVert += 3;
	}
	nNumFilledVerts = nTris * 3;
	return nPrev + nTris == pVol->m_nParticles;
}

// CA_PROPS=model,envmap,translucent,sprite,particles,polygrid,lines,volume,glow selects a subset (debugging).
static bool PropOn(const char *pName)
{
	const char *pList = getenv("CA_PROPS");
	return !pList || strstr(pList, pName) != NULL;
}

// Returns the number of objects created; nWanted = the number asked for.
static int CreatePropsScene(const WorldCamera &c, const WorldTestArgs &a, int &nWanted)
{
	int nOk = 0;
	nWanted = 0;
	const LTRotation rFacing(0.0f, c.m_Euler.y + MATH_PI, 0.0f);
	const LTRotation rSide(0.0f, c.m_Euler.y + MATH_PI * 0.5f, 0.0f);
	ObjectCreateStruct ocs;
	if (PropOn("model"))
	{
		// a character body (skeletal, lit by the world's light grid, projected shadow); character
		// models have their origin at the centre of their dims, so the object stands 45 above the floor
		++nWanted;
		HLOCALOBJ h = PropsModel(a.m_Model.c_str(), a.m_Skins.c_str(), a.m_RenderStyles.c_str(),
			PropsPos(c, a.m_fEye, 150.0f, 0.0f, 45.0f), rFacing, FLAG_VISIBLE | FLAG_SHADOW);
		LTVector vDims(0.0f, 0.0f, 0.0f);
		if (h)
		{
			// the character's object dims (the player object's, as the server gives them): the
			// projected shadow sizes its texture window from them
			ilt_client->Physics()->GetObjectDims(h, &vDims);
			LTVector vCharDims(24.0f, 53.0f, 24.0f);
			ilt_client->Physics()->SetObjectDims(h, &vCharDims, 0);
		}
		Check("props-model", h != NULL, "%s skins %s render styles %s (FLAG_SHADOW, dims %.0f %.0f %.0f -> 24 53 24)",
			a.m_Model.c_str(), a.m_Skins.c_str(), a.m_RenderStyles.c_str(), vDims.x, vDims.y, vDims.z);
		// projected model shadows for every FLAG_SHADOW model (the in-game shadow option; Cabin
		// Fever's WorldProperties leave DrawAllModelShadows 0): shadow texture, BLURSHADOW.PSH blur,
		// projection onto the world
		ConsoleF("DrawAllModelShadows 1");
		nOk += h != NULL;
	}
	if (PropOn("envmap"))
	{
		// a weapon with the two-pass environment map render style (TEXFX env map in skin 1)
		++nWanted;
		HLOCALOBJ h = PropsModel("GUNS_M_HH\\HH_AR_M4A1_SH.LTB", "GUNS_T_HH\\HH_M4A1.DTX;TEXFX\\ENVMAP\\GLOBAL007.DTX",
			"RS\\ENVMAP.LTB", PropsPos(c, a.m_fEye, 105.0f, -40.0f, 75.0f), rSide, FLAG_VISIBLE);
		Check("props-envmap", h != NULL, "HH_AR_M4A1_SH.LTB with RS\\ENVMAP.LTB");
		nOk += h != NULL;
	}
	if (PropOn("translucent"))
	{
		++nWanted;
		HLOCALOBJ h = PropsModel("GUNS_M_HH\\HH_AR_M4A1_SH.LTB", "GUNS_T_HH\\HH_M4A1.DTX", "RS\\TRANSLUCENT.LTB",
			PropsPos(c, a.m_fEye, 105.0f, -40.0f, 50.0f), rSide, FLAG_VISIBLE);
		if (h)
			ilt_client->SetObjectColor(h, 1.0f, 1.0f, 1.0f, 0.5f);
		Check("props-translucent", h != NULL, "HH_AR_M4A1_SH.LTB with RS\\TRANSLUCENT.LTB, alpha 0.5");
		nOk += h != NULL;
	}
	if (PropOn("sprite"))
	{
		++nWanted;
		ocs.Clear();
		ocs.m_ObjectType = OT_SPRITE;
		ocs.m_Flags = FLAG_VISIBLE | FLAG_NOLIGHT;
		ocs.m_Flags2 = FLAG2_ADDITIVE;
		LTStrCpy(ocs.m_Filename, "FX\\LIGHTCORONA\\BLUE_CORONA.SPR", sizeof(ocs.m_Filename));
		ocs.m_Pos = PropsPos(c, a.m_fEye, 170.0f, 55.0f, 110.0f);
		ocs.m_Scale.Init(0.4f, 0.4f, 0.4f);
		HLOCALOBJ h = ilt_client->CreateObject(&ocs);
		Check("props-sprite", h != NULL, "FX\\LIGHTCORONA\\BLUE_CORONA.SPR, additive");
		nOk += h != NULL;
	}
	if (PropOn("particles"))
	{
		// a particle system (ParticleSystemFX: SetupParticleSystem + AddParticles)
		++nWanted;
		ocs.Clear();
		ocs.m_ObjectType = OT_PARTICLESYSTEM;
		ocs.m_Flags = FLAG_VISIBLE | FLAG_UPDATEUNSEEN | FLAG_FOGDISABLE;
		ocs.m_Pos = PropsPos(c, a.m_fEye, 130.0f, 60.0f, 40.0f);
		HLOCALOBJ h = ilt_client->CreateObject(&ocs);
		bool bOk = h && ilt_client->SetupParticleSystem(h, "FX\\SMOKE\\SMOKE_ICE.DTX", 0.0f, 0, 4.0f) == LT_OK;
		if (bOk)
		{
			LTVector vMinOff(-20.0f, -20.0f, -20.0f), vMaxOff(20.0f, 20.0f, 20.0f), vVel(0.0f, 0.0f, 0.0f);
			LTVector vMinCol(180.0f, 120.0f, 60.0f), vMaxCol(255.0f, 220.0f, 160.0f);
			ilt_client->AddParticles(h, 150, &vMinOff, &vMaxOff, &vVel, &vVel, &vMinCol, &vMaxCol, 1000.0f, 1000.0f);
			ilt_client->SetObjectColor(h, 1.0f, 1.0f, 1.0f, 0.8f);
		}
		Check("props-particles", bOk, "150 particles, FX\\SMOKE\\SMOKE_ICE.DTX");
		nOk += bOk;
	}
	if (PropOn("polygrid"))
	{
		// a poly grid (PolyGridFX::CreateObject: heights + colour table, sprite surface + env map)
		++nWanted;
		ocs.Clear();
		ocs.m_ObjectType = OT_POLYGRID;
		ocs.m_Flags = FLAG_VISIBLE;
		ocs.m_Pos = PropsPos(c, a.m_fEye, 95.0f, 35.0f, 3.0f);
		HLOCALOBJ h = ilt_client->CreateObject(&ocs);
		bool bOk = h && ilt_client->SetupPolyGrid(h, 32, 32, PG_FRESNEL | PG_NOBACKFACECULL, NULL);
		if (bOk)
		{
			char *pHeights = NULL;
			PGColor *pColors = NULL;
			uint32 nW = 0, nH = 0;
			bOk = ilt_client->GetPolyGridInfo(h, &pHeights, &nW, &nH, &pColors) == LT_OK && pHeights && pColors;
			for (uint32 y = 0; bOk && y < nH; ++y)
				for (uint32 x = 0; x < nW; ++x)
					pHeights[y * nW + x] = (char)(int)(100.0f * sinf(x * 0.6f) * cosf(y * 0.45f));
			for (int k = 0; bOk && k < 256; ++k)
			{
				pColors[k].x = (float)(k / 2);
				pColors[k].y = (float)(64 + k / 3);
				pColors[k].z = 255.0f;
				pColors[k].a = 255.0f;
			}
			bOk = bOk && ilt_client->SetPolyGridTexture(h, "FX\\TEST\\WATERTEST2.SPR") == LT_OK;
			ilt_client->SetPolyGridTextureInfo(h, 0.1f, 0.05f, 1.0f, 1.0f, 0.5f, 0.1f);
			ilt_client->SetPolyGridEnvMap(h, "TEXFX\\ENVMAP\\GLOBAL007.DTX");
			ilt_client->SetObjectColor(h, 1.0f, 1.0f, 1.0f, 0.8f);
			LTVector vDims(45.0f, 6.0f, 35.0f);
			ilt_client->Physics()->SetObjectDims(h, &vDims, 0);
		}
		Check("props-polygrid", bOk, "32x32 heights, WATERTEST2.SPR surface, GLOBAL007.DTX env map, fresnel");
		nOk += bOk;
	}
	if (PropOn("lines"))
	{
		// a line system (RGB axes)
		++nWanted;
		ocs.Clear();
		ocs.m_ObjectType = OT_LINESYSTEM;
		ocs.m_Flags = FLAG_VISIBLE;
		ocs.m_Pos = PropsPos(c, a.m_fEye, 110.0f, -55.0f, 15.0f);
		HLOCALOBJ h = ilt_client->CreateObject(&ocs);
		int nLines = 0;
		for (int k = 0; h && k < 3; ++k)
		{
			LTLine line;
			memset(&line, 0, sizeof(line));
			line.m_Points[1].m_Pos.Init(k == 0 ? 30.0f : 0.0f, k == 1 ? 30.0f : 0.0f, k == 2 ? 30.0f : 0.0f);
			for (int e = 0; e < 2; ++e)
			{
				line.m_Points[e].r = k == 0 ? 1.0f : 0.0f;
				line.m_Points[e].g = k == 1 ? 1.0f : 0.0f;
				line.m_Points[e].b = k == 2 ? 1.0f : 0.0f;
				line.m_Points[e].a = 1.0f;
			}
			nLines += ilt_client->AddLine(h, &line) != NULL;
		}
		Check("props-lines", nLines == 3, "%d lines", nLines);
		nOk += nLines == 3;
	}
	if (PropOn("volume"))
	{
		// rain streaks (SnowVolume "Rain_Effector": FX\Weather\64X_Rain01.dtx, unlit, translucent)
		++nWanted;
		static PropsVolume s_Volume;
		s_Volume.m_vPos = PropsPos(c, a.m_fEye, 160.0f, -20.0f, 100.0f);
		s_Volume.m_vDims.Init(60.0f, 60.0f, 20.0f);
		s_Volume.m_nParticles = 600;
		ocs.Clear();
		ocs.m_ObjectType = OT_VOLUMEEFFECT;
		ocs.m_Flags = FLAG_VISIBLE;
		ocs.m_Flags2 = FLAG2_FORCETRANSLUCENT;
		ocs.m_Pos = s_Volume.m_vPos;
		ocs.m_Rotation.Init();
		HLOCALOBJ h = ilt_client->CreateObject(&ocs);
		VolumeEffectInfo vei;
		memset(&vei, 0, sizeof(vei));
		vei.m_EffectType = VolumeEffectInfo::kDynamicParticles;
		vei.m_Dims = s_Volume.m_vDims;
		vei.m_DPPrimitive = VolumeEffectInfo::kTrilist;
		vei.m_DPLighting = VolumeEffectInfo::kNone;
		vei.m_DPLightConstant = 0xFFFFFFFF;
		vei.m_DPSaturate = false;
		vei.m_DPTextureName = "FX\\Weather\\64X_Rain01.dtx";
		vei.m_DPUserData = &s_Volume;
		vei.m_DPUpdateFn = &PropsVolumeFill;
		bool bOk = h && ilt_client->SetupVolumeEffect(h, vei);
		Check("props-volume", bOk, "OT_VOLUMEEFFECT, 600 dynamic rain streaks (SnowFX layout), FX\\Weather\\64X_Rain01.dtx");
		nOk += bOk;
	}
	// the screen glow post pass (glow-mapped render styles + RS\GLOW.LTB default)
	if (PropOn("glow"))
		ConsoleF("ScreenGlowEnable 1");
	return nOk;
}

// Compares wall patches of the back buffer with the reference screenshot (mean colour per patch,
// away from the HUD, the weapon and the windows, whose outside view needs the game's client FX).
static bool CompareWithReference(const std::string &refPath, std::string &report)
{
	IDirect3DDevice9 *pDev = r_GetRenderStruct()->GetD3DDevice();
	std::vector<char> file;
	if (FILE *f = fopen(refPath.c_str(), "rb"))
	{
		char buf[65536];
		size_t n;
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
			file.insert(file.end(), buf, buf + n);
		fclose(f);
	}
	if (file.empty())
	{
		report = "can't read " + refPath;
		return false;
	}
	IDirect3DSurface9 *pRT = NULL, *pOurs = NULL, *pRef = NULL;
	pDev->GetRenderTarget(0, &pRT);
	D3DSURFACE_DESC desc;
	pRT->GetDesc(&desc);
	bool bOk = SUCCEEDED(pDev->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &pOurs, NULL)) &&
		SUCCEEDED(pDev->GetRenderTargetData(pRT, pOurs)) &&
		SUCCEEDED(pDev->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &pRef, NULL)) &&
		SUCCEEDED(D3DXLoadSurfaceFromFileInMemory(pRef, NULL, NULL, &file[0], (UINT)file.size(), NULL, D3DX_FILTER_NONE, 0, NULL));
	static const int kBoxes[][4] = { { 120, 100, 260, 600 }, { 500, 100, 640, 600 }, { 700, 100, 850, 430 }, { 1160, 200, 1270, 600 } };
	const int kTolerance = 8;
	char line[160];
	int nWorst = 0;
	D3DLOCKED_RECT lo, lr;
	if (bOk && SUCCEEDED(pOurs->LockRect(&lo, NULL, D3DLOCK_READONLY)) && SUCCEEDED(pRef->LockRect(&lr, NULL, D3DLOCK_READONLY)))
	{
		for (size_t b = 0; b < sizeof(kBoxes) / sizeof(kBoxes[0]); ++b)
		{
			double sum[2][3] = { { 0, 0, 0 }, { 0, 0, 0 } };
			int n = 0;
			for (int y = kBoxes[b][1]; y < kBoxes[b][3]; ++y)
				for (int x = kBoxes[b][0]; x < kBoxes[b][2]; ++x, ++n)
					for (int k = 0; k < 2; ++k)
					{
						uint32 c = ((const uint32 *)((const uint8 *)(k ? lr.pBits : lo.pBits) + y * (k ? lr.Pitch : lo.Pitch)))[x];
						sum[k][0] += (c >> 16) & 0xFF;
						sum[k][1] += (c >> 8) & 0xFF;
						sum[k][2] += c & 0xFF;
					}
			int m[2][3];
			for (int k = 0; k < 2; ++k)
				for (int ch = 0; ch < 3; ++ch)
				{
					m[k][ch] = (int)(sum[k][ch] / n + 0.5);
				}
			for (int ch = 0; ch < 3; ++ch)
				nWorst = LTMAX(nWorst, abs(m[0][ch] - m[1][ch]));
			snprintf(line, sizeof(line), "%s(%d,%d %dx%d) %d/%d/%d vs %d/%d/%d", b ? "; " : "", kBoxes[b][0], kBoxes[b][1],
				kBoxes[b][2] - kBoxes[b][0], kBoxes[b][3] - kBoxes[b][1], m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2]);
			report += line;
		}
		pOurs->UnlockRect();
		pRef->UnlockRect();
	}
	else
		bOk = false;
	snprintf(line, sizeof(line), " - worst channel difference %d (tolerance %d)", nWorst, kTolerance);
	report += line;
	if (pRef) pRef->Release();
	if (pOurs) pOurs->Release();
	pRT->Release();
	return bOk && nWorst <= kTolerance;
}

static bool RenderWorldFrame(HLOCALOBJ hCamera, float fFrameTime)
{
	LTRGB clear = { 0, 0, 0, 0 };
	ilt_client->ClearScreen(NULL, CLEARSCREEN_SCREEN | CLEARSCREEN_RENDER, &clear);
	if (ilt_client->Start3D() != LT_OK)
		return false;
	LTRESULT r = ilt_client->RenderCamera(hCamera, fFrameTime);
	ilt_client->End3D(END3D_CANDRAWCONSOLE);
	return r == LT_OK;
}

// ================================================================================================
// Post FX: the game's full-screen effects through the engine (render_b ILTDrawPrim effect path,
// ltrendermgr render targets, render_a LTEffectImpl, d3d9metal's ported .fx): what
// CGameClientShell::InitShader / RenderCamera and CShaderMgr do for the bloom option and the
// black-and-white (death) effect. The engine asks the client shell for the effect parameters
// (IClientShell::OnEffectShaderSetParams); this one answers like CShaderMgr.
// ================================================================================================
enum { kFX_Blank = 0, kFX_Saturate = 4, kFX_Bloom = 5, kFX_BlackWhite = 6, kScene_Bloom = 4 };

class CPostFXShell : public IClientShellStub
{
public:
	declare_interface(CPostFXShell);
	float m_fBlackAndWhite;
	float m_vViewport[2];
	CPostFXShell() : m_fBlackAndWhite(1.0f) { m_vViewport[0] = m_vViewport[1] = 0.0f; }
	virtual LTRESULT OnTouchNotify(HOBJECT, const CollisionInfo *, float) { return LT_OK; }
	virtual void SetServerVar(const char *, const char *, const char *, const char *, const char *, const char *, const char *,
		const char *, const char *) {}
	virtual void SetXignCodeInstance(IXignCodeInstance *) {}
	virtual IXignCodeInstance *GetXignCodeInstance() { return NULL; }
	virtual void OnEffectShaderSetParams(LTEffectShader *pEffect, CRenderStyle *, HOBJECT, uint32 nPass, const LTShaderDeviceState &)
	{
		switch (pEffect->GetID())
		{
		case kFX_Saturate:
			pEffect->SetTechnique("Saturate");
			pEffect->SetFloat("Desat", 1.0f);           // PureSaturate (default 1.0)
			pEffect->SetTextureRT("tRTTexture", (HRENDERTARGET)0);
			break;
		case kFX_BlackWhite:
			pEffect->SetTechnique("TShader");
			pEffect->SetTextureRT("SrcMap", (HRENDERTARGET)0);
			pEffect->SetFloat("Alpha", m_fBlackAndWhite);
			break;
		case kFX_Bloom:
			pEffect->SetFloatArray("vViewportSize", m_vViewport, 2);
			pEffect->SetTechnique("Bloom");
			switch (nPass)
			{
			case 0: pEffect->SetTextureRT("SceneMap", (HRENDERTARGET)4); break;
			case 1: pEffect->SetTextureRT("DownsampleMap", (HRENDERTARGET)1); break;
			case 2: pEffect->SetTextureRT("HBlurMap", (HRENDERTARGET)2); break;
			case 3:
				pEffect->SetTextureRT("SceneMap", (HRENDERTARGET)4);
				pEffect->SetTextureRT("FinalBlurMap", (HRENDERTARGET)3);
				break;
			}
			break;
		}
	}
};

struct PostFX
{
	CPostFXShell m_Shell;
	LT_POLYFT4 m_Poly, m_PolyBloom;
	bool m_bReady;
};

static void PostFXQuad(LT_POLYFT4 &poly, float l, float t, float r, float b)
{
	memset(&poly, 0, sizeof(poly));
	float x[4] = { l, r, r, l }, y[4] = { t, t, b, b }, u[4] = { 0, 1, 1, 0 }, v[4] = { 0, 0, 1, 1 };
	for (int i = 0; i < 4; ++i)
	{
		poly.verts[i].x = x[i];
		poly.verts[i].y = y[i];
		poly.verts[i].z = 0.0f;
		poly.verts[i].u = u[i];
		poly.verts[i].v = v[i];
	}
	poly.rgba.r = poly.rgba.g = poly.rgba.b = poly.rgba.a = 255;
}

// CShaderMgr::Init + CGameClientShell::InitShader (the effects the shots use)
static bool InitPostFX(PostFX &fx)
{
	uint32 nW = g_RMode.m_Width, nH = g_RMode.m_Height;
	fx.m_Shell.m_vViewport[0] = (float)nW;
	fx.m_Shell.m_vViewport[1] = (float)nH;
	PostFXQuad(fx.m_Poly, -0.05f, -0.05f, (float)nW, (float)nH);
	PostFXQuad(fx.m_PolyBloom, -1.0f, 1.0f, 1.0f, -1.0f);   // as CShaderMgr::Restore leaves it (OnRenderInit): v = 0 at the top
	bool bOk = ilt_rendermgr != NULL;
	bOk = bOk && ilt_rendermgr->CreateRenderTarget(nW, nH, RTFMT_X8R8G8B8, STFMT_UNKNOWN, (HRENDERTARGET)0) == LT_OK;
	for (int i = 1; i <= 3; ++i)
		bOk = bOk && ilt_rendermgr->CreateRenderTarget(nW / 4, nH / 4, RTFMT_X8R8G8B8, STFMT_UNKNOWN, (HRENDERTARGET)i) == LT_OK;
	bOk = bOk && ilt_rendermgr->CreateRenderTarget(nW, nH, RTFMT_X8R8G8B8, STFMT_UNKNOWN, (HRENDERTARGET)kScene_Bloom) == LT_OK;
	D3DVERTEXELEMENT9 decl[] = { { 0, 0, 2, 0, 0, 0 }, { 0xFF, 0, 17, 0, 0, 0 } };   // decl_FocusBlur
	struct { const char *file; int id; } fxs[] = { { "Shaders\\Fullscreen\\Saturate.fx", kFX_Saturate },
		{ "Shaders\\Fullscreen\\bloom.fx", kFX_Bloom }, { "Shaders\\Fullscreen\\BlackAndWhite.fx", kFX_BlackWhite } };
	for (size_t i = 0; bOk && i < sizeof(fxs) / sizeof(fxs[0]); ++i)
		bOk = ilt_rendermgr->AddEffectShader(fxs[i].file, fxs[i].id, (const uint32 *)decl, sizeof(decl), NO_EFFECT_POOL) == LT_OK &&
			ilt_rendermgr->GetEffectShader(fxs[i].id) != NULL;
	// the client shell the engine asks for effect parameters
	CInterfaceDatabase::AddAPI(&fx.m_Shell, "IClientShell.Default", IClientShell::_IClientShell_VERSION_);
	fx.m_bReady = bOk;
	return bOk;
}

static void TermPostFX(PostFX &fx)
{
	CInterfaceDatabase::RemoveAPI(&fx.m_Shell, "IClientShell.Default");
}

static void PostFXDraw(HLOCALOBJ hCamera, LT_POLYFT4 &poly, int nPass, int nEffect, bool bScreen, bool bModAlpha)
{
	ilt_drawprim->SetTransformType(bScreen ? DRAWPRIM_TRANSFORM_SCREEN : DRAWPRIM_TRANSFORM_WORLD);
	ilt_drawprim->SetColorOp(DRAWPRIM_MODULATE);
	ilt_drawprim->SetAlphaBlendMode(bModAlpha ? DRAWPRIM_BLEND_MOD_SRCALPHA : DRAWPRIM_NOBLEND);
	ilt_drawprim->SetZBufferMode(DRAWPRIM_NOZ);
	ilt_drawprim->SetAlphaTestMode(DRAWPRIM_NOALPHATEST);
	ilt_drawprim->SetClipMode(DRAWPRIM_FASTCLIP);
	ilt_drawprim->SetFillMode(DRAWPRIM_FILL);
	ilt_drawprim->SetCullMode(DRAWPRIM_CULL_NONE);
	ilt_drawprim->SetCamera(hCamera);
	ilt_drawprim->SetEffectShaderPass(nPass);
	ilt_drawprim->SetEffectShaderID(nEffect);
	ilt_drawprim->DrawPrim(&poly, 1);
}

// One frame of CGameClientShell::RenderCamera with the bloom option (bEnableBloom) or the
// black-and-white effect (m_bBlackAndWhite), CShaderMgr's calls in the same order.
static bool RenderPostFXFrame(PostFX &fx, HLOCALOBJ hCamera, bool bBloom)
{
	LTRGB clear = { 0, 0, 0, 0 };
	ilt_client->ClearScreen(NULL, CLEARSCREEN_SCREEN | CLEARSCREEN_RENDER, &clear);
	if (ilt_client->Start3D() != LT_OK)
		return false;
	LTRESULT r = ilt_client->RenderCamera(hCamera, 1.0f / 60.0f);
	ilt_client->StartOptimized2D();
	ilt_rendermgr->StretchRectRenderTargetFromBackBuffer((HRENDERTARGET)0);
	if (bBloom)
	{
		ilt_rendermgr->StoreDefaultRenderTarget();
		ilt_rendermgr->StoreDefaultRenderTarget();                      // SetCustomSceneRT
		ilt_rendermgr->InstallRenderTarget((HRENDERTARGET)kScene_Bloom);
		PostFXDraw(hCamera, fx.m_Poly, 0, kFX_Saturate, true, false);    // RenderEffectShader(SATURATE)
		ilt_rendermgr->InstallRenderTarget((HRENDERTARGET)1);           // SetEffectShader(BLOOM)
		PostFXDraw(hCamera, fx.m_PolyBloom, 0, kFX_Bloom, false, false);
		ilt_rendermgr->InstallRenderTarget((HRENDERTARGET)2);
		ilt_drawprim->SetEffectShaderPass(1);
		ilt_drawprim->DrawPrim(&fx.m_PolyBloom, 1);
		ilt_rendermgr->InstallRenderTarget((HRENDERTARGET)3);
		ilt_drawprim->SetEffectShaderPass(2);
		ilt_drawprim->DrawPrim(&fx.m_PolyBloom, 1);
		ilt_rendermgr->RestoreDefaultRenderTarget();
		ilt_drawprim->SetEffectShaderPass(3);                            // RenderEffectShader(BLOOM)
		ilt_drawprim->DrawPrim(&fx.m_PolyBloom, 1);
	}
	else
	{
		PostFXDraw(hCamera, fx.m_Poly, 0, kFX_Saturate, true, false);    // RenderEffectShader(SATURATE)
		ilt_drawprim->SetAlphaBlendMode(DRAWPRIM_BLEND_MOD_SRCALPHA);   // RenderEffectShader(BLACKWHITE)
		ilt_drawprim->SetEffectShaderPass(0);
		ilt_drawprim->SetEffectShaderID(kFX_BlackWhite);
		ilt_drawprim->DrawPrim(&fx.m_Poly, 1);
	}
	ilt_drawprim->SetEffectShaderID(kFX_Blank);
	ilt_drawprim->SetEffectShaderPass(-1);
	ilt_rendermgr->RestoreDefaultRenderTarget();
	ilt_client->EndOptimized2D();
	ilt_client->End3D(END3D_CANDRAWCONSOLE);
	return r == LT_OK;
}

// mean colour and mean channel spread (|R-G| + |G-B|) of the back buffer
static bool BackBufferStats(double &fMean, double &fSpread)
{
	IDirect3DDevice9 *pDev = r_GetRenderStruct()->GetD3DDevice();
	IDirect3DSurface9 *pRT = NULL, *pSys = NULL;
	pDev->GetRenderTarget(0, &pRT);
	D3DSURFACE_DESC desc;
	pRT->GetDesc(&desc);
	bool bOk = SUCCEEDED(pDev->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &pSys, NULL)) &&
		SUCCEEDED(pDev->GetRenderTargetData(pRT, pSys));
	D3DLOCKED_RECT lr;
	double sum = 0.0, spread = 0.0;
	if (bOk && SUCCEEDED(pSys->LockRect(&lr, NULL, D3DLOCK_READONLY)))
	{
		for (uint32 y = 0; y < desc.Height; ++y)
			for (uint32 x = 0; x < desc.Width; ++x)
			{
				uint32 c = ((const uint32 *)((const uint8 *)lr.pBits + y * lr.Pitch))[x];
				int r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
				sum += (r + g + b) / 3.0;
				spread += abs(r - g) + abs(g - b);
			}
		pSys->UnlockRect();
	}
	double n = (double)desc.Width * desc.Height;
	fMean = sum / n;
	fSpread = spread / n;
	if (pSys) pSys->Release();
	pRT->Release();
	return bOk;
}

static bool SaveBackBuffer(const char *pPath, uint32 &nNonBlack, uint32 &nColors);


bool d3d_MacSaveShaderKeys();             // render_a common_init.cpp (R15), called by d3d_Term

static int RunWorldTest(const WorldTestArgs &a)
{
	// ---- the device render_a picked (R1: ZBitDepth 32 falls back to D24S8 like on Windows) ----
	g_Device.ListDeviceCaps();
	uint32 nZBits = 0, nStencilBits = 0;
	d3d_GetDepthStencilBits(g_Device.GetExtraDevCaps()->m_DepthStencilBufferFormat, nZBits, nStencilBits);
	Check("depth-stencil", nZBits == 24 && nStencilBits == 8 && g_Device.GetExtraDevCaps()->m_bHasStencilBuffer,
		"ZBuffer Depth: %u, Device Depth: %u, stencil buffer %s", (unsigned)nZBits, (unsigned)nStencilBits,
		g_Device.GetExtraDevCaps()->m_bHasStencilBuffer ? "yes" : "no");

	// ---- load (CClientShell::DoLoadWorld, non-local) -----------------------------------------
	CClientShell *pShell = new CClientShell;
	pShell->Init(GAMEMODE_NONE);
	g_pClientMgr->m_pCurShell = pShell;

	FileRef ref;
	ref.m_FileType = FILE_ANYFILE;
	ref.m_pFilename = a.m_World.c_str();
	ILTStream *pStream = client_file_mgr->OpenFile(&ref);
	Check("world-file", pStream != NULL, "%s: %s (%u bytes)", a.m_World.c_str(), pStream ? "opened" : "not found",
		pStream ? (unsigned)pStream->GetLen() : 0u);
	if (!pStream)
		return 1;

	uint32 nVersion = 0, nObjectPos = 0, nBlindPos = 0, nLightGridPos = 0, nCollisionPos = 0, nBlockerPos = 0, nRenderPos = 0;
	pStream->SeekTo(0);
	bool bHeader = IWorldSharedBSP::ReadWorldHeader(pStream, nVersion, nObjectPos, nBlindPos, nLightGridPos, nCollisionPos,
		nBlockerPos, nRenderPos);
	RenderDataInfo info;
	memset(&info.m_nBlocks, 0, sizeof(uint32) * 6);
	if (bHeader)
	{
		pStream->SeekTo(nRenderPos);
		ScanRenderWorld(pStream, info, true);
		info.m_nEnd = pStream->GetPos();
	}
	Check("world-data", bHeader && pStream->ErrorStatus() == LT_OK,
		"version %u, render data at %u: %u blocks, %u world models, %u sections, %u triangles, %u lightmaps, ends at %u",
		(unsigned)nVersion, (unsigned)nRenderPos, (unsigned)info.m_nBlocks, (unsigned)info.m_nWorldModels,
		(unsigned)info.m_nSections, (unsigned)info.m_nTriangles, (unsigned)info.m_nLightmaps, (unsigned)info.m_nEnd);
	if (!a.m_Expect.empty())
	{
		unsigned eb = 0, ew = 0, es = 0, ee = 0;
		sscanf(a.m_Expect.c_str(), "%u,%u,%u,%u", &eb, &ew, &es, &ee);
		Check("world-expect", info.m_nBlocks == eb && info.m_nWorldModels == ew && info.m_nSections == es && info.m_nEnd == ee,
			"expected %u blocks, %u world models, %u sections, end %u", eb, ew, es, ee);
	}

	uint32 t0 = timeGetTime();
	pStream->SeekTo(0);
	ELoadWorldStatus st = world_bsp_client->Load(pStream);
	if (st == LoadWorld_Ok)
	{
		pStream->SeekTo(world_bsp_shared->GetBlindObjectDataPos());
		st = g_iWorldBlindObjectData->Load(pStream);
	}
	std::vector<DatObject> aObjects;
	bool bObjects = ReadDatObjects(pStream, nObjectPos, aObjects);
	pStream->Release();
	bool bBound = st == LoadWorld_Ok && pShell->BindWorlds();
	if (bBound)
	{
		world_bsp_client->SetWorldModelOriginalBSPPolyTexturePointers();
		g_pClientMgr->BindUnboundTextures();
		bBound = pShell->CreateVisContainerObjects();
	}
	// the engine's loaded render world must hold every world model the file has
	uint32 nFoundWMs = 0;
	CD3D_RenderWorld *pRenderWorld = g_Device.m_pRenderWorld;
	for (size_t i = 0; pRenderWorld && i < info.m_WorldModelNames.size(); ++i)
		if (pRenderWorld->FindWorldModel(info.m_WorldModelNames[i].c_str()))
			++nFoundWMs;
	Check("world-load", st == LoadWorld_Ok && bBound && pRenderWorld && nFoundWMs == info.m_nWorldModels,
		"status %d, bound %d, render world %s, %u/%u world models found by name, %u client world models, in %u ms",
		(int)st, bBound ? 1 : 0, pRenderWorld ? "loaded" : "missing", (unsigned)nFoundWMs, (unsigned)info.m_nWorldModels,
		(unsigned)world_bsp_client->NumWorldModels(), (unsigned)(timeGetTime() - t0));
	if (st != LoadWorld_Ok || !bBound)
		return 1;

	// ---- the server objects the renderer needs -------------------------------------------------------
	std::map<std::string, uint32> classes;
	const DatObject *pWorldProps = NULL;
	std::vector<WorldCamera> cameras = a.m_Cameras;
	uint32 nStartPoints = 0, nWorldModelObjects = 0, nSkyObjects = 0, nLightGroups = 0;
	uint16 nNextID = 1;
	memset(g_pClientMgr->m_SkyObjects, 0xFF, sizeof(g_pClientMgr->m_SkyObjects));
	for (size_t i = 0; i < aObjects.size(); ++i)
	{
		const DatObject &o = aObjects[i];
		++classes[o.m_Type];
		if (!a.m_DumpClass.empty() && (a.m_DumpClass == "*" || stricmp(a.m_DumpClass.c_str(), o.m_Type.c_str()) == 0))
		{
			printf("object %s \"%s\"\n", o.m_Type.c_str(), o.Str("Name").c_str());
			for (std::map<std::string, DatProp>::const_iterator it = o.m_Props.begin(); it != o.m_Props.end(); ++it)
			{
				const DatProp &pr = it->second;
				switch (pr.m_Code)
				{
				case LT_PT_STRING: printf("    %-24s \"%s\"\n", it->first.c_str(), pr.m_String.c_str()); break;
				case LT_PT_VECTOR: case LT_PT_COLOR: case LT_PT_ROTATION:
					printf("    %-24s (%g, %g, %g)\n", it->first.c_str(), pr.m_Vec.x, pr.m_Vec.y, pr.m_Vec.z); break;
				case LT_PT_BOOL: printf("    %-24s %s\n", it->first.c_str(), pr.m_Bool ? "true" : "false"); break;
				default: printf("    %-24s %g\n", it->first.c_str(), pr.m_Float); break;
				}
			}
		}
		if (o.m_Type == "WorldProperties")
			pWorldProps = &o;
		else if (o.m_Type == "LightGroup")
			nLightGroups += ApplyLightGroup(o);
		else if (o.m_Type == "DemoSkyWorldModel")
		{
			// DemoSkyWorldModel (ltengineobjects.cpp): OT_WORLDMODEL named after the object, SkyDef
			// around its position, FLAG2_SKYOBJECT, AddObjectToSky(Index)
			uint16 nID = nNextID++;
			LTObject *pSky = AddWorldModelObject(o.Str("Name").c_str(), FLAG_VISIBLE | FLAG_FORCEOPTIMIZEOBJECT, FLAG2_SKYOBJECT, nID);
			int32 nIndex = (int32)o.Real("Index");
			if (pSky && nIndex >= 0 && nIndex < MAX_SKYOBJECTS)
			{
				LTVector vDims = o.Vec("SkyDims");
				if (vDims.x != 0.0f && vDims.y != 0.0f && vDims.z != 0.0f)
				{
					LTVector pos = pSky->GetPos();
					LTVector inner(vDims.x * o.Real("InnerPercentX", 0.1f), vDims.y * o.Real("InnerPercentY", 0.1f),
						vDims.z * o.Real("InnerPercentZ", 0.1f));
					SkyDef &def = g_pClientMgr->m_SkyDef;
					def.m_Min = pos - vDims;
					def.m_Max = pos + vDims;
					def.m_ViewMin = pos - inner;
					def.m_ViewMax = pos + inner;
				}
				g_pClientMgr->m_SkyObjects[nIndex] = nID;
				++nSkyObjects;
			}
		}
		else if ((o.m_Type == "WorldModel" || o.m_Type == "RotatingDoor" || o.m_Type == "SlidingDoor" ||
				  o.m_Type == "Breakable" || o.m_Type == "RotatingWorldModel" || o.m_Type == "SlidingWorldModel" ||
				  o.m_Type == "Door") && o.Bool("Visible", true))
		{
			// WorldModel::ReadProps: BlendMode -> FLAG2_ADDITIVE/FLAG2_FORCETRANSLUCENT, FogDisable
			uint32 nFlags2 = 0, nFlags = FLAG_VISIBLE | FLAG_FULLPOSITIONRES | FLAG_DONTFOLLOWSTANDING | FLAG_GOTHRUWORLD;
			std::string blend = o.Str("BlendMode");
			if (stricmp(blend.c_str(), "Additive") == 0) nFlags2 |= FLAG2_ADDITIVE | FLAG2_FORCETRANSLUCENT;
			else if (stricmp(blend.c_str(), "Translucent") == 0) nFlags2 |= FLAG2_FORCETRANSLUCENT;
			if (o.Bool("FogDisable")) nFlags |= FLAG_FOGDISABLE;
			if (AddWorldModelObject(o.Str("Name").c_str(), nFlags, nFlags2, nNextID++))
				++nWorldModelObjects;
		}
		if (a.m_Cameras.empty())
		{
			if (o.m_Type == "Camera" && o.Str("Name") == "Camera00")
			{
				WorldCamera c = { o.Str("Name"), o.Vec("Pos"), o.Vec("Rotation"), o.Real("FovX", 90.0f), o.Real("FovY", 75.0f) };
				cameras.insert(cameras.begin(), c);
			}
			else if (o.m_Type == "GameStartPoint" && (int)nStartPoints < a.m_nStarts)
			{
				// the player's view: standing on the floor below the start point, the eye a.m_fEye
				// above it, the game's FovX/FovY 90/75 (PlayerMgr.cpp)
				LTVector vPos = o.Vec("Pos");
				ClientIntersectQuery q;
				ClientIntersectInfo hit;
				q.m_From = vPos + LTVector(0.0f, 1.0f, 0.0f);
				q.m_To = vPos - LTVector(0.0f, 1000.0f, 0.0f);
				float fFloor = vPos.y;
				if (ilt_client->IntersectSegment(&q, &hit))
					fFloor = hit.m_Point.y;
				char szName[64];
				snprintf(szName, sizeof(szName), "start%u", (unsigned)nStartPoints++);
				WorldCamera c = { szName, LTVector(vPos.x, fFloor + a.m_fEye, vPos.z), o.Vec("Rotation"), 90.0f, 75.0f };
				printf("world: GameStartPoint %s at (%.0f, %.0f, %.0f), floor at %.1f\n", szName, vPos.x, vPos.y, vPos.z, fFloor);
				cameras.push_back(c);
			}
		}
	}
	if (!a.m_RefImage.empty() && a.m_Cameras.empty())
	{
		// docs/screenshots/fireteam-cabin-fever-start.jpg: the original client under Wine (D3D9 via
		// wined3d), Fireteam start in the north room, facing the window wall (the player's view from the
		// start point at x 203, about 33 further from the wall)
		WorldCamera ref = { "reference", LTVector(203.0f, -1914.0f, 223.0f), LTVector(0.0f, -MATH_PI, 0.0f), 90.0f, 75.0f, false };
		cameras.push_back(ref);
	}
	if (a.m_bProps && a.m_Cameras.empty())
		for (size_t i = 0; i < cameras.size(); ++i)
			if (cameras[i].m_Name == "start0")
			{
				WorldCamera props = cameras[i];
				props.m_Name = "props";
				props.m_bProps = true;
				cameras.push_back(props);
				break;
			}
	if (pWorldProps)
		ApplyWorldProperties(*pWorldProps, world_bsp_shared->ExtentsMin(), world_bsp_shared->ExtentsMax());
	for (size_t i = 0; i < a.m_Console.size(); ++i)
		c_CommandHandler(a.m_Console[i].c_str());
	g_pClientMgr->OnEnterWorld(pShell);
	std::string classList;
	for (std::map<std::string, uint32>::iterator it = classes.begin(); it != classes.end(); ++it)
		classList += (classList.empty() ? "" : ", ") + it->first + " " + std::to_string(it->second);
	Check("world-objects", bObjects && pWorldProps && !cameras.empty(),
		"%u objects (%s); WorldProperties %s, %u world model objects, %u sky objects, %u light groups, %u cameras",
		(unsigned)aObjects.size(), classList.c_str(), pWorldProps ? "applied" : "missing", (unsigned)nWorldModelObjects,
		(unsigned)nSkyObjects, (unsigned)nLightGroups, (unsigned)cameras.size());

	// ---- render every camera -----------------------------------------------------------------------
	ObjectCreateStruct ocs;
	ocs.Clear();
	ocs.m_ObjectType = OT_CAMERA;
	HLOCALOBJ hCamera = ilt_client->CreateObject(&ocs);
	if (!hCamera)
	{
		Check("world-camera", false, "CreateObject(OT_CAMERA) failed");
		return 1;
	}
	ilt_client->SetCameraRect(hCamera, true, 0, 0, (int)g_RMode.m_Width, (int)g_RMode.m_Height);
	IDirect3DDevice9 *pDev = r_GetRenderStruct()->GetD3DDevice();
	D3D9MStats statsBefore;
	pDev->GetStats(&statsBefore);
	uint32 nWorstFrame = 0;
	for (size_t i = 0; i < cameras.size(); ++i)
	{
		const WorldCamera &c = cameras[i];
		int nFrames = a.m_nFrames;
		if (c.m_bProps)
		{
			int nWanted = 0;
			int nProps = CreatePropsScene(c, a, nWanted);
			Check("props", nProps == nWanted, "%d/%d prop objects created in front of %s", nProps, nWanted, c.m_Name.c_str());
			nFrames = a.m_nFrames > 10 ? a.m_nFrames : 10;   // particles, shadow textures, glow settle
		}
		LTRotation rRot(c.m_Euler.x, c.m_Euler.y, c.m_Euler.z);
		ilt_client->SetObjectPos(hCamera, const_cast<LTVector *>(&c.m_Pos));
		ilt_client->SetObjectRotation(hCamera, &rRot);
		ilt_client->SetCameraFOV(hCamera, c.m_FovX * MATH_PI / 180.0f, c.m_FovY * MATH_PI / 180.0f);
		bool bOk = true;
		uint32 tStart = timeGetTime();
		for (int f = 0; f < nFrames && bOk; ++f)
		{
			void *pPool = ltmac_PoolPush();
			uint32 tFrame = timeGetTime();
			ltmac_PumpEvents();
			bOk = RenderWorldFrame(hCamera, 1.0f / 60.0f);
			if (f + 1 < nFrames)
				ilt_client->FlipScreen(0);
			tFrame = timeGetTime() - tFrame;
			if (tFrame > nWorstFrame)
				nWorstFrame = tFrame;
			ltmac_PoolPop(pPool);
		}
		uint32 tFrames = timeGetTime() - tStart;
		std::string png = a.m_PngPrefix + "_" + c.m_Name + ".png";
		uint32 nNonBlack = 0, nColors = 0;
		bool bPng = bOk && SaveBackBuffer(png.c_str(), nNonBlack, nColors);
		if (c.m_Name == "reference" && bOk)
		{
			std::string report;
			bool bRef = CompareWithReference(a.m_RefImage, report);
			Check("world-reference", bRef, "wall patches (ours vs the Windows client): %s", report.c_str());
			if (a.m_bPostFX)
			{
				// the same view through the game's full-screen effects
				double fBaseMean = 0.0, fBaseSpread = 0.0;
				BackBufferStats(fBaseMean, fBaseSpread);
				PostFX fx;
				bool bInit = InitPostFX(fx);
				Check("postfx-init", bInit, "render targets 0-4 (1280x800, 320x200), Saturate.fx, bloom.fx, BlackAndWhite.fx "
					"through ILTRenderMgr::AddEffectShader, client shell for OnEffectShaderSetParams");
				for (int k = 0; bInit && k < 2; ++k)
				{
					bool bBloom = k == 0;
					bool bFrame = true;
					for (int f = 0; f < 3 && bFrame; ++f)
					{
						void *pPool = ltmac_PoolPush();
						bFrame = RenderPostFXFrame(fx, hCamera, bBloom);
						if (f + 1 < 3)
							ilt_client->FlipScreen(0);
						ltmac_PoolPop(pPool);
					}
					double fMean = 0.0, fSpread = 0.0;
					BackBufferStats(fMean, fSpread);
					std::string fxPng = a.m_PngPrefix + (bBloom ? "_postfx_bloom.png" : "_postfx_blackwhite.png");
					uint32 nFxNonBlack = 0, nFxColors = 0;
					bool bFxPng = bFrame && SaveBackBuffer(fxPng.c_str(), nFxNonBlack, nFxColors);
					ilt_client->FlipScreen(0);
					// bloom (BLOOM.FX FinalComp: SceneIntensity 0.95 * scene + GlowIntensity 0.5 * blurred
					// scene, HighlightIntensity 0): 1.45 x the plain view's mean brightness; black and white
					// (Alpha 1): grey (the plain view's channels differ by ~6 per pixel)
					bool bExpect = bBloom ? (fabs(fMean - 1.45 * fBaseMean) < 0.05 * 1.45 * fBaseMean && nFxNonBlack > 50000)
										  : (fSpread < 1.0 && fabs(fMean - fBaseMean) < 0.1 * fBaseMean);
					Check(bBloom ? "postfx-bloom" : "postfx-blackwhite", bFxPng && bExpect,
						"%s: mean %.1f (plain %.1f), channel spread %.2f (plain %.2f) -> %s", bBloom ? "Saturate + Bloom" :
						"Saturate + BlackAndWhite", fMean, fBaseMean, fSpread, fBaseSpread, fxPng.c_str());
				}
				TermPostFX(fx);
			}
		}
		ilt_client->FlipScreen(0);
		Check("world-shot", bPng && nNonBlack > 50000 && nColors > 8,
			"%s: pos (%.0f, %.0f, %.0f) rot (%.3f, %.3f, %.3f) fov %.0fx%.0f -> %s: %u non-black pixels, %u colours "
			"(%d frames, %.1f ms/frame)", c.m_Name.c_str(), c.m_Pos.x, c.m_Pos.y, c.m_Pos.z, c.m_Euler.x, c.m_Euler.y,
			c.m_Euler.z, c.m_FovX, c.m_FovY, png.c_str(), (unsigned)nNonBlack, (unsigned)nColors, nFrames,
			nFrames ? (double)tFrames / nFrames : 0.0);
	}

	// R15: the fixed-function MSL functions the frames compiled on demand (none when d3d_Init
	// precompiled the saved keys). Counted, not timed: the OS Metal shader cache turns a repeated
	// compile into a ~0.1 ms lookup, so a cold run would look warm by time alone. world-test sets one
	// fresh D3D9M_SHADER_SALT for its cold and warm runs, so the cold run's compiles are real ones
	// (checked: >= 1 ms each) and the warm run's d3d_Init compiles the same salted set.
	D3D9MStats stats;
	pDev->GetStats(&stats);
	const uint64 nFrameCompiles = stats.shaderCompiles - statsBefore.shaderCompiles;
	const double fFrameCompileMs = (stats.shaderCompileSeconds - statsBefore.shaderCompileSeconds) * 1000.0;
	const uint64 nFFCompiles = stats.ffShaderCompiles - statsBefore.ffShaderCompiles;
	const double fFFCompileMs = (stats.ffShaderCompileSeconds - statsBefore.ffShaderCompileSeconds) * 1000.0;
	const uint64 nPrecompiled = statsBefore.precompiledShaders;    // by d3d_Init (d3d_MacPrecompileShaders)
	const bool bSalted = getenv("D3D9M_SHADER_SALT") != NULL;
	const char *pKeys = getenv("CA_SHADER_KEYS");
	const bool bKeysSaved = !pKeys || d3d_MacSaveShaderKeys();     // like d3d_Term (over an existing file when warm)
	bool bShadersOk = bKeysSaved;
	if (a.m_bWarm)      // every fixed-function function the frames needed was precompiled, no frame hitches
		bShadersOk = bShadersOk && nPrecompiled > 0 && nFFCompiles == 0 && nWorstFrame < 50;
	else if (a.m_bCold) // nothing precompiled: the frames compiled them (for real when salted)
		bShadersOk = bShadersOk && nPrecompiled == 0 && nFFCompiles > 0 && (!bSalted || fFFCompileMs >= 1.0 * nFFCompiles);
	Check("world-shaders", bShadersOk,
		"%s: %llu precompiled by d3d_Init; while rendering %llu fixed-function MSL functions compiled (%.0f ms, "
		"%.2f ms each%s), %llu MSL functions in all (%.0f ms; effect and ps.1.x ports compile at creation), "
		"%llu pipelines (%.0f ms), worst frame %u ms%s",
		a.m_bWarm ? "warm run" : a.m_bCold ? "cold run" : "run", (unsigned long long)nPrecompiled,
		(unsigned long long)nFFCompiles, fFFCompileMs, nFFCompiles ? fFFCompileMs / nFFCompiles : 0.0,
		bSalted ? ", salted past the OS shader cache" : "", (unsigned long long)nFrameCompiles, fFrameCompileMs,
		(unsigned long long)(stats.pipelineCompiles - statsBefore.pipelineCompiles),
		(stats.pipelineCompileSeconds - statsBefore.pipelineCompileSeconds) * 1000.0, (unsigned)nWorstFrame,
		!pKeys ? "" : bKeysSaved ? "; keys saved like d3d_Term" : "; SAVING THE KEYS FAILED");
	printf("d3d9metal: %llu frames, %llu draws, %llu shader compiles (%.0f ms), %llu pipelines (%.0f ms), %llu passes\n",
		(unsigned long long)stats.frames, (unsigned long long)stats.drawCalls, (unsigned long long)stats.shaderCompiles,
		stats.shaderCompileSeconds * 1000.0, (unsigned long long)stats.pipelineCompiles, stats.pipelineCompileSeconds * 1000.0,
		(unsigned long long)stats.renderPasses);
	return 0;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	// Start-up (window, engine, renderer, resources) runs in one autorelease pool; each frame of
	// the loops below has its own (R4: OBJC_DEBUG_MISSING_POOLS=YES reports nothing).
	void *pStartupPool = ltmac_PoolPush();

	// ---- arguments ---------------------------------------------------------------------------
	std::string gameRoot = "../MacPort/Client";
	if (const char *pEnv = getenv("CA_GAME_ROOT"))
		gameRoot = pEnv;
	std::string bgName = "UI_SCR_COMMON\\BACKGROUND\\BG_START.DTX";
	std::string logoName = "UI_SCR_COMMON\\BACKGROUND\\LOGO.DTX";
	std::string dtxName = "UI_SCR_LOADING\\LOGIN\\TITLE.DTX";
	std::string ltbName = "GUNS_M_HH\\HH_AR_M4A1_SH.LTB";      // M4A1 (third-person), one piece
	std::string skinName = "GUNS_T_HH\\HH_M4A1.DTX";
	std::string fontFile = "FONTS\\ARIAL.TTF", fontFace = "Arial";
	std::string pngPath = "screenshot.png";
	int nFrames = 300;
	bool bQuiet = false, bWindow = false;
	WorldTestArgs world;
	std::string dumpRS;
	world.m_fEye = 86.0f;
	world.m_nFrames = 3;
	world.m_bWarm = false;
	world.m_bCold = false;
	world.m_bProps = true;
	world.m_nStarts = 2;
	world.m_bPostFX = true;
	// MODELBUTES.TXT [Model160] "Bravo_team": UpperSkin0, LowerSkin0, the team/clan marks (2-4), the
	// AdditionalSkins (5+), RenderStyle0-2
	world.m_Model = "CHARS_M_BODY\\CM_BODY_BRAVOTEAM_KI.LTB";
	world.m_Skins = "CHARS_T_BODY\\CM_BODY_BRAVO.DTX;CHARS_T_BODY\\CM_LG_BRAVO.DTX;CHARS_T_BODY\\ALPHA.DTX;"
		"CHARS_T_BODY\\ALPHA.DTX;CHARS_T_BODY\\ALPHA.DTX;TEXTURES\\128XSPEC_SUIT.DTX;TEXTURES\\128XSPEC_SUIT.DTX";
	world.m_RenderStyles = "RS\\PV_CHAR.LTB;RS\\GLOW.LTB;RS\\MARKTRANSPARENT.LTB";
	std::vector<char *> engineArgs;
	engineArgs.push_back(argv[0]);
	for (int i = 1; i < argc; ++i)
	{
		std::string a = argv[i];
		if (a == "--game" && i + 1 < argc) gameRoot = argv[++i];
		else if (a == "--bg" && i + 1 < argc) bgName = argv[++i];
		else if (a == "--dtx" && i + 1 < argc) dtxName = argv[++i];
		else if (a == "--ltb" && i + 1 < argc) ltbName = argv[++i];
		else if (a == "--skin" && i + 1 < argc) skinName = argv[++i];
		else if (a == "--png" && i + 1 < argc) pngPath = argv[++i];
		else if (a == "--logo" && i + 1 < argc) logoName = argv[++i];
		else if (a == "--font" && i + 2 < argc) { fontFile = argv[++i]; fontFace = argv[++i]; }
		else if (a == "--frames" && i + 1 < argc) nFrames = atoi(argv[++i]);
		else if (a == "--window") bWindow = true;
		else if (a == "--quiet") bQuiet = true;
		else if (a == "--world" && i + 1 < argc) world.m_World = argv[++i];
		else if (a == "--camera" && i + 1 < argc)
		{
			// x,y,z,pitch,yaw[,roll[,fovx,fovy]]: radians / degrees like a Camera object of the world file
			WorldCamera c;
			float v[8] = { 0, 0, 0, 0, 0, 0, 90.0f, 75.0f };
			sscanf(argv[++i], "%f,%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
			c.m_Name = "cam" + std::to_string(world.m_Cameras.size());
			c.m_Pos.Init(v[0], v[1], v[2]);
			c.m_Euler.Init(v[3], v[4], v[5]);
			c.m_FovX = v[6];
			c.m_FovY = v[7];
			world.m_Cameras.push_back(c);
		}
		else if (a == "--expect" && i + 1 < argc) world.m_Expect = argv[++i];
		else if (a == "--dump-class" && i + 1 < argc) world.m_DumpClass = argv[++i];
		else if (a == "--world-model" && i + 1 < argc) world.m_Model = argv[++i];
		else if (a == "--world-skin" && i + 1 < argc) world.m_Skins = argv[++i];
		else if (a == "--world-rs" && i + 1 < argc) world.m_RenderStyles = argv[++i];
		else if (a == "--dump-rs" && i + 1 < argc) dumpRS = argv[++i];
		else if (a == "--eye" && i + 1 < argc) world.m_fEye = (float)atof(argv[++i]);
		else if (a == "--world-frames" && i + 1 < argc) world.m_nFrames = atoi(argv[++i]);
		else if (a == "--warm") world.m_bWarm = true;
		else if (a == "--cold") world.m_bCold = true;
		else if (a == "--no-props") world.m_bProps = false;
		else if (a == "--starts" && i + 1 < argc) world.m_nStarts = atoi(argv[++i]);
		else if (a == "--console" && i + 1 < argc) world.m_Console.push_back(argv[++i]);
		else if (a == "--ref" && i + 1 < argc) world.m_RefImage = argv[++i];
		else if (a == "--no-postfx") world.m_bPostFX = false;
		else engineArgs.push_back(argv[i]);
	}
	if (chdir(gameRoot.c_str()) != 0)
	{
		fprintf(stderr, "ca_engine_window: can't enter game root %s\n", gameRoot.c_str());
		return 100;
	}
	printf("ca_engine_window: game root %s, %s\n", gameRoot.c_str(), bWindow ? "Cocoa window" : "offscreen");
	dsi_SetConsoleEcho(!bQuiet);

	command_line_args->Init((int32)engineArgs.size(), &engineArgs[0]);
	CA_LanguageLocale::Init();

	// ---- RunClientApp: main window -------------------------------------------------------------
	g_IsHeadlessClient = false;        // real renderer objects (CD3DSkelMesh/RigidMesh) for models
	g_ClientGlob = ClientGlob();
	g_ClientGlob.m_bConsoleEnabled = true;
	g_ClientGlob.m_bInputEnabled = LTTRUE;
	g_ClientGlob.m_WndClassName = (char *)"Combat_Arms";
	g_ClientGlob.m_WndCaption = "Combat_Arms";
	g_ClientGlob.m_hMainWnd = (HWND)ltmac_CreateMainWindow("Combat Arms (native)", 1280, 800, bWindow ? 1 : 0);
	Check("window", g_ClientGlob.m_hMainWnd != NULL && (!bWindow || ltmac_GetMetalLayer(g_ClientGlob.m_hMainWnd)),
		"%s", bWindow ? "NSWindow + CAMetalLayer" : "offscreen");

	Check("dsi_Init", dsi_Init() == 0);
	ModelManager::Init();
	cm_Init();
	g_ClientGlob.m_bClientActive = LTTRUE;
	if (!g_pClientMgr)
	{
		Check("clientmgr", false, "cm_Init failed");
		return 1;
	}

	std::vector<std::string> trees;
	trees.push_back("Game");
	for (size_t i = 0; i < sizeof(g_GameRezFiles) / sizeof(g_GameRezFiles[0]); ++i)
		trees.push_back(std::string("Game\\") + g_GameRezFiles[i] + ".rez");
	trees.push_back("engine.rez");
	const char *resTrees[MAX_RESTREES];
	uint32 nResTrees = 0;
	for (size_t i = 0; i < trees.size() && nResTrees < MAX_RESTREES; ++i)
		resTrees[nResTrees++] = trees[i].c_str();
	const char *configFiles[] = { "autoexec.cfg" };

	g_bMacSkipClientShell = true;      // no native CShell yet: stop where it would be loaded
	LTRESULT r = g_pClientMgr->Init(resTrees, nResTrees, 1, configFiles);
	Check("clientmgr", ERROR_CODE(r) == LT_MISSINGSHELLDLL, "Init returned %u, ran up to dsi_InitClientShellDE", (unsigned)r);

	c_InitConsoleCommands();
	con_InitBare();
	g_pClientMgr->RunAutoConfig("autoexec.cfg", CC_NOCOMMANDS);
	g_pClientMgr->RunAutoConfig("autoexec.cfg", CC_NOVARS);
	// The test always runs a 1280x800 window (the mode the Wine build failed on with error 484).
	c_CommandHandler("windowed 1");
	c_CommandHandler("ScreenWidth 1280");
	c_CommandHandler("ScreenHeight 800");
	c_CommandHandler("BitDepth 32");

	// ---- 1. renderer ------------------------------------------------------------------------------
	uint32 t0 = timeGetTime();
	LTRESULT rr = g_pClientMgr->StartRenderFromGlobals();
	RenderStruct *pRS = r_GetRenderStruct();
	IDirect3DDevice9 *pDev = pRS ? pRS->GetD3DDevice() : NULL;
	Check("render", rr == LT_OK && pRS && pRS->m_bInitted && pDev, "render_a init %u in %u ms, mode %ux%u, device %s, \"%s\"",
		(unsigned)rr, (unsigned)(timeGetTime() - t0), (unsigned)g_RMode.m_Width, (unsigned)g_RMode.m_Height,
		pDev ? "d3d9metal" : "none", g_RMode.m_Description);
	if (!pDev)
	{
		printf("ca_engine_window: FAILED (no renderer)\n");
		_exit(1);
	}

	if (!dumpRS.empty())
		DumpRenderStyles(dumpRS);

	// ---- world test --------------------------------------------------------------------------------
	if (!world.m_World.empty())
	{
		ltmac_PoolPop(pStartupPool);
		pStartupPool = ltmac_PoolPush();   // world loading
		world.m_PngPrefix = pngPath;
		if (world.m_PngPrefix.size() > 4 && world.m_PngPrefix.compare(world.m_PngPrefix.size() - 4, 4, ".png") == 0)
			world.m_PngPrefix.resize(world.m_PngPrefix.size() - 4);
		RunWorldTest(world);
		printf("ca_engine_window: %s (%d failure%s)\n", g_nFailures ? "FAILED" : "all checks passed", g_nFailures,
			g_nFailures == 1 ? "" : "s");
		fflush(stdout);
		_exit(g_nFailures);
	}

	// ---- 2. textures --------------------------------------------------------------------------------
	Scene s;
	memset(&s, 0, sizeof(s));
	if (ilt_texinterface->CreateTextureFromName(s.hBackground, bgName.c_str()) == LT_OK && s.hBackground)
		ilt_texinterface->GetTextureDims(s.hBackground, s.nBgW, s.nBgH);
	if (ilt_texinterface->CreateTextureFromName(s.hLogo, logoName.c_str()) == LT_OK && s.hLogo)
		ilt_texinterface->GetTextureDims(s.hLogo, s.nLogoW, s.nLogoH);
	LTRESULT tr = ilt_texinterface->CreateTextureFromName(s.hTitle, dtxName.c_str());
	if (tr == LT_OK && s.hTitle)
		ilt_texinterface->GetTextureDims(s.hTitle, s.nTitleW, s.nTitleH);
	Check("texture", tr == LT_OK && s.hTitle && s.nTitleW && s.nBgW && s.nLogoW, "%s %ux%u, %s %ux%u, %s %ux%u (ILTTexInterface)",
		dtxName.c_str(), (unsigned)s.nTitleW, (unsigned)s.nTitleH, bgName.c_str(), (unsigned)s.nBgW, (unsigned)s.nBgH,
		logoName.c_str(), (unsigned)s.nLogoW, (unsigned)s.nLogoH);

	// ---- model: camera + model client objects, drawn by ILTClient::RenderObjects ----------------------
	{
		ObjectCreateStruct ocs;
		ocs.m_ObjectType = OT_CAMERA;
		ocs.m_Pos.Init(0.0f, 0.0f, 0.0f);
		s.hCamera = ilt_client->CreateObject(&ocs);
		if (s.hCamera)
		{
			ilt_client->SetCameraRect(s.hCamera, true, 0, 0, (int)g_RMode.m_Width, (int)g_RMode.m_Height);
			float fovY = MATH_PI / 4.0f;
			float fovX = 2.0f * atanf(tanf(fovY * 0.5f) * (float)g_RMode.m_Width / (float)g_RMode.m_Height);
			ilt_client->SetCameraFOV(s.hCamera, fovX, fovY);
		}
		ocs.Clear();
		ocs.m_ObjectType = OT_MODEL;
		ocs.m_Flags = FLAG_VISIBLE | FLAG_NOLIGHT;   // no world: no lights to light it
		LTStrCpy(ocs.m_Filename, ltbName.c_str(), sizeof(ocs.m_Filename));
		// --skin A;B;C : one texture per model texture index
		{
			std::string rest = skinName;
			for (int k = 0; k < MAX_MODEL_TEXTURES && !rest.empty(); ++k)
			{
				size_t p = rest.find(';');
				std::string one = rest.substr(0, p);
				LTStrCpy(ocs.m_SkinNames[k], one.c_str(), sizeof(ocs.m_SkinNames[k]));
				rest = p == std::string::npos ? std::string() : rest.substr(p + 1);
			}
		}
		s.hModel = ilt_client->CreateObject(&ocs);
		LTVector vDims(0.0f, 0.0f, 0.0f);
		if (s.hModel)
		{
			// frame the model: its vis radius decides the distance
			float fRadius = 0.0f;
			LTObject *pObj = (LTObject *)s.hModel;
			ModelInstance *pInst = pObj->ToModel();
			if (pInst && pInst->GetModelDB())
				fRadius = pInst->GetModelDB()->GetVisRadius();
			if (fRadius <= 0.0f) fRadius = 100.0f;
			LTVector vPos(0.0f, 0.0f, fRadius * 0.9f);
			s.fModelYaw = MATH_HALFPI;   // side view
			ilt_client->SetObjectPos(s.hModel, &vPos);
			vDims.Init(fRadius, fRadius, fRadius);
		}
		Check("model", s.hCamera && s.hModel, "%s skin %s: %s (vis radius %.1f)", ltbName.c_str(), skinName.c_str(),
			s.hModel ? "client object created" : "CreateObject failed", vDims.x);
	}

	// ---- text: CUIFont (CUIVectorFont, glyph page rasterised by CoreText) + CUIPolyString -------------
	{
		s.pFont = ilt_fontmanager->CreateFont(fontFile.c_str(), fontFace.c_str(), 32, 32, 126);
		if (s.pFont)
		{
			s.pText = ilt_fontmanager->CreatePolyString(s.pFont, (char *)"Combat Arms - native arm64 + Metal (render_a/d3d9metal)", 40.0f, 180.0f);
			if (s.pText)
				s.pText->SetColor(0xFFFFE070);
		}
		Check("font", s.pFont && s.pText, "%s \"%s\" 32pt: font %s, poly string %s", fontFile.c_str(), fontFace.c_str(),
			s.pFont ? "ok" : "FAILED", s.pText ? "ok" : "FAILED");
	}

	// ---- text surface: ILTClient::CreateSurfaceFromString (text_mgr.cpp) ------------------------------
	{
		// Tahoma Bold 16: hdmx widths (37 x 16), bi-level; CDebugGraph's label request (debuggraphmgr.cpp)
		TextSurface a = CheckTextSurface("Tahoma", 0, 16, true, "LOGIN");
		TextSurface b = CheckTextSurface("MS Sans Serif", 6, 6, false, "FPS 60.0");
		TextSurface c = CheckTextSurface("Arial", 0, 16, false, "Frame 1234", 6, 3);
		Check("textsurf", a.ok && b.ok && c.ok && a.w == 37 && a.h == 16,
			"Tahoma Bold 16 \"LOGIN\" %ux%u (extent %dx%d), %d fg / %d bg, %d differ from GDI; "
			"MS Sans Serif 6x6 \"FPS 60.0\" %ux%u (extent %dx%d), %d fg / %d bg, %d differ; "
			"Arial 16 \"Frame 1234\" + 6x3 extra %ux%u (extent %dx%d), %d fg / %d bg, %d differ",
			(unsigned)a.w, (unsigned)a.h, a.sx, a.sy, a.fg, a.bg, a.mismatch,
			(unsigned)b.w, (unsigned)b.h, b.sx, b.sy, b.fg, b.bg, b.mismatch,
			(unsigned)c.w, (unsigned)c.h, c.sx, c.sy, c.fg, c.bg, c.mismatch);
	}

	// ---- cursor: ILTCursor (kernel lt_cursor_impl.cpp on NSCursor) ------------------------------------
	{
		HLTCURSOR hCursor = NULL;
		LTRESULT lr = ilt_cursor ? ilt_cursor->LoadCursorBitmapResource(NULL, hCursor) : LT_ERROR;
		LTRESULT mr = ilt_cursor ? ilt_cursor->SetCursorMode(CM_Hardware) : LT_ERROR;
		LTRESULT sr = (ilt_cursor && hCursor) ? ilt_cursor->SetCursor(hCursor) : LT_ERROR;
		Check("cursor", lr == LT_OK && mr == LT_OK && sr == LT_OK, "ILTCursor load %u, hardware mode %u, set %u",
			(unsigned)lr, (unsigned)mr, (unsigned)sr);
	}

	// ---- 3. frames -----------------------------------------------------------------------------------
	bool bFrameOk = RenderFrame(s, 0, 0.0f);
	uint32 nNonBlack = 0, nColors = 0;
	bool bPng = SaveBackBuffer(pngPath.c_str(), nNonBlack, nColors);
	ilt_client->FlipScreen(0);
	Check("frame", bFrameOk, "Start3D/DrawPrim/End3D");
	Check("screenshot", bPng && nNonBlack > 1000 && nColors > 16, "%s: %u non-black pixels, %u colours",
		pngPath.c_str(), (unsigned)nNonBlack, (unsigned)nColors);

	uint32 tStart = timeGetTime(), tLast = tStart;
	int nDone = 0;
	ltmac_PoolPop(pStartupPool);
	for (int i = 1; i <= nFrames; ++i)
	{
		// one autorelease pool per loop iteration: Cocoa/Metal objects created by the frame
		// (events, drawables, command buffers) are released every frame (R4)
		void *pPool = ltmac_PoolPush();
		bool bPumped = ltmac_PumpEvents() != 0;
		if (bPumped)
		{
			uint32 tNow = timeGetTime();
			RenderFrame(s, (uint32)i, (tNow - tLast) / 1000.0f);
			ilt_client->FlipScreen(0);
			tLast = tNow;
			++nDone;
		}
		ltmac_PoolPop(pPool);
		if (!bPumped)
			break;
	}
	uint32 tTotal = timeGetTime() - tStart;
	double fps = tTotal ? nDone * 1000.0 / tTotal : 0.0;
	printf("FPS %.1f (%d frames in %u ms, %s)\n", fps, nDone, (unsigned)tTotal, bWindow ? "window, vsync" : "offscreen");
	Check("frames", nDone == nFrames, "%d/%d frames", nDone, nFrames);
	// like a full d3d_Term (R15), when CA_SHADER_KEYS names the file: the next run's d3d_Init
	// precompiles these fixed-function shaders (make engine-window keeps build/engine-window-keys.bin)
	if (const char *pKeys = getenv("CA_SHADER_KEYS"))
		Check("shader-keys", d3d_MacSaveShaderKeys(), "fixed-function shader keys saved to %s", pKeys);

	printf("ca_engine_window: %s (%d failure%s)\n", g_nFailures ? "FAILED" : "all checks passed", g_nFailures,
		g_nFailures == 1 ? "" : "s");
	fflush(stdout);
	_exit(g_nFailures);
}
