// test_butemgr - CButeMgr on real game data:
//   1. ATTRIBUTES/GAMEROOM.TXT from ATTRIBUTES.rez, TwoFish-CBC (key/IV from COMBAT_CRYPT_KEY.h),
//      exactly like CGameButeMgr::Parse in a Final build.
//   2. a Blowfish encrypted profile (Profiles/player.txt, key "seungho").
//   3. Windows names relative to the game root, as the game passes them to CButeMgr's file
//      streams (B3, PLAN_1TO1.md 2.7): in a private scratch game root (never the install itself)
//      "Profiles\\Player.txt" (file on disk: player.txt) is parsed (Blowfish), saved with
//      ProfileSave and parsed again; a plain "game\\etc\\<nick>_BlackList.txt" is created and
//      read back as "Game\\ETC\\..."; "ATTRIBUTES\\GameRoom.txt" is parsed with key + IV.
//      No file name may contain a backslash afterwards. The scratch root is created under
//      $TEST_BUTEMGR_TMP (default $TMPDIR): point it at a case-sensitive APFS volume to check
//      the case-insensitive lookup of compat/hostpath.cpp.
//      The mapping is compiled in only with the Final_BR keys (LTCOMPAT_FINAL_KEYS, decision K1,
//      PLAN risk 2; butemgr.h defines BUTEMGR_HOST_PATH_ENABLED); without them case 3 is skipped.
//   usage: test_butemgr <ATTRIBUTES.rez> <player.txt>
#include "stdafx.h"     // LIBS/ButeMgr/stdafx.h (windows.h + ATL shims)
#include "butemgr.h"
#include "rezmgr.h"
#include "COMBAT_CRYPT_KEY.h"

#include <stdio.h>
#include <string.h>
#include <vector>
#include <string>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <unistd.h>
#include <dirent.h>
#include <ftw.h>
#include <sys/stat.h>

// stdlith leaves its default allocator to the host (GAME/Shared/GameAlloc.cpp in the game)
void *DefStdlithAlloc(uint32 size) { return malloc(size); }
void DefStdlithFree(const void *ptr) { free(const_cast<void *>(ptr)); }

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)
#define CHECK_STR(a, b) do { const char *a_ = (a); if (!a_ || strcmp(a_, (b)) != 0) { printf("  FAIL %s:%d: %s == \"%s\" (got \"%s\")\n", __FILE__, __LINE__, #a, (b), a_ ? a_ : "(null)"); ++g_fail; } } while (0)

static void display(const char *msg) { printf("  [ButeMgr] %s\n", msg); }

static bool count_tags(const char *, void *ctx) { ++*(int *)ctx; return true; }

#if defined(BUTEMGR_HOST_PATH_ENABLED)
static bool read_file(const char *path, std::vector<unsigned char> &out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    out.clear();
    unsigned char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f);
    return true;
}

static bool write_file(const std::string &path, const std::vector<unsigned char> &data)
{
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && ok;
}

// names in DIR (one level), "." and ".." excluded
static std::vector<std::string> list_dir(const std::string &dir)
{
    std::vector<std::string> names;
    if (DIR *d = opendir(dir.c_str())) {
        while (struct dirent *e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
        closedir(d);
    }
    return names;
}

static int g_backslash_names = 0;
static int note_backslash(const char *path, const struct stat *, int, struct FTW *ftw)
{
    if (strchr(path + ftw->base, '\\')) { printf("  file name with a backslash: %s\n", path); ++g_backslash_names; }
    return 0;
}
static int remove_entry(const char *path, const struct stat *, int, struct FTW *) { return remove(path); }

/* ---- 3. Windows names relative to the game root (B3) ---- */
static void test_windows_paths(const char *rez, const char *profile)
{
    const char *base = getenv("TEST_BUTEMGR_TMP");
    if (!base || !*base) base = getenv("TMPDIR");
    if (!base || !*base) base = "/tmp";
    std::string tmpl = std::string(base) + "/test_butemgr.XXXXXX";
    std::vector<char> rootBuf(tmpl.begin(), tmpl.end());
    rootBuf.push_back(0);
    if (!mkdtemp(rootBuf.data())) { printf("  FAIL mkdtemp %s: %s\n", tmpl.c_str(), strerror(errno)); ++g_fail; return; }
    const std::string root = rootBuf.data();
    long cs = pathconf(root.c_str(), _PC_CASE_SENSITIVE);
    printf("  scratch game root %s (%s volume)\n", root.c_str(), cs == 1 ? "case-sensitive" : cs == 0 ? "case-insensitive" : "unknown");

    // the retail install's spelling on disk: Profiles/player.txt, Game/Etc, ATTRIBUTES
    CHECK(mkdir((root + "/Profiles").c_str(), 0755) == 0);
    CHECK(mkdir((root + "/Game").c_str(), 0755) == 0);
    CHECK(mkdir((root + "/Game/Etc").c_str(), 0755) == 0);
    CHECK(mkdir((root + "/ATTRIBUTES").c_str(), 0755) == 0);
    std::vector<unsigned char> orig;
    CHECK(read_file(profile, orig) && !orig.empty());
    CHECK(write_file(root + "/Profiles/player.txt", orig));
    {
        CRezMgr mgr;
        if (mgr.Open(rez, TRUE, FALSE)) {
            if (CRezItm *it = mgr.GetRezFromDosPath("ATTRIBUTES\\GAMEROOM.TXT")) {
                std::vector<unsigned char> data(it->GetSize());
                CHECK(it->Get(data.data()));
                CHECK(write_file(root + "/ATTRIBUTES/GAMEROOM.TXT", data));
            }
            mgr.Close();
        }
    }

    char cwd[PATH_MAX];
    CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
    CHECK(chdir(root.c_str()) == 0);

    // CUserProfile::Init: PROFILE_DIR + "Player" + PROFILE_EXT, Blowfish key "seungho"
    int width = -1, height = -1;
    {
        CButeMgr bm;
        bm.Init(display);
        CHECK(bm.Parse("Profiles\\Player.txt", "seungho"));
        width = bm.GetInt("Display", "ScreenWidth", -1);
        height = bm.GetInt("Display", "ScreenHeight", -1);
        CHECK(width == 1280);
        // CUserProfile::Save: ProfileSave(PROFILE_DIR + m_sName + PROFILE_EXT, pCryptKey)
        bm.SetInt("Display", "ScreenWidth", 1024);
        CHECK(bm.ProfileSave("Profiles\\Player.txt", (char *)"seungho"));
    }
    {
        CButeMgr bm;
        bm.Init(display);
        CHECK(bm.Parse("Profiles\\Player.txt", "seungho"));
        int w2 = bm.GetInt("Display", "ScreenWidth", -1), h2 = bm.GetInt("Display", "ScreenHeight", -1);
        printf("  Profiles\\Player.txt: ScreenWidth %d -> ProfileSave(1024) -> %d, ScreenHeight %d -> %d\n", width, w2, height, h2);
        CHECK(w2 == 1024);
        CHECK(h2 == height);
    }
    std::vector<std::string> prof = list_dir(root + "/Profiles");
    CHECK(prof.size() == 1);   // rewritten in place, no second "Player.txt" next to player.txt
    if (prof.size() == 1) CHECK_STR(prof[0].c_str(), "player.txt");

    // CBlackUserListButeMgr: "game\\etc\\" + nick + "_BlackList.txt", plain text, ProfileSave(name, NULL)
    {
        CButeMgr bm;
        bm.Init(display);
        bm.SetString("BlackUserList", "User0", "Jogador");
        CHECK(bm.ProfileSave("game\\etc\\Tester_BlackList.txt", NULL));
    }
    std::vector<std::string> etc = list_dir(root + "/Game/Etc");
    CHECK(etc.size() == 1);
    if (etc.size() == 1) CHECK_STR(etc[0].c_str(), "Tester_BlackList.txt");
    {
        CButeMgr bm;
        bm.Init(display);
        CHECK(bm.Parse("Game\\ETC\\tester_blacklist.txt"));
        CHECK_STR(bm.GetString("BlackUserList", "User0", "?"), "Jogador");
    }

    // CButeMgr::Parse(CString, key, IV) from a file (TwoFish CBC)
    {
        CButeMgr bm;
        bm.Init(display);
        CHECK(bm.Parse(CString("ATTRIBUTES\\GameRoom.txt"), COMBAT_CRYPT_KEY_TXT, COMBAT_CRYPT_CIPHER_IV));
        CHECK_STR(bm.GetString("Mode18", "Key", "?"), "SCOP");
    }

    CHECK(chdir(cwd) == 0);
    g_backslash_names = 0;
    nftw(root.c_str(), note_backslash, 16, FTW_PHYS);
    CHECK(g_backslash_names == 0);
    // the install's profile itself was only read
    std::vector<unsigned char> after;
    CHECK(read_file(profile, after) && after == orig);
    nftw(root.c_str(), remove_entry, 16, FTW_DEPTH | FTW_PHYS);
}
#endif // BUTEMGR_HOST_PATH_ENABLED

int main(int argc, char **argv)
{
    const char *rez = argc > 1 ? argv[1] : "../MacPort/Client/Game/ATTRIBUTES.rez";
    const char *profile = argc > 2 ? argv[2] : "../MacPort/Client/Profiles/player.txt";
    printf("test_butemgr\n");

    /* ---- 1. GAMEROOM.TXT (TwoFish) ---- */
    {
        CRezMgr mgr;
        CHECK(mgr.Open(rez, TRUE, FALSE));
        CRezItm *it = mgr.GetRezFromDosPath("ATTRIBUTES\\GAMEROOM.TXT");
        CHECK(it != NULL);
        if (it) {
            std::vector<unsigned char> data(it->GetSize());
            CHECK(it->Get(data.data()));
            CButeMgr bm;
            bm.Init(display);
            bool ok = bm.Parse(data.data(), (unsigned long)data.size(), COMBAT_CRYPT_KEY_TXT,
                               COMBAT_CRYPT_CIPHER_IV, CString("ATTRIBUTES\\GAMEROOM.TXT"));
            CHECK(ok);
            int tags = 0;
            bm.GetTags(count_tags, &tags);
            printf("  GAMEROOM.TXT: %u bytes, %d tags\n", (unsigned)data.size(), tags);
            CHECK(tags > 10);
            CHECK_STR(bm.GetString("Mode18", "Key"), "SCOP");
            CHECK_STR(bm.GetString("Map18", "Key"), "CabinFever");
            CHECK(bm.Exist("Mode18", "Key"));
            CHECK(!bm.Exist("Mode18", "NoSuchKey"));
            CHECK_STR(bm.GetString("Mode18", "NoSuchKey", "dflt"), "dflt");
            printf("  [Mode18] Key=%s  [Map18] Key=%s\n", bm.GetString("Mode18", "Key", "?"), bm.GetString("Map18", "Key", "?"));
        }
        mgr.Close();
    }

    /* ---- 2. Blowfish profile ---- */
    {
        CButeMgr bm;
        bm.Init(display);
        bool ok = bm.Parse(CString(profile), "seungho");
        CHECK(ok);
        int width = bm.GetInt("Display", "ScreenWidth", -1);
        int height = bm.GetInt("Display", "ScreenHeight", -1);
        printf("  player.txt: [Display] ScreenWidth=%d ScreenHeight=%d\n", width, height);
        CHECK(width == 1280);
        CHECK(height > 0);
    }

    /* ---- 3. Windows names relative to the game root ---- */
#if defined(BUTEMGR_HOST_PATH_ENABLED)
    test_windows_paths(rez, profile);
#else
    printf("  SKIP 3. Windows names: ButeMgr host paths (B3) are off without LTCOMPAT_FINAL_KEYS (K1)\n");
#endif

    if (g_fail) { printf("test_butemgr: %d FAILED\n", g_fail); return 1; }
    printf("test_butemgr: OK\n");
    return 0;
}
