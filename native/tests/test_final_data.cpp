// test_final_data - the Final_BR keys against the retail data (PLAN_1TO1.md K1 / B4, WP-FINAL).
//
// The installed data is the Final_BR client's: CA_CONFIG=final compiles the game's Final keys
// and file names, and this test checks them against the files, with the same calls the game makes:
//   1. XML.rez screen/popup/HUD XML (XMLLoader, XMLBaseScreen, XMLPopup, XMLToolTip, HUDXMLBase,
//      ItemCategoryMGR): TiMemoryHolder::LoadFromFile = CCryptMgrTwoFish(COMBAT_CRYPT_KEY_TXT,
//      COMBAT_CRYPT_CIPHER_IV).DecryptAlmost -> must be XML text. Without a key (Release_BR) it is not.
//   2. Profiles/player.txt (ProfileMgr, Blowfish "seungho"), Game/Etc/C_P.txt + C_PV.txt
//      (ServerItemPrice), QuickJoinInfo.txt (QuickJoinConfigButeMgr), CustomChangeInfo.txt /
//      CustomChangeSlot.txt (CustomCondition/CustomOpenSlotButeMgr): CButeMgr::Parse(file, "seungho");
//      Game/Etc/CartList.txt (CartListButeMgr) and BGMUserProfile.txt (BGMUserProfile):
//      CButeMgr::Parse(file, "SSong0815!1"). Each must parse into named tags.
// Every file must exist (a missing one fails: an earlier Final run may have deleted it, see B3);
// FINAL_DATA_ALLOW_MISSING=1 skips missing files instead (a partial data set).
// usage: test_final_data <game dir>   (the files are read, never written)
#include "stdafx.h"     // LIBS/ButeMgr/stdafx.h
#include "butemgr.h"
#include "rezmgr.h"
#include "CryptMgrTwoFish.h"
#include "COMBAT_CRYPT_KEY.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <vector>

void *DefStdlithAlloc(uint32 size) { return malloc(size); }
void DefStdlithFree(const void *ptr) { free(const_cast<void *>(ptr)); }

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static void quiet(const char *) {}

struct TagCount { int n, printable; };
static bool count_tags(const char *tag, void *ctx)
{
	TagCount *c = (TagCount *)ctx;
	++c->n;
	bool ok = tag && *tag;
	for (const char *p = tag; ok && *p; ++p)
		ok = isprint((unsigned char)*p) != 0;
	if (ok)
		++c->printable;
	return true;
}

static bool looks_like_xml(const std::vector<unsigned char> &b)
{
	size_t i = 0;
	if (b.size() >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF)
		i = 3;
	for (;;)
	{
		while (i < b.size() && (b[i] == ' ' || b[i] == '\r' || b[i] == '\n' || b[i] == '\t'))
			++i;
		// five *_BR.XML files start with "// <comment>" lines before the document
		if (i + 1 < b.size() && b[i] == '/' && b[i + 1] == '/')
		{
			while (i < b.size() && b[i] != '\n')
				++i;
			continue;
		}
		break;
	}
	return i + 1 < b.size() && b[i] == '<' && (b[i + 1] == '?' || b[i + 1] == '!' || isalpha(b[i + 1]));
}

struct XmlStats { int items, xml_final, xml_raw; std::string sample; };

static void walk_xml(CRezMgr &mgr, CRezDir *dir, const std::string &path, XmlStats &st)
{
	for (CRezTyp *t = dir->GetFirstType(); t; t = dir->GetNextType(t))
	{
		for (CRezItm *it = dir->GetFirstItem(t); it; it = dir->GetNextItem(it))
		{
			char type[8] = {0};
			mgr.TypeToStr(it->GetType(), type);
			if (strcasecmp(type, "XML") != 0 || it->GetSize() < 32)
				continue;
			std::vector<unsigned char> buf(it->GetSize());
			if (!it->Get(buf.data()))
				continue;
			++st.items;
			if (looks_like_xml(buf))
				++st.xml_raw;
			CCryptMgrTwoFish tf(COMBAT_CRYPT_KEY_TXT, COMBAT_CRYPT_CIPHER_IV);
			tf.DecryptAlmost(buf.data(), (int)buf.size());
			if (looks_like_xml(buf))
			{
				++st.xml_final;
				if (st.sample.empty())
					st.sample = path + it->GetName() + "." + type;
			}
			else
			{
				printf("    not XML after decryption: %s%s.%s (%u bytes):", path.c_str(), it->GetName(), type,
					(unsigned)buf.size());
				for (size_t i = 0; i < 12 && i < buf.size(); ++i)
					printf(" %02x", buf[i]);
				printf("\n");
			}
		}
	}
	for (CRezDir *d = dir->GetFirstSubDir(); d; d = dir->GetNextSubDir(d))
		walk_xml(mgr, d, path + d->GetDirName() + "/", st);
}

static bool g_allowMissing = false;

// Parses <dir>/<rel> with the key; returns false (and fails, unless FINAL_DATA_ALLOW_MISSING=1)
// when the file is missing. pWidth: [Display] ScreenWidth (profile only).
static bool check_bute(const std::string &dir, const char *rel, const char *key, int *pWidth = NULL)
{
	std::string path = dir + "/" + rel;
	struct stat sb;
	if (stat(path.c_str(), &sb) != 0)
	{
		printf("  %-32s MISSING%s\n", rel, g_allowMissing ? " (skipped, FINAL_DATA_ALLOW_MISSING=1)" : "");
		if (!g_allowMissing)
			CHECK(!"file missing");
		return false;
	}
	CButeMgr bm;
	bm.Init(quiet);
	bool ok = bm.Parse(CString(path.c_str()), key);
	TagCount c = {0, 0};
	if (ok)
		bm.GetTags(count_tags, &c);
	printf("  %-32s key \"%s\": %s, %d tags (%d printable)\n", rel, key, ok ? "parsed" : "NOT PARSED", c.n, c.printable);
	CHECK(ok);
	CHECK(c.n > 0 && c.printable == c.n);
	if (pWidth)
		*pWidth = ok ? bm.GetInt("Display", "ScreenWidth", -1) : -1;
	return true;
}

int main(int argc, char **argv)
{
	std::string dir = argc > 1 ? argv[1] : "../MacPort/Client";
	const char *pAllow = getenv("FINAL_DATA_ALLOW_MISSING");
	g_allowMissing = pAllow && !strcmp(pAllow, "1");
	printf("test_final_data: %s\n", dir.c_str());

	/* ---- 1. XML.rez ---- */
	{
		CRezMgr mgr;
		std::string rez = dir + "/Game/XML.rez";
		bool ok = mgr.Open(rez.c_str(), TRUE, FALSE) != 0;
		CHECK(ok);
		if (ok)
		{
			XmlStats st = {0, 0, 0, ""};
			walk_xml(mgr, mgr.GetRootDir(), "", st);
			printf("  XML.rez: %d XML items, %d decrypt to XML with the Final key (e.g. %s), %d are XML without a key\n",
				st.items, st.xml_final, st.sample.c_str(), st.xml_raw);
			CHECK(st.items > 50);
			CHECK(st.xml_final == st.items);
			CHECK(st.xml_raw == 0);
			mgr.Close();
		}
	}

	/* ---- 2. profile and Game/Etc ---- */
	int width = -1;
	bool bProfile = check_bute(dir, "Profiles/player.txt", "seungho", &width);
	if (bProfile)
		CHECK(width > 0);
	check_bute(dir, "Game/Etc/C_P.txt", "seungho");
	check_bute(dir, "Game/Etc/C_PV.txt", "seungho");
	check_bute(dir, "Game/Etc/QuickJoinInfo.txt", "seungho");
	check_bute(dir, "Game/Etc/CustomChangeInfo.txt", "seungho");
	check_bute(dir, "Game/Etc/CustomChangeSlot.txt", "seungho");
	check_bute(dir, "Game/Etc/CartList.txt", "SSong0815!1");
	check_bute(dir, "Game/Etc/BGMUserProfile.txt", "SSong0815!1");

	/* ---- Release_BR reads the profile without a key (ProfileMgr.cpp pCryptKey = NULL): B4 ---- */
	if (bProfile)
	{
		std::string path = dir + "/Profiles/player.txt";
		CButeMgr bm;
		bm.Init(quiet);
		bool ok = bm.Parse(CString(path.c_str()));
		TagCount c = {0, 0};
		if (ok)
			bm.GetTags(count_tags, &c);
		printf("  %-32s no key (Release_BR): %s, %d tags (%d printable)\n", "Profiles/player.txt",
			ok ? "parsed" : "not parsed", c.n, c.printable);
		// unreadable without the key: no parse, no named tags, or no display mode in it
		CHECK(!ok || c.n == 0 || c.printable != c.n || bm.GetInt("Display", "ScreenWidth", -1) <= 0);
	}

	if (g_fail) { printf("test_final_data: %d FAILED\n", g_fail); return 1; }
	printf("test_final_data: OK\n");
	return 0;
}
