#include "pch.hpp"
#include "client.hpp"
#include "server.hpp"
#include "clock.hpp"

namespace {

// COVER_MARK: the user's own camouflage emblems in the user lists that carry them
template< typename T >
auto set_fake_marks( T& user, const cae::account_t* a, std::int64_t now ) -> void
{
	if constexpr ( requires { user.rank_emblem; user.nation_emblem; } )
	{
		user.rank_emblem   = a ? a->fake_rank( now ) : 0;
		user.nation_emblem = a ? a->fake_nation( now ) : 0;
	}
}

}

static constexpr std::u16string_view DEFAULT_ACCOUNT   = u"admin";
static constexpr std::u16string_view DEFAULT_PASSWORD  = u"admin";

static constexpr std::uint32_t     DEFAULT_CID       = 0xCAE0'0000;
static constexpr std::uint32_t     DEFAULT_UID       = 0xCAE0'0001;

static constexpr std::uint32_t     DEFAULT_EXP       = 26'765'199;
static constexpr std::uint32_t     DEFAULT_CASH_RANK = 6;

// cbp_character_create: the money of a new character (wallet = normal)
static constexpr std::int64_t      NEW_CHARACTER_MONEY = 2000;

cae::c_client::c_client() :
	c_connection{},
	protocols{}
{
	this->buffer.resize( 0x8000 );
	this->protocols.reserve( 10 );
}

auto cae::c_client::reset_stream() -> void
{
	this->protocols.clear();
	this->pending.clear();
	this->consumed      = 0;
	this->last_protocol = 0;
}

auto cae::c_client::populate_protocols() -> bool
{
	// CMsge MAX_MSG_LENGTH: the client never sends a bigger message body
	static constexpr std::uint32_t MAX_MESSAGE_BODY = 4096 * 8;

	try
	{
		this->protocols.clear();

		//
		// drop the messages handled in the previous round
		//
		this->pending.erase( this->pending.begin(), this->pending.begin() + this->consumed );
		this->consumed = 0;

		while ( true )
		{
			//
			// complete messages: MSGHEAD { id, size } + size bytes. TCP may split or merge them;
			// the Windows build only looked at what a single recv() returned.
			//
			std::size_t offset = 0;

			while ( this->pending.size() - offset >= sizeof( i_protocol ) )
			{
				const auto* head = reinterpret_cast< const i_protocol* >( this->pending.data() + offset );

				if ( head->size > MAX_MESSAGE_BODY )
				{
					CAE_ERROR( "Message {} announces a {} byte body (MAX_MSG_LENGTH {})", head->name(), head->size, MAX_MESSAGE_BODY );

					this->force_disconnect();

					return false;
				}

				const std::size_t total = sizeof( i_protocol ) + head->size;

				if ( this->pending.size() - offset < total )
				{
					break;
				}

				this->protocols.emplace_back( reinterpret_cast< c_protocol* >( this->pending.data() + offset ) );

				offset += total;
			}

			if ( !this->protocols.empty() )
			{
				this->consumed      = offset;
				this->last_protocol = this->protocols.back()->id;

				return true;
			}

			//
			// a peer that leaves a message unfinished for a second is dropped (the Windows build
			// dropped anything shorter than a header at once)
			//
			if ( !this->pending.empty() && !this->wait_readable( 1000 ) )
			{
				CAE_ERROR(
					"Incomplete message: {}",
					fmt::join_hex(
						this->pending.begin(),
						this->pending.begin() + std::min< std::size_t >( this->pending.size(), 64 ),
						", "
					)
				);

				this->force_disconnect();

				return false;
			}

			const std::int32_t bytes_received = this->recv();

			if ( !this->is_connected() || bytes_received <= 0 )
			{
				return false;
			}

			this->pending.insert( this->pending.end(), this->buffer.begin(), this->buffer.begin() + bytes_received );
		}
	}
	catch ( const std::exception& e )
	{
		CAE_FATAL( "Populate protocols: {}", e.what() );

		return false;
	}
}

auto cae::c_client::process_protocols( std::function<bool( const c_protocol& )> f ) -> bool
{
	try
	{
		for ( const auto& protocol : protocols )
		{
			if ( ( protocol->size + sizeof( i_protocol ) ) < sizeof( c_protocol ) )
			{
				CAE_ERROR(
					"Protocol too small, id: {} | size: {}",
					protocol->name(),
					protocol->size
				);

				return false;
			}

			if ( !f( *protocol ) )
			{
				return false;
			}
		}

		return true;
	}
	catch ( const std::exception& e )
	{
		CAE_FATAL(
			"Process protocols: {}",
			e.what()
		);

		return false;
	}
}

auto cae::c_client::send_bump() -> void
{
	const c_protocol pl = {};

	if ( !c_connection::send( &pl, sizeof( pl ) ) )
	{
		CAE_THROW(
			"Unable to send bump!!!"
		);
	}
}

auto cae::c_client::wait_disconnect() -> void
{
	//
	// After CAR_SERVER_SELECT the game closes the auth connection and
	// reconnects to the lobby port. The Windows build threw unless recv()
	// returned 0 with WSAECONNRESET; on POSIX a graceful close (0) or a
	// reset (-1/ECONNRESET) are both treated as the expected disconnect.
	//
	const std::int32_t result = this->recv();
	const int          err    = errno;

	if ( result > 0 )
	{
		CAE_WARN( "Remote connection: sent {} unexpected bytes instead of disconnecting", result );
	}
	else if ( result == SOCKET_ERROR && err != ECONNRESET && err != 0 )
	{
		CAE_WARN( "Remote connection: {}", std::system_category().message( err ) );
	}

	this->destroy();
}

auto cae::c_client::send_packet() -> bool
{
	return c_connection::send( this->packet.data(), this->packet.size() );
}

auto cae::c_client::handle_ca( c_server* server, const c_protocol& protocol ) -> bool
{
	CAE_TRACE(
		"Processing: {}",
		protocol.name()
	);

	switch ( protocol.id )
	{
	case CA_NAUTH:
	{
		if ( !protocol.has_body< ca_nauth_ex >() )
		{
			CAE_WARN( "{}: {} byte body, CA_NAuthEx has {}", protocol.name(), protocol.size, sizeof( ca_nauth_ex ) - sizeof( i_protocol ) );
		}

		const auto& nauth = protocol.as< ca_nauth_ex >();

		const std::u16string_view w_account  = bounded_view( nauth.nexon_id );
		const std::u16string_view w_password = bounded_view( nauth.password );

		CAE_DEBUG( "CA_NAUTH account='{}' password length={}", to_utf8( w_account ), w_password.size() );

		const bool password_ok = !config().strict_password || w_password == DEFAULT_PASSWORD;

		if ( w_account == DEFAULT_ACCOUNT && password_ok )
		{
			this->authenticated = true;
			this->account       = w_account;
			this->cid           = DEFAULT_CID;
			this->uid           = DEFAULT_UID;
			this->type          = client_type::master;

			this->exp           = DEFAULT_EXP;
			this->cash_rank     = DEFAULT_CASH_RANK;

			this->acct          = &g_state.account( this->account );

			// REASONS
			// 3, 30 - CREATE NICKNAME
			// 3, 37 - ACCOUNT BANNED
			// 3, 52, PI 30099 - PRE BETA ACCOUNT
			// 3, 52, PI 30004 - TERMS OF USE
			// 3, 52, PI 30022 - SERVICE AREA
			// 3, 140 - ACCOUNT BANNED TEMPORARY
			// 5, 1 - Invalid Argument
			// 5, 2 - Invalid Passport
			// 5, 3 - Time Out
			// 5, 8 - ?
			// 5, N - ?

			static constexpr auto H_REASON = 3;
			static constexpr auto L_REASON = 30;

			auto response = this->make_response< car_nauth >();

			//
			// account -> nexon
			//
			std::memcpy(
				response->nexon_id.data(),
				w_account.data(),
				w_account.size() * sizeof( char16_t )
			);

			response->uid         = this->uid;
			response->client_type = this->type;

			response->exp         = this->exp;
			response->nx_rank     = this->cash_rank;

			if ( !this->acct->created )
			{
				//
				// CDBProcess::R_CharacterExist, m_dwExist == 0: CREATE NICKNAME
				//
				response->result = 0;
				response->make_reason( H_REASON, L_REASON );

				CAE_INFO( "Client account authenticated!" );

				return this->send( response.get() );
			}

			//
			// m_dwExist == 1: the character of the stored state - CAR_NAuth (result 1), then the
			// server list (CUserProcess::SendServerList after the session is created)
			//
			this->created = true;
			this->w_name  = this->acct->nickname;
			this->name    = to_utf8( this->w_name );
			this->face    = this->acct->face;

			response->result = 1;
			response->reason = 0;

			CAE_INFO( "Client account authenticated, character '{}' (stored state)", this->name );

			if ( !this->send( response.get() ) )
			{
				return false;
			}

			auto list = this->make_response< ac_server_list >();

			list->success = true;
			list->servers[ list->num_servers++ ] = server->get_server_info();

			return this->send( list.get() );
		}

		else
		{
			CAE_WARN( "{} - Invalid login data", protocol.name() );

			auto response_error = this->make_response< car_error_msg >();

			if ( w_account != DEFAULT_ACCOUNT )
			{
				response_error->set_error_msg( u"Wrong ID." );
			}

			else
			{
				response_error->set_error_msg( u"Wrong password." );
			}

			return this->send( response_error.get() );
		}
	}
	case CA_CHARCREATE:
	{
		if ( this->authenticated && !this->created )
		{
			//
			// send char create
			//
			{
				auto response = this->make_response< car_char_create >();

				response->uid         = this->uid;
				response->client_type = this->type;

				if ( !this->send( response.get() ) )
				{
					return false;
				}
			}

			//
			// send server list
			//
			{
				auto response = this->make_response< ac_server_list >();

				response->success = true;
				response->servers[ response->num_servers++ ] = server->get_server_info();

				if ( !this->send( response.get() ) )
				{
					return false;
				}
			}

			//
			// setup client info
			//
			{
				// keep at most 16 chars so the NUL terminator always fits the 17-char wire arrays
				const auto view = bounded_view( protocol.as< ca_char_create >().char_name );
				this->create_character( view.substr( 0, std::min< std::size_t >( view.size(), 16 ) ),
					protocol.as< ca_char_create >().face );
			}

			CAE_INFO( "Client account created!" );

			return true;
		}

		else
		{
			if ( !this->authenticated )
			{
				CAE_ERROR( "{} - Client not authenticated", protocol.name() );
			}

			if ( this->created )
			{
				CAE_ERROR( "{} - Client already created", protocol.name() );
			}

			return false;
		}
	}
	case CA_NAMEDUPLE:
	{
		if ( this->authenticated && !this->created )
		{
			return this->send( CAR_NAMEDUPLE );
		}

		else
		{
			if ( !this->authenticated )
			{
				CAE_ERROR( "{} - Client not authenticated", protocol.name() );
			}

			if ( this->created )
			{
				CAE_ERROR( "{} - Client already created", protocol.name() );
			}

			return false;
		}
	}
	case CA_CRCCHECK:
	{
		return this->send( CAR_CRCCHECK );
	}
	case CA_SERVER_SELECT:
	{
		if ( this->authenticated && this->created )
		{
			CAE_TRACE( "Sending last protocol" );

			auto response = this->make_response<car_server_select>();

			response->session.server = 0;
			response->session.server_id = 0;
			response->session.session_id = 0;
			response->session.session_key = 0;

			if ( !this->send( response.get() ) )
			{
				return false;
			}

			auto& s_info = server->get_server_info();

			++s_info.user_num;

			if ( this->type == client_type::master )
			{
				++s_info.gm_num;
			}

			return true;
		}

		else
		{
			if ( !this->authenticated )
			{
				CAE_ERROR( "{} - Client not authenticated", protocol.name() );
			}

			if ( !this->created )
			{
				CAE_ERROR( "{} - Client not created", protocol.name() );
			}

			return false;
		}
	}
	default:
	{
		CAE_TRACE( "Skipping protocol: {}", protocol.name() );

		return true;
	}
	}
}

auto cae::c_client::handle_cl( class c_server* server, const c_protocol& protocol ) -> bool
{
	CAE_TRACE(
		"{}: {}",
		this->name,
		protocol.name()
	);

	if ( !this->logged )
	{
		if ( protocol.id == CL_CHAR_LOGIN )
		{
			if ( protocol.as< cl_char_login >().uid != this->uid || this->acct == nullptr )
			{
				CAE_ERROR( "{}: Invalid UID!", this->name );

				this->force_disconnect(); return false;
			}

			auto response = this->make_response< clr_char_login >();

			//
			// CDBProcess::R_CharLogin: server time and the versions of the shop lists
			// (CBT_TableVersion; the client asks for each list it has an older version of)
			//
			response->server_time                  = server->get_server_time();
			response->current_sell_back_price_no   = g_shop.version( "CBT_ItemInfo_SellBackPrice" );
			response->current_shop_view_no         = g_shop.version( "CBT_ProductInfo_ShopView" );
			response->current_gift_type_no         = g_shop.version( "CBT_ProductInfo_Gift" );
			response->current_product_price_no     = g_shop.version( "CBT_ProductInfo_Price" );
			response->current_hot_items_no         = g_shop.version( "CBT_ProductInfo_HotTag" );
			response->current_new_items_no         = g_shop.version( "CBT_ProductInfo_NewTag" );
			response->current_sale_items_no        = g_shop.version( "CBT_ProductInfo_SaleTag" );
			response->current_sale_block_no        = g_shop.version( "CBT_NXSale_Block" );
			response->current_sale_unlock_no       = g_shop.version( "CBT_NXSale_Unlock" );
			response->current_first_buy_product_no = g_shop.version( "CBT_ProductInfo_FirstBuy" );
			response->create_date                  = clock::to_filetime( this->acct->create_date );

			if ( !this->send( response.get() ) )
			{
				return false;
			}

			this->logged   = true;
			this->versions = {};

			CAE_INFO( "{}: Logged in! ({} inventory item(s), {} inbox product(s), wallet {}, inventory {})", this->name,
				this->acct->inventory.size(), this->acct->inbox.size(),
				config().wallet_unlimited ? "unlimited" : "normal", config().inventory_unlimited ? "unlimited" : "limited" );

			return true;
		}

		else
		{
			CAE_ERROR( "{}: (BUG?) Skipping protocol: {}", this->name, protocol.name() );

			return true;
		}
	}

	else
	{
		switch ( protocol.id )
		{
		//
		// shop, inventory and inbox (handlers/*.cpp)
		//
		case CL_SHOPVIEW:                     return this->on_shop_view( protocol );
		case CL_GIFTTYPE:                     return this->on_gift_type( protocol );
		case CL_HOTITEMS:                     return this->on_hot_items( protocol );
		case CL_NEWITEMS:                     return this->on_new_items( protocol );
		case CL_SALEITEMS:                    return this->on_sale_items( protocol );
		case CL_SELLBACK_PRICE:               return this->on_sell_back_price( protocol );
		case CL_PRODUCT_PRICE:                return this->on_product_price( protocol );
		case CL_SALE_BLOCK:                   return this->on_sale_block( protocol );
		case CL_SALE_UNLOCK:                  return this->on_sale_unlock( protocol );
		case CL_FIRST_BUY_PRODUCT:            return this->on_first_buy_product( protocol );
		case CL_LIMITED_SALE_DATA:            return this->on_limited_sale_data( protocol );
		case CL_LIMITED_SALE_VIEW:            return this->on_limited_sale_view( protocol );
		case CL_ONE_PLUS_ONE_INFO:            return this->on_one_plus_one_info( protocol );
		case CL_CHAR_ITEM_PURCHASE:           return this->on_item_purchase( protocol );
		case CL_CHAR_ITEM_GIFT:               return this->on_item_gift( protocol );
		case CL_CHAR_ITEM_GIFT_GP_COMMISSION: return this->on_gift_gp_commission( protocol );
		case CL_CHAR_CASH:                    return this->on_char_cash( protocol );
		case CL_SYNC_ITEM:                    return this->on_sync_item( protocol );
		case CL_CHAR_ITEM:                    return this->on_char_item( protocol );
		case CL_CHAR_EQUIP_INFO:              return this->on_char_equip_info( protocol );
		case CL_CHAR_ITEM_EQUIP:              return this->on_item_equip( protocol );
		case CL_CHAR_ITEM_RELEASE:            return this->on_item_release( protocol );
		case CL_CHAR_ITEM_EXPIRE:             return this->on_item_expire( protocol );
		case CL_CHAR_ITEM_PERIODFINISH:       return this->on_item_period_finish( protocol );
		case CL_EXTEND_ITEM:                  return this->on_extend_item( protocol );
		case CL_CHAR_INVENTORY_ITEM_USE:      return this->on_inventory_item_use( protocol );
		case CL_CHAR_STORE:                   return this->on_char_store( protocol );
		case CL_CHAR_STORE_ITEM_USE:          return this->on_store_item_use( protocol );
		case CL_SELL_INBOX_PRODUCT:           return this->on_sell_inbox_product( protocol );

		case CL_CHAR_INFO:
		{
			auto response = this->make_response< clr_char_info >();

			std::memcpy(
				response->nexon_id.data(),
				this->account.data(),
				this->account.size() * sizeof( char16_t )
			);

			std::memcpy(
				response->char_name.data(),
				this->w_name.data(),
				this->w_name.size() * sizeof( char16_t )
			);

			response->money   = this->gp();
			response->exp     = this->exp;
			response->nx_rank = this->cash_rank;

			std::memcpy(
				response->language_code.data(),
				u"EN",
				sizeof( u"EN" )
			);

			response->uid         = this->uid;
			response->create_date = clock::to_filetime( this->acct ? this->acct->create_date : 0 );
			response->face_type   = this->face;
			response->total_rank  = this->rank;
			// cbp_character_info: NickNameColor while ColorEndDate has not passed
			response->nick_name_color_id = this->acct ? this->acct->name_color( clock::now() ) : 0;
			// _Name_BG_: CBT_User_NickName_Background while its EndDate has not passed, else 0 / 0
			if ( this->acct )
			{
				std::tie( response->nick_name_emblem, response->nick_name_background ) = this->acct->name_bg( clock::now() );
				// COVER_MARK, cbp_user_fake_mark: the camouflage emblems (0 once their end date passed)
				const std::int64_t now = clock::now();
				response->rank_emblem     = this->acct->fake_rank( now );
				response->rank_enddate    = clock::to_filetime( this->acct->fake_rank_end ? this->acct->fake_rank_end : now );
				response->nation_emblem   = this->acct->fake_nation( now );
				response->nation_end_date = clock::to_filetime( this->acct->fake_nation_end ? this->acct->fake_nation_end : now );
			}

			return this->send( response.get() );
		}

		case CL_CHAR_LOGOUT:
		{
			return this->send( CLR_CHAR_LOGOUT );
		}

		case CL_MODE:
		{
			const auto& request = protocol.as< cl_mode >();

			auto response = this->make_response< clr_mode >();

			auto& count = response->count;
			auto& modes = response->modes;

			modes[ count++ ] = { 0x0, 0x14b7b, 0x0, 0x2, 0x0 };
			modes[ count++ ] = { 0x1, 0x1433b, 0x0, 0x2, 0x0 };
			modes[ count++ ] = { 0x2, 0x134399, 0x20000, 0x100000, 0x100000 };
			modes[ count++ ] = { 0x3, 0x1143b9, 0x0, 0x100000, 0x0 };
			modes[ count++ ] = { 0x4, 0x14719, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x5, 0x10111, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x6, 0x14b59, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x7, 0x14f3b, 0x0, 0x100, 0x0 };
			modes[ count++ ] = { 0x8, 0x147bb, 0x0, 0x2, 0x0 };
			modes[ count++ ] = { 0x9, 0x14b39, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0xa, 0x14f0b, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0xb, 0x30911, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0xc, 0x14389, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0xd, 0x40004, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0xe, 0x1433b, 0x0, 0x102, 0x0 };
			modes[ count++ ] = { 0xf, 0x14389, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x10, 0x14319, 0x0, 0x100, 0x0 };
			modes[ count++ ] = { 0x11, 0x10911, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x12, 0x40004, 0x40000, 0x0, 0x0 };
			modes[ count++ ] = { 0x13, 0x34fbb, 0x0, 0x2, 0x0 };
			modes[ count++ ] = { 0x14, 0x30991, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x15, 0x14339, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x16, 0x14f39, 0x800, 0x0, 0x0 };
			modes[ count++ ] = { 0x17, 0x14b19, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x18, 0x1473b, 0x400, 0x0, 0x0 };
			modes[ count++ ] = { 0x19, 0x40004, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x1a, 0x14fbb, 0x0, 0x0, 0x0 };
			// Desert Fox (0x1b), NEMEXIS Labs (0x25) and Dead Vacation (0x40): BR opened only COOP
			// (mode 2, 0x4) there; single play Fireteam (mode 18, 0x40000) is opened as well, so
			// every Fireteam map can be played alone (the client gives them a GMS_SCOP,
			// patches/GAME/Shared/GameRoomButeMgr.cpp.patch)
			modes[ count++ ] = { 0x1b, 0x40004, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x1c, 0x34339, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x1d, 0x3c3b9, 0x10080, 0x100, 0x100 };
			modes[ count++ ] = { 0x1e, 0x1000, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x1f, 0x10911, 100, 0x0, 0x0 };
			modes[ count++ ] = { 0x20, 0x1433b, 0x0, 0x2, 0x0 };
			modes[ count++ ] = { 0x21, 0x343b9, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x22, 0x40004, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x23, 0x14339, 0x10, 0x0, 0x0 };
			modes[ count++ ] = { 0x24, 0x1432b, 0x2, 0x2, 0x2 };
			modes[ count++ ] = { 0x25, 0x40004, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x26, 0x153a9, 0x1000, 0x0, 0x0 };
			modes[ count++ ] = { 0x28, 0x114319, 0x0, 0x100000, 0x0 };
			modes[ count++ ] = { 0x29, 0x1473b, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x2a, 0x11433b, 0x0, 100000, 0x0 };
			modes[ count++ ] = { 0x2b, 0x143b9, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x2c, 0x14399, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x2d, 0x114389, 0x200, 100000, 0x0 };
			modes[ count++ ] = { 0x2e, 0xc029, 0xc029, 0x0, 0x0 };
			modes[ count++ ] = { 0x2f, 0x14339, 0x0, 0x100, 0x0 };
			modes[ count++ ] = { 0x30, 0x40004, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x31, 0x329, 0x0, 0x100, 0x0 };
			modes[ count++ ] = { 0x32, 0x43bb, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x33, 0x14239, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x34, 0x180, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x35, 0x40004, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x36, 0x14339, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x37, 0x41, 0x40, 0x0, 0x0 };
			modes[ count++ ] = { 0x38, 0x143b9, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x39, 0x143b9, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x3a, 0x80000, 0x80000, 0x0, 0x0 };
			modes[ count++ ] = { 0x3b, 0x14339, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x3c, 0x14329, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x3d, 0x10911, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x3e, 0x143bb, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x3f, 0x143b9, 0x0, 0x0, 0x0 };
			modes[ count++ ] = { 0x40, 0x40004, 0x0, 0x0, 0x0 };

			response->current_mode_set_id = request.current_mode_set_id;
			response->current_mode_no = request.current_mode_no;

			return this->send( response.get() );
		}

		case CL_CHANNEL_USERLIST:
		{
			auto response = this->make_response< clr_channel_user_list >();

			auto& user = response->users[ response->count++ ];

			std::memcpy(
				user.char_name.data(),
				this->w_name.data(),
				this->w_name.size() * sizeof( char16_t )
			);

			user.cid = this->cid;
			user.uid = this->uid;

			user.client_type = this->type;
			user.exp         = this->exp;
			user.nick_name_color_id = this->acct ? this->acct->name_color( clock::now() ) : 0;
			set_fake_marks( user, this->acct, clock::now() );

			return this->send( response.get() );
		}

		case CL_CHANNEL_ENTER:
		{
			const auto& request = protocol.as< cl_channel_enter >();

			if ( request.uid != this->uid )
			{
				CAE_ERROR( "{} - Invalid UID", protocol.name() );

				return false;
			}

			//
			// CLR_CHANNEL_ENTER
			//
			{
				auto response = this->make_response< clr_channel_enter >();

				response->cid = this->cid;

				if ( !this->send( response.get() ) )
				{
					return false;
				}
			}

			//
			// LC_CHANNEL_ENTER
			//
			{
				auto response = this->make_response< lc_channel_enter >();

				auto& user = response->user;

				std::memcpy(
					user.char_name.data(),
					this->w_name.data(),
					this->w_name.size() * sizeof( char16_t )
				);

				user.cid = this->cid;
				user.uid = this->uid;

				user.client_type = this->type;
				user.exp         = this->exp;
				user.nick_name_color_id = this->acct ? this->acct->name_color( clock::now() ) : 0;
				set_fake_marks( user, this->acct, clock::now() );

				if ( !this->send( response.get() ) )
				{
					return false;
				}
			}

			this->in_channel = true;

			++server->get_channel_info().user_num;

			if ( this->type == client_type::master )
			{
				++server->get_channel_info().gm_num;
			}

			return true;
		}

		case CL_CHANNEL_LEAVE:
		{
			if ( !this->send( CLR_CHANNEL_LEAVE ) )
			{
				return false;
			}

			auto response = this->make_response< lc_channel_leave >();

			response->cid = this->cid;

			if ( !this->send( response.get() ) )
			{
				return false;
			}

			this->in_channel = false;

			--server->get_channel_info().user_num;

			if ( this->type == client_type::master )
			{
				--server->get_channel_info().gm_num;
			}

			return true;
		}

		case CL_CHANNEL_LIST:
		{
			auto response = this->make_response< clr_channel_list >();

			response->channels[ response->num_channels++ ] = server->get_channel_info();

			return this->send( response.get() );
		}

		case CL_CHANNEL_USER_INFO:
		{
			const auto& request = protocol.as< cl_channel_user_info >();

			if ( request.own_info != 1 && request.cid != this->cid )
			{
				CAE_ERROR( "{} - Invalid CID", protocol.name() );

				return false;
			}

			auto response = this->make_response< clr_channel_user_info >();

			response->own_info = request.own_info;

			auto& user = response->user;

			std::memcpy(
				user.char_name.data(),
				this->w_name.data(),
				this->w_name.size() * sizeof( char16_t )
			);

			user.cid = this->cid;
			user.uid = this->uid;

			user.client_type = this->type;
			user.exp         = this->exp;
			user.nick_name_color_id = this->acct ? this->acct->name_color( clock::now() ) : 0;
			set_fake_marks( user, this->acct, clock::now() );
			user.rank        = this->rank;

			return this->send( response.get() );
		}

		case CL_ROOM_CREATE:
		{
			if ( this->in_room )
			{
				CAE_ERROR( "Client already in room!" );

				return false;
			}

			const auto& request = protocol.as< cl_room_create >();

			// a client built without _SinglePlay sends the struct without m_bSinglePlay
			const bool single_play = protocol.has_body< cl_room_create >() && request.single_play;

			CAE_DEBUG( "CL_ROOM_CREATE body={} single_play={} mode={} map={}",
				protocol.size, single_play, request.game_mode, request.map_id );

			//
			// CUserProcess::SinglePlayRoomCreate answers with a default CLR_RoomCreate (result 1);
			// RID, room user key and _ROOM_VOICE_CHANNELS are left zero here. Multiplayer rooms are
			// not emulated and fail.
			//
			auto response = this->make_response< clr_room_create >();

			if ( !single_play )
			{
				response->result = 0;
				response->reason = 144;
			}

			if ( !this->send( response.get() ) )
			{
				return false;
			}

			if ( single_play )
			{
				this->in_room     = true;
				this->single_play = {};
			}

			return true;
		}

		case CL_ROOM_LEAVE:
		{
			if ( !this->in_room )
			{
				CAE_ERROR( "Client not in room!" );
				
				return false;
			}

			if ( !this->send( CLR_ROOM_LEAVE ) )
			{
				return false;
			}

			this->in_room     = false;
			this->single_play = {};

			return true;
		}

		case CL_GAMEROOM_RETURN:
		{
			//
			// CUserProcess::HCL_GameroomReturn -> RoomReturn. In a running single play game
			// (m_SinglePlayInfo.m_bInPlay) the server ends that game (ClearCurSinglePlayRoomInfo; no
			// ticket, no reward count, no log) and answers the default CLR_GameroomReturn (result 1).
			// The client sends it when it leaves a game without CL_SINGLE_PLAY_END: a start that
			// failed (CXMLScreenWaitingRoom::Update), the idle kick (CCBAPlayerMgr), the Esc exit of
			// a game it does not count as a single play (CCBAInterfaceMgr::GameExit).
			// Otherwise RoomReturn needs a multiplayer room: without a channel ERD_CHANNEL_INDEX,
			// without a RID (a single play room has none; multiplayer rooms are not emulated)
			// ERD_ROOM_INDEX, and HCL_GameroomReturn answers SendFailResponse.
			//
			const std::int32_t code = protocol.has_body< cl_gameroom_return >() ? protocol.as< cl_gameroom_return >().code : 0;

			if ( this->single_play.in_play )
			{
				CAE_DEBUG( "CL_GAMEROOM_RETURN code={}: single play game (mode {} map {}) ended",
					code, this->single_play.mode_id, this->single_play.map_id );

				this->single_play = {};

				return this->send( CLR_GAMEROOM_RETURN );
			}

			const auto detail = !this->in_channel ? erd_channel_index : erd_room_index;

			CAE_DEBUG( "CL_GAMEROOM_RETURN code={}: no game room, result 0, reason {:#x}",
				code, ( err_access << 16 ) | detail );

			return this->send_fail( CLR_GAMEROOM_RETURN, err_access, detail );
		}

		case CL_CHAT:
		{
			auto response = this->make_response< lc_chat >();

			response->cid = this->cid;
			response->char_name_length = this->w_name.size();
			response->nick_name_color_id = this->acct ? this->acct->name_color( clock::now() ) : 0;

			std::memcpy(
				response->char_name.data(),
				this->w_name.data(),
				this->w_name.size() * sizeof( char16_t )
			);

			std::u16string_view message = bounded_view( protocol.as< cl_chat >().message );

			// keep room for the terminator in lc_chat::message[121]
			message = message.substr( 0, std::min< std::size_t >( message.size(), response->message.size() - 1 ) );

			response->message_length = message.size();

			std::memcpy(
				response->message.data(),
				message.data(),
				message.size() * sizeof( char16_t )
			);

			return this->send( response.get() );
		}

		case CL_SERVER_LIST:
		{
			auto response = this->make_response< clr_server_list >();

			response->servers[ response->num_servers++ ] = server->get_server_info();

			return this->send( response.get() );
		}

		case CL_SINGLE_PLAY_START:
		{
			const auto& request = protocol.as< cl_single_play_start >();

			//
			// CUserProcess::SinglePlayRoomStart refuses a start outside a single play room
			// (ERD_SINGLE_PLAY_NOT_CREATE_ROOM) or while a game runs (ERD_SINGLE_PLAY_ALREADY_PLAY);
			// HCL_SinglePlayStart then answers SendFailResponse: result 0, reason ERR_ACCESS << 16 |
			// detail. Not emulated: the play info load (always loaded here), the room option check of
			// the mode manager and the ticket item check (the emulated inventory has no tokens).
			//
			if ( !this->in_room || this->single_play.in_play )
			{
				auto response = this->make_response( CLR_SINGLE_PLAY_START );

				response->result = 0;
				response->make_reason( err_access, !this->in_room ? erd_single_play_not_create_room : erd_single_play_already_play );

				CAE_WARN( "CL_SINGLE_PLAY_START {}: result 0, reason {:#x}",
					!this->in_room ? "outside a single play room" : "while a single play game runs", response->reason );

				return this->send( response.get() );
			}

			// remember the game and start the play clock
			this->single_play.in_play         = true;
			this->single_play.ticket_uitem_id = request.ticket_uitem_id;
			this->single_play.mode_id         = request.mode_id;
			this->single_play.map_id          = request.map_id;
			this->single_play.goal            = request.goal;
			this->single_play.max_player      = request.max_player;
			this->single_play.team            = request.team;
			this->single_play.started         = std::chrono::steady_clock::now();

			CAE_DEBUG( "CL_SINGLE_PLAY_START mode={} map={} goal={} max_player={} difficulty={} team={} ticket={:#x}",
				request.mode_id, request.map_id, request.goal, request.max_player, request.difficulty,
				request.team, request.ticket_uitem_id );

			return this->send( CLR_SINGLE_PLAY_START );
		}

		case CL_SINGLE_PLAY_END:
		{
			const auto& request  = protocol.as< cl_single_play_end >();
			auto        response = this->make_response< clr_single_play_end >();

			this->single_play_end( request, *response );

			CAE_DEBUG( "CL_SINGLE_PLAY_END end_state={} abuse={} play_time={} win_team={} kill={} -> result={} abuse={} time_record={} rank={} rewards={},{}",
				request.end_state, request.abuse, request.play_time, request.win_team, request.kill,
				response->result, response->abuse, response->time_record, response->rank,
				response->reward_item[ 0 ], response->tiket_reward_item[ 0 ] );

			return this->send( response.get() );
		}

		default:
		{
			CAE_TRACE( "({}) Skipping protocol: {}", this->name, protocol.name() );

			return true;
		}
		}
	}
}

auto cae::c_client::single_play_end( const cl_single_play_end& request, clr_single_play_end& response ) -> void
{
	//
	// CUserProcess::SinglePlayRoomEnd and CDBProcess::H_UserSinglePlayResult of the BR lobby
	// server (Source/src/Servers/server_UC/LobbyServer), without its database:
	//
	//  - no game: outside a single play room (ERD_SINGLE_PLAY_NOT_CREATE_ROOM) or without a running
	//    game (ERD_SINGLE_PLAY_NOT_PLAY) SinglePlayRoomEnd fails and HCL_SinglePlayEnd answers
	//    SendFailResponse: the zeroed struct with result 0, reason ERR_ACCESS << 16 | detail
	//  - the used ticket: the server keeps the CL_SinglePlayStart ticket (-1 = none) and resets it to
	//    0 when the item is not in the inventory; the emulated inventory has no single play tokens,
	//    so it is always 0 (the client looks it up and finds nothing, same as for -1)
	//  - abuse: a finished game (end state 1) that took less than the server's minimum time is
	//    marked E_GR_TIME_LOBBYSERVER_ERROR (47): Bot Deathmatch ((goal - 1) / max player) * 7 s,
	//    every other mode SINGLE_PLAY_ABUSE_TIME = 180 s (--single-play-min-time); a Bot Deathmatch
	//    that passes the check has its kills (and deaths) clamped to the goal
	//  - quit or abuse: abuse, ticket and remaining reward count only (the struct is zeroed)
	//  - finished: time record (SCOP: play time when won, BDM: play time per clamped kill), rank 0
	//    (no rank table) and no reward items (-1, the client's own "no reward" value)
	//  - every handled end clears the game (ClearCurSinglePlayRoomInfo)
	//
	static constexpr std::uint32_t MODE_BDM                    = 17;   // GAME_MODE, TypeDefine.h
	static constexpr std::uint32_t MODE_SCOP                   = 18;
	static constexpr std::uint32_t E_GR_TIME_LOBBYSERVER_ERROR = 47;
	const std::int64_t             SINGLE_PLAY_ABUSE_TIME      = config().single_play_min_time;  // 180 s

	auto& sp = this->single_play;

	if ( !this->in_room || !sp.in_play )
	{
		response.result = 0;
		response.make_reason( err_access, !this->in_room ? erd_single_play_not_create_room : erd_single_play_not_play );

		CAE_WARN( "CL_SINGLE_PLAY_END {}: result 0, reason {:#x}",
			!this->in_room ? "outside a single play room" : "without a running single play game", response.reason );

		return;
	}

	std::uint32_t abuse = request.abuse;
	std::uint32_t kill  = request.kill;

	const std::uint32_t used_ticket = 0;

	if ( abuse == 0 && request.end_state == 1 )
	{
		const auto played = std::chrono::duration_cast< std::chrono::seconds >(
			std::chrono::steady_clock::now() - sp.started ).count();

		if ( sp.mode_id == MODE_BDM )
		{
			// (int)( (m_dwGoal - 1) / m_dwMaxPlayer ) * 7 in 32-bit MSVC arithmetic (goal 0 wraps
			// to a negative minimum, i.e. never abuse); the server has no guard for 0 players
			const std::uint32_t q        = sp.max_player ? ( sp.goal - 1u ) / sp.max_player : 0u;
			const std::int32_t  min_time = static_cast< std::int32_t >( q * 7u );

			if ( played < min_time )
			{
				abuse = E_GR_TIME_LOBBYSERVER_ERROR;
			}
			else
			{
				// m_dwKill = min( m_dwKill, m_dwGoal ) (m_dwDeath too; the emulator does not use it)
				kill = std::min( kill, sp.goal );
			}
		}
		else if ( played < SINGLE_PLAY_ABUSE_TIME )
		{
			abuse = E_GR_TIME_LOBBYSERVER_ERROR;
		}
	}

	response.result               = 1;
	response.reason               = 0;
	response.used_ticket_uitem_id = used_ticket;
	response.remain_reward_count  = 0;

	if ( request.end_state != 1 || abuse != 0 )
	{
		response.abuse       = abuse;
		response.time_record = 0;
	}
	else
	{
		response.abuse = 0;

		if ( sp.mode_id == MODE_BDM )
		{
			response.time_record = kill ? request.play_time / kill : 0;
		}
		else if ( sp.mode_id == MODE_SCOP )
		{
			// success or success_spy
			const bool win = request.win_team == 2 || request.win_team == 7;

			response.time_record = win ? request.play_time : 0;
		}

		response.rank = 0;
		response.reward_item.fill( -1 );
		response.tiket_reward_item.fill( -1 );
	}

	sp = {};
}

auto cae::c_client::create_character( std::u16string_view name, std::uint32_t face ) -> void
{
	//
	// cbp_character_create: CBT_User (2000 GP), the six default items (defaultweapon 1..6, end
	// 2500-12-31 23:59:59) and CBT_UserEquipItems. The new-user extras of the procedure (grade 0
	// rewards and the starter package in the inbox, CBT_DefaultEquipmentItemForNewUser) belong to
	// the character creation of WP-LCORE (native/PLAN_SINGLEPLAYER.md L2) and are not done here.
	//
	auto& a = *this->acct;

	a.created     = true;
	a.nickname    = std::u16string{ name };
	a.face        = face;
	a.create_date = clock::now();
	a.money       = NEW_CHARACTER_MONEY;
	a.cash        = 0;
	a.prepaid     = 0;
	a.used_nx     = 0;
	a.equip       = equipment_t::make_default();

	if ( a.inventory.empty() )
	{
		static constexpr std::array< std::uint32_t, 6 > DEFAULT_ITEM_NO{ 20, 24, 0, 7, 4007, 7001 };

		for ( std::uint32_t k = 0; k < DEFAULT_ITEM_NO.size(); ++k )
		{
			inv_item_t it;
			it.uitem_id            = g_state.next_uitem_id();
			it.item_no             = DEFAULT_ITEM_NO[ k ];
			it.start_time          = a.create_date;
			it.end_time            = k_filetime_permanent;
			it.default_weapon_type = k + 1;
			if ( const auto* info = g_shop.item( it.item_no ) )
			{
				it.slot_state    = info->slot_state;
				it.function_info = { info->function_info, -1 };
			}
			a.inventory.push_back( it );
		}
	}

	this->w_name  = a.nickname;
	this->name    = to_utf8( this->w_name );
	this->face    = face;
	this->created = true;

	this->save_state();
}
