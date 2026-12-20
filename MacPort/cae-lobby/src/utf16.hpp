#ifndef CAE_LOBBY_UTF16_HPP
#define CAE_LOBBY_UTF16_HPP

//
// The wire protocol uses 2-byte UTF-16LE strings (Windows wchar_t).
// On macOS wchar_t is 4 bytes, so the port uses char16_t everywhere and
// converts to UTF-8 only for logging / display.
//

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace cae {

inline auto to_utf8( std::u16string_view in ) -> std::string
{
	std::string out;
	out.reserve( in.size() );

	for ( std::size_t i = 0; i < in.size(); ++i )
	{
		std::uint32_t cp = in[ i ];

		if ( cp >= 0xD800 && cp <= 0xDBFF && i + 1 < in.size() &&
			 in[ i + 1 ] >= 0xDC00 && in[ i + 1 ] <= 0xDFFF )
		{
			cp = 0x10000 + ( ( cp - 0xD800 ) << 10 ) + ( in[ i + 1 ] - 0xDC00 );
			++i;
		}
		else if ( cp >= 0xD800 && cp <= 0xDFFF )
		{
			cp = 0xFFFD;
		}

		if ( cp < 0x80 )
		{
			out.push_back( static_cast< char >( cp ) );
		}
		else if ( cp < 0x800 )
		{
			out.push_back( static_cast< char >( 0xC0 | ( cp >> 6 ) ) );
			out.push_back( static_cast< char >( 0x80 | ( cp & 0x3F ) ) );
		}
		else if ( cp < 0x10000 )
		{
			out.push_back( static_cast< char >( 0xE0 | ( cp >> 12 ) ) );
			out.push_back( static_cast< char >( 0x80 | ( ( cp >> 6 ) & 0x3F ) ) );
			out.push_back( static_cast< char >( 0x80 | ( cp & 0x3F ) ) );
		}
		else
		{
			out.push_back( static_cast< char >( 0xF0 | ( cp >> 18 ) ) );
			out.push_back( static_cast< char >( 0x80 | ( ( cp >> 12 ) & 0x3F ) ) );
			out.push_back( static_cast< char >( 0x80 | ( ( cp >> 6 ) & 0x3F ) ) );
			out.push_back( static_cast< char >( 0x80 | ( cp & 0x3F ) ) );
		}
	}

	return out;
}

// UTF-8 -> UTF-16 (malformed sequences become U+FFFD)
inline auto from_utf8( std::string_view in ) -> std::u16string
{
	std::u16string out;
	out.reserve( in.size() );

	for ( std::size_t i = 0; i < in.size(); )
	{
		const auto c = static_cast< unsigned char >( in[ i ] );
		std::uint32_t cp = 0xFFFD;
		std::size_t   n  = 1;

		if ( c < 0x80 )                { cp = c; }
		else if ( ( c >> 5 ) == 0x6 )  { n = 2; cp = c & 0x1F; }
		else if ( ( c >> 4 ) == 0xE )  { n = 3; cp = c & 0x0F; }
		else if ( ( c >> 3 ) == 0x1E ) { n = 4; cp = c & 0x07; }

		if ( n > 1 )
		{
			if ( i + n > in.size() )
			{
				cp = 0xFFFD; n = 1;
			}
			else
			{
				for ( std::size_t k = 1; k < n; ++k )
				{
					const auto cc = static_cast< unsigned char >( in[ i + k ] );
					if ( ( cc >> 6 ) != 0x2 ) { cp = 0xFFFD; n = k; break; }
					cp = ( cp << 6 ) | ( cc & 0x3F );
				}
			}
		}
		i += n;

		if ( cp >= 0x10000 && cp <= 0x10FFFF )
		{
			cp -= 0x10000;
			out.push_back( static_cast< char16_t >( 0xD800 + ( cp >> 10 ) ) );
			out.push_back( static_cast< char16_t >( 0xDC00 + ( cp & 0x3FF ) ) );
		}
		else
		{
			out.push_back( static_cast< char16_t >( cp > 0xFFFF ? 0xFFFD : cp ) );
		}
	}

	return out;
}

// ASCII -> UTF-16 (used for IP strings)
inline auto ascii_to_utf16( std::string_view in ) -> std::u16string
{
	return std::u16string( in.begin(), in.end() );
}

// Reads a NUL terminated UTF-16 string out of a fixed size wire array
// without running past its end (the Windows code relied on termination).
template< std::size_t N >
inline auto bounded_view( const std::array< char16_t, N >& a ) -> std::u16string_view
{
	std::size_t n = 0;
	while ( n < N && a[ n ] != u'\0' ) ++n;
	return { a.data(), n };
}

}

#endif // !CAE_LOBBY_UTF16_HPP
