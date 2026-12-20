#ifndef CAE_LOBBY_JSON_HPP
#define CAE_LOBBY_JSON_HPP

//
// A small JSON reader/writer for the master tables (data/master/*.json) and the account state
// file (state.json). No dependencies; strict RFC 8259 input (UTF-8, \uXXXX escapes with surrogate
// pairs), integers kept exact as int64 when they have no fraction or exponent.
//
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cae::json {

struct value {
	enum class kind : std::uint8_t { null, boolean, integer, real, string, array, object };

	kind                                         type = kind::null;
	bool                                         b    = false;
	std::int64_t                                 i    = 0;
	double                                       d    = 0.0;
	std::string                                  s;
	std::vector< value >                         a;
	std::vector< std::pair< std::string, value > > o;

	value() = default;
	static auto make_null() -> value { return {}; }
	static auto make_bool( bool v ) -> value { value x; x.type = kind::boolean; x.b = v; return x; }
	static auto make_int( std::int64_t v ) -> value { value x; x.type = kind::integer; x.i = v; return x; }
	static auto make_real( double v ) -> value { value x; x.type = kind::real; x.d = v; return x; }
	static auto make_string( std::string v ) -> value { value x; x.type = kind::string; x.s = std::move( v ); return x; }
	static auto make_array() -> value { value x; x.type = kind::array; return x; }
	static auto make_object() -> value { value x; x.type = kind::object; return x; }

	auto is_null() const noexcept -> bool { return type == kind::null; }
	auto is_number() const noexcept -> bool { return type == kind::integer || type == kind::real; }

	// numbers (and booleans) as integers; `def` for null / anything else
	auto as_int( std::int64_t def = 0 ) const noexcept -> std::int64_t
	{
		switch ( type )
		{
		case kind::integer: return i;
		case kind::real:    return static_cast< std::int64_t >( d );
		case kind::boolean: return b ? 1 : 0;
		default:            return def;
		}
	}
	auto as_string( std::string_view def = {} ) const -> std::string
	{
		return type == kind::string ? s : std::string{ def };
	}

	// object member (nullptr when absent or not an object)
	auto find( std::string_view key ) const -> const value*;
	auto operator[]( std::string_view key ) const -> const value&;
	// object member set / replace (the value becomes an object when it is null)
	auto set( std::string key, value v ) -> value&;
	auto push( value v ) -> value&;
};

// throws std::runtime_error with the byte offset on malformed input
auto parse( std::string_view text ) -> value;

// compact single-line output (`indent` < 0) or pretty output with `indent` spaces per level
auto dump( const value& v, int indent = -1 ) -> std::string;

// string escaping helper (adds the quotes)
auto quote( std::string_view s ) -> std::string;

// incremental reader used by the master table loader: lets a caller walk a big document without
// building it as one tree (e.g. one table row at a time)
class reader {
public:
	explicit reader( std::string_view text ) : text_{ text } {}

	auto parse_value() -> value;            // any value at the cursor
	auto skip_value() -> void;
	auto expect( char c ) -> void;          // skips white space first
	auto peek() -> char;                    // next non white space character, 0 at the end
	auto consume( char c ) -> bool;         // true and advances when the next character is c
	auto parse_string() -> std::string;
	auto at_end() -> bool;
	[[noreturn]] auto fail( const char* what ) const -> void;

private:
	auto ws() -> void;
	auto parse_number() -> value;
	auto parse_literal( std::string_view lit ) -> void;

	std::string_view text_;
	std::size_t      pos_ = 0;
	int              depth_ = 0;
};

}

#endif // !CAE_LOBBY_JSON_HPP
