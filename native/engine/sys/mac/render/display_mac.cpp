// sys/mac/render/display_mac.cpp - the Win32 display-device functions of render_mac.h for render_a's
// CD3D_Device (SetCurrentDisplaySetting / ChangeDisplaySetting / RestoreDisplaySetting).
// One display device (the main display, as CGMainDisplayID reports it); the desktop mode is never
// changed: ChangeDisplaySettingsEx succeeds without switching (fullscreen is a borderless window,
// see window_mac.mm), so RestoreDisplaySetting has nothing to undo either.
#include "bdefs.h"

extern "C" {

BOOL EnumDisplayDevicesA(const char *device, DWORD devNum, DISPLAY_DEVICEA *dd, DWORD flags)
{
	if (device || devNum != 0 || !dd)
		return FALSE;
	DWORD cb = dd->cb;
	memset(dd, 0, sizeof(*dd));
	dd->cb = cb;
	strlcpy(dd->DeviceName, "\\\\.\\DISPLAY1", sizeof(dd->DeviceName));
	strlcpy(dd->DeviceString, "Main display (Metal)", sizeof(dd->DeviceString));
	dd->StateFlags = DISPLAY_DEVICE_ATTACHED_TO_DESKTOP | DISPLAY_DEVICE_PRIMARY_DEVICE;
	return TRUE;
}

#ifdef LTMAC_RENDER_OWN_DEVMODE   // otherwise compat/win32_shell.cpp has it
BOOL EnumDisplaySettingsA(const char *device, DWORD modeNum, DEVMODEA *dm)
{
	if (!dm || (modeNum != ENUM_CURRENT_SETTINGS && modeNum != ENUM_REGISTRY_SETTINGS))
		return FALSE;
	int w = 0, h = 0;
	ltmac_GetMainDisplaySize(&w, &h);
	memset(dm, 0, sizeof(*dm));
	strlcpy(dm->dmDeviceName, "\\\\.\\DISPLAY1", sizeof(dm->dmDeviceName));
	dm->dmSize = sizeof(*dm);
	dm->dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
	dm->dmBitsPerPel = 32;
	dm->dmPelsWidth = w > 0 ? (DWORD)w : 1920;
	dm->dmPelsHeight = h > 0 ? (DWORD)h : 1080;
	dm->dmDisplayFrequency = 60;
	return TRUE;
}
#endif

LONG ChangeDisplaySettingsExA(const char *device, DEVMODEA *dm, HWND wnd, DWORD flags, void *param)
{
	return DISP_CHANGE_SUCCESSFUL;
}

LONG ChangeDisplaySettingsA(DEVMODEA *dm, DWORD flags)
{
	return DISP_CHANGE_SUCCESSFUL;
}

} // extern "C"
