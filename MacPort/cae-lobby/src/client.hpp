#ifndef CAE_LOBBY_CLIENT_HPP
#define CAE_LOBBY_CLIENT_HPP

#include "connection.hpp"
#include "client_lobby.hpp"
#include "protocol_base.hpp"
#include "shop.hpp"
#include "user_state.hpp"

#include <functional>

namespace cae {

// one inventory element of a product activation (DB_ActivateProduct_InventoryElement)
struct activation_element_t {
	std::uint32_t item_no        = 0;
	std::uint32_t is_used        = 1;            // m_dwDstyleType
	std::array< std::int32_t, 3 > slot_state = { -2, -2, -2 };
	std::uint32_t uitem_id       = 0xFFFFFFFFu;  // existing item (NullId = insert)
	std::int64_t  end_before     = 0;
	std::int64_t  end_after      = 0;
	std::uint32_t count_before   = 0;
	std::uint32_t count_after    = 0;
	std::uint32_t period         = 0;
	std::int32_t  function_info  = -1;           // m_dwFuntionInfo (cosmetic colour option)
	std::uint32_t consume_type   = 0;
};

// GachaPopElement (BroadcastServer)
struct gacha_pop_t {
	std::uint32_t member_item_no      = 0xFFFFFFFFu;   // ItemNo (to the inventory) or ProductID (to the inbox)
	std::uint32_t member_consume_type = 0;
	std::uint32_t member_period       = 0;
	bool          member_broadcast    = false;
};

class c_client final : public c_connection {
public:
	c_client();
public:
	[[nodiscard]] auto populate_protocols() -> bool;
	[[nodiscard]] auto process_protocols(std::function<bool(const c_protocol&)> f) -> bool;
	// forget the receive state of the previous connection (the same c_client is accepted first
	// on the auth port and then on the lobby port)
	auto reset_stream() -> void;
public:
	auto send_bump() -> void;
	auto wait_disconnect() -> void;
public:
	auto get_name() const -> std::string_view
	{
		return this->name;
	}
	auto is_authenticated() const noexcept -> bool
	{
		return this->authenticated;
	}
	auto is_created() const noexcept -> bool
	{
		return this->created;
	}
	auto get_last_protocol() const noexcept -> std::int32_t
	{
		return this->last_protocol;
	}
private:
	template< typename T, std::enable_if_t< std::is_base_of_v<c_protocol, T>, bool > = true >
	[[nodiscard]] auto make_response() -> std::unique_ptr<T>
	{
		auto response = std::make_unique<T>();

		response->id      = T::ID;
		response->body.id = T::ID;

		return response;
	}

	template< typename T = c_response, std::enable_if_t< std::is_base_of_v<c_protocol, T>, bool > = true >
	[[nodiscard]] auto make_response( const std::uint32_t id ) -> std::unique_ptr<T>
	{
		auto response = std::make_unique<T>();

		response->id      = id;
		response->body.id = id;

		return response;
	}

	template< typename T = c_response, std::enable_if_t< std::is_base_of_v<c_response, T>, bool > = true >
	[[nodiscard]] auto send() -> bool
	{
		auto response = this->make_response<T>( T::ID );

		response->make( this->packet );

		return this->send_packet();
	}

	template< typename T = c_response, std::enable_if_t< std::is_base_of_v<c_protocol, T>, bool > = true >
	[[nodiscard]] auto send( const std::uint32_t id ) -> bool
	{
		auto response = this->make_response<T>( id );

		response->make( this->packet );

		return this->send_packet();
	}

	template< typename T = c_response, std::enable_if_t< std::is_pointer_v<T> && std::is_base_of_v<c_protocol, std::remove_pointer_t<T>>, bool > = true >
	[[nodiscard]] auto send( const T response ) -> bool
	{
		if ( response == nullptr )
		{
			CAE_ERROR( "Cannot send packet, response is nullptr" );

			return false;
		}

		response->make( this->packet );

		return this->send_packet();
	}

	// CNetworkManager::SendFailResponse: the default struct with result 0 and the error record
	template< typename T, std::enable_if_t< std::is_base_of_v<c_response, T>, bool > = true >
	[[nodiscard]] auto send_fail( const std::int32_t code, const std::int32_t detail ) -> bool
	{
		auto response = this->make_response<T>();
		response->result = 0;
		response->make_reason( code, detail );
		return this->send( response.get() );
	}

	// the same for the bare Protocol + Response replies (CLR_CharItemEquip, CLR_CharItemGift, ...)
	[[nodiscard]] auto send_fail( const std::uint32_t id, const std::int32_t code, const std::int32_t detail ) -> bool
	{
		auto response = this->make_response( id );
		response->result = 0;
		response->make_reason( code, detail );
		return this->send( response.get() );
	}

	[[nodiscard]] auto send_packet() -> bool;
public:
	/**
	 * @brief Handle CA_* protocols
	 * @param server
	 * @return
	 */
	auto handle_ca( class c_server* server, const c_protocol& protocol ) -> bool;

	/**
	 * @brief Handle CL_* protocols
	 * @param server
	 * @return
	 */
	auto handle_cl( class c_server* server, const c_protocol& protocol ) -> bool;
private:
	auto single_play_end( const cl_single_play_end& request, clr_single_play_end& response ) -> void;

	// ---- character (client.cpp) ------------------------------------------------------------
	auto create_character( std::u16string_view name, std::uint32_t face ) -> void;

	// ---- wallet (handlers/purchase.cpp) -----------------------------------------------------
	auto gp() const -> std::uint32_t;                        // CUserContext::GetUserMoney
	auto nx_balance( std::uint32_t balance_type ) const -> std::uint32_t;
	auto spend_gp( std::uint32_t amount ) -> void;           // SubtractGP
	auto add_gp( std::uint32_t amount ) -> void;             // AddGP
	auto spend_nx( std::uint32_t balance_type, std::uint32_t amount ) -> void;
	auto send_cash() -> bool;                                // CLR_CharCash with the current balance
	auto save_state() -> void;

	// ---- shop lists (handlers/shop_lists.cpp) ----------------------------------------------
	auto on_shop_view( const c_protocol& protocol ) -> bool;
	auto on_gift_type( const c_protocol& protocol ) -> bool;
	auto on_hot_items( const c_protocol& protocol ) -> bool;
	auto on_new_items( const c_protocol& protocol ) -> bool;
	auto on_sale_items( const c_protocol& protocol ) -> bool;
	auto on_sell_back_price( const c_protocol& protocol ) -> bool;
	auto on_product_price( const c_protocol& protocol ) -> bool;
	auto on_sale_block( const c_protocol& protocol ) -> bool;
	auto on_sale_unlock( const c_protocol& protocol ) -> bool;
	auto on_first_buy_product( const c_protocol& protocol ) -> bool;
	auto on_limited_sale_data( const c_protocol& protocol ) -> bool;
	auto on_limited_sale_view( const c_protocol& protocol ) -> bool;
	auto on_one_plus_one_info( const c_protocol& protocol ) -> bool;

	// ---- purchases (handlers/purchase.cpp) --------------------------------------------------
	auto on_item_purchase( const c_protocol& protocol ) -> bool;
	auto on_item_gift( const c_protocol& protocol ) -> bool;
	auto on_gift_gp_commission( const c_protocol& protocol ) -> bool;
	auto on_char_cash( const c_protocol& protocol ) -> bool;
	auto on_sync_item( const c_protocol& protocol ) -> bool;

	// ---- inventory and equipment (handlers/inventory.cpp) ---------------------------------
	auto on_char_item( const c_protocol& protocol ) -> bool;
	auto on_char_equip_info( const c_protocol& protocol ) -> bool;
	auto on_item_equip( const c_protocol& protocol ) -> bool;
	auto on_item_release( const c_protocol& protocol ) -> bool;
	auto on_item_expire( const c_protocol& protocol ) -> bool;
	auto on_item_period_finish( const c_protocol& protocol ) -> bool;
	auto on_extend_item( const c_protocol& protocol ) -> bool;
	auto on_inventory_item_use( const c_protocol& protocol ) -> bool;
	template< typename Response >
	auto use_fake_mark( inv_item_t& item, std::uint32_t emblem, bool rank, std::int64_t now ) -> bool;   // COVER_MARK

	// ---- inbox (handlers/store.cpp) ---------------------------------------------------------
	auto on_char_store( const c_protocol& protocol ) -> bool;
	auto on_store_item_use( const c_protocol& protocol ) -> bool;
	auto on_sell_inbox_product( const c_protocol& protocol ) -> bool;

	// ---- product activation (product_activation.cpp) ---------------------------------------
	// CUserProcess::ActivateItem: one product node -> an inventory element (GP / EXP nodes only
	// add to *gp / *exp)
	auto activate_item( const detail::item_info_t& item, std::uint32_t consume_type, std::uint32_t period,
		std::uint32_t* gp, std::uint32_t* exp, std::vector< activation_element_t >& out, std::int32_t option = -1 ) -> void;
	// writes the elements into the inventory (the activation procedures + CCharacterInventory::AddItem);
	// returns the InventorySeqNo of each element
	auto apply_elements( const std::vector< activation_element_t >& elements, std::uint32_t product_id ) -> std::vector< std::uint32_t >;
	// BroadcastServer CLobbyProcess::_GachaPop
	auto gacha_pop( std::uint32_t gacha_item_no ) -> gacha_pop_t;
	// new inbox product (cbp____userstore_insert__out_id / _by_combatarms)
	auto add_inbox( std::uint32_t product_id, std::uint32_t gift_type, std::u16string_view sender, std::u16string_view message,
		std::uint32_t count ) -> std::uint32_t;
	auto check_item_count( const detail::product_t& product ) const -> bool;   // CheckItemCount
	auto has_monthly_pass() const -> bool;                                       // PASSIVE_EQUIP_MonthlyPass
	auto inventory_count() const -> std::uint32_t;
private:
	c_packet                   packet;

	bool                       authenticated = false;
	bool                       created       = false;
	bool                       logged        = false;

	account_t*                 acct          = nullptr;   // g_state

	std::u16string               account;
	std::u16string               w_name;
	std::string                name;

	std::uint32_t              uid           = 0;
	std::uint32_t              cid           = 0;
	client_type                type = client_type::user;
	std::uint32_t              face          = 0;
	std::uint32_t              rank = 65;
	std::int32_t               exp           = 0;
	std::uint32_t              cash_rank     = 0;

	bool                       in_server     = false;
	bool                       in_channel    = false;
	bool                       in_room       = false;

	// CUserContext::m_dw*No: the list versions this client has (CUserProcess::ShopView etc.)
	struct list_versions_t {
		std::uint32_t shop_view = 0, gift_type = 0, hot_items = 0, new_items = 0, sale_items = 0,
			sell_back_price = 0, product_price = 0, sale_block = 0, sale_unlock = 0;
	} versions;

	// CUserContext::m_SinglePlayInfo (what the emulator needs of it)
	struct single_play_t {
		bool                                  in_play         = false;
		std::uint32_t                         ticket_uitem_id = 0;
		std::uint32_t                         mode_id         = 0;
		std::uint32_t                         map_id          = 0;
		std::uint32_t                         goal            = 0;
		std::uint32_t                         max_player      = 0;
		std::uint32_t                         team            = 0;
		std::chrono::steady_clock::time_point started         = {};
	};
	single_play_t              single_play   = {};

	std::vector< c_protocol* > protocols;      // point into `pending`
	std::vector< char >        pending;        // received bytes not yet handled
	std::size_t                consumed      = 0;
	std::int32_t               last_protocol = 0;
};

}

#endif // !CAE_LOBBY_CLIENT_HPP
