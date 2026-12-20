#include "pch.hpp"
#include "app.hpp"
#include "auth.hpp"
#include "server.hpp"
#include "shop.hpp"
#include "user_state.hpp"

cae::c_app::c_app()
{
	#ifdef _WIN32
    WSADATA wsa;
    if(WSAStartup(MAKEWORD(2,2), &wsa)!=0)throw std::runtime_error("WSAStartup failed");
#endif
}

cae::c_app::~c_app()
{
	#ifdef _WIN32
    WSACleanup();
#endif
}

auto cae::c_app::run() -> std::int32_t
{
	std::int32_t exit_code = EXIT_FAILURE;

	try
	{
		CAE_TRACE( "{}", CAE_TITLE );
		CAE_INFO(
			"Config: bind={} auth-port={} lobby-port={} advertised-ip={} data={} state={} wallet={} inventory={} all-items-in-shop={}",
			config().bind_ip,
			config().auth_port,
			config().lobby_port,
			advertised_ip(),
			config().data_dir,
			config().state_file.empty() ? std::string{ "(memory)" } : config().state_file,
			config().wallet_unlimited ? "unlimited" : "normal",
			config().inventory_unlimited ? "unlimited" : "limited",
			config().all_items_in_shop ? "on" : "off"
		);

		//
		// the BR shop catalogue (data/master) and the user's state
		//
		g_shop.init( config().data_dir, config().all_items_in_shop );
		g_state.open( config().state_file );
		g_state.seed_gacha_turns( g_shop.initial_gacha_turns() );

		this->listen();

		exit_code = EXIT_SUCCESS;
	}
	catch ( const std::exception& e )
	{
		CAE_FATAL( "{}", e.what() );
	}

	return exit_code;
}

auto cae::c_app::listen() -> void
{
	//
	// The Windows build served exactly one client and then exited.
	// Here the same single-client flow is repeated forever so the game
	// can reconnect (e.g. after returning to the login screen).
	//
	std::uint32_t session = 0;

	while ( true )
	{
		++session;

		try
		{
			CAE_TRACE(
				"CREATING AUTH SERVER . . ."
			);

			auto auth   = std::make_unique< c_auth >();

			CAE_TRACE(
				"CREATING LOBBY SERVER . . ."
			);

			auto server = std::make_unique< c_server >();

			CAE_INFO(
				"[#{}] Waiting for connection ({}:{}) . . .",
				session,
				config().bind_ip,
				config().auth_port
			);

			auto client = std::make_unique< c_client >();

			//
			// wait/accept new client
			//
			auth->accept_to( *client );

			CAE_INFO(
				"Client accepted ({}:{})",
				client->get_ip(),
				client->get_port()
			);

			//
			// process authentication protocols
			//
			if ( auth->authenticate( client.get(), server.get() ) )
			{
				//
				// stop listening
				//
				auth->force_disconnect();

				CAE_INFO(
					"Waiting for connection to lobby ({}:{}) . . .",
					config().bind_ip,
					config().lobby_port
				);

				//
				// accept client into lobby
				//
				server->accept_to( *client );

				CAE_INFO(
					"Client accepted ({}:{})",
					client->get_ip(),
					client->get_port()
				);

				//
				// stop listening
				//
				server->force_disconnect();

				//
				// process lobby protocols
				//
				server->lobby( client.get() );
			}

			else
			{
				CAE_ERROR( "Client authentication failed!" );
			}
		}
		catch ( const std::exception& e )
		{
			CAE_FATAL( "{}", e.what() );

			// avoid a hot loop if e.g. the port cannot be bound
			std::this_thread::sleep_for( std::chrono::seconds( 1 ) );
		}

		CAE_INFO( "Session ended, ready for a new client." );
	}
}
