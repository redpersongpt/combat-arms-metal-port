// game/stubs/bandicap_native.cpp - the native bdcap32 (BandiCaptureLibrary 1.5) inside CShell
// (WP-MEDIA, PLAN_1TO1.md 2.13 item 3; NATIVE_PORT.md decision 6 leaves video recording out).
//
// Windows: CVideoCaptureMgr loads Bandisoft's bdcap32.dll and uses its IBandiCapture for two
// things: the screenshot of CGameClientShell::MakeScreenShot (PrtSc / F13: the date/version line is
// drawn into the back buffer, then CaptureImage("Combat-Arms_NN.jpg", BCAP_IMAGE_JPG, 95,
// BCAP_MODE_D3D9, FALSE, device) writes the back buffer as a JPEG) and AVI video recording
// (Start/Work/Stop, YouTube presets).
// Here:
//   - CaptureImage writes the same file, a JPEG of the back buffer, through the engine's own
//     screenshot path (ILTClient::MakeScreenShot -> render_a d3d_MakeScreenShot ->
//     D3DXSaveSurfaceToFile(D3DXIFF_JPG) on d3d9metal: ImageIO at quality 0.95, i.e. Bandicam's
//     95). The file name is used as given (relative: the data root, where Windows wrote it into
//     the game directory), so the game's "first free Combat-Arms_NN.jpg" loop keeps working.
//     JPG is the only type the game asks for; BMP/PNG return BCERR_INVALIDARG.
//   - Video recording is not ported (decision 6): Start fails with BCERR_VIDEO_CAPTURE (the game
//     then reports nothing and stays idle, as when bdcap32.dll failed on Windows), IsCapturing is
//     FALSE; the configuration calls keep and return what they are given (on Windows without the
//     DLL they dereferenced a NULL capture object).
// The object is created by CBandiCaptureLibrary::Create through LoadLibrary("bdcap32.dll") +
// GetProcAddress("CreateBandiCapture"): game/stubs/bandicap_mac.h redirects that LoadLibrary to
// ltmac_BandiLoadLibrary below (this image), which is also what pulls this file out of
// libgame_CSShared.a into CShell.dylib.
#include "stdafx.h"
#include "bandicap.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

extern ILTClient *g_pLTClient;

namespace {

class CNativeBandiCapture : public IBandiCapture
{
public:
	CNativeBandiCapture() : m_nRef(1), m_nMinFPS(0), m_nMaxFPS(0), m_nPriority(0)
	{
		memset(&m_Config, 0, sizeof(m_Config));
	}
	virtual ~CNativeBandiCapture() {}

	// IUnknown
	STDMETHODIMP QueryInterface(REFIID, void **ppv)
	{
		if (!ppv) return E_POINTER;
		*ppv = NULL;
		return E_NOINTERFACE;
	}
	STDMETHODIMP_(ULONG) AddRef() { return (ULONG)++m_nRef; }
	STDMETHODIMP_(ULONG) Release()
	{
		LONG n = --m_nRef;
		if (n == 0)
			delete this;
		return (ULONG)n;
	}

	// IBandiCapture
	STDMETHODIMP Verify(LPCSTR, LPCSTR) { return S_OK; }
	STDMETHODIMP_(INT) GetVersion() { return BCAP_VERSION; }
	STDMETHODIMP Start(LPCWSTR, HWND, INT, LONG_PTR)
	{
		static bool bTold = false;
		if (!bTold)
		{
			bTold = true;
			fprintf(stderr, "bdcap32 (native): video recording is not available on macOS\n");
		}
		return BCERR_VIDEO_CAPTURE;
	}
	STDMETHODIMP Stop() { return S_OK; }
	STDMETHODIMP Work(LONG_PTR) { return BC_OK_IS_NOT_CAPTURING; }
	STDMETHODIMP_(BOOL) IsCapturing() { return FALSE; }
	STDMETHODIMP CheckConfig(BCAP_CONFIG *pCfg) { return pCfg ? S_OK : BCERR_INVALIDARG; }
	STDMETHODIMP SetConfig(BCAP_CONFIG *pCfg)
	{
		if (!pCfg) return BCERR_INVALIDARG;
		m_Config = *pCfg;
		return S_OK;
	}
	STDMETHODIMP GetConfig(BCAP_CONFIG *pCfg)
	{
		if (!pCfg) return BCERR_INVALIDARG;
		*pCfg = m_Config;
		return S_OK;
	}
	STDMETHODIMP_(INT) GetCaptureTime() { return 0; }
	STDMETHODIMP_(INT64) GetCaptureFileSize() { return 0; }
	STDMETHODIMP SetPriority(INT nPriority) { m_nPriority = nPriority; return S_OK; }
	STDMETHODIMP_(INT) GetPriority() { return m_nPriority; }
	STDMETHODIMP SetMinMaxFPS(INT nMin, INT nMax) { m_nMinFPS = nMin; m_nMaxFPS = nMax; return S_OK; }
	STDMETHODIMP GetMinMaxFPS(INT *pnMin, INT *pnMax)
	{
		if (pnMin) *pnMin = m_nMinFPS;
		if (pnMax) *pnMax = m_nMaxFPS;
		return S_OK;
	}

	STDMETHODIMP CaptureImage(LPCWSTR pwszFilePath, INT nFileType, INT nQuality, INT nCaptureMode, BOOL, LONG_PTR)
	{
		if (!pwszFilePath || !*pwszFilePath)
			return BCERR_INVALIDARG;
		if (nFileType != BCAP_IMAGE_JPG)
		{
			fprintf(stderr, "bdcap32 (native): image type %d not supported (JPG only)\n", nFileType);
			return BCERR_INVALIDARG;
		}
		if (!g_pLTClient || !g_pLTClient->MakeScreenShot)
			return BCERR_FAIL;
		char szPath[MAX_PATH * 3 + 1] = { 0 };
		if (!WideCharToMultiByte(CP_ACP, 0, pwszFilePath, -1, szPath, (int)sizeof(szPath) - 1, NULL, NULL))
			return BCERR_INVALIDARG;
		// the back buffer as a JPEG (D3DX on d3d9metal: quality 0.95 = the game's 95)
		g_pLTClient->MakeScreenShot(szPath);
		FILE *fp = fopen(szPath, "rb");
		if (!fp)
		{
			fprintf(stderr, "bdcap32 (native): %s was not written\n", szPath);
			return BCERR_FILE_CREATE;
		}
		fseek(fp, 0, SEEK_END);
		long nSize = ftell(fp);
		fclose(fp);
		fprintf(stderr, "bdcap32 (native): %s (JPEG, quality %d, mode %d, %ld bytes)\n", szPath, nQuality, nCaptureMode, nSize);
		return S_OK;
	}

private:
	LONG m_nRef;
	BCAP_CONFIG m_Config;
	INT m_nMinFPS, m_nMaxFPS, m_nPriority;
};

} // namespace

// bdcap32.dll's export (LPCREATEBANDICAP)
extern "C" __attribute__((visibility("default"), used)) HRESULT WINAPI CreateBandiCapture(UINT SDKVersion, void **pp)
{
	if (!pp)
		return E_POINTER;
	*pp = NULL;
	if (SDKVersion != (UINT)BCAP_VERSION)
		return BCERR_INVALID_VERSION;
	*pp = static_cast<IBandiCapture *>(new CNativeBandiCapture());
	return S_OK;
}

// LoadLibrary of VideoCaptureMgr.cpp (game/stubs/bandicap_mac.h)
extern "C" HMODULE ltmac_BandiLoadLibrary(const char *pName)
{
	const char *pBase = pName;
	for (const char *p = pName; p && *p; ++p)
		if (*p == '\\' || *p == '/')
			pBase = p + 1;
	if (pBase && !strncasecmp(pBase, "bdcap", 5) && strlen(pBase) > 4 && !strcasecmp(pBase + strlen(pBase) - 4, ".dll"))
	{
		// the image that contains this file (CShell.dylib): GetProcAddress finds CreateBandiCapture
		Dl_info di;
		void *h = NULL;
		if (dladdr((const void *)&ltmac_BandiLoadLibrary, &di) && di.dli_fname)
			h = dlopen(di.dli_fname, RTLD_NOW | RTLD_NOLOAD);
		if (h && !dlsym(h, "CreateBandiCapture"))
		{
			dlclose(h);
			h = NULL;
		}
		return (HMODULE)h;
	}
	return LoadLibraryA(pName);
}
