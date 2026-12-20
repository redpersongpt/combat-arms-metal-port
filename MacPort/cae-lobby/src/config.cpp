#include <filesystem>
#include "pch.hpp"
#include "config.hpp"

#include <sys/stat.h>

namespace {

auto trim( std::string s ) -> std::string
{
	const auto b = s.find_first_not_of( " \t\r\n" );
	if ( b == std::string::npos ) return {};
	const auto e = s.find_last_not_of( " \t\r\n" );
	return s.substr( b, e - b + 1 );
}

auto lower( std::string s ) -> std::string
{
	for ( auto& c : s ) c = static_cast< char >( std::tolower( static_cast< unsigned char >( c ) ) );
	return s;
}

constexpr const char* k_default_ini =
	"# cae-lobby settings (MacPort/cae-lobby/README.md). Changes apply at the next start.\n"
	"#\n"
	"# wallet = unlimited | normal\n"
	"#   unlimited: GP and NX show 999,999,999 and never go down (purchases are free)\n"
	"#   normal:    a real balance like the BR server (2000 GP for a new character, 0 NX)\n"
	"wallet = unlimited\n"
	"#\n"
	"# inventory = unlimited | limited\n"
	"#   unlimited: no item limit (the BR server stops at 250 items)\n"
	"#   limited:   the BR rule, at most 250 items\n"
	"inventory = unlimited\n"
	"#\n"
	"# all_items_in_shop = on | off\n"
	"#   on:  every item of the game is in the shop (items the BR shop never sold get a product)\n"
	"#   off: the BR shop as it was\n"
	"all_items_in_shop = on\n";

}

auto cae::load_lobby_ini( const std::string& path, std::string& error ) -> bool
{
	std::ifstream f( path );
	if ( !f )
	{
		// first start: write the defaults so the options are visible and editable
		for ( std::size_t i = 0; i < path.size(); ++i )
		{
			if ( path[ i ] == '/' && i > 0 )
			{
				std::filesystem::create_directories(path.substr(0,i));
			}
		}
		std::ofstream out( path );
		if ( out )
		{
			out << k_default_ini;
		}
		return true;
	}

	auto& cfg = config();
	std::string line;
	int lineno = 0;
	while ( std::getline( f, line ) )
	{
		++lineno;
		line = trim( line );
		if ( line.empty() || line[ 0 ] == '#' || line[ 0 ] == ';' || line[ 0 ] == '[' )
		{
			continue;
		}
		const auto eq = line.find( '=' );
		if ( eq == std::string::npos )
		{
			error = path + ":" + std::to_string( lineno ) + ": expected key = value";
			return false;
		}
		const std::string key   = lower( trim( line.substr( 0, eq ) ) );
		const std::string value = lower( trim( line.substr( eq + 1 ) ) );

		if ( key == "wallet" )
		{
			if ( value == "unlimited" ) cfg.wallet_unlimited = true;
			else if ( value == "normal" ) cfg.wallet_unlimited = false;
			else { error = path + ":" + std::to_string( lineno ) + ": wallet must be unlimited or normal"; return false; }
		}
		else if ( key == "inventory" )
		{
			if ( value == "unlimited" ) cfg.inventory_unlimited = true;
			else if ( value == "limited" ) cfg.inventory_unlimited = false;
			else { error = path + ":" + std::to_string( lineno ) + ": inventory must be unlimited or limited"; return false; }
		}
		else if ( key == "all_items_in_shop" )
		{
			if ( value == "on" || value == "true" || value == "1" || value == "yes" ) cfg.all_items_in_shop = true;
			else if ( value == "off" || value == "false" || value == "0" || value == "no" ) cfg.all_items_in_shop = false;
			else { error = path + ":" + std::to_string( lineno ) + ": all_items_in_shop must be on or off"; return false; }
		}
		else
		{
			std::fprintf( stderr, "%s:%d: unknown setting '%s' ignored\n", path.c_str(), lineno, key.c_str() );
		}
	}
	return true;
}
