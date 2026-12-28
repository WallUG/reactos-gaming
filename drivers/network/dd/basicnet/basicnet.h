/*
 * PROJECT:     LiberNT Basic Ethernet Driver
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Adapter state of the basic Ethernet driver
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <ntddk.h>
#include <ndis.h>
#include <ifdef.h>
#include <ipifcons.h>
#include <reactos/kdnetextensibility.h>
#include <reactos/kdnetshareddata.h>

#define NDEBUG
#include <debug.h>

#ifndef NDIS_STATISTICS_INFO_DEFINED
/* The ndis.h of this tree only has them for a protocol driver */
#define OID_GEN_STATISTICS                       0x00020106

#define NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_RCV       0x00000001
#define NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_RCV      0x00000002
#define NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_RCV      0x00000004
#define NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV                 0x00000008
#define NDIS_STATISTICS_FLAGS_VALID_RCV_DISCARDS              0x00000010
#define NDIS_STATISTICS_FLAGS_VALID_RCV_ERROR                 0x00000020
#define NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_XMIT      0x00000040
#define NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_XMIT     0x00000080
#define NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_XMIT     0x00000100
#define NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT                0x00000200
#define NDIS_STATISTICS_FLAGS_VALID_XMIT_ERROR                0x00000400
#define NDIS_STATISTICS_FLAGS_VALID_XMIT_DISCARDS             0x00008000
#define NDIS_STATISTICS_FLAGS_VALID_DIRECTED_BYTES_RCV        0x00010000
#define NDIS_STATISTICS_FLAGS_VALID_MULTICAST_BYTES_RCV       0x00020000
#define NDIS_STATISTICS_FLAGS_VALID_BROADCAST_BYTES_RCV       0x00040000
#define NDIS_STATISTICS_FLAGS_VALID_DIRECTED_BYTES_XMIT       0x00080000
#define NDIS_STATISTICS_FLAGS_VALID_MULTICAST_BYTES_XMIT      0x00100000
#define NDIS_STATISTICS_FLAGS_VALID_BROADCAST_BYTES_XMIT      0x00200000

#define NDIS_STATISTICS_INFO_REVISION_1 1
typedef struct _NDIS_STATISTICS_INFO {
  NDIS_OBJECT_HEADER Header;
  ULONG              SupportedStatistics;
  ULONG64            ifInDiscards;
  ULONG64            ifInErrors;
  ULONG64            ifHCInOctets;
  ULONG64            ifHCInUcastPkts;
  ULONG64            ifHCInMulticastPkts;
  ULONG64            ifHCInBroadcastPkts;
  ULONG64            ifHCOutOctets;
  ULONG64            ifHCOutUcastPkts;
  ULONG64            ifHCOutMulticastPkts;
  ULONG64            ifHCOutBroadcastPkts;
  ULONG64            ifOutErrors;
  ULONG64            ifOutDiscards;
  ULONG64            ifHCInUcastOctets;
  ULONG64            ifHCInMulticastOctets;
  ULONG64            ifHCInBroadcastOctets;
  ULONG64            ifHCOutUcastOctets;
  ULONG64            ifHCOutMulticastOctets;
  ULONG64            ifHCOutBroadcastOctets;
} NDIS_STATISTICS_INFO, *PNDIS_STATISTICS_INFO;
#define NDIS_SIZEOF_STATISTICS_INFO_REVISION_1 \
  RTL_SIZEOF_THROUGH_FIELD(NDIS_STATISTICS_INFO, ifHCOutBroadcastOctets)
#define NDIS_STATISTICS_INFO_DEFINED 1
#endif

#define BASICNET_TAG 'teNB'

#define BASICNET_MAX_ADAPTERS 8
#define BASICNET_ETH_HEADER 14
#define BASICNET_MTU 1500
#define BASICNET_FRAME_SIZE (BASICNET_ETH_HEADER + BASICNET_MTU)
#define BASICNET_MAX_MULTICAST 32
#define BASICNET_MAX_LINK_SPEED 2500000000ULL
#define BASICNET_DRIVER_VERSION 0x00010000
#define BASICNET_RECEIVE_BUDGET 64

/* Poll intervals in 100 ns units; the long one follows a run of polls without traffic.
 * The timers of NT 6.0 expire with the clock interrupt, so the driver asks for the
 * shortest one the platform can do. */
#define BASICNET_CLOCK_INTERVAL 10000
#define BASICNET_BUSY_INTERVAL 2500
#define BASICNET_IDLE_INTERVAL 40000
#define BASICNET_IDLE_POLLS 128

#define BASICNET_MAC_OPTIONS (NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | \
                              NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | \
                              NDIS_MAC_OPTION_NO_LOOPBACK)
#define BASICNET_SUPPORTED_FILTERS (NDIS_PACKET_TYPE_DIRECTED | \
                                    NDIS_PACKET_TYPE_MULTICAST | \
                                    NDIS_PACKET_TYPE_ALL_MULTICAST | \
                                    NDIS_PACKET_TYPE_BROADCAST)
#define BASICNET_SUPPORTED_STATISTICS (NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_RCV | \
                                       NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_RCV | \
                                       NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_RCV | \
                                       NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV | \
                                       NDIS_STATISTICS_FLAGS_VALID_RCV_ERROR | \
                                       NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_XMIT | \
                                       NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_XMIT | \
                                       NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_XMIT | \
                                       NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT | \
                                       NDIS_STATISTICS_FLAGS_VALID_XMIT_ERROR)

typedef struct _BASICNET_ADAPTER
{
    NDIS_HANDLE MiniportHandle;
    NDIS_HANDLE DmaHandle;
    KTIMER Timer;
    KDPC TimerDpc;
    LONG TimerActive;
    ULONG Slot;

    KDNET_EXTENSIBILITY_EXPORTS Nic;
    DEBUG_DEVICE_DESCRIPTOR Device;
    KDNET_SHARED_DATA Shared;
    UCHAR MacAddress[MAC_ADDRESS_SIZE];
    UCHAR LinkUp;

    PVOID Registers;
    ULONG RegistersLength;
    PVOID Memory;
    ULONG MemoryLength;
    NDIS_PHYSICAL_ADDRESS MemoryAddress;

    NDIS_HANDLE ReceivePool;
    PNET_BUFFER_LIST ReceiveList;
    PMDL ReceiveMdl;

    /* Protects the adapter driver's state and everything below. */
    NDIS_SPIN_LOCK Lock;
    BOOLEAN Running;
    BOOLEAN Paused;
    BOOLEAN Active;
    ULONG IdlePolls;
    ULONG PacketFilter;
    ULONG Lookahead;
    ULONG MulticastCount;
    UCHAR MulticastList[BASICNET_MAX_MULTICAST][MAC_ADDRESS_SIZE];
    PNET_BUFFER_LIST SendHead;
    PNET_BUFFER_LIST SendTail;
    PNET_BUFFER SendBuffer;
    ULONG64 LinkSpeed;
    NET_IF_MEDIA_CONNECT_STATE ConnectState;
    NET_IF_MEDIA_DUPLEX_STATE DuplexState;
    NDIS_STATISTICS_INFO Statistics;
} BASICNET_ADAPTER, *PBASICNET_ADAPTER;

/* What basicnet.sys and kdnic.sys do differently: hardware.c and kdnic.c */
typedef struct _BASICNET_PLATFORM
{
    PCSTR Description;
    ULONG AttributeFlags;
    NDIS_INTERFACE_TYPE InterfaceType;
} BASICNET_PLATFORM;

extern const BASICNET_PLATFORM BasicNetPlatform;

VOID
BasicNetPlatformInitialize(VOID);

/* Fills in the adapter's Nic, Memory and MemoryLength */
NDIS_STATUS
BasicNetPlatformAttach(
    _Inout_ PBASICNET_ADAPTER Adapter,
    _In_opt_ PNDIS_RESOURCE_LIST Resources);

/* Also called after a failed or missing attach */
VOID
BasicNetPlatformDetach(
    _Inout_ PBASICNET_ADAPTER Adapter);

VOID
BasicNetPlatformReset(
    _Inout_ PBASICNET_ADAPTER Adapter);

/* Called without the adapter's lock */
VOID
BasicNetPlatformService(VOID);
