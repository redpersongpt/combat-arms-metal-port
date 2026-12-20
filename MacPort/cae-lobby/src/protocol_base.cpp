#include "pch.hpp"
#include "protocol_base.hpp"

namespace {

struct protocol_name_t {
	std::int32_t     id;
	std::string_view name;
};

// every protocol ID of the BR client, sorted by id (generated with protocol_ids.hpp)
constexpr protocol_name_t k_protocol_names[] = {
#include "protocol_names.inc"
};

}

std::string_view cae::protocol_name( const std::int32_t protocol_id )
{
	const auto* const end = std::end( k_protocol_names );
	const auto* const it  = std::lower_bound(
		std::begin( k_protocol_names ),
		end,
		protocol_id,
		[] ( const protocol_name_t& e, const std::int32_t id ) { return e.id < id; }
	);

	if ( it != end && it->id == protocol_id )
	{
		return it->name;
	}

	//
	// unknown ID: name its direction, NET_SD( source, destination ) in the two high bytes
	//
	switch ( static_cast< std::uint32_t >( protocol_id ) & 0xFFFF0000u )
	{
	case 0x00030000u: return "PROTOCOL_CL";
	case 0x00020000u: return "PROTOCOL_CA";
	case 0x02000000u: return "PROTOCOL_AC";
	case 0x03000000u: return "PROTOCOL_LC";
	default:          return "PROTOCOL_INVALID";
	}
}

auto cae::c_protocol::make( c_packet& packet ) -> void
{
	packet.reset();

	//
	// i_protocol
	//
	packet.write( this->id );
	packet.write( this->size );

	//
	// c_protocol
	//
	packet.write( this->body.id );
	packet.write( this->body.size );

	packet.make_size();
}

auto cae::c_response::make( c_packet& packet ) -> void
{
	c_protocol::make( packet );

	//
	// c_response
	//
	packet.write( this->result );
	packet.write( this->reason );

	packet.make_size();
}
