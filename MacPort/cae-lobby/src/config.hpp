#ifndef CAE_LOBBY_CONFIG_HPP
#define CAE_LOBBY_CONFIG_HPP

#include <cstdint>
#include <string>

namespace cae {

// Runtime configuration (set from the command line and lobby.ini in main.cpp).
// Defaults match the original Windows build, except the auth port: 10002 is what the game's
// CombatArms.cfg ([Connection] AuthPort, which wins over -authport) and MacPort/app/launcher.sh use
// (native/PLAN_1TO1.md K4).
struct config_t {
	std::string   bind_ip    = "127.0.0.1";
	std::string   public_ip;            // IP advertised to the client in the server list (defaults to bind_ip)
	std::uint16_t auth_port  = 10002;
	std::uint16_t lobby_port = 27016;
	std::string   data_dir;             // master/*.json (the BR shop data)
	std::string   log_file   = "cae-lobby.log";
	bool          strict_password = false;  // local emulator: any password unless --strict-password
	std::uint32_t single_play_min_time = 180;  // SINGLE_PLAY_ABUSE_TIME of the lobby server (seconds)

	std::string   state_file;           // --state: the user's durable state (empty: memory only)
	std::string   config_file;          // --config: lobby.ini (written with the defaults when missing)

	// EXT (user option, native/PLAN_SINGLEPLAYER.md 0.3/2): wallet = unlimited (default) shows the
	// GP / NX balance below and never takes anything off it; wallet = normal keeps a real balance
	// (CBT_User.Money, the billing balance) like the BR server.
	bool          wallet_unlimited    = true;
	// EXT (user option): inventory = unlimited (default) lifts the BR server's 250 items
	// (MAX_ITEM_NUM_PER_CHAR, CCharacterInventoryManager::CheckItemCount); the items past the 250
	// that fit CLR_CharItem follow it as LC_IvenItemSupply messages. inventory = limited keeps the
	// BR rule (ERR_NOT_ENOUGH_INVENTORY).
	bool          inventory_unlimited = true;
	// EXT (user option): all_items_in_shop = on (default) lists a product (data/extra,
	// MacPort/tools/all_items) for every item the client can show that the BR shop does not sell;
	// off keeps the BR shop view.
	bool          all_items_in_shop   = true;
};

// wallet = unlimited: the balance the client shows. The largest all-9 value of the top bar and
// the buy boxes ("999,999,999" fits every money field); GP + bonus GP and NX + prepaid NX - the
// client adds them as int - stay below INT_MAX.
constexpr std::uint32_t k_unlimited_gp      = 999'999'999;
constexpr std::uint32_t k_unlimited_nx      = 999'999'999;
constexpr std::uint32_t k_unlimited_prepaid = 999'999'999;

// MAX_ITEM_NUM_PER_CHAR (DISPLAY_ITEM_COUNT build): the inventory of CLR_CharItem and the BR limit
constexpr std::uint32_t k_max_item_num_per_char = 250;

inline auto config() -> config_t&
{
	static config_t c;
	return c;
}

inline auto advertised_ip() -> const std::string&
{
	auto& c = config();
	if ( !c.public_ip.empty() ) return c.public_ip;
	static const std::string loopback = "127.0.0.1";
	return ( c.bind_ip == "0.0.0.0" ) ? loopback : c.bind_ip;
}

// lobby.ini: "key = value" lines, '#' / ';' comments, [sections] ignored. Unknown keys are logged.
// Returns false when the file exists but has a bad value (the message says which).
auto load_lobby_ini( const std::string& path, std::string& error ) -> bool;

}

#endif // !CAE_LOBBY_CONFIG_HPP
