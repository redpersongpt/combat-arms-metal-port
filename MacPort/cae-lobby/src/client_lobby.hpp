#ifndef CAE_LOBBY_CLIENT_LOBBY_HPP
#define CAE_LOBBY_CLIENT_LOBBY_HPP

#include "protocol_base.hpp"

namespace cae {

enum class client_type {
	none    = 0x0,
	user    = 0x1,
	master  = 0x2,
	referee = 0x3,
	helper  = 0x4
};

enum class balance_type {
	gp      = 0x0,
	nx      = 0x1,
	prepaid = 0x2
};

namespace shared {

// _VOICE_CHANNEL_SERVER_INFO__TO_USER
struct voice_channel_t {
	std::uint32_t             voice_channel_server_enabled;
	std::array< char16_t, 65 > voice_channel_server_uri;
	std::array< char16_t, 65 > voice_echo_channel_uri;
};
static_assert( sizeof( voice_channel_t ) == 0x108 );



// EchoServerGroup
#pragma pack(push, 2)
struct echo_server_group_t {
	std::uint32_t                   lobby_server_id;
	std::uint16_t                   port;
	std::array< std::uint32_t, 10 > addrs;
};
#pragma pack(pop)
static_assert( sizeof( echo_server_group_t ) == 0x2E );



// _CHANNEL_PROPERTY (BR only)
struct channel_property_t {
	std::uint32_t room_user_limit;
};



// _CHANNEL_INFO: BR (__BR) appends _CHANNEL_PROPERTY, 94 bytes. Without it every channel after
// the first was read 4 bytes off and the client took m_dwRoomUserLimit from the next entry.
#pragma pack(push, 1)
struct channel_info_t {
	std::uint32_t             channel_id;
	std::array< char16_t, 33 > channel_name;
	std::int32_t              channel_state;
	std::uint32_t             max_user_num;
	std::uint32_t             user_num;
	std::uint32_t             max_gm_num;
	std::uint32_t             gm_num;
	channel_property_t        channel_property;
};
#pragma pack(pop)
static_assert( sizeof( channel_info_t ) == 0x5E );



#pragma pack(push, 1)
struct server_info_t {
	struct lobby_property_t {
		bool ladder;
		bool clan;
		bool recreation;
		bool newbie;
		bool black_market;
		bool nation;
	};
	static_assert( sizeof( lobby_property_t ) == 0x6 );

	std::uint32_t                   server_id;
	std::array< char16_t, 33 >       server_name;
	std::array< char16_t, 33 >       server_ip;
	std::uint32_t                   server_port;
	std::uint32_t                   server_state;
	std::uint32_t                   max_user_num;
	std::uint32_t                   user_num;
	std::uint32_t                   max_gm_num;
	std::uint32_t                   gm_num;
	std::uint32_t                   min_grade_level;
	std::uint32_t                   max_grade_level;
	float                           min_kd_ratio;
	float                           max_kd_ratio;
	std::uint32_t                   min_nx_rank;
	float                           exp_ratio;
	float                           gp_ratio;
	lobby_property_t                property;
	std::uint32_t                   allowed_nation_count;
	std::array< std::uint8_t, 200 > allowed_nation_index;
	std::uint32_t                   blocked_nation_count;
	std::array< std::uint8_t, 200 > blocked_nation_index;
	std::uint32_t                   not_allowed_message_index;
	std::array< std::uint32_t, 2 >  nation;
	std::uint32_t                   server_level;
	std::uint32_t                   open_mode;
	std::array< std::uint32_t, 3 >  open_map;
	std::uint32_t                   server_list_view_order;
	std::uint32_t                   crowd_control_data;
	char                            group_id;
	std::int32_t                    daily_job_enable;
	echo_server_group_t             echo_server_group;
};
#pragma pack(pop)
static_assert( sizeof( server_info_t ) == 0x2B5 );



// SESSION
struct session_t {
	std::uint32_t server;
	std::uint32_t server_id;
	std::uint32_t session_id;
	std::uint32_t session_key;
};



struct open_mode_t {
	std::uint32_t map_id;
	std::uint32_t open_mode;
	std::uint32_t default_map;
	std::uint32_t official;
	std::uint32_t default_official;
};
static_assert( sizeof( open_mode_t ) == 0x14 );



struct char_item_t {
	char_item_t() :
		function_info{ -1, -1 },
		item_slot_state{ -2, -2, -2 }
	{}

	std::uint32_t                  uitem_id;
	std::uint32_t                  item_no;
	std::array< std::uint32_t, 2 > parent_uitem_id;
	std::uint32_t                  is_used;
	FILETIME                       start_time;
	FILETIME                       end_time;
	std::uint32_t                  use_type;
	std::uint32_t                  remain_count;
	std::uint32_t                  default_weapon_type;
	std::array< std::int32_t, 2 >  function_info;
	std::uint32_t                  remain_period;
	std::array< std::int32_t, 3 >  item_slot_state;
};
static_assert( sizeof( char_item_t ) == 0x48 );



#pragma pack(push, 2)
struct channel_user_t {
	std::uint32_t             uid;
	std::uint32_t             cid;
	std::array< char16_t, 17 > char_name;
	std::uint32_t             exp;
	std::uint32_t             clan_uid;
	std::uint32_t             emblem;
	std::uint32_t             background;
	std::uint32_t             nick_name_color_id;
	std::uint32_t             nation_index;
	client_type               client_type;
	std::uint32_t             mgm_user_type;
	std::uint32_t             mgm_relation_count;
	std::uint32_t             rank_emblem;
	std::uint32_t             nation_emblem;
	float                     mmr;
};
#pragma pack(pop)
static_assert( sizeof( channel_user_t ) == 0x5A );



#pragma pack(push, 1)
struct query_user_info_t {
	std::uint32_t                  uid;
	std::uint32_t                  cid;
	std::array< char16_t, 17 >      char_name;
	std::uint32_t                  exp;
	std::uint32_t                  head_shot;
	std::uint32_t                  kill_num;
	std::uint32_t                  dead_num;
	std::uint32_t                  win;
	std::uint32_t                  lose;
	std::uint32_t                  rank;
	std::uint32_t                  grade_level;
	std::uint32_t                  clan_uid;
	std::array< char16_t, 17 >      clan_name;
	std::uint32_t                  cur_clan_win;
	std::uint32_t                  cur_clan_lose;
	std::uint32_t                  cur_clan_kill;
	std::uint32_t                  cur_clan_dead;
	std::uint32_t                  clan_win;
	std::uint32_t                  clan_lose;
	std::uint32_t                  clan_kill;
	std::uint32_t                  clan_dead;
	std::uint32_t                  emblem;
	std::uint32_t                  background;
	std::uint32_t                  nick_name_color_id;
	std::uint32_t                  clan_name_color_id;
	std::uint32_t                  nation_index;
	std::uint32_t                  coop_kill;
	std::uint32_t                  coop_dead;
	std::uint32_t                  coop_head_shot;
	std::uint32_t                  coop_combo;
	std::uint32_t                  coop_total_play;
	std::uint32_t                  coop_success;
	std::uint32_t                  coop_infect_kill;
	std::uint32_t                  coop_infect_dead;
	std::uint32_t                  coop_infect_head_shot;
	std::uint32_t                  coop_infect_combo;
	std::uint32_t                  coop_infect_total_play;
	std::uint32_t                  coop_infect_success;
	std::uint32_t                  coop_mine_shaft_kill;
	std::uint32_t                  coop_mine_shaft_dead;
	std::uint32_t                  coop_mine_shaft_head_shot;
	std::uint32_t                  coop_mine_shaft_combo;
	std::uint32_t                  coop_mine_shaft_total_play;
	std::uint32_t                  coop_mine_shaft_success;
	std::uint32_t                  coop_desert_fox_kill;
	std::uint32_t                  coop_desert_fox_dead;
	std::uint32_t                  coop_desert_fox_head_shot;
	std::uint32_t                  coop_desert_fox_combo;
	std::uint32_t                  coop_desert_fox_total_play;
	std::uint32_t                  coop_desert_fox_success;
	std::uint32_t                  coop_nemexis_kill;
	std::uint32_t                  coop_nemexis_dead;
	std::uint32_t                  coop_nemexis_head_shot;
	std::uint32_t                  coop_nemexis_combo;
	std::uint32_t                  coop_nemexis_total_play;
	std::uint32_t                  coop_nemexis_success;
	std::uint32_t                  coop_labs_kill;
	std::uint32_t                  coop_labs_dead;
	std::uint32_t                  coop_labs_head_shot;
	std::uint32_t                  coop_labs_combo;
	std::uint32_t                  coop_labs_total_play;
	std::uint32_t                  coop_labs_success;
	std::uint32_t                  coop_infected_ship_kill;
	std::uint32_t                  coop_infected_ship_dead;
	std::uint32_t                  coop_infected_ship_head_shot;
	std::uint32_t                  coop_infected_ship_combo;
	std::uint32_t                  coop_infected_ship_play_num;
	std::uint32_t                  coop_infected_ship_success;
	std::uint32_t                  coop_new_cabin_fever_2_kill;
	std::uint32_t                  coop_new_cabin_fever_2_dead;
	std::uint32_t                  coop_new_cabin_fever_2_head_shot;
	std::uint32_t                  coop_new_cabin_fever_2_combo;
	std::uint32_t                  coop_new_cabin_fever_2_play_num;
	std::uint32_t                  coop_new_cabin_fever_2_success;
	std::uint32_t                  rec_head_shot;
	std::uint32_t                  rec_kill_num;
	std::uint32_t                  rec_dead_num;
	std::uint32_t                  rec_win;
	std::uint32_t                  rec_lose;
	std::uint32_t                  rec_clan_win;
	std::uint32_t                  rec_clan_lose;
	std::uint32_t                  rec_clan_kill;
	std::uint32_t                  rec_clan_dead;
	std::uint32_t                  rec_cur_clan_win;
	std::uint32_t                  rec_cur_clan_lose;
	std::uint32_t                  rec_cur_clan_kill;
	std::uint32_t                  rec_cur_clan_dead;
	std::uint32_t                  rec_coop_kill;
	std::uint32_t                  rec_coop_dead;
	std::uint32_t                  rec_coop_head_shot;
	std::uint32_t                  rec_coop_combo;
	std::uint32_t                  rec_coop_total_play;
	std::uint32_t                  rec_coop_success;
	std::uint32_t                  rec_coop_infect_kill;
	std::uint32_t                  rec_coop_infect_dead;
	std::uint32_t                  rec_coop_infect_head_shot;
	std::uint32_t                  rec_coop_infect_combo;
	std::uint32_t                  rec_coop_infect_total_play;
	std::uint32_t                  rec_coop_infect_success;
	std::uint32_t                  rec_coop_mine_shaft_kill;
	std::uint32_t                  rec_coop_mine_shaft_dead;
	std::uint32_t                  rec_coop_mine_shaft_head_shot;
	std::uint32_t                  rec_coop_mine_shaft_combo;
	std::uint32_t                  rec_coop_mine_shaft_total_play;
	std::uint32_t                  rec_coop_mine_shaft_success;
	std::uint32_t                  rec_coop_desert_fox_kill;
	std::uint32_t                  rec_coop_desert_fox_dead;
	std::uint32_t                  rec_coop_desert_fox_head_shot;
	std::uint32_t                  rec_coop_desert_fox_combo;
	std::uint32_t                  rec_coop_desert_fox_total_play;
	std::uint32_t                  rec_coop_desert_fox_success;
	std::uint32_t                  rec_coop_nemexis_kill;
	std::uint32_t                  rec_coop_nemexis_dead;
	std::uint32_t                  rec_coop_nemexis_head_shot;
	std::uint32_t                  rec_coop_nemexis_combo;
	std::uint32_t                  rec_coop_nemexis_total_play;
	std::uint32_t                  rec_coop_nemexis_success;
	std::uint32_t                  rec_coop_labs_kill;
	std::uint32_t                  rec_coop_labs_dead;
	std::uint32_t                  rec_coop_labs_head_shot;
	std::uint32_t                  rec_coop_labs_combo;
	std::uint32_t                  rec_coop_labs_total_play;
	std::uint32_t                  rec_coop_labs_success;
	std::uint32_t                  rec_coop_infected_ship_kill;
	std::uint32_t                  rec_coop_infected_ship_dead;
	std::uint32_t                  rec_coop_infected_ship_head_shot;
	std::uint32_t                  rec_coop_infected_ship_combo;
	std::uint32_t                  rec_coop_infected_ship_play_num;
	std::uint32_t                  rec_coop_infected_ship_success;
	std::uint32_t                  rec_coop_new_cabin_fever_2_kill;
	std::uint32_t                  rec_coop_new_cabin_fever_2_dead;
	std::uint32_t                  rec_coop_new_cabin_fever_2_head_shot;
	std::uint32_t                  rec_coop_new_cabin_fever_2_combo;
	std::uint32_t                  rec_coop_new_cabin_fever_2_play_num;
	std::uint32_t                  rec_coop_new_cabin_fever_2_success;
	std::array< std::uint32_t, 6 > prev_season_rank;
	std::uint32_t                  rank_emblem;
	std::uint32_t                  nation_emblem;
	float                          mmr;
};
#pragma pack(pop)
static_assert( sizeof( query_user_info_t ) == 0x27C );



struct channel_user_info_t : query_user_info_t {
	client_type client_type;
};
static_assert( sizeof( channel_user_info_t ) == 0x280 );



struct prices_t {
	std::uint32_t id;
	std::uint32_t price;
	std::uint32_t base_price;
};



#pragma pack(push, 1)
struct store_item_t {
	std::uint32_t             inbox_uproduct_id;
	std::uint32_t             product_id;
	std::uint32_t             gift_type;
	std::uint32_t             confirm;
	std::array< char16_t, 17 > sender_char_name;
	FILETIME                  time;
	std::array< char16_t, 67 > gift_message;
	FILETIME                  end_time;

	auto set_sender( std::u16string_view sender ) -> void
	{
		if ( !sender.empty() )
		{
			if ( sender.size() >= this->sender_char_name.size() )
			{
				sender = sender.substr(
					0,
					std::min(
						sender.size(),
						this->sender_char_name.size() - 1
					)
				);
			}

			std::memcpy(
				this->sender_char_name.data(),
				sender.data(),
				sender.size() * sizeof( char16_t )
			);
		}
	}
	auto set_message( std::u16string_view message ) -> void
	{
		if ( !message.empty() )
		{
			if ( message.size() >= this->gift_message.size() )
			{
				message = message.substr(
					0,
					std::min(
						message.size(),
						this->gift_message.size() - 1
					)
				);
			}

			std::memcpy(
				this->gift_message.data(),
				message.data(),
				message.size() * sizeof( char16_t )
			);
		}
	}
};
#pragma pack(pop)
static_assert( sizeof( store_item_t ) == 0xC8 );



struct items_from_gacha_to_client_t {
	std::uint32_t item_no;
	std::uint32_t consume_type;
	std::uint32_t period;
	std::uint32_t gp;
	std::uint32_t exp;
};

}

namespace {

enum EQUIP_TYPE_ : std::int32_t {
	EQUIP_TYPE_ITEM_RELEASE = -1,
	EQUIP_TYPE_ITEM_ASSULT_EQUIP = 0x0,
	EQUIP_TYPE_ITEM_SUBGUN_EQUIP = 0x1,
	EQUIP_TYPE_ITEM_KNIFE_EQUIP = 0x2,
	EQUIP_TYPE_ITEM_BOMB_EQUIP = 0x3,
	EQUIP_TYPE_ITEM_HELMET_EQUIP = 0x4,
	EQUIP_TYPE_ITEM_FACE_EQUIP = 0x5,
	EQUIP_TYPE_ITEM_GOGGLE_EQUIP = 0x6,
	EQUIP_TYPE_ITEM_MUNIFORM_EQUIP = 0x7,
	EQUIP_TYPE_ITEM_BUNIFORM_EQUIP = 0x8,
	EQUIP_TYPE_ITEM_BACKPACK_EQUIP = 0x9,
	EQUIP_TYPE_ITEM_BACKPACK_SLOT1 = 0xA,
	EQUIP_TYPE_ITEM_BACKPACK_SLOT2 = 0xB,
	EQUIP_TYPE_ITEM_BACKPACK_SLOT3 = 0xC,
	EQUIP_TYPE_ITEM_BACKPACK_SLOT4 = 0xD,
	EQUIP_TYPE_ITEM_FIGURE_EQUIP = 0xE,
	EQUIP_TYPE_ITEM_COSMETIC_CHARACTER = 0xF,
	EQUIP_TYPE_ITEM_COSMETIC_HEAD = 0x10,
	EQUIP_TYPE_ITEM_COSMETIC_FACE = 0x11,
	EQUIP_TYPE_ITEM_COSMETIC_VEST = 0x12,
	EQUIP_TYPE_ITEM_COSMETIC_BACKPACK = 0x13,
	EQUIP_TYPE_ITEM_EQUIP_NUM = 0x14,
	EQUIP_TYPE_ITEM_FREEPASS_EQUIP_NUM = 0xF,
	EQUIP_TYPE_ITEM_PERK_SLOT1 = 0x15,
	EQUIP_TYPE_ITEM_PERK_SLOT2 = 0x16,
	EQUIP_TYPE_ITEM_PERK_SLOT3 = 0x17,
	EQUIP_TYPE_ITEM_OPTION_WEAPON = 0x18,
	EQUIP_TYPE_ITEM_OPTION_GEAR = 0x19,
};

enum EQUIP_PAGE_ : std::int32_t {
	EQUIP_PAGE_NORMAL = 0x0,
	EQUIP_PAGE_OFCR   = 0x1,
	EQUIP_PAGE_MAX    = 0x2,
};


[[maybe_unused]] std::string_view get_equip_type( const std::int32_t equip_type )
{
	switch ( equip_type )
	{
	case EQUIP_TYPE_ITEM_RELEASE:            return "EQUIP_TYPE_ITEM_RELEASE";
	case EQUIP_TYPE_ITEM_ASSULT_EQUIP:       return "EQUIP_TYPE_ITEM_ASSULT_EQUIP";
	case EQUIP_TYPE_ITEM_SUBGUN_EQUIP:       return "EQUIP_TYPE_ITEM_SUBGUN_EQUIP";
	case EQUIP_TYPE_ITEM_KNIFE_EQUIP:        return "EQUIP_TYPE_ITEM_KNIFE_EQUIP";
	case EQUIP_TYPE_ITEM_BOMB_EQUIP:         return "EQUIP_TYPE_ITEM_BOMB_EQUIP";
	case EQUIP_TYPE_ITEM_HELMET_EQUIP:       return "EQUIP_TYPE_ITEM_HELMET_EQUIP";
	case EQUIP_TYPE_ITEM_FACE_EQUIP:         return "EQUIP_TYPE_ITEM_FACE_EQUIP";
	case EQUIP_TYPE_ITEM_GOGGLE_EQUIP:       return "EQUIP_TYPE_ITEM_GOGGLE_EQUIP";
	case EQUIP_TYPE_ITEM_MUNIFORM_EQUIP:     return "EQUIP_TYPE_ITEM_MUNIFORM_EQUIP";
	case EQUIP_TYPE_ITEM_BUNIFORM_EQUIP:     return "EQUIP_TYPE_ITEM_BUNIFORM_EQUIP";
	case EQUIP_TYPE_ITEM_BACKPACK_EQUIP:     return "EQUIP_TYPE_ITEM_BACKPACK_EQUIP";
	case EQUIP_TYPE_ITEM_BACKPACK_SLOT1:     return "EQUIP_TYPE_ITEM_BACKPACK_SLOT1";
	case EQUIP_TYPE_ITEM_BACKPACK_SLOT2:     return "EQUIP_TYPE_ITEM_BACKPACK_SLOT2";
	case EQUIP_TYPE_ITEM_BACKPACK_SLOT3:     return "EQUIP_TYPE_ITEM_BACKPACK_SLOT3";
	case EQUIP_TYPE_ITEM_BACKPACK_SLOT4:     return "EQUIP_TYPE_ITEM_BACKPACK_SLOT4";
	case EQUIP_TYPE_ITEM_FIGURE_EQUIP:       return "EQUIP_TYPE_ITEM_FIGURE_EQUIP";
	case EQUIP_TYPE_ITEM_COSMETIC_CHARACTER: return "EQUIP_TYPE_ITEM_COSMETIC_CHARACTER|EQUIP_TYPE_ITEM_FREEPASS_EQUIP_NUM";
	case EQUIP_TYPE_ITEM_COSMETIC_HEAD:      return "EQUIP_TYPE_ITEM_COSMETIC_HEAD";
	case EQUIP_TYPE_ITEM_COSMETIC_FACE:      return "EQUIP_TYPE_ITEM_COSMETIC_FACE";
	case EQUIP_TYPE_ITEM_COSMETIC_VEST:      return "EQUIP_TYPE_ITEM_COSMETIC_VEST";
	case EQUIP_TYPE_ITEM_COSMETIC_BACKPACK:  return "EQUIP_TYPE_ITEM_COSMETIC_BACKPACK";
	case EQUIP_TYPE_ITEM_EQUIP_NUM:          return "EQUIP_TYPE_ITEM_EQUIP_NUM";
	case EQUIP_TYPE_ITEM_PERK_SLOT1:         return "EQUIP_TYPE_ITEM_PERK_SLOT1";
	case EQUIP_TYPE_ITEM_PERK_SLOT2:         return "EQUIP_TYPE_ITEM_PERK_SLOT2";
	case EQUIP_TYPE_ITEM_PERK_SLOT3:         return "EQUIP_TYPE_ITEM_PERK_SLOT3";
	case EQUIP_TYPE_ITEM_OPTION_WEAPON:      return "EQUIP_TYPE_ITEM_OPTION_WEAPON";
	case EQUIP_TYPE_ITEM_OPTION_GEAR:        return "EQUIP_TYPE_ITEM_OPTION_GEAR";
	default:                                 return "EQUIP_TYPE_";
	}
}

}



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CA_AUTH*
////////////////////////////////////////////////////////////////////////////////
#pragma pack(push, 1)
/**
 * @brief CA_NAuthEx - sent by CCBAGameClientShell::LogInAuthSvr (866 bytes).
 * BR is not a _VALOFE_ build: the account is m_szNexonID[NEXON_ID_LENGTH + 1] (32 + 1), not the
 * 4096-character Valofe passport the original CAE assumed, so the password used to be read from
 * past the end of the packet.
 */
struct ca_nauth_ex : c_protocol {
	static constexpr std::int32_t ID = CA_NAUTH;

	std::array< char16_t, 32 + 1 > nexon_id;
	std::array< char16_t, 64 + 1 > password;
	std::array< char16_t, 19 + 1 > mac_address;
	std::uint32_t             partner_code;
	std::array< char16_t, 40 + 1 > hwid;
	std::array< char16_t, 64 + 1 > identifier;
	std::array< char16_t, 64 + 1 > processor_type;
	std::array< char16_t, 64 + 1 > video;
	std::array< char16_t, 64 + 1 > os;
	std::uint32_t             total_mem;
	std::uint32_t             use_mem;
	std::uint32_t             cpu_speed;
	std::uint32_t             graphic_engine_version;
};
#pragma pack(pop)



#pragma pack(push, 2)
/**
 * @brief CAR_NAuth - CCBAGameClientShell::NAuthLoginAck
 */
struct car_nauth : c_response {
	static constexpr std::int32_t ID = CAR_NAUTH;

	std::int32_t               pi_error_code;
	std::uint32_t              uid;
	std::uint32_t              exp;
	std::uint32_t              clan_uid;
	std::uint32_t              kill;
	std::uint32_t              death;
	client_type                client_type;
	std::uint32_t              remain_block_days;
	std::uint32_t              nx_rank;
	std::uint32_t              region_id;
	std::int32_t               user_banner_url;
	std::array< char16_t, 128 > banner_url;
	std::array< char16_t, 33 >  nexon_id;
	shared::voice_channel_t    server_info_to_user;
	std::uint32_t              is_pc_room;
	std::uint32_t              rank_emblem;
	std::uint32_t              nation_emblem;

	auto make( c_packet& packet ) -> void;
};
#pragma pack(pop)




////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CA_CHAR*
////////////////////////////////////////////////////////////////////////////////

#pragma pack(push, 1)
/**
 * @brief CA_CharCreate (46 bytes). The nation code only exists in CA_CharCreateEx (VERSION_EU).
 */
struct ca_char_create : c_protocol {
	static constexpr std::int32_t ID = CA_CHARCREATE;

	std::uint32_t             face;
	std::array< char16_t, 17 > char_name;
};
#pragma pack(pop)



/**
 * @brief CAR_CharCreate - CCBAGameClientShell::AuthCharNewAck
 */
struct car_char_create : c_response {
	static constexpr std::int32_t ID = CAR_CHARCREATE;

	std::uint32_t              uid;
	client_type                client_type;
	std::int32_t               user_banner_url;
	std::array< char16_t, 128 > banner_url;
	shared::voice_channel_t    server_info_to_user;

	auto make( c_packet& packet ) -> void;
};




////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CA_*
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CAR_ServerSelect - CCBAGameClientShell::AuthCharNewAck
 */
struct car_server_select : c_response {
	static constexpr std::int32_t ID = CAR_SERVER_SELECT;

	shared::session_t session;

	auto make( c_packet& packet ) -> void;
};



#pragma pack(push, 1)
/**
 * @brief CAR_ErrorMsg - CCBAGameClientShell::AuthErrorMsgAck (1058 bytes, always the whole struct:
 * the server's Init() zeroes it and sets SetSize( sizeof )).
 */
struct car_error_msg : c_response {
	static constexpr std::int32_t ID = CAR_ERROR_MSG;

	std::uint32_t               reply_code;                 // m_dwResult
	std::uint32_t               sub_err_code;
	std::array< char16_t, 4 >   language;                   // NATION_CODE_LENGTH + 1
	std::array< char16_t, 513 > error_msg;                  // MAX_AUTH_ERROR_MESSAGE_LENGTH + 1

	auto set_language( std::u16string_view s ) -> void;
	auto set_error_msg( std::u16string_view s ) -> void;
	auto make( c_packet& packet ) -> void;
};
#pragma pack(pop)



/**
 * @brief AC_ServerList - CCBAGameClientShell::AuthServerList
 */
struct ac_server_list : c_protocol {
	static constexpr std::int32_t ID = AC_SERVER_LIST;

	std::int32_t                            success;
	std::uint32_t                           error_code;
	std::int32_t                            pi_error_code;
	std::uint32_t                           region_id;
	std::int32_t                            region_option;
	std::uint32_t                           default_lobby_id;
	std::int32_t                            use_newbie_server;
	std::uint32_t                           try_count;
	std::uint32_t                           try_second;
	std::uint32_t                           nation_index_ip;

	std::uint32_t                           num_servers;
	std::array< shared::server_info_t, 20 > servers;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_CHAR*
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CL_CharLogin
 */
struct cl_char_login : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_LOGIN;

	shared::session_t move_session;
	std::uint32_t     uid;
};



/**
 * @brief CLR_CharLogin - CCBAGameClientShell::CLRCharLoginAck (148 bytes).
 * BR builds neither _CouponExchange (m_dwCurrentCouponExchangeNo) nor _LEVELUP_EX_
 * (m_dwGradeUpReward[5]); with them m_ftCreateDate and everything after it were 24 bytes off.
 */
struct clr_char_login : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_LOGIN;

	SYSTEMTIME                     server_time;
	std::uint32_t                  sid;
	std::int32_t                   cafe;
	std::uint32_t                  current_sell_back_price_no;
	std::uint32_t                  current_product_price_no;
	std::uint32_t                  current_shop_view_no;
	std::uint32_t                  current_gift_type_no;
	std::uint32_t                  current_hot_items_no;
	std::uint32_t                  current_new_items_no;
	std::uint32_t                  current_sale_items_no;
	std::uint32_t                  current_mode_set_id;
	std::uint32_t                  current_mode_no;
	std::uint32_t                  current_sale_block_no;
	std::uint32_t                  current_sale_unlock_no;
	std::uint32_t                  current_forge_no;
	std::uint32_t                  game_stage_un_lock_version;
	std::uint32_t                  current_word_filter_no;
	std::uint32_t                  current_first_buy_product_no;
	std::uint32_t                  seasonal_ranking_verson;
	std::uint32_t                  current_mgm_mission_info_no;
	std::uint32_t                  current_ladder_no;
	FILETIME                       create_date;
	std::uint32_t                  recommend_user_type;
	std::uint32_t                  rank_mark_emblem;
	FILETIME                       rank_enddate;
	std::uint32_t                  nation_mark_emblem;
	FILETIME                       nation_enddate;

	auto make( c_packet& packet ) -> void;
};



#pragma pack(push, 2)
/**
 * @brief CLR_CharInfo - CCBAGameClientShell::CLRCharInfoAck
 */
struct clr_char_info : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_INFO;

	std::uint32_t                  uid;
	std::array< char16_t, 33 >      nexon_id;
	std::array< char16_t, 17 >      char_name;
	std::uint32_t                  face_type;
	std::uint32_t                  money;
	std::uint32_t                  exp;
	std::uint32_t                  head_shot;
	std::uint32_t                  kill_num;
	std::uint32_t                  dead_num;
	std::uint32_t                  win;
	std::uint32_t                  lose;
	std::uint32_t                  user_type;
	std::uint32_t                  total_rank;
	std::uint32_t                  grade_level;
	std::uint32_t                  mask_game_code_group;
	std::uint32_t                  clan_uid;
	std::array< char16_t, 17 >      clan_name;
	std::uint32_t                  clan_user_type;
	std::uint32_t                  option;
	std::uint32_t                  cur_clan_win;
	std::uint32_t                  cur_clan_lose;
	std::uint32_t                  cur_clan_kill;
	std::uint32_t                  cur_clan_dead;
	std::uint32_t                  clan_win;
	std::uint32_t                  clan_lose;
	std::uint32_t                  clan_kill;
	std::uint32_t                  clan_dead;
	std::uint32_t                  emblem;
	std::uint32_t                  background;
	std::uint32_t                  confirm_num;
	std::uint32_t                  nick_name_color_id;
	std::uint32_t                  clan_name_color_id;
	std::uint32_t                  nick_name_emblem;
	std::uint32_t                  nick_name_background;
	std::uint32_t                  em_normal;
	FILETIME                       shutup_end_time;
	std::uint32_t                  used_nx;
	std::uint32_t                  nx_rank;
	std::uint32_t                  clan_pass_ticket;
	std::uint32_t                  nation_index;
	std::uint32_t                  coop_kill;
	std::uint32_t                  coop_dead;
	std::uint32_t                  coop_head_shot;
	std::uint32_t                  coop_combo;
	std::uint32_t                  coop_total_play;
	std::uint32_t                  coop_success;
	std::uint32_t                  coop_infect_kill;
	std::uint32_t                  coop_infect_dead;
	std::uint32_t                  coop_infect_head_shot;
	std::uint32_t                  coop_infect_combo;
	std::uint32_t                  coop_infect_total_play;
	std::uint32_t                  coop_infect_success;
	std::uint32_t                  coop_mine_shaft_kill;
	std::uint32_t                  coop_mine_shaft_dead;
	std::uint32_t                  coop_mine_shaft_head_shot;
	std::uint32_t                  coop_mine_shaft_combo;
	std::uint32_t                  coop_mine_shaft_total_play;
	std::uint32_t                  coop_mine_shaft_success;
	std::uint32_t                  coop_desert_fox_kill;
	std::uint32_t                  coop_desert_fox_dead;
	std::uint32_t                  coop_desert_fox_head_shot;
	std::uint32_t                  coop_desert_fox_combo;
	std::uint32_t                  coop_desert_fox_total_play;
	std::uint32_t                  coop_desert_fox_success;
	std::uint32_t                  coop_nemexis_kill;
	std::uint32_t                  coop_nemexis_dead;
	std::uint32_t                  coop_nemexis_head_shot;
	std::uint32_t                  coop_nemexis_combo;
	std::uint32_t                  coop_nemexis_total_play;
	std::uint32_t                  coop_nemexis_success;
	std::uint32_t                  em_super;
	std::int32_t                   em_restricted;
	FILETIME                       em_end_date;
	std::uint32_t                  rec_head_shot;
	std::uint32_t                  rec_kill_num;
	std::uint32_t                  rec_dead_num;
	std::uint32_t                  rec_win;
	std::uint32_t                  rec_lose;
	std::uint32_t                  rec_clan_win;
	std::uint32_t                  rec_clan_lose;
	std::uint32_t                  rec_clan_kill;
	std::uint32_t                  rec_clan_dead;
	std::uint32_t                  rec_cur_clan_win;
	std::uint32_t                  rec_cur_clan_lose;
	std::uint32_t                  rec_cur_clan_kill;
	std::uint32_t                  rec_cur_clan_dead;
	std::uint32_t                  rec_coop_kill;
	std::uint32_t                  rec_coop_dead;
	std::uint32_t                  rec_coop_head_shot;
	std::uint32_t                  rec_coop_combo;
	std::uint32_t                  rec_coop_total_play;
	std::uint32_t                  rec_coop_success;
	std::uint32_t                  rec_coop_infect_kill;
	std::uint32_t                  rec_coop_infect_dead;
	std::uint32_t                  rec_coop_infect_head_shot;
	std::uint32_t                  rec_coop_infect_combo;
	std::uint32_t                  rec_coop_infect_total_play;
	std::uint32_t                  rec_coop_infect_success;
	std::uint32_t                  rec_coop_mine_shaft_kill;
	std::uint32_t                  rec_coop_mine_shaft_dead;
	std::uint32_t                  rec_coop_mine_shaft_head_shot;
	std::uint32_t                  rec_coop_mine_shaft_combo;
	std::uint32_t                  rec_coop_mine_shaft_total_play;
	std::uint32_t                  rec_coop_mine_shaft_success;
	std::uint32_t                  rec_coop_desert_fox_kill;
	std::uint32_t                  rec_coop_desert_fox_dead;
	std::uint32_t                  rec_coop_desert_fox_head_shot;
	std::uint32_t                  rec_coop_desert_fox_combo;
	std::uint32_t                  rec_coop_desert_fox_total_play;
	std::uint32_t                  rec_coop_desert_fox_success;
	std::uint32_t                  rec_coop_nemexis_kill;
	std::uint32_t                  rec_coop_nemexis_dead;
	std::uint32_t                  rec_coop_nemexis_head_shot;
	std::uint32_t                  rec_coop_nemexis_combo;
	std::uint32_t                  rec_coop_nemexis_total_play;
	std::uint32_t                  rec_coop_nemexis_success;
	std::uint32_t                  coop_labs_kill;
	std::uint32_t                  coop_labs_dead;
	std::uint32_t                  coop_labs_head_shot;
	std::uint32_t                  coop_labs_combo;
	std::uint32_t                  coop_labs_total_play;
	std::uint32_t                  coop_labs_success;
	std::uint32_t                  rec_coop_labs_kill;
	std::uint32_t                  rec_coop_labs_dead;
	std::uint32_t                  rec_coop_labs_head_shot;
	std::uint32_t                  rec_coop_labs_combo;
	std::uint32_t                  rec_coop_labs_total_play;
	std::uint32_t                  rec_coop_labs_success;
	std::uint32_t                  coop_infected_ship_kill;
	std::uint32_t                  coop_infected_ship_dead;
	std::uint32_t                  coop_infected_ship_head_shot;
	std::uint32_t                  coop_infected_ship_combo;
	std::uint32_t                  coop_infected_ship_play_num;
	std::uint32_t                  coop_infected_ship_success;
	std::uint32_t                  rec_coop_infected_ship_kill;
	std::uint32_t                  rec_coop_infected_ship_dead;
	std::uint32_t                  rec_coop_infected_ship_head_shot;
	std::uint32_t                  rec_coop_infected_ship_combo;
	std::uint32_t                  rec_coop_infected_ship_play_num;
	std::uint32_t                  rec_coop_infected_ship_success;
	std::uint32_t                  coop_new_cabin_fever_2_kill;
	std::uint32_t                  coop_new_cabin_fever_2_dead;
	std::uint32_t                  coop_new_cabin_fever_2_head_shot;
	std::uint32_t                  coop_new_cabin_fever_2_combo;
	std::uint32_t                  coop_new_cabin_fever_2_play_num;
	std::uint32_t                  coop_new_cabin_fever_2_success;
	std::uint32_t                  rec_coop_new_cabin_fever_2_kill;
	std::uint32_t                  rec_coop_new_cabin_fever_2_dead;
	std::uint32_t                  rec_coop_new_cabin_fever_2_head_shot;
	std::uint32_t                  rec_coop_new_cabin_fever_2_combo;
	std::uint32_t                  rec_coop_new_cabin_fever_2_play_num;
	std::uint32_t                  rec_coop_new_cabin_fever_2_success;
	FILETIME                       create_date;
	std::array< char16_t, 4 >       language_code;
	std::uint32_t                  em_remain_cnt;
	std::uint32_t                  sem_remain_cnt;
	float                          ladder_point;
	std::uint32_t                  favorite_type;
	std::array< std::uint32_t, 6 > prev_season_rank;
	std::uint32_t                  myst_choice_point;
	std::uint32_t                  rank_emblem;
	FILETIME                       rank_enddate;
	std::uint32_t                  nation_emblem;
	FILETIME                       nation_end_date;

	auto make( c_packet& packet ) -> void;
};
#pragma pack(pop)



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_MODE
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CL_Mode
 */
struct cl_mode : c_protocol {
	static constexpr std::int32_t ID = CL_MODE;

	std::uint32_t current_mode_set_id;
	std::uint32_t current_mode_no;
};



/**
 * @brief CLR_Mode - CCBAGameClientShell::ModeAck
 */
struct clr_mode : c_response {
	static constexpr std::int32_t ID = CLR_MODE;

	std::uint32_t                         current_mode_set_id;
	std::uint32_t                         current_mode_no;
	std::uint32_t                         count;
	std::array< shared::open_mode_t, 96 > modes;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_CHAR*
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CLR_CharItem - CCBAGameClientShell::CLRCharItemInfoAck
 */
struct clr_char_item : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_ITEM;

	std::uint32_t                          count;
	std::array< shared::char_item_t, 250 > items;

	auto make( c_packet& packet ) -> void;
};



/**
 * @brief CLR_CharEquipInfo - CCBAGameClientShell::CLRCharEquipInfoAck
 */
struct clr_char_equip_info : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_EQUIP_INFO;

	template< typename T, std::size_t R, std::size_t C >
	using array2d = std::array< std::array< T, C >, R >;

	array2d< std::int32_t, 2, 20 >  char_equip;
	array2d< std::int32_t, 2, 8 >   char_equip_prev;
	array2d< std::int32_t, 2, 8 >   auto_equip_info;
	array2d< std::int32_t, 2, 15 >  free_pass_equip;

	std::array< std::int32_t, 13 >  function_equip;
	array2d< std::int32_t, 2, 4 >   skill_equip;
	array2d< std::uint32_t, 2, 20 > free_item_equips;
	array2d< std::uint32_t, 2, 20 > free_pass_gold_equips;

	auto make( c_packet& packet ) -> void;
};



/**
 * @brief CL_CharItemEquip
 */
struct cl_char_item_equip : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_ITEM_EQUIP;

	std::uint32_t uitem_id;
	std::uint32_t item_no;
	EQUIP_TYPE_   type;
	EQUIP_PAGE_   page;
};



/**
 * @brief CL_CharItemRelease
 */
struct cl_char_item_release : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_ITEM_RELEASE;

	EQUIP_PAGE_   page;
	std::uint32_t uitem_id;
	std::uint32_t item_no;
	EQUIP_TYPE_   type;
};



/**
 * @brief CL_CharItemPurchase
 */
struct cl_char_item_purchase : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_ITEM_PURCHASE;

	std::uint32_t                product_id;
	balance_type                 balance_type;
	std::uint32_t                coupon_product_id;
	std::uint32_t                coupon_uproduct_id;
	std::array<std::uint32_t, 5> uitem_id;
	std::array<std::uint32_t, 5> option;
};



/**
 * @brief CLR_CharItemPurchase - CCBAGameClientShell::ShopItemBuyAck
 */
struct clr_char_item_purchase : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_ITEM_PURCHASE;

	std::uint32_t uitem_id;
	FILETIME      end_time;
	std::uint32_t money;
	std::int32_t  item_no;
	std::uint32_t item_period;
	std::uint32_t consume_type;

	auto make( c_packet& packet ) -> void;
};



/**
 * @brief CL_CharStore
 */
struct cl_char_store : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_STORE;

	std::uint32_t request_page;
	std::uint32_t last_store_item_id;
};



/**
 * @brief CLR_CharStore - CCBAGameClientShell::GiftItemListAck
 */
struct clr_char_store : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_STORE;

	std::uint32_t                          total_store_item_num;
	std::uint32_t                          count;
	std::array< shared::store_item_t, 50 > items;

	auto make( c_packet& packet ) -> void;
};



/**
 * @brief CL_CharStoreItemUse
 */
struct cl_char_store_item_use : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_STORE_ITEM_USE;

	std::uint32_t                  inbox_uproduct_id;
	std::uint32_t                  product_id;
	std::array< std::uint32_t, 5 > option;
};



/**
 * @brief CLR_CharStoreItemUse - CCBAGameClientShell::GiftItemUseAck
 */
struct clr_char_store_item_use : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_STORE_ITEM_USE;

	std::uint32_t                                         item_num;
	std::array< std::uint32_t, 5 >                        uitem_id;
	std::array< FILETIME, 5 >                             end_time;
	std::uint32_t                                         hisec_key_uitem_id;
	std::uint32_t                                         items_from_gacha_size;
	std::array< shared::items_from_gacha_to_client_t, 5 > items_from_gacha;
	std::uint32_t                                         total_gp;
	std::uint32_t                                         gain_exp;

	auto make( c_packet& packet ) -> void;
};



/**
 * @brief CL_CharInventoryItemUse
 */
#pragma pack(push, 1)
struct cl_char_inventory_item_use : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_INVENTORY_ITEM_USE;

	std::uint32_t             uitem_id;
	std::array< char16_t, 17 > change_name;
	std::uint32_t             emblem;
	std::uint32_t             background;
	std::uint32_t             face;
	std::uint32_t             color_id;
	std::uint32_t             used_uitem_id;
	std::uint32_t             change_item_no;
	std::uint32_t             nation_index;
};
#pragma pack(pop)



/**
 * @brief CLR_SetFakeRankMark / CLR_SetFakeNationMark (COVER_MARK) - the answer to
 * CL_CHAR_INVENTORY_ITEM_USE of Rank / Nation Camouflage; CCBAGameClientShell::CLR_SetFakeRankMarkAck
 */
struct clr_set_fake_rank_mark : c_response {
	static constexpr std::int32_t ID = CLR_SET_FAKE_RANK_MARK;

	std::uint32_t emblem;
	FILETIME      end_date;
	std::uint32_t uitem_id;
	std::uint32_t expire_uitem_id;

	auto make( c_packet& packet ) -> void;
};

struct clr_set_fake_nation_mark : c_response {
	static constexpr std::int32_t ID = CLR_SET_FAKE_NATION_MARK;

	std::uint32_t emblem;
	FILETIME      end_date;
	std::uint32_t uitem_id;
	std::uint32_t expire_uitem_id;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CLR_CharInventoryItemUse - CCBAGameClientShell::UseInventoryItemAck
 */
struct clr_char_inventory_item_use : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_INVENTORY_ITEM_USE;

	std::uint32_t uitem_id;
	std::uint32_t expire_uitem_id;
	FILETIME      end_time;
	std::uint32_t remain_count;
	std::uint32_t period;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_SYNC
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CLR_SyncItem - CCBAGameClientShell::SyncProductAck
 */
struct clr_sync_item : c_response {
	static constexpr std::int32_t ID = CLR_SYNC_ITEM;

	std::uint32_t                 product_num;
	std::array<std::uint32_t, 10> product_id;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_CHAR_CASH
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CLR_CharCash - CCBAGameClientShell::CharCashAck
 */
struct clr_char_cash : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_CASH;

	std::uint32_t                 balance;
	std::uint32_t                 prepaid;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_SHOP_VIEW
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CLR_CharCash - CCBAGameClientShell::CharCashAck
 */
struct clr_shop_view : c_response {
	static constexpr std::int32_t ID = CLR_SHOPVIEW;

	std::uint32_t                     current_shop_view_no;
	std::uint32_t                     count;
	std::array< std::uint32_t, 60000> shop_view_product_id;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_CHANNEL*
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CLR_ChannelUserList - CCBAGameClientShell::ChannelUserListAck
 */
struct clr_channel_user_list : c_response {
	static constexpr std::int32_t ID = CLR_CHANNEL_USERLIST;

	std::uint32_t                              count;
	std::array< shared::channel_user_t, 1000 > users;

	auto make( c_packet& packet ) -> void;
};



/**
 * @brief CL_ChannelEnter
 */
struct cl_channel_enter : c_protocol {
	static constexpr std::int32_t ID = CL_CHANNEL_ENTER;

	std::uint32_t             uid;
	std::uint32_t             channel_id;
	std::array< char16_t, 32 > channel_name;
};



/**
 * @brief CLR_ChannelEnter - CCBAGameClientShell::ChannelEnterAck
 */
struct clr_channel_enter : c_response {
	static constexpr std::int32_t ID = CLR_CHANNEL_ENTER;

	std::uint32_t cid;

	auto make( c_packet& packet ) -> void;
};



/**
 * @brief CLR_ChannelList - CCBAGameClientShell::CLRChannelListAck
 */
struct clr_channel_list : c_response {
	static constexpr std::int32_t ID = CLR_CHANNEL_LIST;

	std::uint32_t                            num_channels;
	std::array< shared::channel_info_t, 10 > channels;

	auto make( c_packet& packet ) -> void;
};



/**
 * @brief CL_ChannelUserInfo
 */
struct cl_channel_user_info : c_protocol {
	static constexpr std::int32_t ID = CL_CHANNEL_USER_INFO;

	std::int32_t  own_info;
	std::uint32_t cid;
};



/**
 * @brief CLR_ChannelUserInfo - CCBAGameClientShell::ChannelUserInfoAck
 */
struct clr_channel_user_info : c_response {
	static constexpr std::int32_t ID = CLR_CHANNEL_USER_INFO;

	std::int32_t                     own_info;
	shared::channel_user_info_t      user;
	std::uint32_t                    count;
	std::array< std::uint32_t, 200 > user_achieve_id;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_ROOM*
////////////////////////////////////////////////////////////////////////////////

#pragma pack(push, 1)
/**
 * @brief CL_ROOM_CREATE (129 bytes). BR builds _MonthlyPass, not _MonthlyPass_Ex: m_dwRestrictItem
 * is a single DWORD (the original CAE had DWORD[3]); m_bSinglePlay exists with _SinglePlay.
 */
struct cl_room_create : c_protocol {
	static constexpr std::int32_t ID = CL_ROOM_CREATE;

	std::uint32_t                  max_play_user_num;
	std::array< char16_t, 33 >      room_name;
	std::array< char16_t, 9 >       password;
	std::uint32_t                  game_mode;
	std::uint32_t                  map_id;
	std::uint32_t                  goal_kill_count;
	std::uint32_t                  restrict_weapon;
	std::uint32_t                  restrict_item;
	std::uint32_t                  restrict_nation;
	std::int32_t                   random_map;
	bool                           single_play;
	std::int32_t                   official;
};
#pragma pack(pop)



#pragma pack(push, 1)
// _ROOM_VOICE_CHANNEL
struct room_voice_channel_t {
	std::int32_t               is_set;
	std::array< char16_t, 65 > uri;                         // ROOM_VOICE_CHANNEL_URI_LENGTH + 1
	std::array< char16_t, 65 > password;                    // ROOM_VOICE_CHANNEL_PASSWORD_LENGTH + 1
};

/**
 * @brief CLR_ROOM_CREATE - CCBAGameClientShell::CreateGameRoomAck (816 bytes).
 * The whole struct is sent, as the lobby server does (SetSize( sizeof )); the original CAE sent
 * only up to m_dwRoomUserKey and the client read m_RoomVoiceChannels from stale buffer memory.
 */
struct clr_room_create : c_response {
	static constexpr std::int32_t ID = CLR_ROOM_CREATE;

	std::uint32_t                           rid;
	std::uint32_t                           room_user_key;
	std::array< room_voice_channel_t, 3 >   room_voice_channels;   // _ROOM_VOICE_CHANNELS

	auto make( c_packet& packet ) -> void;
};
#pragma pack(pop)



/**
 * @brief CL_GameroomReturn - CLobbyServer::CLGameroomReturnReq (GameRoomReturnCode code_; the
 * _JoinFailInfoEx words are not in the BR build). The answer is the bare CLR_GameroomReturn.
 */
struct cl_gameroom_return : c_protocol {
	static constexpr std::int32_t ID = CL_GAMEROOM_RETURN;

	std::int32_t code;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_SINGLE*
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CL_SinglePlayStart
 */
struct cl_single_play_start : c_protocol {
	static constexpr std::int32_t ID = CL_SINGLE_PLAY_START;

	std::uint32_t ticket_uitem_id;
	std::uint32_t mode_id;
	std::uint32_t map_id;
	std::uint32_t goal;
	std::uint32_t max_player;
	std::uint32_t difficulty;
	std::uint32_t team;
};



/**
 * @brief CL_SinglePlayEnd
 */
struct cl_single_play_end : c_protocol {
	static constexpr std::int32_t ID = CL_SINGLE_PLAY_END;

	std::uint32_t abuse;
	std::uint32_t end_state;
	std::uint32_t play_time;
	std::uint32_t win_team;
	std::uint32_t kill;
	std::uint32_t death;
	std::uint32_t head_shot;
	std::uint32_t score;
	std::uint32_t max_combo;
};



/**
 * @brief CLR_SinglePlayEnd
 */
struct clr_single_play_end : c_response {
	static constexpr std::int32_t ID = CLR_SINGLE_PLAY_END;

	std::uint32_t               time_record;
	std::uint32_t               abuse;
	std::uint32_t               used_ticket_uitem_id;
	std::uint32_t               rank;
	std::uint32_t               remain_reward_count;
	std::array<std::int32_t, 5> reward_item;
	std::array<std::int32_t, 5> tiket_reward_item;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_CHAT
////////////////////////////////////////////////////////////////////////////////

#pragma pack(push, 2)
/**
 * @brief CL_CHAT
 */
struct cl_chat : c_protocol {
	static constexpr std::int32_t ID = CL_CHAT;

	std::array< char16_t, 121 > message;
};
#pragma pack(pop)



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  CL_SERVER
////////////////////////////////////////////////////////////////////////////////

/**
 * @brief CLR_ServerList - CCBAGameClientShell::CLServerListAck
 */
struct clr_server_list : c_response {
	static constexpr std::int32_t ID = CLR_SERVER_LIST;

	std::uint32_t                           num_servers;
	std::array< shared::server_info_t, 20 > servers;

	auto make( c_packet& packet ) -> void;
};



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  LC_*
////////////////////////////////////////////////////////////////////////////////

#pragma pack(push, 2)
/**
 * @brief LC_ChannelEnter - CCBAGameClientShell::LCChannelEnterAck
 */
struct lc_channel_enter : public c_protocol {
	static constexpr std::int32_t ID = LC_CHANNEL_ENTER;

	shared::channel_user_t user;

	auto make( c_packet& packet ) -> void;
};
#pragma pack(pop)



/**
 * @brief LC_ChannelLeave - CCBAGameClientShell::LCChannelLeaveAck
 */
struct lc_channel_leave : public c_protocol {
	static constexpr std::int32_t ID = LC_CHANNEL_LEAVE;

	std::uint32_t cid;

	auto make( c_packet& packet ) -> void;
};


#pragma pack(push, 1)
/**
 * @brief LC_CHAT - CCBAGameClientShell::RecvChatMsg
 */
struct lc_chat : public c_protocol {
	static constexpr std::int32_t ID = LC_CHAT;

	std::uint32_t              cid;
	std::uint32_t              char_name_length;
	std::uint32_t              nick_name_color_id;
	std::array< char16_t, 17 >  char_name;
	std::uint32_t              message_length;
	std::array< char16_t, 121 > message;

	auto make( c_packet& packet ) -> void;
};
#pragma pack(pop)



////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////  shop lists, purchases, inventory (WP-LSHOP)
////////////////////////////////////////////////////////////////////////////////
//
// Client_Lobby.h / Lobby_Client.h / TypeDefine.h declare these under #pragma pack( push, 1).
// Every SetCount() reply is sent as its header + the used part of the trailing array.
//
#pragma pack(push, 1)

namespace shared {

// _SELLBACK_PRICE (WORD item no: the BR server casts it, CUserProcess::MakePacket_SellBackPrice)
struct sellback_price_t {
	std::uint16_t item_no;
	std::uint32_t sellback_price;
};
static_assert( sizeof( sellback_price_t ) == 6 );

// _PRODUCT_PRICE
struct product_price_t {
	std::uint32_t product_id;
	std::uint32_t price;
	std::uint32_t base_price;
};

// _SALE_UNLOCK
struct sale_unlock_t {
	std::uint32_t item_no;
	std::uint32_t exp;
};

// LimitedSale2
struct limited_sale_t {
	std::uint32_t product_id;
	std::uint32_t max_count;
	std::uint32_t sale_count;
	std::uint32_t type;
};

// CLR_OnePlusOneInfo::ShopEventInfo
struct shop_event_info_t {
	std::uint32_t shop_event_type;     // eShopEvent
	std::uint32_t product_id;
	FILETIME      start;
	FILETIME      end;
	std::uint32_t event_product_id;
};
static_assert( sizeof( shop_event_info_t ) == 28 );

// _INVEN_ITEM_SUPPLY
struct inven_item_supply_t {
	std::int32_t  item_no;
	std::uint32_t uitem_id;
	FILETIME      end_time;
	std::uint32_t quantity;
};
static_assert( sizeof( inven_item_supply_t ) == 20 );

}

/**
 * @brief CL_ShopView / CLR_ShopView (see clr_shop_view above) - CUserProcess::ShopView
 */
struct cl_shop_view : c_protocol {
	static constexpr std::int32_t ID = CL_SHOPVIEW;

	std::uint32_t current_shop_view_no;
};

/**
 * @brief CL_GiftType / CLR_GiftType - CUserProcess::GiftType
 */
struct cl_gift_type : c_protocol {
	static constexpr std::int32_t ID = CL_GIFTTYPE;

	std::uint32_t current_gift_type_no;
};

struct clr_gift_type : c_response {
	static constexpr std::int32_t ID = CLR_GIFTTYPE;

	std::uint32_t                      current_gift_type_no;
	std::uint32_t                      count;
	std::array< std::uint32_t, 60000 > gift_type_product_id;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_HotItems / CLR_HotItems - CUserProcess::HotItems
 */
struct cl_hot_items : c_protocol {
	static constexpr std::int32_t ID = CL_HOTITEMS;

	std::uint32_t current_hot_items_no;
};

struct clr_hot_items : c_response {
	static constexpr std::int32_t ID = CLR_HOTITEMS;

	std::uint32_t                    current_hot_items_no;
	std::uint32_t                    count;
	std::array< std::uint32_t, 500 > hot_items_product_id;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_NewItems / CLR_NewItems - CUserProcess::NewItems
 */
struct cl_new_items : c_protocol {
	static constexpr std::int32_t ID = CL_NEWITEMS;

	std::uint32_t current_new_items_no;
};

struct clr_new_items : c_response {
	static constexpr std::int32_t ID = CLR_NEWITEMS;

	std::uint32_t                    current_new_items_no;
	std::uint32_t                    count;
	std::array< std::uint32_t, 500 > new_items_product_id;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_SaleItems / CLR_SaleItems - CUserProcess::SaleItems
 */
struct cl_sale_items : c_protocol {
	static constexpr std::int32_t ID = CL_SALEITEMS;

	std::uint32_t current_sale_items_no;
};

struct clr_sale_items : c_response {
	static constexpr std::int32_t ID = CLR_SALEITEMS;

	std::uint32_t                     current_sale_items_no;
	std::uint32_t                     count;
	std::array< std::uint32_t, 5000 > sale_items_product_id;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_SellBackPrice / CLR_SellBackPrice - CUserProcess::SellBackPrice
 */
struct cl_sell_back_price : c_protocol {
	static constexpr std::int32_t ID = CL_SELLBACK_PRICE;

	std::uint32_t current_sell_back_price_no;
};

struct clr_sell_back_price : c_response {
	static constexpr std::int32_t ID = CLR_SELLBACK_PRICE;

	std::uint32_t                                  current_sell_back_price_no;
	std::uint32_t                                  count;
	std::array< shared::sellback_price_t, 20000 >  sell_back_price;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_ProductPrice / CLR_ProductPrice - CUserProcess::ProductPrice
 */
struct cl_product_price : c_protocol {
	static constexpr std::int32_t ID = CL_PRODUCT_PRICE;

	std::uint32_t current_product_price_no;
};

struct clr_product_price : c_response {
	static constexpr std::int32_t ID = CLR_PRODUCT_PRICE;

	std::uint32_t                                 current_product_price_no;
	std::uint32_t                                 count;
	std::array< shared::product_price_t, 60000 >  product_price;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_SaleBlock / CLR_SaleBlock - CUserProcess::SaleBlock
 */
struct cl_sale_block : c_protocol {
	static constexpr std::int32_t ID = CL_SALE_BLOCK;

	std::uint32_t current_sale_block_no;
};

struct clr_sale_block : c_response {
	static constexpr std::int32_t ID = CLR_SALE_BLOCK;

	std::uint32_t                   current_sale_block_no;
	std::uint32_t                   count;
	std::array< std::uint32_t, 43 > blocked_item_category_id;    // MAX_ITEM_TYPE_NUM of the client build (43)

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_SaleUnlock / CLR_SaleUnlock - CUserProcess::SaleUnlock
 */
struct cl_sale_unlock : c_protocol {
	static constexpr std::int32_t ID = CL_SALE_UNLOCK;

	std::uint32_t current_sale_unlock_no;
};

struct clr_sale_unlock : c_response {
	static constexpr std::int32_t ID = CLR_SALE_UNLOCK;

	std::uint32_t                               current_sale_unlock_no;
	std::uint32_t                               count;
	std::array< shared::sale_unlock_t, 20000 >  sale_unlock;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_FirstBuyProduct / CLR_FirstBuyProduct - FirstBuy::getUpdatePacket
 */
struct cl_first_buy_product : c_protocol {
	static constexpr std::int32_t ID = CL_FIRST_BUY_PRODUCT;

	std::uint32_t client_version_no;
};

struct clr_first_buy_product : c_response {
	static constexpr std::int32_t ID = CLR_FIRST_BUY_PRODUCT;

	std::uint32_t                   server_version_no;
	std::uint32_t                   count;
	std::array< std::uint32_t, 50 > products;    // MAX_FIRST_BUY_PRODUCT_NUM

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_LimitedSaleData / CLR_LimitedSaleData - CUserProcess::HCL_LimitedSaleData
 */
struct cl_limited_sale_data : c_protocol {
	static constexpr std::int32_t ID = CL_LIMITED_SALE_DATA;
};

struct clr_limited_sale_data : c_response {
	static constexpr std::int32_t ID = CLR_LIMITED_SALE_DATA;

	std::uint32_t                                 count;
	std::array< shared::limited_sale_t, 1000 >    limited_sale;    // MAX_LIMITED_SALE

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_LimitedSaleView / CLR_LimitedSaleView - CUserProcess::HCL_LimitedSaleView
 */
struct cl_limited_sale_view : c_protocol {
	static constexpr std::int32_t ID = CL_LIMITED_SALE_VIEW;

	std::uint32_t product_id;
};

struct clr_limited_sale_view : c_response {
	static constexpr std::int32_t ID = CLR_LIMITED_SALE_VIEW;

	std::uint32_t product_id;
	std::uint32_t count;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_OnePlusOneInfo / CLR_OnePlusOneInfo - CUserProcess::HCL_OnePlusOneInfo (the shop events
 * of CBT_ProductInfo_ShopEvent, CShopEventLoader::MakePacket)
 */
struct cl_one_plus_one_info : c_protocol {
	static constexpr std::int32_t ID = CL_ONE_PLUS_ONE_INFO;
};

struct clr_one_plus_one_info : c_response {
	static constexpr std::int32_t ID = CLR_ONE_PLUS_ONE_INFO;

	std::uint32_t                                  server_version;
	std::uint32_t                                  count;
	std::array< shared::shop_event_info_t, 1000 >  info;    // MAX_SHOPEVENT

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_CharItemGift / CLR_CharItemGift - CUserProcess::ItemGift (no NX_PayOption in BR)
 */
struct cl_char_item_gift : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_ITEM_GIFT;

	std::uint32_t               product_id;
	std::uint32_t               my_inbox_uproduct_id;
	std::array< char16_t, 17 >  receiver_name;
	std::array< char16_t, 67 >  gift_message;    // MAX_GIFT_MESSAGE_LENGTH + 1
};

/**
 * @brief CL_CharItemGiftGpCommission / CLR_CharItemGiftGpCommission - CDBProcess::R_GiftGPCommission
 */
struct cl_char_item_gift_gp_commission : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_ITEM_GIFT_GP_COMMISSION;

	std::uint32_t product_id;
};

struct clr_char_item_gift_gp_commission : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_ITEM_GIFT_GP_COMMISSION;

	std::uint32_t product_id;
	float         gp_gift_commission_rate;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_ExtendItem / CLR_ExtendItem - CUserProcess::CharacterRenewItem (renewal kit)
 */
struct cl_extend_item : c_protocol {
	static constexpr std::int32_t ID = CL_EXTEND_ITEM;

	std::uint32_t uitem_id;
	std::uint32_t using_uitem_id;
};

struct clr_extend_item : c_response {
	static constexpr std::int32_t ID = CLR_EXTEND_ITEM;

	std::uint32_t uitem_id;
	std::uint32_t target_uitem_id;
	std::uint32_t expire_uitem_id;
	FILETIME      end_time;
	std::uint32_t remain_count;
	std::uint32_t period;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_CharItemExpire / CLR_CharItemExpire - CUserProcess::HCL_CharItemExpire (sell back /
 * discard; BR builds no _CouponExchange)
 */
struct cl_char_item_expire : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_ITEM_EXPIRE;

	std::uint32_t uitem_id;
	std::uint32_t item_no;
	std::uint32_t total_sell_gp;
};

struct clr_char_item_expire : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_ITEM_EXPIRE;

	std::uint32_t item_no;
	std::uint32_t total_sell_gp;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_SellInboxProduct / CLR_SellInboxProduct - CUserProcess::SellInboxProduct
 */
struct cl_sell_inbox_product : c_protocol {
	static constexpr std::int32_t ID = CL_SELL_INBOX_PRODUCT;

	std::uint32_t inbox_uproduct_id;
	std::uint32_t product_id;
	std::uint32_t sell_gp;
};

struct clr_sell_inbox_product : c_response {
	static constexpr std::int32_t ID = CLR_SELL_INBOX_PRODUCT;

	std::uint32_t inbox_uproduct_id;
	std::uint32_t product_id;
	std::uint32_t sell_gp;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief CL_CharItemPeriodFinish / CLR_CharItemPeriodFinish - CUserProcess::HCL_CharItemPeriodFinsh
 */
struct cl_char_item_period_finish : c_protocol {
	static constexpr std::int32_t ID = CL_CHAR_ITEM_PERIODFINISH;

	std::uint32_t                    item_num;
	std::array< std::uint32_t, 250 > uitem_id_list;     // MAX_ITEM_NUM_PER_CHAR
};

struct clr_char_item_period_finish : c_response {
	static constexpr std::int32_t ID = CLR_CHAR_ITEM_PERIODFINISH;

	std::uint32_t                    item_num;
	std::array< std::uint32_t, 250 > uitem_id_list;
	std::uint32_t                    equip_item;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief LC_IvenItemSupply - CCBAGameClientShell::InsertItemUserInven (CItemListMgr::BuyItem per
 * element; at most MAX_QUANTITY_ITEM_SUPPLY_NUM = 3 per message)
 */
struct lc_iven_item_supply : c_protocol {
	static constexpr std::int32_t ID = LC_INVEN_ITEM_SUPPLY;

	std::uint32_t                                  event_type;     // ITEM_SUPPLY_EVENT_TYPE
	std::uint32_t                                  count;
	std::array< shared::inven_item_supply_t, 3 >   items;

	auto make( c_packet& packet ) -> void;
};

/**
 * @brief LC_ItemGiftNotice - CUserProcess::SendResponse_GiftEvent (new inbox products)
 */
struct lc_item_gift_notice : c_protocol {
	static constexpr std::int32_t ID = LC_ITEM_GIFT_NOTICE;

	std::array< char16_t, 17 > sender_name;

	auto make( c_packet& packet ) -> void;
};

#pragma pack(pop)

}


// tools/protocol-check builds a probe of these structs without the generated size asserts
#ifndef CAE_PROTOCOL_CHECK
#include "wire_layout.hpp"
#endif

#endif // !CAE_LOBBY_CLIENT_LOBBY_HPP
