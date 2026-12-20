// game/stubs/webbrowser_stub.cpp - replaces GAME/ClientShellDLL/ClientShellShared/WebBrowserCtr.cpp.
//
// The Windows class hosted Internet Explorer (ATL AtlAxWin90 "Shell.Explorer.2") in a child
// window over the game for the event calendar, clan pages, web charging and help.
// NATIVE_PORT.md decision 6: IE embedding is not ported. The control is never "built", so the
// screens that use it show their frame without web content; Navigate() logs the URL.
#include "stdafx.h"
#include "WebBrowserCtr.h"

int CWebBrowserCtr::s_nInstanceCount = 0;
#if defined(_WINDOW_MODE)
std::set<CWebBrowserCtr*> CWebBrowserCtr::s_WebBrowsers;
#endif

CWebBrowserCtr::CWebBrowserCtr()
	: m_hChild(NULL), m_hwndIE(NULL), m_bIsBuild(false)
#if defined(_WINDOW_MODE)
	, m_bResize(false)
#endif
	, m_pPopupWindow(NULL)
{
#if defined(_WINDOW_MODE)
	memset(&m_Rect, 0, sizeof(m_Rect));
	s_WebBrowsers.insert(this);
#endif
	++s_nInstanceCount;
}

CWebBrowserCtr::~CWebBrowserCtr()
{
#if defined(_WINDOW_MODE)
	s_WebBrowsers.erase(this);
#endif
	--s_nInstanceCount;
}

void CWebBrowserCtr::Update() {}

bool CWebBrowserCtr::BuildWebControl(CUIControl* a_pPopupWindow, CUIControl* /*a_IE*/, const char* p_szWebAddress)
{
	m_pPopupWindow = a_pPopupWindow;
	if (g_pLTClient)
		g_pLTClient->CPrint("WebBrowserCtr: embedded web page not available on macOS (%s)", p_szWebAddress ? p_szWebAddress : "");
	return false;
}

void CWebBrowserCtr::ShowWebBrowser(LTBOOL /*bShow*/) {}

void CWebBrowserCtr::Navigate(const char* wszURL)
{
	if (g_pLTClient)
		g_pLTClient->CPrint("WebBrowserCtr: Navigate(%s) ignored", wszURL ? wszURL : "");
}

bool CWebBrowserCtr::IsWindow() { return false; }
void CWebBrowserCtr::DestroyBrowser() { m_bIsBuild = false; }

#if defined(_WINDOW_MODE)
void CWebBrowserCtr::Resize() {}
void CWebBrowserCtr::RefreshPosition(POINT /*mainWndPT*/) {}
void CWebBrowserCtr::OnUpdate() {}
void CWebBrowserCtr::OnMainWindowMove() {}
void CWebBrowserCtr::OnMainWindowResize() {}
#endif
