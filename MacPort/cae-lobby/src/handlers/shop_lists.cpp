//
// The shop lists the client keeps by version (WP-LSHOP, native/PLAN_SINGLEPLAYER.md L10):
// CUserProcess::ShopView / GiftType / HotItems / NewItems / SaleItems / SellBackPrice /
// ProductPrice / SaleBlock / SaleUnlock / FirstBuyProduct (LobbyServer UserProcess.cpp) with the
// packets of MakePacket_* (UserProcess.cpp, ProductManager.cpp, FirstBuy.cpp).
//
// Each list has a server version (CBT_TableVersion). The server remembers the newest version it
// answered for this user (pUser->m_dw*No); a client that already has it gets the "empty" packet
// (version, count 0), otherwise the whole list.
//
#include "pch.hpp"
#include "client.hpp"
#include "clock.hpp"

namespace {

// CUserProcess::ShopView & co: true when the full list has to be sent
auto needs_list( std::uint32_t client_no, std::uint32_t server_no, std::uint32_t& user_no ) -> bool
{
	if ( user_no < server_no )
	{
		user_no = server_no;
	}
	if ( client_no >= user_no )
	{
		user_no = client_no;
		return false;
	}
	return true;
}

template< typename T, typename A >
auto fill_ids( T& response, A& array, const std::vector< std::uint32_t >& ids ) -> void
{
	const std::size_t n = std::min( ids.size(), array.size() );
	std::copy_n( ids.begin(), n, array.begin() );
	response.count = static_cast< std::uint32_t >( n );
}

}

auto cae::c_client::on_shop_view( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_shop_view >();
	const auto  server_no = g_shop.version( "CBT_ProductInfo_ShopView" );
	auto        response  = this->make_response< clr_shop_view >();

	response->current_shop_view_no = server_no;
	if ( needs_list( request.current_shop_view_no, server_no, this->versions.shop_view ) )
	{
		fill_ids( *response, response->shop_view_product_id, g_shop.shop_view_ids() );
	}

	CAE_DEBUG( "CL_SHOPVIEW client {} -> version {}, {} products", request.current_shop_view_no, server_no, response->count );
	return this->send( response.get() );
}

auto cae::c_client::on_gift_type( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_gift_type >();
	const auto  server_no = g_shop.version( "CBT_ProductInfo_Gift" );
	auto        response  = this->make_response< clr_gift_type >();

	response->current_gift_type_no = server_no;
	if ( needs_list( request.current_gift_type_no, server_no, this->versions.gift_type ) )
	{
		fill_ids( *response, response->gift_type_product_id, g_shop.gift_ids() );
	}
	return this->send( response.get() );
}

auto cae::c_client::on_hot_items( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_hot_items >();
	const auto  server_no = g_shop.version( "CBT_ProductInfo_HotTag" );
	auto        response  = this->make_response< clr_hot_items >();

	response->current_hot_items_no = server_no;
	if ( needs_list( request.current_hot_items_no, server_no, this->versions.hot_items ) )
	{
		fill_ids( *response, response->hot_items_product_id, g_shop.hot_ids() );
	}
	return this->send( response.get() );
}

auto cae::c_client::on_new_items( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_new_items >();
	const auto  server_no = g_shop.version( "CBT_ProductInfo_NewTag" );
	auto        response  = this->make_response< clr_new_items >();

	response->current_new_items_no = server_no;
	if ( needs_list( request.current_new_items_no, server_no, this->versions.new_items ) )
	{
		fill_ids( *response, response->new_items_product_id, g_shop.new_ids() );
	}
	return this->send( response.get() );
}

auto cae::c_client::on_sale_items( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_sale_items >();
	const auto  server_no = g_shop.version( "CBT_ProductInfo_SaleTag" );
	auto        response  = this->make_response< clr_sale_items >();

	response->current_sale_items_no = server_no;
	if ( needs_list( request.current_sale_items_no, server_no, this->versions.sale_items ) )
	{
		fill_ids( *response, response->sale_items_product_id, g_shop.sale_ids() );
	}
	return this->send( response.get() );
}

auto cae::c_client::on_sell_back_price( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_sell_back_price >();
	const auto  server_no = g_shop.version( "CBT_ItemInfo_SellBackPrice" );
	auto        response  = this->make_response< clr_sell_back_price >();

	response->current_sell_back_price_no = server_no;
	if ( needs_list( request.current_sell_back_price_no, server_no, this->versions.sell_back_price ) )
	{
		// MakePacket_SellBackPrice: (WORD) item no, every price of CItemBase's map (item no order)
		const auto& list = g_shop.sell_back_list();
		const std::size_t n = std::min( list.size(), response->sell_back_price.size() );
		for ( std::size_t k = 0; k < n; ++k )
		{
			response->sell_back_price[ k ] = { static_cast< std::uint16_t >( list[ k ].item_no ), list[ k ].price };
		}
		response->count = static_cast< std::uint32_t >( n );
	}
	return this->send( response.get() );
}

auto cae::c_client::on_product_price( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_product_price >();
	const auto  server_no = g_shop.version( "CBT_ProductInfo_Price" );
	auto        response  = this->make_response< clr_product_price >();

	response->current_product_price_no = server_no;
	if ( needs_list( request.current_product_price_no, server_no, this->versions.product_price ) )
	{
		// CProductManager::GetProductPricePacket: one price set (the BR data has one version), the
		// whole CBT_ProductInfo_Price list
		const auto& list = g_shop.prices();
		const std::size_t n = std::min( list.size(), response->product_price.size() );
		for ( std::size_t k = 0; k < n; ++k )
		{
			response->product_price[ k ] = { list[ k ].product_id, list[ k ].price, list[ k ].base_price };
		}
		response->count = static_cast< std::uint32_t >( n );
	}
	return this->send( response.get() );
}

auto cae::c_client::on_sale_block( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_sale_block >();
	const auto  server_no = g_shop.version( "CBT_NXSale_Block" );
	auto        response  = this->make_response< clr_sale_block >();

	response->current_sale_block_no = server_no;
	if ( needs_list( request.current_sale_block_no, server_no, this->versions.sale_block ) )
	{
		fill_ids( *response, response->blocked_item_category_id, g_shop.sale_block_list() );
	}
	return this->send( response.get() );
}

auto cae::c_client::on_sale_unlock( const c_protocol& protocol ) -> bool
{
	const auto& request   = protocol.as< cl_sale_unlock >();
	const auto  server_no = g_shop.version( "CBT_NXSale_Unlock" );
	auto        response  = this->make_response< clr_sale_unlock >();

	response->current_sale_unlock_no = server_no;
	if ( needs_list( request.current_sale_unlock_no, server_no, this->versions.sale_unlock ) )
	{
		const auto& list = g_shop.sale_unlock_list();
		const std::size_t n = std::min( list.size(), response->sale_unlock.size() );
		for ( std::size_t k = 0; k < n; ++k )
		{
			response->sale_unlock[ k ] = { list[ k ].item_no, list[ k ].exp };
		}
		response->count = static_cast< std::uint32_t >( n );
	}
	return this->send( response.get() );
}

auto cae::c_client::on_limited_sale_data( const c_protocol& protocol ) -> bool
{
	// CLimitedSaleManager: CBT_ProductInfo_LimitedSale has no rows in BR
	auto response = this->make_response< clr_limited_sale_data >();
	response->count = 0;
	return this->send( response.get() );
}

auto cae::c_client::on_limited_sale_view( const c_protocol& protocol ) -> bool
{
	// CLimitedSaleManager::GetCount: 0 for a product without a limited sale
	auto response = this->make_response< clr_limited_sale_view >();
	response->product_id = protocol.as< cl_limited_sale_view >().product_id;
	response->count      = 0;
	return this->send( response.get() );
}

auto cae::c_client::on_one_plus_one_info( const c_protocol& protocol ) -> bool
{
	// CShopEventLoader::MakePacket: every event row, its version (the BR events all ended by 2020)
	auto response = this->make_response< clr_one_plus_one_info >();
	response->server_version = g_shop.version( "CBT_ProductInfo_ShopEvent" );
	const auto& events = g_shop.shop_events();
	const std::size_t n = std::min( events.size(), response->info.size() );
	for ( std::size_t k = 0; k < n; ++k )
	{
		const auto& e = events[ k ];
		response->info[ k ] = { e.type, e.product_id, clock::to_filetime( e.start ), clock::to_filetime( e.end ), e.event_product_id };
	}
	response->count = static_cast< std::uint32_t >( n );
	return this->send( response.get() );
}

auto cae::c_client::on_first_buy_product( const c_protocol& protocol ) -> bool
{
	// FirstBuy::getUpdatePacket: the list when the client's version is older, else the version only
	const auto& request   = protocol.as< cl_first_buy_product >();
	const auto  server_no = g_shop.version( "CBT_ProductInfo_FirstBuy" );
	auto        response  = this->make_response< clr_first_buy_product >();

	response->server_version_no = server_no;
	if ( request.client_version_no < server_no )
	{
		fill_ids( *response, response->products, g_shop.first_buy_ids() );
	}
	return this->send( response.get() );
}
