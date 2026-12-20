// sys/mac/client_mac.h - engine start-up helpers shared by the macOS hosts.
#ifndef LTMAC_CLIENT_MAC_H
#define LTMAC_CLIENT_MAC_H

extern int g_IsHeadlessClient;
extern int g_IsDedicatedServer;

// dsys_interface.cpp
void dsi_SetConsoleEcho(bool bEcho);
extern bool g_bMacSkipClientShell;

#endif
