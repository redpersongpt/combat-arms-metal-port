#ifndef CAE_LOBBY_CLOCK_HPP
#define CAE_LOBBY_CLOCK_HPP

//
// The lobby's one time base (native/PLAN_SINGLEPLAYER.md S14): FILETIME ticks (100 ns since
// 1601-01-01) of the same clock as CLR_CharLogin::m_stServerTime (GetSystemTime, UTC), so the item
// end times the client compares with the server time are consistent. The original server used
// FileTime::GetCurrent (local time) for both; only the zone differs, never the differences.
//
#include "platform.hpp"

#include <cstdint>
#include <string>

namespace cae::clock {

constexpr std::int64_t k_ticks_per_second = 10'000'000;
constexpr std::int64_t k_ticks_per_minute = 60 * k_ticks_per_second;
constexpr std::int64_t k_ticks_per_hour   = 60 * k_ticks_per_minute;
constexpr std::int64_t k_ticks_per_day    = 24 * k_ticks_per_hour;

inline auto now() -> std::int64_t
{
	SYSTEMTIME st{};
	::GetSystemTime( &st );
	FILETIME ft{};
	::SystemTimeToFileTime( &st, &ft );
	return compat::filetime_to_i64( ft );
}

inline auto to_filetime( std::int64_t ticks ) -> FILETIME { return compat::i64_to_filetime( ticks ); }
inline auto from_filetime( const FILETIME& ft ) -> std::int64_t { return compat::filetime_to_i64( ft ); }

// "YYYY-MM-DD HH:MM:SS.fffffff" (exact: 7 fraction digits = 100 ns), the datetime text of the state
// file (an MSSQL datetime2(7) / SQLite text column takes it as is)
auto format( std::int64_t ticks ) -> std::string;
// accepts "YYYY-MM-DD HH:MM:SS[.f...]" and "YYYY-MM-DD"; false when malformed
auto parse( const std::string& text, std::int64_t& ticks ) -> bool;

}

#endif // !CAE_LOBBY_CLOCK_HPP
