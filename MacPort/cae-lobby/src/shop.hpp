#ifndef CAE_LOBBY_SHOP_HPP
#define CAE_LOBBY_SHOP_HPP

//
// The BR shop catalogue: items, products, the shop lists the client asks for and the supply case
// (gachapon) tables - the lobby server's CItemBase / CProductManager / DBManagedData loaders
// (Source/src/Servers/server_UC/LobbyServer/source/{CharacterInventoryManager,ProductManager,
// DBManagedData}.cpp) and the BroadcastServer's gachapon loaders, fed from the BR master tables
// (data/master/*.json, COMBATARMS.bak) instead of MSSQL.
//
#include "error_codes.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cae {

// ITEM_TYPE (Servers/server_UC/shared files/protocol/Protocol_TypeDefine.h)
enum item_type_ : std::int32_t {
	itemtype_none                         = -1,
	itemtype_ar                           = 0,
	itemtype_smg                          = 1,
	itemtype_sr                           = 2,
	itemtype_mg                           = 3,
	itemtype_pistol                       = 4,
	itemtype_sg                           = 5,
	itemtype_thw                          = 6,
	itemtype_knife                        = 7,
	itemtype_rocket                       = 8,
	itemtype_flame                        = 9,
	itemtype_headgear                     = 11,
	itemtype_faceattach                   = 12,
	itemtype_facemodel                    = 13,
	itemtype_clothe                       = 14,
	itemtype_classkit                     = 15,
	itemtype_backpack                     = 16,
	itemtype_weaponoption_muzzle          = 17,
	itemtype_weaponoption_scope           = 18,
	itemtype_weaponoption_magazine        = 19,
	itemtype_plus                         = 20,   // gachapon
	itemtype_disposable                   = 21,   // function items
	itemtype_figure                       = 22,
	itemtype_gp                           = 25,
	itemtype_psg                          = 26,
	itemtype_thws                         = 27,
	itemtype_special                      = 29,
	itemtype_speciallist                  = 30,
	itemtype_dummy_type_for_nx_sale_block = 31,
	itemtype_material_synthesis           = 32,
	itemtype_material_remodel             = 33,
	itemtype_material_event               = 34,
	itemtype_skill                        = 35,
	itemtype_assassin_item                = 36,
	itemtype_assassin                     = 37,
	itemtype_cosmetic_character           = 38,
	itemtype_cosmetic_character_with_other = 39,
	itemtype_cosmetic_head                = 40,
	itemtype_cosmetic_face                = 41,
	itemtype_cosmetic_vest                = 42,
	itemtype_cosmetic_backpack            = 43,
	itemtype_material_roulette            = 44,
	itemtype_sale_coupon                  = 45,
	itemtype_gearoption_head              = 46,
	itemtype_gearoption_face              = 47,
	itemtype_gearoption_vest              = 48,
	itemtype_weaponoption_bullet          = 49,
	itemtype_weaponoption_sight           = 50,
	itemtype_exp                          = 51,
	max_item_type_num                     = 52,
};

// ITEM_SUB_TYPE (Source/src/Shared/TypeDefine.h), the ones the shop needs
enum item_sub_type_ : std::uint32_t {
	item_subtype_hisec_case_key = 19,
	item_subtype_monthly_pass   = 47,
	item_subtype_marble_dice    = 49,
};

// PRODUCT_CONSUME_TYPE (Source/src/Shared/TypeDefine.h)
enum consume_type_ : std::uint32_t {
	consume_type_normal            = 0,
	consume_type_function          = 1,
	consume_type_gachapon_item     = 2,
	consume_type_frequency         = 3,
	consume_type_gp                = 4,
	consume_type_hour              = 5,
	consume_type_gachapon_product  = 6,
	consume_type_minute            = 7,
	consume_type_gachapon_double   = 8,
	consume_type_not_activate      = 9,
	consume_type_sale_coupon       = 10,
	consume_type_exp               = 11,
};

// SALE_TYPE
enum sale_type_ : std::uint32_t {
	sale_type_gp                = 0,
	sale_type_cash              = 1,
	sale_type_cart              = 2,
	sale_type_monthly_pass_gp   = 3,
	sale_type_monthly_pass_cash = 4,
};

// EQUIP_TYPE / EQUIP_CATEGORY of the lobby server
enum equip_type_ : std::int32_t {
	equip_release           = -1,
	equip_assult            = 0,
	equip_subgun            = 1,
	equip_knife             = 2,
	equip_bomb              = 3,
	equip_helmet            = 4,
	equip_face              = 5,
	equip_goggle            = 6,
	equip_muniform          = 7,
	equip_buniform          = 8,
	equip_backpack          = 9,
	equip_backpack_slot1    = 10,
	equip_backpack_slot2    = 11,
	equip_backpack_slot3    = 12,
	equip_backpack_slot4    = 13,
	equip_figure            = 14,
	equip_cosmetic_character = 15,
	equip_cosmetic_head     = 16,
	equip_cosmetic_face     = 17,
	equip_cosmetic_vest     = 18,
	equip_cosmetic_backpack = 19,
	item_equip_num          = 20,
	equip_option_weapon     = 24,
	equip_option_gear       = 25,
};

enum equip_category_ : std::int32_t {
	equip_category_none,
	equip_category_weapon,
	equip_category_gear,
	equip_category_backpack_slot,
	equip_category_figure,
	equip_category_cosmetic,
	equip_category_option,
};

// FileTime_Null / FileTime_Permanent (Source/src/Shared/DefineFileTime.h) as 100 ns ticks
constexpr std::int64_t k_filetime_null      = ( static_cast< std::int64_t >( 22042125 ) << 32 ) | 1990656000;   // 1901-01-01 00:00:00
constexpr std::int64_t k_filetime_permanent = ( static_cast< std::int64_t >( 66126778 ) << 32 ) | 3090147712u;  // 2500-12-31 23:59:59

constexpr std::uint32_t k_rental_offset          = 100000000;   // RENTAL_ITEMNO_OFFSET / RENTAL_PRODUCTID_OFFSET
constexpr std::uint32_t k_max_product_num        = 60000;       // MAX_PRODUCT_NUM (_RentSystem)
constexpr std::uint32_t k_max_product_item_node  = 5;           // MAX_PRODUCT_ITEM_NODE
constexpr std::uint32_t k_permanent_item_period  = 999;         // PERMANENT_ITEM_PERIOD
constexpr std::uint32_t k_max_sell_period        = 180;         // MAX_SELL_PERIOD
constexpr std::uint32_t k_max_shuffled_index     = 10000;       // MAX_SHUFFLEDINDEX
constexpr std::uint32_t k_max_hot_item_num       = 500;         // MAX_HOT_ITEM_NUM
constexpr std::uint32_t k_max_new_item_num       = 500;         // MAX_NEW_ITEM_NUM
constexpr std::uint32_t k_max_sale_item_num      = 5000;        // MAX_SALE_ITEM_NUM
constexpr std::uint32_t k_max_first_buy_num      = 50;          // cbp_load_first_buy_product: TOP 50

// EXT all-items products (data/extra/CAE_AllItems_ProductInfo.json, MacPort/tools/all_items):
//   50000000 + ( SaleType * 100 + ConsumeType * 10 + PeriodCode ) * 100000 + ItemNo
// PeriodCode 0..9 = 999, 1, 7, 30, 90, 10, 50, 100, 3, 5. BR product ids are < 30000 or
// 100000000 + < 30000 (_RentSystem), so these never collide; the native client decodes them
// (native/patches/GAME/Shared/ShopItemInfoButeMgr.cpp.patch).
constexpr std::uint32_t k_synthetic_product_base  = 50000000;
constexpr std::uint32_t k_synthetic_product_end   = 100000000;
constexpr std::array< std::uint32_t, 10 > k_synthetic_periods = { 999, 1, 7, 30, 90, 10, 50, 100, 3, 5 };
// the shop view / product price versions of a catalogue with the extra products
constexpr std::uint32_t k_extra_version_step      = 1000;

constexpr auto is_synthetic_product_id( std::uint32_t id ) -> bool
{
	return id >= k_synthetic_product_base && id < k_synthetic_product_end;
}

namespace detail {

// CBT_ItemInfo (+ CBT__ItemInfo_Openslot) = the lobby server's ItemBaseInfo
struct item_info_t {
	std::uint32_t                 item_no       = 0;
	std::string                   name;
	std::int32_t                  item_type     = itemtype_none;
	std::uint32_t                 item_grade    = 0;
	std::uint32_t                 detail_type   = 0;
	std::int32_t                  function_info = -1;
	std::int32_t                  option_type   = -1;
	std::uint32_t                 slot_num      = 0;
	std::uint32_t                 unlock        = 0;   // GPUnlock (m_dwUnlock)
	std::uint32_t                 nx_unlock     = 0;
	std::uint32_t                 clan_unlock   = 0;
	std::array< std::int32_t, 3 > slot_state    = { -2, -2, -2 };   // P/B/T TypeSlot, -2 without a row
};

struct item_node_t {
	std::uint32_t      item_no      = 0;
	std::uint32_t      consume_type = 0;
	std::uint32_t      period       = 0;
	const item_info_t* item         = nullptr;
};

// CBT_ProductInfo = CProduct
struct product_t {
	std::uint32_t                                 product_id        = 0;
	std::string                                   name;
	std::uint32_t                                 sale_type         = 0;
	std::uint32_t                                 price             = 0;   // Price (CBT_ProductInfo_Price may override)
	std::uint32_t                                 base_price        = 0;   // SalePrice
	std::uint32_t                                 bonus_gp          = 0;
	std::uint32_t                                 item_num          = 0;
	std::array< item_node_t, k_max_product_item_node > nodes{};
	std::uint32_t                                 activation_unlock = 0;
	bool                                          inbox_gift        = false;
	bool                                          shop_view         = false;
	bool                                          gift              = false;
	bool                                          first_buy         = false;
	bool                                          synthetic         = false;   // EXT all-items product (data/extra)
	bool                                          all_items_shop    = false;   // listed when all_items_in_shop = on

	auto item_no00() const -> std::uint32_t { return nodes[ 0 ].item_no; }
	auto consume_type00() const -> std::uint32_t { return nodes[ 0 ].consume_type; }
	auto period00() const -> std::uint32_t { return nodes[ 0 ].period; }
	auto is_gacha() const -> bool
	{
		const auto c = consume_type00();
		return c == consume_type_gachapon_item || c == consume_type_gachapon_product || c == consume_type_gachapon_double;
	}
	// CProduct::GetInboxElementCount
	auto inbox_element_count() const -> std::uint32_t { return is_gacha() ? period00() : 1; }
};

// CBT_ItemInfo_GachaponInfo_Item / _Product (BroadcastServer GachaponContents)
struct gacha_content_t {
	std::uint32_t contents     = 0;   // ItemNo (to inventory) or ProductID (to the inbox)
	std::uint32_t consume_type = 0;
	std::uint32_t period       = 0;
	bool          broadcast    = false;
};

// CBT_ItemInfo_GachaponInfo_*_Double
struct double_gacha_t {
	std::array< std::uint32_t, 5 > gacha_item_no{};
	std::uint32_t                  consume_type = 0;
};

}

class c_shop {
public:
	// <data_dir>/master/*.json (+ <data_dir>/extra/*.json when present); throws when a table is
	// missing or malformed. all_items_in_shop: the all-items products join the shop view.
	auto init( const std::string& data_dir, bool all_items_in_shop = false ) -> void;

	auto item( std::uint32_t item_no ) const -> const detail::item_info_t*;
	auto product( std::uint32_t product_id ) const -> const detail::product_t*;
	auto item_type( std::uint32_t item_no ) const -> std::int32_t;

	// CBT_TableVersion (the load procedures insert version 1 for a missing table)
	auto version( std::string_view table ) const -> std::uint32_t;

	// the lists of the shop protocol, in the order of their load procedures (ProductID / ItemNo /
	// ItemType ascending)
	auto shop_view_ids() const -> const std::vector< std::uint32_t >& { return shop_view_ids_; }
	auto gift_ids() const -> const std::vector< std::uint32_t >& { return gift_ids_; }
	auto hot_ids() const -> const std::vector< std::uint32_t >& { return hot_ids_; }
	auto new_ids() const -> const std::vector< std::uint32_t >& { return new_ids_; }
	auto sale_ids() const -> const std::vector< std::uint32_t >& { return sale_ids_; }
	auto first_buy_ids() const -> const std::vector< std::uint32_t >& { return first_buy_ids_; }
	struct price_t { std::uint32_t product_id, price, base_price; };
	auto prices() const -> const std::vector< price_t >& { return prices_; }
	struct sell_back_t { std::uint32_t item_no, price; };
	auto sell_back_list() const -> const std::vector< sell_back_t >& { return sell_back_; }
	auto sell_back_price( std::uint32_t item_no ) const -> std::uint32_t;
	auto sale_block_list() const -> const std::vector< std::uint32_t >& { return sale_block_; }
	struct sale_unlock_t { std::uint32_t item_no, exp; };
	auto sale_unlock_list() const -> const std::vector< sale_unlock_t >& { return sale_unlock_; }

	// CSaleBlock::IsBlocked (TRUE = may be sold for NX), CSaleUnlock::CheckNxOtherUnlock
	auto nx_sale_allowed( std::uint32_t item_type ) const -> bool;
	auto nx_unlock_ok( std::uint32_t item_no, std::uint32_t exp ) const -> bool;

	// CProductManager::GetPermanentID (NullId = -1 when none)
	auto permanent_id( std::uint32_t product_id ) const -> std::uint32_t;

	// gachapon tables (BroadcastServer CGachaponInfoLoader / CShuffledIndexLoader / CGachaTurn)
	auto gacha_content( std::uint32_t gacha_item_no, std::uint32_t shuffled ) const -> const detail::gacha_content_t*;
	auto double_gacha( std::uint32_t item_no ) const -> const detail::double_gacha_t*;
	auto renewal_minutes( std::uint32_t kit_item_no, std::uint32_t shuffled, bool* broadcast ) const -> std::uint32_t;
	auto shuffled_index( std::uint32_t turn ) const -> std::uint32_t;
	auto shuffled_count() const -> std::uint32_t { return static_cast< std::uint32_t >( shuffled_.size() ); }
	auto initial_gacha_turns() const -> const std::map< std::uint32_t, std::uint32_t >& { return gacha_turns_; }

	// CBT_OFCR_ItemList (COfcrItemList::IsAllowed)
	auto ofcr_allowed( std::uint32_t item_no ) const -> bool;

	// CBT_ProductInfo_ShopEvent (CShopEventLoader): every event (CLR_OnePlusOneInfo) and the event
	// of a product running now (GetEvent: start < now < end; type 0 OnePlusOne, 1 GiftAndGetFree)
	struct shop_event_t {
		std::uint32_t  type = 0, product_id = 0, event_product_id = 0;
		std::int64_t   start = 0, end = 0;     // FILETIME ticks
		std::string    message;
	};
	auto shop_events() const -> const std::vector< shop_event_t >& { return shop_events_; }
	auto shop_event( std::uint32_t product_id, bool gift, std::int64_t now ) const -> const shop_event_t*;

	auto product_count() const -> std::size_t { return products_.size(); }
	auto synthetic_count() const -> std::size_t { return synthetic_count_; }
	// CBT_DefaultWeaponChange: the default weapon type (1 primary, 2 secondary) a change item turns
	// into item_no, 0 when the pair is not listed (cbp_default_weapon_change @outputerror 1)
	auto default_weapon_change( std::uint32_t change_item_no, std::uint32_t item_no ) const -> std::uint32_t;
	// CBT_FakeMarkInfo (COVER_MARK): the highest rank / nation emblem a camouflage item may choose
	auto max_fake_rank_emblem() const -> std::uint32_t { return this->max_fake_rank_; }
	auto max_fake_nation_emblem() const -> std::uint32_t { return this->max_fake_nation_; }
	auto verified_case( std::uint32_t item_no ) const -> bool;
	auto item_count() const -> std::size_t { return items_.size(); }

	// CCharacterInventoryManager::GetEquipTypeByItemType / GetEquipCategory, CItemBase::isMaterial,
	// CProductManager::IsAccumulatableInInventory
	static auto equip_type_by_item_type( std::int32_t item_type ) -> std::int32_t;
	static auto equip_category( std::int32_t equip_type ) -> std::int32_t;
	static auto is_material( std::int32_t item_type ) -> bool;
	static auto is_accumulatable( std::uint32_t consume_type, std::int32_t item_type, std::uint32_t sub_type ) -> bool;

private:
	std::unordered_map< std::uint32_t, detail::item_info_t > items_;
	std::unordered_map< std::uint32_t, detail::product_t >   products_;
	std::map< std::string, std::uint32_t, std::less<> >      versions_;

	std::vector< std::uint32_t > shop_view_ids_, gift_ids_, hot_ids_, new_ids_, sale_ids_, first_buy_ids_;
	std::vector< price_t >       prices_;
	std::vector< sell_back_t >   sell_back_;
	std::unordered_map< std::uint32_t, std::uint32_t > sell_back_map_;
	std::vector< std::uint32_t > sale_block_;
	std::vector< sale_unlock_t > sale_unlock_;
	std::unordered_map< std::uint32_t, std::uint32_t > sale_unlock_map_;
	std::unordered_map< std::uint32_t, std::uint32_t > permanent_ids_;

	// GachaponInfo: gacha item no -> cumulative percentage -> contents (upper_bound lookup)
	std::unordered_map< std::uint32_t, std::map< std::uint32_t, detail::gacha_content_t > > gacha_;
	std::unordered_map< std::uint32_t, detail::double_gacha_t > double_gacha_;
	struct renewal_t { std::uint32_t minute; bool broadcast; };
	std::unordered_map< std::uint32_t, std::map< std::uint32_t, renewal_t > > renewal_;
	std::vector< std::uint32_t > shuffled_;
	std::map< std::uint32_t, std::uint32_t > gacha_turns_;
	std::set< std::uint32_t > product_cases_;         // cases whose table holds products (not items)

	struct ofcr_rule_t { std::uint32_t allow_type, value_type; std::int32_t value; };
	std::vector< ofcr_rule_t > ofcr_;

	std::vector< shop_event_t > shop_events_;

	std::map< std::pair< std::uint32_t, std::uint32_t >, std::uint32_t > default_weapon_change_;
	std::uint32_t max_fake_rank_ = 0, max_fake_nation_ = 0;
	std::size_t                synthetic_count_ = 0;

};

inline c_shop g_shop = {};

}

#endif // !CAE_LOBBY_SHOP_HPP
