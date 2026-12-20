#ifndef CAE_LOBBY_SERVER_HPP
#define CAE_LOBBY_SERVER_HPP

#include "connection.hpp"
#include "client.hpp"
#include "client_lobby.hpp"

namespace cae {

class c_server  final : public c_connection {
public:
	c_server();
	~c_server();
public:
	auto lobby( c_client* client ) -> void;
public:
	auto get_server_info() noexcept -> shared::server_info_t&
	{
		return this->s_info;
	}
	auto get_channel_info() noexcept -> shared::channel_info_t&
	{
		return this->c_info;
	}
	auto get_server_time() const noexcept -> const SYSTEMTIME&
	{
		return this->time;
	}
private:
	shared::server_info_t  s_info;
	shared::channel_info_t c_info;

	SYSTEMTIME             time;
};

}

#endif // !CAE_LOBBY_SERVER_HPP