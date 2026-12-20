// game/autotest/ui_text_probe.cpp - native port: the visible UI text of CShell for the -autotest
// driver (engine/sys/mac/app/host_autotest.cpp: click-text, log-ui-text). Development only: nothing
// in the game calls it; the driver looks the function up in CShell.dylib with dlsym.
//
// native_autotest_ui_text(text, out, max) walks UiLib's root controls (CUISystemMgr, in the order
// they are drawn and hit-tested) and every visible child, including the open drop list of a combo
// box (CUIComboBox draws its list itself, it is not one of its children), and reports each control
// whose GetText() is `text` (ASCII case-insensitive, surrounding blanks ignored; NULL: every
// control with text) with its rectangle in client pixels: UI coordinates times the screen ratio
// CUISystemMgr divides the mouse position by (_WINDOW_MODE), the control's offset and the scroll
// position of the lists it is in (CUIControl::AdjustScrollOffset in reverse). A control inside a
// list with an enabled scroller also gets the list's rectangle (the part that is drawn): a row
// scrolled out of it cannot be clicked until the list is scrolled.
// Returns the number of matches (out[] holds the first `max`).
// (what UiLib's own stdafx.h puts in front of its headers)
#include "tinyxml/tinyxml.h"
#include "i_sys_font_mgr.h"
#include "UILib.h"

#include "ui_text_probe.h"
#include "PlayerStats.h"
#include "PlayerMgr.h"
#include "CharacterInformation.h"
#include "../CombatArms/CBAMoveMgr.h"
#include "WeaponMgr.h"

#include <cmath>
#include <string>
#include <vector>

namespace {

// private / protected members read through an explicit instantiation (access is not checked there)
template <typename Tag, typename Tag::type M>
struct NativeRob
{
	friend typename Tag::type NativeMember(Tag) { return M; }
};
struct RootsTag { typedef UICtrlArray CUISystemMgr::*type; friend type NativeMember(RootsTag); };
struct RatioXTag { typedef float CUISystemMgr::*type; friend type NativeMember(RatioXTag); };
struct RatioYTag { typedef float CUISystemMgr::*type; friend type NativeMember(RatioYTag); };
struct OffXTag { typedef int CUIControl::*type; friend type NativeMember(OffXTag); };
struct OffYTag { typedef int CUIControl::*type; friend type NativeMember(OffYTag); };
struct MaxSpeedTag { typedef LTFLOAT (CMoveMgr::*type)() const; friend type NativeMember(MaxSpeedTag); };
template struct NativeRob<MaxSpeedTag, &CMoveMgr::GetMaxVelMag>;
template struct NativeRob<RootsTag, &CUISystemMgr::m_controlArray>;
template struct NativeRob<RatioXTag, &CUISystemMgr::m_fXScreenRatio>;
template struct NativeRob<RatioYTag, &CUISystemMgr::m_fYScreenRatio>;
template struct NativeRob<OffXTag, &CUIControl::m_nOffsetX>;
template struct NativeRob<OffYTag, &CUIControl::m_nOffsetY>;

std::string Utf8(const wchar_t *p)
{
	std::string s;
	for (; p && *p; ++p)
	{
		unsigned c = (unsigned short)*p;
		if (c >= 0xD800 && c < 0xDC00 && p[1] >= 0xDC00 && p[1] < 0xE000)
			c = 0x10000 + ((c - 0xD800) << 10) + ((unsigned short)*++p - 0xDC00);
		if (c < 0x80)
			s += (char)c;
		else if (c < 0x800)
			s += (char)(0xC0 | c >> 6), s += (char)(0x80 | (c & 63));
		else if (c < 0x10000)
			s += (char)(0xE0 | c >> 12), s += (char)(0x80 | ((c >> 6) & 63)), s += (char)(0x80 | (c & 63));
		else
			s += (char)(0xF0 | c >> 18), s += (char)(0x80 | ((c >> 12) & 63)), s += (char)(0x80 | ((c >> 6) & 63)),
				s += (char)(0x80 | (c & 63));
	}
	return s;
}

std::string Trim(const std::string &s)
{
	size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
	return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

bool SameText(const std::string &a, const std::string &b)
{
	if (a.size() != b.size())
		return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
			return false;
	return true;
}

struct Probe
{
	const char *want;      // NULL: every text
	float rx, ry;          // CUISystemMgr's screen ratio
	NativeAutotestUIText *out;
	int max, n;
};

struct Clip
{
	bool on;
	int x, y, w, h;
	bool drop;     // inside an open combo box list
};

void Visit(Probe &pr, CUIControl *p, int dx, int dy, const Clip &clip, int depth)
{
	if (!p || !p->IsVisible() || depth > 64)
		return;
	const LTIntPt base = p->GetBasePos();
	const int ux = base.x + p->*NativeMember(OffXTag()) + dx, uy = base.y + p->*NativeMember(OffYTag()) + dy;
	if (const wchar_t *t = p->GetText())
	{
		std::string s = Trim(Utf8(t));
		if (!s.empty() && (!pr.want || SameText(s, pr.want)))
		{
			if (pr.n < pr.max)
			{
				NativeAutotestUIText &m = pr.out[pr.n];
				memset(&m, 0, sizeof(m));
				m.x = (int)(ux * pr.rx);
				m.y = (int)(uy * pr.ry);
				m.w = (int)(p->GetWidth() * pr.rx);
				m.h = (int)(p->GetHeight() * pr.ry);
				m.clipped = clip.on ? 1 : 0;
				m.clipX = clip.x, m.clipY = clip.y, m.clipW = clip.w, m.clipH = clip.h;
				m.dropList = clip.drop ? 1 : 0;
				const CUIRTTI *pRTTI = p->GetRTTI();
				snprintf(m.cls, sizeof(m.cls), "%s", pRTTI && pRTTI->m_szName ? pRTTI->m_szName : "?");
				snprintf(m.text, sizeof(m.text), "%s", s.c_str());
			}
			++pr.n;
		}
	}
	// the children: shifted by this control's scroll position, clipped to it while it scrolls
	Clip inner = clip;
	CUIScrollBar *pScroller = p->GetScroller();
	if (pScroller && pScroller->IsEnable())
	{
		inner.on = true;
		inner.x = (int)(ux * pr.rx);
		inner.y = (int)(uy * pr.ry);
		inner.w = (int)(p->GetWidth() * pr.rx);
		inner.h = (int)(p->GetHeight() * pr.ry);
	}
	const LTIntPt scroll = p->GetScrollOffset();
	CUIControl::UICtrlList &kids = p->GetControlList();
	for (size_t i = 0; i < kids.size(); ++i)
		Visit(pr, kids[i], dx + scroll.x, dy + scroll.y, inner, depth + 1);
	if (UIIsClassOf(CUIComboBox, p) && static_cast<CUIComboBox *>(p)->IsVisibleElementList())
	{
		Clip list = clip;
		list.drop = true;
		Visit(pr, static_cast<CUIComboBox *>(p)->GetListControl(), dx, dy, list, depth + 1);
	}
}

} // namespace

extern "C" __attribute__((visibility("default")))
int native_autotest_ui_text(const char *text, NativeAutotestUIText *out, int max)
{
	CUISystemMgr *pSys = CUISystemMgr::GetInstance();
	if (!pSys)
		return 0;
	Probe pr;
	pr.want = text && *text ? text : NULL;
	pr.rx = pSys->*NativeMember(RatioXTag());
	pr.ry = pSys->*NativeMember(RatioYTag());
	if (!(pr.rx > 0.0f))
		pr.rx = 1.0f;
	if (!(pr.ry > 0.0f))
		pr.ry = 1.0f;
	pr.out = out;
	pr.max = out ? max : 0;
	pr.n = 0;
	const Clip none = { false, 0, 0, 0, 0, false };
	UICtrlArray &roots = pSys->*NativeMember(RootsTag());
	for (size_t i = 0; i < roots.size(); ++i)
		Visit(pr, roots[i], 0, 0, none, 0);
	return pr.n;
}

// native_autotest_player_health(&max): the player's health as CShell's HUD has it (CPlayerStats,
// from the server's updates), -1 without player stats; for the driver's expect-hurt (a Fireteam
// wave's attack: the player was hit)
extern "C" __attribute__((visibility("default")))
int native_autotest_player_health(int *pMax)
{
	if (!g_pPlayerStats)
		return -1;
	if (pMax)
		*pMax = (int)g_pPlayerStats->GetMaxHealth();
	return (int)g_pPlayerStats->GetHealth();
}

// Read after the player has spawned and selected a weapon, rather than while the bots are created
// (the player has no current weapon or character FX at that earlier point).
extern "C" __attribute__((visibility("default")))
void native_autotest_log_player_speed()
{
    if (!g_pPlayerMgr || !g_pPlayerStats || !g_pWeaponMgr) return;
    CCBAMoveMgr* move = dynamic_cast<CCBAMoveMgr*>(g_pPlayerMgr->GetMoveMgr());
    const WEAPON* hand = g_pWeaponMgr->GetWeapon(g_pPlayerStats->GetCurrentWeapon());
    const WEAPON* knife = g_pWeaponMgr->GetWeapon(354);
    CCharModelInfoMgr* model = CharInfo::Instance().GetCharModelInfoMgr();
    if (!move || !hand || !model) return;
    fprintf(stderr, "native player speed: inventory speed=%.1f penalty=%.3f (weapon %d %.3f) knife %.3f dash-vel=%.1f SP %d -%d/s +%d/s\n",
        CharInfo::Instance().GetItemListMgr()->GetTotalStatus(STATUS_ITEM_SPEED), move->GetMovementPenalty(),
        (int)g_pPlayerStats->GetCurrentWeapon(), hand->GetMovePenalty(), knife ? knife->GetMovePenalty() : 0.f,
        model->GetMaxVelocity(), model->GetDashMaxStamina(), model->GetDashGauge(), model->GetDashGaugeRec());
}

extern "C" __attribute__((visibility("default")))
int native_autotest_player_motion(NativeAutotestPlayerMotion* out)
{
    if (!out || !g_pPlayerMgr || !g_pPlayerStats) return 0;
    CMoveMgr* move = g_pPlayerMgr->GetMoveMgr();
    if (!move || !move->GetObject()) return 0;
    const LTVector v = move->GetVelocity();
    out->maxSpeed = (move->*NativeMember(MaxSpeedTag()))();
    out->stamina = g_pPlayerStats->GetDashCurrentStamina();
    out->velocity = std::sqrt(v.x * v.x + v.z * v.z);
    out->frameTime = g_pLTClient->GetFrameTime();
    return 1;
}
