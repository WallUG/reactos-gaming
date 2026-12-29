/*
 * PROJECT:     ReactOS tests
 * LICENSE:     GPL-2.0+ (https://spdx.org/licenses/GPL-2.0+)
 * PURPOSE:     NDIS 6.0 test miniport for the Intel PRO/1000 that QEMU emulates
 *
 * The hardware code is the in-tree e1000 driver (hardware.c, info.c); this file is
 * the NDIS 6 miniport interface written the way a Vista miniport does it, so that the
 * NDIS 6 support of ndis.sys runs end to end in QEMU:
 *   - NdisMRegisterMiniportDriver, NdisMSetMiniportAttributes (registration, general)
 *   - NdisMGetBusData for the PCI header, translated resources in the init parameters
 *   - NdisMRegisterScatterGatherDma + NdisMAllocateNetBufferSGList for every send
 *     (one transmit descriptor per scatter/gather element)
 *   - NdisMRegisterInterruptEx, MiniportInterruptDPC
 *   - receive NBLs over MDLs of the receive ring (NdisAllocateMdl), indicated with
 *     NdisMIndicateReceiveNetBufferLists and given back to the NIC only when NDIS
 *     returns them in MiniportReturnNetBufferLists
 *   - NdisMIndicateStatusEx(NDIS_STATUS_LINK_STATE), MiniportPause/Restart
 */

#include "nic.h"

#include <debug.h>

#define E1000N6_TAG 'n6eE'

typedef struct _E1000N6_ADAPTER
{
    /* First: hardware.c and info.c take a PE1000_ADAPTER */
    E1000_ADAPTER Hw;

    NDIS_HANDLE MiniportHandle;
    NDIS_HANDLE InterruptHandle;
    NDIS_HANDLE DmaHandle;
    NDIS_HANDLE RxNblPool;

    /* Transmit: TxNb/TxSgl are set on the descriptor that ends a NET_BUFFER */
    KSPIN_LOCK TxLock;
    PNET_BUFFER TxNb[NUM_TRANSMIT_DESCRIPTORS];
    PSCATTER_GATHER_LIST TxSgl[NUM_TRANSMIT_DESCRIPTORS];
    ULONG TxFree;
    PNET_BUFFER TxQueueHead;
    PNET_BUFFER TxQueueTail;
    LONG TxNblsInFlight;

    /* Receive: one NBL per descriptor of the ring */
    KSPIN_LOCK RxLock;
    PNET_BUFFER_LIST RxNbl[NUM_RECEIVE_DESCRIPTORS];
    PMDL RxMdl[NUM_RECEIVE_DESCRIPTORS];
    BOOLEAN RxDone[NUM_RECEIVE_DESCRIPTORS];
    ULONG RxNext;
    ULONG RxTail;
    LONG RxNblsOutstanding;

    BOOLEAN Paused;
    BOOLEAN PausePending;

    ULONG64 TxOk;
    ULONG64 RxOk;
} E1000N6_ADAPTER, *PE1000N6_ADAPTER;

/* NET_BUFFER MiniportReserved: [0] its NBL, [1] next in the wait queue, [2] its SG list */
#define NB_NBL(_Nb)   ((PNET_BUFFER_LIST)NET_BUFFER_MINIPORT_RESERVED(_Nb)[0])
#define NB_NEXT(_Nb)  (NET_BUFFER_MINIPORT_RESERVED(_Nb)[1])
#define NB_SGL(_Nb)   (NET_BUFFER_MINIPORT_RESERVED(_Nb)[2])
/* NET_BUFFER_LIST MiniportReserved: [0] NBs still to complete (send) / ring index (receive) */
#define NBL_COUNT(_Nbl) (NET_BUFFER_LIST_MINIPORT_RESERVED(_Nbl)[0])

static NDIS_HANDLE DriverHandle;

/* The e1000 hardware code traces through NDIS_DbgPrint (its ndis.c defines this) */
ULONG DebugTraceLevel = MIN_TRACE;

static NDIS_OID E1000N6SupportedOids[] =
{
    OID_GEN_SUPPORTED_LIST,
    OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_HARDWARE_STATUS,
    OID_GEN_MEDIA_SUPPORTED,
    OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD,
    OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_LINK_SPEED,
    OID_GEN_TRANSMIT_BUFFER_SPACE,
    OID_GEN_RECEIVE_BUFFER_SPACE,
    OID_GEN_RECEIVE_BLOCK_SIZE,
    OID_GEN_TRANSMIT_BLOCK_SIZE,
    OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION,
    OID_GEN_VENDOR_DRIVER_VERSION,
    OID_GEN_CURRENT_LOOKAHEAD,
    OID_802_3_MULTICAST_LIST,
    OID_GEN_DRIVER_VERSION,
    OID_GEN_MAXIMUM_TOTAL_SIZE,
    OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS,
    OID_802_3_PERMANENT_ADDRESS,
    OID_802_3_CURRENT_ADDRESS,
    OID_802_3_MAXIMUM_LIST_SIZE,
    OID_GEN_XMIT_OK,
    OID_GEN_RCV_OK,
};

static
VOID
E1000N6IndicateLinkState(
    PE1000N6_ADAPTER Adapter)
{
    NDIS_STATUS_INDICATION Indication;
    NDIS_LINK_STATE LinkState;

    RtlZeroMemory(&LinkState, sizeof(LinkState));
    LinkState.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    LinkState.Header.Revision = NDIS_LINK_STATE_REVISION_1;
    LinkState.Header.Size = NDIS_SIZEOF_LINK_STATE_REVISION_1;
    LinkState.MediaConnectState = (Adapter->Hw.MediaState == NdisMediaStateConnected) ?
                                  MediaConnectStateConnected : MediaConnectStateDisconnected;
    LinkState.MediaDuplexState = MediaDuplexStateFull;
    LinkState.XmitLinkSpeed = LinkState.RcvLinkSpeed = (ULONG64)Adapter->Hw.LinkSpeedMbps * 1000000;
    LinkState.PauseFunctions = NdisPauseFunctionsUnsupported;

    RtlZeroMemory(&Indication, sizeof(Indication));
    Indication.Header.Type = NDIS_OBJECT_TYPE_STATUS_INDICATION;
    Indication.Header.Revision = NDIS_STATUS_INDICATION_REVISION_1;
    Indication.Header.Size = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
    Indication.SourceHandle = Adapter->MiniportHandle;
    Indication.StatusCode = NDIS_STATUS_LINK_STATE;
    Indication.StatusBuffer = &LinkState;
    Indication.StatusBufferSize = sizeof(LinkState);

    NdisMIndicateStatusEx(Adapter->MiniportHandle, &Indication);
}

static
VOID
E1000N6CheckPauseComplete(
    PE1000N6_ADAPTER Adapter)
{
    if (Adapter->PausePending &&
        Adapter->TxNblsInFlight == 0 && Adapter->RxNblsOutstanding == 0)
    {
        Adapter->PausePending = FALSE;
        NDIS_DbgPrint(MIN_TRACE, ("e1000n6: pause complete\n"));
        NdisMPauseComplete(Adapter->MiniportHandle);
    }
}

/* ---- Transmit ---------------------------------------------------------- */

static
VOID
E1000N6NbDone(
    PE1000N6_ADAPTER Adapter,
    PNET_BUFFER Nb,
    NDIS_STATUS Status,
    PNET_BUFFER_LIST *CompleteHead)
/* TxLock held: one NET_BUFFER is finished, its NBL is completed with the last one */
{
    PNET_BUFFER_LIST Nbl = NB_NBL(Nb);

    if (Status != NDIS_STATUS_SUCCESS)
        NET_BUFFER_LIST_STATUS(Nbl) = Status;

    NBL_COUNT(Nbl) = (PVOID)((ULONG_PTR)NBL_COUNT(Nbl) - 1);
    if (NBL_COUNT(Nbl) == 0)
    {
        Nbl->Next = *CompleteHead;
        *CompleteHead = Nbl;
    }
}

static
VOID
E1000N6CompleteNbls(
    PE1000N6_ADAPTER Adapter,
    PNET_BUFFER_LIST Head)
{
    PNET_BUFFER_LIST Nbl;
    LONG Count = 0;

    if (!Head)
        return;

    for (Nbl = Head; Nbl; Nbl = Nbl->Next)
        Count++;

    NdisMSendNetBufferListsComplete(Adapter->MiniportHandle, Head,
                                    NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL);

    InterlockedExchangeAdd(&Adapter->TxNblsInFlight, -Count);
}

static
VOID
E1000N6PostNb(
    PE1000N6_ADAPTER Adapter,
    PNET_BUFFER Nb)
/* TxLock held, enough free descriptors: one descriptor per SG element */
{
    PSCATTER_GATHER_LIST Sgl = NB_SGL(Nb);
    volatile PE1000_TRANSMIT_DESCRIPTOR Descriptor;
    ULONG i, Index;

    for (i = 0; i < Sgl->NumberOfElements; i++)
    {
        Index = Adapter->Hw.CurrentTxDesc;
        Descriptor = Adapter->Hw.TransmitDescriptors + Index;

        Descriptor->Address = Sgl->Elements[i].Address.QuadPart;
        Descriptor->Length = (USHORT)Sgl->Elements[i].Length;
        Descriptor->ChecksumOffset = 0;
        Descriptor->Command = E1000_TDESC_CMD_RS | E1000_TDESC_CMD_IFCS | E1000_TDESC_CMD_IDE |
                              ((i + 1 == Sgl->NumberOfElements) ? E1000_TDESC_CMD_EOP : 0);
        Descriptor->Status = 0;
        Descriptor->ChecksumStartField = 0;
        Descriptor->Special = 0;

        Adapter->TxNb[Index] = (i + 1 == Sgl->NumberOfElements) ? Nb : NULL;
        Adapter->TxSgl[Index] = (i + 1 == Sgl->NumberOfElements) ? Sgl : NULL;

        Adapter->Hw.CurrentTxDesc = (Index + 1) % NUM_TRANSMIT_DESCRIPTORS;
        Adapter->TxFree--;
    }

    E1000WriteUlong(&Adapter->Hw, E1000_REG_TDT, Adapter->Hw.CurrentTxDesc);
}

static
VOID
NTAPI
E1000N6ProcessSGList(
    IN PDEVICE_OBJECT DeviceObject,
    IN PVOID Reserved,
    IN PSCATTER_GATHER_LIST Sgl,
    IN PVOID Context)
{
    PNET_BUFFER Nb = Context;
    PE1000N6_ADAPTER Adapter = NET_BUFFER_LIST_MINIPORT_RESERVED(NB_NBL(Nb))[1];
    PNET_BUFFER_LIST CompleteHead = NULL;

    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Reserved);

    KeAcquireSpinLockAtDpcLevel(&Adapter->TxLock);

    NB_SGL(Nb) = Sgl;
    if (Sgl->NumberOfElements >= NUM_TRANSMIT_DESCRIPTORS)
    {
        NdisMFreeNetBufferSGList(Adapter->DmaHandle, Sgl, Nb);
        E1000N6NbDone(Adapter, Nb, NDIS_STATUS_INVALID_LENGTH, &CompleteHead);
    }
    else if (Adapter->TxQueueHead || Sgl->NumberOfElements > Adapter->TxFree)
    {
        /* Wait for descriptors, in order */
        NB_NEXT(Nb) = NULL;
        if (Adapter->TxQueueTail)
            NB_NEXT(Adapter->TxQueueTail) = Nb;
        else
            Adapter->TxQueueHead = Nb;
        Adapter->TxQueueTail = Nb;
    }
    else
    {
        E1000N6PostNb(Adapter, Nb);
    }

    KeReleaseSpinLockFromDpcLevel(&Adapter->TxLock);

    E1000N6CompleteNbls(Adapter, CompleteHead);
}

static
VOID
NTAPI
E1000N6SendNetBufferLists(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNET_BUFFER_LIST NetBufferList,
    IN NDIS_PORT_NUMBER PortNumber,
    IN ULONG SendFlags)
{
    PE1000N6_ADAPTER Adapter = MiniportAdapterContext;
    PNET_BUFFER_LIST Nbl, Next, CompleteHead = NULL;
    PNET_BUFFER Nb, NextNb;
    NDIS_STATUS Status;
    ULONG_PTR Count;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(PortNumber);
    UNREFERENCED_PARAMETER(SendFlags);

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);

    for (Nbl = NetBufferList; Nbl; Nbl = Next)
    {
        Next = Nbl->Next;
        Nbl->Next = NULL;
        NET_BUFFER_LIST_STATUS(Nbl) = NDIS_STATUS_SUCCESS;
        InterlockedIncrement(&Adapter->TxNblsInFlight);

        Count = 0;
        for (Nb = NET_BUFFER_LIST_FIRST_NB(Nbl); Nb; Nb = NET_BUFFER_NEXT_NB(Nb))
            Count++;

        if (Adapter->Paused || Count == 0)
        {
            NET_BUFFER_LIST_STATUS(Nbl) = Adapter->Paused ? NDIS_STATUS_PAUSED : NDIS_STATUS_SUCCESS;
            Nbl->Next = CompleteHead;
            CompleteHead = Nbl;
            continue;
        }

        /* SourceHandle belongs to NDIS; the ProcessSGList context finds the adapter here */
        NBL_COUNT(Nbl) = (PVOID)Count;
        NET_BUFFER_LIST_MINIPORT_RESERVED(Nbl)[1] = Adapter;

        for (Nb = NET_BUFFER_LIST_FIRST_NB(Nbl); Nb; Nb = NextNb)
        {
            NextNb = NET_BUFFER_NEXT_NB(Nb);
            NET_BUFFER_MINIPORT_RESERVED(Nb)[0] = Nbl;

            Status = NdisMAllocateNetBufferSGList(Adapter->DmaHandle, Nb, Nb,
                                                  NDIS_SG_LIST_WRITE_TO_DEVICE, NULL, 0);
            if (Status != NDIS_STATUS_SUCCESS)
            {
                NDIS_DbgPrint(MIN_TRACE, ("e1000n6: NdisMAllocateNetBufferSGList failed 0x%lx\n", Status));
                KeAcquireSpinLockAtDpcLevel(&Adapter->TxLock);
                E1000N6NbDone(Adapter, Nb, Status, &CompleteHead);
                KeReleaseSpinLockFromDpcLevel(&Adapter->TxLock);
            }
        }
    }

    E1000N6CompleteNbls(Adapter, CompleteHead);
    KeLowerIrql(OldIrql);
}

static
VOID
E1000N6TransmitDone(
    PE1000N6_ADAPTER Adapter)
{
    volatile PE1000_TRANSMIT_DESCRIPTOR Descriptor;
    PNET_BUFFER_LIST CompleteHead = NULL;
    PNET_BUFFER Nb;
    ULONG Index;

    KeAcquireSpinLockAtDpcLevel(&Adapter->TxLock);

    while (Adapter->Hw.LastTxDesc != Adapter->Hw.CurrentTxDesc)
    {
        Index = Adapter->Hw.LastTxDesc;
        Descriptor = Adapter->Hw.TransmitDescriptors + Index;
        if (!(Descriptor->Status & E1000_TDESC_STATUS_DD))
            break;

        if (Adapter->TxNb[Index])
        {
            NdisMFreeNetBufferSGList(Adapter->DmaHandle, Adapter->TxSgl[Index], Adapter->TxNb[Index]);
            E1000N6NbDone(Adapter, Adapter->TxNb[Index], NDIS_STATUS_SUCCESS, &CompleteHead);
            Adapter->TxNb[Index] = NULL;
            Adapter->TxSgl[Index] = NULL;
            Adapter->TxOk++;
        }

        Descriptor->Status = 0;
        Adapter->Hw.LastTxDesc = (Index + 1) % NUM_TRANSMIT_DESCRIPTORS;
        Adapter->TxFree++;
    }

    /* Whatever waited for descriptors */
    while ((Nb = Adapter->TxQueueHead) &&
           ((PSCATTER_GATHER_LIST)NB_SGL(Nb))->NumberOfElements <= Adapter->TxFree)
    {
        Adapter->TxQueueHead = NB_NEXT(Nb);
        if (!Adapter->TxQueueHead)
            Adapter->TxQueueTail = NULL;
        E1000N6PostNb(Adapter, Nb);
    }

    KeReleaseSpinLockFromDpcLevel(&Adapter->TxLock);

    E1000N6CompleteNbls(Adapter, CompleteHead);
}

/* ---- Receive ----------------------------------------------------------- */

static
VOID
E1000N6RxGiveBack(
    PE1000N6_ADAPTER Adapter,
    ULONG Index)
/* RxLock held: the descriptor is free again; the tail moves over the finished ones */
{
    ULONG Next;
    BOOLEAN Moved = FALSE;

    Adapter->RxDone[Index] = TRUE;

    for (;;)
    {
        Next = (Adapter->RxTail + 1) % NUM_RECEIVE_DESCRIPTORS;
        if (Next == Adapter->RxNext || !Adapter->RxDone[Next])
            break;
        Adapter->RxDone[Next] = FALSE;
        Adapter->Hw.ReceiveDescriptors[Next].Status = 0;
        Adapter->RxTail = Next;
        Moved = TRUE;
    }

    if (Moved)
        E1000WriteUlong(&Adapter->Hw, E1000_REG_RDT, Adapter->RxTail);
}

static
VOID
E1000N6Receive(
    PE1000N6_ADAPTER Adapter)
{
    volatile PE1000_RECEIVE_DESCRIPTOR Descriptor;
    PNET_BUFFER_LIST Head = NULL, Tail = NULL, Nbl;
    PNET_BUFFER Nb;
    ULONG Index, Count = 0;

    KeAcquireSpinLockAtDpcLevel(&Adapter->RxLock);

    for (;;)
    {
        Index = Adapter->RxNext;
        Descriptor = Adapter->Hw.ReceiveDescriptors + Index;
        if (!(Descriptor->Status & E1000_RDESC_STATUS_DD))
            break;

        Adapter->RxNext = (Index + 1) % NUM_RECEIVE_DESCRIPTORS;

        if (Adapter->Paused || !Adapter->Hw.PacketFilter ||
            !(Descriptor->Status & E1000_RDESC_STATUS_EOP) ||
            Descriptor->Length <= sizeof(ETH_HEADER))
        {
            E1000N6RxGiveBack(Adapter, Index);
            continue;
        }

        Nbl = Adapter->RxNbl[Index];
        Nb = NET_BUFFER_LIST_FIRST_NB(Nbl);
        NET_BUFFER_DATA_LENGTH(Nb) = Descriptor->Length;
        NET_BUFFER_DATA_OFFSET(Nb) = 0;
        NET_BUFFER_CURRENT_MDL(Nb) = Adapter->RxMdl[Index];
        NET_BUFFER_CURRENT_MDL_OFFSET(Nb) = 0;
        Nbl->Next = NULL;
        Nbl->SourceHandle = Adapter->MiniportHandle;
        NET_BUFFER_LIST_STATUS(Nbl) = NDIS_STATUS_SUCCESS;

        if (Tail)
            Tail->Next = Nbl;
        else
            Head = Nbl;
        Tail = Nbl;
        Count++;
        Adapter->RxNblsOutstanding++;
        Adapter->RxOk++;
    }

    KeReleaseSpinLockFromDpcLevel(&Adapter->RxLock);

    if (Head)
    {
        /* They come back in E1000N6ReturnNetBufferLists */
        NdisMIndicateReceiveNetBufferLists(Adapter->MiniportHandle, Head, NDIS_DEFAULT_PORT_NUMBER,
                                           Count, NDIS_RECEIVE_FLAGS_DISPATCH_LEVEL);
    }
}

static
VOID
NTAPI
E1000N6ReturnNetBufferLists(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNET_BUFFER_LIST NetBufferLists,
    IN ULONG ReturnFlags)
{
    PE1000N6_ADAPTER Adapter = MiniportAdapterContext;
    PNET_BUFFER_LIST Nbl, Next;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(ReturnFlags);

    KeAcquireSpinLock(&Adapter->RxLock, &OldIrql);
    for (Nbl = NetBufferLists; Nbl; Nbl = Next)
    {
        Next = Nbl->Next;
        Nbl->Next = NULL;
        E1000N6RxGiveBack(Adapter, (ULONG)(ULONG_PTR)NBL_COUNT(Nbl));
        Adapter->RxNblsOutstanding--;
    }
    E1000N6CheckPauseComplete(Adapter);
    KeReleaseSpinLock(&Adapter->RxLock, OldIrql);
}

/* ---- Interrupts -------------------------------------------------------- */

static
BOOLEAN
NTAPI
E1000N6Isr(
    IN NDIS_HANDLE MiniportInterruptContext,
    OUT PBOOLEAN QueueDefaultInterruptDpc,
    OUT PULONG TargetProcessors)
{
    PE1000N6_ADAPTER Adapter = MiniportInterruptContext;
    ULONG Value;

    *TargetProcessors = 0;

    /* Reading ICR acknowledges the causes */
    E1000ReadUlong(&Adapter->Hw, E1000_REG_ICR, &Value);
    Value &= Adapter->Hw.InterruptMask;
    _InterlockedOr(&Adapter->Hw.InterruptPending, Value);

    *QueueDefaultInterruptDpc = (Value != 0);
    return (Value != 0);
}

static
VOID
NTAPI
E1000N6InterruptDpc(
    IN NDIS_HANDLE MiniportInterruptContext,
    IN PVOID MiniportDpcContext,
    IN PVOID NdisReserved1,
    IN PVOID NdisReserved2)
{
    PE1000N6_ADAPTER Adapter = MiniportInterruptContext;
    ULONG Pending;

    UNREFERENCED_PARAMETER(MiniportDpcContext);
    UNREFERENCED_PARAMETER(NdisReserved1);
    UNREFERENCED_PARAMETER(NdisReserved2);

    Pending = _InterlockedExchange(&Adapter->Hw.InterruptPending, 0);

    if (Pending & E1000_IMS_LSC)
    {
        NICUpdateLinkStatus(&Adapter->Hw);
        NDIS_DbgPrint(MIN_TRACE, ("e1000n6: link %s, %lu Mbps\n",
                Adapter->Hw.MediaState == NdisMediaStateConnected ? "up" : "down",
                Adapter->Hw.LinkSpeedMbps));
        E1000N6IndicateLinkState(Adapter);
    }

    if (Pending & (E1000_IMS_RXDMT0 | E1000_IMS_RXT0))
        E1000N6Receive(Adapter);

    if (Pending & (E1000_IMS_TXD_LOW | E1000_IMS_TXDW | E1000_IMS_TXQE))
        E1000N6TransmitDone(Adapter);

    KeAcquireSpinLockAtDpcLevel(&Adapter->RxLock);
    E1000N6CheckPauseComplete(Adapter);
    KeReleaseSpinLockFromDpcLevel(&Adapter->RxLock);
}

/* ---- OID requests ------------------------------------------------------ */

static
NDIS_STATUS
NTAPI
E1000N6OidRequest(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNDIS_OID_REQUEST OidRequest)
{
    PE1000N6_ADAPTER Adapter = MiniportAdapterContext;
    NDIS_STATUS Status;
    ULONG Done = 0, Needed = 0;
    ULONG64 Counter;

    switch (OidRequest->RequestType)
    {
        case NdisRequestQueryInformation:
        case NdisRequestQueryStatistics:
            if (OidRequest->DATA.QUERY_INFORMATION.Oid == OID_GEN_XMIT_OK ||
                OidRequest->DATA.QUERY_INFORMATION.Oid == OID_GEN_RCV_OK)
            {
                Counter = (OidRequest->DATA.QUERY_INFORMATION.Oid == OID_GEN_XMIT_OK) ?
                          Adapter->TxOk : Adapter->RxOk;
                Done = (OidRequest->DATA.QUERY_INFORMATION.InformationBufferLength >= sizeof(ULONG64)) ?
                       sizeof(ULONG64) : sizeof(ULONG);
                if (OidRequest->DATA.QUERY_INFORMATION.InformationBufferLength < Done)
                {
                    OidRequest->DATA.QUERY_INFORMATION.BytesNeeded = sizeof(ULONG64);
                    return NDIS_STATUS_BUFFER_TOO_SHORT;
                }
                RtlCopyMemory(OidRequest->DATA.QUERY_INFORMATION.InformationBuffer, &Counter, Done);
                OidRequest->DATA.QUERY_INFORMATION.BytesWritten = Done;
                return NDIS_STATUS_SUCCESS;
            }
            Status = MiniportQueryInformation(&Adapter->Hw,
                                              OidRequest->DATA.QUERY_INFORMATION.Oid,
                                              OidRequest->DATA.QUERY_INFORMATION.InformationBuffer,
                                              OidRequest->DATA.QUERY_INFORMATION.InformationBufferLength,
                                              &Done, &Needed);
            OidRequest->DATA.QUERY_INFORMATION.BytesWritten = Done;
            OidRequest->DATA.QUERY_INFORMATION.BytesNeeded = Needed;
            break;

        case NdisRequestSetInformation:
            Status = MiniportSetInformation(&Adapter->Hw,
                                            OidRequest->DATA.SET_INFORMATION.Oid,
                                            OidRequest->DATA.SET_INFORMATION.InformationBuffer,
                                            OidRequest->DATA.SET_INFORMATION.InformationBufferLength,
                                            &Done, &Needed);
            OidRequest->DATA.SET_INFORMATION.BytesRead = Done;
            OidRequest->DATA.SET_INFORMATION.BytesNeeded = Needed;
            break;

        default:
            Status = NDIS_STATUS_NOT_SUPPORTED;
            break;
    }

    /* The sets are few; the queries include the statistics tcpip polls all the time */
    NDIS_DbgPrint((OidRequest->RequestType == NdisRequestSetInformation) ? MIN_TRACE : MID_TRACE,
                  ("e1000n6: OID 0x%08lx type %d -> 0x%lx\n",
                   OidRequest->DATA.QUERY_INFORMATION.Oid, OidRequest->RequestType, Status));
    return Status;
}

static
VOID
NTAPI
E1000N6CancelOidRequest(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PVOID RequestId)
{
    /* Every request completes synchronously */
}

/* ---- Pause, restart, halt ---------------------------------------------- */

static
NDIS_STATUS
NTAPI
E1000N6Pause(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNDIS_MINIPORT_PAUSE_PARAMETERS PauseParameters)
{
    PE1000N6_ADAPTER Adapter = MiniportAdapterContext;
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;
    KIRQL OldIrql;

    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: MiniportPause (reason 0x%lx)\n", PauseParameters->PauseReason));

    KeAcquireSpinLock(&Adapter->RxLock, &OldIrql);
    Adapter->Paused = TRUE;
    if (Adapter->TxNblsInFlight != 0 || Adapter->RxNblsOutstanding != 0)
    {
        Adapter->PausePending = TRUE;
        Status = NDIS_STATUS_PENDING;
    }
    KeReleaseSpinLock(&Adapter->RxLock, OldIrql);

    return Status;
}

static
NDIS_STATUS
NTAPI
E1000N6Restart(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNDIS_MINIPORT_RESTART_PARAMETERS RestartParameters)
{
    PE1000N6_ADAPTER Adapter = MiniportAdapterContext;

    UNREFERENCED_PARAMETER(RestartParameters);

    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: MiniportRestart\n"));
    Adapter->Paused = FALSE;
    return NDIS_STATUS_SUCCESS;
}

static
VOID
E1000N6Free(
    PE1000N6_ADAPTER Adapter)
{
    ULONG i;

    if (Adapter->InterruptHandle)
    {
        NICDisableInterrupts(&Adapter->Hw);
        NdisMDeregisterInterruptEx(Adapter->InterruptHandle);
    }

    if (Adapter->Hw.IoBase)
        NICDisableTxRx(&Adapter->Hw);

    for (i = 0; i < NUM_RECEIVE_DESCRIPTORS; i++)
    {
        if (Adapter->RxNbl[i])
            NdisFreeNetBufferList(Adapter->RxNbl[i]);
        if (Adapter->RxMdl[i])
            NdisFreeMdl(Adapter->RxMdl[i]);
    }
    if (Adapter->RxNblPool)
        NdisFreeNetBufferListPool(Adapter->RxNblPool);

    /* Shared memory goes back through the DMA adapter, before it is deregistered */
    NICReleaseIoResources(&Adapter->Hw);

    if (Adapter->DmaHandle)
        NdisMDeregisterScatterGatherDma(Adapter->DmaHandle);

    NdisFreeMemory(Adapter, sizeof(*Adapter), 0);
}

static
VOID
NTAPI
E1000N6Halt(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN NDIS_HALT_ACTION HaltAction)
{
    PE1000N6_ADAPTER Adapter = MiniportAdapterContext;

    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: MiniportHaltEx (action %d), sent %I64u received %I64u\n",
            HaltAction, Adapter->TxOk, Adapter->RxOk));
    E1000N6Free(Adapter);
}

static
VOID
NTAPI
E1000N6Shutdown(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN NDIS_SHUTDOWN_ACTION ShutdownAction)
{
    PE1000N6_ADAPTER Adapter = MiniportAdapterContext;

    NICDisableInterrupts(&Adapter->Hw);
    if (ShutdownAction == NdisShutdownPowerOff)
        NICDisableTxRx(&Adapter->Hw);
}

static
NDIS_STATUS
NTAPI
E1000N6Reset(
    IN NDIS_HANDLE MiniportAdapterContext,
    OUT PBOOLEAN AddressingReset)
{
    *AddressingReset = FALSE;
    return NDIS_STATUS_SUCCESS;
}

static
VOID
NTAPI
E1000N6CancelSend(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PVOID CancelId)
{
    /* Sends are on the ring at once; nothing waits long enough to be cancelled */
}

static
VOID
NTAPI
E1000N6DevicePnPEvent(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNET_DEVICE_PNP_EVENT NetDevicePnPEvent)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);

    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: MiniportDevicePnPEventNotify (event %d)\n",
                              NetDevicePnPEvent->DevicePnPEvent));
}

/* ---- Initialization ---------------------------------------------------- */

static
NDIS_STATUS
NTAPI
E1000N6Initialize(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN NDIS_HANDLE MiniportDriverContext,
    IN PNDIS_MINIPORT_INIT_PARAMETERS InitParameters)
{
    PE1000N6_ADAPTER Adapter;
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES Registration;
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES General;
    NDIS_MINIPORT_INTERRUPT_CHARACTERISTICS Interrupt;
    NDIS_SG_DMA_DESCRIPTION Dma;
    NET_BUFFER_LIST_POOL_PARAMETERS Pool;
    PCI_COMMON_CONFIG PciConfig;
    NDIS_STATUS Status;
    ULONG i;

    UNREFERENCED_PARAMETER(MiniportDriverContext);

    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: MiniportInitializeEx (IfIndex %lu, %lu resources)\n",
            InitParameters->IfIndex,
            InitParameters->AllocatedResources ? InitParameters->AllocatedResources->Count : 0));

    Adapter = NdisAllocateMemoryWithTagPriority(MiniportAdapterHandle, sizeof(*Adapter),
                                                E1000N6_TAG, NormalPoolPriority);
    if (!Adapter)
        return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(Adapter, sizeof(*Adapter));
    Adapter->Hw.AdapterHandle = MiniportAdapterHandle;
    Adapter->MiniportHandle = MiniportAdapterHandle;
    Adapter->Paused = TRUE;
    KeInitializeSpinLock(&Adapter->TxLock);
    KeInitializeSpinLock(&Adapter->RxLock);

    RtlZeroMemory(&Registration, sizeof(Registration));
    Registration.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES;
    Registration.Header.Revision = NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    Registration.Header.Size = NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    Registration.MiniportAdapterContext = Adapter;
    Registration.AttributeFlags = NDIS_MINIPORT_ATTRIBUTES_HARDWARE_DEVICE |
                                  NDIS_MINIPORT_ATTRIBUTES_BUS_MASTER;
    Registration.CheckForHangTimeInSeconds = 0;
    Registration.InterfaceType = NdisInterfacePci;
    Status = NdisMSetMiniportAttributes(MiniportAdapterHandle,
                                        (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&Registration);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Fail;

    /* PCI header through NdisMGetBusData */
    if (NdisMGetBusData(MiniportAdapterHandle, PCI_WHICHSPACE_CONFIG, 0, &PciConfig,
                        PCI_COMMON_HDR_LENGTH) != PCI_COMMON_HDR_LENGTH)
    {
        Status = NDIS_STATUS_ADAPTER_NOT_FOUND;
        goto Fail;
    }
    Adapter->Hw.VendorID = PciConfig.VendorID;
    Adapter->Hw.DeviceID = PciConfig.DeviceID;
    Adapter->Hw.SubsystemID = PciConfig.u.type0.SubSystemID;
    Adapter->Hw.SubsystemVendorID = PciConfig.u.type0.SubVendorID;
    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: PCI %04x:%04x\n", PciConfig.VendorID, PciConfig.DeviceID));

    if (!NICRecognizeHardware(&Adapter->Hw))
    {
        Status = NDIS_STATUS_ADAPTER_NOT_FOUND;
        goto Fail;
    }

    if (!InitParameters->AllocatedResources)
    {
        Status = NDIS_STATUS_RESOURCES;
        goto Fail;
    }
    Status = NICInitializeAdapterResources(&Adapter->Hw, InitParameters->AllocatedResources);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Fail;

    RtlZeroMemory(&Dma, sizeof(Dma));
    Dma.Header.Type = NDIS_OBJECT_TYPE_SG_DMA_DESCRIPTION;
    Dma.Header.Revision = NDIS_SG_DMA_DESCRIPTION_REVISION_1;
    Dma.Header.Size = NDIS_SIZEOF_SG_DMA_DESCRIPTION_REVISION_1;
    Dma.Flags = 0;
    Dma.MaximumPhysicalMapping = MAXIMUM_FRAME_SIZE;
    Dma.ProcessSGListHandler = E1000N6ProcessSGList;
    Status = NdisMRegisterScatterGatherDma(MiniportAdapterHandle, &Dma, &Adapter->DmaHandle);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Fail;
    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: SG DMA registered, list size %lu\n", Dma.ScatterGatherListSize));

    Status = NICAllocateIoResources(&Adapter->Hw);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Fail;

    Status = NICPowerOn(&Adapter->Hw);
    if (Status == NDIS_STATUS_SUCCESS)
        Status = NICSoftReset(&Adapter->Hw);
    if (Status == NDIS_STATUS_SUCCESS)
        Status = NICGetPermanentMacAddress(&Adapter->Hw, Adapter->Hw.PermanentMacAddress);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Fail;

    RtlCopyMemory(Adapter->Hw.MulticastList[0].MacAddress, Adapter->Hw.PermanentMacAddress,
                  IEEE_802_ADDR_LENGTH);
    NICUpdateMulticastList(&Adapter->Hw);
    NICUpdateLinkStatus(&Adapter->Hw);

    /* One receive NBL per descriptor, over that descriptor's buffer */
    RtlZeroMemory(&Pool, sizeof(Pool));
    Pool.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    Pool.Header.Revision = NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    Pool.Header.Size = NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    Pool.ProtocolId = NDIS_PROTOCOL_ID_DEFAULT;
    Pool.fAllocateNetBuffer = TRUE;
    Pool.PoolTag = E1000N6_TAG;
    Adapter->RxNblPool = NdisAllocateNetBufferListPool(MiniportAdapterHandle, &Pool);
    if (!Adapter->RxNblPool)
    {
        Status = NDIS_STATUS_RESOURCES;
        goto Fail;
    }
    for (i = 0; i < NUM_RECEIVE_DESCRIPTORS; i++)
    {
        Adapter->RxMdl[i] = NdisAllocateMdl(MiniportAdapterHandle,
                                            Adapter->Hw.ReceiveBuffer + i * Adapter->Hw.ReceiveBufferEntrySize,
                                            Adapter->Hw.ReceiveBufferEntrySize);
        if (!Adapter->RxMdl[i])
        {
            Status = NDIS_STATUS_RESOURCES;
            goto Fail;
        }
        Adapter->RxNbl[i] = NdisAllocateNetBufferAndNetBufferList(Adapter->RxNblPool, 0, 0,
                                                                  Adapter->RxMdl[i], 0, 0);
        if (!Adapter->RxNbl[i])
        {
            Status = NDIS_STATUS_RESOURCES;
            goto Fail;
        }
        NBL_COUNT(Adapter->RxNbl[i]) = (PVOID)(ULONG_PTR)i;
    }

    RtlZeroMemory(&General, sizeof(General));
    General.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES;
    General.Header.Revision = NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_1;
    General.Header.Size = NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_1;
    General.MediaType = NdisMedium802_3;
    General.PhysicalMediumType = NdisPhysicalMedium802_3;
    General.MtuSize = 1500;   /* MAXIMUM_FRAME_SIZE (1522) counts header, VLAN tag and FCS */
    General.MaxXmitLinkSpeed = General.MaxRcvLinkSpeed = 1000000000ULL;
    General.XmitLinkSpeed = General.RcvLinkSpeed = (ULONG64)Adapter->Hw.LinkSpeedMbps * 1000000;
    General.MediaConnectState = (Adapter->Hw.MediaState == NdisMediaStateConnected) ?
                                MediaConnectStateConnected : MediaConnectStateDisconnected;
    General.MediaDuplexState = MediaDuplexStateFull;
    General.LookaheadSize = MAXIMUM_FRAME_SIZE - sizeof(ETH_HEADER);
    General.MacOptions = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND |
                         NDIS_MAC_OPTION_NO_LOOPBACK;
    General.SupportedPacketFilters = NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_MULTICAST |
                                     NDIS_PACKET_TYPE_ALL_MULTICAST | NDIS_PACKET_TYPE_BROADCAST |
                                     NDIS_PACKET_TYPE_PROMISCUOUS;
    General.MaxMulticastListSize = MAXIMUM_MULTICAST_ADDRESSES;
    General.MacAddressLength = IEEE_802_ADDR_LENGTH;
    RtlCopyMemory(General.PermanentMacAddress, Adapter->Hw.PermanentMacAddress, IEEE_802_ADDR_LENGTH);
    RtlCopyMemory(General.CurrentMacAddress, Adapter->Hw.PermanentMacAddress, IEEE_802_ADDR_LENGTH);
    General.AccessType = NET_IF_ACCESS_BROADCAST;
    General.DirectionType = NET_IF_DIRECTION_SENDRECEIVE;
    General.ConnectionType = NET_IF_CONNECTION_DEDICATED;
    General.IfType = IF_TYPE_ETHERNET_CSMACD;
    General.IfConnectorPresent = TRUE;
    General.SupportedStatistics = NDIS_STATISTICS_XMIT_OK_SUPPORTED | NDIS_STATISTICS_RCV_OK_SUPPORTED;
    General.SupportedPauseFunctions = NdisPauseFunctionsUnsupported;
    General.SupportedOidList = E1000N6SupportedOids;
    General.SupportedOidListLength = sizeof(E1000N6SupportedOids);
    Status = NdisMSetMiniportAttributes(MiniportAdapterHandle,
                                        (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&General);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Fail;

    RtlZeroMemory(&Interrupt, sizeof(Interrupt));
    Interrupt.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_INTERRUPT;
    Interrupt.Header.Revision = NDIS_MINIPORT_INTERRUPT_REVISION_1;
    Interrupt.Header.Size = NDIS_SIZEOF_MINIPORT_INTERRUPT_CHARACTERISTICS_REVISION_1;
    Interrupt.InterruptHandler = E1000N6Isr;
    Interrupt.InterruptDpcHandler = E1000N6InterruptDpc;
    Status = NdisMRegisterInterruptEx(MiniportAdapterHandle, Adapter, &Interrupt,
                                      &Adapter->InterruptHandle);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Fail;
    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: interrupt registered (type %d)\n", Interrupt.InterruptType));

    Adapter->TxFree = NUM_TRANSMIT_DESCRIPTORS - 1;
    Adapter->RxNext = 0;
    Adapter->RxTail = NUM_RECEIVE_DESCRIPTORS - 1;

    Adapter->Hw.InterruptMask = DEFAULT_INTERRUPT_MASK;
    NICApplyInterruptMask(&Adapter->Hw);
    Status = NICEnableTxRx(&Adapter->Hw);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Fail;

    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: initialized, MAC %02x:%02x:%02x:%02x:%02x:%02x, link %s\n",
            General.CurrentMacAddress[0], General.CurrentMacAddress[1], General.CurrentMacAddress[2],
            General.CurrentMacAddress[3], General.CurrentMacAddress[4], General.CurrentMacAddress[5],
            Adapter->Hw.MediaState == NdisMediaStateConnected ? "up" : "down"));
    return NDIS_STATUS_SUCCESS;

Fail:
    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: MiniportInitializeEx failed 0x%lx\n", Status));
    E1000N6Free(Adapter);
    return Status;
}

static
VOID
NTAPI
E1000N6Unload(
    IN PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);

    NdisMDeregisterMiniportDriver(DriverHandle);
}

NTSTATUS
NTAPI
DriverEntry(
    IN PDRIVER_OBJECT DriverObject,
    IN PUNICODE_STRING RegistryPath)
{
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS Chars;
    NDIS_STATUS Status;

    RtlZeroMemory(&Chars, sizeof(Chars));
    Chars.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS;
    Chars.Header.Revision = NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1;
    Chars.Header.Size = NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1;
    Chars.MajorNdisVersion = 6;
    Chars.MinorNdisVersion = 0;
    Chars.MajorDriverVersion = 1;
    Chars.MinorDriverVersion = 0;
    Chars.InitializeHandlerEx = E1000N6Initialize;
    Chars.HaltHandlerEx = E1000N6Halt;
    Chars.UnloadHandler = E1000N6Unload;
    Chars.PauseHandler = E1000N6Pause;
    Chars.RestartHandler = E1000N6Restart;
    Chars.OidRequestHandler = E1000N6OidRequest;
    Chars.SendNetBufferListsHandler = E1000N6SendNetBufferLists;
    Chars.ReturnNetBufferListsHandler = E1000N6ReturnNetBufferLists;
    Chars.CancelSendHandler = E1000N6CancelSend;
    Chars.ResetHandlerEx = E1000N6Reset;
    Chars.DevicePnPEventNotifyHandler = E1000N6DevicePnPEvent;
    Chars.ShutdownHandlerEx = E1000N6Shutdown;
    Chars.CancelOidRequestHandler = E1000N6CancelOidRequest;

    Status = NdisMRegisterMiniportDriver(DriverObject, RegistryPath, NULL, &Chars, &DriverHandle);
    NDIS_DbgPrint(MIN_TRACE, ("e1000n6: NdisMRegisterMiniportDriver 0x%lx\n", Status));
    return (Status == NDIS_STATUS_SUCCESS) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}
