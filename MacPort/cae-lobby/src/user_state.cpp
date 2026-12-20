#include <filesystem>
#include "pch.hpp"
#include "user_state.hpp"
#include "clock.hpp"
#include "json.hpp"
#include "shop.hpp"

#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>

namespace cae {

// ---- clock text --------------------------------------------------------------------------------

auto clock::format( std::int64_t ticks ) -> std::string
{
	const std::int64_t unix_ticks = ticks - compat::EPOCH_DIFF_100NS;
	std::int64_t days = unix_ticks / k_ticks_per_day;
	std::int64_t rem  = unix_ticks % k_ticks_per_day;
	if ( rem < 0 ) { rem += k_ticks_per_day; --days; }

	std::int64_t y = 0; unsigned m = 0, d = 0;
	compat::civil_from_days( days, y, m, d );

	const std::int64_t secs = rem / k_ticks_per_second;
	const std::int64_t frac = rem % k_ticks_per_second;
	char buf[ 48 ];
	std::snprintf( buf, sizeof( buf ), "%04lld-%02u-%02u %02lld:%02lld:%02lld.%07lld",
		static_cast< long long >( y ), m, d, static_cast< long long >( secs / 3600 ),
		static_cast< long long >( ( secs / 60 ) % 60 ), static_cast< long long >( secs % 60 ),
		static_cast< long long >( frac ) );
	return buf;
}

auto clock::parse( const std::string& text, std::int64_t& ticks ) -> bool
{
	int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
	int n = 0;
	if ( std::sscanf( text.c_str(), "%4d-%2d-%2d%n", &y, &mo, &d, &n ) != 3 )
	{
		return false;
	}
	std::int64_t frac = 0;
	std::size_t pos = static_cast< std::size_t >( n );
	if ( pos < text.size() )
	{
		int n2 = 0;
		if ( std::sscanf( text.c_str() + pos, " %2d:%2d:%2d%n", &h, &mi, &s, &n2 ) != 3 )
		{
			return false;
		}
		pos += static_cast< std::size_t >( n2 );
		if ( pos < text.size() && text[ pos ] == '.' )
		{
			++pos;
			int digits = 0;
			while ( pos < text.size() && text[ pos ] >= '0' && text[ pos ] <= '9' )
			{
				if ( digits < 7 )
				{
					frac = frac * 10 + ( text[ pos ] - '0' );
					++digits;
				}
				++pos;
			}
			while ( digits < 7 ) { frac *= 10; ++digits; }
		}
	}
	if ( mo < 1 || mo > 12 || d < 1 || d > 31 )
	{
		return false;
	}
	const std::int64_t days = compat::days_from_civil( y, static_cast< unsigned >( mo ), static_cast< unsigned >( d ) );
	ticks = compat::EPOCH_DIFF_100NS + days * k_ticks_per_day + ( ( h * 60LL + mi ) * 60 + s ) * k_ticks_per_second + frac;
	return true;
}

// ---- model -------------------------------------------------------------------------------------

auto inv_item_t::permanent() const -> bool
{
	return this->end_time >= k_filetime_permanent;    // CItem::IsPermanent
}

auto equipment_t::make_default() -> equipment_t
{
	equipment_t e;
	for ( auto& page : e.items ) page.fill( -1 );
	// cbp_character_create (CBT_UserEquipItems) and cbp_character_equipitems ISNULL(O.*, ...)
	e.items[ 0 ][ equip_assult ]   = 20;
	e.items[ 0 ][ equip_subgun ]   = 24;
	e.items[ 0 ][ equip_knife ]    = 0;
	e.items[ 0 ][ equip_bomb ]     = 7;
	e.items[ 0 ][ equip_helmet ]   = 4007;
	e.items[ 0 ][ equip_backpack ] = 7001;
	e.items[ 1 ][ equip_assult ]   = 20;
	e.items[ 1 ][ equip_subgun ]   = 24;
	e.items[ 1 ][ equip_knife ]    = 0;
	e.items[ 1 ][ equip_bomb ]     = 7;
	e.items[ 1 ][ equip_helmet ]   = 4007;
	for ( auto& page : e.prev ) page.fill( 0 );
	for ( auto& page : e.auto_equip ) page.fill( 0 );
	for ( auto& page : e.free_pass ) page.fill( 0 );
	e.function.fill( -1 );
	for ( auto& page : e.skill ) page.fill( -1 );
	return e;
}

auto account_t::find_item( std::uint32_t uitem_id ) -> inv_item_t*
{
	for ( auto& it : this->inventory )
	{
		if ( it.uitem_id == uitem_id && it.use_type == 1 )
		{
			return &it;
		}
	}
	return nullptr;
}

auto account_t::find_item_by_no( std::uint32_t item_no ) -> inv_item_t*
{
	for ( auto& it : this->inventory )
	{
		if ( it.item_no == item_no && it.use_type == 1 )
		{
			return &it;
		}
	}
	return nullptr;
}

auto account_t::find_inbox( std::uint32_t store_seq ) -> inbox_item_t*
{
	for ( auto& it : this->inbox )
	{
		if ( it.store_seq == store_seq )
		{
			return &it;
		}
	}
	return nullptr;
}

auto account_t::remove_item( std::uint32_t uitem_id ) -> bool
{
	const auto before = this->inventory.size();
	std::erase_if( this->inventory, [ uitem_id ]( const inv_item_t& it ) { return it.uitem_id == uitem_id; } );
	return this->inventory.size() != before;
}

auto account_t::remove_inbox( std::uint32_t store_seq ) -> bool
{
	const auto before = this->inbox.size();
	std::erase_if( this->inbox, [ store_seq ]( const inbox_item_t& it ) { return it.store_seq == store_seq; } );
	return this->inbox.size() != before;
}

auto account_t::default_item_no( std::uint32_t default_type ) const -> std::int64_t
{
	for ( const auto& it : this->inventory )
	{
		if ( it.default_weapon_type == default_type && it.use_type == 1 )
		{
			return it.item_no;
		}
	}
	return -1;
}

auto account_t::is_default_item( std::uint32_t item_no ) const -> bool
{
	for ( const auto& it : this->inventory )
	{
		if ( it.item_no == item_no && it.default_weapon_type > 0 )
		{
			return true;
		}
	}
	return false;
}

auto account_t::is_equipped( std::size_t page, std::int32_t item_no ) const -> bool
{
	if ( page >= k_equip_pages || item_no == -1 )
	{
		return false;
	}
	for ( const auto v : this->equip.items[ page ] )
	{
		if ( v == item_no )
		{
			return true;
		}
	}
	return false;
}

auto account_t::is_equipped( std::int32_t item_no ) const -> bool
{
	return this->is_equipped( 0, item_no ) || this->is_equipped( 1, item_no );
}

// ---- persistence -------------------------------------------------------------------------------

namespace {

constexpr const char* k_format = "cae-lobby state v1";

// CBT_UserEquipItems columns in EQUIP_TYPE order
constexpr std::array< const char*, k_item_equip_num > k_equip_cols = {
	"AssultItemNo", "SubGunItemNo", "KnifeItemNo", "BombItemNo", "HelmetItemNo", "FaceItemNo", "GoggleItemNo",
	"CamoItemNo", "VestItemNo", "BackPackItemNo", "BackPack00", "BackPack01", "BackPack02", "BackPack03",
	"FigureItemNo", "Cosmetic_CHARACTER", "Cosmetic_HEAD", "Cosmetic_FACE", "Cosmetic_VEST", "Cosmetic_BACKPACK" };
constexpr std::array< const char*, 15 > k_free_pass_cols = {
	"FreePassAssultItem", "FreePassSubGunItem", "FreePassKnifeItem", "FreePassBombItem", "FreePassHelmetItem",
	"FreePassFaceItem", "FreePassGoggleItem", "FreePassCamoItemNo", "FreePassVestItemNo", "FreePassBackPackItemNo",
	"FreePassBackPack00", "FreePassBackPack01", "FreePassBackPack02", "FreePassBackPack03", "FreePassFigureItem" };
constexpr std::array< const char*, k_auto_equip_num > k_auto_cols = {
	"AutoEquipAssult", "AutoEquipSubGun", "AutoEquipKnife", "AutoEquipBomb",
	"AutoEquipBackPack00", "AutoEquipBackPack01", "AutoEquipBackPack02", "AutoEquipBackPack03" };
constexpr std::array< const char*, k_auto_equip_num > k_prev_cols = {
	"PrevEquipAssult", "PrevEquipSubGun", "PrevEquipKnife", "PrevEquipBomb",
	"PrevEquipBackPack00", "PrevEquipBackPack01", "PrevEquipBackPack02", "PrevEquipBackPack03" };
constexpr std::array< const char*, k_skill_slots > k_skill_cols = { "Skill00", "Skill01", "Skill02", "Skill03" };
constexpr std::array< const char*, k_function_num > k_function_cols = {
	"CustomReticle", "BonusEXP", "BonusGP", "BonusEXPGP", "SpecialBackPack", "InfectdMercenary", "RespawnToken",
	"EmItemNo", "KDRVision", "SkillSlotExtender", "PartyRespawnToken", "NoSpecialist", "WeaponSetChange" };

auto jint( std::int64_t v ) -> json::value { return json::value::make_int( v ); }
auto jstr( std::string v ) -> json::value { return json::value::make_string( std::move( v ) ); }
auto jdate( std::int64_t ticks ) -> json::value { return ticks ? jstr( clock::format( ticks ) ) : json::value{}; }

auto get_date( const json::value& v ) -> std::int64_t
{
	std::int64_t t = 0;
	if ( v.type == json::value::kind::string && clock::parse( v.s, t ) )
	{
		return t;
	}
	return 0;
}

auto equip_page_to_json( const equipment_t& e, std::size_t page, bool with_function ) -> json::value
{
	json::value o = json::value::make_object();
	for ( std::size_t k = 0; k < k_item_equip_num; ++k ) o.set( k_equip_cols[ k ], jint( e.items[ page ][ k ] ) );
	for ( std::size_t k = 0; k < k_free_pass_cols.size(); ++k ) o.set( k_free_pass_cols[ k ], jint( e.free_pass[ page ][ k ] ) );
	for ( std::size_t k = 0; k < k_skill_slots; ++k ) o.set( k_skill_cols[ k ], jint( e.skill[ page ][ k ] ) );
	for ( std::size_t k = 0; k < k_auto_equip_num; ++k ) o.set( k_auto_cols[ k ], jint( e.auto_equip[ page ][ k ] ) );
	for ( std::size_t k = 0; k < k_auto_equip_num; ++k ) o.set( k_prev_cols[ k ], jint( e.prev[ page ][ k ] ) );
	if ( with_function )
	{
		for ( std::size_t k = 0; k < k_function_num; ++k ) o.set( k_function_cols[ k ], jint( e.function[ k ] ) );
	}
	return o;
}

auto equip_page_from_json( equipment_t& e, std::size_t page, const json::value& o, bool with_function ) -> void
{
	if ( o.type != json::value::kind::object )
	{
		return;
	}
	auto get = [ &o ]( const char* name, std::int32_t& dst )
	{
		if ( const json::value* v = o.find( name ); v && v->is_number() ) dst = static_cast< std::int32_t >( v->as_int() );
	};
	for ( std::size_t k = 0; k < k_item_equip_num; ++k ) get( k_equip_cols[ k ], e.items[ page ][ k ] );
	for ( std::size_t k = 0; k < k_free_pass_cols.size(); ++k ) get( k_free_pass_cols[ k ], e.free_pass[ page ][ k ] );
	for ( std::size_t k = 0; k < k_skill_slots; ++k ) get( k_skill_cols[ k ], e.skill[ page ][ k ] );
	for ( std::size_t k = 0; k < k_auto_equip_num; ++k ) get( k_auto_cols[ k ], e.auto_equip[ page ][ k ] );
	for ( std::size_t k = 0; k < k_auto_equip_num; ++k ) get( k_prev_cols[ k ], e.prev[ page ][ k ] );
	if ( with_function )
	{
		for ( std::size_t k = 0; k < k_function_num; ++k ) get( k_function_cols[ k ], e.function[ k ] );
	}
}

auto write_file_atomic( const std::string& path, const std::string& data ) -> bool
{
	const std::string tmp = path + ".tmp";
	const int fd = ::open( tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC
#ifdef _WIN32
        | O_BINARY
#endif
        , 0644 );
	if ( fd < 0 )
	{
		CAE_ERROR( "State: cannot write {}: {}", tmp, std::strerror( errno ) );
		return false;
	}
	std::size_t off = 0;
	while ( off < data.size() )
	{
		const ssize_t n = ::write( fd, data.data() + off, data.size() - off );
		if ( n < 0 )
		{
			if ( errno == EINTR ) continue;
			CAE_ERROR( "State: write {}: {}", tmp, std::strerror( errno ) );
			::close( fd );
			return false;
		}
		off += static_cast< std::size_t >( n );
	}
	#ifdef _WIN32
    ::_commit(fd);
#else
    ::fsync( fd );
#endif
	::close( fd );
	#ifdef _WIN32
    if(!MoveFileExA(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
#else
    if ( ::rename( tmp.c_str(), path.c_str() ) != 0 )
#endif
	{
		CAE_ERROR( "State: rename {} -> {}: {}", tmp, path, std::strerror( errno ) );
		return false;
	}
	return true;
}

auto mkdirs( const std::string& dir ) -> void
{
	if ( dir.empty() ) return;
	std::string cur;
	for ( std::size_t i = 0; i < dir.size(); ++i )
	{
		cur += dir[ i ];
		if ( dir[ i ] == '/' && cur.size() > 1 ) std::filesystem::create_directories(cur);
	}
	std::filesystem::create_directories(dir);
}

}

auto c_state::open( const std::string& path ) -> void
{
	this->path_ = path;
	if ( path.empty() )
	{
		CAE_WARN( "State: no --state file, purchases and the inventory live in memory only" );
		return;
	}
	const auto slash = path.find_last_of( '/' );
	if ( slash != std::string::npos )
	{
		mkdirs( path.substr( 0, slash ) );
	}
	struct stat st{};
	if ( ::stat( path.c_str(), &st ) != 0 )
	{
		CAE_INFO( "State: {} does not exist yet, starting a new one", path );
		return;
	}
	this->load_file();

	// one backup of the state as it was at start (a later bad write can always be undone by hand)
	std::ifstream in( path, std::ios::binary );
	std::ostringstream ss;
	ss << in.rdbuf();
	write_file_atomic( path + ".bak", ss.str() );
}

auto c_state::load_file() -> void
{
	std::ifstream f( this->path_, std::ios::binary );
	if ( !f )
	{
		throw std::runtime_error( "State: cannot open " + this->path_ );
	}
	std::ostringstream ss;
	ss << f.rdbuf();
	const json::value root = json::parse( ss.str() );   // throws: a damaged file is never overwritten

	if ( root[ "format" ].as_string() != k_format )
	{
		throw std::runtime_error( "State: " + this->path_ + " is not a '" + k_format + "' file" );
	}

	const json::value& seq = root[ "sequences" ];
	this->next_uid_       = static_cast< std::uint32_t >( seq[ "oidUser" ].as_int( 1 ) );
	this->next_uitem_id_  = static_cast< std::uint32_t >( seq[ "InventorySeqNo" ].as_int( 1 ) );
	this->next_store_seq_ = static_cast< std::uint32_t >( seq[ "UserStoreSeqNo" ].as_int( 1 ) );

	for ( const auto& t : root[ "CBT_GachaTurn" ].a )
	{
		this->gacha_turns_[ static_cast< std::uint32_t >( t[ "gachaClass" ].as_int() ) ] = static_cast< std::uint32_t >( t[ "turn" ].as_int() );
	}
	this->gacha_seeded_ = root.find( "CBT_GachaTurn" ) != nullptr;

	for ( const auto& a : root[ "accounts" ].a )
	{
		auto acc = std::make_unique< account_t >();
		const json::value& u = a[ "CBT_User" ];
		acc->uid         = static_cast< std::uint32_t >( u[ "oidUser" ].as_int() );
		acc->account     = from_utf8( u[ "StrNexonID" ].as_string() );
		acc->created     = !u[ "NickName" ].is_null();
		acc->nickname    = from_utf8( u[ "NickName" ].as_string() );
		acc->face        = static_cast< std::uint32_t >( u[ "FaceType" ].as_int() );
		acc->create_date = get_date( u[ "CreateDate" ] );
		acc->used_nx     = static_cast< std::uint32_t >( u[ "usedNX" ].as_int() );
		acc->money       = u[ "Money" ].as_int();
		acc->cash        = u[ "Cash" ].as_int();
		acc->prepaid     = u[ "Prepaid" ].as_int();
		if ( !u[ "NickNameColor" ].is_null() )
		{
			acc->nick_name_color = static_cast< std::uint32_t >( u[ "NickNameColor" ].as_int() );
			acc->color_end_date  = get_date( u[ "ColorEndDate" ] );
		}

		for ( const auto& r : a[ "CBT_UserInventory" ].a )
		{
			inv_item_t it;
			it.uitem_id            = static_cast< std::uint32_t >( r[ "InventorySeqNo" ].as_int() );
			it.item_no             = static_cast< std::uint32_t >( r[ "ItemNo" ].as_int() );
			it.parent_uitem_id     = { static_cast< std::uint32_t >( r[ "ParentInventorySeqNo" ].as_int( 0 ) ),
			                           static_cast< std::uint32_t >( r[ "ParentInventorySeqNo_OFCR" ].as_int( 0 ) ) };
			it.is_used             = static_cast< std::uint32_t >( r[ "DStyleType" ].as_int( 1 ) );
			it.start_time          = get_date( r[ "StartDate" ] );
			it.end_time            = get_date( r[ "EndDate" ] );
			it.use_type            = static_cast< std::uint32_t >( r[ "UseType" ].as_int( 1 ) );
			it.remain_count        = static_cast< std::uint32_t >( r[ "remaincount" ].as_int( 0 ) );
			it.default_weapon_type = static_cast< std::uint32_t >( r[ "defaultweapon" ].as_int( 0 ) );
			it.function_info       = { static_cast< std::int32_t >( r[ "Functioninfo" ].as_int( -1 ) ),
			                           static_cast< std::int32_t >( r[ "Functioninfo_OFCR" ].as_int( -1 ) ) };
			it.remain_period       = static_cast< std::uint32_t >( r[ "Period" ].as_int( 0 ) );
			it.slot_state          = { static_cast< std::int32_t >( r[ "P_TypeSlot" ].as_int( -2 ) ),
			                           static_cast< std::int32_t >( r[ "B_TypeSlot" ].as_int( -2 ) ),
			                           static_cast< std::int32_t >( r[ "T_TypeSlot" ].as_int( -2 ) ) };
			it.product_id          = static_cast< std::uint32_t >( r[ "ProductID" ].as_int( 0 ) );
			acc->inventory.push_back( it );
		}

		for ( const auto& r : a[ "CBT_UserStore" ].a )
		{
			inbox_item_t s;
			s.store_seq  = static_cast< std::uint32_t >( r[ "UserStoreSeqNo" ].as_int() );
			s.product_id = static_cast< std::uint32_t >( r[ "ProductID" ].as_int() );
			s.gift_type  = static_cast< std::uint32_t >( r[ "GiftType" ].as_int() );
			s.confirm    = static_cast< std::uint32_t >( r[ "ConfirmType" ].as_int() );
			s.sender     = from_utf8( r[ "SendNickname" ].as_string() );
			s.recv_date  = get_date( r[ "RecvDate" ] );
			s.message    = from_utf8( r[ "Message" ].as_string() );
			s.end_date   = get_date( r[ "enddate" ] );
			acc->inbox.push_back( s );
		}

		equip_page_from_json( acc->equip, 0, a[ "CBT_UserEquipItems" ], true );
		equip_page_from_json( acc->equip, 1, a[ "CBT_UserEquipItems_OFCR" ], false );

		// (absent in state files written before the camouflage items were emulated)
		if ( const auto& fm = a[ "CBT_UserFakeMark" ]; !fm.is_null() )
		{
			acc->fake_rank_emblem   = static_cast< std::uint32_t >( fm[ "RankEmblem" ].as_int() );
			acc->fake_rank_end      = get_date( fm[ "RankEnddate" ] );
			acc->fake_nation_emblem = static_cast< std::uint32_t >( fm[ "NationEmblem" ].as_int() );
			acc->fake_nation_end    = get_date( fm[ "NationEnddate" ] );
		}
		// (absent in state files written before the name background was emulated)
		if ( const auto& bg = a[ "CBT_User_NickName_Background" ]; !bg.is_null() )
		{
			acc->name_bg_emblem     = static_cast< std::int32_t >( bg[ "Emblem" ].as_int() );
			acc->name_bg_background = static_cast< std::int32_t >( bg[ "Background" ].as_int() );
			acc->name_bg_end_date   = get_date( bg[ "Enddate" ] );
		}

		// the sequences never go back below a stored row
		for ( const auto& it : acc->inventory ) this->next_uitem_id_ = std::max( this->next_uitem_id_, it.uitem_id + 1 );
		for ( const auto& s : acc->inbox ) this->next_store_seq_ = std::max( this->next_store_seq_, s.store_seq + 1 );
		this->next_uid_ = std::max( this->next_uid_, acc->uid + 1 );

		this->accounts_.push_back( std::move( acc ) );
	}

	std::size_t items = 0, inbox = 0;
	for ( const auto& a : this->accounts_ ) { items += a->inventory.size(); inbox += a->inbox.size(); }
	CAE_INFO( "State: {} loaded - {} account(s), {} inventory item(s), {} inbox product(s)", this->path_, this->accounts_.size(), items, inbox );
}

auto c_state::save() -> bool
{
	if ( this->path_.empty() )
	{
		return true;
	}

	json::value root = json::value::make_object();
	root.set( "format", jstr( k_format ) );
	root.set( "note", jstr( "cae-lobby user state: CBT_* tables of the BR database (MacPort/cae-lobby/data/master/README.md)" ) );

	json::value seq = json::value::make_object();
	seq.set( "oidUser", jint( this->next_uid_ ) );
	seq.set( "InventorySeqNo", jint( this->next_uitem_id_ ) );
	seq.set( "UserStoreSeqNo", jint( this->next_store_seq_ ) );
	root.set( "sequences", std::move( seq ) );

	json::value turns = json::value::make_array();
	for ( const auto& [ cls, turn ] : this->gacha_turns_ )
	{
		json::value t = json::value::make_object();
		t.set( "gachaClass", jint( cls ) );
		t.set( "turn", jint( turn ) );
		turns.push( std::move( t ) );
	}
	root.set( "CBT_GachaTurn", std::move( turns ) );

	json::value accounts = json::value::make_array();
	for ( const auto& acc : this->accounts_ )
	{
		json::value a = json::value::make_object();

		json::value u = json::value::make_object();
		u.set( "oidUser", jint( acc->uid ) );
		u.set( "StrNexonID", jstr( to_utf8( acc->account ) ) );
		u.set( "NickName", acc->created ? jstr( to_utf8( acc->nickname ) ) : json::value{} );
		u.set( "FaceType", jint( acc->face ) );
		u.set( "CreateDate", jdate( acc->create_date ) );
		u.set( "usedNX", jint( acc->used_nx ) );
		u.set( "Money", jint( acc->money ) );
		u.set( "Cash", jint( acc->cash ) );
		u.set( "Prepaid", jint( acc->prepaid ) );
		u.set( "NickNameColor", jint( acc->nick_name_color ) );
		u.set( "ColorEndDate", acc->color_end_date ? jdate( acc->color_end_date ) : json::value{} );
		a.set( "CBT_User", std::move( u ) );

		json::value inv = json::value::make_array();
		for ( const auto& it : acc->inventory )
		{
			json::value r = json::value::make_object();
			r.set( "InventorySeqNo", jint( it.uitem_id ) );
			r.set( "ItemNo", jint( it.item_no ) );
			r.set( "ParentInventorySeqNo", jint( it.parent_uitem_id[ 0 ] ) );
			r.set( "ParentInventorySeqNo_OFCR", jint( it.parent_uitem_id[ 1 ] ) );
			r.set( "DStyleType", jint( it.is_used ) );
			r.set( "StartDate", jdate( it.start_time ) );
			r.set( "EndDate", jdate( it.end_time ) );
			r.set( "UseType", jint( it.use_type ) );
			r.set( "Period", jint( it.remain_period ) );
			r.set( "defaultweapon", jint( it.default_weapon_type ) );
			r.set( "remaincount", jint( it.remain_count ) );
			r.set( "Functioninfo", jint( it.function_info[ 0 ] ) );
			r.set( "Functioninfo_OFCR", jint( it.function_info[ 1 ] ) );
			r.set( "ProductID", jint( it.product_id ) );
			r.set( "P_TypeSlot", jint( it.slot_state[ 0 ] ) );
			r.set( "B_TypeSlot", jint( it.slot_state[ 1 ] ) );
			r.set( "T_TypeSlot", jint( it.slot_state[ 2 ] ) );
			inv.push( std::move( r ) );
		}
		a.set( "CBT_UserInventory", std::move( inv ) );

		json::value store = json::value::make_array();
		for ( const auto& s : acc->inbox )
		{
			json::value r = json::value::make_object();
			r.set( "UserStoreSeqNo", jint( s.store_seq ) );
			r.set( "ProductID", jint( s.product_id ) );
			r.set( "GiftType", jint( s.gift_type ) );
			r.set( "ConfirmType", jint( s.confirm ) );
			r.set( "SendNickname", jstr( to_utf8( s.sender ) ) );
			r.set( "Message", jstr( to_utf8( s.message ) ) );
			r.set( "RecvDate", jdate( s.recv_date ) );
			r.set( "enddate", jdate( s.end_date ) );
			store.push( std::move( r ) );
		}
		a.set( "CBT_UserStore", std::move( store ) );

		a.set( "CBT_UserEquipItems", equip_page_to_json( acc->equip, 0, true ) );
		a.set( "CBT_UserEquipItems_OFCR", equip_page_to_json( acc->equip, 1, false ) );
		if ( acc->fake_rank_emblem || acc->fake_nation_emblem )
		{
			json::value fm = json::value::make_object();
			fm.set( "RankEmblem", jint( acc->fake_rank_emblem ) );
			fm.set( "RankEnddate", jdate( acc->fake_rank_end ) );
			fm.set( "NationEmblem", jint( acc->fake_nation_emblem ) );
			fm.set( "NationEnddate", jdate( acc->fake_nation_end ) );
			a.set( "CBT_UserFakeMark", std::move( fm ) );
		}
		if ( acc->name_bg_emblem >= 0 )
		{
			json::value bg = json::value::make_object();
			bg.set( "Emblem", jint( acc->name_bg_emblem ) );
			bg.set( "Background", jint( acc->name_bg_background ) );
			bg.set( "Enddate", jdate( acc->name_bg_end_date ) );
			a.set( "CBT_User_NickName_Background", std::move( bg ) );
		}
		accounts.push( std::move( a ) );
	}
	root.set( "accounts", std::move( accounts ) );

	return write_file_atomic( this->path_, json::dump( root, 1 ) + "\n" );
}

auto c_state::find_account( const std::u16string& name ) -> account_t*
{
	for ( auto& a : this->accounts_ )
	{
		if ( a->account == name )
		{
			return a.get();
		}
	}
	return nullptr;
}

auto c_state::account( const std::u16string& name ) -> account_t&
{
	if ( account_t* a = this->find_account( name ) )
	{
		return *a;
	}
	auto acc = std::make_unique< account_t >();
	acc->account = name;
	acc->uid     = this->next_uid_++;
	this->accounts_.push_back( std::move( acc ) );
	return *this->accounts_.back();
}

auto c_state::gacha_turn( std::uint32_t gacha_class ) const -> std::int64_t
{
	auto it = this->gacha_turns_.find( gacha_class );
	return it != this->gacha_turns_.end() ? static_cast< std::int64_t >( it->second ) : -1;
}

auto c_state::set_gacha_turn( std::uint32_t gacha_class, std::uint32_t turn ) -> void
{
	this->gacha_turns_[ gacha_class ] = turn;
}

auto c_state::seed_gacha_turns( const std::map< std::uint32_t, std::uint32_t >& turns ) -> void
{
	// a new state starts from the BR CBT_GachaTurn rows (the DB the turns lived in)
	if ( this->gacha_seeded_ )
	{
		return;
	}
	for ( const auto& [ cls, turn ] : turns )
	{
		this->gacha_turns_.emplace( cls, turn );
	}
	this->gacha_seeded_ = true;
}

}
