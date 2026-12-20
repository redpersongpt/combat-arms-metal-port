#include "pch.hpp"
#include "auth.hpp"
#include "protocol_base.hpp"
#include "client_lobby.hpp"

// defaults (127.0.0.1:10002, plan K4) live in config.hpp and can be overridden from the CLI

cae::c_auth::c_auth() :
	c_connection{}
{
	this->create( config().bind_ip, config().auth_port );
}

cae::c_auth::~c_auth()
{}

auto cae::c_auth::authenticate( c_client* client, c_server* server ) -> bool
{
	CAE_INFO( "Authenticating . . ." );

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
		const bool result = client->process_protocols( [ client, server ] ( const c_protocol& protocol ) -> bool
		{
			return client->handle_ca( server, protocol );
		} );
		
		if ( result )
		{
			if ( client->get_last_protocol() == CAR_SERVER_SELECT )
			{
				client->wait_disconnect();

				break;
			}
		}

		else
		{
			client->force_disconnect();

			break;
		}
	}

	return client->is_authenticated() && client->is_created();
}
