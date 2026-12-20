/*
 * ifaces_mac.h - self-check of the interfaces the native engine registers for the game modules
 * (engine/sys/mac/ifaces_mac.cpp, wsinterface_mac.cpp; native/PLAN_1TO1.md WP-IFACE).
 */
#ifndef IFACES_MAC_H
#define IFACES_MAC_H

#include <stddef.h>

/* Looks the interfaces up the way the client shell does (holders by name and version) and calls
 * them like CShell: ILocaleManager (Traditional Chinese / 950, IsNT, US keyboard layout ->
 * UNSUPPORTED; ltmac_LocaleKeyboardLayout switches it), CA_IURLDownloaderFactory (downloader
 * NULL), CA_IHttpUploader (context NULL) and
 * ltmac_GetWSInterface() (GetHWID + Decrypt: watermark 0xFF2F3A99 + zero id, GetHWIDForNGS) - the
 * interface the host passes to SetWSInstance; the handoff itself (client_app.cpp) is not checked.
 * Writes a one-line summary to szDetail; returns true when everything matches. */
bool ltmac_CheckIfaces(char *szDetail, size_t nDetail);

#endif /* IFACES_MAC_H */
