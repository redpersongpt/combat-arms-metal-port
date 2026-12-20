#ifndef CAE_LOBBY_SOCKET_HPP
#define CAE_LOBBY_SOCKET_HPP

namespace cae {

class socket {
public:
	socket();
	~socket();
public:
	[[ nodiscard ]] auto has() const noexcept -> bool;
	[[ nodiscard ]] auto is_ipv4() const noexcept -> bool;

	[[ nodiscard ]] auto get_ip() const -> std::string_view;
	[[ nodiscard ]] auto get_port() const -> std::string_view;
public:
	auto accept_to( socket& sock ) -> void;
protected:
	auto create( const std::string_view host_ip,
				 const std::uint16_t host_port ) -> void;
	auto destroy() -> void;
protected:
	SOCKET       s;
	sockaddr_in  addr;
	socklen_t    addrlen;
	std::string  ip;
	std::string  port;
};

}

#endif // !CAE_LOBBY_SOCKET_HPP