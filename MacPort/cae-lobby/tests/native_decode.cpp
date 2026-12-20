// tests/native_decode.cpp - decodes emulator replies with the NATIVE client's own structs.
//
// Built by tests/test_native_decode.py with the flags and staged (patched) headers of the native
// arm64 game build (native/, GAME/Libs/DoobicClientInterface), so the bytes cae-lobby sends are
// read exactly as the native CShell reads them (CCBAGameClientShell::CLRCharLoginAck,
// CXMLScreenServerSelect channel list, CreateGameRoomAck, CLR_SinglePlayEndAck).
//
// usage: native_decode NAME=FILE...   (FILE = message body without the 8-byte MSGHEAD)
// prints key=value lines (fwrite: see emit()).
#include "stdafx.h"
#include "Protocol_Client_Lobby.h"
#include "Protocol_Lobby.h"

#include <string>
#include <vector>

namespace {

// the native build routes the printf family to the compat MSVC wrappers (libltcompat), which this
// stand-alone probe does not link: plain strings and fwrite only
template< typename T >
std::string str( T v ) { return std::to_string( v ); }
std::string str( const std::string& v ) { return v; }
std::string str( const char* v ) { return v; }

template< typename... A >
void emit( const char* key, const A&... parts )
{
	std::string line = std::string( key ) + "=";
	( ( line += str( parts ) ), ... );
	line += "\n";
	std::fwrite( line.data(), 1, line.size(), stdout );
}

std::string pad2( unsigned v ) { return ( v < 10 ? "0" : "" ) + std::to_string( v ); }

std::vector< char > slurp( const char* path )
{
	std::vector< char > out;
	if ( FILE* f = std::fopen( path, "rb" ) )
	{
		char   buf[ 65536 ];
		size_t n;
		while ( ( n = std::fread( buf, 1, sizeof( buf ), f ) ) > 0 )
			out.insert( out.end(), buf, buf + n );
		std::fclose( f );
	}
	return out;
}

std::string ascii( const WCHAR* s, size_t max )
{
	std::string out;
	for ( size_t i = 0; i < max && s[ i ]; ++i )
		out.push_back( s[ i ] < 0x80 ? static_cast< char >( s[ i ] ) : '?' );
	return out;
}

template< typename T >
const T* as( const std::vector< char >& data, const char* name )
{
	emit( ( std::string( name ) + ".sizeof" ).c_str(), sizeof( T ) );
	emit( ( std::string( name ) + ".bytes" ).c_str(), data.size() );
	if ( data.size() < sizeof( T ) )
		return nullptr;
	return reinterpret_cast< const T* >( data.data() );
}

}

int main( int argc, char** argv )
{
	emit( "sizeof.WCHAR", sizeof( WCHAR ) );
	emit( "sizeof.DWORD", sizeof( DWORD ) );

	for ( int i = 1; i < argc; ++i )
	{
		std::string arg = argv[ i ];
		const auto  eq  = arg.find( '=' );
		const auto  name = arg.substr( 0, eq );
		const auto  data = slurp( arg.substr( eq + 1 ).c_str() );

		if ( name == "CLR_CharLogin" )
		{
			if ( const auto* p = as< CLR_CharLogin >( data, "CLR_CharLogin" ) )
			{
				emit( "CLR_CharLogin.m_nResult", p->m_nResult );
				emit( "CLR_CharLogin.m_stServerTime", unsigned( p->m_stServerTime.wYear ), "-",
					pad2( p->m_stServerTime.wMonth ), "-", pad2( p->m_stServerTime.wDay ) );
				emit( "CLR_CharLogin.m_ftCreateDate",
					( static_cast< unsigned long long >( p->m_ftCreateDate.dwHighDateTime ) << 32 ) | p->m_ftCreateDate.dwLowDateTime );
				emit( "CLR_CharLogin.m_dwCurrentShopViewNo", p->m_dwCurrentShopViewNo );
			}
		}
		else if ( name == "CLR_ChannelList" )
		{
			if ( const auto* p = as< CLR_ChannelList >( data, "CLR_ChannelList" ) )
			{
				emit( "CLR_ChannelList.m_dwChannelNum", p->m_dwChannelNum );
				for ( DWORD c = 0; c < p->m_dwChannelNum && c < MAX_CHANNEL_NUM; ++c )
				{
					const _CHANNEL_INFO& ci = p->m_ChannelInfo[ c ];
					emit( ( "CLR_ChannelList.channel" + std::to_string( c ) ).c_str(), ci.m_dwChannelID, ",",
						ascii( ci.m_szChannelName, CHANNEL_NAME_LENGTH + 1 ), ",", ci.m_iChannelState, ",",
						ci.m_dwUserNum, "/", ci.m_dwMaxUserNum, ",", ci.m_ChannelProperty.m_dwRoomUserLimit );
				}
			}
		}
		else if ( name == "CLR_RoomCreate" )
		{
			if ( const auto* p = as< CLR_RoomCreate >( data, "CLR_RoomCreate" ) )
			{
				emit( "CLR_RoomCreate.m_nResult", p->m_nResult );
				emit( "CLR_RoomCreate.m_dwRID", p->m_dwRID );
				emit( "CLR_RoomCreate.m_dwRoomUserKey", p->m_dwRoomUserKey );
				int nonzero = 0;
				for ( int v = 0; v < ROOM_VOICE_CHANNELS_SIZE; ++v )
				{
					const _ROOM_VOICE_CHANNEL& e = p->m_RoomVoiceChannels.m_Elements[ v ];
					nonzero += e.m_bIsSet != 0;
					for ( int k = 0; k <= ROOM_VOICE_CHANNEL_URI_LENGTH; ++k )
						nonzero += e.m_szUri[ k ] != 0;
					for ( int k = 0; k <= ROOM_VOICE_CHANNEL_PASSWORD_LENGTH; ++k )
						nonzero += e.m_szPassword[ k ] != 0;
				}
				emit( "CLR_RoomCreate.voice_nonzero", nonzero );
			}
		}
		else if ( name == "CLR_SinglePlayEnd" )
		{
			if ( const auto* p = as< CLR_SinglePlayEnd >( data, "CLR_SinglePlayEnd" ) )
			{
				emit( "CLR_SinglePlayEnd.m_nResult", p->m_nResult );
				emit( "CLR_SinglePlayEnd.m_dwAbuse", p->m_dwAbuse );
				emit( "CLR_SinglePlayEnd.m_dwTimeRecord", p->m_dwTimeRecord );
				emit( "CLR_SinglePlayEnd.m_dwUsedTicketUItemID", p->m_dwUsedTicketUItemID );
				emit( "CLR_SinglePlayEnd.m_dwRank", p->m_dwRank );
				emit( "CLR_SinglePlayEnd.m_dwRemainRewardCount", p->m_dwRemainRewardCount );
				std::string r;
				for ( int k = 0; k < MAX_SINGLE_PLAY_REWARD_ITEM; ++k )
					r += std::to_string( p->m_nRewardItem[ k ] ) + ",";
				for ( int k = 0; k < MAX_SINGLE_PLAY_REWARD_ITEM; ++k )
					r += std::to_string( p->m_nTiketRewardItem[ k ] ) + ",";
				emit( "CLR_SinglePlayEnd.rewards", r );
			}
		}
	}
	return 0;
}
