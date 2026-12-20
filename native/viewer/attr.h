// attr.h - model -> texture ("skin") resolution.
//
// LTB pieces only carry texture *indices* (LOD.textures[0..3]); the file
// names come from the object create struct (ObjectCreateStruct::m_SkinNames)
// that the game fills from attribute files (ButeMgr text, TwoFish encrypted
// with the CryptMgr key, see MacPort/tools/cafish):
//   WEAPONS.TXT     [WeaponN]  PVModelNormal=..  PVSkin0..N   (first-person)
//                              HHModel=..        HHSkin0..N   (third-person)
//   MODELBUTES.TXT  [ModelN]   ModelFile=..  player models: skin 0=UpperSkin0,
//                              1=LowerSkin0, 2..4 team/clan marks,
//                              5+=AdditionalSkinsN (ADDITIONALSKINS_BASEINDEX)
//                              others: Skin0..N; HandsSkinN = 1st person hands
//                  [HandN]    ModelFile=.. Skin0..N ("Hands" placeholder is
//                              replaced by the character's HandsSkin)
//   MARKS.TXT       [TeamMark] TeamName0 -> player skins 2..4 by default
//                              (team mark / clan background / clan emblem)
//   "PV_L_ARM"/"PV_R_ARM" tattoo tags -> TEXTURES\8xNone.dtx (ClientWeapon.cpp)
#pragma once
#include <map>
#include <string>
#include <vector>

namespace attr {

struct Section {
    std::string name;
    std::vector<std::pair<std::string, std::string>> kv;   // key, unquoted value
    const std::string* get(const std::string& key) const; // case-insensitive
};

struct ButeFile {
    std::string path;
    std::vector<Section> sections;
};

// TwoFish "stream" decryption of an attribute file (or passthrough if plain).
bool readAttributeText(const std::string& path, std::string& out);
bool parseBute(const std::string& text, ButeFile& out);

struct SkinList {
    std::string origin;                  // "WEAPONS.TXT [Weapon4] PVSkin*"
    std::map<int, std::string> skins;    // texture index -> game-relative path
    std::map<int, std::string> renderStyles;   // RenderStyleN (LOD.renderStyle index)
};

class Resolver {
public:
    explicit Resolver(std::string gameRoot) : root_(std::move(gameRoot)) {}
    // Looks the game-relative model path up in the attribute files.
    bool lookup(const std::string& relModelPath, SkinList& out);
    // HandsSkin0 of the first player model (default for the "Hands" placeholder).
    std::string defaultHandsSkin();
    // Name heuristic: DTX in the sibling *_T_* folder whose name best matches.
    std::string guessTexture(const std::string& modelPath);
    std::string root() const { return root_; }
    std::vector<std::string> log;

private:
    const ButeFile* file(const std::string& name);
    std::string root_;
    std::map<std::string, ButeFile> files_;
    bool handsLooked_ = false;
    std::string hands_;
};

}  // namespace attr
