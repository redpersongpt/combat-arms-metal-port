// sys/mac/video_null.cpp - the headless engine's (ENGINE_RENDERER=null) stand-in for
// kernel/src/sys/win/videomgr.cpp + binkvideomgrimpl.cpp: there is no D3D device to draw a movie
// with. The VideoMgr base class is kept (same code as videomgr.cpp); CreateVideoMgr returns NULL,
// which is what the Windows engine does when Bink cannot be initialised (no videos play).
//
// The d3d engine (the client) compiles the engine's own videomgr.cpp + binkvideomgrimpl.cpp on the
// native binkw32 instead (engine/sys/mac/bink_shim, decision K5, mk/sound.mk VIDEO_*).
#include "bdefs.h"
#include "videomgr.h"

extern int32 g_CV_VideoDebug;

void VideoMgr::UpdateVideos()
{
	uint32 nRunning = 0;
	for (MPOS pos = m_Videos; pos;)
	{
		VideoInst *pVideo = m_Videos.GetNext(pos);
		pVideo->Update();
		if (pVideo->GetVideoStatus() == LT_OK)
			++nRunning;
	}
	if (g_CV_VideoDebug)
		dsi_ConsolePrint("%d videos, %d active", m_Videos.GetSize(), nRunning);
}

void VideoMgr::OnRenderInit()
{
	for (MPOS pos = m_Videos; pos;)
		m_Videos.GetNext(pos)->OnRenderInit();
}

void VideoMgr::OnRenderTerm()
{
	for (MPOS pos = m_Videos; pos;)
		m_Videos.GetNext(pos)->OnRenderTerm();
}

VideoMgr *CreateVideoMgr(const char *pszName)
{
	dsi_ConsolePrint("Video: %s player not available on macOS yet (videos are skipped)", pszName ? pszName : "?");
	return LTNULL;
}
