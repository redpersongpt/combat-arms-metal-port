#include "pch.hpp"
#include "json.hpp"

#include <cmath>
#include <cstdio>

namespace cae::json {

namespace {

const value k_null{};

auto append_utf8( std::string& out, std::uint32_t cp ) -> void
{
	if ( cp < 0x80 )
	{
		out += static_cast< char >( cp );
	}
	else if ( cp < 0x800 )
	{
		out += static_cast< char >( 0xC0 | ( cp >> 6 ) );
		out += static_cast< char >( 0x80 | ( cp & 0x3F ) );
	}
	else if ( cp < 0x10000 )
	{
		out += static_cast< char >( 0xE0 | ( cp >> 12 ) );
		out += static_cast< char >( 0x80 | ( ( cp >> 6 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( cp & 0x3F ) );
	}
	else
	{
		out += static_cast< char >( 0xF0 | ( cp >> 18 ) );
		out += static_cast< char >( 0x80 | ( ( cp >> 12 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( ( cp >> 6 ) & 0x3F ) );
		out += static_cast< char >( 0x80 | ( cp & 0x3F ) );
	}
}

constexpr int k_max_depth = 64;

}

auto value::find( std::string_view key ) const -> const value*
{
	if ( type != kind::object )
	{
		return nullptr;
	}
	for ( const auto& [ k, v ] : o )
	{
		if ( k == key )
		{
			return &v;
		}
	}
	return nullptr;
}

auto value::operator[]( std::string_view key ) const -> const value&
{
	const value* v = find( key );
	return v ? *v : k_null;
}

auto value::set( std::string key, value v ) -> value&
{
	if ( type == kind::null )
	{
		type = kind::object;
	}
	for ( auto& [ k, cur ] : o )
	{
		if ( k == key )
		{
			cur = std::move( v );
			return cur;
		}
	}
	o.emplace_back( std::move( key ), std::move( v ) );
	return o.back().second;
}

auto value::push( value v ) -> value&
{
	if ( type == kind::null )
	{
		type = kind::array;
	}
	a.push_back( std::move( v ) );
	return a.back();
}

// ---- reader ------------------------------------------------------------------------------------

auto reader::fail( const char* what ) const -> void
{
	throw std::runtime_error( std::string{ "JSON: " } + what + " at byte " + std::to_string( pos_ ) );
}

auto reader::ws() -> void
{
	while ( pos_ < text_.size() )
	{
		const char c = text_[ pos_ ];
		if ( c == ' ' || c == '\t' || c == '\n' || c == '\r' )
		{
			++pos_;
		}
		else
		{
			break;
		}
	}
}

auto reader::peek() -> char
{
	ws();
	return pos_ < text_.size() ? text_[ pos_ ] : '\0';
}

auto reader::at_end() -> bool
{
	ws();
	return pos_ >= text_.size();
}

auto reader::expect( char c ) -> void
{
	ws();
	if ( pos_ >= text_.size() || text_[ pos_ ] != c )
	{
		char msg[ 32 ];
		std::snprintf( msg, sizeof( msg ), "expected '%c'", c );
		fail( msg );
	}
	++pos_;
}

auto reader::consume( char c ) -> bool
{
	ws();
	if ( pos_ < text_.size() && text_[ pos_ ] == c )
	{
		++pos_;
		return true;
	}
	return false;
}

auto reader::parse_literal( std::string_view lit ) -> void
{
	if ( text_.substr( pos_, lit.size() ) != lit )
	{
		fail( "invalid literal" );
	}
	pos_ += lit.size();
}

auto reader::parse_string() -> std::string
{
	expect( '"' );
	std::string out;
	while ( true )
	{
		if ( pos_ >= text_.size() )
		{
			fail( "unterminated string" );
		}
		const char c = text_[ pos_++ ];
		if ( c == '"' )
		{
			return out;
		}
		if ( static_cast< unsigned char >( c ) < 0x20 )
		{
			fail( "control character in string" );
		}
		if ( c != '\\' )
		{
			out += c;
			continue;
		}
		if ( pos_ >= text_.size() )
		{
			fail( "unterminated escape" );
		}
		const char e = text_[ pos_++ ];
		switch ( e )
		{
		case '"':  out += '"';  break;
		case '\\': out += '\\'; break;
		case '/':  out += '/';  break;
		case 'b':  out += '\b'; break;
		case 'f':  out += '\f'; break;
		case 'n':  out += '\n'; break;
		case 'r':  out += '\r'; break;
		case 't':  out += '\t'; break;
		case 'u':
		{
			auto hex4 = [ this ]() -> std::uint32_t
			{
				if ( pos_ + 4 > text_.size() )
				{
					fail( "short \\u escape" );
				}
				std::uint32_t v = 0;
				for ( int k = 0; k < 4; ++k )
				{
					const char h = text_[ pos_++ ];
					v <<= 4;
					if ( h >= '0' && h <= '9' ) v |= static_cast< std::uint32_t >( h - '0' );
					else if ( h >= 'a' && h <= 'f' ) v |= static_cast< std::uint32_t >( h - 'a' + 10 );
					else if ( h >= 'A' && h <= 'F' ) v |= static_cast< std::uint32_t >( h - 'A' + 10 );
					else fail( "bad \\u escape" );
				}
				return v;
			};
			std::uint32_t cp = hex4();
			if ( cp >= 0xD800 && cp < 0xDC00 )
			{
				if ( pos_ + 2 <= text_.size() && text_[ pos_ ] == '\\' && text_[ pos_ + 1 ] == 'u' )
				{
					pos_ += 2;
					const std::uint32_t lo = hex4();
					if ( lo >= 0xDC00 && lo < 0xE000 )
					{
						cp = 0x10000 + ( ( cp - 0xD800 ) << 10 ) + ( lo - 0xDC00 );
					}
					else
					{
						cp = 0xFFFD;
					}
				}
				else
				{
					cp = 0xFFFD;
				}
			}
			else if ( cp >= 0xDC00 && cp < 0xE000 )
			{
				cp = 0xFFFD;
			}
			append_utf8( out, cp );
			break;
		}
		default:
			fail( "bad escape" );
		}
	}
}

auto reader::parse_number() -> value
{
	const std::size_t start = pos_;
	bool is_real = false;
	if ( pos_ < text_.size() && text_[ pos_ ] == '-' ) ++pos_;
	while ( pos_ < text_.size() )
	{
		const char c = text_[ pos_ ];
		if ( c >= '0' && c <= '9' ) { ++pos_; continue; }
		if ( c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-' ) { is_real = true; ++pos_; continue; }
		break;
	}
	const std::string_view num = text_.substr( start, pos_ - start );
	if ( num.empty() || num == "-" )
	{
		fail( "bad number" );
	}
	if ( !is_real )
	{
		std::int64_t v = 0;
		const auto [ p, ec ] = std::from_chars( num.data(), num.data() + num.size(), v );
		if ( ec == std::errc{} && p == num.data() + num.size() )
		{
			return value::make_int( v );
		}
	}
	const std::string tmp{ num };
	char* end = nullptr;
	const double d = std::strtod( tmp.c_str(), &end );
	if ( end != tmp.c_str() + tmp.size() )
	{
		fail( "bad number" );
	}
	return value::make_real( d );
}

auto reader::parse_value() -> value
{
	const char c = peek();
	switch ( c )
	{
	case '{':
	{
		if ( ++depth_ > k_max_depth ) fail( "nesting too deep" );
		++pos_;
		value v = value::make_object();
		if ( !consume( '}' ) )
		{
			do
			{
				std::string key = parse_string();
				expect( ':' );
				v.o.emplace_back( std::move( key ), parse_value() );
			} while ( consume( ',' ) );
			expect( '}' );
		}
		--depth_;
		return v;
	}
	case '[':
	{
		if ( ++depth_ > k_max_depth ) fail( "nesting too deep" );
		++pos_;
		value v = value::make_array();
		if ( !consume( ']' ) )
		{
			do
			{
				v.a.push_back( parse_value() );
			} while ( consume( ',' ) );
			expect( ']' );
		}
		--depth_;
		return v;
	}
	case '"':
		return value::make_string( parse_string() );
	case 't':
		parse_literal( "true" );
		return value::make_bool( true );
	case 'f':
		parse_literal( "false" );
		return value::make_bool( false );
	case 'n':
		parse_literal( "null" );
		return {};
	default:
		if ( c == '-' || ( c >= '0' && c <= '9' ) )
		{
			return parse_number();
		}
		fail( "unexpected character" );
	}
}

auto reader::skip_value() -> void
{
	( void ) parse_value();
}

auto parse( std::string_view text ) -> value
{
	// a UTF-8 byte order mark is tolerated
	if ( text.size() >= 3 && static_cast< unsigned char >( text[ 0 ] ) == 0xEF &&
		static_cast< unsigned char >( text[ 1 ] ) == 0xBB && static_cast< unsigned char >( text[ 2 ] ) == 0xBF )
	{
		text.remove_prefix( 3 );
	}
	reader r{ text };
	value v = r.parse_value();
	if ( !r.at_end() )
	{
		r.fail( "trailing data" );
	}
	return v;
}

// ---- writer ------------------------------------------------------------------------------------

auto quote( std::string_view s ) -> std::string
{
	std::string out;
	out.reserve( s.size() + 2 );
	out += '"';
	for ( const char ch : s )
	{
		const auto c = static_cast< unsigned char >( ch );
		switch ( c )
		{
		case '"':  out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n";  break;
		case '\r': out += "\\r";  break;
		case '\t': out += "\\t";  break;
		default:
			if ( c < 0x20 )
			{
				char buf[ 8 ];
				std::snprintf( buf, sizeof( buf ), "\\u%04x", c );
				out += buf;
			}
			else
			{
				out += ch;
			}
		}
	}
	out += '"';
	return out;
}

namespace {

auto dump_to( std::string& out, const value& v, int indent, int level ) -> void
{
	auto newline = [ & ]( int lvl )
	{
		if ( indent >= 0 )
		{
			out += '\n';
			out.append( static_cast< std::size_t >( indent * lvl ), ' ' );
		}
	};

	switch ( v.type )
	{
	case value::kind::null:    out += "null"; break;
	case value::kind::boolean: out += v.b ? "true" : "false"; break;
	case value::kind::integer: out += std::to_string( v.i ); break;
	case value::kind::real:
	{
		if ( !std::isfinite( v.d ) )
		{
			out += "null";
			break;
		}
		char buf[ 32 ];
		std::snprintf( buf, sizeof( buf ), "%.17g", v.d );
		out += buf;
		break;
	}
	case value::kind::string: out += quote( v.s ); break;
	case value::kind::array:
	{
		if ( v.a.empty() )
		{
			out += "[]";
			break;
		}
		out += '[';
		for ( std::size_t k = 0; k < v.a.size(); ++k )
		{
			if ( k ) out += ',';
			newline( level + 1 );
			dump_to( out, v.a[ k ], indent, level + 1 );
		}
		newline( level );
		out += ']';
		break;
	}
	case value::kind::object:
	{
		if ( v.o.empty() )
		{
			out += "{}";
			break;
		}
		out += '{';
		for ( std::size_t k = 0; k < v.o.size(); ++k )
		{
			if ( k ) out += ',';
			newline( level + 1 );
			out += quote( v.o[ k ].first );
			out += indent >= 0 ? ": " : ":";
			dump_to( out, v.o[ k ].second, indent, level + 1 );
		}
		newline( level );
		out += '}';
		break;
	}
	}
}

}

auto dump( const value& v, int indent ) -> std::string
{
	std::string out;
	dump_to( out, v, indent, 0 );
	return out;
}

}
