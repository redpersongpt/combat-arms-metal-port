// net_nmwrapper_check.cpp - part of net_login_test, compiled with the NMWrapper library's flags
// (its stdafx.h is force-included like in the library): calls the messenger init exactly as
// CCBAGameClientShell::NMWrapperInit does (B7, K2: offline successful init).
#include "NMWrapper.h"
#include "ResFilter.h"   // IDS_* (enum eResString), as NMWrapper.cpp includes it

ILTClient *g_pLTClient = NULL;   // the messenger code prints through it on its failure paths only

extern "C" int net_nmwrapper_init(void *hwnd, unsigned *wmMessenger, unsigned *nmLog, unsigned *nmInitFailed,
                                  unsigned *idsInitOk)
{
    *wmMessenger = WM_MESSENGER_MESSAGE;
    *nmLog = NM_LOG;
    *nmInitFailed = NM_INIT_FAILED;
    *idsInitOk = IDS_NMLOG_INIT_OK;
    // CCBAGameClientShell::NMWrapperInit: Init(g_hMainWnd, GetPassport()) (no passport: "")
    return NMWrapper::GetInstance().Init((HWND)hwnd, "") ? 1 : 0;
}
