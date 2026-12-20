#include "pch.hpp"
#include "server.hpp"
#include "protocol_base.hpp"
#include "client_lobby.hpp"

// defaults (127.0.0.1:27016) now live in config.hpp and can be overridden from the CLI

static constexpr std::u16string_view DEFAULT_SERVER_NAME     = u"SERVER";
static constexpr std::int32_t      DEFAULT_SERVER_STATE    = 1;		// 0=checking, 1=checking, 2=low
static constexpr std::int32_t      DEFAULT_SERVER_MAX_GM   = 10;
static constexpr std::int32_t      DEFAULT_SERVER_MAX_USER = 10;

static constexpr std::u16string_view DEFAULT_CHANNEL_NAME     = u"CHANNEL";
static constexpr std::int32_t      DEFAULT_CHANNEL_STATE    = 1;	// 0=checking, 1=checking, 2=low
static constexpr std::int32_t      DEFAULT_CHANNEL_MAX_GM   = 10;
static constexpr std::int32_t      DEFAULT_CHANNEL_MAX_USER = 10;
static constexpr std::uint32_t     DEFAULT_CHANNEL_ROOM_USER_LIMIT = 16;	// MAX_USER_NUM_PER_ROOM

cae::c_server::c_server() :
	c_connection{},
	s_info{},
	c_info{},
	time{}
{
	this->create( config().bind_ip, config().lobby_port );

	//
	// SERVER INFO
	//

	std::memcpy(
		this->s_info.server_name.data(),
		DEFAULT_SERVER_NAME.data(),
		DEFAULT_SERVER_NAME.size() * sizeof( char16_t )
	);

	//
	// IP the client connects to for the lobby (ASCII -> UTF-16, NUL padded)
	//
	{
		const std::string& lobby_ip = advertised_ip();
		const std::size_t  count    = std::min( lobby_ip.size(), this->s_info.server_ip.size() - 1 );

		std::transform( lobby_ip.begin(), lobby_ip.begin() + count, this->s_info.server_ip.begin(), [] ( const char ch ) -> char16_t
		{
			return static_cast< char16_t >( static_cast< unsigned char >( ch ) );
		} );
	}

	this->s_info.server_port   = config().lobby_port;

	this->s_info.server_state  = DEFAULT_SERVER_STATE;
	this->s_info.max_gm_num    = DEFAULT_SERVER_MAX_GM;
	this->s_info.max_user_num  = DEFAULT_SERVER_MAX_USER;

	//
	// CHANNEL INFO
	//

	std::memcpy(
		this->c_info.channel_name.data(),
		DEFAULT_CHANNEL_NAME.data(),
		DEFAULT_CHANNEL_NAME.size() * sizeof( char16_t )
	);

	this->c_info.channel_state = DEFAULT_CHANNEL_STATE;
	this->c_info.max_gm_num    = DEFAULT_CHANNEL_MAX_GM;
	this->c_info.max_user_num  = DEFAULT_CHANNEL_MAX_USER;

	// BR _CHANNEL_PROPERTY: the lobby server's default is ChannelDefaultRoomUserLimit =
	// MAX_USER_NUM_PER_ROOM (LobbyServer/main/Profile.cpp); the client caps room sizes with it
	this->c_info.channel_property.room_user_limit = DEFAULT_CHANNEL_ROOM_USER_LIMIT;

	::GetSystemTime( &this->time );
}

cae::c_server::~c_server()
{}

auto cae::c_server::lobby( c_client* client ) -> void
{
	CAE_INFO( "Listening to lobby . . ." );

	// a new connection: bytes left over from the auth connection must not prefix the lobby stream
	client->reset_stream();

	while ( true )
	{
		//
		// prepare all protocols
		//
		if ( !client->populate_protocols() )
		{
			break;
		}

		//
		// process each protocol
		//
		const bool result = client->process_protocols( [ this, client ] ( const c_protocol& protocol ) -> bool
		{
			return client->handle_cl( this, protocol );
		} );

		if ( !result )
		{
			client->force_disconnect();

			break;
		}
	}

	CAE_WARN( "({}) Disconnected!", client->get_name() );
}