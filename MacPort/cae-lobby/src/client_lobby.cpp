#include "pch.hpp"
#include "client_lobby.hpp"

//
// Every reply goes out with the size the BR lobby/auth servers give it (Source/src/Servers/
// server_UC, _Send::Commit sends GetSize() bytes):
//   - the whole struct (Init(): SetSize( sizeof( *this ) )), also when m_nResult is 0
//     (CNetworkManager::SendFailResponse only changes result/reason), or
//   - for the structs with SetCount() / SetMessageSize(): everything before the trailing array plus
//     the used part of it.
// The original CAE skipped the body whenever result was 0 and trimmed several fixed-size structs
// (CAR_CharCreate, CLR_ChannelList, CLR_ServerList, CLR_RoomCreate); the client then read the rest
// of the struct from stale receive-buffer memory.
//

namespace {

template< typename T >
constexpr std::size_t body_offset = std::is_base_of_v< cae::c_response, T > ? sizeof( cae::c_response ) : sizeof( cae::c_protocol );

// writes the members of `self` after its c_protocol / c_response header, up to byte `end` of the struct
template< typename T >
auto write_fields( cae::c_packet& packet, const T& self, const std::size_t end = sizeof( T ) ) -> void
{
	packet.write(
		reinterpret_cast< const char* >( &self ) + body_offset< T >,
		static_cast< std::uint32_t >( end - body_offset< T > )
	);
}

// byte offset of a member inside its wire struct
template< typename T, typename M >
auto offset_of( const T& self, const M& member ) -> std::size_t
{
	return static_cast< std::size_t >( reinterpret_cast< const char* >( &member ) - reinterpret_cast< const char* >( &self ) );
}

// SetCount(): header + count elements of the trailing array
template< typename T, typename A >
auto write_counted( cae::c_packet& packet, const T& self, const A& array, const std::size_t count ) -> void
{
	const std::size_t n = std::min< std::size_t >( count, array.size() );

	write_fields( packet, self, offset_of( self, array ) + n * sizeof( typename A::value_type ) );
}

template< std::size_t N >
auto copy_truncate( std::array< char16_t, N >& dst, std::u16string_view src ) -> void
{
	// wcsncpy_s( dst, src, _TRUNCATE )
	dst.fill( u'\0' );
	const std::size_t n = std::min( src.size(), N - 1 );
	std::copy_n( src.begin(), n, dst.begin() );
}

}

auto cae::car_nauth::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::car_char_create::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::car_error_msg::set_language( std::u16string_view s ) -> void
{
	copy_truncate( this->language, s );
}

auto cae::car_error_msg::set_error_msg( std::u16string_view s ) -> void
{
	copy_truncate( this->error_msg, s );
}

auto cae::car_error_msg::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::ac_server_list::make( c_packet& packet ) -> void
{
	c_protocol::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::car_server_select::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_char_login::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_char_info::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_mode::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->modes, this->count );
	packet.make_size();
}

auto cae::clr_char_item::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->items, this->count );
	packet.make_size();
}

auto cae::clr_char_equip_info::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_char_item_purchase::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_char_store::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->items, this->count );
	packet.make_size();
}

auto cae::clr_char_store_item_use::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_char_inventory_item_use::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_set_fake_rank_mark::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_set_fake_nation_mark::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_sync_item::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_char_cash::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_shop_view::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->shop_view_product_id, this->count );
	packet.make_size();
}

auto cae::clr_channel_user_list::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->users, this->count );
	packet.make_size();
}

auto cae::clr_channel_enter::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_channel_list::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_channel_user_info::make( c_packet& packet ) -> void
{
	// m_dwCount is part of the header (the original CAE left it out, 4 bytes short)
	c_response::make( packet );
	write_counted( packet, *this, this->user_achieve_id, this->count );
	packet.make_size();
}

auto cae::clr_room_create::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_single_play_end::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_server_list::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::lc_channel_enter::make( c_packet& packet ) -> void
{
	c_protocol::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::lc_channel_leave::make( c_packet& packet ) -> void
{
	c_protocol::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_gift_type::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->gift_type_product_id, this->count );
	packet.make_size();
}

auto cae::clr_hot_items::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->hot_items_product_id, this->count );
	packet.make_size();
}

auto cae::clr_new_items::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->new_items_product_id, this->count );
	packet.make_size();
}

auto cae::clr_sale_items::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->sale_items_product_id, this->count );
	packet.make_size();
}

auto cae::clr_sell_back_price::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->sell_back_price, this->count );
	packet.make_size();
}

auto cae::clr_product_price::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->product_price, this->count );
	packet.make_size();
}

auto cae::clr_sale_block::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->blocked_item_category_id, this->count );
	packet.make_size();
}

auto cae::clr_sale_unlock::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->sale_unlock, this->count );
	packet.make_size();
}

auto cae::clr_first_buy_product::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->products, this->count );
	packet.make_size();
}

auto cae::clr_limited_sale_data::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->limited_sale, this->count );
	packet.make_size();
}

auto cae::clr_limited_sale_view::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_one_plus_one_info::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_counted( packet, *this, this->info, this->count );
	packet.make_size();
}

auto cae::clr_char_item_gift_gp_commission::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_extend_item::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_char_item_expire::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_sell_inbox_product::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::clr_char_item_period_finish::make( c_packet& packet ) -> void
{
	c_response::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::lc_iven_item_supply::make( c_packet& packet ) -> void
{
	c_protocol::make( packet );
	write_counted( packet, *this, this->items, this->count );
	packet.make_size();
}

auto cae::lc_item_gift_notice::make( c_packet& packet ) -> void
{
	c_protocol::make( packet );
	write_fields( packet, *this );
	packet.make_size();
}

auto cae::lc_chat::make( c_packet& packet ) -> void
{
	// LC_Chat::SetMessageSize( lstrlen( m_szMessage ) ): header + message incl. its NUL
	const std::size_t len = std::min< std::size_t >( this->message_length, this->message.size() - 1 );

	c_protocol::make( packet );
	write_fields( packet, *this, offset_of( *this, this->message ) + ( len + 1 ) * sizeof( char16_t ) );
	packet.make_size();
}
