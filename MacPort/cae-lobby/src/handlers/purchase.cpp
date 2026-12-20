//
// Shop purchases (WP-LSHOP, native/PLAN_SINGLEPLAYER.md L10/L11):
//   CL_CHAR_ITEM_PURCHASE           CUserProcess::ItemPurchase (UserProcess.cpp), CheckUserItemBuy /
//                                   CheckItemCount (CharacterInventoryManager.cpp), ItemPurchase_Gp ->
//                                   BuyPrimitiveProduct_Gp / RequestGachaPop + ResponseGachaPop_BuyProduct
//                                   (UserProcess_ProductActivation.cpp), CharacterBuyProduct_ActivateToItems
//                                   -> R_CharacterBuyProduct_ActivateToItems (DBProcess.cpp); NX:
//                                   CheckNxOtherBlockAndUnLock, CheckPermanent (cbp_product_permanent_check),
//                                   ItemPurchase_Cash -> billing -> cbp_character_buy_product (the product
//                                   goes to the inbox) -> SendResponse_Purchase
//   CL_CHAR_ITEM_GIFT               CUserProcess::ItemGift; in single player FindUserInfo never finds a
//                                   receiver (ERD_NOT_FOUND_NICKNAME, plan L21)
//   CL_CHAR_ITEM_GIFT_GP_COMMISSION CDBProcess::R_GiftGPCommission (GpGiftCommissionRate 0.1, Profile.cpp)
//   CL_CHAR_CASH                    HCL_CharCash -> billing balance (CLR_CharCash)
//   CL_SYNC_ITEM                    HCL_SyncItem -> billing inventory list: nothing pending
//
// The wallet (config wallet = unlimited | normal) is an extension: unlimited shows k_unlimited_* and
// never takes anything off; normal keeps CBT_User.Money and the billing balance in the state file.
//
#include "pch.hpp"
#include "client.hpp"
#include "clock.hpp"

namespace {

constexpr std::uint32_t k_null_id = 0xFFFFFFFFu;

// BALANCE_TYPE of the server (the client sends BUY_BALANCE_NX - 1 / BUY_BALANCE_PREPAID - 1 for NX
// products and 0 for GP products, which the server does not look at)
constexpr std::uint32_t k_balance_normal  = 0;
constexpr std::uint32_t k_balance_prepaid = 1;
constexpr std::uint32_t k_max_balance_type = 2;

constexpr float k_gp_gift_commission_rate = 0.1f;   // LobbyServer.INI has none: Profile.cpp default

// ITEM_SUBTYPE_CLAN_NAME / CLAN_MARK / CLAN_SCORE / ClanNameColor (CUserProcess::IsClanMasterOnlyItem)
auto clan_master_only( const cae::detail::product_t& p ) -> bool
{
	const auto d = p.nodes[ 0 ].item->detail_type;
	return d == 1 || d == 2 || d == 3 || d == 9;
}

}

// ---- wallet ------------------------------------------------------------------------------------

auto cae::c_client::gp() const -> std::uint32_t
{
	if ( config().wallet_unlimited || !this->acct )
	{
		return k_unlimited_gp;
	}
	return static_cast< std::uint32_t >( std::clamp< std::int64_t >( this->acct->money, 0, 0x7FFFFFFF ) );
}

auto cae::c_client::nx_balance( std::uint32_t balance_type ) const -> std::uint32_t
{
	if ( config().wallet_unlimited || !this->acct )
	{
		return balance_type == k_balance_prepaid ? k_unlimited_prepaid : k_unlimited_nx;
	}
	const std::int64_t v = balance_type == k_balance_prepaid ? this->acct->prepaid : this->acct->cash;
	return static_cast< std::uint32_t >( std::clamp< std::int64_t >( v, 0, 0x7FFFFFFF ) );
}

auto cae::c_client::spend_gp( std::uint32_t amount ) -> void
{
	if ( !config().wallet_unlimited )
	{
		this->acct->money -= amount;
	}
}

auto cae::c_client::add_gp( std::uint32_t amount ) -> void
{
	if ( !config().wallet_unlimited )
	{
		this->acct->money += amount;
	}
}

auto cae::c_client::spend_nx( std::uint32_t balance_type, std::uint32_t amount ) -> void
{
	if ( !config().wallet_unlimited )
	{
		( balance_type == k_balance_prepaid ? this->acct->prepaid : this->acct->cash ) -= amount;
	}
}

auto cae::c_client::send_cash() -> bool
{
	// CBillProcess balance answer: m_dwBalance = NX (BALANCE_NORMAL), m_dwPrepaid
	auto response = this->make_response< clr_char_cash >();
	response->balance = this->nx_balance( k_balance_normal );
	response->prepaid = this->nx_balance( k_balance_prepaid );
	CAE_DEBUG( "CLR_CharCash NX {} prepaid {} (GP {}, wallet {})", response->balance, response->prepaid, this->gp(),
		config().wallet_unlimited ? "unlimited" : "normal" );
	return this->send( response.get() );
}

auto cae::c_client::save_state() -> void
{
	if ( !g_state.save() )
	{
		CAE_ERROR( "State: saving {} failed", g_state.path() );
	}
}

auto cae::c_client::on_char_cash( const c_protocol& protocol ) -> bool
{
	return this->send_cash();
}

auto cae::c_client::on_sync_item( const c_protocol& protocol ) -> bool
{
	// SendResponse_SyncItem: m_dwProductNum = remaining billing inventory, none here
	return this->send< clr_sync_item >();
}

// ---- CL_CHAR_ITEM_PURCHASE ---------------------------------------------------------------------

auto cae::c_client::on_item_purchase( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_item_purchase >();
	const std::uint32_t product_id   = request.product_id;
	const std::uint32_t balance_type = static_cast< std::uint32_t >( request.balance_type );

	auto fail = [ & ]( std::int32_t code, std::int32_t detail, const char* why ) -> bool
	{
		CAE_WARN( "CL_CHAR_ITEM_PURCHASE product {} refused: {} (reason {:#x})", product_id, why, ( code << 16 ) | detail );
		return this->send_fail< clr_char_item_purchase >( code, detail );
	};

	// g_pLimitedSaleManager->IsSoldOut: the BR data has no limited sale (CBT_ProductInfo_LimitedSale is empty)
	const auto* p = g_shop.product( product_id );
	if ( !p )
	{
		return fail( err_state, erd_no_product_id, "no such product" );
	}
	if ( !p->shop_view )
	{
		return fail( err_state, erd_not_sale_product_id, "not in the shop (ShopView)" );
	}
	if ( p->first_buy && this->acct->used_nx )
	{
		return fail( err_state, erd_not_first_purchase, "first-buy product, NX already used" );
	}
	// CheckClanLevelUnlock: there is no clan in single player
	if ( p->nodes[ 0 ].item->clan_unlock != 0 )
	{
		return fail( err_state, err_clan_not_join, "clan level item" );
	}

	for ( std::uint32_t k = 0; k < p->item_num; ++k )
	{
		const auto& item = *p->nodes[ k ].item;
		std::uint32_t default_index = 0;
		switch ( c_shop::equip_type_by_item_type( item.item_type ) )
		{
		case equip_assult:   default_index = 1; break;
		case equip_subgun:   default_index = 2; break;
		case equip_knife:    default_index = 3; break;
		case equip_bomb:     default_index = 4; break;
		case equip_helmet:   default_index = 5; break;
		case equip_backpack: default_index = 6; break;
		default: break;
		}
		if ( default_index )
		{
			// a product containing the default item (or the default weapon change item for it)
			const std::int64_t d = this->acct->default_item_no( default_index );
			if ( d == -1 || item.item_no == d ||
				( ( default_index == 1 || default_index == 2 ) && d == item.function_info ) )
			{
				return fail( err_state, err_item_buy_fail, "default item" );
			}
		}
		if ( item.item_no >= k_rental_offset )   // _RentSystem
		{
			if ( this->acct->find_item_by_no( item.item_no ) )
			{
				return fail( err_state, erd_rent_already_rent, "already rented" );
			}
			if ( this->acct->find_item_by_no( item.item_no % k_rental_offset ) )
			{
				return fail( err_state, erd_rent_already_have, "the item is owned" );
			}
		}
	}

	if ( ( p->sale_type == sale_type_monthly_pass_gp || p->sale_type == sale_type_monthly_pass_cash ) && !this->has_monthly_pass() )
	{
		return fail( err_state, erd_monthlypass_not_have_item, "monthly pass product without the pass" );
	}

	const auto& node0 = p->nodes[ 0 ];

	//
	// GP
	//
	if ( p->sale_type == sale_type_gp || p->sale_type == sale_type_monthly_pass_gp )
	{
		// CCharacterInventoryManager::CheckUserItemBuy
		if ( !this->check_item_count( *p ) )
		{
			return fail( err_state, err_not_enough_inventory, "inventory full" );
		}
		if ( p->item_num == 1 )
		{
			if ( request.uitem_id[ 0 ] != 0 )
			{
				const inv_item_t* it = this->acct->find_item( request.uitem_id[ 0 ] );
				if ( !it )
				{
					return fail( err_state, err_not_find_item_uitemid, "extension of an unknown item" );
				}
				if ( it->item_no != node0.item_no )
				{
					return fail( err_state, err_incorrect_uitemid_itemid, "extension of another item" );
				}
			}
			if ( node0.consume_type == consume_type_normal )
			{
				const inv_item_t* it = this->acct->find_item_by_no( node0.item_no );
				if ( it && it->remain_period == k_permanent_item_period )
				{
					return fail( err_state, erd_permanent_item_exist, "permanent item owned" );
				}
			}
		}
		if ( node0.item->unlock > static_cast< std::uint32_t >( this->exp ) )
		{
			return fail( err_state, err_not_buy_unlock_item, "rank too low" );
		}
		if ( this->gp() < p->price )
		{
			return fail( err_state, err_not_enough_money, "not enough GP" );
		}

		// ItemPurchase_Gp: dwGpBefore = money - price, + BonusGP, + the GP nodes
		const std::uint32_t gp_before = this->gp() - p->price;
		std::uint32_t       gp_after  = gp_before + p->bonus_gp;
		std::uint32_t       exp_after = 0;
		std::vector< activation_element_t > elements;
		std::optional< gacha_pop_t >        pop;

		if ( p->is_gacha() )
		{
			// RequestGachaPop -> ResponseGachaPop_BuyProduct
			pop = this->gacha_pop( node0.item_no );
			const auto* won = pop->member_item_no != k_null_id ? g_shop.item( pop->member_item_no ) : nullptr;
			if ( !won )
			{
				// EXT: the BR server dropped this (no answer, the client waited); answer a failure
				return fail( err_state, err_item_buy_fail, "empty supply case" );
			}
			this->activate_item( *won, pop->member_consume_type, pop->member_period, &gp_after, &exp_after, elements );
		}
		else
		{
			for ( std::uint32_t k = 0; k < p->item_num; ++k )
			{
				const auto& n = p->nodes[ k ];
				this->activate_item( *n.item, n.consume_type, n.period, &gp_after, &exp_after, elements,
					static_cast< std::int32_t >( request.option[ k ] ) );
			}
		}

		// cbp_character_buy_product__activate_to_items + CCharacterInventoryManager::UserItemBuy
		const auto ids = this->apply_elements( elements, product_id );
		if ( !config().wallet_unlimited )
		{
			this->acct->money += static_cast< std::int64_t >( gp_after ) - static_cast< std::int64_t >( gp_before ) - p->price;
		}
		this->save_state();

		// R_CharacterBuyProduct_ActivateToItems
		auto response = this->make_response< clr_char_item_purchase >();
		response->uitem_id     = ids.empty() ? k_null_id : ids[ 0 ];
		response->item_no      = pop ? static_cast< std::int32_t >( pop->member_item_no ) : -1;
		response->money        = config().wallet_unlimited ? k_unlimited_gp : gp_after;
		response->item_period  = elements.empty() ? 0 : elements[ 0 ].period;
		response->end_time     = clock::to_filetime( elements.empty() ? k_filetime_null : elements[ 0 ].end_after );
		response->consume_type = pop ? pop->member_consume_type : 0;

		CAE_INFO( "Bought ({} GP) product {} '{}' -> uitem {} item {} until {}", p->price, product_id, p->name,
			static_cast< std::int32_t >( response->uitem_id ), elements.empty() ? -1 : static_cast< std::int64_t >( elements[ 0 ].item_no ),
			elements.empty() ? std::string{ "-" } : clock::format( elements[ 0 ].end_after ) );

		return this->send( response.get() );
	}

	//
	// NX (billing)
	//
	if ( p->sale_type == sale_type_cash || p->sale_type == sale_type_monthly_pass_cash )
	{
		if ( balance_type >= k_max_balance_type )
		{
			return fail( err_state, err_item_buy_fail, "bad balance type" );
		}

		// CheckNxOtherBlockAndUnLock (BALANCE_NORMAL only)
		if ( balance_type == k_balance_normal && p->item_num == 1 )
		{
			const std::uint32_t check_type = node0.item->detail_type == item_subtype_hisec_case_key
				? static_cast< std::uint32_t >( itemtype_dummy_type_for_nx_sale_block ) : static_cast< std::uint32_t >( node0.item->item_type );
			if ( !g_shop.nx_sale_allowed( check_type ) )
			{
				return fail( err_state, err_not_sell_item, "item type blocked for NX" );
			}
			if ( !g_shop.nx_unlock_ok( node0.item_no, static_cast< std::uint32_t >( this->exp ) ) )
			{
				return fail( err_state, err_not_buy_unlock_item, "NX unlock rank" );
			}
		}
		if ( clan_master_only( *p ) )
		{
			return fail( err_state, err_clan_not_master, "clan master item" );
		}
		if ( this->nx_balance( balance_type ) < p->price )
		{
			return fail( err_state, erd_not_enough_cash, "not enough NX" );
		}

		// IsPermanentCheckProduct -> cbp_product_permanent_check
		const auto category = c_shop::equip_category( c_shop::equip_type_by_item_type( node0.item->item_type ) );
		if ( p->item_num == 1 && node0.consume_type == consume_type_normal && category != equip_category_option )
		{
			const std::uint32_t permanent_id = g_shop.permanent_id( product_id );
			const std::int64_t  now          = clock::now();
			std::uint32_t count = 0;
			if ( permanent_id != k_null_id )
			{
				for ( const auto& s : this->acct->inbox )
				{
					count += ( s.product_id == permanent_id && ( s.end_date == 0 || s.end_date > now ) ) ? 1 : 0;
				}
			}
			// isnull(enddate, '2500-12-31') >= '2500-12-31'
			const std::int64_t year_2500 = k_filetime_permanent - ( 23LL * 3600 + 59 * 60 + 59 ) * clock::k_ticks_per_second;
			for ( const auto& it : this->acct->inventory )
			{
				count += ( it.use_type == 1 && it.end_time >= year_2500 && it.item_no == node0.item_no ) ? 1 : 0;
			}
			if ( count != 0 )
			{
				return fail( err_state, erd_permanent_item_exist, "permanent item owned" );
			}
		}

		// ItemPurchase_Cash -> billing purchase -> cbp_character_buy_product: CBT_User.usedNX
		// (except the 99999 placeholder price), the product into the inbox (GetInboxElementCount rows)
		this->spend_nx( balance_type, p->price );
		this->acct->used_nx += ( p->price == 99999 ) ? 0 : p->price;
		const std::uint32_t seq = this->add_inbox( product_id, 0, this->acct->nickname, u"", p->inbox_element_count() );

		// CBillProcess::InsertProductToDB: a running OnePlusOne shop event adds its product
		// (cbp____userstore_insert_by_combatarms); the BR events all ended in 2020
		if ( const auto* ev = g_shop.shop_event( product_id, false, clock::now() ) )
		{
			if ( const auto* extra = g_shop.product( ev->event_product_id ) )
			{
				this->add_inbox( extra->product_id, 1, u"COMBATARMS", from_utf8( ev->message ), extra->inbox_element_count() );
			}
		}
		this->save_state();

		CAE_INFO( "Bought ({} NX) product {} '{}' -> inbox {} x{}", p->price, product_id, p->name, seq, p->inbox_element_count() );

		// SendResponse_Purchase: the default CLR_CharItemPurchase
		auto response = this->make_response< clr_char_item_purchase >();
		if ( !this->send( response.get() ) )
		{
			return false;
		}

		// EXT (wallet = unlimited): the client takes the price off its NX display itself
		// (CXMLScreenShop::NXItemBuySuccess); the balance answer puts the unchanged balance back
		return config().wallet_unlimited ? this->send_cash() : true;
	}

	return fail( err_state, err_not_sale_type, "sale type" );
}

// ---- gifts -------------------------------------------------------------------------------------

auto cae::c_client::on_item_gift( const c_protocol& protocol ) -> bool
{
	const auto& request = protocol.as< cl_char_item_gift >();

	auto fail = [ & ]( std::int32_t detail ) -> bool
	{
		CAE_WARN( "CL_CHAR_ITEM_GIFT product {} to '{}': reason {:#x}", request.product_id,
			to_utf8( bounded_view( request.receiver_name ) ), ( err_state << 16 ) | detail );
		return this->send_fail( CLR_CHAR_ITEM_GIFT, err_state, detail );
	};

	const auto* p = g_shop.product( request.product_id );
	if ( !p )
	{
		return fail( erd_no_product_id );
	}
	if ( request.my_inbox_uproduct_id != k_null_id )
	{
		if ( !this->has_monthly_pass() ) return fail( erd_monthlypass_not_have_item );
		if ( !p->inbox_gift ) return fail( erd_monthlypass_cannot_inbox_gift );
	}
	else
	{
		if ( !p->shop_view ) return fail( erd_not_sale_product_id );
		if ( p->first_buy ) return fail( erd_not_firstbuy_product_id );
		if ( p->nodes[ 0 ].item->clan_unlock != 0 ) return fail( err_not_buy_clan_unlock_item );
		if ( ( p->sale_type == sale_type_gp || p->sale_type == sale_type_monthly_pass_gp ) && !p->gift ) return fail( err_item_buy_fail );
		if ( ( p->sale_type == sale_type_cash || p->sale_type == sale_type_monthly_pass_cash ) && this->nx_balance( k_balance_normal ) < p->price )
		{
			return fail( erd_not_enough_cash );
		}
	}

	// GiftBySubType -> cbp_find_user_info: in single player there is no other character
	return fail( erd_not_found_nickname );
}

auto cae::c_client::on_gift_gp_commission( const c_protocol& protocol ) -> bool
{
	auto response = this->make_response< clr_char_item_gift_gp_commission >();
	response->product_id              = protocol.as< cl_char_item_gift_gp_commission >().product_id;
	response->gp_gift_commission_rate = k_gp_gift_commission_rate;
	return this->send( response.get() );
}
