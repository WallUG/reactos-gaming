/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The D3DKMT exports of gdi32
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include <gdi32_vista.h>
#include <d3dkmddi.h>
#include "d3dkmtprivate.h"

/*
 * The D3DKMT exports of gdi32.
 *
 * Every export asks the kernel first (which asks dxgkrnl) and, when there is
 * no provider for the call, it answers one of two ways:
 *
 * - the calls of the display-only subset are emulated, so that a program that
 *   only needs to know which display it is on keeps working;
 * - the calls that need the state of a real GPU answer STATUS_NOT_SUPPORTED,
 *   which says "this system cannot do that" instead of the ambiguous
 *   STATUS_PROCEDURE_NOT_FOUND ("nobody implemented this").
 */

/*
 * D3DKMTNoProvider: the answer of the kernel when there is no provider for
 * the call, which is what lets the emulation take over.
 */
static
BOOLEAN
D3DKMTNoProvider(
    _In_ NTSTATUS Status)
{
    return (Status == STATUS_PROCEDURE_NOT_FOUND) ||
           (Status == STATUS_DEVICE_NOT_CONNECTED);
}

/*
 * D3DKMT_KERNEL_ONLY: a call that needs the state of a real GPU. The kernel
 * answers it, and when there is no provider the answer is that this system
 * cannot do it.
 */
#define D3DKMT_KERNEL_ONLY(Name, Type, Syscall) \
    NTSTATUS WINAPI \
    Name(Type Description) \
    { \
        static volatile LONG FailLogCount = 0; \
        NTSTATUS Status; \
\
        Status = Syscall(Description); \
        if (D3DKMTNoProvider(Status)) \
            Status = STATUS_NOT_SUPPORTED; \
        else if (!NT_SUCCESS(Status) && InterlockedIncrement(&FailLogCount) <= 8) \
            DbgPrint("D3DKMT user: %s -> 0x%lx\n", #Name, Status); \
\
        return Status; \
    }

/*
 * The calls of the display-only subset.
 */

NTSTATUS WINAPI
D3DKMTOpenAdapterFromGdiDisplayName(_Inout_ D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME* Description)
{
    NTSTATUS Status;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    Status = NtGdiDdDDIOpenAdapterFromGdiDisplayName(Description);
    if (!D3DKMTNoProvider(Status))
        return Status;

    return D3DKMTEmuOpenAdapterFromGdiDisplayName(Description);
}

NTSTATUS WINAPI
D3DKMTOpenAdapterFromLuid(_Inout_ CONST D3DKMT_OPENADAPTERFROMLUID* Description)
{
    D3DKMT_OPENADAPTERFROMLUID* Out = (D3DKMT_OPENADAPTERFROMLUID*)Description;
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME GdiOpen;
    NTSTATUS Status;

    if (!Out)
        return STATUS_INVALID_PARAMETER;

    ZeroMemory(&GdiOpen, sizeof(GdiOpen));
    wcscpy(GdiOpen.DeviceName, L"\\\\.\\DISPLAY1");
    Status = NtGdiDdDDIOpenAdapterFromGdiDisplayName(&GdiOpen);
    if (NT_SUCCESS(Status))
    {
        if (GdiOpen.AdapterLuid.LowPart == Out->AdapterLuid.LowPart &&
            GdiOpen.AdapterLuid.HighPart == Out->AdapterLuid.HighPart)
        {
            Out->hAdapter = GdiOpen.hAdapter;
            return STATUS_SUCCESS;
        }
        else
        {
            D3DKMT_CLOSEADAPTER CloseArg;
            CloseArg.hAdapter = GdiOpen.hAdapter;
            NtGdiDdDDICloseAdapter(&CloseArg);
        }
    }

    return D3DKMTEmuOpenAdapterFromLuid(Out);
}

NTSTATUS WINAPI
D3DKMTOpenAdapterFromHdc(_Inout_ D3DKMT_OPENADAPTERFROMHDC* Description)
{
    NTSTATUS Status;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    Status = NtGdiDdDDIOpenAdapterFromHdc(Description);
    if (!D3DKMTNoProvider(Status))
        return Status;

    return D3DKMTEmuOpenAdapterFromHdc(Description);
}

NTSTATUS WINAPI
D3DKMTOpenAdapterFromDeviceName(_Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME* Description)
{
    NTSTATUS Status;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    Status = NtGdiDdDDIOpenAdapterFromDeviceName(Description);
    if (!D3DKMTNoProvider(Status))
        return Status;

    return D3DKMTEmuOpenAdapterFromDeviceName(Description);
}

NTSTATUS WINAPI
D3DKMTCloseAdapter(_In_ CONST D3DKMT_CLOSEADAPTER* Description)
{
    NTSTATUS Status;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    /* A handle of the emulation is not one of the kernel. */
    if (D3DKMTEmuIsAdapterHandle(Description->hAdapter))
        return D3DKMTEmuCloseAdapter(Description);

    Status = NtGdiDdDDICloseAdapter(Description);
    if (!D3DKMTNoProvider(Status))
        return Status;

    return D3DKMTEmuCloseAdapter(Description);
}

NTSTATUS WINAPI
D3DKMTCreateDevice(_Inout_ D3DKMT_CREATEDEVICE* Description)
{
    NTSTATUS Status;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    /* A handle of the emulation is not one of the kernel. */
    if (D3DKMTEmuIsAdapterHandle(Description->hAdapter))
        return D3DKMTEmuCreateDevice(Description);

    Status = NtGdiDdDDICreateDevice(Description);
    if (!D3DKMTNoProvider(Status))
        return Status;

    return D3DKMTEmuCreateDevice(Description);
}

NTSTATUS WINAPI
D3DKMTDestroyDevice(_In_ CONST D3DKMT_DESTROYDEVICE* Description)
{
    NTSTATUS Status;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    /* A handle of the emulation is not one of the kernel. */
    if (D3DKMTEmuIsDeviceHandle(Description->hDevice))
        return D3DKMTEmuDestroyDevice(Description);

    Status = NtGdiDdDDIDestroyDevice(Description);
    if (!D3DKMTNoProvider(Status))
        return Status;

    return D3DKMTEmuDestroyDevice(Description);
}

NTSTATUS WINAPI
D3DKMTSetVidPnSourceOwner(_In_ CONST D3DKMT_SETVIDPNSOURCEOWNER* Description)
{
    NTSTATUS Status;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    /* A handle of the emulation is not one of the kernel. */
    if (D3DKMTEmuIsDeviceHandle(Description->hDevice))
        return D3DKMTEmuSetVidPnSourceOwner(Description);

    Status = NtGdiDdDDISetVidPnSourceOwner(Description);
    if (!D3DKMTNoProvider(Status))
        return Status;

    return D3DKMTEmuSetVidPnSourceOwner(Description);
}

NTSTATUS WINAPI
D3DKMTQueryVideoMemoryInfo(_Inout_ D3DKMT_QUERYVIDEOMEMORYINFO* Description)
{
    /* There is no syscall for this call: it is answered here. */
    return D3DKMTEmuQueryVideoMemoryInfo(Description);
}

NTSTATUS WINAPI
D3DKMTCheckVidPnExclusiveOwnership(_In_ CONST D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP* Description)
{
    /* There is no syscall for this call: it is answered here. */
    return D3DKMTEmuCheckVidPnExclusiveOwnership(Description);
}

/*
 * The calls that need the state of a real GPU.
 */

D3DKMT_KERNEL_ONLY(D3DKMTCheckMonitorPowerState, _In_ CONST D3DKMT_CHECKMONITORPOWERSTATE*, NtGdiDdDDICheckMonitorPowerState)
D3DKMT_KERNEL_ONLY(D3DKMTCheckOcclusion, _In_ CONST D3DKMT_CHECKOCCLUSION*, NtGdiDdDDICheckOcclusion)
D3DKMT_KERNEL_ONLY(D3DKMTCreateAllocation, _Inout_ D3DKMT_CREATEALLOCATION*, NtGdiDdDDICreateAllocation)
D3DKMT_KERNEL_ONLY(D3DKMTCreateContext, _Inout_ D3DKMT_CREATECONTEXT*, NtGdiDdDDICreateContext)
D3DKMT_KERNEL_ONLY(D3DKMTCreateOverlay, _Inout_ D3DKMT_CREATEOVERLAY*, NtGdiDdDDICreateOverlay)
D3DKMT_KERNEL_ONLY(D3DKMTCreateSynchronizationObject, _Inout_ D3DKMT_CREATESYNCHRONIZATIONOBJECT*, NtGdiDdDDICreateSynchronizationObject)
D3DKMT_KERNEL_ONLY(D3DKMTDestroyAllocation, _In_ CONST D3DKMT_DESTROYALLOCATION*, NtGdiDdDDIDestroyAllocation)
D3DKMT_KERNEL_ONLY(D3DKMTDestroyContext, _In_ CONST D3DKMT_DESTROYCONTEXT*, NtGdiDdDDIDestroyContext)
D3DKMT_KERNEL_ONLY(D3DKMTDestroyOverlay, _In_ CONST D3DKMT_DESTROYOVERLAY*, NtGdiDdDDIDestroyOverlay)
D3DKMT_KERNEL_ONLY(D3DKMTDestroySynchronizationObject, _In_ CONST D3DKMT_DESTROYSYNCHRONIZATIONOBJECT*, NtGdiDdDDIDestroySynchronizationObject)
D3DKMT_KERNEL_ONLY(D3DKMTEscape, _In_ CONST D3DKMT_ESCAPE*, NtGdiDdDDIEscape)
D3DKMT_KERNEL_ONLY(D3DKMTFlipOverlay, _In_ CONST D3DKMT_FLIPOVERLAY*, NtGdiDdDDIFlipOverlay)
D3DKMT_KERNEL_ONLY(D3DKMTGetContextSchedulingPriority, _Inout_ D3DKMT_GETCONTEXTSCHEDULINGPRIORITY*, NtGdiDdDDIGetContextSchedulingPriority)
D3DKMT_KERNEL_ONLY(D3DKMTGetDeviceState, _Inout_ D3DKMT_GETDEVICESTATE*, NtGdiDdDDIGetDeviceState)
D3DKMT_KERNEL_ONLY(D3DKMTGetDisplayModeList, _Inout_ D3DKMT_GETDISPLAYMODELIST*, NtGdiDdDDIGetDisplayModeList)
D3DKMT_KERNEL_ONLY(D3DKMTGetMultisampleMethodList, _Inout_ D3DKMT_GETMULTISAMPLEMETHODLIST*, NtGdiDdDDIGetMultisampleMethodList)
D3DKMT_KERNEL_ONLY(D3DKMTGetPresentHistory, _Inout_ D3DKMT_GETPRESENTHISTORY*, NtGdiDdDDIGetPresentHistory)
D3DKMT_KERNEL_ONLY(D3DKMTGetRuntimeData, _Inout_ CONST D3DKMT_GETRUNTIMEDATA*, NtGdiDdDDIGetRuntimeData)
D3DKMT_KERNEL_ONLY(D3DKMTGetScanLine, _Inout_ D3DKMT_GETSCANLINE*, NtGdiDdDDIGetScanLine)
D3DKMT_KERNEL_ONLY(D3DKMTGetSharedPrimaryHandle, _Inout_ D3DKMT_GETSHAREDPRIMARYHANDLE*, NtGdiDdDDIGetSharedPrimaryHandle)
D3DKMT_KERNEL_ONLY(D3DKMTInvalidateActiveVidPn, _In_ CONST D3DKMT_INVALIDATEACTIVEVIDPN*, NtGdiDdDDIInvalidateActiveVidPn)
D3DKMT_KERNEL_ONLY(D3DKMTLock, _Inout_ D3DKMT_LOCK*, NtGdiDdDDILock)
D3DKMT_KERNEL_ONLY(D3DKMTOpenResource, _Inout_ D3DKMT_OPENRESOURCE*, NtGdiDdDDIOpenResource)
D3DKMT_KERNEL_ONLY(D3DKMTPollDisplayChildren, _In_ CONST D3DKMT_POLLDISPLAYCHILDREN*, NtGdiDdDDIPollDisplayChildren)
D3DKMT_KERNEL_ONLY(D3DKMTPresent, _Inout_ D3DKMT_PRESENT*, NtGdiDdDDIPresent)
D3DKMT_KERNEL_ONLY(D3DKMTQueryAdapterInfo, _Inout_ CONST D3DKMT_QUERYADAPTERINFO*, NtGdiDdDDIQueryAdapterInfo)
D3DKMT_KERNEL_ONLY(D3DKMTQueryAllocationResidency, _In_ CONST D3DKMT_QUERYALLOCATIONRESIDENCY*, NtGdiDdDDIQueryAllocationResidency)
D3DKMT_KERNEL_ONLY(D3DKMTQueryResourceInfo, _Inout_ D3DKMT_QUERYRESOURCEINFO*, NtGdiDdDDIQueryResourceInfo)
D3DKMT_KERNEL_ONLY(D3DKMTQueryStatistics, _In_ CONST D3DKMT_QUERYSTATISTICS*, NtGdiDdDDIQueryStatistics)
D3DKMT_KERNEL_ONLY(D3DKMTRender, _Inout_ D3DKMT_RENDER*, NtGdiDdDDIRender)
D3DKMT_KERNEL_ONLY(D3DKMTSetAllocationPriority, _In_ CONST D3DKMT_SETALLOCATIONPRIORITY*, NtGdiDdDDISetAllocationPriority)
D3DKMT_KERNEL_ONLY(D3DKMTSetContextSchedulingPriority, _In_ CONST D3DKMT_SETCONTEXTSCHEDULINGPRIORITY*, NtGdiDdDDISetContextSchedulingPriority)
D3DKMT_KERNEL_ONLY(D3DKMTSetDisplayMode, _Inout_ CONST D3DKMT_SETDISPLAYMODE*, NtGdiDdDDISetDisplayMode)
D3DKMT_KERNEL_ONLY(D3DKMTSetDisplayPrivateDriverFormat, _In_ CONST D3DKMT_SETDISPLAYPRIVATEDRIVERFORMAT*, NtGdiDdDDISetDisplayPrivateDriverFormat)
D3DKMT_KERNEL_ONLY(D3DKMTSetGammaRamp, _In_ CONST D3DKMT_SETGAMMARAMP*, NtGdiDdDDISetGammaRamp)
D3DKMT_KERNEL_ONLY(D3DKMTSetQueuedLimit, _In_ CONST D3DKMT_SETQUEUEDLIMIT*, NtGdiDdDDISetQueuedLimit)
D3DKMT_KERNEL_ONLY(D3DKMTSharedPrimaryLockNotification, _In_ CONST D3DKMT_SHAREDPRIMARYLOCKNOTIFICATION*, NtGdiDdDDISharedPrimaryLockNotification)
D3DKMT_KERNEL_ONLY(D3DKMTSharedPrimaryUnLockNotification, _In_ CONST D3DKMT_SHAREDPRIMARYUNLOCKNOTIFICATION*, NtGdiDdDDISharedPrimaryUnLockNotification)
D3DKMT_KERNEL_ONLY(D3DKMTSignalSynchronizationObject, _In_ CONST D3DKMT_SIGNALSYNCHRONIZATIONOBJECT*, NtGdiDdDDISignalSynchronizationObject)
D3DKMT_KERNEL_ONLY(D3DKMTSubmitCommand, _In_ CONST D3DKMT_SUBMITCOMMAND*, NtGdiDdDDISubmitCommand)
D3DKMT_KERNEL_ONLY(D3DKMTUnlock, _In_ CONST D3DKMT_UNLOCK*, NtGdiDdDDIUnlock)
D3DKMT_KERNEL_ONLY(D3DKMTUpdateOverlay, _In_ CONST D3DKMT_UPDATEOVERLAY*, NtGdiDdDDIUpdateOverlay)
D3DKMT_KERNEL_ONLY(D3DKMTWaitForIdle, _In_ CONST D3DKMT_WAITFORIDLE*, NtGdiDdDDIWaitForIdle)
D3DKMT_KERNEL_ONLY(D3DKMTWaitForSynchronizationObject, _Inout_ D3DKMT_WAITFORSYNCHRONIZATIONOBJECT*, NtGdiDdDDIWaitForSynchronizationObject)
D3DKMT_KERNEL_ONLY(D3DKMTWaitForVerticalBlankEvent, _In_ CONST D3DKMT_WAITFORVERTICALBLANKEVENT*, NtGdiDdDDIWaitForVerticalBlankEvent)

/*
 * The call that releases the sources of a process, which takes the adapter
 * itself and not a description.
 */
NTSTATUS WINAPI
D3DKMTReleaseProcessVidPnSourceOwners(_In_ HANDLE hAdapter)
{
    NTSTATUS Status;

    Status = NtGdiDdDDIReleaseProcessVidPnSourceOwners(hAdapter);
    if (D3DKMTNoProvider(Status))
        Status = STATUS_NOT_SUPPORTED;

    return Status;
}
