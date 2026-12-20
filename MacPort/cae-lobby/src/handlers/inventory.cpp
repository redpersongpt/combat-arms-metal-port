//
// Inventory and equipment (the parts of WP-LINV the shop needs, native/PLAN_SINGLEPLAYER.md L8/L9):
//   CL_CHAR_ITEM              HCL_CharItem (cbp_character_inventory: UseType 1, EndDate > now, by
//                             InventorySeqNo) + EXT unlimited inventory (LC_IvenItemSupply after 250)
//   CL_CHAR_EQUIP_INFO        HCL_CharEquipInfo (equipped items that are gone fall back to the base items)
//   CL_CHAR_ITEM_EQUIP        HCL_CharItemEquip -> CCharacterInventoryManager::UserItemEquip ->
//                             CCharacterInventory::EquipItem
//   CL_CHAR_ITEM_RELEASE      HCL_CharItemRelease -> UserItemRelease -> ReleaseItem
//   CL_CHAR_ITEM_EXPIRE       HCL_CharItemExpire (sell back / discard): CheckUserItemExpire,
//                             CalcTotalSellGP, cbp_item_expire, R_CharItemExpire
//   CL_CHAR_ITEM_PERIODFINISH HCL_CharItemPeriodFinsh -> ItemPeriodFinish / AutoDestroyItem
//   CL_EXTEND_ITEM            HCL_ExtendItem -> CharacterRenewItem (renewal kit): CheckRenewable needs
//                             CBT_ItemInfo_RenewalItemList, which is empty in the BR database, so
//                             every kit/target pair is refused (ERD_INTERNAL) as on the BR server
//   CL_CHAR_INVENTORY_ITEM_USE (function items: WP-LINV L15; answers the item's state)
//
#include "pch.hpp"
#include "client.hpp"
#include "clock.hpp"

#include <set>

namespace {

using namespace cae;

constexpr std::uint32_t k_null_id = 0xFFFFFFFFu;

// ITEM_SUBTYPE_COSMETIC_* (Source/src/Shared/TypeDefine.h)
constexpr std::uint32_t k_cosmetic_all            = 31;
constexpr std::uint32_t k_cosmetic_basechar       = 32;
constexpr std::uint32_t k_cosmetic_mercenary      = 33;
constexpr std::uint32_t k_cosmetic_basechar_merc  = 34;
constexpr std::uint32_t k_cosmetic_specialist     = 35;
constexpr std::uint32_t k_cosmetic_assassin       = 36;

constexpr std::array< std::int32_t, 4 > k_base_weapons = { 20, 24, 0, 7 };   // BASE_*_ITEM_ID

auto slot_num( std::int32_t item_no ) -> std::uint32_t
{
	const auto* it = item_no >= 0 ? g_shop.item( static_cast< std::uint32_t >( item_no ) ) : nullptr;
	return it ? it->slot_num : 0;
}

auto type_of( std::int32_t item_no ) -> std::int32_t
{
	return item_no >= 0 ? g_shop.item_type( static_cast< std::uint32_t >( item_no ) ) : itemtype_none;
}

struct equip_ops {
	account_t&   a;
	std::size_t  page;

	auto items() -> std::array< std::int32_t, k_item_equip_num >& { return a.equip.items[ page ]; }

	// CCharacterInventory::SetAutoEquipInfo
	auto set_auto( std::int32_t et, std::int32_t prev, std::int32_t value ) -> void
	{
		std::int32_t aet = -1;
		switch ( et )
		{
		case equip_assult: aet = 0; break;
		case equip_subgun: aet = 1; break;
		case equip_knife:  aet = 2; break;
		case equip_bomb:   aet = 3; break;
		case equip_backpack_slot1: aet = 4; break;
		case equip_backpack_slot2: aet = 5; break;
		case equip_backpack_slot3: aet = 6; break;
		case equip_backpack_slot4: aet = 7; break;
		default: return;
		}
		a.equip.prev[ page ][ aet ]       = prev;
		a.equip.auto_equip[ page ][ aet ] = value;
	}

	// ReleaseBackPackSlotItem( page )
	auto release_backpack_slots() -> void
	{
		for ( std::int32_t et = equip_backpack_slot1; et <= equip_backpack_slot4; ++et )
		{
			set_auto( et, items()[ et ], 1 );
			items()[ et ] = -1;
			a.equip.free_pass[ page ][ et ] = 0;
		}
	}

	// ReleaseBackPackSlotItem( page, item no )
	auto release_backpack_slot( std::int32_t item_no ) -> void
	{
		for ( std::int32_t et = equip_backpack_slot1; et <= equip_backpack_slot4; ++et )
		{
			if ( items()[ et ] == item_no )
			{
				set_auto( et, items()[ et ], 1 );
				items()[ et ] = -1;
				a.equip.free_pass[ page ][ et ] = 0;
				return;
			}
		}
	}

	auto release_gear() -> void
	{
		for ( std::int32_t et : { equip_helmet, equip_face, equip_goggle, equip_muniform, equip_buniform, equip_backpack } )
		{
			items()[ et ] = -1;
			a.equip.free_pass[ page ][ et ] = 0;
		}
	}

	auto release_cosmetic_for_figure() -> void
	{
		for ( std::int32_t et = equip_cosmetic_character; et <= equip_cosmetic_backpack; ++et )
		{
			const auto* it = items()[ et ] >= 0 ? g_shop.item( static_cast< std::uint32_t >( items()[ et ] ) ) : nullptr;
			if ( it && ( it->detail_type == k_cosmetic_mercenary || it->detail_type == k_cosmetic_specialist || it->detail_type == k_cosmetic_assassin ) )
			{
				items()[ et ] = -1;
			}
		}
	}

	auto release_depend_on_figure( std::int32_t equipped_figure, std::int32_t item_no ) -> void
	{
		if ( slot_num( equipped_figure ) > 0 || slot_num( item_no ) > 0 )
		{
			release_backpack_slots();
		}
		release_cosmetic_for_figure();
	}

	// CCharacterInventory::SetBaseEquipitems
	auto set_base( std::int32_t et ) -> void
	{
		if ( et < 0 || et >= static_cast< std::int32_t >( k_item_equip_num ) )
		{
			return;
		}
		if ( et >= equip_assult && et <= equip_bomb )
		{
			set_auto( et, items()[ et ], 1 );
			const std::int64_t d = a.default_item_no( static_cast< std::uint32_t >( et + 1 ) );
			const std::int32_t base = d >= 0 ? static_cast< std::int32_t >( d ) : k_base_weapons[ et ];
			items()[ et ] = base;
			release_backpack_slot( base );
		}
		else if ( et == equip_backpack )
		{
			if ( page == 0 )
			{
				const std::int64_t d = a.default_item_no( 6 );
				items()[ et ] = d >= 0 ? static_cast< std::int32_t >( d ) : 7001;
			}
			else
			{
				items()[ et ] = -1;
			}
			release_backpack_slots();
		}
		else if ( et == equip_figure )
		{
			const std::int32_t fig = items()[ et ];
			items()[ et ] = -1;
			release_depend_on_figure( fig, -1 );
		}
		else
		{
			set_auto( et, items()[ et ], 1 );
			items()[ et ] = -1;
		}
	}

	// GetEquipTypeByItemNo
	auto slot_of( std::int32_t item_no ) -> std::int32_t
	{
		for ( std::int32_t et = 0; et < static_cast< std::int32_t >( k_item_equip_num ); ++et )
		{
			if ( items()[ et ] == item_no )
			{
				return et;
			}
		}
		return equip_release;
	}
};

// CCharacterInventory::AutoDestroyItem: base items into the slots it held, options attached to it
// released, then the item is gone (UseType 0; the store drops the row)
auto destroy_item( account_t& a, std::uint32_t uitem_id ) -> void
{
	inv_item_t* it = a.find_item( uitem_id );
	if ( !it )
	{
		return;
	}
	const auto item_no = static_cast< std::int32_t >( it->item_no );
	for ( std::size_t page = 0; page < k_equip_pages; ++page )
	{
		equip_ops ops{ a, page };
		ops.set_base( ops.slot_of( item_no ) );
	}
	for ( auto& other : a.inventory )
	{
		for ( auto& parent : other.parent_uitem_id )
		{
			if ( parent == uitem_id ) parent = 0;
		}
	}
	a.remove_item( uitem_id );
}

auto to_char_item( const inv_item_t& it ) -> shared::char_item_t
{
	shared::char_item_t c;
	c.uitem_id            = it.uitem_id;
	c.item_no             = it.item_no;
	c.parent_uitem_id     = it.parent_uitem_id;
	c.is_used             = it.is_used;
	c.start_time          = clock::to_filetime( it.start_time );
	c.end_time            = clock::to_filetime( it.end_time );
	c.use_type            = it.use_type;
	c.remain_count        = it.remain_count;
	c.default_weapon_type = it.default_weapon_type;
	c.function_info       = it.function_info;
	c.remain_period       = it.remain_period;
	c.item_slot_state     = it.slot_state;
	return c;
}

}

// ---- CL_CHAR_ITEM ------------------------------------------------------------------------------

auto cae::c_client::on_char_item( const c_protocol& protocol ) -> bool
{
	auto& a = *this->acct;
	const std::int64_t now = clock::now();

	// cbp_character_inventory: only items that have not expired (EndDate > GETDATE()); the expired
	// ones fall back to the base equipment like CCharacterInventory::CheckItems does
	std::vector< std::uint32_t > expired;
	for ( const auto& it : a.inventory )
	{
		if ( it.use_type == 1 && it.end_time <= now )
		{
			expired.push_back( it.uitem_id );
		}
	}
	for ( const auto id : expired )
	{
		destroy_item( a, id );
	}
	if ( !expired.empty() )
	{
		CAE_INFO( "{} expired item(s) removed", expired.size() );
		this->save_state();
	}

	std::vector< const inv_item_t* > list;
	for ( const auto& it : a.inventory )
	{
		if ( it.use_type == 1 )
		{
			list.push_back( &it );
		}
	}
	std::sort( list.begin(), list.end(), [] ( const inv_item_t* x, const inv_item_t* y ) { return x->uitem_id < y->uitem_id; } );

	//
	// EXT (inventory = unlimited): CLR_CharItem holds MAX_ITEM_NUM_PER_CHAR = 250 items and the
	// client's CItemListMgr::MakeItemList rebuilds its list from every CLR_CharItem, so the BR server
	// never had more. The items past 250 follow as LC_IvenItemSupply (3 per message), whose handler
	// (CCBAGameClientShell::InsertItemUserInven -> CItemListMgr::BuyItem) appends them like freshly
	// bought items. The first 250 are the items whose full CLR_CharItem state matters to the client:
	// default and equipped items, weapon mods and the weapons they sit on, function items, items with a
	// count or not yet used.
	//
	if ( list.size() > k_max_item_num_per_char )
	{
		std::set< std::uint32_t > parents;
		for ( const auto* it : list )
		{
			for ( const auto p : it->parent_uitem_id ) if ( p ) parents.insert( p );
		}
		auto pinned = [ & ]( const inv_item_t* it ) -> bool
		{
			const auto* info = g_shop.item( it->item_no );
			return it->default_weapon_type > 0 || a.is_equipped( static_cast< std::int32_t >( it->item_no ) ) ||
				it->parent_uitem_id[ 0 ] || it->parent_uitem_id[ 1 ] || parents.count( it->uitem_id ) ||
				it->remain_count > 0 || it->is_used != 1 || ( info && info->item_type == itemtype_disposable );
		};
		std::stable_partition( list.begin(), list.end(), pinned );
	}

	auto response = this->make_response< clr_char_item >();
	const std::size_t first = std::min< std::size_t >( list.size(), response->items.size() );
	for ( std::size_t k = 0; k < first; ++k )
	{
		response->items[ k ] = to_char_item( *list[ k ] );
	}
	response->count = static_cast< std::uint32_t >( first );

	if ( !this->send( response.get() ) )
	{
		return false;
	}

	std::size_t supplied = 0;
	for ( std::size_t k = first; k < list.size(); k += 3 )
	{
		auto supply = this->make_response< lc_iven_item_supply >();
		supply->event_type = 0;   // ITEM_SUPPLY_EVENT_Nothing
		for ( std::size_t j = k; j < std::min( list.size(), k + 3 ); ++j )
		{
			const auto* it = list[ j ];
			supply->items[ supply->count++ ] = { static_cast< std::int32_t >( it->item_no ), it->uitem_id,
				clock::to_filetime( it->end_time ), it->remain_count };
		}
		supplied += supply->count;
		if ( !this->send( supply.get() ) )
		{
			return false;
		}
	}

	CAE_DEBUG( "CL_CHAR_ITEM -> {} item(s) in CLR_CharItem{}", first,
		supplied ? std::format( ", {} more as LC_IvenItemSupply (unlimited inventory)", supplied ) : std::string{} );
	return true;
}

// ---- CL_CHAR_EQUIP_INFO ------------------------------------------------------------------------

auto cae::c_client::on_char_equip_info( const c_protocol& protocol ) -> bool
{
	auto& a = *this->acct;
	bool changed = false;

	// HCL_CharEquipInfo: an equipped item that is not in the inventory goes back to the base item
	for ( std::size_t page = 0; page < k_equip_pages; ++page )
	{
		equip_ops ops{ a, page };
		for ( std::int32_t et = 0; et < static_cast< std::int32_t >( k_item_equip_num ); ++et )
		{
			const std::int32_t item_no = a.equip.items[ page ][ et ];
			if ( item_no == -1 || a.find_item_by_no( static_cast< std::uint32_t >( item_no ) ) )
			{
				continue;
			}
			a.equip.items[ page ][ et ] = -1;
			ops.set_base( et );
			changed = true;
		}
	}
	if ( changed )
	{
		this->save_state();
	}

	auto response = this->make_response< clr_char_equip_info >();
	response->char_equip      = a.equip.items;
	response->char_equip_prev = a.equip.prev;
	response->auto_equip_info = a.equip.auto_equip;
	response->free_pass_equip = a.equip.free_pass;
	response->function_equip  = a.equip.function;
	response->skill_equip     = a.equip.skill;
	response->free_item_equips.front().fill( k_null_id );        // CBT_UserFreeItemRotation: none
	response->free_item_equips.back().fill( k_null_id );
	response->free_pass_gold_equips.front().fill( k_null_id );   // CBT_UserFreePassGoldEquip: none
	response->free_pass_gold_equips.back().fill( k_null_id );
	return this->send( response.get() );
}

// ---- CL_CHAR_ITEM_EQUIP / RELEASE --------------------------------------------------------------

auto cae::c_client::on_item_equip( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_item_equip >();
	auto& a = *this->acct;

	auto equip = [ & ]() -> bool
	{
		const std::size_t  page = static_cast< std::size_t >( request.page );
		const std::int32_t et   = static_cast< std::int32_t >( request.type );
		if ( request.page < 0 || page >= k_equip_pages || et < 0 || et >= static_cast< std::int32_t >( k_item_equip_num ) )
		{
			return false;
		}
		const inv_item_t* it = a.find_item( request.uitem_id );
		if ( !it )
		{
			return false;    // ERR_NOT_EXIST_ITEM
		}
		const auto item_no = static_cast< std::int32_t >( it->item_no );
		if ( page == 1 && !g_shop.ofcr_allowed( it->item_no ) )
		{
			return false;    // ERD_OFCR_ITEM_NOT_ALLOW
		}

		const auto category = c_shop::equip_category( et );
		if ( category == equip_category_none || a.is_equipped( page, item_no ) )
		{
			return false;
		}

		equip_ops ops{ a, page };
		const std::int32_t figure      = ops.items()[ equip_figure ];
		const std::int32_t figure_type = type_of( figure );
		if ( figure != -1 && ( figure_type == itemtype_speciallist || figure_type == itemtype_assassin ) && category == equip_category_gear )
		{
			return false;
		}

		const std::int32_t item_type = type_of( item_no );
		if ( category == equip_category_backpack_slot )
		{
			// CCharacterInventoryManager::_CheckUserBackpackEquip
			if ( figure_type == itemtype_speciallist || figure_type == itemtype_assassin )
			{
				// CheckSpecialItemEquip: agent figures carry their own items
				if ( item_type != itemtype_special && item_type != itemtype_assassin_item )
				{
					return false;
				}
			}
			else if ( item_type != itemtype_special && item_type != itemtype_assassin_item )
			{
				std::uint32_t slots = figure > 0 ? slot_num( figure ) : 0;
				const std::int32_t backpack = ops.items()[ equip_backpack ];
				if ( backpack < 7001 )
				{
					if ( slots == 0 ) return false;
				}
				else
				{
					slots += slot_num( backpack );
				}
				if ( slots == 0 || et > static_cast< std::int32_t >( slots + equip_backpack ) )
				{
					return false;
				}
				// CanEquipInBackpack: a weapon, not a knife
				if ( c_shop::equip_category( c_shop::equip_type_by_item_type( item_type ) ) != equip_category_weapon || item_type == itemtype_knife )
				{
					return false;
				}
			}
			else
			{
				return false;
			}
		}
		else if ( et != c_shop::equip_type_by_item_type( item_type ) )
		{
			return false;    // ERR_EQUIP_ITEM_ITEM_TYPE_INVALID
		}

		// CCharacterInventory::EquipItem
		if ( et == equip_backpack )
		{
			ops.release_backpack_slots();
		}
		if ( et == equip_figure )
		{
			if ( item_type == itemtype_speciallist || figure_type == itemtype_speciallist ||
				item_type == itemtype_assassin || figure_type == itemtype_assassin )
			{
				ops.release_gear();
			}
			ops.release_depend_on_figure( figure, item_no );
		}
		if ( category == equip_category_cosmetic )
		{
			const auto* info = g_shop.item( it->item_no );
			const auto* fig  = figure >= 0 ? g_shop.item( static_cast< std::uint32_t >( figure ) ) : nullptr;
			switch ( info ? info->detail_type : 0 )
			{
			case k_cosmetic_all:
				break;
			case k_cosmetic_basechar:
				if ( figure_type != itemtype_none ) return false;
				break;
			case k_cosmetic_basechar_merc:
				if ( figure_type != itemtype_none && figure_type != itemtype_figure ) return false;
				break;
			case k_cosmetic_mercenary: case k_cosmetic_specialist: case k_cosmetic_assassin:
				if ( !fig || info->function_info != fig->function_info ) return false;
				break;
			default:
				return false;
			}
		}
		if ( et == equip_cosmetic_character )
		{
			for ( std::int32_t c = equip_cosmetic_head; c <= equip_cosmetic_backpack; ++c ) ops.items()[ c ] = -1;
		}
		ops.set_auto( et, ops.items()[ et ], 0 );
		ops.items()[ et ] = item_no;
		if ( et < 15 )
		{
			a.equip.free_pass[ page ][ et ] = 0;
		}
		return true;
	};

	if ( !equip() )
	{
		CAE_WARN( "CL_CHAR_ITEM_EQUIP uitem {} item {} type {} page {} refused", request.uitem_id, request.item_no,
			static_cast< std::int32_t >( request.type ), static_cast< std::int32_t >( request.page ) );
		return this->send_fail( CLR_CHAR_ITEM_EQUIP, err_state, err_item_equip_fail );
	}
	this->save_state();
	CAE_DEBUG( "CL_CHAR_ITEM_EQUIP uitem {} -> slot {} page {}", request.uitem_id, static_cast< std::int32_t >( request.type ),
		static_cast< std::int32_t >( request.page ) );
	return this->send( CLR_CHAR_ITEM_EQUIP );
}

auto cae::c_client::on_item_release( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_item_release >();
	auto& a = *this->acct;

	auto release = [ & ]() -> bool
	{
		const std::size_t  page = static_cast< std::size_t >( request.page );
		const std::int32_t et   = static_cast< std::int32_t >( request.type );
		if ( request.page < 0 || page >= k_equip_pages || et < 0 || et >= static_cast< std::int32_t >( k_item_equip_num ) )
		{
			return false;
		}
		// UserItemRelease: the base weapons stay
		const auto category = c_shop::equip_category( et );
		if ( category == equip_category_weapon || category == equip_category_gear || category == equip_category_figure )
		{
			if ( std::find( k_base_weapons.begin(), k_base_weapons.end(), static_cast< std::int32_t >( request.item_no ) ) != k_base_weapons.end() )
			{
				return false;
			}
		}
		if ( !a.find_item( request.uitem_id ) )
		{
			return false;
		}
		// CCharacterInventory::ReleaseItem
		if ( category == equip_category_none || category == equip_category_weapon )
		{
			return false;
		}
		equip_ops ops{ a, page };
		if ( et == equip_backpack )
		{
			ops.release_backpack_slots();
		}
		else if ( et == equip_figure )
		{
			ops.release_depend_on_figure( ops.items()[ equip_figure ], -1 );
		}
		ops.set_auto( et, ops.items()[ et ], 0 );
		ops.items()[ et ] = -1;
		return true;
	};

	if ( !release() )
	{
		return this->send_fail( CLR_CHAR_ITEM_RELEASE, err_state, err_item_release_fail );
	}
	this->save_state();
	return this->send( CLR_CHAR_ITEM_RELEASE );
}

// ---- CL_CHAR_ITEM_EXPIRE (sell back / discard) -------------------------------------------------

auto cae::c_client::on_item_expire( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_item_expire >();
	auto& a = *this->acct;

	if ( request.item_no >= k_rental_offset )
	{
		// _RentSystem: the BR handler answers ERD_RENT_SELLBACK_NOT_ALLOWED and then (no return in
		// HCL_CharItemExpire) goes on with the normal path, which answers again
		auto refuse = this->make_response< clr_char_item_expire >();
		refuse->item_no       = request.item_no;
		refuse->total_sell_gp = 0;
		refuse->result        = 0;
		refuse->make_reason( err_state, erd_rent_sellback_not_allowed );
		if ( !this->send( refuse.get() ) )
		{
			return false;
		}
	}

	// CCharacterInventoryManager::CheckUserItemExpire
	auto check = [ & ]() -> bool
	{
		const std::uint32_t no = request.item_no;
		if ( no == 20 || no == 24 || no == 0 || no == 7 || no == 4007 || no == 7001 )
		{
			return false;
		}
		const std::int32_t item_type = g_shop.item_type( no );
		if ( item_type == itemtype_none || a.is_default_item( no ) )
		{
			return false;
		}
		if ( c_shop::equip_category( c_shop::equip_type_by_item_type( item_type ) ) == equip_category_option )
		{
			if ( const inv_item_t* it = a.find_item( request.uitem_id ); it && ( it->parent_uitem_id[ 0 ] || it->parent_uitem_id[ 1 ] ) )
			{
				return false;   // IsEquipedOption
			}
		}
		else if ( a.is_equipped( static_cast< std::int32_t >( no ) ) )
		{
			return false;
		}
		const inv_item_t* it = a.find_item( request.uitem_id );
		if ( !it || it->item_no != no )
		{
			return false;
		}
		if ( request.total_sell_gp )
		{
			// CalcTotalSellGP
			const std::uint32_t sell = g_shop.sell_back_price( no );
			std::uint32_t total = 0;
			if ( it->remain_count > 0 )
			{
				total = it->remain_count * sell;
			}
			else
			{
				const std::int64_t now = clock::now();
				if ( it->end_time > now )
				{
					const std::int64_t secs = ( it->end_time - now ) / clock::k_ticks_per_second;
					std::uint32_t days = static_cast< std::uint32_t >( secs / 3600 / 24 + 1 );
					// "permanent": the end year is 10 or more years after this one
					std::int64_t y_now = 0, y_end = 0; unsigned m = 0, d = 0;
					compat::civil_from_days( ( now - compat::EPOCH_DIFF_100NS ) / clock::k_ticks_per_day, y_now, m, d );
					compat::civil_from_days( ( it->end_time - compat::EPOCH_DIFF_100NS ) / clock::k_ticks_per_day, y_end, m, d );
					if ( y_now + 10 <= y_end || days > k_max_sell_period )
					{
						days = k_max_sell_period;
					}
					total = sell * days;
				}
			}
			if ( total != request.total_sell_gp )
			{
				return false;
			}
		}
		return true;
	};

	auto response = this->make_response< clr_char_item_expire >();
	response->item_no = request.item_no;

	if ( !check() )
	{
		CAE_WARN( "CL_CHAR_ITEM_EXPIRE uitem {} item {} sell {} refused", request.uitem_id, request.item_no, request.total_sell_gp );
		response->total_sell_gp = 0;
		response->result        = 0;
		response->make_reason( err_state, err_item_expire_fail );
		return this->send( response.get() );
	}

	// cbp_item_expire: the item is gone, CBT_User.Money += the sell back GP
	destroy_item( a, request.uitem_id );
	this->add_gp( request.total_sell_gp );
	this->save_state();

	CAE_INFO( "Item {} (uitem {}) {} for {} GP", request.item_no, request.uitem_id, request.total_sell_gp ? "sold back" : "discarded",
		request.total_sell_gp );

	response->total_sell_gp = request.total_sell_gp;
	return this->send( response.get() );
}

auto cae::c_client::on_item_period_finish( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_item_period_finish >();
	auto& a = *this->acct;

	auto response = this->make_response< clr_char_item_period_finish >();
	if ( request.item_num > request.uitem_id_list.size() )
	{
		response->result = 0;
		response->make_reason( err_state, err_item_period_fail );
		return this->send( response.get() );
	}

	// CCharacterInventory::ItemPeriodFinish: the expired ones are destroyed, the others answer 0
	const std::int64_t now = clock::now();
	for ( std::uint32_t k = 0; k < request.item_num; ++k )
	{
		const std::uint32_t id = request.uitem_id_list[ k ];
		const inv_item_t*   it = a.find_item( id );
		if ( it && it->end_time <= now )
		{
			destroy_item( a, id );
			response->uitem_id_list[ k ] = id;
		}
		else
		{
			response->uitem_id_list[ k ] = 0;
		}
	}
	response->item_num   = request.item_num;
	response->equip_item = 1;
	this->save_state();
	return this->send( response.get() );
}

auto cae::c_client::on_extend_item( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_extend_item >();
	auto& a = *this->acct;

	// CCharacterInventory::CheckRenewable
	std::int32_t detail = erd_no_info;
	const inv_item_t* kit    = a.find_item( request.uitem_id );
	const inv_item_t* target = a.find_item( request.using_uitem_id );
	if ( !kit || kit->is_used != 1 || kit->remain_count == 0 )
	{
		detail = err_extend_item_not_found;
	}
	else if ( !target )
	{
		detail = err_uitemid_not_found;
	}
	else
	{
		const std::int32_t type = g_shop.item_type( target->item_no );
		if ( type == itemtype_plus || type == itemtype_disposable || c_shop::is_material( type ) )
		{
			detail = err_function_not_extend;
		}
		else if ( target->permanent() || target->default_weapon_type > 0 )
		{
			detail = err_permanent_not_extend;
		}
		else
		{
			// CRenewalItemListLoader::IsRenewable: CBT_ItemInfo_RenewalItemList has no rows in BR
			detail = erd_internal;
		}
	}
	return this->send_fail< clr_extend_item >( err_state, detail );
}

// ---- CL_CHAR_INVENTORY_ITEM_USE (function items) -----------------------------------------------
//
// CUserProcess::InventoryItemUse (UserProcess.cpp) and the procedures / result handlers of each
// ITEM_SUB_TYPE (DBProcess.cpp R_* / H_*), on the emulated inventory:
//   NickNameColor         cbp_user_nickname_color_change, R_UserNickNameColorChange
//   NickName_Background   cbp_user_nickname_background, H_UserNickNameBackground (_Name_BG_)
//   CrosshairColor        cbp_cross_hair_color, H_CrossHairColor
//   USER_NAME             CheckChangeName + cbp_user_nickname_change, R_UserNameChange
//   USER_KILLDEATH        cbp_user_kill_dead_init, R_UserKillDeadInit
//   BaseCharacter/Gender  cbp_user_face_change, R_UserFaceChange
//   ExpPlus ... (frequency) cbp_frequency_item_use, H_FrequencyItem
//   InfectedMercenary, StatViewer, SkillSlotExtender, GoldPackage, MonthlyPass, ExtendSpecialBackPack,
//   WeaponFreePass, HiSecCaseKey, NoSpecialist, CHANGE_WEAPON_SET, FreePassGold
//                         the period activation of cbp_infected_mercenary / cbp_special_backpack /
//                         cbp_free_pass_item / cbp_user_hisec_case_key_activate ... (H_InfectedMercenary)
//   clan items            ERR_CLAN_NOT_JOIN (no clan in single player)
//
namespace {

// ITEM_SUB_TYPE (Source/src/Shared/TypeDefine.h)
enum : std::uint32_t {
	sub_clan_name = 1, sub_clan_mark, sub_clan_score, sub_user_name, sub_user_killdeath, sub_base_character, sub_gender,
	sub_nickname_color, sub_clan_name_color, sub_super_room_master_kick, sub_crosshair_color, sub_default_weapon_change,
	sub_exp_plus, sub_gp_plus, sub_exp_gp_plus, sub_weapon_free_pass, sub_nation_code_change, sub_extend_special_backpack,
	sub_hisec_case_key, sub_infected_mercenary, sub_respawn_token, sub_user_ad_message, sub_extend_item, sub_stat_viewer,
	sub_bingo_number_box, sub_skill, sub_skill_slot_extender, sub_party_respawn_token,
	sub_no_specialist = 37, sub_change_weapon_set = 38, sub_gold_package = 41, sub_free_pass_gold = 42,
	sub_cover_rank_mark = 44, sub_cover_nation_mark = 45, sub_nickname_background = 46, sub_monthly_pass = 47,
	sub_single_play_token = 48,
};

constexpr std::int64_t k_year_2500 = cae::k_filetime_permanent;

// DATEADD(DAY, @period, base), or '2500-12-31 23:59:59' for a permanent (999) item
auto period_end( std::int64_t base, std::uint32_t period ) -> std::int64_t
{
	return period >= cae::k_permanent_item_period ? k_year_2500 : base + static_cast< std::int64_t >( period ) * cae::clock::k_ticks_per_day;
}

// an active (DStyleType 1, EndDate > now) item of the same ItemNo, other than `except`
auto active_same( cae::account_t& a, std::uint32_t item_no, std::uint32_t except, std::int64_t now ) -> cae::inv_item_t*
{
	cae::inv_item_t* found = nullptr;
	for ( auto& it : a.inventory )
	{
		if ( it.uitem_id != except && it.item_no == item_no && it.use_type == 1 && it.is_used == 1 && it.end_time > now )
		{
			if ( !found || it.uitem_id > found->uitem_id )     // max(inventoryseqno)
			{
				found = &it;
			}
		}
	}
	return found;
}

}

template< typename Response >
auto cae::c_client::use_fake_mark( inv_item_t& item, std::uint32_t emblem, bool rank, std::int64_t now ) -> bool
{
	auto& a = *this->acct;
	const char* what = rank ? "rank" : "nation";
	auto fail = [ & ]( int error, const char* why ) -> bool
	{
		// H_SetFakeRankMark answers every failure with ERR_DB_FAIL
		CAE_WARN( "CL_CHAR_INVENTORY_ITEM_USE uitem {} ({} camouflage, emblem {}) refused: {} (@outputerror {})",
			item.uitem_id, what, emblem, why, error );
		return this->send_fail< Response >( err_state, err_db_fail );
	};
	const std::uint32_t max = rank ? g_shop.max_fake_rank_emblem() : g_shop.max_fake_nation_emblem();
	if ( emblem == 0 )
	{
		return fail( 1, "no emblem" );
	}
	if ( emblem > max )
	{
		return fail( 2, "emblem above CBT_FakeMarkInfo" );
	}
	if ( item.is_used == 1 )
	{
		return fail( 5, "item already in use" );
	}
	std::uint32_t& cur_emblem = rank ? a.fake_rank_emblem : a.fake_nation_emblem;
	std::int64_t&  cur_end    = rank ? a.fake_rank_end : a.fake_nation_end;
	const std::uint32_t prev = cur_emblem;
	const std::uint32_t uid  = item.uitem_id;
	const std::uint32_t period = item.remain_period;

	// the active item of the same ItemNo (other than this one)
	inv_item_t* old = nullptr;
	for ( auto& x : a.inventory )
	{
		if ( x.uitem_id != uid && x.item_no == item.item_no && x.use_type == 1 && x.is_used == 1 && x.end_time > now )
		{
			old = &x;
		}
	}
	std::int64_t end = k_filetime_permanent;
	if ( period != k_permanent_item_period && period != 0 )
	{
		// isnull(enddate, '2500-12-31') -> getdate(): no row yet counts as ending now
		const std::int64_t mark_end = ( cur_end == 0 || cur_end >= k_filetime_permanent ) ? now : cur_end;
		const std::int64_t days = static_cast< std::int64_t >( period ) * clock::k_ticks_per_day;
		end = ( prev == emblem ) ? ( mark_end < now ? now + days : mark_end + days ) : now + days;
	}
	std::uint32_t active = uid, expired = 0;
	if ( prev == emblem )
	{
		// the same emblem: the item in use is extended, this one is used up
		if ( old )
		{
			old->end_time = end;
			active = old->uitem_id;
		}
		else
		{
			active = 0;
		}
		expired = uid;
	}
	else
	{
		// another emblem: this item starts, the one in use ends
		item.is_used  = 1;
		item.end_time = end;
		expired = old ? old->uitem_id : 0;
	}
	if ( expired )
	{
		destroy_item( a, expired );
	}
	cur_emblem = emblem;
	cur_end    = end;
	this->save_state();

	auto response = this->make_response< Response >();
	response->emblem          = emblem;
	response->end_date        = clock::to_filetime( end );
	response->uitem_id        = active;
	response->expire_uitem_id = expired;
	CAE_INFO( "{} camouflage: emblem {} until {} (uitem {}, used up {})", rank ? "Rank" : "Nation", emblem, clock::format( end ),
		active, expired );
	return this->send( response.get() );
}

auto cae::c_client::on_inventory_item_use( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_inventory_item_use >();
	auto& a = *this->acct;

	auto fail = [ & ]( std::int32_t detail, const char* why ) -> bool
	{
		CAE_WARN( "CL_CHAR_INVENTORY_ITEM_USE uitem {} refused: {} (reason {:#x})", request.uitem_id, why, ( err_state << 16 ) | detail );
		return this->send_fail< clr_char_inventory_item_use >( err_state, detail );
	};

	inv_item_t* it = a.find_item( request.uitem_id );
	if ( !it || it->use_type != 1 )
	{
		return fail( err_not_find_item_uitemid, "no such item" );
	}
	const auto* base = g_shop.item( it->item_no );
	if ( !base )
	{
		return fail( err_not_find_item_uitemid, "unknown item" );
	}
	if ( base->item_type != itemtype_disposable || base->detail_type == 0 )
	{
		return fail( err_item_type_error, "not a function item" );
	}
	if ( base->item_no == 9033 )      // IsActivateBlockItem: nation code change (EnableNationCodeChange off)
	{
		return fail( err_activate_block_item, "nation code change" );
	}

	const std::int64_t now  = clock::now();
	const std::uint32_t sub = base->detail_type;
	const std::uint32_t uid = it->uitem_id;
	auto response = this->make_response< clr_char_inventory_item_use >();
	response->uitem_id = uid;

	// the item is used up (CCharacterInventory::InventoryItemUsed)
	auto used_up = [ & ]( std::uint32_t uitem_id ) -> void
	{
		destroy_item( a, uitem_id );
	};

	// cbp_infected_mercenary & co: a second item of the same ItemNo extends the active one
	auto activate_period = [ & ]( std::optional< std::int32_t > function_info ) -> bool
	{
		if ( it->is_used == 1 )
		{
			return fail( err_db_fail, "already in use" );                         // @outputerror 1
		}
		const std::uint32_t period = it->remain_period;
		std::uint32_t reuse = uid, expire = 0;
		std::int64_t end = 0;
		if ( inv_item_t* used = active_same( a, it->item_no, uid, now ) )
		{
			end = period_end( used->end_time, period );
			used->end_time = end;
			if ( function_info ) used->function_info[ 0 ] = *function_info;
			reuse  = used->uitem_id;
			expire = uid;
			used_up( uid );
		}
		else
		{
			end = period_end( now, period );
			it->end_time = end;
			it->is_used  = 1;
			if ( function_info ) it->function_info[ 0 ] = *function_info;
		}
		response->uitem_id        = reuse;
		response->expire_uitem_id = expire;
		response->end_time        = clock::to_filetime( end );
		return true;
	};

	// COVER_MARK: Rank / Nation Camouflage (ItemUseFakeRankMark / ItemUseFakeNationMark ->
	// cbp_set_fake_rank_mark / cbp_set_fake_nation_mark -> H_SetFakeRankMark / H_SetFakeNationMark),
	// answered with CLR_SET_FAKE_RANK_MARK / CLR_SET_FAKE_NATION_MARK
	if ( sub == sub_cover_rank_mark || sub == sub_cover_nation_mark )
	{
		const bool rank = sub == sub_cover_rank_mark;
		return rank ? this->use_fake_mark< clr_set_fake_rank_mark >( *it, request.emblem, true, now )
		            : this->use_fake_mark< clr_set_fake_nation_mark >( *it, request.emblem, false, now );
	}

	switch ( sub )
	{
	case sub_clan_name: case sub_clan_mark: case sub_clan_score: case sub_clan_name_color:
		return fail( err_clan_not_join, "clan item (no clan in single player)" );

	case sub_nickname_color:
	{
		// cbp_user_nickname_color_change (the used item is looked up by ItemNo 9008 like the procedure)
		if ( it->is_used == 1 )
		{
			return fail( err_nickname_color_already_used, "colour item already used" );
		}
		const std::uint32_t period = it->remain_period;
		const std::uint32_t color  = request.color_id;
		inv_item_t* used = active_same( a, 9008, uid, now );
		std::uint32_t reuse = uid, expire = 0;
		std::int64_t end = 0;
		if ( used && color != a.nick_name_color )
		{
			end = period_end( now, period );
			it->end_time = end;
			it->is_used  = 1;
			expire = used->uitem_id;
			used_up( expire );
		}
		else if ( used )
		{
			end = period_end( used->end_time, period );
			used->end_time = end;
			reuse  = used->uitem_id;
			expire = uid;
			used_up( uid );
		}
		else
		{
			end = period_end( now, period );
			it->end_time = end;
			it->is_used  = 1;
		}
		a.nick_name_color = color;
		a.color_end_date  = end;
		response->uitem_id        = reuse;
		response->expire_uitem_id = expire;
		response->end_time        = clock::to_filetime( end );
		CAE_INFO( "Nickname colour {} until {} (uitem {}, used up {})", color, clock::format( end ), reuse, expire );
		break;
	}

	case sub_nickname_background:
	{
		// _Name_BG_: ItemUseUserNickNameBackground -> cbp_user_nickname_background ->
		// H_UserNickNameBackground (the active item is looked up by ItemNo 9080 like the procedure)
		if ( it->is_used == 1 )
		{
			return fail( err_nickname_background_already_used, "name background item already used" );   // @out_Error 2
		}
		const std::uint32_t period    = it->remain_period;
		const auto emblem             = static_cast< std::int32_t >( request.emblem );
		const auto background         = static_cast< std::int32_t >( request.background );
		inv_item_t* used = active_same( a, 9080, uid, now );
		std::uint32_t reuse = uid, expire = 0;
		std::int64_t end = 0;
		if ( used && ( emblem != a.name_bg_emblem || background != a.name_bg_background ) )
		{
			// another outline / background: the new item starts, the one in use ends
			end = period_end( now, period );
			it->end_time = end;
			it->is_used  = 1;
			expire = used->uitem_id;
			used_up( expire );
		}
		else if ( used )
		{
			// the same one again: the item in use is extended, the new one is used up
			end = period_end( used->end_time, period );
			used->end_time = end;
			reuse  = used->uitem_id;
			expire = uid;
			used_up( uid );
		}
		else
		{
			end = period_end( now, period );
			it->end_time = end;
			it->is_used  = 1;
		}
		a.name_bg_emblem     = emblem;
		a.name_bg_background = background;
		a.name_bg_end_date   = end;
		response->uitem_id        = reuse;
		response->expire_uitem_id = expire;
		response->end_time        = clock::to_filetime( end );
		CAE_INFO( "Name background: outline {} background {} until {} (uitem {}, used up {})", emblem, background,
			clock::format( end ), reuse, expire );
		break;
	}

	case sub_crosshair_color:
		if ( !activate_period( static_cast< std::int32_t >( request.color_id ) ) )
		{
			return false;
		}
		CAE_INFO( "Crosshair colour {} (uitem {})", request.color_id, response->uitem_id );
		break;

	case sub_user_name:
	{
		// CheckChangeName: 4..CHARACTER_NAME_LENGTH characters, no "GM" prefix
		const std::u16string_view name = bounded_view( request.change_name );
		if ( name.size() < 4 || name.size() > 16 )
		{
			return fail( err_name_invalid_length, "name length" );
		}
		if ( name.size() >= 2 && name[ 0 ] == u'G' && name[ 1 ] == u'M' )
		{
			return fail( err_name_invalid_word, "GM name" );
		}
		used_up( uid );
		a.nickname    = std::u16string{ name };
		this->w_name  = a.nickname;
		this->name    = to_utf8( this->w_name );
		CAE_INFO( "Nickname changed to '{}'", this->name );
		break;
	}

	case sub_user_killdeath:
		// cbp_user_kill_dead_init: the emulated character keeps no kill / death record
		used_up( uid );
		break;

	case sub_base_character:
	case sub_gender:
		// cbp_user_face_change
		used_up( uid );
		a.face     = request.face;
		this->face = request.face;
		CAE_INFO( "Face changed to {}", request.face );
		break;

	case sub_exp_plus: case sub_gp_plus: case sub_exp_gp_plus: case sub_respawn_token: case sub_user_ad_message:
	case sub_extend_item: case sub_party_respawn_token: case sub_single_play_token: case sub_hisec_case_key:
	{
		// cbp_frequency_item_use: the count goes to the active item of the same ItemNo
		if ( it->is_used == 1 )
		{
			return fail( err_db_fail, "already in use" );
		}
		const std::uint32_t count = it->remain_period ? it->remain_period : it->remain_count;
		if ( inv_item_t* used = active_same( a, it->item_no, uid, now ) )
		{
			used->remain_count += count;
			response->uitem_id        = used->uitem_id;
			response->expire_uitem_id = uid;
			response->remain_count    = used->remain_count;
			used_up( uid );
		}
		else
		{
			it->remain_count = count;
			it->is_used      = 1;
			response->uitem_id        = uid;
			response->expire_uitem_id = 0;
			response->remain_count    = count;
		}
		break;
	}

	case sub_infected_mercenary: case sub_stat_viewer: case sub_skill_slot_extender: case sub_gold_package:
	case sub_monthly_pass: case sub_weapon_free_pass: case sub_no_specialist:
	case sub_change_weapon_set: case sub_free_pass_gold:
		if ( !activate_period( std::nullopt ) )
		{
			return false;
		}
		break;

	case sub_extend_special_backpack:
		if ( !activate_period( static_cast< std::int32_t >( request.color_id ) ) )
		{
			return false;
		}
		break;

	case sub_default_weapon_change:
	{
		// ExistOptionItem + cbp_default_weapon_change + CCharacterInventory::SetDefaultWeaponChange
		const std::uint32_t type = g_shop.default_weapon_change( it->item_no, request.change_item_no );
		if ( type == 0 )
		{
			return fail( err_db_fail, "not a default weapon of this change item" );
		}
		inv_item_t* def = nullptr;
		for ( auto& x : a.inventory )
		{
			if ( x.default_weapon_type == type && x.use_type == 1 )
			{
				def = &x;
				break;
			}
		}
		if ( !def )
		{
			return fail( err_db_fail, "no default weapon of that type" );
		}
		const auto old_no = static_cast< std::int32_t >( def->item_no );
		def->item_no = request.change_item_no;
		for ( auto& page : a.equip.items )
		{
			for ( auto& slot : page )
			{
				if ( slot == old_no ) slot = static_cast< std::int32_t >( request.change_item_no );
			}
		}
		response->uitem_id        = def->uitem_id;
		response->expire_uitem_id = uid;
		used_up( uid );
		CAE_INFO( "Default weapon {} -> {} (type {})", old_no, request.change_item_no, type );
		break;
	}

	default:
		// SuperRoomMaster_Kick (passive), NationCodeChange (blocked), ...: InventoryItemUse's default
		return fail( err_not_find_item_uitemid, "function item kind not emulated" );
	}

	this->save_state();
	CAE_INFO( "Function item uitem {} ('{}', sub type {}) used -> uitem {}, used up {}", uid, base->name, sub,
		response->uitem_id, response->expire_uitem_id );
	return this->send( response.get() );
}
