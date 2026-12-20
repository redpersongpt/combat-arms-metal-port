// sys/mac/misc_null.cpp - Windows-only services referenced by the engine, as stubs:
//   CA_URLDownloader (kernel/io/src/sys/win/CA_URLDownloader.cpp: UrlMon download) - used by
//   client_filemgr for URL files (URL textures: d3d_texture.cpp, d3dtexinterface.cpp) and, through
//   CA_URLDownloaderFactory (ifaces_mac.cpp), by CShell's URLInfoMgr for the banner XML.
//
// native port: CA_CreateURLDownloader returns NULL (PLAN_1TO1.md 2.4 item 3). On Windows it returns
// a downloader for any well-formed URL (Create only builds the URL moniker, no network); a dead
// URL fails later, in Update(). What the callers do with that:
//   - URLInfoMgr::ParseXMLData (pDownloader && pDownloader->Update()): the same as Windows with a
//     dead URL - it falls back to the local file.
//   - CClientFileMgr::AcquireURLDownloader: no texture either way, but Windows caches the downloader
//     in FileIdentifier::m_URLDownloader, while NULL is not cached; every acquire of a URL texture
//     calls this again and prints the console line again. Known deviation until the optional
//     downloader below exists.
#include "bdefs.h"
#include "sys/win/CA_URLDownloader.h" // kernel/io/src/sys/win

// TODO (optional, PLAN_1TO1.md WP-IFACE 3): NSURLSession with a short timeout + file:// URLs; it
// would also restore client_filemgr's per-file caching (the object exists even for a dead URL).
CA_IURLDownloader *CA_CreateURLDownloader(const char *szURL)
{
	dsi_ConsolePrint("URL download not available on macOS: %s", szURL ? szURL : "");
	return NULL;
}
