#pragma once
// native port: the equip rule of the player's inventory, for dressing bots.
//
// Two pieces cannot be worn together when either one's RestrictedSlot (Items.txt) holds the other's
// item type. That is the check CXMLScreenInven::ReleaseRestrictedWeaponReq makes before an item is
// equipped (it releases the worn items of the new item's RestrictedSlot types, and every worn item
// whose RestrictedSlot holds the new item's type), and CInvenCharacterModel::PreviewRestrictedSlot
// makes for the preview. A full-body character (Character26: RestrictedSlot HEAD, FACE, VEST,
// BACKPACK...) therefore wears no helmet, goggles or backpack, and a helmet that restricts FACE
// wears no goggles.
#include "ItemDetailInfoMgr.h"

inline bool NativeOutfitRestricted(const ItemInfoStr* a, const ItemInfoStr* b)
{
    return a && b && (a->m_kRestrictedSlot.IsDataExist((int)b->nItemType)
                      || b->m_kRestrictedSlot.IsDataExist((int)a->nItemType));
}

// true when the item can be put on over the worn ones (no item: nothing restricts it)
inline bool NativeOutfitFits(ItemInfoStr* const* worn, int nWorn, const ItemInfoStr* item)
{
    for (int i = 0; i < nWorn; ++i)
        if (NativeOutfitRestricted(worn[i], item)) return false;
    return true;
}

// the item of a client item number of one type (ConvertItemNo shares a number range between a type
// and its cosmetic twin, e.g. 7012 can be a backpack or a cosmetic backpack: only that type counts)
inline ItemInfoStr* NativeOutfitItem(int nClientItemNo, ItemType eType)
{
    if (!g_pItemInfoMgr || nClientItemNo < 0) return NULL;
    ItemInfoStr* item = g_pItemInfoMgr->GetItem(nClientItemNo, eType);
    return item && item->nItemType == eType ? item : NULL;
}
