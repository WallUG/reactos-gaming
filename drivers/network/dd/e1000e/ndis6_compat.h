/*
 * PROJECT:     ReactOS Intel PRO/1000 Driver
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     NDIS 6 definitions that ndis.h and ntddndis.h do not have yet
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF (arif.ing@outlook.com)
 *
 * ReactOS: the ones of LiberNT that ndis.h has were removed, and the values of the
 * rest are the ones of Windows (ntddndis.h of mingw-w64).
 */

#pragma once

#include <ntddk.h>
#include <ndis.h>

#define NDIS_INIT_OBJECT_HEADER(_Header, _Type, _Revision, _Size) \
    do { \
        (_Header)->Type = (_Type); \
        (_Header)->Revision = (_Revision); \
        (_Header)->Size = (_Size); \
    } while (0)

#ifndef NDIS_GET_NET_BUFFER_LIST_CANCEL_ID
#define NDIS_GET_NET_BUFFER_LIST_CANCEL_ID(_NBL) \
    ((_NBL)->NetBufferListInfo[NetBufferListCancelId])
#endif

#define OID_GEN_MAX_LINK_SPEED                      0x00010206
#define OID_GEN_INTERRUPT_MODERATION                0x00010209
#define OID_GEN_MEDIA_CONNECT_STATUS_EX             0x0001028A
#define OID_GEN_LINK_SPEED_EX                       0x0001028B
#define OID_GEN_MEDIA_DUPLEX_STATE                  0x0001028C
#define OID_GEN_STATISTICS                          0x00020106
#define OID_GEN_BYTES_RCV                           0x00020219
#define OID_GEN_BYTES_XMIT                          0x0002021A

typedef struct _NDIS_LINK_SPEED
{
    ULONG64 XmitLinkSpeed;
    ULONG64 RcvLinkSpeed;
} NDIS_LINK_SPEED, *PNDIS_LINK_SPEED;

#define NDIS_STATISTICS_INFO_REVISION_1             1

#define NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV       0x00000008
#define NDIS_STATISTICS_FLAGS_VALID_RCV_DISCARDS    0x00000010
#define NDIS_STATISTICS_FLAGS_VALID_RCV_ERROR       0x00000020
#define NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT      0x00000200
#define NDIS_STATISTICS_FLAGS_VALID_XMIT_ERROR      0x00000400
#define NDIS_STATISTICS_FLAGS_VALID_XMIT_DISCARDS   0x00008000

typedef struct _NDIS_STATISTICS_INFO
{
    NDIS_OBJECT_HEADER Header;
    ULONG SupportedStatistics;
    ULONG64 ifInDiscards;
    ULONG64 ifInErrors;
    ULONG64 ifHCInOctets;
    ULONG64 ifHCInUcastPkts;
    ULONG64 ifHCInMulticastPkts;
    ULONG64 ifHCInBroadcastPkts;
    ULONG64 ifHCOutOctets;
    ULONG64 ifHCOutUcastPkts;
    ULONG64 ifHCOutMulticastPkts;
    ULONG64 ifHCOutBroadcastPkts;
    ULONG64 ifOutErrors;
    ULONG64 ifOutDiscards;
    ULONG64 ifHCInUcastOctets;
    ULONG64 ifHCInMulticastOctets;
    ULONG64 ifHCInBroadcastOctets;
    ULONG64 ifHCOutUcastOctets;
    ULONG64 ifHCOutMulticastOctets;
    ULONG64 ifHCOutBroadcastOctets;
} NDIS_STATISTICS_INFO, *PNDIS_STATISTICS_INFO;

#define NDIS_INTERRUPT_MODERATION_PARAMETERS_REVISION_1 1
#define NDIS_INTERRUPT_MODERATION_CHANGE_NEEDS_RESET    0x00000001

typedef enum _NDIS_INTERRUPT_MODERATION
{
    NdisInterruptModerationUnknown,
    NdisInterruptModerationNotSupported,
    NdisInterruptModerationEnabled,
    NdisInterruptModerationDisabled
} NDIS_INTERRUPT_MODERATION, *PNDIS_INTERRUPT_MODERATION;

typedef struct _NDIS_INTERRUPT_MODERATION_PARAMETERS
{
    NDIS_OBJECT_HEADER Header;
    ULONG Flags;
    NDIS_INTERRUPT_MODERATION InterruptModeration;
} NDIS_INTERRUPT_MODERATION_PARAMETERS, *PNDIS_INTERRUPT_MODERATION_PARAMETERS;
