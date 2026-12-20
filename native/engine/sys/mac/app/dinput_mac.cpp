// sys/mac/app/dinput_mac.cpp - DirectInput 8 (dinput_mac.h) on the Cocoa input stream
// (macinput.h). See dinput_mac.h for the object model (matches Windows DirectInput 8).
//
// Semantics kept from DirectInput, because kernel/src/sys/win/input.cpp relies on them:
//   * SetDataFormat maps device objects to offsets of the application's data format (input.cpp
//     builds one 4-byte slot per bound trigger and indexes its trigger table with dwOfs >> 2);
//   * buffered data (DIPROP_BUFFERSIZE) holds only objects of the current format, is filled only
//     while the device is acquired, overflows with DI_BUFFEROVERFLOW, can be peeked (DIGDD_PEEK)
//     and flushed (rgdod NULL, count INFINITE);
//   * GetDeviceState: buttons 0x80/0 in one byte, relative axes = motion since the last call;
//   * foreground cooperative level: focus loss unacquires (state and buffers dropped), Acquire
//     fails with DIERR_OTHERAPPHASPRIO while the application is inactive.
#include "bdefs.h"
#include "dinput_mac.h"
#include "macinput.h"

#include <deque>
#include <mutex>
#include <string>
#include <vector>

// ---- GUIDs (the Windows SDK values) -------------------------------------------------------------
const GUID GUID_XAxis   = { 0xA36D02E0, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_YAxis   = { 0xA36D02E1, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_ZAxis   = { 0xA36D02E2, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_RxAxis  = { 0xA36D02F4, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_RyAxis  = { 0xA36D02F5, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_RzAxis  = { 0xA36D02E3, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_Slider  = { 0xA36D02E4, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_Button  = { 0xA36D02F0, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_Key     = { 0x55728220, 0xD33C, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_POV     = { 0xA36D02F2, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_Unknown = { 0xA36D02F3, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_SysMouse    = { 0x6F1D2B60, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_SysKeyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID GUID_Joystick    = { 0x6F1D2B70, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID IID_IDirectInput8A = { 0xBF798030, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };

namespace {

enum { KIND_KEYBOARD = 0, KIND_MOUSE = 1 };

struct Obj
{
	const GUID *guid;
	DWORD type;      // DIDFT_* | DIDFT_MAKEINSTANCE(n)
	DWORD defOfs;    // offset in the default format (c_dfDIKeyboard / c_dfDIMouse2)
	std::string name;
	int code;        // DIK (keyboard) / 0 X, 1 Y, 2 Z, 3+ button n-3 (mouse)
};

// DirectInput 8's English key names (GetKeyNameText) for the PC keyboard.
struct KeyName { int dik; const char *name; };
const KeyName kKeys[] = {
	{0x01, "Esc"}, {0x02, "1"}, {0x03, "2"}, {0x04, "3"}, {0x05, "4"}, {0x06, "5"}, {0x07, "6"}, {0x08, "7"},
	{0x09, "8"}, {0x0A, "9"}, {0x0B, "0"}, {0x0C, "-"}, {0x0D, "="}, {0x0E, "Backspace"}, {0x0F, "Tab"},
	{0x10, "Q"}, {0x11, "W"}, {0x12, "E"}, {0x13, "R"}, {0x14, "T"}, {0x15, "Y"}, {0x16, "U"}, {0x17, "I"},
	{0x18, "O"}, {0x19, "P"}, {0x1A, "["}, {0x1B, "]"}, {0x1C, "Enter"}, {0x1D, "Ctrl"}, {0x1E, "A"},
	{0x1F, "S"}, {0x20, "D"}, {0x21, "F"}, {0x22, "G"}, {0x23, "H"}, {0x24, "J"}, {0x25, "K"}, {0x26, "L"},
	{0x27, ";"}, {0x28, "'"}, {0x29, "`"}, {0x2A, "Shift"}, {0x2B, "\\"}, {0x2C, "Z"}, {0x2D, "X"},
	{0x2E, "C"}, {0x2F, "V"}, {0x30, "B"}, {0x31, "N"}, {0x32, "M"}, {0x33, ","}, {0x34, "."}, {0x35, "/"},
	{0x36, "Right Shift"}, {0x37, "Num *"}, {0x38, "Alt"}, {0x39, "Space"}, {0x3A, "Caps Lock"},
	{0x3B, "F1"}, {0x3C, "F2"}, {0x3D, "F3"}, {0x3E, "F4"}, {0x3F, "F5"}, {0x40, "F6"}, {0x41, "F7"},
	{0x42, "F8"}, {0x43, "F9"}, {0x44, "F10"}, {0x45, "Num Lock"}, {0x46, "Scroll Lock"}, {0x47, "Num 7"},
	{0x48, "Num 8"}, {0x49, "Num 9"}, {0x4A, "Num -"}, {0x4B, "Num 4"}, {0x4C, "Num 5"}, {0x4D, "Num 6"},
	{0x4E, "Num +"}, {0x4F, "Num 1"}, {0x50, "Num 2"}, {0x51, "Num 3"}, {0x52, "Num 0"}, {0x53, "Num Del"},
	{0x56, "\\"}, {0x57, "F11"}, {0x58, "F12"}, {0x64, "F13"}, {0x65, "F14"}, {0x66, "F15"},
	// keys of Apple extended / JIS / ABNT2 keyboards that the Cocoa layer maps (user32_mac.cpp)
	{0x67, "F16"}, {0x68, "F17"}, {0x69, "F18"}, {0x6A, "F19"}, {0x6B, "F20"}, {0x70, "Kana"},
	{0x73, "ABNT_C1"}, {0x7B, "Noconvert"}, {0x7D, "Yen"}, {0xB3, "Num ,"},
	{0x8D, "Num ="}, {0x9C, "Num Enter"}, {0x9D, "Right Ctrl"}, {0xB5, "Num /"}, {0xB7, "Prnt Scrn"},
	{0xB8, "Right Alt"}, {0xC5, "Pause"}, {0xC7, "Home"}, {0xC8, "Up"}, {0xC9, "Page Up"}, {0xCB, "Left"},
	{0xCD, "Right"}, {0xCF, "End"}, {0xD0, "Down"}, {0xD1, "Page Down"}, {0xD2, "Insert"}, {0xD3, "Delete"},
	{0xDB, "Left Windows"}, {0xDC, "Right Windows"}, {0xDD, "Application"},
};

const std::vector<Obj> &Objects(int kind)
{
	static std::vector<Obj> kb, mouse;
	if (kb.empty())
	{
		for (const KeyName &k : kKeys)
			kb.push_back({ &GUID_Key, (DWORD)(DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(k.dik)), (DWORD)k.dik, k.name, k.dik });
		mouse.push_back({ &GUID_XAxis, (DWORD)(DIDFT_RELAXIS | DIDFT_MAKEINSTANCE(0)), DIMOFS_X, "X-axis", 0 });
		mouse.push_back({ &GUID_YAxis, (DWORD)(DIDFT_RELAXIS | DIDFT_MAKEINSTANCE(1)), DIMOFS_Y, "Y-axis", 1 });
		mouse.push_back({ &GUID_ZAxis, (DWORD)(DIDFT_RELAXIS | DIDFT_MAKEINSTANCE(2)), DIMOFS_Z, "Wheel", 2 });
		for (int b = 0; b < 8; ++b)
		{
			char name[16];
			snprintf(name, sizeof(name), "Button %d", b);
			mouse.push_back({ &GUID_Button, (DWORD)(DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(3 + b)), (DWORD)(DIMOFS_BUTTON0 + b), name, 3 + b });
		}
	}
	return kind == KIND_KEYBOARD ? kb : mouse;
}

struct Event { int obj; DWORD data; DWORD time; DWORD seq; };

} // namespace

namespace ltmac_dinput {

struct DeviceImpl
{
	int kind;
	ULONG ref = 1;
	bool acquired = false;
	bool formatSet = false;
	bool overflow = false;
	DWORD bufferSize = 0;
	DWORD dataSize = 0;
	std::vector<int> appOfs;          // per object: offset in the application format, -1 = not in it
	std::deque<Event> buffer;
	LONG accum[3] = { 0, 0, 0 };      // mouse: relative motion since the last GetDeviceState
};

} // namespace ltmac_dinput

using ltmac_dinput::DeviceImpl;

namespace {

std::recursive_mutex g_lock;
std::vector<DeviceImpl *> g_devices;
bool g_keys[256];
bool g_buttons[8];
bool g_active = true;
DWORD g_sequence = 0;

int FindObjByCode(int kind, int code)
{
	const std::vector<Obj> &objs = Objects(kind);
	for (size_t i = 0; i < objs.size(); ++i)
		if (objs[i].code == code)
			return (int)i;
	return -1;
}

void Push(int kind, int code, DWORD data)
{
	int obj = FindObjByCode(kind, code);
	if (obj < 0)
		return;
	for (DeviceImpl *d : g_devices)
	{
		if (d->kind != kind || !d->acquired || !d->formatSet)
			continue;
		if (kind == KIND_MOUSE && code < 3)
			d->accum[code] += (LONG)data;
		if (d->bufferSize == 0 || obj >= (int)d->appOfs.size() || d->appOfs[obj] < 0)
			continue;
		if (d->buffer.size() >= d->bufferSize)
		{
			d->buffer.pop_front();
			d->overflow = true;
		}
		d->buffer.push_back({ obj, data, (DWORD)GetTickCount(), ++g_sequence });
	}
}

bool TypeMatches(DWORD want, const Obj &o)
{
	DWORD wantType = want & 0xFF & ~DIDFT_OPTIONAL;
	if (wantType && !(wantType & o.type & 0xFF))
		return false;
	if ((want & DIDFT_ANYINSTANCE) != DIDFT_ANYINSTANCE && DIDFT_GETINSTANCE(want) != DIDFT_GETINSTANCE(o.type))
		return false;
	return true;
}

} // namespace

// ---- raw input stream (macinput.h) --------------------------------------------------------------
namespace ltmac_input {

void PushKey(int dik, bool down)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (dik <= 0 || dik > 255 || g_keys[dik] == down)
		return;
	g_keys[dik] = down;
	Push(KIND_KEYBOARD, dik, down ? 0x80 : 0);
}

void PushMouseButton(int button, bool down)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (button < 0 || button >= 8 || g_buttons[button] == down)
		return;
	g_buttons[button] = down;
	Push(KIND_MOUSE, 3 + button, down ? 0x80 : 0);
}

void PushMouseMotion(int dx, int dy)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (dx) Push(KIND_MOUSE, 0, (DWORD)dx);
	if (dy) Push(KIND_MOUSE, 1, (DWORD)dy);
}

void PushMouseWheel(int delta)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (delta) Push(KIND_MOUSE, 2, (DWORD)delta);
}

void SetActive(bool active)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	g_active = active;
	if (!active)
	{
		memset(g_keys, 0, sizeof(g_keys));
		memset(g_buttons, 0, sizeof(g_buttons));
		for (DeviceImpl *d : g_devices)
		{
			d->acquired = false;
			d->buffer.clear();
			d->overflow = false;
			memset(d->accum, 0, sizeof(d->accum));
		}
	}
}

bool IsActive() { return g_active; }
bool IsKeyDown(int dik) { return dik > 0 && dik < 256 && g_keys[dik]; }
bool IsMouseButtonDown(int button) { return button >= 0 && button < 8 && g_buttons[button]; }

} // namespace ltmac_input

// ---- IDirectInputEffect (no force feedback) -------------------------------------------------------
ULONG IDirectInputEffect::Release() { delete this; return 0; }
HRESULT IDirectInputEffect::Unload() { return DI_OK; }
HRESULT IDirectInputEffect::Start(DWORD, DWORD) { return DIERR_UNSUPPORTED; }
HRESULT IDirectInputEffect::Stop() { return DI_OK; }
HRESULT IDirectInputEffect::SetParameters(LPCDIEFFECT, DWORD) { return DIERR_UNSUPPORTED; }

// ---- IDirectInputDevice8 ----------------------------------------------------------------------------
ULONG IDirectInputDevice8A::AddRef() { return ++m->ref; }

ULONG IDirectInputDevice8A::Release()
{
	ULONG r = --m->ref;
	if (r == 0)
	{
		std::lock_guard<std::recursive_mutex> g(g_lock);
		for (size_t i = 0; i < g_devices.size(); ++i)
			if (g_devices[i] == m)
			{
				g_devices.erase(g_devices.begin() + (long)i);
				break;
			}
		delete m;
		delete this;
	}
	return r;
}

HRESULT IDirectInputDevice8A::GetCapabilities(void *) { return DIERR_UNSUPPORTED; }

HRESULT IDirectInputDevice8A::EnumObjects(LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID ref, DWORD flags)
{
	if (!cb)
		return DIERR_INVALIDPARAM;
	const std::vector<Obj> &objs = Objects(m->kind);
	DWORD typeFilter = flags & 0xFF;
	for (const Obj &o : objs)
	{
		if (typeFilter && !(typeFilter & o.type & 0xFF))
			continue;
		DIDEVICEOBJECTINSTANCE inst;
		memset(&inst, 0, sizeof(inst));
		inst.dwSize = sizeof(inst);
		inst.guidType = *o.guid;
		inst.dwOfs = o.defOfs;
		inst.dwType = o.type;
		LTStrCpy(inst.tszName, o.name.c_str(), sizeof(inst.tszName));
		if (cb(&inst, ref) == DIENUM_STOP)
			break;
	}
	return DI_OK;
}

HRESULT IDirectInputDevice8A::GetProperty(LTMacDIProp prop, LPDIPROPHEADER pdiph)
{
	if (!pdiph)
		return DIERR_INVALIDPARAM;
	if (prop.id == DIPROP_BUFFERSIZE.id)
	{
		((DIPROPDWORD *)pdiph)->dwData = m->bufferSize;
		return DI_OK;
	}
	if (prop.id == DIPROP_AXISMODE.id)
	{
		((DIPROPDWORD *)pdiph)->dwData = DIPROPAXISMODE_REL;
		return DI_OK;
	}
	return DIERR_UNSUPPORTED;   // DIPROP_RANGE: relative axes have none
}

HRESULT IDirectInputDevice8A::SetProperty(LTMacDIProp prop, LPCDIPROPHEADER pdiph)
{
	if (!pdiph)
		return DIERR_INVALIDPARAM;
	if (prop.id == DIPROP_BUFFERSIZE.id)
	{
		std::lock_guard<std::recursive_mutex> g(g_lock);
		if (m->acquired)
			return DIERR_ACQUIRED;
		m->bufferSize = ((const DIPROPDWORD *)pdiph)->dwData;
		while (m->buffer.size() > m->bufferSize)
			m->buffer.pop_front();
		return DI_OK;
	}
	return DI_PROPNOEFFECT;
}

HRESULT IDirectInputDevice8A::Acquire()
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (!m->formatSet)
		return DIERR_INVALIDPARAM;
	if (!g_active)
		return DIERR_OTHERAPPHASPRIO;
	if (m->acquired)
		return DI_NOEFFECT;
	m->acquired = true;
	m->buffer.clear();
	m->overflow = false;
	memset(m->accum, 0, sizeof(m->accum));
	return DI_OK;
}

HRESULT IDirectInputDevice8A::Unacquire()
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (!m->acquired)
		return DI_NOEFFECT;
	m->acquired = false;
	m->buffer.clear();
	m->overflow = false;
	return DI_OK;
}

HRESULT IDirectInputDevice8A::GetDeviceState(DWORD cbData, LPVOID data)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (!m->acquired)
		return g_active ? DIERR_NOTACQUIRED : DIERR_INPUTLOST;
	if (!data)
		return DIERR_INVALIDPARAM;
	memset(data, 0, cbData);
	const std::vector<Obj> &objs = Objects(m->kind);
	for (size_t i = 0; i < objs.size() && i < m->appOfs.size(); ++i)
	{
		int ofs = m->appOfs[i];
		if (ofs < 0)
			continue;
		const Obj &o = objs[i];
		if (o.type & DIDFT_BUTTON)
		{
			if ((DWORD)ofs + 1 > cbData)
				continue;
			bool down = m->kind == KIND_KEYBOARD ? g_keys[o.code] : g_buttons[o.code - 3];
			((BYTE *)data)[ofs] = down ? 0x80 : 0;
		}
		else
		{
			if ((DWORD)ofs + 4 > cbData)
				continue;
			LONG v = m->accum[o.code];
			memcpy((BYTE *)data + ofs, &v, 4);
		}
	}
	memset(m->accum, 0, sizeof(m->accum));
	return DI_OK;
}

HRESULT IDirectInputDevice8A::GetDeviceData(DWORD cbObjectData, LPDIDEVICEOBJECTDATA rgdod, LPDWORD pdwInOut, DWORD flags)
{
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (!pdwInOut)
		return DIERR_INVALIDPARAM;
	if (!m->acquired)
	{
		*pdwInOut = 0;
		return g_active ? DIERR_NOTACQUIRED : DIERR_INPUTLOST;
	}
	if (m->bufferSize == 0)
	{
		*pdwInOut = 0;
		return DIERR_NOTBUFFERED;
	}
	if (rgdod && cbObjectData < sizeof(DIDEVICEOBJECTDATA) - sizeof(UINT_PTR))
		return DIERR_INVALIDPARAM;
	DWORD want = *pdwInOut;
	DWORD n = 0;
	const bool peek = (flags & DIGDD_PEEK) != 0;
	for (size_t i = 0; i < m->buffer.size() && n < want; ++i, ++n)
	{
		if (!rgdod)
			continue;
		const Event &e = m->buffer[i];
		DIDEVICEOBJECTDATA *out = (DIDEVICEOBJECTDATA *)((BYTE *)rgdod + (size_t)n * cbObjectData);
		memset(out, 0, cbObjectData);
		out->dwOfs = (DWORD)m->appOfs[e.obj];
		out->dwData = e.data;
		out->dwTimeStamp = e.time;
		out->dwSequence = e.seq;
	}
	*pdwInOut = n;
	HRESULT hr = m->overflow ? DI_BUFFEROVERFLOW : DI_OK;
	if (!peek)
	{
		m->buffer.erase(m->buffer.begin(), m->buffer.begin() + (long)n);
		m->overflow = false;
	}
	return hr;
}

HRESULT IDirectInputDevice8A::GetDeviceData(DWORD cbObjectData, LPDIDEVICEOBJECTDATA rgdod, unsigned long *pdwInOut, DWORD flags)
{
	if (!pdwInOut)
		return DIERR_INVALIDPARAM;
	DWORD n = *pdwInOut > 0xFFFFFFFFul ? 0xFFFFFFFFu : (DWORD)*pdwInOut;
	HRESULT hr = GetDeviceData(cbObjectData, rgdod, &n, flags);
	*pdwInOut = n;
	return hr;
}

HRESULT IDirectInputDevice8A::SetDataFormat(LPCDIDATAFORMAT df)
{
	if (!df || df->dwObjSize < sizeof(DIOBJECTDATAFORMAT))
		return DIERR_INVALIDPARAM;
	std::lock_guard<std::recursive_mutex> g(g_lock);
	if (m->acquired)
		return DIERR_ACQUIRED;
	const std::vector<Obj> &objs = Objects(m->kind);
	std::vector<int> ofs(objs.size(), -1);
	for (DWORD i = 0; i < df->dwNumObjs; ++i)
	{
		const DIOBJECTDATAFORMAT &f = *(const DIOBJECTDATAFORMAT *)((const BYTE *)df->rgodf + (size_t)i * df->dwObjSize);
		int found = -1;
		for (size_t k = 0; k < objs.size(); ++k)
		{
			if (ofs[k] >= 0 || !TypeMatches(f.dwType, objs[k]))
				continue;
			if (f.pguid && !(*f.pguid == *objs[k].guid))
				continue;
			found = (int)k;
			break;
		}
		if (found < 0)
		{
			if (f.dwType & DIDFT_OPTIONAL)
				continue;
			return DIERR_INVALIDPARAM;
		}
		ofs[found] = (int)f.dwOfs;
	}
	m->appOfs.swap(ofs);
	m->dataSize = df->dwDataSize;
	m->formatSet = true;
	m->buffer.clear();
	m->overflow = false;
	return DI_OK;
}

HRESULT IDirectInputDevice8A::SetCooperativeLevel(HWND, DWORD) { return DI_OK; }

HRESULT IDirectInputDevice8A::GetObjectInfo(LPDIDEVICEOBJECTINSTANCE pdidoi, DWORD obj, DWORD how)
{
	if (!pdidoi)
		return DIERR_INVALIDPARAM;
	const std::vector<Obj> &objs = Objects(m->kind);
	for (size_t k = 0; k < objs.size(); ++k)
	{
		const Obj &o = objs[k];
		bool match = false;
		if (how == DIPH_BYID)
			match = DIDFT_GETINSTANCE(obj) == DIDFT_GETINSTANCE(o.type) && (obj & 0xFF & o.type);
		else if (how == DIPH_BYOFFSET)
			match = k < m->appOfs.size() && m->appOfs[k] == (int)obj;
		if (!match)
			continue;
		DWORD size = pdidoi->dwSize ? pdidoi->dwSize : (DWORD)sizeof(*pdidoi);
		memset(pdidoi, 0, size < sizeof(*pdidoi) ? size : sizeof(*pdidoi));
		pdidoi->dwSize = size;
		pdidoi->guidType = *o.guid;
		pdidoi->dwOfs = (k < m->appOfs.size() && m->appOfs[k] >= 0) ? (DWORD)m->appOfs[k] : o.defOfs;
		pdidoi->dwType = o.type;
		LTStrCpy(pdidoi->tszName, o.name.c_str(), sizeof(pdidoi->tszName));
		return DI_OK;
	}
	return DIERR_OBJECTNOTFOUND;
}

static void FillDeviceInstance(int kind, DIDEVICEINSTANCE *p)
{
	memset(p, 0, sizeof(*p));
	p->dwSize = sizeof(*p);
	p->guidInstance = kind == KIND_KEYBOARD ? GUID_SysKeyboard : GUID_SysMouse;
	p->guidProduct = p->guidInstance;
	// subtype 4 = DI8DEVTYPEKEYBOARD_PCENH, 2 = DI8DEVTYPEMOUSE_UNKNOWN... (as Windows reports them)
	p->dwDevType = kind == KIND_KEYBOARD ? (DI8DEVTYPE_KEYBOARD | (4 << 8)) : (DI8DEVTYPE_MOUSE | (2 << 8));
	LTStrCpy(p->tszInstanceName, kind == KIND_KEYBOARD ? "Keyboard" : "Mouse", sizeof(p->tszInstanceName));
	LTStrCpy(p->tszProductName, kind == KIND_KEYBOARD ? "Keyboard" : "Mouse", sizeof(p->tszProductName));
}

HRESULT IDirectInputDevice8A::GetDeviceInfo(LPDIDEVICEINSTANCE pdidi)
{
	if (!pdidi)
		return DIERR_INVALIDPARAM;
	FillDeviceInstance(m->kind, pdidi);
	return DI_OK;
}

HRESULT IDirectInputDevice8A::Poll() { return DI_NOEFFECT; }

HRESULT IDirectInputDevice8A::CreateEffect(const GUID &, LPCDIEFFECT, LPDIRECTINPUTEFFECT *ppdeff, void *)
{
	if (ppdeff)
		*ppdeff = NULL;
	return DIERR_UNSUPPORTED;
}

// ---- IDirectInput8 ----------------------------------------------------------------------------------
ULONG IDirectInput8A::AddRef() { return ++m_ref; }
ULONG IDirectInput8A::Release()
{
	ULONG r = --m_ref;
	if (r == 0)
		delete this;
	return r;
}

HRESULT IDirectInput8A::CreateDevice(const GUID &guid, LPDIRECTINPUTDEVICE8A *ppDevice, void *)
{
	if (!ppDevice)
		return DIERR_INVALIDPARAM;
	*ppDevice = NULL;
	int kind;
	if (guid == GUID_SysKeyboard)
		kind = KIND_KEYBOARD;
	else if (guid == GUID_SysMouse)
		kind = KIND_MOUSE;
	else
		return DIERR_DEVICENOTREG;
	IDirectInputDevice8A *dev = new IDirectInputDevice8A;
	dev->m = new DeviceImpl;
	dev->m->kind = kind;
	{
		std::lock_guard<std::recursive_mutex> g(g_lock);
		g_devices.push_back(dev->m);
	}
	*ppDevice = dev;
	return DI_OK;
}

HRESULT IDirectInput8A::EnumDevices(DWORD devType, LPDIENUMDEVICESCALLBACKA cb, LPVOID ref, DWORD)
{
	if (!cb)
		return DIERR_INVALIDPARAM;
	// devType: 0 = all, a DI8DEVCLASS_* (2 pointer, 3 keyboard, 4 game controllers) or a DI8DEVTYPE_*
	const int kinds[2] = { KIND_KEYBOARD, KIND_MOUSE };
	for (int kind : kinds)
	{
		bool want = devType == 0 ||
			(kind == KIND_KEYBOARD && (devType == 3 || devType == DI8DEVTYPE_KEYBOARD)) ||
			(kind == KIND_MOUSE && (devType == 2 || devType == DI8DEVTYPE_MOUSE));
		if (!want)
			continue;
		DIDEVICEINSTANCE inst;
		FillDeviceInstance(kind, &inst);
		if (cb(&inst, ref) == DIENUM_STOP)
			break;
	}
	return DI_OK;
}

HRESULT IDirectInput8A::GetDeviceStatus(const GUID &guid)
{
	return (guid == GUID_SysKeyboard || guid == GUID_SysMouse) ? DI_OK : DIERR_DEVICENOTREG;
}

HRESULT IDirectInput8A::Initialize(HINSTANCE, DWORD) { return DI_OK; }

HRESULT DirectInput8Create(HINSTANCE, DWORD dwVersion, const GUID &riid, LPVOID *ppvOut, void *)
{
	if (!ppvOut)
		return DIERR_INVALIDPARAM;
	*ppvOut = NULL;
	if (dwVersion < 0x0800)
		return DIERR_OLDDIRECTINPUTVERSION;
	if (!(riid == IID_IDirectInput8A))
		return DIERR_NOINTERFACE;
	*ppvOut = new IDirectInput8A;
	return DI_OK;
}

// ---- predefined data formats ----------------------------------------------------------------------
static DIOBJECTDATAFORMAT g_kbObjs[256];
static DIOBJECTDATAFORMAT g_mouseObjs[11] = {
	{ &GUID_XAxis, DIMOFS_X, DIDFT_AXIS | DIDFT_ANYINSTANCE, 0 },
	{ &GUID_YAxis, DIMOFS_Y, DIDFT_AXIS | DIDFT_ANYINSTANCE, 0 },
	{ &GUID_ZAxis, DIMOFS_Z, DIDFT_AXIS | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0 },
	{ NULL, DIMOFS_BUTTON0, DIDFT_BUTTON | DIDFT_ANYINSTANCE, 0 },
	{ NULL, DIMOFS_BUTTON1, DIDFT_BUTTON | DIDFT_ANYINSTANCE, 0 },
	{ NULL, DIMOFS_BUTTON2, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0 },
	{ NULL, DIMOFS_BUTTON3, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0 },
	{ NULL, DIMOFS_BUTTON4, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0 },
	{ NULL, DIMOFS_BUTTON5, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0 },
	{ NULL, DIMOFS_BUTTON6, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0 },
	{ NULL, DIMOFS_BUTTON7, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0 },
};
static struct KbFormatInit
{
	KbFormatInit()
	{
		for (int i = 0; i < 256; ++i)
		{
			g_kbObjs[i].pguid = &GUID_Key;
			g_kbObjs[i].dwOfs = (DWORD)i;
			g_kbObjs[i].dwType = DIDFT_BUTTON | DIDFT_OPTIONAL | DIDFT_MAKEINSTANCE(i);
			g_kbObjs[i].dwFlags = 0;
		}
	}
} g_kbFormatInit;

const DIDATAFORMAT c_dfDIKeyboard = { sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_RELAXIS, 256, 256, g_kbObjs };
const DIDATAFORMAT c_dfDIMouse  = { sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_RELAXIS, sizeof(DIMOUSESTATE), 7, g_mouseObjs };
const DIDATAFORMAT c_dfDIMouse2 = { sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_RELAXIS, sizeof(DIMOUSESTATE2), 11, g_mouseObjs };
// No joysticks are enumerated; the formats exist for input.cpp's (unreached) joystick path.
const DIDATAFORMAT c_dfDIJoystick  = { sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_ABSAXIS, sizeof(DIJOYSTATE), 0, NULL };
const DIDATAFORMAT c_dfDIJoystick2 = { sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_ABSAXIS, sizeof(DIJOYSTATE), 0, NULL };
