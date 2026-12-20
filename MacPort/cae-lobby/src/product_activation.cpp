//
// Product activation (WP-LINV contract product_grant / product_activate, native/PLAN_SINGLEPLAYER.md
// 4.2): what a bought or inbox product becomes in the inventory.
//
//   CUserProcess::ActivateItem          (UserProcess_ProductActivation.cpp)
//   DB_ActivateProduct_InventoryElement::setExpiration (shared files/protocol/DBStructure_ProductActivation.cpp)
//   cbp_character_activate_product__to_item(s) + CCharacterInventory::AddItem(ByItemNo)
//   CLobbyProcess::_GachaPop            (BroadcastServer LobbyProcess.cpp, _NEW_GACHA_INDEX as BR builds it)
//   cbp____userstore_insert__out_id     (inbox rows)
//   CCharacterInventoryManager::CheckItemCount (DISPLAY_ITEM_COUNT)
//
#include "pch.hpp"
#include "client.hpp"
#include "clock.hpp"

namespace {

constexpr std::uint32_t k_null_id = 0xFFFFFFFFu;

// DB_ActivateProduct_InventoryElement::setExpiration
auto set_expiration( cae::activation_element_t& e, std::int64_t end_before, std::uint32_t count_before,
	std::uint32_t consume_type, std::int32_t item_type, std::uint32_t period ) -> void
{
	using namespace cae;

	std::int64_t  end_after   = k_filetime_null;
	std::uint32_t count_after = 0;

	if ( consume_type == consume_type_frequency )
	{
		end_after   = k_filetime_permanent;
		count_after = count_before + period;
	}
	else
	{
		if ( period >= 999 || item_type == itemtype_disposable )
		{
			end_after = k_filetime_permanent;
		}
		else
		{
			std::int64_t unit = clock::k_ticks_per_day;
			if ( consume_type == consume_type_hour ) unit = clock::k_ticks_per_hour;
			else if ( consume_type == consume_type_minute ) unit = clock::k_ticks_per_minute;
			end_after = end_before + static_cast< std::int64_t >( period ) * unit;
		}
		count_after = count_before;
	}

	e.end_before   = end_before;
	e.end_after    = end_after;
	e.count_before = count_before;
	e.count_after  = count_after;
	e.period       = period;
	e.consume_type = consume_type;
}

}

auto cae::c_client::activate_item( const detail::item_info_t& item, std::uint32_t consume_type, std::uint32_t period,
	std::uint32_t* gp, std::uint32_t* exp, std::vector< activation_element_t >& out, std::int32_t option ) -> void
{
	if ( consume_type == consume_type_gp )
	{
		*gp += period;
		return;
	}
	if ( consume_type == consume_type_exp )      // _renew_SinglePlay
	{
		*exp += period;
		return;
	}

	const inv_item_t* existing = c_shop::is_accumulatable( consume_type, item.item_type, item.detail_type )
		? this->acct->find_item_by_no( item.item_no ) : nullptr;

	activation_element_t e;
	e.item_no       = item.item_no;
	e.function_info = option;
	if ( existing )    // update
	{
		e.uitem_id = existing->uitem_id;
		set_expiration( e, existing->end_time, existing->remain_count, consume_type, item.item_type, period );
	}
	else               // insert
	{
		e.is_used    = item.detail_type == 0 ? 1 : 0;
		e.slot_state = item.slot_state;
		set_expiration( e, clock::now(), 0, consume_type, item.item_type, period );
	}
	out.push_back( e );
}

auto cae::c_client::apply_elements( const std::vector< activation_element_t >& elements, std::uint32_t product_id ) -> std::vector< std::uint32_t >
{
	std::vector< std::uint32_t > ids;
	const std::int64_t now = clock::now();

	for ( const auto& e : elements )
	{
		const auto* info     = g_shop.item( e.item_no );
		const bool  cosmetic = info && c_shop::equip_category( c_shop::equip_type_by_item_type( info->item_type ) ) == equip_category_cosmetic;

		if ( e.uitem_id != k_null_id )
		{
			// cbp____userinventory_update__expiration / CCharacterInventory::AddItemByItemNo (extend)
			if ( inv_item_t* it = this->acct->find_item( e.uitem_id ) )
			{
				it->end_time      = e.end_after;
				it->remain_count  = e.count_after;
				it->remain_period = e.period;
				it->product_id    = product_id;
				if ( cosmetic )
				{
					it->function_info[ 0 ] = e.function_info;
				}
				ids.push_back( it->uitem_id );
				continue;
			}
		}

		// cbp____userinventory_insert / CItem::CreateItem
		inv_item_t it;
		it.uitem_id         = g_state.next_uitem_id();
		it.item_no          = e.item_no;
		it.is_used          = e.is_used;
		it.start_time       = now;
		it.end_time         = e.end_after;
		it.remain_count     = e.count_after;
		it.remain_period    = e.period;
		it.slot_state       = e.slot_state;
		it.product_id       = product_id;
		it.function_info[ 0 ] = cosmetic ? e.function_info : ( info ? info->function_info : -1 );
		it.function_info[ 1 ] = -1;
		this->acct->inventory.push_back( it );
		ids.push_back( it.uitem_id );
	}
	return ids;
}

auto cae::c_client::gacha_pop( std::uint32_t gacha_item_no ) -> gacha_pop_t
{
	gacha_pop_t pop;

	const std::uint32_t count = std::max< std::uint32_t >( g_shop.shuffled_count(), 1 );

	// CGachaTurn::getTurn: a class without a turn starts at rand() % MAX_SHUFFLEDINDEX
	std::int64_t stored = g_state.gacha_turn( gacha_item_no );
	const std::uint32_t turn = stored >= 0 ? static_cast< std::uint32_t >( stored ) : random_uint32::get( 0, k_max_shuffled_index - 1 );

	const std::uint32_t target = g_shop.shuffled_index( turn );
	if ( const auto* c = g_shop.gacha_content( gacha_item_no, target ) )
	{
		pop.member_item_no      = c->contents;
		pop.member_consume_type = c->consume_type;
		pop.member_period       = c->period;
		pop.member_broadcast    = c->broadcast;
	}

	// _NEW_GACHA_INDEX: the next turn; at the end of a group of MAX_SHUFFLEDINDEX a random group
	std::uint32_t next = ( turn + 1 ) % count;
	if ( next % k_max_shuffled_index == 0 )
	{
		next = ( random_uint32::get( 0, count - 1 ) / k_max_shuffled_index ) * k_max_shuffled_index;
	}
	g_state.set_gacha_turn( gacha_item_no, next );

	CAE_DEBUG( "GachaPop {}: turn {} -> index {} -> {} (consume {}, period {})", gacha_item_no, turn, target,
		static_cast< std::int32_t >( pop.member_item_no ), pop.member_consume_type, pop.member_period );
	return pop;
}

auto cae::c_client::add_inbox( std::uint32_t product_id, std::uint32_t gift_type, std::u16string_view sender,
	std::u16string_view message, std::uint32_t count ) -> std::uint32_t
{
	// cbp____userstore_insert__out_id: @count rows, ConfirmType 1 for an own purchase (gift type 0)
	std::uint32_t last = k_null_id;
	const std::int64_t now = clock::now();
	for ( std::uint32_t k = 0; k < count; ++k )
	{
		inbox_item_t s;
		s.store_seq  = g_state.next_store_seq();
		s.product_id = product_id;
		s.gift_type  = gift_type;
		s.confirm    = gift_type == 0 ? 1 : 0;
		s.sender     = std::u16string{ sender };
		s.message    = std::u16string{ message };
		s.recv_date  = now;
		s.end_date   = 0;
		this->acct->inbox.push_back( s );
		last = s.store_seq;
	}
	return last;
}

auto cae::c_client::inventory_count() const -> std::uint32_t
{
	std::uint32_t n = 0;
	for ( const auto& it : this->acct->inventory )
	{
		n += it.use_type == 1 ? 1 : 0;
	}
	return n;
}

auto cae::c_client::check_item_count( const detail::product_t& product ) const -> bool
{
	// EXT: inventory = unlimited lifts MAX_ITEM_NUM_PER_CHAR
	if ( config().inventory_unlimited )
	{
		return true;
	}

	// CCharacterInventoryManager::CheckItemCount (DISPLAY_ITEM_COUNT): a full inventory only takes
	// products whose items are all owned already (an extension)
	if ( this->inventory_count() + product.item_num > k_max_item_num_per_char )
	{
		for ( std::uint32_t k = 0; k < product.item_num; ++k )
		{
			if ( !this->acct->find_item_by_no( product.nodes[ k ].item_no ) )
			{
				return false;
			}
		}
	}
	return true;
}

auto cae::c_client::has_monthly_pass() const -> bool
{
	// MonthlyPass::update: PASSIVE_EQUIP_MonthlyPass while an item of ITEM_SUBTYPE_MonthlyPass is in
	// the inventory
	const std::int64_t now = clock::now();
	for ( const auto& it : this->acct->inventory )
	{
		if ( it.use_type != 1 || it.end_time <= now )
		{
			continue;
		}
		if ( const auto* info = g_shop.item( it.item_no ); info && info->detail_type == item_subtype_monthly_pass )
		{
			return true;
		}
	}
	return false;
}
