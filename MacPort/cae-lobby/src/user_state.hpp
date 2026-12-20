#ifndef CAE_LOBBY_USER_STATE_HPP
#define CAE_LOBBY_USER_STATE_HPP

//
// The user's durable state: account, character, inventory, inbox, equipment, wallet and the
// gachapon turns - what the BR server kept in CBT_User / CBT_UserInventory / CBT_UserStore /
// CBT_UserEquipItems(_OFCR) / CBT_GachaTurn.
//
// Stored as one JSON file (--state FILE; docs: data/master/README.md "state file") whose objects
// and member names are those tables and columns, so the SQLite store of native/PLAN_SINGLEPLAYER.md
// S3 can import it row by row. Without --state the state lives in memory only (tests, the old
// behaviour). Every handler that changes the state calls c_state::save(), which writes a temporary
// file, fsyncs it and renames it over the old one (a crash leaves either the old or the new file).
//
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cae {

// _CHARACTER_ITEM / CItem (+ CBT_UserInventory.ProductID)
struct inv_item_t {
	std::uint32_t                 uitem_id            = 0;          // InventorySeqNo
	std::uint32_t                 item_no             = 0;
	std::array< std::uint32_t, 2 > parent_uitem_id    = { 0, 0 };   // option items: the weapon (OPTION_ITEM_RELEASE = 0)
	std::uint32_t                 is_used             = 1;          // DStyleType
	std::int64_t                  start_time          = 0;          // FILETIME ticks
	std::int64_t                  end_time            = 0;
	std::uint32_t                 use_type            = 1;          // USE_ITEM
	std::uint32_t                 remain_count        = 0;
	std::uint32_t                 default_weapon_type = 0;          // 1..6 for the default items
	std::array< std::int32_t, 2 > function_info       = { -1, -1 };
	std::uint32_t                 remain_period       = 0;          // Period of the last activation
	std::array< std::int32_t, 3 > slot_state          = { -2, -2, -2 };
	std::uint32_t                 product_id          = 0;

	auto permanent() const -> bool;
};

// _STORE_ITEM / CBT_UserStore (an inbox element)
struct inbox_item_t {
	std::uint32_t  store_seq   = 0;      // UserStoreSeqNo (m_dwInboxUProductID)
	std::uint32_t  product_id  = 0;
	std::uint32_t  gift_type   = 0;
	std::uint32_t  confirm     = 0;
	std::u16string sender;
	std::int64_t   recv_date   = 0;
	std::u16string message;
	std::int64_t   end_date    = 0;      // 0 = NULL (no expiry)
};

constexpr std::size_t k_equip_pages     = 2;    // eEQUIP_PAGE_NORMAL, eEQUIP_PAGE_OFCR
constexpr std::size_t k_item_equip_num  = 20;   // ITEM_EQUIP_NUM
constexpr std::size_t k_auto_equip_num  = 8;    // eAutoEquip_MAX
constexpr std::size_t k_function_num    = 13;   // MAX_FUNCTION_NUM
constexpr std::size_t k_skill_slots     = 4;

struct equipment_t {
	std::array< std::array< std::int32_t, k_item_equip_num >, k_equip_pages > items{};       // m_EquipItems
	std::array< std::array< std::int32_t, k_auto_equip_num >, k_equip_pages > prev{};        // m_rEquipItemsPrev
	std::array< std::array< std::int32_t, k_auto_equip_num >, k_equip_pages > auto_equip{};  // m_rAutoEquipInfo
	std::array< std::array< std::int32_t, 15 >, k_equip_pages >              free_pass{};    // m_FreePassEquipItems
	std::array< std::int32_t, k_function_num >                                function{};    // function equip
	std::array< std::array< std::int32_t, k_skill_slots >, k_equip_pages >    skill{};

	static auto make_default() -> equipment_t;   // cbp_character_create + cbp_character_equipitems ISNULLs
};

struct account_t {
	std::u16string                account;           // StrNexonID
	std::uint32_t                 uid      = 0;      // oidUser
	bool                          created  = false;  // has a character (CBT_User row)
	std::u16string                nickname;
	std::uint32_t                 face     = 0;
	std::int64_t                  create_date = 0;
	std::uint32_t                 used_nx  = 0;      // CBT_User.usedNX (first-buy rule)
	std::int64_t                  money    = 0;      // GP   (wallet = normal)
	std::int64_t                  cash     = 0;      // NX   (wallet = normal; Nexon billing balance)
	std::int64_t                  prepaid  = 0;      // NX prepaid
	std::uint32_t                 nick_name_color = 0;   // CBT_User.NickNameColor (cbp_user_nickname_color_change)
	std::int64_t                  color_end_date  = 0;   // CBT_User.ColorEndDate (FILETIME ticks, 0 = none)

	// the colour the client shows: NickNameColor while ColorEndDate has not passed (cbp_character_info)
	auto name_color( std::int64_t now ) const -> std::uint32_t { return color_end_date > now ? nick_name_color : 0; }
	// CBT_User_NickName_Background (_Name_BG_, cbp_user_nickname_background): outline and background
	// of the name; -1 / -1 without a row (the procedure's "no row" values)
	std::int32_t                  name_bg_emblem     = -1;
	std::int32_t                  name_bg_background = -1;
	std::int64_t                  name_bg_end_date   = 0;
	// CBT_UserFakeMark (COVER_MARK, cbp_set_fake_rank_mark / cbp_set_fake_nation_mark): the rank and
	// nation emblem shown instead of the real ones (0: none)
	std::uint32_t                 fake_rank_emblem   = 0;
	std::int64_t                  fake_rank_end      = 0;
	std::uint32_t                 fake_nation_emblem = 0;
	std::int64_t                  fake_nation_end    = 0;
	// cbp_user_fake_mark: an emblem whose end date has passed reads 0
	auto fake_rank( std::int64_t now ) const -> std::uint32_t { return fake_rank_end > now ? fake_rank_emblem : 0; }
	auto fake_nation( std::int64_t now ) const -> std::uint32_t { return fake_nation_end > now ? fake_nation_emblem : 0; }
	// what cbp_character_info reports: the row while EndDate has not passed, else 0 / 0
	auto name_bg( std::int64_t now ) const -> std::pair< std::uint32_t, std::uint32_t >
	{
		if ( name_bg_end_date > now && name_bg_emblem >= 0 )
		{
			return { static_cast< std::uint32_t >( name_bg_emblem ), static_cast< std::uint32_t >( name_bg_background ) };
		}
		return { 0, 0 };
	}
	std::vector< inv_item_t >     inventory;
	std::vector< inbox_item_t >   inbox;
	equipment_t                   equip = equipment_t::make_default();

	auto find_item( std::uint32_t uitem_id ) -> inv_item_t*;
	auto find_item_by_no( std::uint32_t item_no ) -> inv_item_t*;     // CCharacterInventory::FindItemByItemNo
	auto find_inbox( std::uint32_t store_seq ) -> inbox_item_t*;
	auto remove_item( std::uint32_t uitem_id ) -> bool;
	auto remove_inbox( std::uint32_t store_seq ) -> bool;
	auto default_item_no( std::uint32_t default_type ) const -> std::int64_t;   // GetDefaultItemNo (-1 none)
	auto is_default_item( std::uint32_t item_no ) const -> bool;                // IsDefaultWeapon
	auto is_equipped( std::size_t page, std::int32_t item_no ) const -> bool;
	auto is_equipped( std::int32_t item_no ) const -> bool;
};

class c_state {
public:
	// path empty: in-memory only. Loads an existing file; a missing file starts empty. Throws on a
	// file that exists but cannot be read (the user's state is never silently replaced).
	auto open( const std::string& path ) -> void;
	auto save() -> bool;
	auto persistent() const -> bool { return !path_.empty(); }
	auto path() const -> const std::string& { return path_; }

	// the account of a login name (created on first use, without a character)
	auto account( const std::u16string& name ) -> account_t&;
	auto find_account( const std::u16string& name ) -> account_t*;

	auto next_uitem_id() -> std::uint32_t { return next_uitem_id_++; }
	auto next_store_seq() -> std::uint32_t { return next_store_seq_++; }

	// CGachaTurn (BroadcastServer): turn of a gacha class, -1 when it has none yet
	auto gacha_turn( std::uint32_t gacha_class ) const -> std::int64_t;
	auto set_gacha_turn( std::uint32_t gacha_class, std::uint32_t turn ) -> void;
	auto seed_gacha_turns( const std::map< std::uint32_t, std::uint32_t >& turns ) -> void;

private:
	auto load_file() -> void;

	std::string                                        path_;
	std::vector< std::unique_ptr< account_t > >        accounts_;
	std::map< std::uint32_t, std::uint32_t >           gacha_turns_;
	bool                                               gacha_seeded_  = false;
	std::uint32_t                                      next_uid_       = 1;
	std::uint32_t                                      next_uitem_id_  = 1;
	std::uint32_t                                      next_store_seq_ = 1;
};

inline c_state g_state = {};

}

#endif // !CAE_LOBBY_USER_STATE_HPP
