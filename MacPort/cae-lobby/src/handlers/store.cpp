//
// The inbox (CBT_UserStore; WP-LINV L11, the activation part the shop needs):
//   CL_CHAR_STORE           HCL_CharStore -> CharStore -> cbp_user_store -> R_UserStore (pages of
//                           STORE_ITEM_NUM_PER_PAGE, newest first, confirm 0 -> 1)
//   CL_CHAR_STORE_ITEM_USE  HCL_CharStoreItemUse -> CUserProcess::ItemUse -> StoreItemUse:
//                           ActivatePrimitiveProduct, RequestGachaPop (supply cases to the inventory
//                           or to the inbox), RequestGachaPops (double cases); the
//                           cbp_character_activate_product__to_* procedures and R_UserStoreItemUse
//   CL_SELL_INBOX_PRODUCT   HCL_SellInboxProduct -> CUserProcess::SellInboxProduct ->
//                           cbp_____sell_inbox_product
//
#include "pch.hpp"
#include "client.hpp"
#include "clock.hpp"

namespace {

using namespace cae;

constexpr std::uint32_t k_null_id              = 0xFFFFFFFFu;
constexpr std::uint32_t k_store_item_num_per_page = 50;   // STORE_ITEM_NUM_PER_PAGE

// cbp_user_store: isnull(enddate, N'2500-12-31')
constexpr std::int64_t k_inbox_no_end = k_filetime_permanent - ( 23LL * 3600 + 59 * 60 + 59 ) * clock::k_ticks_per_second;

auto copy_str( std::array< char16_t, 17 >& dst, std::u16string_view s ) -> void
{
	dst.fill( 0 );
	std::copy_n( s.begin(), std::min( s.size(), dst.size() - 1 ), dst.begin() );
}

auto copy_str( std::array< char16_t, 67 >& dst, std::u16string_view s ) -> void
{
	dst.fill( 0 );
	std::copy_n( s.begin(), std::min( s.size(), dst.size() - 1 ), dst.begin() );
}

}

// ---- CL_CHAR_STORE -----------------------------------------------------------------------------

auto cae::c_client::on_char_store( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_store >();
	auto& a = *this->acct;

	// CharStore: m_dwRequestPage is the number of elements the client wants
	if ( request.request_page > k_store_item_num_per_page )
	{
		return this->send_fail< clr_char_store >( err_state, err_db_fail );
	}

	const std::int64_t now = clock::now();
	std::vector< inbox_item_t* > valid;
	std::uint32_t max_seq = 0;
	for ( auto& s : a.inbox )
	{
		if ( s.end_date == 0 || s.end_date > now )
		{
			valid.push_back( &s );
			max_seq = std::max( max_seq, s.store_seq );
		}
	}

	auto response = this->make_response< clr_char_store >();
	response->total_store_item_num = static_cast< std::uint32_t >( valid.size() );

	if ( !valid.empty() )
	{
		const std::uint32_t local = request.last_store_item_id != 0 ? request.last_store_item_id : max_seq + 1;
		const std::uint32_t want  = std::min( request.request_page, k_store_item_num_per_page );

		std::sort( valid.begin(), valid.end(), [] ( const inbox_item_t* x, const inbox_item_t* y ) { return x->store_seq > y->store_seq; } );
		bool confirmed = false;
		for ( auto* s : valid )
		{
			if ( response->count >= want || response->count >= response->items.size() )
			{
				break;
			}
			if ( s->store_seq >= local )
			{
				continue;
			}
			auto& out = response->items[ response->count++ ];
			out.inbox_uproduct_id = s->store_seq;
			out.product_id        = s->product_id;
			out.gift_type         = s->gift_type;
			out.confirm           = s->confirm;           // selected before the confirm update
			out.time              = clock::to_filetime( s->recv_date );
			out.end_time          = clock::to_filetime( s->end_date ? s->end_date : k_inbox_no_end );
			out.sender_char_name.fill( 0 );
			out.gift_message.fill( 0 );
			if ( s->gift_type != 0 )      // H_UserStore clears both for the user's own purchases
			{
				copy_str( out.sender_char_name, s->sender );
				copy_str( out.gift_message, s->message );
			}
			if ( s->confirm == 0 )
			{
				s->confirm = 1;
				confirmed  = true;
			}
		}
		if ( confirmed )
		{
			this->save_state();
		}
	}

	CAE_DEBUG( "CL_CHAR_STORE page {} last {} -> {} of {} inbox product(s)", request.request_page, request.last_store_item_id,
		response->count, response->total_store_item_num );
	return this->send( response.get() );
}

// ---- CL_CHAR_STORE_ITEM_USE --------------------------------------------------------------------

auto cae::c_client::on_store_item_use( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_store_item_use >();
	auto& a = *this->acct;

	auto fail = [ & ]( std::int32_t detail, const char* why ) -> bool
	{
		CAE_WARN( "CL_CHAR_STORE_ITEM_USE inbox {} product {} refused: {} (reason {:#x})", request.inbox_uproduct_id,
			request.product_id, why, ( err_state << 16 ) | detail );
		return this->send_fail< clr_char_store_item_use >( err_state, detail );
	};

	// CUserProcess::ItemUse
	const auto* p = g_shop.product( request.product_id );
	if ( !p )
	{
		return fail( err_store_item_db_use_fail, "no such product" );
	}
	if ( !this->check_item_count( *p ) )
	{
		return fail( err_not_enough_inventory, "inventory full" );
	}
	const auto& node0 = p->nodes[ 0 ];
	const auto  d0    = node0.item->detail_type;
	if ( d0 == 1 || d0 == 2 || d0 == 3 || d0 == 9 )   // IsClanMasterOnlyItem
	{
		return fail( err_clan_not_master, "clan master item" );
	}

	// IsHiSecCaseOnlyItem / CCharacterInventory::GetKeyItemInfo: a HiSec case needs a key
	inv_item_t* key = nullptr;
	if ( node0.item->item_type == itemtype_plus && node0.item->function_info != -1 )
	{
		for ( auto& it : a.inventory )
		{
			const auto* info = g_shop.item( it.item_no );
			if ( it.use_type == 1 && it.function_info[ 0 ] == node0.item->function_info && info &&
				info->detail_type == item_subtype_hisec_case_key && it.is_used == 1 && it.remain_count >= 1 )
			{
				key = &it;
				break;
			}
		}
		if ( !key )
		{
			return fail( err_store_item_db_use_fail, "HiSec case without its key" );
		}
	}
	if ( node0.consume_type == consume_type_not_activate || node0.consume_type == consume_type_sale_coupon )
	{
		return fail( err_activate_block_item, "not activatable" );
	}
	if ( node0.item_no == 9033 )   // IsActivateBlockItem: nation code change (EnableNationCodeChange off)
	{
		return fail( err_activate_block_item, "nation code change" );
	}
	if ( static_cast< std::uint32_t >( this->exp ) < p->activation_unlock )
	{
		return fail( err_activate_unlock, "rank too low" );
	}

	// cbp____userstore_delete: the inbox element (2: already used, 3: expired)
	inbox_item_t* box = a.find_inbox( request.inbox_uproduct_id );
	if ( !box )
	{
		return fail( err_store_item_already_used, "inbox element is gone" );
	}
	if ( box->product_id != request.product_id )
	{
		return fail( err_store_item_db_use_fail, "inbox element of another product" );
	}
	if ( box->end_date != 0 && box->end_date <= clock::now() )
	{
		return fail( err_store_item_expire_use, "inbox element expired" );
	}

	const std::uint32_t gp_before = this->gp();
	std::uint32_t gp_after  = gp_before + p->bonus_gp;
	std::uint32_t exp_after = 0;
	std::vector< activation_element_t > elements;
	std::vector< gacha_pop_t >          pops;
	std::vector< std::uint32_t >        new_inbox;     // ActivatePackageProduct: products into the inbox
	bool package = false;

	const std::uint32_t consume00 = node0.consume_type;
	if ( consume00 == consume_type_gachapon_item || consume00 == consume_type_gachapon_product )
	{
		// RequestGachaPop -> ResponseGachaPop_ActivateProduct_toInventory / _toInbox
		const gacha_pop_t pop = this->gacha_pop( node0.item_no );
		if ( pop.member_item_no == k_null_id )
		{
			return fail( err_store_item_db_use_fail, "empty supply case" );   // EXT: the BR server sent nothing
		}
		pops.push_back( pop );
		if ( consume00 == consume_type_gachapon_item )
		{
			const auto* won = g_shop.item( pop.member_item_no );
			if ( !won )
			{
				return fail( err_store_item_db_use_fail, "supply case item unknown" );
			}
			this->activate_item( *won, pop.member_consume_type, pop.member_period, &gp_after, &exp_after, elements );
		}
		else
		{
			if ( !g_shop.product( pop.member_item_no ) )
			{
				return fail( err_store_item_db_use_fail, "supply case product unknown" );
			}
			package = true;
			new_inbox.push_back( pop.member_item_no );
		}
	}
	else if ( consume00 == consume_type_gachapon_double )
	{
		// RequestGachaPops -> ResponseGachaPops
		const auto* dbl = g_shop.double_gacha( node0.item_no );
		if ( !dbl )
		{
			return fail( err_store_item_db_use_fail, "double case unknown" );
		}
		gp_after = gp_before + p->bonus_gp;
		for ( const auto no : dbl->gacha_item_no )
		{
			if ( no == k_null_id )
			{
				break;
			}
			pops.push_back( this->gacha_pop( no ) );
		}
		if ( dbl->consume_type == consume_type_gachapon_product )
		{
			package = true;
			for ( const auto& pop : pops )
			{
				if ( !g_shop.product( pop.member_item_no ) )
				{
					return fail( err_store_item_db_use_fail, "double case product unknown" );
				}
				new_inbox.push_back( pop.member_item_no );
			}
		}
		else if ( dbl->consume_type == consume_type_gachapon_item )
		{
			for ( const auto& pop : pops )
			{
				const auto* won = g_shop.item( pop.member_item_no );
				if ( !won )
				{
					return fail( err_store_item_db_use_fail, "double case item unknown" );
				}
				this->activate_item( *won, pop.member_consume_type, pop.member_period, &gp_after, &exp_after, elements );
			}
		}
		else
		{
			return fail( err_store_item_db_use_fail, "double case consume type" );
		}
	}
	else
	{
		// ActivatePrimitiveProduct
		for ( std::uint32_t k = 0; k < p->item_num; ++k )
		{
			const auto& n = p->nodes[ k ];
			this->activate_item( *n.item, n.consume_type, n.period, &gp_after, &exp_after, elements,
				static_cast< std::int32_t >( request.option[ k ] ) );
		}
		// CDBProcess::ActivatePrimitiveProduct: nothing to give (no item, no GP, no EXP) fails
		if ( elements.empty() && gp_after <= gp_before && exp_after == 0 )
		{
			return fail( err_store_item_db_use_fail, "empty product" );
		}
	}

	//
	// the activation procedure: the inbox element is used, the inventory / inbox rows written
	//
	const std::uint32_t key_id = key ? key->uitem_id : 0;
	a.remove_inbox( box->store_seq );
	const auto ids = this->apply_elements( elements, request.product_id );
	if ( package )
	{
		const auto* gacha = g_shop.product( request.product_id );
		for ( std::size_t k = 0; k < new_inbox.size(); ++k )
		{
			const auto* won = g_shop.product( new_inbox[ k ] );
			// ResponseGachaPop_ActivateProduct_toInbox (__BR): L"%s da %s", "... %d/%d" for double cases
			std::string msg = won->name + " da " + gacha->name;
			if ( consume00 == consume_type_gachapon_double )
			{
				msg += std::format( " {}/{}", k + 1, new_inbox.size() );
			}
			this->add_inbox( new_inbox[ k ], 1, u"COMBATARMS", from_utf8( msg ), 1 );
		}
	}
	std::uint32_t hisec_key_uitem = 0;
	// apply_elements can grow the inventory vector: reacquire the key by stable ID.
	key = key_id ? a.find_item(key_id) : nullptr;
	if ( key )
	{
		hisec_key_uitem = key_id;
		if ( key->remain_count > 0 && --key->remain_count == 0 )    // SetCountMinusHiSecKey
		{
			key->use_type = 0;
			a.remove_item( hisec_key_uitem );
		}
	}

	// R_UserStoreItemUse: AddGP( BonusGP + the GP of the cases )
	std::uint32_t gp_from_gacha = 0;
	for ( const auto& pop : pops )
	{
		gp_from_gacha += pop.member_consume_type == consume_type_gp ? pop.member_period : 0;
	}
	this->add_gp( gp_after - gp_before );
	this->save_state();

	auto response = this->make_response< clr_char_store_item_use >();
	response->item_num = p->item_num;
	for ( std::size_t k = 0; k < response->uitem_id.size(); ++k )
	{
		response->uitem_id[ k ] = k < ids.size() ? ids[ k ] : 0;
		response->end_time[ k ] = clock::to_filetime( k < elements.size() ? elements[ k ].end_after : k_filetime_null );
	}
	response->hisec_key_uitem_id    = hisec_key_uitem;
	response->items_from_gacha_size = static_cast< std::uint32_t >( std::min< std::size_t >( pops.size(), response->items_from_gacha.size() ) );
	for ( std::size_t k = 0; k < response->items_from_gacha_size; ++k )
	{
		const auto& pop = pops[ k ];
		auto& out = response->items_from_gacha[ k ];
		if ( package )
		{
			// R_CharacterActivateProduct_ToProduct(s): the won product's first item
			const auto* won = g_shop.product( pop.member_item_no );
			out.item_no      = won->item_no00();
			out.consume_type = won->consume_type00();
			out.period       = won->period00();
		}
		else
		{
			out.item_no      = pop.member_item_no;
			out.consume_type = pop.member_consume_type;
			out.period       = pop.member_period;
		}
		out.gp  = pop.member_consume_type == consume_type_gp ? pop.member_period : 0;
		out.exp = 0;
	}
	response->total_gp = gp_from_gacha > 0 ? this->gp() : 0;
	response->gain_exp = exp_after;

	CAE_INFO( "Activated inbox {} product {} '{}' -> {} item(s){}{}", request.inbox_uproduct_id, request.product_id, p->name,
		ids.size(), pops.empty() ? "" : std::format( ", {} supply pop(s)", pops.size() ),
		new_inbox.empty() ? "" : std::format( ", {} product(s) into the inbox", new_inbox.size() ) );

	if ( !this->send( response.get() ) )
	{
		return false;
	}

	// SendResponse_GiftEvent for supply cases that fill the inbox
	if ( consume00 == consume_type_gachapon_product || consume00 == consume_type_gachapon_double )
	{
		auto notice = this->make_response< lc_item_gift_notice >();
		return this->send( notice.get() );
	}
	return true;
}

// ---- CL_SELL_INBOX_PRODUCT ---------------------------------------------------------------------

auto cae::c_client::on_sell_inbox_product( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_sell_inbox_product >();
	auto& a = *this->acct;

	auto fail = [ & ]( const char* why ) -> bool
	{
		CAE_WARN( "CL_SELL_INBOX_PRODUCT inbox {} product {} sell {} refused: {}", request.inbox_uproduct_id, request.product_id,
			request.sell_gp, why );
		return this->send_fail< clr_sell_inbox_product >( err_state, err_db_fail );
	};

	const auto* p = g_shop.product( request.product_id );
	if ( !p || p->item_num > 1 )
	{
		return fail( "not a single item product" );
	}
	if ( request.sell_gp )
	{
		const auto& n = p->nodes[ 0 ];
		const std::uint32_t server = g_shop.sell_back_price( n.item_no ) * std::min( n.period, k_max_sell_period );
		if ( request.sell_gp != server )
		{
			return fail( "sell price mismatch" );
		}
	}
	inbox_item_t* box = a.find_inbox( request.inbox_uproduct_id );
	if ( !box || box->product_id != request.product_id )
	{
		return fail( "no such inbox element" );
	}

	// cbp_____sell_inbox_product: the inbox element is used up, Money += sell GP
	a.remove_inbox( request.inbox_uproduct_id );
	this->add_gp( request.sell_gp );
	this->save_state();

	auto response = this->make_response< clr_sell_inbox_product >();
	response->inbox_uproduct_id = request.inbox_uproduct_id;
	response->product_id        = request.product_id;
	response->sell_gp           = request.sell_gp;
	return this->send( response.get() );
}
