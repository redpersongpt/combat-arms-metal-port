#ifndef CAE_LOBBY_CONNECTION_HPP
#define CAE_LOBBY_CONNECTION_HPP

#include "socket.hpp"

namespace cae {

class c_connection : public socket {
public:
	c_connection();
	~c_connection();
public:
	auto force_disconnect() -> void;
	[[nodiscard]] auto is_connected() -> bool;
public:
	auto recv() -> std::int32_t;
	// true when data (or EOF) can be read within timeout_ms
	[[nodiscard]] auto wait_readable( int timeout_ms ) -> bool;
	auto send(
		const void* data,
		const std::uint32_t size
	) -> bool;
protected:
	std::vector<char> buffer;
};

}

#endif // !CAE_LOBBY_CONNECTION_HPP