#ifndef CAE_LOBBY_PLATFORM_HPP
#define CAE_LOBBY_PLATFORM_HPP

//
// macOS / POSIX replacement for the bits of <windows.h> / <winsock2.h>
// that the original Win32 lobby used.
//

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <io.h>
#include <direct.h>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>
#include <signal.h>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>

//
// winsock compat
//
using SOCKET = int;

#ifndef INVALID_SOCKET
# define INVALID_SOCKET ( -1 )
#endif
#ifndef SOCKET_ERROR
# define SOCKET_ERROR   ( -1 )
#endif
#ifndef SD_BOTH
# define SD_BOTH        SHUT_RDWR
#endif
#ifndef NOERROR
# define NOERROR        0
#endif
#ifndef ERROR_SUCCESS
# define ERROR_SUCCESS  0
#endif
#ifndef WSAECONNRESET
# define WSAECONNRESET  ECONNRESET
#endif

inline int closesocket( SOCKET s ) noexcept { return ::close( s ); }
inline int WSAGetLastError() noexcept       { return errno; }
inline void WSASetLastError( int e ) noexcept { errno = e; }

#define __debugbreak() ( ( void ) 0 )

#endif

#ifndef _WIN32
//
// FILETIME / SYSTEMTIME compat (layouts identical to the Windows SDK)
//
struct FILETIME {
	std::uint32_t dwLowDateTime;
	std::uint32_t dwHighDateTime;
};
static_assert( sizeof( FILETIME ) == 8 && alignof( FILETIME ) == 4 );

struct SYSTEMTIME {
	std::uint16_t wYear;
	std::uint16_t wMonth;
	std::uint16_t wDayOfWeek;
	std::uint16_t wDay;
	std::uint16_t wHour;
	std::uint16_t wMinute;
	std::uint16_t wSecond;
	std::uint16_t wMilliseconds;
};
static_assert( sizeof( SYSTEMTIME ) == 16 && alignof( SYSTEMTIME ) == 2 );

#endif

namespace cae::compat {

// 100ns intervals between 1601-01-01 and 1970-01-01 (UTC)
inline constexpr std::int64_t EPOCH_DIFF_100NS = 116444736000000000LL;

inline auto filetime_to_i64( const FILETIME& ft ) noexcept -> std::int64_t
{
	return static_cast< std::int64_t >(
		( static_cast< std::uint64_t >( ft.dwHighDateTime ) << 32 ) | ft.dwLowDateTime
	);
}

inline auto i64_to_filetime( const std::int64_t v ) noexcept -> FILETIME
{
	const auto u = static_cast< std::uint64_t >( v );
	return FILETIME{ static_cast< std::uint32_t >( u & 0xFFFFFFFFu ), static_cast< std::uint32_t >( u >> 32 ) };
}

// days since 1970-01-01 -> civil date (Howard Hinnant's algorithm)
inline auto civil_from_days( std::int64_t z, std::int64_t& y, unsigned& m, unsigned& d ) noexcept -> void
{
	z += 719468;
	const std::int64_t era = ( z >= 0 ? z : z - 146096 ) / 146097;
	const unsigned doe = static_cast< unsigned >( z - era * 146097 );
	const unsigned yoe = ( doe - doe / 1460 + doe / 36524 - doe / 146096 ) / 365;
	y = static_cast< std::int64_t >( yoe ) + era * 400;
	const unsigned doy = doe - ( 365 * yoe + yoe / 4 - yoe / 100 );
	const unsigned mp = ( 5 * doy + 2 ) / 153;
	d = doy - ( 153 * mp + 2 ) / 5 + 1;
	m = mp < 10 ? mp + 3 : mp - 9;
	y += ( m <= 2 );
}

inline auto days_from_civil( std::int64_t y, unsigned m, unsigned d ) noexcept -> std::int64_t
{
	y -= m <= 2;
	const std::int64_t era = ( y >= 0 ? y : y - 399 ) / 400;
	const unsigned yoe = static_cast< unsigned >( y - era * 400 );
	const unsigned doy = ( 153 * ( m > 2 ? m - 3 : m + 9 ) + 2 ) / 5 + d - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + static_cast< std::int64_t >( doe ) - 719468;
}

}

#ifndef _WIN32
inline void GetSystemTime( SYSTEMTIME* st ) noexcept
{
	using namespace std::chrono;

	const auto now_ms = duration_cast< milliseconds >( system_clock::now().time_since_epoch() ).count();

	std::int64_t days = now_ms / 86400000;
	std::int64_t rem  = now_ms % 86400000;
	if ( rem < 0 ) { rem += 86400000; --days; }

	std::int64_t y = 0; unsigned m = 0, d = 0;
	cae::compat::civil_from_days( days, y, m, d );

	st->wYear         = static_cast< std::uint16_t >( y );
	st->wMonth        = static_cast< std::uint16_t >( m );
	st->wDayOfWeek    = static_cast< std::uint16_t >( ( ( days % 7 ) + 7 + 4 ) % 7 ); // 1970-01-01 was a Thursday (4)
	st->wDay          = static_cast< std::uint16_t >( d );
	st->wHour         = static_cast< std::uint16_t >( rem / 3600000 );
	st->wMinute       = static_cast< std::uint16_t >( ( rem / 60000 ) % 60 );
	st->wSecond       = static_cast< std::uint16_t >( ( rem / 1000 ) % 60 );
	st->wMilliseconds = static_cast< std::uint16_t >( rem % 1000 );
}

inline bool SystemTimeToFileTime( const SYSTEMTIME* st, FILETIME* ft ) noexcept
{
	if ( st->wMonth < 1 || st->wMonth > 12 || st->wDay < 1 || st->wDay > 31 )
	{
		return false;
	}

	const std::int64_t days = cae::compat::days_from_civil( st->wYear, st->wMonth, st->wDay );
	const std::int64_t ms   = ( ( days * 24 + st->wHour ) * 60 + st->wMinute ) * 60000LL
							+ st->wSecond * 1000LL + st->wMilliseconds;

	*ft = cae::compat::i64_to_filetime( ms * 10000 + cae::compat::EPOCH_DIFF_100NS );
	return true;
}

#endif
#endif // !CAE_LOBBY_PLATFORM_HPP
