#ifndef XWA_NET_NET_TYPES_H
#define XWA_NET_NET_TYPES_H

#include "aeron/compat/win_types.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum NetworkTransportType {
	NET_TRANSPORT_IPX = 0,
	NET_TRANSPORT_TCPIP = 1,
	NET_TRANSPORT_MODEM = 2,
	NET_TRANSPORT_SERIAL = 3,
} NetworkTransportType;

/* GUID with the last eight bytes as two integers, as the session list code uses them. */
typedef struct NetSessionGuid {
	unsigned int data1;
	unsigned short data2;
	unsigned short data3;
	unsigned int data4[2];
} NetSessionGuid;

typedef struct NetSessionEnumEntry {
	char sessionName[32];
	NetSessionGuid sessionGuid;
} NetSessionEnumEntry;

typedef struct NetModemDeviceList {
	char names[8][128];
	uint8_t count;
	uint8_t selectedIndex;
} NetModemDeviceList;

/* Indexes of the choices in the serial port settings, not their values. */
typedef struct NetSerialPortSettings {
	uint8_t comPort;
	uint8_t baudRate;
	uint8_t stopBits;
	uint8_t parity;
	uint8_t flowControl;
} NetSerialPortSettings;

typedef struct NetPendingPayload {
	uint8_t payload[512];
	int32_t payloadLength;
	int32_t pendingFlush;
} NetPendingPayload;

typedef struct NetQueuedPacket {
	int32_t directPlayId;
	int32_t payloadSize;
	int32_t aux;
	uint8_t meta0;
	uint8_t packetClass;
	uint8_t sequenceByte;
	uint8_t queuedFlag;
	uint8_t payload[512];
} NetQueuedPacket;

/* The payload size is missing in the packets of type 60 to 63, and the payload starts there instead. */
typedef struct NetSessionWirePacket {
	uint16_t header;
	uint16_t payloadSize;
	uint8_t payload[1020];
} NetSessionWirePacket;

#pragma pack(push, 1)
/* A packet that is sent again because a peer missed it. */
typedef struct NetSessionSequencedWirePacket {
	uint16_t header;
	uint8_t packetClass;
	uint16_t payloadSize;
	uint8_t payload[1019];
} NetSessionSequencedWirePacket;
#pragma pack(pop)

typedef struct NetReliablePeerSlot {
	int32_t directPlayId;
	int32_t prevRecvSeqDefault;
	int32_t recvSeqDefault;
	int32_t prevRecvSeqChannelA;
	int32_t recvSeqChannelA;
	int32_t prevRecvSeqChannelB;
	int32_t recvSeqChannelB;
	int32_t sendSeq;
	uint8_t lastPiggybackType;
	uint8_t piggybackPayload[511];
	int32_t piggybackLength;
	uint32_t lastActivityMs;
	int32_t packetCount;
	int32_t packetDropCount;
	int32_t packetRetryCount;
	uint32_t lastKeepaliveMs;
} NetReliablePeerSlot;

typedef char xwa_net_session_guid_size[(sizeof(NetSessionGuid) == 0x10) ? 1 : -1];
typedef char xwa_net_modem_device_list_size[(sizeof(NetModemDeviceList) == 0x402) ? 1 : -1];
typedef char xwa_net_serial_port_settings_size[(sizeof(NetSerialPortSettings) == 5) ? 1 : -1];
typedef char xwa_net_pending_payload_size[(sizeof(NetPendingPayload) == 0x208) ? 1 : -1];
typedef char xwa_net_queued_packet_size[(sizeof(NetQueuedPacket) == 0x210) ? 1 : -1];
typedef char xwa_net_session_wire_packet_size[(sizeof(NetSessionWirePacket) == 1024) ? 1 : -1];
typedef char
	xwa_net_session_sequenced_wire_packet_size[(sizeof(NetSessionSequencedWirePacket) == 1024) ? 1 : -1];
typedef char xwa_net_reliable_peer_slot_size[(sizeof(NetReliablePeerSlot) == 0x238) ? 1 : -1];
typedef char xwa_net_reliable_peer_slot_packet_drop_count_offset
	[(offsetof(NetReliablePeerSlot, packetDropCount) == 0x22C) ? 1 : -1];

#ifdef __cplusplus
}
#endif

#endif
