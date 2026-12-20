// sys/mac/wire_layout.cpp - compile-time checks that the structures the engine sends over the
// network as raw bytes (CPacket_Write::WriteType / ILTMessage_Write::WriteType write sizeof(T)*8
// bits from memory) or reads from game files (STREAM_READ / ILTStream::Read of a struct) keep
// the 32-bit Windows (MSVC, x86) layout on arm64. The Windows servers (DServer) and the
// original .rez/.ltb/.dtx files depend on these being byte-identical.
//
// Sizes/offsets below are those of the x86 MSVC build (all members are fixed-size types).
#include "bdefs.h"
#include "ltbasetypes.h"
#include "dtxmgr.h"
#include "ltb.h"
#include "packet.h"

#include <stddef.h>

#define WIRE_SIZE(T, n) static_assert(sizeof(T) == (n), #T " must be " #n " bytes (Windows x86 layout)")
#define WIRE_OFFSET(T, m, n) static_assert(offsetof(T, m) == (n), #T "::" #m " must be at offset " #n)

// -- network: raw WriteType/ReadType payloads ------------------------------------------------------
// connection handshake (udpdriver.cpp: cConnectionPacket_Write.WriteType(m_guidApp)), query packets
WIRE_SIZE(LTGUID, 16);
WIRE_SIZE(_LTGUID, 16);
WIRE_OFFSET(_LTGUID, a, 0);
WIRE_OFFSET(_LTGUID, b, 4);
WIRE_OFFSET(_LTGUID, c, 6);
WIRE_OFFSET(_LTGUID, d, 8);
// ILTMessage_Write::WriteLTRotation / ReadLTRotation, s_net.cpp object rotations
WIRE_SIZE(LTRotation, 16);
WIRE_SIZE(LTVector, 12);
// s_client.cpp / shellnet.cpp: WriteType(m_SkyDef)
WIRE_SIZE(SkyDef, 48);
WIRE_OFFSET(SkyDef, m_ViewMax, 36);
// s_net.cpp / shellnet.cpp: WriteType(m_ClipperPoly)
WIRE_SIZE(HPOLY, 8);
// base types used by the bit packer (CPacket stores 32-bit words, little endian like x86)
WIRE_SIZE(uint8, 1);
WIRE_SIZE(uint16, 2);
WIRE_SIZE(uint32, 4);
WIRE_SIZE(uint64, 8);
WIRE_SIZE(float, 4);
WIRE_SIZE(double, 8);
WIRE_SIZE(wchar_t, 2);        // -fshort-wchar: WCHAR strings in messages
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the packet code assumes little endian");

// -- files ----------------------------------------------------------------------------------------------
WIRE_SIZE(DtxHeader, 164);            // .dtx header (dtx_Create: STREAM_READ(hdr))
WIRE_OFFSET(DtxHeader, m_Version, 8);
WIRE_OFFSET(DtxHeader, m_IFlags, 16);
WIRE_OFFSET(DtxHeader, m_Extra, 24);
WIRE_OFFSET(DtxHeader, m_CommandString, 36);
WIRE_SIZE(SectionHeader, 32);
WIRE_SIZE(LTB_Header, 20);            // .ltb header (model_load.cpp: Read(&m_Header, sizeof(LTB_Header)))
WIRE_OFFSET(LTB_Header, m_iVersion, 2);
WIRE_OFFSET(LTB_Header, m_iReserved2, 8);
