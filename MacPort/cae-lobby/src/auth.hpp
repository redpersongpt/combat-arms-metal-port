#ifndef CAE_LOBBY_AUTH_HPP
#define CAE_LOBBY_AUTH_HPP

#include "connection.hpp"
#include "client.hpp"
#include "server.hpp"

namespace cae {

class c_auth final : public c_connection {
public:
	c_auth();
	~c_auth();
public:
	auto authenticate( c_client* client, c_server* server ) -> bool;
};

}

#endif // !CAE_LOBBY_AUTH_HPP