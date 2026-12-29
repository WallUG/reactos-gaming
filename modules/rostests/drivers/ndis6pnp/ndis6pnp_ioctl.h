#pragma once

#define NDIS6PNP_DEVICE_NAME    L"\\Device\\Nt6Ndis6PnpCtl"
#define NDIS6PNP_SYMLINK_NAME   L"\\DosDevices\\Nt6Ndis6PnpCtl"
#define NDIS6PNP_WIN32_NAME     L"\\\\.\\Nt6Ndis6PnpCtl"

#define IOCTL_NDIS6PNP_GET_STATS \
    CTL_CODE(FILE_DEVICE_NETWORK, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define IOCTL_NDIS6PNP_TEST_DIRECT_IRPS \
    CTL_CODE(FILE_DEVICE_NETWORK, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _NDIS6PNP_STATS
{
    LONG AddDeviceCount;
    LONG RemoveDeviceCount;
    LONG FilterResourcesCount;
    LONG InitializeCount;
    LONG RestartCount;
    LONG PauseCount;
    LONG LastPauseReason;
    LONG HaltCount;
    LONG LastHaltAction;
    LONG PnPEventQueryRemovedCount;
    LONG PnPEventRemovedCount;
    LONG PnPEventSurpriseRemovedCount;
    LONG PnPEventQueryStoppedCount;
    LONG PnPEventStoppedCount;
    LONG TimerAllocated;
    LONG TimerFreed;
    LONG AdapterActive;
} NDIS6PNP_STATS, *PNDIS6PNP_STATS;

typedef struct _NDIS6PNP_DIRECT_RESULT
{
    LONG QueryCapabilitiesStatus;
    LONG SurpriseRemovalOk;
    LONG QueryInterfaceStatus;
    LONG QueryDeviceRelationsStatus;
    LONG QueryRemoveStatus;
    LONG CancelRemoveStatus;
    LONG PauseDelta;
    LONG QueryRemovedEventDelta;
    LONG RestartDelta;
    LONG PauseReasonAfterQueryRemove;
} NDIS6PNP_DIRECT_RESULT, *PNDIS6PNP_DIRECT_RESULT;
