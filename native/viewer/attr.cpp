// attr.cpp - see attr.h.
#include "attr.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <strings.h>

#include "util.h"

extern "C" {
#include "cryptmgr_twofish_impl.h"
}

namespace attr {

// The key and IV are the ones in the game's SHARED/COMBAT_CRYPT_KEY.h. They are not part of
// this repository: set CA_TWOFISH_KEY (64 hex chars) and CA_TWOFISH_IV (32 hex chars).
static const char* cryptEnv(const char* name, size_t len) {
    const char* v = getenv(name);
    if (!v || strlen(v) != len) {
        fprintf(stderr, "attr: set %s (%zu hex chars, from SHARED/COMBAT_CRYPT_KEY.h)\n", name, len);
        return nullptr;
    }
    return v;
}

const std::string* Section::get(const std::string& key) const {
    for (auto& p : kv)
        if (!strcasecmp(p.first.c_str(), key.c_str())) return &p.second;
    return nullptr;
}

static bool looksPlain(const std::vector<uint8_t>& b) {
    size_t n = std::min<size_t>(b.size(), 256);
    if (n == 0) return true;
    size_t bad = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = b[i];
        if (c < 0x09 || (c > 0x0d && c < 0x20)) bad++;
    }
    return bad == 0;
}

bool readAttributeText(const std::string& path, std::string& out) {
    std::vector<uint8_t> in;
    if (!util::readFile(path, in)) return false;
    if (looksPlain(in)) {
        out.assign(in.begin(), in.end());
        return true;
    }
    // Two layouts exist:
    //  * CCryptMgrTwoFish::Encrypt "stream" format (inside REZ files): n*16 cipher
    //    bytes + 1 byte = number of bytes used in the final block;
    //  * "almost" format (loose files in Game/ATTRIBUTES): the 16-byte aligned
    //    prefix is ciphered, the tail (< 16 bytes) is stored plain.
    // Both use CBC with the same key/IV, so the block loop is shared.
    if (in.size() < 16) return false;
    const bool stream = (in.size() - 1) % 16 == 0 && in.back() <= 16;
    const char* kKey = cryptEnv("CA_TWOFISH_KEY", 64);
    const char* kIV = cryptEnv("CA_TWOFISH_IV", 32);
    if (!kKey || !kIV) return false;
    twofish_keyInstance key;
    twofish_cipherInstance ci;
    twofish_cipherInit(&ci, TWOFISH_MODE_CBC, kIV);
    twofish_makeKey(&key, TWOFISH_DIR_DECRYPT, TWOFISH_MAX_KEY_BITS, kKey);
    const size_t blocks = stream ? (in.size() - 1) / 16 : in.size() / 16;
    out.clear();
    out.reserve(in.size());
    uint8_t blk[16];
    for (size_t b = 0; b < blocks; b++) {
        twofish_blockDecrypt(&ci, &key, in.data() + b * 16, TWOFISH_BLOCK_SIZE, blk);
        size_t keep = (stream && b == blocks - 1) ? (size_t)in.back() : 16;
        out.append((const char*)blk, keep);
    }
    if (!stream) out.append((const char*)in.data() + blocks * 16, in.size() - blocks * 16);
    return true;
}

static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

bool parseBute(const std::string& text, ButeFile& out) {
    out.sections.clear();
    size_t i = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;   // UTF-8 BOM
    while (i < text.size()) {
        size_t j = text.find('\n', i);
        if (j == std::string::npos) j = text.size();
        std::string line = text.substr(i, j - i);
        i = j + 1;
        // strip comments outside quotes
        bool q = false;
        for (size_t k = 0; k + 1 < line.size(); k++) {
            if (line[k] == '"') q = !q;
            if (!q && line[k] == '/' && line[k + 1] == '/') {
                line.resize(k);
                break;
            }
        }
        line = trim(line);
        if (line.empty()) continue;
        if (line[0] == '[') {
            size_t e = line.find(']');
            Section s;
            s.name = line.substr(1, e == std::string::npos ? std::string::npos : e - 1);
            out.sections.push_back(std::move(s));
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos || out.sections.empty()) continue;
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (v.size() >= 2 && v.front() == '"') {
            size_t e = v.find('"', 1);
            v = v.substr(1, e == std::string::npos ? std::string::npos : e - 1);
        }
        out.sections.back().kv.emplace_back(std::move(k), std::move(v));
    }
    return !out.sections.empty();
}

const ButeFile* Resolver::file(const std::string& name) {
    auto it = files_.find(name);
    if (it != files_.end()) return it->second.sections.empty() ? nullptr : &it->second;
    ButeFile& bf = files_[name];
    std::string p = util::resolveGamePath(root_, "ATTRIBUTES/" + name);
    std::string text;
    if (p.empty() || !readAttributeText(p, text)) {
        log.push_back("attribute file " + name + " not available");
        return nullptr;
    }
    bf.path = p;
    parseBute(text, bf);
    return bf.sections.empty() ? nullptr : &bf;
}

static std::string normPath(std::string s) {
    std::replace(s.begin(), s.end(), '/', '\\');
    return util::lower(s);
}

std::string Resolver::defaultHandsSkin() {
    if (handsLooked_) return hands_;
    handsLooked_ = true;
    if (const ButeFile* f = file("MODELBUTES.TXT"))
        for (auto& s : f->sections)
            if (const std::string* v = s.get("HandsSkin0"))
                if (!v->empty() && v->find('%') == std::string::npos) { hands_ = *v; break; }
    return hands_;
}

bool Resolver::lookup(const std::string& relModelPath, SkinList& out) {
    const std::string want = normPath(relModelPath);
    static const char* kFiles[] = {"WEAPONS.TXT", "MODELBUTES.TXT", "ATTACHMENTS.TXT", "PROPTYPES.TXT"};
    for (const char* fn : kFiles) {
        const ButeFile* f = file(fn);
        if (!f) continue;
        for (const Section& s : f->sections) {
            for (auto& kv : s.kv) {
                if (normPath(kv.second) != want) continue;
                const std::string key = util::lower(kv.first);
                size_t mp = key.find("model");
                if (mp == std::string::npos) continue;
                std::string prefix = kv.first.substr(0, mp);   // "PV", "HH", "LeftHandHH", ""
                if (util::lower(prefix) == "lefthandhh") prefix = "HH";
                out.skins.clear();
                bool player = !s.get("UpperSkin0") ? false : true;
                if (player && prefix.empty()) {
                    out.origin = std::string(fn) + " [" + s.name + "] UpperSkin0/LowerSkin0/AdditionalSkins*";
                    out.skins[0] = *s.get("UpperSkin0");
                    if (auto* l = s.get("LowerSkin0")) out.skins[1] = *l;
                    for (int n = 0; n < 16; n++)
                        if (auto* a = s.get("AdditionalSkins" + std::to_string(n))) out.skins[5 + n] = *a;
                    // ModelButeReader: team mark + clan background/emblem default to TeamName0
                    if (const ButeFile* mk = file("MARKS.TXT"))
                        for (auto& ms : mk->sections)
                            if (auto* tn = ms.get("TeamName0")) {
                                for (int n = 2; n <= 4; n++) out.skins[n] = *tn;
                                break;
                            }
                } else {
                    std::string sk = prefix + "Skin";
                    out.origin = std::string(fn) + " [" + s.name + "] " + sk + "*";
                    for (int n = 0; n < 32; n++)
                        if (auto* v = s.get(sk + std::to_string(n))) out.skins[n] = *v;
                }
                for (int n = 0; n < 16; n++)
                    if (auto* rs = s.get("RenderStyle" + std::to_string(n))) out.renderStyles[n] = *rs;
                // placeholders resolved like the game does
                for (auto& e : out.skins) {
                    if (!strcasecmp(e.second.c_str(), "Hands")) {
                        std::string h = defaultHandsSkin();
                        if (!h.empty()) e.second = h;
                    } else if (!strcasecmp(e.second.c_str(), "PV_L_ARM") || !strcasecmp(e.second.c_str(), "PV_R_ARM")) {
                        e.second = "TEXTURES\\8xNone.dtx";
                    }
                }
                if (!out.skins.empty()) return true;
            }
        }
    }
    return false;
}

static std::vector<std::string> tokens(const std::string& s) {
    static const std::set<std::string> noise = {"ANI", "PV", "SH", "KI", "KE", "CH", "HM", "AB", "YK", "BC",
                                                "SD", "M", "T", "LTB", "DTX", "CM", "CW"};
    std::vector<std::string> r;
    std::string cur;
    for (char c : util::upper(s) + "_") {
        if (std::isalnum((unsigned char)c)) cur += c;
        else {
            if (!cur.empty() && !noise.count(cur)) r.push_back(cur);
            cur.clear();
        }
    }
    return r;
}

std::string Resolver::guessTexture(const std::string& modelPath) {
    std::string dir = util::dirname(modelPath);
    std::string folder = util::upper(util::basename(dir));
    std::string parent = util::dirname(dir);
    std::vector<std::string> dirs;
    // CHARS_M_BODY -> CHARS_T_BODY, GUNS_M_PV_AR -> GUNS_T_PV_AR
    size_t p = folder.find("_M_");
    if (p != std::string::npos) {
        std::string t = folder;
        t.replace(p, 3, "_T_");
        std::string d = util::findFileCI(parent, t);
        if (!d.empty()) dirs.push_back(d);
    }
    dirs.push_back(dir);
    std::vector<std::string> want = tokens(util::stem(modelPath));
    std::string best;
    int bestScore = 0;
    size_t bestLen = 0;
    for (auto& d : dirs) {
        for (auto& f : util::listDir(d)) {
            if (util::lower(f).size() < 4 || util::lower(f).substr(f.size() - 4) != ".dtx") continue;
            std::vector<std::string> have = tokens(util::stem(f));
            int score = 0;
            for (auto& w : want)
                if (std::find(have.begin(), have.end(), w) != have.end()) score += 2;
            // penalise extra tokens (variants like _GOLD, _CAMO)
            int extra = (int)have.size() - score / 2;
            int total = score * 4 - extra;
            if (score > 0 && (total > bestScore || (total == bestScore && f.size() < bestLen))) {
                bestScore = total;
                best = util::join(d, f);
                bestLen = f.size();
            }
        }
        if (!best.empty()) break;
    }
    return best;
}

}  // namespace attr
