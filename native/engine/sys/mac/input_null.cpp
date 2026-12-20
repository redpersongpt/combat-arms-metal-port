// sys/mac/input_null.cpp - replaces kernel/src/sys/win/input.cpp (DirectInput 8).
// A complete InputMgr whose devices report nothing; bindings are remembered so that
// input_SaveBindings / GetDeviceBindings round-trip what autoexec.cfg set up.
//
// TODO(Phase 5/6): Cocoa backend (NSEvent keyboard/mouse -> the same action/trigger model).
#include "bdefs.h"
#include "input.h"

#include <string>
#include <vector>

namespace {

struct Binding {
	std::string device, trigger, action;
	float lo, hi;
};

struct State {
	bool initted;
	std::vector<std::pair<std::string, int> > actions;
	std::vector<Binding> bindings;
} g_State;

bool in_Init(InputMgr *, ConsoleState *) { g_State.initted = true; return true; }
void in_Term(InputMgr *) { g_State.initted = false; g_State.actions.clear(); g_State.bindings.clear(); }
bool in_IsInitted(InputMgr *) { return g_State.initted; }
void in_ListDevices(InputMgr *) { dsi_ConsolePrint("Input devices: (none - macOS input backend not implemented yet)"); }
long in_PlayJoystickEffect(InputMgr *, const char *, float, float) { return 0; }
void in_ReadInput(InputMgr *, BYTE *pActionsOn, float axisOffsets[3])
{
	// pActionsOn has one entry per action code; nothing is pressed.
	axisOffsets[0] = axisOffsets[1] = axisOffsets[2] = 0.0f;
}
bool in_FlushInputBuffers(InputMgr *) { return true; }
LTRESULT in_ClearInput() { return LT_OK; }
void in_AddAction(InputMgr *, const char *pActionName, int actionCode)
{
	g_State.actions.push_back(std::make_pair(std::string(pActionName ? pActionName : ""), actionCode));
}
bool in_EnableDevice(InputMgr *, const char *) { return true; }
bool in_ClearBindings(InputMgr *, const char *pDevice, const char *pTrigger)
{
	for (size_t i = 0; i < g_State.bindings.size();)
	{
		const Binding &b = g_State.bindings[i];
		if (_stricmp(b.device.c_str(), pDevice) == 0 && _stricmp(b.trigger.c_str(), pTrigger) == 0)
			g_State.bindings.erase(g_State.bindings.begin() + (long)i);
		else
			++i;
	}
	return true;
}
bool in_AddBinding(InputMgr *, const char *pDevice, const char *pTrigger, const char *pAction, float lo, float hi)
{
	Binding b = { pDevice ? pDevice : "", pTrigger ? pTrigger : "", pAction ? pAction : "", lo, hi };
	g_State.bindings.push_back(b);
	return true;
}
bool in_ScaleTrigger(InputMgr *, const char *, const char *, float, float, float, float) { return true; }
DeviceBinding *in_GetDeviceBindings(uint32) { return NULL; }
void in_FreeDeviceBindings(DeviceBinding *) {}
bool in_StartDeviceTrack(InputMgr *, uint32, uint32) { return false; }
bool in_TrackDevice(DeviceInput *, uint32 *pInOut) { if (pInOut) *pInOut = 0; return false; }
bool in_EndDeviceTrack() { return true; }
DeviceObject *in_GetDeviceObjects(uint32) { return NULL; }
void in_FreeDeviceObjects(DeviceObject *) {}
bool in_GetDeviceName(uint32, char *pStrBuffer, uint32 nBufferSize)
{
	if (pStrBuffer && nBufferSize)
		pStrBuffer[0] = 0;
	return false;
}
bool in_GetDeviceObjectName(char const *, uint32, char *pName, uint32 nLen)
{
	if (pName && nLen)
		pName[0] = 0;
	return false;
}
bool in_IsDeviceEnabled(const char *) { return false; }
bool in_ShowDeviceObjects(const char *) { return false; }
bool in_ShowInputDevices() { return false; }

InputMgr g_MacInputMgr = {
	in_Init, in_Term, in_IsInitted, in_ListDevices, in_PlayJoystickEffect, in_ReadInput,
	in_FlushInputBuffers, in_ClearInput, in_AddAction, in_EnableDevice, in_ClearBindings,
	in_AddBinding, in_ScaleTrigger, in_GetDeviceBindings, in_FreeDeviceBindings, in_StartDeviceTrack,
	in_TrackDevice, in_EndDeviceTrack, in_GetDeviceObjects, in_FreeDeviceObjects, in_GetDeviceName,
	in_GetDeviceObjectName, in_IsDeviceEnabled, in_ShowDeviceObjects, in_ShowInputDevices,
};

} // namespace

LTRESULT input_GetManager(InputMgr **pMgr)
{
	*pMgr = &g_MacInputMgr;
	return LT_OK;
}

// Same text format as the DirectInput version: "rangebind"/"enabledevice" console commands.
void input_SaveBindings(FILE *fp)
{
	if (!fp)
		return;
	for (size_t i = 0; i < g_State.bindings.size(); ++i)
	{
		const Binding &b = g_State.bindings[i];
		fprintf(fp, "rangebind \"%s\" \"%s\" %f %f \"%s\"\n", b.device.c_str(), b.trigger.c_str(), b.lo, b.hi,
			b.action.c_str());
	}
}
