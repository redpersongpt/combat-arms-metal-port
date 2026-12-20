#ifndef CAE_LOBBY_PROTOCOL_BASE_HPP
#define CAE_LOBBY_PROTOCOL_BASE_HPP

// Protocol IDs: generated from the BR client headers (tools/protocol-check/protocol_check.py gen).
// The hand-written enums of the original CAE came from another client build: CL_WORD_FILTER ..
// CL_MGM_CLIENT_MSG were +2 (CL_SA_MIGRATION does not exist in BR) and LC_WHISPER ..
// LC_MGM_UPDATE_MISSION_INFO -1 (BR has LC_UPDATE_CHANNEL_PROPERTY).
#include "protocol_ids.hpp"

namespace cae {

std::string_view protocol_name( const std::int32_t protocol_id );

struct i_protocol {
	i_protocol() :
		id{},
		size{}
	{
		this->size = sizeof( i_protocol );
	}

	std::uint32_t id;
	std::uint32_t size;

	auto name() const -> std::string_view
	{
		return protocol_name( this->id );
	}

	template<typename T> auto as() const noexcept -> const T&
	{
		return reinterpret_cast< const T& >( *this );
	}

	// true if the received message (MSGHEAD size = body bytes) holds all of T
	template<typename T> auto has_body() const noexcept -> bool
	{
		return static_cast< std::size_t >( this->size ) + sizeof( i_protocol ) >= sizeof( T );
	}
};

struct c_protocol : i_protocol {
	c_protocol() :
		body{}
	{}

	auto make( struct c_packet& packet ) -> void;

	i_protocol body;
};

struct c_response : c_protocol {
	c_response() :
		result{ 1 },
		reason{ 0 }
	{
		this->size      = sizeof( c_response ) - sizeof( i_protocol );
		this->body.size = sizeof( c_response ) - sizeof( i_protocol );
	}

	auto make_reason( const std::int32_t high, const std::int32_t low ) noexcept -> void
	{
		this->reason = 0;

		this->reason = ( this->reason & 0xffff ) | ( high << 16 );
		this->reason = ( this->reason & 0xffff0000 ) | ( low & 0xffff );
	}

	auto make( struct c_packet& packet ) -> void;

	std::int32_t result;
	std::int32_t reason;
};

struct c_packet {
public:
	c_packet() :
		buffer{}
	{
		this->buffer.reserve( 0x8000 );
	}
public:
	[[ nodiscard ]] auto data() noexcept -> void*
	{
		return this->buffer.data();
	}

	[[ nodiscard ]] auto data() const noexcept -> const void*
	{
		return this->buffer.data();
	}

	[[ nodiscard ]] auto size() const noexcept -> std::uint32_t
	{
		return this->buffer.size();
	}

	auto reset() -> void
	{
		this->buffer.clear();
	}

	auto write( const void* value, const std::uint32_t size ) -> void
	{
		const auto offset = this->buffer.size();

		this->buffer.resize( offset + size, 0 );

		std::memcpy( this->buffer.data() + offset, value, size );
	}

	template< typename T >
	auto write( const T& value ) -> void
	{
		this->write( &value, sizeof( T ) );
	}

	template<>
	auto write( const std::u16string& value ) -> void
	{
		this->write( value.data(), value.size() * sizeof( char16_t ) );
		this->write( u'\0' );
	}

	template<>
	auto write( const std::string& value ) -> void
	{
		this->write( value.data(), value.size() * sizeof( char ) );
		this->write( '\0' );
	}

	template<>
	auto write( const std::u16string_view& value ) -> void
	{
		this->write( value.data(), value.size() * sizeof( char16_t ) );
		this->write( u'\0' );
	}

	template<>
	auto write( const std::string_view& value ) -> void
	{
		this->write( value.data(), value.size() * sizeof( char ) );
		this->write( '\0' );
	}

	template<typename T = struct c_protocol, std::enable_if_t< std::is_base_of_v<struct c_protocol, T>, bool > = true>
	[[ nodiscard ]] auto as() noexcept -> T* const
	{
		return reinterpret_cast< T* const >( this->data() );
	}

	auto make_size() -> void
	{
		c_protocol* pl = this->as();

		//
		// adjust packet size
		//
		pl->size      = this->size() - sizeof( i_protocol );
		pl->body.size = this->size() - sizeof(  i_protocol );
	}
private:
	std::vector< char > buffer;
};

}

#endif // !CAE_LOBBY_PROTOCOL_BASE_HPP