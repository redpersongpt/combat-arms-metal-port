// sys/mac/client_mac.cpp - the engine globals that kernel/src/sys/win/client.cpp (WinMain, the
// window and the message loop) defines and the rest of the engine uses. The start-up sequence
// itself lives in the host program (engine/tools/ca_engine_headless.cpp for Phase 3; the Cocoa app
// later).
#include "bdefs.h"
#include "client_mac.h"

int g_IsHeadlessClient = false;   // set by the host before ClientMgr init
int g_IsDedicatedServer = false;

ClientGlob g_ClientGlob;
uint32 g_EngineStartMS;
uint32 g_CurRunIteration = 0;
LONG g_lLoadingResLoaded = 0;
volatile LONG g_InitializeResource = false;
