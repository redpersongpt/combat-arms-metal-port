#include "pch.hpp"
#include "shop.hpp"
#include "master.hpp"
#include "clock.hpp"

#include <filesystem>
#include <set>
#include <tuple>

using namespace cae::detail;

namespace {

constexpr std::uint32_t k_null_id = 0xFFFFFFFFu;   // NullId

auto sorted_unique( std::vector< std::uint32_t > v ) -> std::vector< std::uint32_t >
{
	std::sort( v.begin(), v.end() );
	v.erase( std::unique( v.begin(), v.end() ), v.end() );
	return v;
}

// ProductID column of a list table whose flag column is 1 (cbp_productinfo_*_load: where X = 1,
// order by ProductID)
auto flagged_ids( const cae::master::table& t, std::string_view flag ) -> std::vector< std::uint32_t >
{
	std::vector< std::uint32_t > out;
	const auto cid = t.col( "ProductID" );
	const int  cf  = flag.empty() ? -1 : static_cast< int >( t.col( flag ) );
	for ( std::size_t r = 0; r < t.rows(); ++r )
	{
		if ( cf >= 0 && t.i( r, static_cast< std::size_t >( cf ) ) != 1 )
		{
			continue;
		}
		out.push_back( t.u32( r, cid ) );
	}
	return sorted_unique( std::move( out ) );
}

}

auto cae::c_shop::init( const std::string& data_dir, bool all_items_in_shop ) -> void
{
	const std::string dir = data_dir + "/master";

	std::vector< master::table > tables;
	auto load = [ & ]( std::string_view name ) -> const master::table&
	{
		tables.push_back( master::load( dir, name ) );
		return tables.back();
	};
	tables.reserve( 32 );

	//
	// CBT_TableVersion
	//
	{
		const auto& t = load( "CBT_TableVersion" );
		const auto cn = t.col( "TableName" ), cv = t.col( "VersionNo" );
		for ( std::size_t r = 0; r < t.rows(); ++r )
		{
			this->versions_[ t.s( r, cn ) ] = t.u32( r, cv );
		}
	}

	//
	// items: cbp_iteminfo_load (CBT_ItemInfo LEFT JOIN CBT__ItemInfo_OpenSlot, isnull(...TypeSlot, -2))
	//
	{
		const auto& t = load( "CBT_ItemInfo" );
		const auto c_no = t.col( "ItemNo" ), c_name = t.col( "Name" ), c_type = t.col( "ItemType" ),
			c_detail = t.col( "Detailtype" ), c_fn = t.col( "Functioninfo" ), c_opt = t.col( "OptionType" ),
			c_slot = t.col( "SlotNum" ), c_gp = t.col( "GPUnlock" ), c_nx = t.col( "NXUnlock" ),
			c_clan = t.col( "ClanUnlock" ), c_grade = t.col( "ItemGrade" );
		this->items_.reserve( t.rows() );
		for ( std::size_t r = 0; r < t.rows(); ++r )
		{
			item_info_t it;
			it.item_no       = t.u32( r, c_no );
			it.name          = t.s( r, c_name );
			it.item_type     = static_cast< std::int32_t >( t.i( r, c_type, -1 ) );
			it.detail_type   = t.u32( r, c_detail, 0 );       // isnull(detailtype, 0)
			it.function_info = static_cast< std::int32_t >( t.i( r, c_fn, -1 ) );
			it.option_type   = static_cast< std::int32_t >( t.i( r, c_opt, -1 ) );
			it.slot_num      = t.u32( r, c_slot );
			it.unlock        = t.u32( r, c_gp );
			it.nx_unlock     = t.u32( r, c_nx );
			it.clan_unlock   = t.u32( r, c_clan );
			it.item_grade    = t.u32( r, c_grade );
			this->items_.emplace( it.item_no, std::move( it ) );
		}

		// CItemBase::GetSlotInfo: a row with Use = 1, else ITEM_SLOT_STATE_NOTHING (-2) x 3
		const auto& s = load( "CBT__ItemInfo_Openslot" );
		const auto s_no = s.col( "ItemNo" ), s_p = s.col( "P_TypeSlot" ), s_b = s.col( "B_TypeSlot" ), s_t = s.col( "T_TypeSlot" ),
			s_use = s.col( "Use" );
		for ( std::size_t r = 0; r < s.rows(); ++r )
		{
			if ( s.i( r, s_use ) == 0 )
			{
				continue;
			}
			if ( auto it = this->items_.find( s.u32( r, s_no ) ); it != this->items_.end() )
			{
				it->second.slot_state = {
					static_cast< std::int32_t >( s.i( r, s_p, -2 ) ),
					static_cast< std::int32_t >( s.i( r, s_b, -2 ) ),
					static_cast< std::int32_t >( s.i( r, s_t, -2 ) ) };
			}
		}
	}

	//
	// products: cbp_productinfo_load + CProductManager::RegisterDBProduct / Verify_RegisterDBProduct
	//
	std::size_t rejected = 0;
	// one CBT_ProductInfo-shaped table into products_ (synthetic: the all-items products of
	// data/extra, whose ids lie outside the _RentSystem range on purpose)
	auto register_products = [ & ]( const master::table& t, bool synthetic ) -> std::size_t
	{
		const auto c_id = t.col( "ProductID" ), c_name = t.col( "ProductName" ), c_sale = t.col( "SaleType" ),
			c_price = t.col( "Price" ), c_sprice = t.col( "SalePrice" ), c_bonus = t.col( "BonusGP" ),
			c_num = t.col( "ItemNum" ), c_unlock = t.col( "ActivationUnlock" ), c_gift = t.col( "InboxGift" );
		const int c_view = synthetic ? t.find_col( "ShopView" ) : -1;
		std::array< std::size_t, k_max_product_item_node > c_item{}, c_cons{}, c_per{};
		for ( std::uint32_t k = 0; k < k_max_product_item_node; ++k )
		{
			char n1[ 16 ], n2[ 20 ], n3[ 16 ];
			std::snprintf( n1, sizeof( n1 ), "ItemNo%02u", k );
			std::snprintf( n2, sizeof( n2 ), "ConsumeType%02u", k );
			std::snprintf( n3, sizeof( n3 ), "Period%02u", k );
			c_item[ k ] = t.col( n1 );
			c_cons[ k ] = t.col( n2 );
			c_per[ k ]  = t.col( n3 );
		}
		std::size_t added = 0;
		this->products_.reserve( this->products_.size() + t.rows() );
		for ( std::size_t r = 0; r < t.rows(); ++r )
		{
			product_t p;
			p.product_id = t.u32( r, c_id );
			p.item_num   = t.u32( r, c_num );

			// _RentSystem: (ProductID % RENTAL_PRODUCTID_OFFSET) < MAX_PRODUCT_NUM / 2
			const bool id_ok = synthetic ? is_synthetic_product_id( p.product_id ) && !this->products_.contains( p.product_id )
			                             : ( p.product_id % k_rental_offset ) < k_max_product_num / 2;
			if ( !id_ok || p.item_num == 0 || p.item_num > k_max_product_item_node )
			{
				++rejected;
				continue;
			}

			bool ok = true;
			for ( std::uint32_t k = 0; k < p.item_num; ++k )
			{
				auto& node = p.nodes[ k ];
				node.item_no      = t.u32( r, c_item[ k ], k_null_id );    // ISNULL(ItemNo0x, -1)
				node.consume_type = t.u32( r, c_cons[ k ], 0 );
				node.period       = t.u32( r, c_per[ k ], 0 );
				node.item         = this->item( node.item_no );
				ok = ok && node.item != nullptr;
			}
			if ( !ok )
			{
				++rejected;
				continue;
			}

			p.name              = t.s( r, c_name );
			p.sale_type         = t.u32( r, c_sale );
			p.price             = t.u32( r, c_price );        // m_dwPrice     = Price
			p.base_price        = t.u32( r, c_sprice );       // m_dwBasePrice = SalePrice
			p.bonus_gp          = t.u32( r, c_bonus );
			p.activation_unlock = t.u32( r, c_unlock, 0 );    // ISNULL(ActivationUnlock, 0)
			p.inbox_gift        = t.i( r, c_gift, 0 ) != 0;
			p.synthetic         = synthetic;
			p.all_items_shop    = synthetic && c_view >= 0 && t.i( r, static_cast< std::size_t >( c_view ), 0 ) == 1;
			this->products_.emplace( p.product_id, std::move( p ) );
			++added;
		}
		return added;
	};
	register_products( load( "CBT_ProductInfo" ), false );

	// Extended shop products; the only supply-case contents of data/extra are those
	// MacPort/tools/all_items/recover_gacha.py took from the March 2024 BR backups (below).
	const std::string extra_dir = data_dir + "/extra";
	const bool have_extra = std::filesystem::exists( extra_dir + "/CAE_AllItems_ProductInfo.json" );
	if ( have_extra )
	{
		this->synthetic_count_ = register_products( master::load( extra_dir, "CAE_AllItems_ProductInfo" ), true );
	}

	//
	// shop lists (version + list, as the loaders of DBManagedData.cpp fill them)
	//
	this->shop_view_ids_ = flagged_ids( load( "CBT_ProductInfo_ShopView" ), "ShopView" );
	this->gift_ids_      = flagged_ids( load( "CBT_ProductInfo_Gift" ), "Gift" );
	this->hot_ids_       = flagged_ids( load( "CBT_ProductInfo_HotTag" ), "HotTag" );
	this->new_ids_       = flagged_ids( load( "CBT_ProductInfo_NewTag" ), "NewTag" );
	this->sale_ids_      = flagged_ids( load( "CBT_ProductInfo_SaleTag" ), "SaleTag" );
	this->first_buy_ids_ = flagged_ids( load( "CBT_ProductInfo_FirstBuy" ), {} );
	if ( this->hot_ids_.size() > k_max_hot_item_num ) this->hot_ids_.resize( k_max_hot_item_num );     // select top 500
	if ( this->new_ids_.size() > k_max_new_item_num ) this->new_ids_.resize( k_max_new_item_num );
	if ( this->sale_ids_.size() > k_max_hot_item_num ) this->sale_ids_.resize( k_max_hot_item_num );
	if ( this->first_buy_ids_.size() > k_max_first_buy_num ) this->first_buy_ids_.resize( k_max_first_buy_num );

	// CProductManager::SyncShopView / SyncGiftItemType / SyncFirstBuyProduct
	for ( const auto id : this->shop_view_ids_ ) if ( auto it = this->products_.find( id ); it != this->products_.end() ) it->second.shop_view = true;
	for ( const auto id : this->gift_ids_ ) if ( auto it = this->products_.find( id ); it != this->products_.end() ) it->second.gift = true;
	for ( const auto id : this->first_buy_ids_ ) if ( auto it = this->products_.find( id ); it != this->products_.end() ) it->second.first_buy = true;

	// cbp_productinfo_price_load (order by productid) + CProductManager::_SyncProductPrice
	{
		const auto& t = load( "CBT_ProductInfo_Price" );
		const auto c_id = t.col( "ProductID" ), c_p = t.col( "Price" ), c_b = t.col( "BasePrice" );
		for ( std::size_t r = 0; r < t.rows(); ++r )
		{
			this->prices_.push_back( { t.u32( r, c_id ), t.u32( r, c_p ), t.u32( r, c_b ) } );
		}
		std::sort( this->prices_.begin(), this->prices_.end(), [] ( const price_t& a, const price_t& b ) { return a.product_id < b.product_id; } );
		for ( const auto& p : this->prices_ )
		{
			if ( auto it = this->products_.find( p.product_id ); it != this->products_.end() )
			{
				it->second.price      = p.price;
				it->second.base_price = p.base_price;
			}
		}
	}

	// EXT all_items_in_shop: the synthetic products join the shop view; their prices (the client
	// takes a synthetic product's price from CLR_PRODUCT_PRICE) are always listed. A changed list
	// gets another version, so a client holding the BR list asks again.
	if ( this->synthetic_count_ )
	{
		for ( const auto& [ id, p ] : this->products_ )
		{
			if ( !p.synthetic )
			{
				continue;
			}
			this->prices_.push_back( { id, p.price, p.base_price } );
			if ( all_items_in_shop && p.all_items_shop )
			{
				this->shop_view_ids_.push_back( id );
			}
		}
		std::sort( this->prices_.begin(), this->prices_.end(), [] ( const price_t& a, const price_t& b ) { return a.product_id < b.product_id; } );
		this->shop_view_ids_ = sorted_unique( std::move( this->shop_view_ids_ ) );
		for ( const auto id : this->shop_view_ids_ ) if ( auto it = this->products_.find( id ); it != this->products_.end() ) it->second.shop_view = true;
		this->versions_[ "CBT_ProductInfo_Price" ] = this->version( "CBT_ProductInfo_Price" ) + k_extra_version_step;
		if ( all_items_in_shop )
		{
			this->versions_[ "CBT_ProductInfo_ShopView" ] = this->version( "CBT_ProductInfo_ShopView" ) + k_extra_version_step;
		}
	}

	// cbp_iteminfo_sellbackprice_load: SellBackPrice > 0, order by itemno
	{
		const auto& t = load( "CBT_ItemInfo_SellBackPrice" );
		const auto c_no = t.col( "ItemNo" ), c_p = t.col( "SellBackPrice" );
		for ( std::size_t r = 0; r < t.rows(); ++r )
		{
			const auto price = t.u32( r, c_p );
			if ( price > 0 )
			{
				this->sell_back_.push_back( { t.u32( r, c_no ), price } );
			}
		}
		std::sort( this->sell_back_.begin(), this->sell_back_.end(), [] ( const sell_back_t& a, const sell_back_t& b ) { return a.item_no < b.item_no; } );
		for ( const auto& s : this->sell_back_ )
		{
			this->sell_back_map_[ s.item_no ] = s.price;
		}
	}

	// cbp_sale_block (issale = 0, order by ItemType), cbp_sale_unlock (order by ItemNo)
	{
		const auto& b = load( "CBT_NXSale_Block" );
		const auto c_t = b.col( "ItemType" ), c_s = b.col( "IsSale" );
		std::vector< std::uint32_t > blocked;
		for ( std::size_t r = 0; r < b.rows(); ++r )
		{
			if ( b.i( r, c_s ) == 0 )
			{
				blocked.push_back( b.u32( r, c_t ) );
			}
		}
		this->sale_block_ = sorted_unique( std::move( blocked ) );

		const auto& u = load( "CBT_NXSale_Unlock" );
		const auto c_no = u.col( "ItemNo" ), c_x = u.col( "NXUnlock" );
		for ( std::size_t r = 0; r < u.rows(); ++r )
		{
			this->sale_unlock_.push_back( { u.u32( r, c_no ), u.u32( r, c_x ) } );
		}
		std::sort( this->sale_unlock_.begin(), this->sale_unlock_.end(), [] ( const sale_unlock_t& a, const sale_unlock_t& b ) { return a.item_no < b.item_no; } );
		for ( const auto& s : this->sale_unlock_ )
		{
			this->sale_unlock_map_[ s.item_no ] = s.exp;
		}
	}

	//
	// CProductManager::SyncPermanentProductID: products whose first item is the first item of a
	// 999-day product map to that product
	//
	{
		std::map< std::uint32_t, std::uint32_t > permanent_by_item;    // map<ItemNo, ProductID>::insert keeps the first
		std::vector< const product_t* > ordered;
		ordered.reserve( this->products_.size() );
		for ( const auto& [ id, p ] : this->products_ ) ordered.push_back( &p );
		// the server iterates a stdext::hash_map; the lowest ProductID wins here (deterministic)
		std::sort( ordered.begin(), ordered.end(), [] ( const product_t* a, const product_t* b ) { return a->product_id < b->product_id; } );
		for ( const product_t* p : ordered )
		{
			if ( p->nodes[ 0 ].period == k_permanent_item_period )
			{
				permanent_by_item.emplace( p->nodes[ 0 ].item_no, p->product_id );
			}
		}
		for ( const product_t* p : ordered )
		{
			if ( auto it = permanent_by_item.find( p->nodes[ 0 ].item_no ); it != permanent_by_item.end() )
			{
				this->permanent_ids_.emplace( p->product_id, it->second );
			}
		}
	}

	//
	// gachapon (BroadcastServer): cbp_iteminfo_gachaponinfo_load orders Item + Product rows by
	// (GachaponItemNo, Contents); each content's key is the running sum of the percentages
	//
	{
		struct row_t { std::uint32_t gacha, pct, contents, consume, period; bool broadcast; };
		std::vector< row_t > rows;
		std::set< std::uint32_t > master_cases;
		auto add_rows = [ & ]( const master::table& t, bool extra ) -> std::set< std::uint32_t >
		{
			const auto c_g = t.col( "GachaponItemNo" ), c_p = t.col( "Percentage" ),
				c_c = static_cast< std::size_t >( t.find_col( "ItemNo" ) >= 0 ? t.col( "ItemNo" ) : t.col( "ProductID" ) ),
				c_ct = t.col( "ConsumeType" ), c_per = t.col( "Period" ), c_b = t.col( "Broadcast" );
			std::set< std::uint32_t > cases;
			for ( std::size_t r = 0; r < t.rows(); ++r )
			{
				const std::uint32_t g = t.u32( r, c_g );
				if ( extra && master_cases.contains( g ) )
				{
					continue;     // a case of data/master keeps its own table
				}
				cases.insert( g );
				rows.push_back( { g, t.u32( r, c_p ), t.u32( r, c_c ), t.u32( r, c_ct ), t.u32( r, c_per ), t.i( r, c_b ) != 0 } );
			}
			return cases;
		};
		for ( const char* name : { "CBT_ItemInfo_GachaponInfo_Item", "CBT_ItemInfo_GachaponInfo_Product" } )
		{
			auto cases = add_rows( load( name ), false );
			if ( std::string_view( name ).ends_with( "_Product" ) ) this->product_cases_.insert( cases.begin(), cases.end() );
			master_cases.merge( cases );
		}
		// EXT data/extra (recover_gacha.py): the original tables of the March 2024 backup for the
		// cases the October 2023 one lacks, then, for the cases without a table in either backup,
		// the prizes of the BR server's activation log at their observed shares (an estimate)
		std::size_t recovered = 0, from_log = 0;
		for ( const char* name : { "CAE_GachaponInfo_Item", "CAE_GachaponInfo_Product", "CAE_GachaponInfo_Product_FromLog" } )
		{
			if ( !std::filesystem::exists( extra_dir + "/" + name + ".json" ) )
			{
				continue;
			}
			const auto t = master::load( extra_dir, name );
			auto cases = add_rows( t, true );
			if ( t.find_col( "ProductID" ) >= 0 ) this->product_cases_.insert( cases.begin(), cases.end() );
			( std::string_view( name ).ends_with( "FromLog" ) ? from_log : recovered ) += cases.size();
			master_cases.merge( cases );
		}
		if ( recovered || from_log )
		{
			CAE_INFO( "Shop data (extra): {} supply case table(s) from the March 2024 BR backup, {} estimated from its activation log",
				recovered, from_log );
		}
		std::stable_sort( rows.begin(), rows.end(), [] ( const row_t& a, const row_t& b )
		{
			return a.gacha != b.gacha ? a.gacha < b.gacha : a.contents < b.contents;
		} );
		for ( const auto& r : rows )
		{
			auto& m = this->gacha_[ r.gacha ];
			const std::uint32_t key = m.empty() ? r.pct : m.rbegin()->first + r.pct;
			m.emplace( key, gacha_content_t{ r.contents, r.consume, r.period, r.broadcast } );   // map::insert keeps the first
		}

		for ( const char* name : { "CBT_ItemInfo_GachaponInfo_Item_Double", "CBT_ItemInfo_GachaponInfo_Product_Double" } )
		{
			const auto& t = load( name );
			const auto c_d = t.col( "DoubleGachaponItemNo" ), c_ct = t.col( "ConsumeType" );
			std::array< std::size_t, 5 > c_g{};
			for ( std::uint32_t k = 0; k < 5; ++k )
			{
				char n[ 24 ];
				std::snprintf( n, sizeof( n ), "GachaponItemNo%u", k );
				c_g[ k ] = t.col( n );
			}
			for ( std::size_t r = 0; r < t.rows(); ++r )
			{
				// CDoubleGachaponLoader::Complete: GachaponItemNo 0 -> -1 (RequestGachaPops stops there)
				double_gacha_t d;
				for ( std::uint32_t k = 0; k < 5; ++k )
				{
					const std::uint32_t no = t.u32( r, c_g[ k ] );
					d.gacha_item_no[ k ] = no == 0 ? k_null_id : no;
				}
				d.consume_type = t.u32( r, c_ct );
				this->double_gacha_.emplace( t.u32( r, c_d ), d );
			}
		}

		// cbp_iteminfo_renewalkitinfo_load: order by RenewalKitItemNo, Minute
		{
			const auto& t = load( "CBT_ItemInfo_RenewalKitInfo" );
			const auto c_k = t.col( "RenewalKitItemNo" ), c_p = t.col( "Percentage" ), c_m = t.col( "Minute" ), c_b = t.col( "Broadcast" );
			struct rk_t { std::uint32_t kit, pct, minute; bool broadcast; };
			std::vector< rk_t > rk;
			for ( std::size_t r = 0; r < t.rows(); ++r )
			{
				rk.push_back( { t.u32( r, c_k ), t.u32( r, c_p ), t.u32( r, c_m ), t.i( r, c_b ) != 0 } );
			}
			std::stable_sort( rk.begin(), rk.end(), [] ( const rk_t& a, const rk_t& b ) { return a.kit != b.kit ? a.kit < b.kit : a.minute < b.minute; } );
			for ( const auto& r : rk )
			{
				auto& m = this->renewal_[ r.kit ];
				const std::uint32_t key = m.empty() ? r.pct : m.rbegin()->first + r.pct;
				m.emplace( key, renewal_t{ r.minute, r.broadcast } );
			}
		}

		// cbp_shuffledindex_load (order by Index), CBT_GachaTurn
		{
			const auto& t = load( "CBT_ShuffledIndex" );
			const auto c_i = t.col( "Index" ), c_s = t.col( "Shuffled" );
			std::vector< std::pair< std::uint32_t, std::uint32_t > > v;
			for ( std::size_t r = 0; r < t.rows(); ++r ) v.emplace_back( t.u32( r, c_i ), t.u32( r, c_s ) );
			std::sort( v.begin(), v.end() );
			for ( const auto& [ i, s ] : v ) this->shuffled_.push_back( s );

			const auto& g = load( "CBT_GachaTurn" );
			const auto c_c = g.col( "gachaClass" ), c_t = g.col( "turn" );
			for ( std::size_t r = 0; r < g.rows(); ++r ) this->gacha_turns_[ g.u32( r, c_c ) ] = g.u32( r, c_t );
		}
	}

	// cbp_OFCR_itemlist_load: TOP 300 order by AllowType DESC, ValueType ASC
	{
		const auto& t = load( "CBT_OFCR_ItemList" );
		const auto c_a = t.col( "AllowType" ), c_v = t.col( "ValueType" ), c_x = t.col( "Value" );
		for ( std::size_t r = 0; r < t.rows(); ++r )
		{
			this->ofcr_.push_back( { t.u32( r, c_a ), t.u32( r, c_v ), static_cast< std::int32_t >( t.i( r, c_x ) ) } );
		}
		std::stable_sort( this->ofcr_.begin(), this->ofcr_.end(), [] ( const ofcr_rule_t& a, const ofcr_rule_t& b )
		{
			return a.allow_type != b.allow_type ? a.allow_type > b.allow_type : a.value_type < b.value_type;
		} );
		if ( this->ofcr_.size() > 300 ) this->ofcr_.resize( 300 );
	}

	// CBT_FakeMarkInfo (cbp_set_fake_rank_mark / _nation_mark read maxRankEmblemNo / maxNationEmblemNo)
	{
		const auto t = master::load( dir, "CBT_FakeMarkInfo" );
		if ( t.rows() > 0 )
		{
			this->max_fake_rank_   = t.u32( 0, t.col( "MaxRankEmblemNo" ) );
			this->max_fake_nation_ = t.u32( 0, t.col( "MaxNationEmblemNo" ) );
		}
	}

	// cbp_defaultweaponchange_load (CDefaultWeaponChange): change item + target item -> WeaponType
	{
		// (not one of the 24 tables manifest.json lists: read without the row count check)
		const auto t = master::load( dir, "CBT_DefaultWeaponChange" );
		const auto c_c = t.col( "WeaponChangeItemNo" ), c_i = t.col( "ItemNo" ), c_t = t.col( "WeaponType" );
		for ( std::size_t r = 0; r < t.rows(); ++r )
		{
			this->default_weapon_change_[ { t.u32( r, c_c ), t.u32( r, c_i ) } ] = t.u32( r, c_t );
		}
	}

	// cbp_productinfo_shopevent_load: order by ProductID, EventType, Start, End
	{
		const auto& t = load( "CBT_ProductInfo_ShopEvent" );
		const auto c_p = t.col( "ProductID" ), c_t = t.col( "EventType" ), c_s = t.col( "Start" ), c_e = t.col( "End" ),
			c_x = t.col( "EventProductID" ), c_m = t.col( "Message" );
		for ( std::size_t r = 0; r < t.rows(); ++r )
		{
			shop_event_t e;
			e.product_id       = t.u32( r, c_p );
			e.type             = t.u32( r, c_t );
			e.event_product_id = t.u32( r, c_x );
			e.message          = t.s( r, c_m );
			clock::parse( t.s( r, c_s ), e.start );
			clock::parse( t.s( r, c_e ), e.end );
			this->shop_events_.push_back( std::move( e ) );
		}
		std::stable_sort( this->shop_events_.begin(), this->shop_events_.end(), [] ( const shop_event_t& a, const shop_event_t& b )
		{
			return std::tie( a.product_id, a.type, a.start, a.end ) < std::tie( b.product_id, b.type, b.start, b.end );
		} );
	}

	std::vector< const master::table* > loaded;
	for ( const auto& t : tables ) loaded.push_back( &t );
	for ( const auto& problem : master::check_manifest( dir, loaded ) )
	{
		CAE_WARN( "Master data: {}", problem );
	}

	// Hide cases without contents (no table in data/master or data/extra) before the player can
	// spend currency. Owned ones stay in the inbox: activation fails (ERR_STORE_ITEM_DB_USE_FAIL)
	// without consuming them.
	std::set<std::uint32_t> unavailable;
	for (auto& [id, p] : this->products_)
	{
		// the consume type has to fit the table: ResponseGachaPop_ActivateProduct_toInventory looks a
		// product table's prize up as an item (Supply Crate MYST-Bronze game, product 5917: consume
		// type 2 with a product table, its prizes are not items)
		const auto ct = p.nodes[0].consume_type;
		const bool kind_ok = ct == consume_type_gachapon_double ||
			( ct == consume_type_gachapon_product ) == this->product_cases_.contains( p.nodes[0].item_no );
		if (p.is_gacha() && (!this->verified_case(p.nodes[0].item_no) || !kind_ok))
		{
			unavailable.insert(id);
			p.shop_view = p.gift = p.first_buy = false;
		}
	}
	for (auto* list : {&shop_view_ids_, &gift_ids_, &hot_ids_, &new_ids_, &sale_ids_, &first_buy_ids_})
		std::erase_if(*list, [&](auto id) { return unavailable.contains(id); });
	for (const char* table : {"CBT_ProductInfo_ShopView", "CBT_ProductInfo_Gift", "CBT_ProductInfo_HotTag",
	     "CBT_ProductInfo_NewTag", "CBT_ProductInfo_SaleTag", "CBT_ProductInfo_FirstBuy"})
		this->versions_[table] = this->version(table) + 2000;
	CAE_INFO("Shop: {} case products without contents unavailable", unavailable.size());

	CAE_INFO( "Shop data (BR): {} items, {} products ({} not registered), shop view {}, gift {}, hot {}, new {}, sell back {}, gachapon {}",
		this->items_.size(), this->products_.size() - this->synthetic_count_, rejected, this->shop_view_ids_.size(), this->gift_ids_.size(),
		this->hot_ids_.size(), this->new_ids_.size(), this->sell_back_.size(), this->gacha_.size() );
	if ( have_extra )
	{
		std::size_t in_shop = 0;
		for ( const auto& [ id, p ] : this->products_ ) in_shop += ( p.synthetic && p.shop_view ) ? 1 : 0;
		CAE_INFO( "Shop data (extra): {} all-items products ({} in the shop, all_items_in_shop={})",
			this->synthetic_count_, in_shop, all_items_in_shop ? "on" : "off" );
	}
}

auto cae::c_shop::item( std::uint32_t item_no ) const -> const item_info_t*
{
	auto it = this->items_.find( item_no );
	return it != this->items_.end() ? &it->second : nullptr;
}

auto cae::c_shop::product( std::uint32_t product_id ) const -> const product_t*
{
	auto it = this->products_.find( product_id );
	return it != this->products_.end() ? &it->second : nullptr;
}

auto cae::c_shop::item_type( std::uint32_t item_no ) const -> std::int32_t
{
	const auto* it = this->item( item_no );
	return it ? it->item_type : itemtype_none;
}

auto cae::c_shop::version( std::string_view table ) const -> std::uint32_t
{
	auto it = this->versions_.find( table );
	return it != this->versions_.end() ? it->second : 1;
}

auto cae::c_shop::sell_back_price( std::uint32_t item_no ) const -> std::uint32_t
{
	auto it = this->sell_back_map_.find( item_no );
	return it != this->sell_back_map_.end() ? it->second : 0;
}

auto cae::c_shop::nx_sale_allowed( std::uint32_t item_type ) const -> bool
{
	if ( item_type >= static_cast< std::uint32_t >( max_item_type_num ) )
	{
		return false;
	}
	return !std::binary_search( this->sale_block_.begin(), this->sale_block_.end(), item_type );
}

auto cae::c_shop::nx_unlock_ok( std::uint32_t item_no, std::uint32_t exp ) const -> bool
{
	auto it = this->sale_unlock_map_.find( item_no );
	const std::uint32_t unlock = it != this->sale_unlock_map_.end() ? it->second : 0;
	return unlock <= exp;
}

auto cae::c_shop::permanent_id( std::uint32_t product_id ) const -> std::uint32_t
{
	auto it = this->permanent_ids_.find( product_id );
	return it != this->permanent_ids_.end() ? it->second : k_null_id;
}

auto cae::c_shop::gacha_content( std::uint32_t gacha_item_no, std::uint32_t shuffled ) const -> const gacha_content_t*
{
	auto it = this->gacha_.find( gacha_item_no );
	if ( it == this->gacha_.end() )
	{
		return nullptr;
	}
	auto c = it->second.upper_bound( shuffled );
	return c != it->second.end() ? &c->second : nullptr;
}

auto cae::c_shop::double_gacha( std::uint32_t item_no ) const -> const double_gacha_t*
{
	auto it = this->double_gacha_.find( item_no );
	return it != this->double_gacha_.end() ? &it->second : nullptr;
}

auto cae::c_shop::renewal_minutes( std::uint32_t kit_item_no, std::uint32_t shuffled, bool* broadcast ) const -> std::uint32_t
{
	if ( broadcast ) *broadcast = false;
	auto it = this->renewal_.find( kit_item_no );
	if ( it == this->renewal_.end() )
	{
		return 0;
	}
	auto c = it->second.upper_bound( shuffled );
	if ( c == it->second.end() )
	{
		return 0;
	}
	if ( broadcast ) *broadcast = c->second.broadcast;
	return c->second.minute;
}

auto cae::c_shop::shuffled_index( std::uint32_t turn ) const -> std::uint32_t
{
	return turn < this->shuffled_.size() ? this->shuffled_[ turn ] : k_null_id;
}

auto cae::c_shop::ofcr_allowed( std::uint32_t item_no ) const -> bool
{
	// COFCR_ItemList::IsAllowed: the base items, then the rule list built at load time
	if ( item_no == 20 || item_no == 24 || item_no == 0 || item_no == 7 || item_no == 4007 )
	{
		return true;
	}
	const std::uint32_t no = item_no % k_rental_offset;
	bool allowed = false;
	const auto* base = this->item( no );
	for ( const auto& rule : this->ofcr_ )
	{
		bool match = false;
		switch ( rule.value_type )
		{
		case 0: match = base && base->item_type == rule.value; break;
		case 1: match = base && static_cast< std::int32_t >( base->item_grade ) == rule.value; break;
		case 2: match = static_cast< std::int32_t >( no ) == rule.value; break;
		default: break;
		}
		if ( match )
		{
			allowed = ( rule.allow_type == 1 ) ? true : ( rule.allow_type == 0 ? false : allowed );
		}
	}
	return allowed;
}

auto cae::c_shop::shop_event( std::uint32_t product_id, bool gift, std::int64_t now ) const -> const shop_event_t*
{
	const std::uint32_t type = gift ? 1 : 0;
	for ( const auto& e : this->shop_events_ )
	{
		if ( e.product_id == product_id && e.type == type && e.start < now && now < e.end )
		{
			return &e;
		}
	}
	return nullptr;
}

auto cae::c_shop::equip_type_by_item_type( std::int32_t item_type ) -> std::int32_t
{
	switch ( item_type )
	{
	case itemtype_ar: case itemtype_smg: case itemtype_sr: case itemtype_mg: case itemtype_rocket:
	case itemtype_flame: case itemtype_psg:
		return equip_assult;
	case itemtype_pistol: case itemtype_sg:
		return equip_subgun;
	case itemtype_knife:
		return equip_knife;
	case itemtype_thw: case itemtype_thws:
		return equip_bomb;
	case itemtype_headgear:   return equip_helmet;
	case itemtype_facemodel:  return equip_face;
	case itemtype_faceattach: return equip_goggle;
	case itemtype_clothe:     return equip_muniform;
	case itemtype_classkit:   return equip_buniform;
	case itemtype_backpack:   return equip_backpack;
	case itemtype_figure: case itemtype_speciallist: case itemtype_assassin:
		return equip_figure;
	case itemtype_special: case itemtype_assassin_item:
		return equip_backpack_slot1;
	case itemtype_cosmetic_character: case itemtype_cosmetic_character_with_other:
		return equip_cosmetic_character;
	case itemtype_cosmetic_head:     return equip_cosmetic_head;
	case itemtype_cosmetic_face:     return equip_cosmetic_face;
	case itemtype_cosmetic_vest:     return equip_cosmetic_vest;
	case itemtype_cosmetic_backpack: return equip_cosmetic_backpack;
	case itemtype_weaponoption_muzzle: case itemtype_weaponoption_scope: case itemtype_weaponoption_magazine:
	case itemtype_weaponoption_bullet: case itemtype_weaponoption_sight:
		return equip_option_weapon;
	case itemtype_gearoption_head: case itemtype_gearoption_face: case itemtype_gearoption_vest:
		return equip_option_gear;
	default:
		return equip_release;
	}
}

auto cae::c_shop::equip_category( std::int32_t equip_type ) -> std::int32_t
{
	switch ( equip_type )
	{
	case equip_assult: case equip_subgun: case equip_knife: case equip_bomb:
		return equip_category_weapon;
	case equip_helmet: case equip_face: case equip_goggle: case equip_muniform: case equip_buniform: case equip_backpack:
		return equip_category_gear;
	case equip_backpack_slot1: case equip_backpack_slot2: case equip_backpack_slot3: case equip_backpack_slot4:
		return equip_category_backpack_slot;
	case equip_figure:
		return equip_category_figure;
	case equip_cosmetic_character: case equip_cosmetic_head: case equip_cosmetic_face: case equip_cosmetic_vest:
	case equip_cosmetic_backpack:
		return equip_category_cosmetic;
	case equip_option_weapon: case equip_option_gear:
		return equip_category_option;
	default:
		return equip_category_none;
	}
}

auto cae::c_shop::is_material( std::int32_t item_type ) -> bool
{
	switch ( item_type )
	{
	case itemtype_material_synthesis: case itemtype_material_remodel: case itemtype_material_event:
	case itemtype_material_roulette:
		return true;
	default:
		return false;
	}
}

auto cae::c_shop::is_accumulatable( std::uint32_t consume_type, std::int32_t item_type, std::uint32_t sub_type ) -> bool
{
	switch ( item_type )
	{
	case itemtype_weaponoption_muzzle: case itemtype_weaponoption_scope: case itemtype_weaponoption_magazine:
	case itemtype_weaponoption_bullet: case itemtype_weaponoption_sight: case itemtype_gearoption_head:
	case itemtype_gearoption_face: case itemtype_gearoption_vest:
		return false;
	case itemtype_disposable:
		return sub_type == item_subtype_marble_dice;
	default:
		break;
	}
	switch ( consume_type )
	{
	case consume_type_normal: case consume_type_frequency: case consume_type_hour: case consume_type_minute:
		return true;
	default:
		return false;
	}
}

auto cae::c_shop::default_weapon_change( std::uint32_t change_item_no, std::uint32_t item_no ) const -> std::uint32_t
{
	auto it = this->default_weapon_change_.find( { change_item_no, item_no } );
	return it != this->default_weapon_change_.end() ? it->second : 0;
}

// A direct case needs a complete probability range (a BR table of data/master or data/extra).
// Double cases require every member to have such a table, without recursive cycles.
auto cae::c_shop::verified_case(std::uint32_t item_no) const -> bool
{
	auto direct = [&](std::uint32_t no) {
		auto it = gacha_.find(no);
		return it != gacha_.end() && !it->second.empty() && it->second.rbegin()->first >= k_max_shuffled_index;
	};
	if (direct(item_no)) return true;
	auto it = double_gacha_.find(item_no);
	if (it == double_gacha_.end()) return false;
	bool any = false;
	for (auto no : it->second.gacha_item_no) {
		if (no == k_null_id) break;
		if (!direct(no)) return false;
		any = true;
	}
	return any;
}
