// sys/mac/render/render_mac.h - force-included into every engine translation unit of the
// ENGINE_RENDERER=d3d build (mk/engine.mk ENGINE_RENDER_FORCE; many engine files include render_a
// headers). Provides:
//   - <d3d9.h> (d3d9metal) + IDirect3D9Ex as a plain IDirect3D9 (render_a falls back to it)
//   - the Cocoa window layer's C interface (window_mac.h) for the patched d3d_Init
//   - the GDI-on-CoreText text subset (gdi_mac.h) for cuivectorfont / system_font / text_mgr
//   - the Win32 display-device API render_a's CD3D_Device uses to switch the desktop resolution
//     for fullscreen modes. On macOS the desktop mode is never changed (fullscreen = a borderless
//     window covering the screen, the Metal layer scales); EnumDisplaySettings reports the main
//     display (display_mac.cpp).
#ifndef LTMAC_RENDER_MAC_H
#define LTMAC_RENDER_MAC_H

#include "ltcompat.h"
#include <d3d9.h>
#include "window_mac.h"
#include "gdi_mac.h"

// Direct3D9Ex is not provided (render_a falls back to Direct3DCreate9, as on Windows XP).
typedef IDirect3D9 IDirect3D9Ex;
typedef IDirect3D9Ex *LPDIRECT3D9EX;

#ifndef RDH_RECTANGLES
#define RDH_RECTANGLES 1
#endif

#ifndef CCHDEVICENAME
#define CCHDEVICENAME 32
#endif
#ifndef CCHFORMNAME
#define CCHFORMNAME 32
#endif

#ifndef DM_PELSWIDTH   // compat/win32_shell.h provides DEVMODE + EnumDisplaySettings (newer compat)
typedef struct _devicemodeA {
	char  dmDeviceName[CCHDEVICENAME];
	WORD  dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
	DWORD dmFields;
	LONG  dmPositionX, dmPositionY;
	DWORD dmDisplayOrientation, dmDisplayFixedOutput;
	short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
	char  dmFormName[CCHFORMNAME];
	WORD  dmLogPixels;
	DWORD dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
	DWORD dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2;
	DWORD dmPanningWidth, dmPanningHeight;
} DEVMODEA, DEVMODE, *LPDEVMODE, *PDEVMODE;
#define LTMAC_RENDER_OWN_DEVMODE 1
#endif

typedef struct _DISPLAY_DEVICEA {
	DWORD cb;
	char  DeviceName[32];
	char  DeviceString[128];
	DWORD StateFlags;
	char  DeviceID[128];
	char  DeviceKey[128];
} DISPLAY_DEVICEA, DISPLAY_DEVICE, *PDISPLAY_DEVICE;

#define DISPLAY_DEVICE_ATTACHED_TO_DESKTOP 0x00000001
#define DISPLAY_DEVICE_PRIMARY_DEVICE      0x00000004
#ifdef LTMAC_RENDER_OWN_DEVMODE
#define ENUM_CURRENT_SETTINGS  ((DWORD)-1)
#define ENUM_REGISTRY_SETTINGS ((DWORD)-2)
#define DM_BITSPERPEL       0x00040000
#define DM_PELSWIDTH        0x00080000
#define DM_PELSHEIGHT       0x00100000
#define DM_DISPLAYFREQUENCY 0x00400000
#endif
#define CDS_FULLSCREEN      0x00000004
#define DISP_CHANGE_SUCCESSFUL 0
#define DISP_CHANGE_FAILED    (-1)

#ifdef __cplusplus
extern "C" {
#endif
BOOL EnumDisplayDevicesA(const char *device, DWORD devNum, DISPLAY_DEVICEA *dd, DWORD flags);
#ifdef LTMAC_RENDER_OWN_DEVMODE
BOOL EnumDisplaySettingsA(const char *device, DWORD modeNum, DEVMODEA *dm);
#endif
LONG ChangeDisplaySettingsExA(const char *device, DEVMODEA *dm, HWND wnd, DWORD flags, void *param);
LONG ChangeDisplaySettingsA(DEVMODEA *dm, DWORD flags);
#ifdef __cplusplus
}
#endif
#define EnumDisplayDevices EnumDisplayDevicesA
#ifndef EnumDisplaySettings
#define EnumDisplaySettings EnumDisplaySettingsA
#endif
#define ChangeDisplaySettingsEx ChangeDisplaySettingsExA
#define ChangeDisplaySettings ChangeDisplaySettingsA

#endif
