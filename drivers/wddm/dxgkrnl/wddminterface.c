/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The win32k<->dxgkrnl interface (CORE-20027)
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include "dxgkrnl.h"
#include <reactos/rddm/rxgkinterface.h>
#include <reactos/rddm/rddm_private.h>
#define NDEBUG
#include <debug.h>

/*
 * win32k asks dxgkrnl for this table with IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE
 * and then calls it for every GdiDdDDI* syscall. The functions here are the
 * provider of those syscalls: with a display-only miniport most of them have
 * nothing to do, but they still answer with a coherent status instead of
 * letting win32k say "I don't know".
 *
 * The calling convention of the table is cdecl (the typedefs in
 * rxgkinterface.h have no NTAPI), unlike the miniport DDI, which is stdcall.
 */

#define DXGKRNL_ADAPTER_DEVICE_NAME L"\\Device\\DxgKrnlAdapter"

/*
 * The handle of an adapter is a token of a table of this driver, not a
 * handle of the operating system: that way the caller cannot close anything
 * that is not an adapter, and the token is always 32 bits wide like the
 * D3DKMT_HANDLE of user mode.
 */
#define DXGKRNL_ADAPTER_HANDLE_TAG 0x0d3a0000
#define DXGKRNL_MAX_ADAPTERS 16

typedef struct _DXGKRNL_ADAPTER_ENTRY
{
    LONG InUse;
    LUID AdapterLuid;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId;
    HANDLE OwnerProcess;
} DXGKRNL_ADAPTER_ENTRY;

static DXGKRNL_ADAPTER_ENTRY DxgAdapters[DXGKRNL_MAX_ADAPTERS];

/*
 * Display-only has a single adapter, so it has a single LUID. The value is
 * the same one that the user mode emulation of gdi32 mints, so that both
 * ways of opening an adapter end up with the same LUID.
 */
static const LUID DxgAdapterLuid = { 0x524f5300, 0x00000001 };

/*
 * DxgIntOpenAdapter: the heart of the display-only path. It reserves a slot
 * of the table of adapters and returns its token, together with the LUID and
 * the VidPnSourceId of the adapter.
 */
static NTSTATUS
DxgIntOpenAdapter(
    _Out_ D3DKMT_HANDLE *Handle,
    _Out_ LUID *AdapterLuid,
    _Out_ D3DDDI_VIDEO_PRESENT_SOURCE_ID *VidPnSourceId)
{
    ULONG Index;

    if (!g_DxgkrnlAdapterFdo)
        return STATUS_DEVICE_NOT_CONNECTED;

    for (Index = 0; Index < DXGKRNL_MAX_ADAPTERS; Index++)
    {
        if (InterlockedCompareExchange(&DxgAdapters[Index].InUse, TRUE, FALSE))
            continue;

        DxgAdapters[Index].AdapterLuid = DxgAdapterLuid;
        DxgAdapters[Index].VidPnSourceId = 0;
        DxgAdapters[Index].OwnerProcess = PsGetCurrentProcessId();

        if (Handle)
            *Handle = DXGKRNL_ADAPTER_HANDLE_TAG | (Index + 1);
        if (AdapterLuid)
            *AdapterLuid = DxgAdapterLuid;
        if (VidPnSourceId)
            *VidPnSourceId = 0;

        return STATUS_SUCCESS;
    }

    DPRINT1("DxgKrnl: no hay adaptadores libres\n");

    return STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS
DxgIntOpenAdapterFromHdc(
    _Inout_ D3DKMT_OPENADAPTERFROMHDC *pOpenAdapter)
{
    if (!pOpenAdapter)
        return STATUS_INVALID_PARAMETER;

    /* With display-only there is only one adapter, so the DC is only
     * validated, not used to choose between adapters. */
    if (!pOpenAdapter->hDc)
        return STATUS_INVALID_PARAMETER;

    return DxgIntOpenAdapter(&pOpenAdapter->hAdapter,
                             &pOpenAdapter->AdapterLuid,
                             &pOpenAdapter->VidPnSourceId);
}

static NTSTATUS
DxgIntOpenAdapterFromDeviceName(
    _Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME *pOpenAdapter)
{
    if (!pOpenAdapter || !pOpenAdapter->pDeviceName)
        return STATUS_INVALID_PARAMETER;

    return DxgIntOpenAdapter(&pOpenAdapter->hAdapter,
                             &pOpenAdapter->AdapterLuid,
                             NULL);
}

static NTSTATUS
DxgIntOpenAdapterFromGdiDisplayName(
    _Inout_ D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *pOpenAdapter)
{
    if (!pOpenAdapter)
        return STATUS_INVALID_PARAMETER;

    if (!pOpenAdapter->DeviceName[0])
        return STATUS_INVALID_PARAMETER;

    return DxgIntOpenAdapter(&pOpenAdapter->hAdapter,
                             &pOpenAdapter->AdapterLuid,
                             &pOpenAdapter->VidPnSourceId);
}

static NTSTATUS
DxgIntCloseAdapter(
    _In_ const D3DKMT_CLOSEADAPTER *pCloseAdapter)
{
    ULONG Index;
    DXGKRNL_ADAPTER_ENTRY *Entry;

    if (!pCloseAdapter)
        return STATUS_INVALID_PARAMETER;

    if (!pCloseAdapter->hAdapter)
        return STATUS_INVALID_PARAMETER;

    /*
     * A handle that is not one of ours is left to the user mode emulation of
     * gdi32, which answers STATUS_PROCEDURE_NOT_FOUND to let it take over.
     */
    if ((pCloseAdapter->hAdapter & 0xffff0000) != DXGKRNL_ADAPTER_HANDLE_TAG)
        return STATUS_PROCEDURE_NOT_FOUND;

    Index = (pCloseAdapter->hAdapter & 0x0000ffff) - 1;
    if (Index >= DXGKRNL_MAX_ADAPTERS)
        return STATUS_PROCEDURE_NOT_FOUND;

    Entry = &DxgAdapters[Index];

    if (!Entry->InUse)
        return STATUS_PROCEDURE_NOT_FOUND;

    if (Entry->OwnerProcess != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    InterlockedExchange(&Entry->InUse, FALSE);

    return STATUS_SUCCESS;
}

/*
 * DxgIntQueryAdapterInfo: the only queries that a display-only miniport can
 * answer are the ones the miniport itself implements. The driver name is
 * answered by dxgkrnl itself, with the name of the service that registered
 * the miniport.
 */
static NTSTATUS
DxgIntQueryAdapterInfo(
    _Inout_ const D3DKMT_QUERYADAPTERINFO *pQueryAdapterInfo)
{
    PDXGKRNL_FDO_EXTENSION Ext;
    DXGKARG_QUERYADAPTERINFO QueryInfo;

    if (!pQueryAdapterInfo)
        return STATUS_INVALID_PARAMETER;

    if (!g_DxgkrnlAdapterFdo)
        return STATUS_DEVICE_NOT_CONNECTED;

    Ext = (PDXGKRNL_FDO_EXTENSION)g_DxgkrnlAdapterFdo->DeviceExtension;

    if (pQueryAdapterInfo->Type == KMTQAITYPE_UMDRIVERNAME)
    {
        WCHAR *Name = (WCHAR *)pQueryAdapterInfo->pPrivateDriverData;
        SIZE_T NameChars;

        if (!Name || pQueryAdapterInfo->PrivateDriverDataSize < sizeof(WCHAR))
            return STATUS_BUFFER_TOO_SMALL;

        if (!g_DxgkrnlMiniportName[0])
            return STATUS_NOT_SUPPORTED;

        NameChars = wcslen(g_DxgkrnlMiniportName) + 1;
        if (pQueryAdapterInfo->PrivateDriverDataSize < NameChars * sizeof(WCHAR))
            return STATUS_BUFFER_TOO_SMALL;

        RtlCopyMemory(Name, g_DxgkrnlMiniportName, NameChars * sizeof(WCHAR));
        return STATUS_SUCCESS;
    }

    if (pQueryAdapterInfo->Type != KMTQAITYPE_UMDRIVERPRIVATE)
        return STATUS_NOT_SUPPORTED;

    if (!g_DxgkrnlInitialized ||
        !g_MiniportInitData.DxgkDdiQueryAdapterInfo ||
        !Ext || !Ext->MiniportDeviceContext)
    {
        return STATUS_NOT_SUPPORTED;
    }

    RtlZeroMemory(&QueryInfo, sizeof(QueryInfo));
    QueryInfo.Type = DXGKQAITYPE_UMDRIVERPRIVATE;
    QueryInfo.pOutputData = pQueryAdapterInfo->pPrivateDriverData;
    QueryInfo.OutputDataSize = pQueryAdapterInfo->PrivateDriverDataSize;

    return g_MiniportInitData.DxgkDdiQueryAdapterInfo(Ext->MiniportDeviceContext,
                                                     &QueryInfo);
}

/*
 * The rest of the table: the display-only miniport has nothing to do for
 * them, but the answer has to be coherent (and not "no hay puntero").
 *
 * The answer is STATUS_PROCEDURE_NOT_FOUND, which is what win32k answered
 * before dxgkrnl was connected and what tells the user mode emulation of
 * gdi32 that it has to handle the call itself.
 */
#define DXG_INTERFACE_UNSUPPORTED_CONST(name, type) \
    static NTSTATUS \
    name(type pParam) \
    { \
        UNREFERENCED_PARAMETER(pParam); \
        return STATUS_PROCEDURE_NOT_FOUND; \
    }

#define DXG_INTERFACE_UNSUPPORTED(name, type) \
    static NTSTATUS \
    name(type pParam) \
    { \
        UNREFERENCED_PARAMETER(pParam); \
        return STATUS_PROCEDURE_NOT_FOUND; \
    }

DXG_INTERFACE_UNSUPPORTED(DxgIntCreateAllocation, D3DKMT_CREATEALLOCATION*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntCheckMonitorPowerState, const D3DKMT_CHECKMONITORPOWERSTATE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntCheckOcclusion, const D3DKMT_CHECKOCCLUSION*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntCreateContext, const D3DKMT_CREATECONTEXT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntCreateDevice, const D3DKMT_CREATEDEVICE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntCreateOverlay, const D3DKMT_CREATEOVERLAY*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntCreateSynchronizationObject, const D3DKMT_CREATESYNCHRONIZATIONOBJECT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntDestroyAllocation, const D3DKMT_DESTROYALLOCATION*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntDestroyContext, const D3DKMT_DESTROYCONTEXT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntDestroyDevice, const D3DKMT_DESTROYDEVICE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntDestroyOverlay, const D3DKMT_DESTROYOVERLAY*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntDestroySynchronizationObject, const D3DKMT_DESTROYSYNCHRONIZATIONOBJECT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntEscape, const D3DKMT_ESCAPE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntFlipOverlay, const D3DKMT_FLIPOVERLAY*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntGetContextSchedulingPriority, const D3DKMT_GETCONTEXTSCHEDULINGPRIORITY*)
DXG_INTERFACE_UNSUPPORTED(DxgIntGetDeviceState, D3DKMT_GETDEVICESTATE*)
DXG_INTERFACE_UNSUPPORTED(DxgIntGetDisplayModeList, D3DKMT_GETDISPLAYMODELIST*)
DXG_INTERFACE_UNSUPPORTED(DxgIntGetMultisampleMethodList, D3DKMT_GETMULTISAMPLEMETHODLIST*)
DXG_INTERFACE_UNSUPPORTED(DxgIntGetPresentHistory, D3DKMT_GETPRESENTHISTORY*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntGetRuntimeData, const D3DKMT_GETRUNTIMEDATA*)
DXG_INTERFACE_UNSUPPORTED(DxgIntGetScanLine, D3DKMT_GETSCANLINE*)
DXG_INTERFACE_UNSUPPORTED(DxgIntGetSharedPrimaryHandle, D3DKMT_GETSHAREDPRIMARYHANDLE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntInvalidateActiveVidPn, const D3DKMT_INVALIDATEACTIVEVIDPN*)
DXG_INTERFACE_UNSUPPORTED(DxgIntLock, D3DKMT_LOCK*)
DXG_INTERFACE_UNSUPPORTED(DxgIntOpenResource, D3DKMT_OPENRESOURCE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntPollDisplayChildren, const D3DKMT_POLLDISPLAYCHILDREN*)
DXG_INTERFACE_UNSUPPORTED(DxgIntPresent, D3DKMT_PRESENT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntQueryAllocationResidency, const D3DKMT_QUERYALLOCATIONRESIDENCY*)
DXG_INTERFACE_UNSUPPORTED(DxgIntQueryResourceInfo, D3DKMT_QUERYRESOURCEINFO*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntQueryStatistics, const D3DKMT_QUERYSTATISTICS*)
DXG_INTERFACE_UNSUPPORTED(DxgIntRender, D3DKMT_RENDER*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetAllocationPriority, const D3DKMT_SETALLOCATIONPRIORITY*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetContextSchedulingPriority, const D3DKMT_SETCONTEXTSCHEDULINGPRIORITY*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetDisplayMode, const D3DKMT_SETDISPLAYMODE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetDisplayPrivateDriverFormat, const D3DKMT_SETDISPLAYPRIVATEDRIVERFORMAT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetGammaRamp, const D3DKMT_SETGAMMARAMP*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetQueuedLimit, const D3DKMT_SETQUEUEDLIMIT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetVidPnSourceOwner, const D3DKMT_SETVIDPNSOURCEOWNER*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntUnlock, const D3DKMT_UNLOCK*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntUpdateOverlay, const D3DKMT_UPDATEOVERLAY*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntWaitForIdle, const D3DKMT_WAITFORIDLE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntWaitForSynchronizationObject, const D3DKMT_WAITFORSYNCHRONIZATIONOBJECT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntWaitForVerticalBlankEvent, const D3DKMT_WAITFORVERTICALBLANKEVENT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSignalSynchronizationObject, const D3DKMT_SIGNALSYNCHRONIZATIONOBJECT*)

static NTSTATUS
DxgIntReleaseProcessVidPnSourceOwners(
    _In_ HANDLE hAdapter)
{
    UNREFERENCED_PARAMETER(hAdapter);
    return STATUS_PROCEDURE_NOT_FOUND;
}

/*
 * DxgkrnlFillWin32kInterface: fills the table that win32k asks for with
 * IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE.
 */
VOID
DxgkrnlFillWin32kInterface(
    _Out_ PREACTOS_WIN32K_DXGKRNL_INTERFACE Interface)
{
    if (!Interface)
        return;

    RtlZeroMemory(Interface, sizeof(*Interface));

    Interface->RxgkIntPfnPresent = DxgIntPresent;
    Interface->RxgkIntPfnQueryAdapterInfo = DxgIntQueryAdapterInfo;
    Interface->RxgkIntPfnQueryAllocationResidency = DxgIntQueryAllocationResidency;
    Interface->RxgkIntPfnQueryStatistics = DxgIntQueryStatistics;
    Interface->RxgkIntPfnReleaseProcessVidPnSourceOwners = DxgIntReleaseProcessVidPnSourceOwners;
    Interface->RxgkIntPfnRender = DxgIntRender;
    Interface->RxgkIntPfnSetContextSchedulingPriority = DxgIntSetContextSchedulingPriority;
    Interface->RxgkIntPfnOpenResource = DxgIntOpenResource;
    Interface->RxgkIntPfnPollDisplayChildren = DxgIntPollDisplayChildren;
    Interface->RxgkIntPfnLock = DxgIntLock;
    Interface->RxgkIntPfnGetSharedPrimaryHandle = DxgIntGetSharedPrimaryHandle;
    Interface->RxgkIntPfnInvalidateActiveVidPn = DxgIntInvalidateActiveVidPn;
    Interface->RxgkIntPfnSetAllocationPriority = DxgIntSetAllocationPriority;
    Interface->RxgkIntPfnGetPresentHistory = DxgIntGetPresentHistory;
    Interface->RxgkIntPfnQueryResourceInfo = DxgIntQueryResourceInfo;
    Interface->RxgkIntPfnCreateAllocation = DxgIntCreateAllocation;
    Interface->RxgkIntPfnCheckMonitorPowerState = DxgIntCheckMonitorPowerState;
    Interface->RxgkIntPfnCheckOcclusion = DxgIntCheckOcclusion;
    Interface->RxgkIntPfnCloseAdapter = DxgIntCloseAdapter;
    Interface->RxgkIntPfnCreateContext = DxgIntCreateContext;
    Interface->RxgkIntPfnCreateDevice = DxgIntCreateDevice;
    Interface->RxgkIntPfnCreateOverlay = DxgIntCreateOverlay;
    Interface->RxgkIntPfnCreateSynchronizationObject = DxgIntCreateSynchronizationObject;
    Interface->RxgkIntPfnDestroyContext = DxgIntDestroyContext;
    Interface->RxgkIntPfnDestroyDevice = DxgIntDestroyDevice;
    Interface->RxgkIntPfnDestroyOverlay = DxgIntDestroyOverlay;
    Interface->RxgkIntPfnDestroySynchronizationObject = DxgIntDestroySynchronizationObject;
    Interface->RxgkIntPfnEscape = DxgIntEscape;
    Interface->RxgkIntPfnDestroyAllocation = DxgIntDestroyAllocation;
    Interface->RxgkIntPfnFlipOverlay = DxgIntFlipOverlay;
    Interface->RxgkIntPfnGetContextSchedulingPriority = DxgIntGetContextSchedulingPriority;
    Interface->RxgkIntPfnGetDeviceState = DxgIntGetDeviceState;
    Interface->RxgkIntPfnGetDisplayModeList = DxgIntGetDisplayModeList;
    Interface->RxgkIntPfnGetMultisampleMethodList = DxgIntGetMultisampleMethodList;
    Interface->RxgkIntPfnGetRuntimeData = DxgIntGetRuntimeData;
    Interface->RxgkIntPfnGetScanLine = DxgIntGetScanLine;
    Interface->RxgkIntPfnSignalSynchronizationObject = DxgIntSignalSynchronizationObject;
    Interface->RxgkIntPfnWaitForVerticalBlankEvent = DxgIntWaitForVerticalBlankEvent;
    Interface->RxgkIntPfnWaitForSynchronizationObject = DxgIntWaitForSynchronizationObject;
    Interface->RxgkIntPfnSetVidPnSourceOwner = DxgIntSetVidPnSourceOwner;
    Interface->RxgkIntPfnWaitForIdle = DxgIntWaitForIdle;
    Interface->RxgkIntPfnUpdateOverlay = DxgIntUpdateOverlay;
    Interface->RxgkIntPfnSetQueuedLimit = DxgIntSetQueuedLimit;
    Interface->RxgkIntPfnSetGammaRamp = DxgIntSetGammaRamp;
    Interface->RxgkIntPfnSetDisplayMode = DxgIntSetDisplayMode;
    Interface->RxgkIntPfnSetDisplayPrivateDriverFormat = DxgIntSetDisplayPrivateDriverFormat;
    Interface->RxgkIntPfnUnlock = DxgIntUnlock;
    Interface->RxgkIntPfnOpenAdapterFromHdc = DxgIntOpenAdapterFromHdc;
    Interface->RxgkIntPfnOpenAdapterFromDeviceName = DxgIntOpenAdapterFromDeviceName;
    Interface->RxgkIntPfnOpenAdapterFromGdiDisplayName = DxgIntOpenAdapterFromGdiDisplayName;
}
