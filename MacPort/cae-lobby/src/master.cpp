#include "pch.hpp"
#include "master.hpp"
#include "json.hpp"

namespace cae::master {

namespace {

const std::string k_empty;

auto read_file( const std::string& path ) -> std::string
{
	std::ifstream f( path, std::ios::binary );
	if ( !f )
	{
		throw std::runtime_error( "cannot open " + path );
	}
	std::ostringstream ss;
	ss << f.rdbuf();
	return ss.str();
}

}

auto table::find_col( std::string_view column ) const noexcept -> int
{
	for ( std::size_t k = 0; k < columns.size(); ++k )
	{
		if ( columns[ k ] == column )
		{
			return static_cast< int >( k );
		}
	}
	return -1;
}

auto table::col( std::string_view column ) const -> std::size_t
{
	const int k = find_col( column );
	if ( k < 0 )
	{
		throw std::runtime_error( name + ": no column " + std::string{ column } );
	}
	return static_cast< std::size_t >( k );
}

auto table::s( std::size_t row, std::size_t c ) const -> const std::string&
{
	const cell& x = at( row, c );
	return x.k == cell::kind::string ? strings[ x.str ] : k_empty;
}

auto load( const std::string& dir, std::string_view name ) -> table
{
	const std::string path = dir + "/" + std::string{ name } + ".json";
	const std::string text = read_file( path );

	table t;
	json::reader r{ text };
	bool have_columns = false, have_rows = false;

	try
	{
		r.expect( '{' );
		if ( !r.consume( '}' ) )
		{
			do
			{
				const std::string key = r.parse_string();
				r.expect( ':' );
				if ( key == "table" )
				{
					t.name = r.parse_string();
				}
				else if ( key == "columns" )
				{
					const json::value cols = r.parse_value();
					if ( cols.type != json::value::kind::array )
					{
						r.fail( "columns is not an array" );
					}
					for ( const auto& c : cols.a )
					{
						t.columns.push_back( c[ "name" ].as_string() );
						t.column_types.push_back( c[ "type" ].as_string() );
					}
					have_columns = true;
				}
				else if ( key == "rows" )
				{
					if ( !have_columns )
					{
						r.fail( "rows before columns" );
					}
					const std::size_t ncol = t.columns.size();
					r.expect( '[' );
					if ( !r.consume( ']' ) )
					{
						do
						{
							r.expect( '[' );
							std::size_t n = 0;
							if ( !r.consume( ']' ) )
							{
								do
								{
									const json::value v = r.parse_value();
									cell c;
									switch ( v.type )
									{
									case json::value::kind::null: break;
									case json::value::kind::boolean: c.k = cell::kind::integer; c.i = v.b ? 1 : 0; c.d = static_cast< double >( c.i ); break;
									case json::value::kind::integer: c.k = cell::kind::integer; c.i = v.i; c.d = static_cast< double >( v.i ); break;
									case json::value::kind::real: c.k = cell::kind::real; c.d = v.d; c.i = static_cast< std::int64_t >( v.d ); break;
									case json::value::kind::string:
										c.k = cell::kind::string;
										c.str = static_cast< std::uint32_t >( t.strings.size() );
										t.strings.push_back( v.s );
										break;
									default:
										r.fail( "nested value in a row" );
									}
									t.cells.push_back( c );
									++n;
								} while ( r.consume( ',' ) );
								r.expect( ']' );
							}
							if ( n != ncol )
							{
								r.fail( "row with a wrong number of columns" );
							}
							++t.row_count;
						} while ( r.consume( ',' ) );
						r.expect( ']' );
					}
					have_rows = true;
				}
				else
				{
					r.skip_value();
				}
			} while ( r.consume( ',' ) );
			r.expect( '}' );
		}
	}
	catch ( const std::exception& e )
	{
		throw std::runtime_error( path + ": " + e.what() );
	}

	if ( t.name != name )
	{
		throw std::runtime_error( path + ": table name '" + t.name + "', expected '" + std::string{ name } + "'" );
	}
	if ( !have_rows )
	{
		throw std::runtime_error( path + ": no rows" );
	}
	return t;
}

auto check_manifest( const std::string& dir, const std::vector< const table* >& tables ) -> std::vector< std::string >
{
	std::vector< std::string > problems;
	std::string text;
	try
	{
		text = read_file( dir + "/manifest.json" );
	}
	catch ( const std::exception& )
	{
		return problems;   // no manifest: nothing to compare
	}

	const json::value m = json::parse( text );
	const json::value& listed = m[ "tables" ];
	for ( const table* t : tables )
	{
		const json::value* e = listed.find( t->name );
		if ( !e )
		{
			problems.push_back( t->name + ": not in manifest.json" );
			continue;
		}
		const std::int64_t rows = ( *e )[ "rows" ].as_int( -1 );
		const std::int64_t rc   = ( *e )[ "rcrows" ].as_int( -1 );
		if ( rows != static_cast< std::int64_t >( t->rows() ) )
		{
			problems.push_back( t->name + ": " + std::to_string( t->rows() ) + " rows, manifest.json lists " + std::to_string( rows ) );
		}
		if ( rc >= 0 && rc != rows )
		{
			problems.push_back( t->name + ": manifest rows " + std::to_string( rows ) + " != rcrows " + std::to_string( rc ) );
		}
	}
	return problems;
}

}
