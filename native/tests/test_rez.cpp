// test_rez - open a Combat Arms .rez with the native rezmgr, list it, read STRINGLIST.TXT.
//   usage: test_rez <file.rez>
#include "rezmgr.h"
#include "CryptMgrTwoFish.h"
#include "COMBAT_CRYPT_KEY.h"

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

struct Stats { int dirs = 0, items = 0; };

static void walk(CRezMgr &mgr, CRezDir *dir, const std::string &path, Stats &st, int depth)
{
    ++st.dirs;
    for (CRezTyp *t = dir->GetFirstType(); t; t = dir->GetNextType(t)) {
        for (CRezItm *it = dir->GetFirstItem(t); it; it = dir->GetNextItem(it)) {
            ++st.items;
            if (st.items <= 12) {
                char type[8] = {0};
                mgr.TypeToStr(it->GetType(), type);
                printf("    %-44s %8u bytes\n", (path + it->GetName() + "." + type).c_str(), (unsigned)it->GetSize());
            }
        }
    }
    for (CRezDir *d = dir->GetFirstSubDir(); d; d = dir->GetNextSubDir(d))
        walk(mgr, d, path + d->GetDirName() + "/", st, depth + 1);
}

// Attribute files are stored "almost" encrypted: TwoFish-CBC over the 16-byte aligned prefix
// with a fresh IV per item, tail in clear (CCryptMgrTwoFish::DecryptAlmost; CButeMgr::Parse with
// key+IV does the same via DecryptSixteenBytes).
static std::vector<unsigned char> load_plain(CRezItm *it)
{
    std::vector<unsigned char> buf(it->GetSize());
    if (!buf.empty() && !it->Get(buf.data())) buf.clear();
    CCryptMgrTwoFish tf(COMBAT_CRYPT_KEY_TXT, COMBAT_CRYPT_CIPHER_IV);
    if (!buf.empty()) tf.DecryptAlmost(buf.data(), (int)buf.size());
    return buf;
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "../MacPort/Client/Game/ATTRIBUTES.rez";
    printf("test_rez: %s\n", path);

    CRezMgr mgr;
    BOOL ok = mgr.Open(path, TRUE, FALSE);
    CHECK(ok);
    if (!ok) return 1;
    CHECK(mgr.IsOpen());

    CRezDir *root = mgr.GetRootDir();
    CHECK(root != NULL);
    Stats st;
    printf("  first entries:\n");
    walk(mgr, root, "", st, 0);
    printf("  %d directories, %d items\n", st.dirs, st.items);
    CHECK(st.dirs == 2);      /* root + ATTRIBUTES */
    CHECK(st.items >= 90);

    CRezItm *sl = mgr.GetRezFromDosPath("ATTRIBUTES\\STRINGLIST.TXT");
    CHECK(sl != NULL);
    if (sl) {
        std::vector<unsigned char> raw(sl->GetSize());
        CHECK(sl->Get(raw.data()));
        std::vector<unsigned char> plain = load_plain(sl);
        printf("  STRINGLIST.TXT: %u bytes, raw head:", (unsigned)raw.size());
        for (int i = 0; i < 16 && i < (int)raw.size(); ++i) printf(" %02x", raw[i]);
        printf("\n  after rez-layer decrypt:");
        for (int i = 0; i < 16 && i < (int)plain.size(); ++i) printf(" %02x", plain[i]);
        printf("\n");
        CHECK(raw.size() > 1000);
        // decrypted: UTF-8 BOM + "[Strings]" section header of a ButeMgr text file
        static const unsigned char head[] = { 0xEF, 0xBB, 0xBF, '[', 'S', 't', 'r', 'i', 'n', 'g', 's', ']' };
        CHECK(plain.size() > sizeof(head) && memcmp(plain.data(), head, sizeof(head)) == 0);
        CHECK(memcmp(raw.data(), head, sizeof(head)) != 0); /* and it really was encrypted */
        // the same item through the path API in a different case + forward slashes
        CRezItm *sl2 = mgr.GetRezFromDosPath("attributes/stringlist.txt");
        CHECK(sl2 == sl);
    }

    mgr.Close();
    if (g_fail) { printf("test_rez: %d FAILED\n", g_fail); return 1; }
    printf("test_rez: OK\n");
    return 0;
}
