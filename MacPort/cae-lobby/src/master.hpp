#ifndef CAE_LOBBY_MASTER_HPP
#define CAE_LOBBY_MASTER_HPP

//
// BR master data: data/master/<Table>.json, extracted from COMBATARMS.bak by
// MacPort/tools/bak2json_proto/export_master.py (format: data/master/README.md,
// native/PLAN_SINGLEPLAYER.md S2). Read-only at run time.
//
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cae::master {

struct cell {
	enum class kind : std::uint8_t { null, integer, real, string };

	std::int64_t  i   = 0;      // integer value (also the truncated real)
	double        d   = 0.0;
	std::uint32_t str = 0;      // index into table::strings
	kind          k   = kind::null;
};

class table {
public:
	std::string                name;
	std::vector< std::string > columns;
	std::vector< std::string > column_types;
	std::vector< std::string > strings;
	std::vector< cell >        cells;       // rows * columns, row major
	std::size_t                row_count = 0;

	auto rows() const noexcept -> std::size_t { return row_count; }

	// column index; throws when the table has no such column
	auto col( std::string_view column ) const -> std::size_t;
	// column index or -1
	auto find_col( std::string_view column ) const noexcept -> int;

	auto at( std::size_t row, std::size_t c ) const -> const cell& { return cells[ row * columns.size() + c ]; }
	auto is_null( std::size_t row, std::size_t c ) const -> bool { return at( row, c ).k == cell::kind::null; }
	// integer (SQL NULL -> def)
	auto i( std::size_t row, std::size_t c, std::int64_t def = 0 ) const -> std::int64_t
	{
		const cell& x = at( row, c );
		return x.k == cell::kind::null ? def : x.i;
	}
	auto u32( std::size_t row, std::size_t c, std::uint32_t def = 0 ) const -> std::uint32_t
	{
		return static_cast< std::uint32_t >( i( row, c, def ) );
	}
	// string (SQL NULL -> "")
	auto s( std::size_t row, std::size_t c ) const -> const std::string&;
};

// loads <dir>/<name>.json; throws std::runtime_error (missing file, malformed JSON, wrong table)
auto load( const std::string& dir, std::string_view name ) -> table;

// manifest.json of the directory: the row counts it lists must match the loaded tables
// (returns the problems found, empty when everything matches or there is no manifest)
auto check_manifest( const std::string& dir, const std::vector< const table* >& tables ) -> std::vector< std::string >;

}

#endif // !CAE_LOBBY_MASTER_HPP
