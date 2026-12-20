// native port: strings of the native port's own controls (CStringListButeMgr::Init, after StringList.txt
// and all_items_names.inc). Keys are lower case (FindString lowers the key it looks up); insert only:
// a key that StringList.txt already has keeps its value.
// The grenade throw animation toggle (native_nade_anim.h): the action name of its command (string id
// NATIVE_IDS_NADE_ANIM_TOGGLE) and the label of its row on Options > Controls.
m_kStrings.insert(stringMap::value_type("ids_native_nade_anim_toggle", "NadeThrowAnimToggle"));
m_kStrings.insert(stringMap::value_type("option_nade_throw_anim", "Hide grenade throw animation"));
