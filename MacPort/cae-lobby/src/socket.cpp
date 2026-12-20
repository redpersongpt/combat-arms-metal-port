#include "pch.hpp"
#include "socket.hpp"

static constexpr auto DEFAULT_FAMILY  = AF_INET;
static constexpr auto MAX_CONNECTIONS = 1;

cae::socket::socket() :
	s{ INVALID_SOCKET },
	addr{},
	addrlen{ sizeof( sockaddr_in ) }
{}

cae::socket::~socket()
{
	this->destroy();
}

auto cae::socket::accept_to( socket& sock ) -> void
{
	if ( sock.has() )
	{
		CAE_THROW( "Already accepted socket" );
	}

	do
	{
		sock.addrlen = sizeof( sock.addr );
		sock.s = ::accept( this->s, reinterpret_cast< sockaddr* >( &sock.addr ), &sock.addrlen );
	}
	while ( sock.s == INVALID_SOCKET && errno == EINTR );

	#ifndef _WIN32
	if ( sock.has() )
	{
		// never raise SIGPIPE when the game client vanishes mid-send
		const int one = 1;
		::setsockopt( sock.s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof( one ) );
	}

#endif
	if ( !sock.has() )
	{
		CAE_THROW(
			"::accept: {}",
			std::system_category().message(
				::WSAGetLastError()
			)
		);
	}

	// MAKE IP
	std::array<char, INET_ADDRSTRLEN> bytes{};
	if ( ::inet_ntop( sock.addr.sin_family, &( sock.addr.sin_addr ), bytes.data(), bytes.size() ) == nullptr )
	{
		CAE_THROW(
			"::inet_ntop: {}",
			std::system_category().message(
				::WSAGetLastError()
			)
		);
	}

	sock.ip   = bytes.data();
	sock.port = fmt::format( "{:d}", ntohs( sock.addr.sin_port ) );

	CAE_TRACE( "Socket accepted: {}:{}", sock.ip, sock.port );

	if ( !sock.is_ipv4() )
	{
		CAE_THROW( "Only ipv4 connection is supported" );
	}
}

void cae::socket::create( const std::string_view host_ip, const std::uint16_t host_port )
{
	if ( this->has() )
	{
		CAE_THROW( "Socket already created" );
	}

	//
	// ipv4 + tcp
	//
	this->s = ::socket(
		AF_INET,
		SOCK_STREAM,
		IPPROTO_TCP
	);

	if ( !this->has() )
	{
		CAE_THROW(
			"::socket: {}",
			std::system_category().message(
				::WSAGetLastError()
			)
		);
	}

	{
		// allow immediate re-bind after a restart (TIME_WAIT)
		const int one = 1;
		if ( ::setsockopt( this->s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof( one ) ) == SOCKET_ERROR )
		{
			CAE_WARN( "setsockopt(SO_REUSEADDR): {}", std::system_category().message( errno ) );
		}
	}

	if ( ::inet_pton( DEFAULT_FAMILY, host_ip.data(), &this->addr.sin_addr) != 1 )
	{
		CAE_THROW(
			"::inet_pton: {}",
			std::system_category().message(
				::WSAGetLastError()
			)
		);
	}

	this->addr.sin_family = DEFAULT_FAMILY;
	this->addr.sin_port = htons( host_port );

	this->ip   = host_ip;
	this->port = fmt::format( "{:d}", host_port );

	CAE_TRACE( "Socket created: {}:{}", this->ip, this->port );

	if ( ::bind( this->s, reinterpret_cast< const sockaddr* >( &this->addr ), sizeof( this->addr ) ) == SOCKET_ERROR )
	{
		CAE_THROW(
			"::bind({}:{}): {}",
			this->ip,
			this->port,
			std::system_category().message(
				::WSAGetLastError()
			)
		);
	}

	if ( ::listen( this->s, MAX_CONNECTIONS ) == SOCKET_ERROR )
	{
		CAE_THROW(
			"::listen: {}",
			std::system_category().message(
				::WSAGetLastError()
			)
		);
	}

	CAE_TRACE( "Socket listening (MAX_CON: {})", MAX_CONNECTIONS );
}

void cae::socket::destroy()
{
	if ( this->has() )
	{
		::shutdown( this->s, SD_BOTH );
		::closesocket( this->s );

		this->s       = INVALID_SOCKET;
		this->addr    = {};
		this->addrlen = sizeof( sockaddr_in );
		this->ip.clear();
		this->port.clear();

		CAE_TRACE( "Socket shutdown/close" );
	}
}

auto cae::socket::has() const noexcept -> bool
{
	return this->s != INVALID_SOCKET;
}

auto cae::socket::is_ipv4() const noexcept -> bool
{
	return this->addr.sin_family == AF_INET;
}

auto cae::socket::get_ip() const -> std::string_view
{
	return this->ip;
}

auto cae::socket::get_port() const -> std::string_view
{
	return this->port;
}