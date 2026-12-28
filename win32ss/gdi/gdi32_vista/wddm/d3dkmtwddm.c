/*
 * PROJECT:     ReactOS Gaming GDI32
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The D3DKMT exports of gdi32 over the services of WDDM 3.2
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *              Copyright 2026 ReactOS Gaming contributors
 *
 * The entry points that read their descriptor in user mode come from
 * gdi32/misc/d3dkmt.c of LiberNT (LGPL-2.1-or-later). The rest are for a
 * display without a WDDM adapter: GDI answers for it (../d3dkmt.c), so that
 * the callers that only need an adapter of the display keep working. The other
 * exports go straight to their system call (gdi32_wddm.spec).
 */

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <wingdi.h>
#include <ntndk.h>
#include <d3dkmthk.h>

#ifndef MAXSIZE_T
#define MAXSIZE_T ((SIZE_T)~(SIZE_T)0)
#endif

/* THE EMULATION *************************************************************/

BOOLEAN D3DKMTEmuIsAdapterHandle(_In_ D3DKMT_HANDLE hAdapter);
BOOLEAN D3DKMTEmuIsDeviceHandle(_In_ D3DKMT_HANDLE hDevice);
NTSTATUS WINAPI D3DKMTEmuOpenAdapterFromGdiDisplayName(_Inout_ D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *Description);
NTSTATUS WINAPI D3DKMTEmuOpenAdapterFromLuid(_Inout_ D3DKMT_OPENADAPTERFROMLUID *Description);
NTSTATUS WINAPI D3DKMTEmuOpenAdapterFromHdc(_Inout_ D3DKMT_OPENADAPTERFROMHDC *Description);
NTSTATUS WINAPI D3DKMTEmuOpenAdapterFromDeviceName(_Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME *Description);
NTSTATUS WINAPI D3DKMTEmuCloseAdapter(_In_ const D3DKMT_CLOSEADAPTER *Description);
NTSTATUS WINAPI D3DKMTEmuCreateDevice(_Inout_ D3DKMT_CREATEDEVICE *Description);
NTSTATUS WINAPI D3DKMTEmuDestroyDevice(_In_ const D3DKMT_DESTROYDEVICE *Description);
NTSTATUS WINAPI D3DKMTEmuSetVidPnSourceOwner(_In_ const D3DKMT_SETVIDPNSOURCEOWNER *Description);
NTSTATUS WINAPI D3DKMTEmuQueryVideoMemoryInfo(_Inout_ D3DKMT_QUERYVIDEOMEMORYINFO *Description);
NTSTATUS WINAPI D3DKMTEmuCheckVidPnExclusiveOwnership(_In_ const D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP *Description);

/* THE SYSTEM CALLS **********************************************************/

NTSTATUS NTAPI NtGdiDdDDICreateAllocation(_Inout_ D3DKMT_CREATEALLOCATION *pData);
NTSTATUS NTAPI NtGdiDdDDIOpenResource(_Inout_ D3DKMT_OPENRESOURCE *pData);
NTSTATUS NTAPI NtGdiDdDDICreateSynchronizationObject(_Inout_ D3DKMT_CREATESYNCHRONIZATIONOBJECT2 *pData);
NTSTATUS NTAPI NtGdiDdDDISignalSynchronizationObject(_In_ CONST D3DKMT_SIGNALSYNCHRONIZATIONOBJECT2 *pData);
NTSTATUS NTAPI NtGdiDdDDIWaitForSynchronizationObject(_In_ CONST D3DKMT_WAITFORSYNCHRONIZATIONOBJECT2 *pData);
NTSTATUS NTAPI NtGdiDdDDISetVidPnSourceOwner(_In_ CONST D3DKMT_SETVIDPNSOURCEOWNER2 *pData);
NTSTATUS NTAPI NtGdiDdDDIOpenAdapterFromHdc(_Inout_ D3DKMT_OPENADAPTERFROMHDC *pData);
NTSTATUS NTAPI NtGdiDdDDIOpenAdapterFromLuid(_Inout_ CONST D3DKMT_OPENADAPTERFROMLUID *pData);
NTSTATUS NTAPI NtGdiDdDDIOpenAdapterFromDeviceName(_Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME *pData);
NTSTATUS NTAPI NtGdiDdDDICloseAdapter(_In_ CONST D3DKMT_CLOSEADAPTER *pData);
NTSTATUS NTAPI NtGdiDdDDICreateDevice(_Inout_ D3DKMT_CREATEDEVICE *pData);
NTSTATUS NTAPI NtGdiDdDDIDestroyDevice(_In_ CONST D3DKMT_DESTROYDEVICE *pData);
NTSTATUS NTAPI NtGdiDdDDIQueryVideoMemoryInfo(_Inout_ D3DKMT_QUERYVIDEOMEMORYINFO *pData);
NTSTATUS NTAPI NtGdiDdDDICheckVidPnExclusiveOwnership(_In_ CONST D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP *pData);

/* ADAPTERS AND DEVICES ******************************************************/

NTSTATUS
APIENTRY
D3DKMTOpenAdapterFromHdc(
    _Inout_ D3DKMT_OPENADAPTERFROMHDC *pData)
{
    NTSTATUS Status;

    if (pData == NULL)
        return STATUS_INVALID_PARAMETER;

    Status = NtGdiDdDDIOpenAdapterFromHdc(pData);
    if (NT_SUCCESS(Status))
        return Status;
    return D3DKMTEmuOpenAdapterFromHdc(pData);
}

NTSTATUS
APIENTRY
D3DKMTOpenAdapterFromGdiDisplayName(
    _Inout_ D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *pData)
{
    WCHAR DeviceName[RTL_NUMBER_OF(pData->DeviceName)];
    D3DKMT_OPENADAPTERFROMHDC Open;
    NTSTATUS Status;
    UINT Length;
    HDC hDC;

    if (pData == NULL)
        return STATUS_UNSUCCESSFUL;
    RtlCopyMemory(DeviceName, pData->DeviceName, sizeof(DeviceName));
    for (Length = 0; Length < RTL_NUMBER_OF(DeviceName) && DeviceName[Length] != UNICODE_NULL; Length++);
    if (Length == 0 || Length == RTL_NUMBER_OF(DeviceName))
        return STATUS_UNSUCCESSFUL;
    hDC = CreateDCW(DeviceName, NULL, NULL, NULL);
    if (hDC == NULL)
        return STATUS_UNSUCCESSFUL;
    RtlZeroMemory(&Open, sizeof(Open));
    Open.hDc = hDC;
    Status = NtGdiDdDDIOpenAdapterFromHdc(&Open);
    DeleteDC(hDC);
    if (NT_SUCCESS(Status))
    {
        pData->hAdapter = Open.hAdapter;
        pData->AdapterLuid = Open.AdapterLuid;
        pData->VidPnSourceId = Open.VidPnSourceId;
        return Status;
    }
    return D3DKMTEmuOpenAdapterFromGdiDisplayName(pData);
}

NTSTATUS
APIENTRY
D3DKMTOpenAdapterFromDeviceName(
    _Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME *pData)
{
    NTSTATUS Status;

    if (pData == NULL)
        return STATUS_INVALID_PARAMETER;

    Status = NtGdiDdDDIOpenAdapterFromDeviceName(pData);
    if (NT_SUCCESS(Status) || pData->pDeviceName == NULL)
        return Status;
    return D3DKMTEmuOpenAdapterFromDeviceName(pData);
}

NTSTATUS
APIENTRY
D3DKMTOpenAdapterFromLuid(
    _Inout_ CONST D3DKMT_OPENADAPTERFROMLUID *pData)
{
    NTSTATUS Status;

    if (pData == NULL)
        return STATUS_INVALID_PARAMETER;

    Status = NtGdiDdDDIOpenAdapterFromLuid(pData);
    if (NT_SUCCESS(Status))
        return Status;
    return D3DKMTEmuOpenAdapterFromLuid((D3DKMT_OPENADAPTERFROMLUID *)pData);
}

NTSTATUS
APIENTRY
D3DKMTCloseAdapter(
    _In_ CONST D3DKMT_CLOSEADAPTER *pData)
{
    if (pData != NULL && D3DKMTEmuIsAdapterHandle(pData->hAdapter))
        return D3DKMTEmuCloseAdapter(pData);
    return NtGdiDdDDICloseAdapter(pData);
}

NTSTATUS
APIENTRY
D3DKMTCreateDevice(
    _Inout_ D3DKMT_CREATEDEVICE *pData)
{
    if (pData != NULL && D3DKMTEmuIsAdapterHandle(pData->hAdapter))
        return D3DKMTEmuCreateDevice(pData);
    return NtGdiDdDDICreateDevice(pData);
}

NTSTATUS
APIENTRY
D3DKMTDestroyDevice(
    _In_ CONST D3DKMT_DESTROYDEVICE *pData)
{
    if (pData != NULL && D3DKMTEmuIsDeviceHandle(pData->hDevice))
        return D3DKMTEmuDestroyDevice(pData);
    return NtGdiDdDDIDestroyDevice(pData);
}

NTSTATUS
APIENTRY
D3DKMTQueryVideoMemoryInfo(
    _Inout_ D3DKMT_QUERYVIDEOMEMORYINFO *pData)
{
    if (pData != NULL && D3DKMTEmuIsAdapterHandle(pData->hAdapter))
        return D3DKMTEmuQueryVideoMemoryInfo(pData);
    return NtGdiDdDDIQueryVideoMemoryInfo(pData);
}

NTSTATUS
APIENTRY
D3DKMTCheckVidPnExclusiveOwnership(
    _In_ CONST D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP *pData)
{
    if (pData != NULL && D3DKMTEmuIsAdapterHandle(pData->hAdapter))
        return D3DKMTEmuCheckVidPnExclusiveOwnership(pData);
    return NtGdiDdDDICheckVidPnExclusiveOwnership(pData);
}

NTSTATUS
APIENTRY
D3DKMTSetVidPnSourceOwner(
    _In_ CONST D3DKMT_SETVIDPNSOURCEOWNER *pData)
{
    D3DKMT_SETVIDPNSOURCEOWNER2 Owner;

    if (D3DKMTEmuIsDeviceHandle(pData->hDevice))
        return D3DKMTEmuSetVidPnSourceOwner(pData);

    RtlZeroMemory(&Owner, sizeof(Owner));
    Owner.Version1.Version0 = *pData;
    Owner.Version1.Flags.AllowOutputDuplication = 1;
    return NtGdiDdDDISetVidPnSourceOwner(&Owner);
}

/* DESCRIPTORS OF AN OLDER VERSION *******************************************/

NTSTATUS
APIENTRY
D3DKMTCreateAllocation(
    _Inout_ D3DKMT_CREATEALLOCATION *pData)
{
    D3DKMT_CREATEALLOCATION Create = *pData;
    D3DDDI_ALLOCATIONINFO *Info = Create.pAllocationInfo;
    D3DDDI_ALLOCATIONINFO2 *Info2 = NULL;
    NTSTATUS Status;
    UINT Count = 0;
    UINT Index;

    if (Info != NULL && Create.NumAllocations != 0)
    {
        Count = Create.NumAllocations;
        if ((SIZE_T)Count > MAXSIZE_T / sizeof(*Info2))
            return STATUS_INVALID_PARAMETER;
        Info2 = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Count * sizeof(*Info2));
        if (Info2 == NULL)
            return STATUS_NO_MEMORY;
        for (Index = 0; Index < Count; ++Index)
        {
            Info2[Index].hAllocation = Info[Index].hAllocation;
            Info2[Index].pSystemMem = Info[Index].pSystemMem;
            Info2[Index].pPrivateDriverData = Info[Index].pPrivateDriverData;
            Info2[Index].PrivateDriverDataSize = Info[Index].PrivateDriverDataSize;
            Info2[Index].VidPnSourceId = Info[Index].VidPnSourceId;
            Info2[Index].Flags.Value = Info[Index].Flags.Value;
        }
    }
    Create.pAllocationInfo2 = Info2;
    Status = NtGdiDdDDICreateAllocation(&Create);
    if (NT_SUCCESS(Status))
    {
        pData->hResource = Create.hResource;
        pData->hGlobalShare = Create.hGlobalShare;
        for (Index = 0; Index < Count; ++Index)
            Info[Index].hAllocation = Info2[Index].hAllocation;
    }
    if (Info2 != NULL)
        HeapFree(GetProcessHeap(), 0, Info2);
    return Status;
}

NTSTATUS
APIENTRY
D3DKMTOpenResource(
    _Inout_ D3DKMT_OPENRESOURCE *pData)
{
    D3DKMT_OPENRESOURCE Open;
    D3DDDI_OPENALLOCATIONINFO *Info;
    D3DDDI_OPENALLOCATIONINFO2 *Info2 = NULL;
    NTSTATUS Status;
    UINT Count = 0;
    UINT Index;

    if (pData == NULL)
        return STATUS_INVALID_PARAMETER;
    Open = *pData;
    Info = Open.pOpenAllocationInfo;
    if (Info != NULL && Open.NumAllocations != 0)
    {
        Count = Open.NumAllocations;
        if ((SIZE_T)Count > MAXSIZE_T / sizeof(*Info2))
            return STATUS_INVALID_PARAMETER;
        Info2 = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Count * sizeof(*Info2));
        if (Info2 == NULL)
            return STATUS_NO_MEMORY;
        for (Index = 0; Index < Count; ++Index)
        {
            Info2[Index].hAllocation = Info[Index].hAllocation;
            Info2[Index].pPrivateDriverData = Info[Index].pPrivateDriverData;
            Info2[Index].PrivateDriverDataSize = Info[Index].PrivateDriverDataSize;
        }
    }
    Open.pOpenAllocationInfo2 = Info2;
    Status = NtGdiDdDDIOpenResource(&Open);
    if (NT_SUCCESS(Status))
    {
        for (Index = 0; Index < Open.NumAllocations && Index < Count; ++Index)
        {
            Info[Index].hAllocation = Info2[Index].hAllocation;
            Info[Index].pPrivateDriverData = Info2[Index].pPrivateDriverData;
            Info[Index].PrivateDriverDataSize = Info2[Index].PrivateDriverDataSize;
        }
        Open.pOpenAllocationInfo = Info;
        *pData = Open;
    }
    if (Info2 != NULL)
        HeapFree(GetProcessHeap(), 0, Info2);
    return Status;
}

NTSTATUS
APIENTRY
D3DKMTCreateSynchronizationObject(
    _Inout_ D3DKMT_CREATESYNCHRONIZATIONOBJECT *pData)
{
    D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Create;
    NTSTATUS Status;

    C_ASSERT(sizeof(Create.Info.Reserved) >= sizeof(pData->Info.Reserved));

    if (pData == NULL)
        return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(&Create, sizeof(Create));
    Create.hDevice = pData->hDevice;
    Create.Info.Type = pData->Info.Type;
    RtlCopyMemory(&Create.Info.Reserved, &pData->Info.Reserved, sizeof(pData->Info.Reserved));
    Status = NtGdiDdDDICreateSynchronizationObject(&Create);
    if (NT_SUCCESS(Status))
        pData->hSyncObject = Create.hSyncObject;
    return Status;
}

NTSTATUS
APIENTRY
D3DKMTSignalSynchronizationObject(
    _In_ CONST D3DKMT_SIGNALSYNCHRONIZATIONOBJECT *pData)
{
    D3DKMT_SIGNALSYNCHRONIZATIONOBJECT2 Signal;

    C_ASSERT(sizeof(Signal.ObjectHandleArray) == sizeof(pData->ObjectHandleArray));

    if (pData == NULL)
        return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(&Signal, sizeof(Signal));
    Signal.hContext = pData->hContext;
    Signal.ObjectCount = pData->ObjectCount;
    RtlCopyMemory(Signal.ObjectHandleArray, pData->ObjectHandleArray, sizeof(Signal.ObjectHandleArray));
    Signal.Flags = pData->Flags;
    return NtGdiDdDDISignalSynchronizationObject(&Signal);
}

NTSTATUS
APIENTRY
D3DKMTWaitForSynchronizationObject(
    _In_ CONST D3DKMT_WAITFORSYNCHRONIZATIONOBJECT *pData)
{
    D3DKMT_WAITFORSYNCHRONIZATIONOBJECT2 Wait;

    C_ASSERT(sizeof(Wait.ObjectHandleArray) == sizeof(pData->ObjectHandleArray));

    if (pData == NULL)
        return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(&Wait, sizeof(Wait));
    Wait.hContext = pData->hContext;
    Wait.ObjectCount = pData->ObjectCount;
    RtlCopyMemory(Wait.ObjectHandleArray, pData->ObjectHandleArray, sizeof(Wait.ObjectHandleArray));
    return NtGdiDdDDIWaitForSynchronizationObject(&Wait);
}

NTSTATUS
APIENTRY
D3DKMTSetVidPnSourceOwner1(
    _In_ CONST D3DKMT_SETVIDPNSOURCEOWNER1 *pData)
{
    D3DKMT_SETVIDPNSOURCEOWNER2 Owner;

    RtlZeroMemory(&Owner, sizeof(Owner));
    Owner.Version1 = *pData;
    return NtGdiDdDDISetVidPnSourceOwner(&Owner);
}

/* EOF */
