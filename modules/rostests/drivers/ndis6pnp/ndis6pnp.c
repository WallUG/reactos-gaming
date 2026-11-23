#include <ndis.h>
#include <debug.h>
#include "ndis6pnp_ioctl.h"

#define NDIS6PNP_TAG '6PnN'

typedef struct _NDIS6PNP_ADAPTER
{
    NDIS_HANDLE MiniportHandle;
    NDIS_HANDLE TimerHandle;
} NDIS6PNP_ADAPTER, *PNDIS6PNP_ADAPTER;

static NDIS_HANDLE g_DriverHandle = NULL;
static NDIS_HANDLE g_ControlHandle = NULL;
static PDEVICE_OBJECT g_ControlDevice = NULL;
static PDEVICE_OBJECT g_ActiveFdo = NULL;
static NDIS6PNP_STATS g_Stats;
static UNICODE_STRING g_ControlSymLink = RTL_CONSTANT_STRING(NDIS6PNP_SYMLINK_NAME);

static const UCHAR g_MacAddress[6] = { 0x02, 0x00, 0x6E, 0x06, 0x00, 0x01 };

static NDIS_OID g_SupportedOids[] =
{
    OID_GEN_SUPPORTED_LIST,
    OID_GEN_HARDWARE_STATUS,
    OID_GEN_MEDIA_SUPPORTED,
    OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD,
    OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_LINK_SPEED,
    OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_CURRENT_LOOKAHEAD,
    OID_GEN_DRIVER_VERSION,
    OID_GEN_MAXIMUM_TOTAL_SIZE,
    OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS,
    OID_802_3_PERMANENT_ADDRESS,
    OID_802_3_CURRENT_ADDRESS,
    OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE,
};

static
VOID
NTAPI
Ndis6PnpTimerCallback(
    IN PVOID SystemSpecific1,
    IN PVOID FunctionContext,
    IN PVOID SystemSpecific2,
    IN PVOID SystemSpecific3)
{
    UNREFERENCED_PARAMETER(SystemSpecific1);
    UNREFERENCED_PARAMETER(FunctionContext);
    UNREFERENCED_PARAMETER(SystemSpecific2);
    UNREFERENCED_PARAMETER(SystemSpecific3);
}

static
NDIS_STATUS
NTAPI
Ndis6PnpAddDevice(
    IN NDIS_HANDLE NdisMiniportHandle,
    IN NDIS_HANDLE MiniportDriverContext)
{
    NDIS_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES Attrs;

    UNREFERENCED_PARAMETER(MiniportDriverContext);

    RtlZeroMemory(&Attrs, sizeof(Attrs));
    Attrs.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES;
    Attrs.Header.Revision = NDIS_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES_REVISION_1;
    Attrs.Header.Size = NDIS_SIZEOF_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES_REVISION_1;
    Attrs.MiniportAddDeviceContext = NdisMiniportHandle;

    InterlockedIncrement(&g_Stats.AddDeviceCount);
    return NdisMSetMiniportAttributes(NdisMiniportHandle,
                                      (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&Attrs);
}

static
VOID
NTAPI
Ndis6PnpRemoveDevice(
    IN NDIS_HANDLE MiniportAddDeviceContext)
{
    UNREFERENCED_PARAMETER(MiniportAddDeviceContext);
    InterlockedIncrement(&g_Stats.RemoveDeviceCount);
}

static
NDIS_STATUS
NTAPI
Ndis6PnpFilterResourceRequirements(
    IN NDIS_HANDLE MiniportAddDeviceContext,
    IN PIRP Irp)
{
    UNREFERENCED_PARAMETER(MiniportAddDeviceContext);
    UNREFERENCED_PARAMETER(Irp);
    InterlockedIncrement(&g_Stats.FilterResourcesCount);
    return NDIS_STATUS_SUCCESS;
}

static
NDIS_STATUS
NTAPI
Ndis6PnpSetOptions(
    IN NDIS_HANDLE NdisDriverHandle,
    IN NDIS_HANDLE DriverContext)
{
    NDIS_MINIPORT_PNP_CHARACTERISTICS PnpChars;

    UNREFERENCED_PARAMETER(DriverContext);

    RtlZeroMemory(&PnpChars, sizeof(PnpChars));
    PnpChars.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_PNP_CHARACTERISTICS;
    PnpChars.Header.Revision = NDIS_MINIPORT_PNP_CHARACTERISTICS_REVISION_1;
    PnpChars.Header.Size = NDIS_SIZEOF_MINIPORT_PNP_CHARACTERISTICS_REVISION_1;
    PnpChars.MiniportAddDeviceHandler = Ndis6PnpAddDevice;
    PnpChars.MiniportRemoveDeviceHandler = Ndis6PnpRemoveDevice;
    PnpChars.MiniportFilterResourceRequirementsHandler = Ndis6PnpFilterResourceRequirements;

    return NdisSetOptionalHandlers(NdisDriverHandle,
                                   (PNDIS_DRIVER_OPTIONAL_HANDLERS)&PnpChars);
}

static
NDIS_STATUS
NTAPI
Ndis6PnpInitialize(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN NDIS_HANDLE MiniportDriverContext,
    IN PNDIS_MINIPORT_INIT_PARAMETERS InitParameters)
{
    PNDIS6PNP_ADAPTER Adapter;
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES Reg;
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES Gen;
    NDIS_TIMER_CHARACTERISTICS TimerChars;
    LARGE_INTEGER DueTime;
    PDEVICE_OBJECT Fdo = NULL;
    NDIS_STATUS Status;

    UNREFERENCED_PARAMETER(MiniportDriverContext);
    UNREFERENCED_PARAMETER(InitParameters);

    Adapter = NdisAllocateMemoryWithTagPriority(MiniportAdapterHandle, sizeof(*Adapter),
                                                NDIS6PNP_TAG, NormalPoolPriority);
    if (!Adapter)
        return NDIS_STATUS_RESOURCES;

    RtlZeroMemory(Adapter, sizeof(*Adapter));
    Adapter->MiniportHandle = MiniportAdapterHandle;

    RtlZeroMemory(&Reg, sizeof(Reg));
    Reg.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES;
    Reg.Header.Revision = NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    Reg.Header.Size = NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    Reg.MiniportAdapterContext = Adapter;
    Reg.AttributeFlags = NDIS_MINIPORT_ATTRIBUTES_SURPRISE_REMOVE_OK;
    Reg.CheckForHangTimeInSeconds = 0;
    Reg.InterfaceType = NdisInterfaceInternal;

    Status = NdisMSetMiniportAttributes(MiniportAdapterHandle,
                                        (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&Reg);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NdisFreeMemory(Adapter, sizeof(*Adapter), 0);
        return Status;
    }

    RtlZeroMemory(&Gen, sizeof(Gen));
    Gen.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES;
    Gen.Header.Revision = NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_1;
    Gen.Header.Size = NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_1;
    Gen.MediaType = NdisMedium802_3;
    Gen.PhysicalMediumType = NdisPhysicalMedium802_3;
    Gen.MtuSize = 1500;
    Gen.MaxXmitLinkSpeed = 1000000000ULL;
    Gen.MaxRcvLinkSpeed = 1000000000ULL;
    Gen.XmitLinkSpeed = 1000000000ULL;
    Gen.RcvLinkSpeed = 1000000000ULL;
    Gen.MediaConnectState = MediaConnectStateConnected;
    Gen.MediaDuplexState = MediaDuplexStateFull;
    Gen.LookaheadSize = 1500;
    Gen.MacOptions = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA |
                     NDIS_MAC_OPTION_TRANSFERS_NOT_PEND |
                     NDIS_MAC_OPTION_NO_LOOPBACK;
    Gen.SupportedPacketFilters = NDIS_PACKET_TYPE_DIRECTED |
                                 NDIS_PACKET_TYPE_MULTICAST |
                                 NDIS_PACKET_TYPE_BROADCAST;
    Gen.MaxMulticastListSize = 32;
    Gen.MacAddressLength = 6;
    RtlCopyMemory(Gen.PermanentMacAddress, g_MacAddress, 6);
    RtlCopyMemory(Gen.CurrentMacAddress, g_MacAddress, 6);
    Gen.AccessType = NET_IF_ACCESS_BROADCAST;
    Gen.DirectionType = NET_IF_DIRECTION_SENDRECEIVE;
    Gen.ConnectionType = NET_IF_CONNECTION_DEDICATED;
    Gen.IfType = IF_TYPE_ETHERNET_CSMACD;
    Gen.IfConnectorPresent = TRUE;
    Gen.SupportedPauseFunctions = NdisPauseFunctionsUnsupported;
    Gen.SupportedOidList = g_SupportedOids;
    Gen.SupportedOidListLength = sizeof(g_SupportedOids);

    Status = NdisMSetMiniportAttributes(MiniportAdapterHandle,
                                        (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&Gen);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NdisFreeMemory(Adapter, sizeof(*Adapter), 0);
        return Status;
    }

    RtlZeroMemory(&TimerChars, sizeof(TimerChars));
    TimerChars.Header.Type = NDIS_OBJECT_TYPE_TIMER_CHARACTERISTICS;
    TimerChars.Header.Revision = NDIS_TIMER_CHARACTERISTICS_REVISION_1;
    TimerChars.Header.Size = NDIS_SIZEOF_TIMER_CHARACTERISTICS_REVISION_1;
    TimerChars.AllocationTag = NDIS6PNP_TAG;
    TimerChars.TimerFunction = Ndis6PnpTimerCallback;
    TimerChars.FunctionContext = Adapter;

    Status = NdisAllocateTimerObject(MiniportAdapterHandle, &TimerChars, &Adapter->TimerHandle);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NdisFreeMemory(Adapter, sizeof(*Adapter), 0);
        return Status;
    }

    DueTime.QuadPart = -600000000LL;
    NdisSetTimerObject(Adapter->TimerHandle, DueTime, 0, Adapter);
    InterlockedIncrement(&g_Stats.TimerAllocated);

    NdisMGetDeviceProperty(MiniportAdapterHandle, NULL, &Fdo, NULL, NULL, NULL);
    g_ActiveFdo = Fdo;

    InterlockedIncrement(&g_Stats.InitializeCount);
    InterlockedExchange(&g_Stats.AdapterActive, 1);

    return NDIS_STATUS_SUCCESS;
}

static
NDIS_STATUS
NTAPI
Ndis6PnpPause(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNDIS_MINIPORT_PAUSE_PARAMETERS PauseParameters)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);

    InterlockedIncrement(&g_Stats.PauseCount);
    InterlockedExchange(&g_Stats.LastPauseReason, (LONG)PauseParameters->PauseReason);
    return NDIS_STATUS_SUCCESS;
}

static
NDIS_STATUS
NTAPI
Ndis6PnpRestart(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNDIS_MINIPORT_RESTART_PARAMETERS RestartParameters)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(RestartParameters);

    InterlockedIncrement(&g_Stats.RestartCount);
    return NDIS_STATUS_SUCCESS;
}

static
VOID
NTAPI
Ndis6PnpHalt(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN NDIS_HALT_ACTION HaltAction)
{
    PNDIS6PNP_ADAPTER Adapter = MiniportAdapterContext;

    g_ActiveFdo = NULL;
    InterlockedExchange(&g_Stats.AdapterActive, 0);

    if (Adapter->TimerHandle)
    {
        NdisCancelTimerObject(Adapter->TimerHandle);
        NdisFreeTimerObject(Adapter->TimerHandle);
        Adapter->TimerHandle = NULL;
        InterlockedIncrement(&g_Stats.TimerFreed);
    }

    InterlockedIncrement(&g_Stats.HaltCount);
    InterlockedExchange(&g_Stats.LastHaltAction, (LONG)HaltAction);

    NdisFreeMemory(Adapter, sizeof(*Adapter), 0);
}

static
VOID
NTAPI
Ndis6PnpDevicePnPEvent(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNET_DEVICE_PNP_EVENT NetDevicePnPEvent)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);

    switch (NetDevicePnPEvent->DevicePnPEvent)
    {
        case NdisDevicePnPEventQueryRemoved:
            InterlockedIncrement(&g_Stats.PnPEventQueryRemovedCount);
            break;
        case NdisDevicePnPEventRemoved:
            InterlockedIncrement(&g_Stats.PnPEventRemovedCount);
            break;
        case NdisDevicePnPEventSurpriseRemoved:
            InterlockedIncrement(&g_Stats.PnPEventSurpriseRemovedCount);
            break;
        case NdisDevicePnPEventQueryStopped:
            InterlockedIncrement(&g_Stats.PnPEventQueryStoppedCount);
            break;
        case NdisDevicePnPEventStopped:
            InterlockedIncrement(&g_Stats.PnPEventStoppedCount);
            break;
        default:
            break;
    }
}

static
VOID
NTAPI
Ndis6PnpShutdown(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN NDIS_SHUTDOWN_ACTION ShutdownAction)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(ShutdownAction);
}

static
NDIS_STATUS
NTAPI
Ndis6PnpOidRequest(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNDIS_OID_REQUEST OidRequest)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);

    if (OidRequest->RequestType == NdisRequestSetInformation)
    {
        OidRequest->DATA.SET_INFORMATION.BytesRead =
            OidRequest->DATA.SET_INFORMATION.InformationBufferLength;
        return NDIS_STATUS_SUCCESS;
    }

    if (OidRequest->RequestType == NdisRequestQueryInformation ||
        OidRequest->RequestType == NdisRequestQueryStatistics)
    {
        if (OidRequest->DATA.QUERY_INFORMATION.InformationBufferLength >= sizeof(ULONG))
        {
            *(PULONG)OidRequest->DATA.QUERY_INFORMATION.InformationBuffer = 0;
            OidRequest->DATA.QUERY_INFORMATION.BytesWritten = sizeof(ULONG);
            return NDIS_STATUS_SUCCESS;
        }
        OidRequest->DATA.QUERY_INFORMATION.BytesNeeded = sizeof(ULONG);
        return NDIS_STATUS_BUFFER_TOO_SHORT;
    }

    return NDIS_STATUS_NOT_SUPPORTED;
}

static
VOID
NTAPI
Ndis6PnpCancelOidRequest(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PVOID RequestId)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(RequestId);
}

static
VOID
NTAPI
Ndis6PnpSendNetBufferLists(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNET_BUFFER_LIST NetBufferList,
    IN NDIS_PORT_NUMBER PortNumber,
    IN ULONG SendFlags)
{
    PNDIS6PNP_ADAPTER Adapter = MiniportAdapterContext;
    PNET_BUFFER_LIST Nbl;

    UNREFERENCED_PARAMETER(PortNumber);

    for (Nbl = NetBufferList; Nbl; Nbl = Nbl->Next)
        NET_BUFFER_LIST_STATUS(Nbl) = NDIS_STATUS_SUCCESS;

    NdisMSendNetBufferListsComplete(
        Adapter->MiniportHandle,
        NetBufferList,
        (SendFlags & NDIS_SEND_FLAGS_DISPATCH_LEVEL) ? NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL : 0);
}

static
VOID
NTAPI
Ndis6PnpReturnNetBufferLists(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PNET_BUFFER_LIST NetBufferLists,
    IN ULONG ReturnFlags)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(NetBufferLists);
    UNREFERENCED_PARAMETER(ReturnFlags);
}

static
VOID
NTAPI
Ndis6PnpCancelSend(
    IN NDIS_HANDLE MiniportAdapterContext,
    IN PVOID CancelId)
{
    UNREFERENCED_PARAMETER(MiniportAdapterContext);
    UNREFERENCED_PARAMETER(CancelId);
}

static
NTSTATUS
NTAPI
Ndis6PnpSyncIrpCompletion(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);

    KeSetEvent((PKEVENT)Context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static
NTSTATUS
Ndis6PnpSendDirectPnpIrp(
    IN PDEVICE_OBJECT TargetFdo,
    IN UCHAR MinorFunction,
    IN PIO_STACK_LOCATION Params OPTIONAL,
    OUT PULONG_PTR Information OPTIONAL)
{
    PIRP Irp;
    PIO_STACK_LOCATION NextSp;
    KEVENT Event;
    NTSTATUS Status;

    if (Information)
        *Information = 0;

    Irp = IoAllocateIrp(TargetFdo->StackSize + 1, FALSE);
    if (!Irp)
        return STATUS_INSUFFICIENT_RESOURCES;

    Irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    Irp->IoStatus.Information = 0;

    NextSp = IoGetNextIrpStackLocation(Irp);
    RtlZeroMemory(NextSp, sizeof(*NextSp));
    NextSp->MajorFunction = IRP_MJ_PNP;
    NextSp->MinorFunction = MinorFunction;
    if (Params)
        RtlCopyMemory(&NextSp->Parameters, &Params->Parameters, sizeof(NextSp->Parameters));

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    IoSetCompletionRoutine(Irp, Ndis6PnpSyncIrpCompletion, &Event, TRUE, TRUE, TRUE);

    Status = IoCallDriver(TargetFdo, Irp);
    if (Status == STATUS_PENDING)
    {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = Irp->IoStatus.Status;
    }

    if (Information)
        *Information = Irp->IoStatus.Information;

    IoFreeIrp(Irp);
    return Status;
}

static
NTSTATUS
NTAPI
Ndis6PnpControlCreateClose(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);

    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static
NTSTATUS
NTAPI
Ndis6PnpControlIoctl(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG Code = Stack->Parameters.DeviceIoControl.IoControlCode;
    ULONG OutLen = Stack->Parameters.DeviceIoControl.OutputBufferLength;
    NTSTATUS Status = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR Info = 0;

    UNREFERENCED_PARAMETER(DeviceObject);

    if (Code == IOCTL_NDIS6PNP_GET_STATS)
    {
        if (OutLen < sizeof(NDIS6PNP_STATS))
        {
            Status = STATUS_BUFFER_TOO_SMALL;
        }
        else
        {
            RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer, &g_Stats, sizeof(g_Stats));
            Status = STATUS_SUCCESS;
            Info = sizeof(g_Stats);
        }
    }
    else if (Code == IOCTL_NDIS6PNP_TEST_DIRECT_IRPS)
    {
        if (OutLen < sizeof(NDIS6PNP_DIRECT_RESULT))
        {
            Status = STATUS_BUFFER_TOO_SMALL;
        }
        else if (!g_ActiveFdo)
        {
            Status = STATUS_DEVICE_NOT_READY;
        }
        else
        {
            PNDIS6PNP_DIRECT_RESULT Out = Irp->AssociatedIrp.SystemBuffer;
            IO_STACK_LOCATION Params;
            DEVICE_CAPABILITIES Caps;
            INTERFACE DummyIface;
            GUID DummyGuid = { 0x11223344, 0x5566, 0x7788, { 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01 } };
            ULONG_PTR RelInfo = 0;
            LONG PauseBefore, QrEventBefore, RestartBefore;

            RtlZeroMemory(Out, sizeof(*Out));

            RtlZeroMemory(&Caps, sizeof(Caps));
            Caps.Size = sizeof(Caps);
            Caps.Version = 1;
            Caps.Address = (ULONG)-1;
            Caps.UINumber = (ULONG)-1;
            RtlZeroMemory(&Params, sizeof(Params));
            Params.Parameters.DeviceCapabilities.Capabilities = &Caps;
            Out->QueryCapabilitiesStatus = Ndis6PnpSendDirectPnpIrp(
                g_ActiveFdo, IRP_MN_QUERY_CAPABILITIES, &Params, NULL);
            Out->SurpriseRemovalOk = Caps.SurpriseRemovalOK ? 1 : 0;

            RtlZeroMemory(&DummyIface, sizeof(DummyIface));
            RtlZeroMemory(&Params, sizeof(Params));
            Params.Parameters.QueryInterface.InterfaceType = &DummyGuid;
            Params.Parameters.QueryInterface.Size = sizeof(DummyIface);
            Params.Parameters.QueryInterface.Version = 1;
            Params.Parameters.QueryInterface.Interface = &DummyIface;
            Out->QueryInterfaceStatus = Ndis6PnpSendDirectPnpIrp(
                g_ActiveFdo, IRP_MN_QUERY_INTERFACE, &Params, NULL);

            RtlZeroMemory(&Params, sizeof(Params));
            Params.Parameters.QueryDeviceRelations.Type = TargetDeviceRelation;
            Out->QueryDeviceRelationsStatus = Ndis6PnpSendDirectPnpIrp(
                g_ActiveFdo, IRP_MN_QUERY_DEVICE_RELATIONS, &Params, &RelInfo);
            if (NT_SUCCESS(Out->QueryDeviceRelationsStatus) && RelInfo != 0)
            {
                PDEVICE_RELATIONS Rel = (PDEVICE_RELATIONS)RelInfo;
                ULONG i;
                for (i = 0; i < Rel->Count; i++)
                {
                    if (Rel->Objects[i])
                        ObDereferenceObject(Rel->Objects[i]);
                }
                ExFreePool(Rel);
            }

            PauseBefore = g_Stats.PauseCount;
            QrEventBefore = g_Stats.PnPEventQueryRemovedCount;
            RestartBefore = g_Stats.RestartCount;

            Out->QueryRemoveStatus = Ndis6PnpSendDirectPnpIrp(
                g_ActiveFdo, IRP_MN_QUERY_REMOVE_DEVICE, NULL, NULL);
            Out->PauseDelta = g_Stats.PauseCount - PauseBefore;
            Out->QueryRemovedEventDelta = g_Stats.PnPEventQueryRemovedCount - QrEventBefore;
            Out->PauseReasonAfterQueryRemove = g_Stats.LastPauseReason;

            Out->CancelRemoveStatus = Ndis6PnpSendDirectPnpIrp(
                g_ActiveFdo, IRP_MN_CANCEL_REMOVE_DEVICE, NULL, NULL);
            Out->RestartDelta = g_Stats.RestartCount - RestartBefore;

            Status = STATUS_SUCCESS;
            Info = sizeof(*Out);
        }
    }

    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static
VOID
NTAPI
Ndis6PnpUnload(
    IN PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);

    if (g_ControlHandle)
    {
        NdisMDeregisterDevice(g_ControlHandle);
        g_ControlHandle = NULL;
        g_ControlDevice = NULL;
    }

    if (g_DriverHandle)
    {
        NdisMDeregisterMiniportDriver(g_DriverHandle);
        g_DriverHandle = NULL;
    }
}

NTSTATUS
NTAPI
DriverEntry(
    IN PDRIVER_OBJECT DriverObject,
    IN PUNICODE_STRING RegistryPath)
{
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS Chars;
    PDRIVER_DISPATCH MajorFunctions[IRP_MJ_MAXIMUM_FUNCTION + 1];
    UNICODE_STRING DevName = RTL_CONSTANT_STRING(NDIS6PNP_DEVICE_NAME);
    NDIS_STATUS Status;

    RtlZeroMemory(&g_Stats, sizeof(g_Stats));

    RtlZeroMemory(&Chars, sizeof(Chars));
    Chars.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS;
    Chars.Header.Revision = NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1;
    Chars.Header.Size = NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1;
    Chars.MajorNdisVersion = 6;
    Chars.MinorNdisVersion = 0;
    Chars.MajorDriverVersion = 1;
    Chars.MinorDriverVersion = 0;
    Chars.SetOptionsHandler = Ndis6PnpSetOptions;
    Chars.InitializeHandlerEx = Ndis6PnpInitialize;
    Chars.HaltHandlerEx = Ndis6PnpHalt;
    Chars.UnloadHandler = Ndis6PnpUnload;
    Chars.PauseHandler = Ndis6PnpPause;
    Chars.RestartHandler = Ndis6PnpRestart;
    Chars.OidRequestHandler = Ndis6PnpOidRequest;
    Chars.SendNetBufferListsHandler = Ndis6PnpSendNetBufferLists;
    Chars.ReturnNetBufferListsHandler = Ndis6PnpReturnNetBufferLists;
    Chars.CancelSendHandler = Ndis6PnpCancelSend;
    Chars.DevicePnPEventNotifyHandler = Ndis6PnpDevicePnPEvent;
    Chars.ShutdownHandlerEx = Ndis6PnpShutdown;
    Chars.CancelOidRequestHandler = Ndis6PnpCancelOidRequest;

    Status = NdisMRegisterMiniportDriver(DriverObject, RegistryPath, NULL, &Chars, &g_DriverHandle);
    if (Status != NDIS_STATUS_SUCCESS)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(MajorFunctions, sizeof(MajorFunctions));
    MajorFunctions[IRP_MJ_CREATE] = Ndis6PnpControlCreateClose;
    MajorFunctions[IRP_MJ_CLOSE] = Ndis6PnpControlCreateClose;
    MajorFunctions[IRP_MJ_CLEANUP] = Ndis6PnpControlCreateClose;
    MajorFunctions[IRP_MJ_DEVICE_CONTROL] = Ndis6PnpControlIoctl;

    Status = NdisMRegisterDevice(g_DriverHandle,
                                 &DevName,
                                 &g_ControlSymLink,
                                 MajorFunctions,
                                 &g_ControlDevice,
                                 &g_ControlHandle);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NdisMDeregisterMiniportDriver(g_DriverHandle);
        g_DriverHandle = NULL;
        return STATUS_UNSUCCESSFUL;
    }

    g_ControlDevice->Flags &= ~DO_DEVICE_INITIALIZING;

    return STATUS_SUCCESS;
}
