/*
 * ltmac_hooks.h - contracts between the native port's work packages (native/PLAN_1TO1.md 2.17).
 *
 * Each hook has a weak default in ltmac_hooks_default.cpp; the owning work package provides
 * the strong definition in its own file, so packages can land independently.
 */
#ifndef LTMAC_HOOKS_H
#define LTMAC_HOOKS_H

#include <stdint.h>

class CWSInterface;

/* WP-IFACE: WinLicense/HWID interface handed to the client shell (default: NULL). */
CWSInterface *ltmac_GetWSInterface();
/* WP-IFACE: keyboard layout change (WM_INPUTLANGCHANGE lParam) for ILocaleManager. */
void ltmac_LocaleKeyboardLayout(uintptr_t hkl);
/* WP-DATA: prepares the writable data root and returns the game directory to chdir to
 * (default: $CA_GAME_DIR or the built-in development path; NULL = keep the current one). */
const char *ltmac_PrepareDataRoot(int argc, char **argv);
/* WP-HOST: modal alert on the main thread (default: stderr). */
void ltmac_ShowAlert(const char *title, const char *text);
/* WP-HOST: Objective-C autorelease pool around non-Cocoa loops (default: no-op). */
void *ltmac_PoolPush(void);
void ltmac_PoolPop(void *pool);

#endif /* LTMAC_HOOKS_H */
