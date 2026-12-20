// game/stubs/youtube_stub.cpp - replaces GAME/ClientShellDLL/ClientShellShared/YoutubeUploader.cpp.
//
// The Windows class ran Bandisoft's external uploader process (CreateProcess + pipes) to post a
// recorded video to YouTube. NATIVE_PORT.md decision 6: Bandicam/YouTube are not ported; an
// upload never starts and the status string says so.
#include "stdafx.h"
#include "YoutubeUploader.h"

CYoutubeUploader::CYoutubeUploader() : m_hThread(NULL)
{
	memset(&m_info, 0, sizeof(m_info));
	memset(&m_pi, 0, sizeof(m_pi));
	m_sStatus[0] = 0;
	InitializeCriticalSection(&m_CritSec);
}

CYoutubeUploader::~CYoutubeUploader()
{
	DeleteCriticalSection(&m_CritSec);
}

BOOL CYoutubeUploader::Upload(SUploadInfo * /*pInfo*/)
{
	LTStrCpy(m_sStatus, "YouTube upload is not available on macOS", sizeof(m_sStatus));
	return FALSE;
}

void CYoutubeUploader::Cancel() {}
BOOL CYoutubeUploader::IsUploading() { return FALSE; }

BOOL CYoutubeUploader::GetStatusString(LPTSTR lpStatus, int nBufferCnt)
{
	if (!lpStatus || nBufferCnt <= 0)
		return FALSE;
	LTStrCpy(lpStatus, m_sStatus, nBufferCnt);
	return TRUE;
}

void CYoutubeUploader::UploadProc() {}
unsigned int __stdcall CYoutubeUploader::_ThreadProc(void * /*param*/) { return 0; }
