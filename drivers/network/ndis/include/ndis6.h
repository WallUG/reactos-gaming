/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS NDIS library
 * FILE:        ndis/ndis6.h
 * PURPOSE:     NDIS 6 miniport model on top of the NDIS 5 logical adapter
 *
 * An NDIS 6 miniport (NdisMRegisterMiniportDriver) gets the same LOGICAL_ADAPTER
 * as an NDIS 5 one, so protocols (tcpip.sys is NDIS 5) bind to it unchanged. The
 * places where ndis.sys calls into the miniport check Adapter->Ndis6.IsNdis6 and go
 * through ndis6.c, which translates:
 *   NDIS_PACKET        -> NET_BUFFER_LIST     (send, completed back as NDIS_PACKET)
 *   NET_BUFFER_LIST    -> receive indication  (data copied, NBLs returned at once)
 *   NDIS_REQUEST       -> NDIS_OID_REQUEST    (OIDs NDIS answers itself are answered
 *                                              from the adapter attributes)
 *   NDIS_STATUS_LINK_STATE -> NDIS_STATUS_MEDIA_CONNECT / MEDIA_DISCONNECT
 * and runs the NDIS 6 state machine (Initializing -> Paused -> Restarting -> Running
 * -> Pausing -> Paused -> Halted).
 */

#pragma once

struct _LOGICAL_ADAPTER;

typedef enum _NDIS6_MINIPORT_STATE {
    Ndis6StateHalted = 0,
    Ndis6StateInitializing,
    Ndis6StatePaused,
    Ndis6StateRestarting,
    Ndis6StateRunning,
    Ndis6StatePausing
} NDIS6_MINIPORT_STATE;

/* Per miniport driver (inside NDIS_M_DRIVER_BLOCK) */
typedef struct _NDIS6_DRIVER {
    BOOLEAN                                 IsNdis6;
    BOOLEAN                                 HasPnpCharacteristics;
    NDIS_HANDLE                             MiniportDriverContext;
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS    Chars;
    NDIS_MINIPORT_PNP_CHARACTERISTICS       PnpChars;
} NDIS6_DRIVER, *PNDIS6_DRIVER;

/* NdisMRegisterInterruptEx */
typedef struct _NDIS6_INTERRUPT {
    struct _LOGICAL_ADAPTER                 *Adapter;
    NDIS_HANDLE                             MiniportInterruptContext;
    NDIS_MINIPORT_INTERRUPT_CHARACTERISTICS Chars;
    PKINTERRUPT                             InterruptObject;
    ULONG                                   DpcCount;
    KDPC                                    Dpc[MAXIMUM_PROCESSORS];
    LONG                                    DpcsInFlight;
} NDIS6_INTERRUPT, *PNDIS6_INTERRUPT;

/* NdisMRegisterScatterGatherDma */
typedef struct _NDIS6_DMA {
    struct _LOGICAL_ADAPTER                 *Adapter;
    PDMA_ADAPTER                            DmaAdapter;
    ULONG                                   NumberOfMapRegisters;
    NDIS_SG_DMA_DESCRIPTION                 Description;
} NDIS6_DMA, *PNDIS6_DMA;

/* An NDIS_OID_REQUEST built from an NDIS 5 NDIS_REQUEST */
typedef struct _NDIS6_OID_WRAPPER {
    NDIS_OID_REQUEST                        OidRequest;
    PNDIS_REQUEST                           NdisRequest;
} NDIS6_OID_WRAPPER, *PNDIS6_OID_WRAPPER;

/* Per adapter (inside LOGICAL_ADAPTER) */
typedef struct _NDIS6_ADAPTER {
    BOOLEAN                                 IsNdis6;
    BOOLEAN                                 RegistrationAttributesSet;
    BOOLEAN                                 GeneralAttributesSet;
    BOOLEAN                                 HasPmCapabilities;
    BOOLEAN                                 ShutdownRegistered;
    BOOLEAN                                 BugcheckRegistered;
    NDIS6_MINIPORT_STATE                    State;
    KSPIN_LOCK                              StateLock;
    KEVENT                                  PauseCompleteEvent;
    KEVENT                                  RestartCompleteEvent;
    NDIS_STATUS                             RestartStatus;
    NDIS_HANDLE                             MiniportAddDeviceContext;
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES General;
    NDIS_PNP_CAPABILITIES                   PmCapabilities;
    PNDIS_OID                               SupportedOidList;
    ULONG                                   SupportedOidListLength;
    NDIS_LINK_STATE                         LinkState;
    ULONG                                   CurrentLookahead;
    NET_IFINDEX                             IfIndex;
    NET_LUID                                NetLuid;
    PNDIS6_INTERRUPT                        Interrupt;
    PNDIS6_DMA                              Dma;
    NDIS_HANDLE                             SendNblPool;
    NDIS_HANDLE                             ReceivePacketPool;
    NDIS_HANDLE                             ReceiveBufferPool;
    LONG                                    OutstandingSends;
    KBUGCHECK_CALLBACK_RECORD               BugcheckRecord;
} NDIS6_ADAPTER, *PNDIS6_ADAPTER;

/* ndis6.c, called from the NDIS 5 code */

NTSTATUS
Ndis6InitializeAdapter(
    struct _LOGICAL_ADAPTER *Adapter);

NDIS_STATUS
Ndis6RestartAdapter(
    struct _LOGICAL_ADAPTER *Adapter);

VOID
Ndis6HaltAdapter(
    struct _LOGICAL_ADAPTER *Adapter,
    NDIS_HALT_ACTION HaltAction);

VOID
Ndis6ShutdownAdapter(
    struct _LOGICAL_ADAPTER *Adapter,
    NDIS_SHUTDOWN_ACTION ShutdownAction);

NDIS_STATUS
Ndis6DoRequest(
    struct _LOGICAL_ADAPTER *Adapter,
    PNDIS_REQUEST NdisRequest);

NDIS_STATUS
Ndis6SendPackets(
    struct _LOGICAL_ADAPTER *Adapter,
    PPNDIS_PACKET PacketArray,
    UINT NumberOfPackets,
    BOOLEAN CompleteOnFailure);

BOOLEAN
Ndis6CheckForHang(
    struct _LOGICAL_ADAPTER *Adapter);

NDIS_STATUS
Ndis6Reset(
    struct _LOGICAL_ADAPTER *Adapter,
    PBOOLEAN AddressingReset);

NTSTATUS
Ndis6AddDevice(
    struct _LOGICAL_ADAPTER *Adapter);

VOID
Ndis6RemoveDevice(
    struct _LOGICAL_ADAPTER *Adapter);

NTSTATUS
Ndis6FilterResourceRequirements(
    struct _LOGICAL_ADAPTER *Adapter,
    PIRP Irp,
    NTSTATUS LowerStatus);

VOID
Ndis6DevicePnPEventNotify(
    struct _LOGICAL_ADAPTER *Adapter,
    NDIS_DEVICE_PNP_EVENT PnPEvent,
    PVOID InformationBuffer,
    ULONG InformationBufferLength);

NTSTATUS
Ndis6QueryRemoveAdapter(
    struct _LOGICAL_ADAPTER *Adapter,
    BOOLEAN IsStop);

VOID
Ndis6CancelRemoveAdapter(
    struct _LOGICAL_ADAPTER *Adapter);

/* EOF */
