#ifndef CAE_LAUNCHER_LOG_HPP
#define CAE_LAUNCHER_LOG_HPP

//
// Minimal spdlog/fmt replacement built on C++20 <format>.
// Output: "[HH:MM:SS] [L] msg" to stdout and appended to cae-lobby.log
//

#include <cstdio>
#include <ctime>
#include <format>
#include <iostream>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#ifndef _WIN32
#include <unistd.h>
#else
#include <io.h>
#define isatty _isatty
#ifndef STDOUT_FILENO
#define STDOUT_FILENO 1
#define STDIN_FILENO 0
#endif
#endif

namespace cae::log {

enum class level : int { trace = 0, debug, info, warn, error, critical };

struct state_t {
	std::mutex  mutex;
	std::FILE*  file      = nullptr;
	bool        opened    = false;
	std::string path      = "cae-lobby.log";
	level       console_level = level::debug;   // like the Windows build: console >= debug,
	level       file_level    = level::trace;   // file gets everything
};

inline auto state() -> state_t&
{
	static state_t s;
	return s;
}

inline auto set_file( std::string path ) -> void
{
	auto& s = state();
	std::lock_guard lock( s.mutex );
	if ( s.file ) { std::fclose( s.file ); s.file = nullptr; }
	s.opened = false;
	s.path   = std::move( path );
}

inline auto level_char( const level l ) noexcept -> char
{
	switch ( l )
	{
	case level::trace:    return 'T';
	case level::debug:    return 'D';
	case level::info:     return 'I';
	case level::warn:     return 'W';
	case level::error:    return 'E';
	case level::critical: return 'C';
	}
	return '?';
}

inline auto level_color( const level l ) noexcept -> const char*
{
	switch ( l )
	{
	case level::trace:    return "\x1b[37m";
	case level::debug:    return "\x1b[36m";
	case level::info:     return "\x1b[32m";
	case level::warn:     return "\x1b[33m\x1b[1m";
	case level::error:    return "\x1b[31m\x1b[1m";
	case level::critical: return "\x1b[1m\x1b[41m";
	}
	return "";
}

inline auto write( const level l, std::string_view msg ) -> void
{
	auto& s = state();

	if ( l < s.console_level && l < s.file_level )
	{
		return;
	}

	const std::time_t t = std::time( nullptr );
	std::tm tm{};
	#ifdef _WIN32
    ::localtime_s(&tm,&t);
#else
    ::localtime_r( &t, &tm );
#endif

	char ts[ 16 ]{};
	std::snprintf( ts, sizeof( ts ), "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec );

	std::lock_guard lock( s.mutex );

	static const bool tty = ::isatty( STDOUT_FILENO ) == 1;

	if ( l >= s.console_level )
	{
		if ( tty )
			std::fprintf( stdout, "[%s] [%s%c\x1b[0m] %.*s\n", ts, level_color( l ), level_char( l ), static_cast< int >( msg.size() ), msg.data() );
		else
			std::fprintf( stdout, "[%s] [%c] %.*s\n", ts, level_char( l ), static_cast< int >( msg.size() ), msg.data() );
		std::fflush( stdout );
	}

	if ( !s.opened )
	{
		s.opened = true;
		s.file   = std::fopen( s.path.c_str(), "a" );
	}

	if ( s.file && l >= s.file_level )
	{
		std::fprintf( s.file, "[%s] [%c] %.*s\n", ts, level_char( l ), static_cast< int >( msg.size() ), msg.data() );
		std::fflush( s.file );
	}
}

template< typename... Args >
inline auto print( const level l, std::format_string< Args... > f, Args&&... args ) -> void
{
	write( l, std::format( f, std::forward< Args >( args )... ) );
}

}

//
// fmt:: shim (only what the code base uses)
//
namespace fmt {

template< typename... Args >
inline auto format( std::format_string< Args... > f, Args&&... args ) -> std::string
{
	return std::format( f, std::forward< Args >( args )... );
}

template< typename... Args >
inline auto print( std::format_string< Args... > f, Args&&... args ) -> void
{
	const std::string s = std::format( f, std::forward< Args >( args )... );
	std::fwrite( s.data(), 1, s.size(), stdout );
	std::fflush( stdout );
}

// fmt::join replacement: formats each element of [first, last) with "{:02x}"-style spec
template< typename It >
inline auto join_hex( It first, It last, std::string_view sep ) -> std::string
{
	std::string out;
	for ( auto it = first; it != last; ++it )
	{
		if ( it != first ) out.append( sep );
		out += std::format( "{:02x}", static_cast< unsigned >( static_cast< unsigned char >( *it ) ) );
	}
	return out;
}

}

# define CAE_INFO(...)	try { ::cae::log::print( ::cae::log::level::info,     __VA_ARGS__ ); } catch ( const std::exception& ) {}
# define CAE_WARN(...)	try { ::cae::log::print( ::cae::log::level::warn,     __VA_ARGS__ ); } catch ( const std::exception& ) {}
# define CAE_ERROR(...)	try { ::cae::log::print( ::cae::log::level::error,    __VA_ARGS__ ); } catch ( const std::exception& ) {}
# define CAE_FATAL(...)	try { ::cae::log::print( ::cae::log::level::critical, __VA_ARGS__ ); } catch ( const std::exception& ) {}

# define CAE_THROW(...)	throw std::runtime_error( fmt::format( __VA_ARGS__ ) )

#ifdef CAE_LOG_TRACE
# define CAE_TRACE(...)	try { ::cae::log::print( ::cae::log::level::trace, __VA_ARGS__ ); } catch ( const std::exception& ) {}
#else
# define CAE_TRACE(...)
#endif

#ifdef CAE_LOG_DEBUG
# define CAE_DEBUG(...)	try { ::cae::log::print( ::cae::log::level::debug, __VA_ARGS__ ); } catch ( const std::exception& ) {}
#else
# define CAE_DEBUG(...)
#endif

// The Windows build blocked on the console here; only do so when attached to a terminal.
#define CAE_PAUSE() do { if ( ::isatty( STDIN_FILENO ) == 1 ) { fmt::print( "Press the enter key to continue . . ." ); std::cin.clear(); std::cin.get(); } } while ( 0 )

#endif // !CAE_LAUNCHER_LOG_HPP
