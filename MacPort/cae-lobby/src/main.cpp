#include "pch.hpp"
#include "app.hpp"

#ifndef _WIN32
#include <mach-o/dyld.h>
#endif
#include <climits>
#include <cstdlib>
#include <sys/stat.h>

namespace {

auto usage( const char* argv0 ) -> void
{
	std::fprintf( stdout,
		"CAE Lobby (portable)\n"
		"usage: %s [--bind IP] [--auth-port N] [--lobby-port N] [--data DIR]\n"
		"          [--public-ip IP] [--log FILE] [--strict-password] [--single-play-min-time N]\n"
		"          [--state FILE] [--config FILE] [--wallet unlimited|normal] [--inventory unlimited|limited]\n"
		"          [--all-items-in-shop on|off]\n"
		"\n"
		"  --bind IP        address both servers listen on (default 127.0.0.1)\n"
		"  --auth-port N    auth server port (default 10002, as CombatArms.cfg AuthPort)\n"
		"  --lobby-port N   lobby server port (default 27016)\n"
		"  --data DIR       directory with master/*.json, the BR shop data\n"
		"                   (default: <binary dir>/data, then <binary dir>)\n"
		"  --state FILE     the user's account, inventory, inbox and equipment (JSON, written after\n"
		"                   every change; default: none, everything is lost when the lobby exits)\n"
		"  --config FILE    lobby.ini (wallet, inventory); written with the defaults when missing\n"
		"  --wallet MODE    unlimited (default): GP/NX 999,999,999 that never go down;\n"
		"                   normal: a real balance like the BR server\n"
		"  --inventory MODE unlimited (default): no item limit; limited: the BR limit of 250 items\n"
		"  --all-items-in-shop on|off  on (default): every item the client can show is in the shop\n"
		"                   (data/extra); off: the BR shop view\n"
		"  --public-ip IP   lobby IP sent to the client in the server list\n"
		"                   (default: --bind, or 127.0.0.1 when binding 0.0.0.0)\n"
		"  --log FILE       log file, appended (default ./cae-lobby.log)\n"
		"  --strict-password  only accept the default password (admin); otherwise any password works\n"
		"  --single-play-min-time N  seconds a finished single play game (not Bot Deathmatch) must\n"
		"                   last, shorter ones are answered as abuse like the lobby server does\n"
		"                   (default 180, 0 = off)\n",
		argv0 );
}

auto parse_port( const char* s, std::uint16_t& out ) -> bool
{
	char* end = nullptr;
	const long v = std::strtol( s, &end, 10 );
	if ( end == s || *end != '\0' || v <= 0 || v > 65535 ) return false;
	out = static_cast< std::uint16_t >( v );
	return true;
}

auto is_dir( const std::string& p ) -> bool
{
	struct stat st{};
	return ::stat( p.c_str(), &st ) == 0 && S_ISDIR( st.st_mode );
}

auto exe_dir() -> std::string
{
#ifdef _WIN32
    char path[32768]{};
    DWORD size=GetModuleFileNameA(nullptr,path,sizeof(path));
    if(!size || size>=sizeof(path))throw std::runtime_error("Executable path too long");
    std::string full(path,size);
    std::replace(full.begin(),full.end(),'\\','/');
#else
	std::uint32_t size = 0;
	::_NSGetExecutablePath( nullptr, &size );
	std::string path( size, '\0' );
	if ( ::_NSGetExecutablePath( path.data(), &size ) != 0 ) return ".";

	char resolved[ PATH_MAX ]{};
	std::string full = ::realpath( path.c_str(), resolved ) ? std::string{ resolved } : std::string{ path.c_str() };

#endif

	const auto slash = full.find_last_of( '/' );
	return slash == std::string::npos ? std::string{ "." } : full.substr( 0, slash );
}

}

int main( int argc, char** argv )
{
	// a vanished peer must never kill the process
	#ifndef _WIN32
    ::signal( SIGPIPE, SIG_IGN );
#endif

	auto& cfg = cae::config();

	// command line values win over lobby.ini (-1: not given)
	int cli_wallet = -1, cli_inventory = -1, cli_all_items = -1;

	for ( int i = 1; i < argc; ++i )
	{
		const std::string_view arg = argv[ i ];

		auto next = [ & ]() -> const char*
		{
			if ( i + 1 >= argc )
			{
				std::fprintf( stderr, "missing value for %s\n", argv[ i ] );
				std::exit( EXIT_FAILURE );
			}
			return argv[ ++i ];
		};

		if ( arg == "-h" || arg == "--help" )
		{
			usage( argv[ 0 ] );
			return EXIT_SUCCESS;
		}
		else if ( arg == "--bind" )       cfg.bind_ip   = next();
		else if ( arg == "--public-ip" )  cfg.public_ip = next();
		else if ( arg == "--data" )       cfg.data_dir  = next();
		else if ( arg == "--state" )      cfg.state_file  = next();
		else if ( arg == "--config" )     cfg.config_file = next();
		else if ( arg == "--wallet" || arg == "--inventory" )
		{
			const std::string_view v = next();
			const bool wallet = ( arg == "--wallet" );
			if ( v != "unlimited" && v != ( wallet ? "normal" : "limited" ) )
			{
				std::fprintf( stderr, "invalid %s: %.*s\n", argv[ i - 1 ], static_cast< int >( v.size() ), v.data() );
				return EXIT_FAILURE;
			}
			( wallet ? cli_wallet : cli_inventory ) = ( v == "unlimited" ) ? 1 : 0;
		}
		else if ( arg == "--all-items-in-shop" )
		{
			const std::string_view v = next();
			if ( v != "on" && v != "off" )
			{
				std::fprintf( stderr, "invalid --all-items-in-shop: %.*s\n", static_cast< int >( v.size() ), v.data() );
				return EXIT_FAILURE;
			}
			cli_all_items = ( v == "on" ) ? 1 : 0;
		}
		else if ( arg == "--log" )        cfg.log_file  = next();
		else if ( arg == "--strict-password" ) cfg.strict_password = true;
		else if ( arg == "--single-play-min-time" )
		{
			const char* v   = next();
			char*       end = nullptr;
			const long  n   = std::strtol( v, &end, 10 );
			if ( end == v || *end != '\0' || n < 0 || n > 86400 )
			{
				std::fprintf( stderr, "invalid --single-play-min-time: %s\n", v );
				return EXIT_FAILURE;
			}
			cfg.single_play_min_time = static_cast< std::uint32_t >( n );
		}
		else if ( arg == "--auth-port" || arg == "--lobby-port" )
		{
			std::uint16_t& dst = ( arg == "--auth-port" ) ? cfg.auth_port : cfg.lobby_port;
			const char* v = next();
			if ( !parse_port( v, dst ) )
			{
				std::fprintf( stderr, "invalid port: %s\n", v );
				return EXIT_FAILURE;
			}
		}
		else
		{
			std::fprintf( stderr, "unknown option: %s\n\n", argv[ i ] );
			usage( argv[ 0 ] );
			return EXIT_FAILURE;
		}
	}

	if ( cfg.auth_port == cfg.lobby_port )
	{
		std::fprintf( stderr, "--auth-port and --lobby-port must differ\n" );
		return EXIT_FAILURE;
	}

	if ( cfg.data_dir.empty() )
	{
		const std::string dir = exe_dir();
		cfg.data_dir = is_dir( dir + "/data" ) ? dir + "/data" : dir;
	}

	if ( !cfg.config_file.empty() )
	{
		std::string error;
		if ( !cae::load_lobby_ini( cfg.config_file, error ) )
		{
			std::fprintf( stderr, "%s\n", error.c_str() );
			return EXIT_FAILURE;
		}
	}
	if ( cli_wallet >= 0 ) cfg.wallet_unlimited = cli_wallet == 1;
	if ( cli_inventory >= 0 ) cfg.inventory_unlimited = cli_inventory == 1;
	if ( cli_all_items >= 0 ) cfg.all_items_in_shop = cli_all_items == 1;

	cae::log::set_file( cfg.log_file );

	std::int32_t exit_code = EXIT_FAILURE;

	const char* prev_loc = std::setlocale( LC_ALL, nullptr );
	const std::string saved_loc = prev_loc ? prev_loc : "";

	try
	{
		std::setlocale( LC_ALL, "" );

		auto app = std::make_unique<cae::c_app>();

		exit_code = app->run();
	}
	catch ( const std::exception& e )
	{
		std::fprintf( stderr, "CAE_LOBBY fatal: %s\n", e.what() );
	}

	if ( !saved_loc.empty() )
	{
		std::setlocale( LC_ALL, saved_loc.c_str() );
	}

	return exit_code;
}
