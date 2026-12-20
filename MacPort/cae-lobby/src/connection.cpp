#include "pch.hpp"
#include "connection.hpp"

cae::c_connection::c_connection() :
	socket{},
	buffer{}
{}

cae::c_connection::~c_connection()
{
	this->buffer.clear();
	this->buffer.shrink_to_fit();
}

auto cae::c_connection::force_disconnect() -> void
{
	this->destroy();
}

auto cae::c_connection::is_connected() -> bool
{
	return this->has();
}

auto cae::c_connection::wait_readable( const int timeout_ms ) -> bool
{
	if ( !this->has() )
	{
		return false;
	}

	pollfd pfd{ this->s, POLLIN, 0 };
	int    r = 0;

	do
	{
		#ifdef _WIN32
        r = ::WSAPoll(&pfd,1,timeout_ms);
#else
        r = ::poll( &pfd, 1, timeout_ms );
#endif
	}
	while ( r < 0 && errno == EINTR );

	return r > 0;
}

auto cae::c_connection::recv() -> std::int32_t
{
	if ( !this->has() )
	{
		return SOCKET_ERROR;
	}

	std::int32_t bytes_received = SOCKET_ERROR;

	do
	{
		errno = 0;
		bytes_received = static_cast< std::int32_t >( ::recv( this->s, this->buffer.data(), this->buffer.size(), 0 ) );
	}
	while ( bytes_received == SOCKET_ERROR && errno == EINTR );

	switch ( bytes_received )
	{
	case SOCKET_ERROR:
		CAE_ERROR(
			"'recv' failed with reason: {}",
			std::system_category().message( ::WSAGetLastError() )
		);

		this->force_disconnect();

		break;
	case NOERROR:

		if ( ::WSAGetLastError() == ERROR_SUCCESS )
		{
			CAE_WARN( "Disconnected!" );
		}

		else
		{
			CAE_WARN(
				"Disconnected! Reason: {}",
				std::system_category().message( ::WSAGetLastError() )
			);
		}

		this->force_disconnect();

		break;
	default:
		break;
	}

	return bytes_received;
}

auto cae::c_connection::send(
	const void* data,
	const std::uint32_t size
) -> bool
{
	if ( !this->has() )
	{
		return false;
	}

	//
	// POSIX send() may write partially; loop until everything is out
	//
	const char*   ptr    = reinterpret_cast< const char* >( data );
	std::uint32_t remain = size;
	std::int64_t  result = 0;

	while ( remain > 0 )
	{
		errno  = 0;
		result = ::send( this->s, ptr, remain, 0 );

		if ( result == SOCKET_ERROR && errno == EINTR )
		{
			continue;
		}

		if ( result <= 0 )
		{
			break;
		}

		ptr    += result;
		remain -= static_cast< std::uint32_t >( result );
	}

	switch ( remain == 0 ? 1 : result )
	{
	case SOCKET_ERROR:
		CAE_ERROR(
			"Socket Error! Reason: {} | {}",
			::WSAGetLastError(),
			std::system_category().message( ::WSAGetLastError() )
		);

		this->force_disconnect();

		break;
	case NOERROR:

		if ( ::WSAGetLastError() == ERROR_SUCCESS )
		{
			CAE_WARN( "Disconnected!" );
		}

		else
		{
			CAE_WARN(
				"Disconnected! Reason: {}",
				std::system_category().message( ::WSAGetLastError() )
			);
		}

		this->force_disconnect();

		break;
	default:
		break;
	}

	return this->is_connected();
}
