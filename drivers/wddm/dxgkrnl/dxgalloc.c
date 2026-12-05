/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The allocations of dxgkrnl (R1)
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include "dxgkrnl.h"
#define NDEBUG
#include <debug.h>

/*
 * Las allocations (R1).
 *
 * Una allocation es un objeto del kernel con un handle tokenizado, como el
 * del adaptador y el del device: el llamante no puede usar ni cerrar nada que
 * no sea una allocation de este driver.
 *
 * Las allocations cuelgan de un recurso, y el recurso de un device (el
 * hResource solo vale dentro del device que lo creo). El recurso se crea
 * con las allocations y se va cuando se destruyen las suyas.
 *
 * Este camino es display-only: no hay memoria de video, asi que la memoria
 * de una allocation esta en la memoria del sistema (la que da el usuario o
 * la que reserva el kernel) y su residency lo dice con verdad: "resident in
 * shared memory" si tiene memoria, "not resident" si no la tiene. Los fences y
 * la paginacion son de las fases siguientes.
 */
static KSPIN_LOCK g_DxgkrnlAllocLock;

/*
 * La tabla de allocations y la de recursos (ver dxgkrnl.h).
 */
DXGKRNL_ALLOCATION_ENTRY DxgAllocations[DXGKRNL_MAX_ALLOCATIONS];
DXGKRNL_RESOURCE_ENTRY DxgResources[DXGKRNL_MAX_RESOURCES];

/*
 * DxgIntAllocationFind: la entrada de la tabla de un handle, o NULL cuando
 * el handle no es uno nuestro.
 */
PDXGKRNL_ALLOCATION_ENTRY
DxgIntAllocationFind(
    _In_ D3DKMT_HANDLE hAllocation)
{
    PDXGKRNL_ALLOCATION_ENTRY Allocation;
    ULONG Index;

    if ((hAllocation & 0xffff0000) != DXGKRNL_ALLOCATION_HANDLE_TAG)
        return NULL;

    Index = (hAllocation & 0x0000ffff) - 1;
    if (Index >= DXGKRNL_MAX_ALLOCATIONS)
        return NULL;

    Allocation = &DxgAllocations[Index];
    if (!Allocation->InUse)
        return NULL;

    return Allocation;
}

/*
 * DxgIntResourceFind: la entrada de la tabla de recursos de un handle, o
 * NULL cuando el handle no es uno nuestro.
 */
PDXGKRNL_RESOURCE_ENTRY
DxgIntResourceFind(
    _In_ D3DKMT_HANDLE hResource)
{
    PDXGKRNL_RESOURCE_ENTRY Resource;
    ULONG Index;

    if ((hResource & 0xffff0000) != DXGKRNL_RESOURCE_HANDLE_TAG)
        return NULL;

    Index = (hResource & 0x0000ffff) - 1;
    if (Index >= DXGKRNL_MAX_RESOURCES)
        return NULL;

    Resource = &DxgResources[Index];
    if (!Resource->InUse)
        return NULL;

    return Resource;
}

/*
 * DxgIntResourceCreate: un recurso nuevo del device. El handle se devuelve
 * en pResource.
 */
static
PDXGKRNL_RESOURCE_ENTRY
DxgIntResourceCreate(
    _In_ D3DKMT_HANDLE hDevice,
    _Out_ D3DKMT_HANDLE *pResource)
{
    PDXGKRNL_RESOURCE_ENTRY Resource;
    ULONG Index;
    KIRQL OldIrql;

    for (Index = 0; Index < DXGKRNL_MAX_RESOURCES; Index++)
    {
        Resource = &DxgResources[Index];

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);

        if (Resource->InUse)
        {
            KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
            continue;
        }

        Resource->InUse = TRUE;
        Resource->hDevice = hDevice;
        Resource->OwnerProcessId = PsGetCurrentProcessId();
        Resource->AllocationCount = 0;
        Resource->MiniportResource = NULL;
        Resource->hGlobalShare = 0;
        Resource->PrivateRuntimeData = NULL;
        Resource->PrivateRuntimeDataSize = 0;
        Resource->ResourcePrivateDriverData = NULL;
        Resource->ResourcePrivateDriverDataSize = 0;

        KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);

        *pResource = DXGKRNL_RESOURCE_HANDLE_TAG | (Index + 1);

        return Resource;
    }

    return NULL;
}

/*
 * DxgIntAllocationFree: la allocation se va: su memoria (si la reservo el
 * kernel) se libera y el slot vuelve a la tabla.
 */
static
NTSTATUS
DxgIntAllocationFree(
    _In_opt_ PDXGKRNL_DEVICE_ENTRY Device,
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY Allocation,
    _In_opt_ PVOID MiniportResource,
    _In_ BOOLEAN DestroyResource)
{
    PVOID pMemory = NULL;
    KIRQL OldIrql;
    NTSTATUS Status;

    Status = DxgWddmDestroyAllocation(Device, Allocation, MiniportResource, DestroyResource);
    if (!NT_SUCCESS(Status))
        return Status;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);

    if (!Allocation->bUserMemory)
        pMemory = Allocation->pMemory;

    Allocation->pMemory = NULL;
    Allocation->InUse = FALSE;

    KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);

    if (pMemory)
        ExFreePoolWithTag(pMemory, 'dXaM');
    return STATUS_SUCCESS;
}

/*
 * DxgIntCreateAllocation: las allocations de un recurso del device.
 *
 * El kernel reserva la memoria de las allocations que no traen memoria del
 * usuario (el tamano lo dice la allocation estandar) y devuelve los handles
 * en el array de la peticion.
 */
NTSTATUS
DxgIntCreateAllocation(
    _Inout_ D3DKMT_CREATEALLOCATION *pCreateAllocation)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_RESOURCE_ENTRY Resource;
    D3DKMT_HANDLE hResource = 0;
    SIZE_T Size = 0;
    PDXGKRNL_ALLOCATION_ENTRY CreatedEntries[DXGKRNL_MAX_ALLOCS_PER_CREATE];
    ULONG Index;
    ULONG Created = 0;
    BOOLEAN bNewResource = FALSE;
    NTSTATUS Status = STATUS_SUCCESS;
    KIRQL OldIrql;

    if (!pCreateAllocation)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pCreateAllocation->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    if (pCreateAllocation->NumAllocations == 0 ||
        pCreateAllocation->NumAllocations > DXGKRNL_MAX_ALLOCS_PER_CREATE)
    {
        return STATUS_INVALID_PARAMETER;
    }

    if (!pCreateAllocation->pAllocationInfo)
        return STATUS_INVALID_PARAMETER;

    /*
     * El tamano de la memoria lo dice la allocation estandar del tipo
     * EXISTINGHEAP. Sin ese tamano la allocation se queda sin memoria (la
     * de video no existe en este camino).
     */
    if (pCreateAllocation->pStandardAllocation &&
        pCreateAllocation->pStandardAllocation->Type ==
            D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP)
    {
        Size = (SIZE_T)pCreateAllocation->pStandardAllocation->ExistingHeapData.Size;
    }

    /*
     * El recurso: si no viene, se crea uno del device; si viene, tiene que
     * ser un recurso de ese mismo device.
     */
    if (pCreateAllocation->hResource == 0)
    {
        Resource = DxgIntResourceCreate(pCreateAllocation->hDevice, &hResource);
        if (!Resource)
            return STATUS_INSUFFICIENT_RESOURCES;

        bNewResource = TRUE;
    }
    else
    {
        Resource = DxgIntResourceFind(pCreateAllocation->hResource);
        if (!Resource || Resource->hDevice != pCreateAllocation->hDevice)
            return STATUS_INVALID_HANDLE;
        if (Resource->OwnerProcessId != PsGetCurrentProcessId())
            return STATUS_INVALID_HANDLE;

        hResource = pCreateAllocation->hResource;
    }

    for (Index = 0; Index < pCreateAllocation->NumAllocations; Index++)
    {
        D3DDDI_ALLOCATIONINFO *Info = &pCreateAllocation->pAllocationInfo[Index];
        PDXGKRNL_ALLOCATION_ENTRY Allocation = NULL;
        PVOID pMemory = NULL;
        ULONG Slot;

        if (Info->pSystemMem)
        {
            /* La memoria es del usuario: no se toca. */
            pMemory = (PVOID)(ULONG_PTR)Info->pSystemMem;
        }
        else if (Size > 0)
        {
            /* La memoria la reserva el kernel. */
            pMemory = ExAllocatePoolWithTag(NonPagedPool, Size, 'dXaM');
            if (!pMemory)
            {
                Status = STATUS_INSUFFICIENT_RESOURCES;
                break;
            }
        }

        for (Slot = 0; Slot < DXGKRNL_MAX_ALLOCATIONS; Slot++)
        {
            PDXGKRNL_ALLOCATION_ENTRY Candidate = &DxgAllocations[Slot];

            KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
            KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);

            if (Candidate->InUse)
            {
                KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
                continue;
            }

            Candidate->InUse = TRUE;
            Candidate->hAdapter = Device->hAdapter;
            Candidate->hDevice = pCreateAllocation->hDevice;
            Candidate->hResource = hResource;
            Candidate->OwnerProcessId = PsGetCurrentProcessId();
            Candidate->Size = Size;
            Candidate->pMemory = pMemory;
            Candidate->bUserMemory = (Info->pSystemMem != NULL);
            Candidate->MdlLocked = FALSE;
            Candidate->VidPnSourceId = Info->VidPnSourceId;
            Candidate->Flags = Info->Flags.Value;
            Candidate->Priority = 0;
            Candidate->MiniportAllocation = NULL;
            Candidate->MiniportDeviceAllocation = NULL;
            Candidate->MiniportResource = NULL;
            Candidate->MiniportOsHandle = 0;
            Candidate->SegmentId = 0;
            Candidate->SegmentAddress = 0;
            Candidate->SegmentReservedSize = 0;
            Candidate->GpuVirtualAddress = 0;
            Candidate->BackingMdl = NULL;
            Candidate->PagesFromMdl = FALSE;
            Candidate->WriteCombined = FALSE;
            Candidate->UserLockAddress = NULL;
            Candidate->Locked = FALSE;
            Candidate->PrivateDriverData = NULL;
            Candidate->PrivateDriverDataSize = 0;

            KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);

            Allocation = Candidate;
            break;
        }

        if (!Allocation)
        {
            if (pMemory && !Info->pSystemMem)
                ExFreePoolWithTag(pMemory, 'dXaM');
            Status = STATUS_INSUFFICIENT_RESOURCES;
            break;
        }

        Info->hAllocation = DXGKRNL_ALLOCATION_HANDLE_TAG | (Slot + 1);
        CreatedEntries[Created] = Allocation;
        Created++;
    }

    if (Status == STATUS_SUCCESS && DxgkMiniportIsWddm())
    {
        Status = DxgWddmCreateAllocation(Device, Resource, pCreateAllocation, CreatedEntries);
    }

    if (Status == STATUS_SUCCESS)
    {
        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);
        Resource->AllocationCount += Created;
        if (pCreateAllocation->Flags.CreateShared && !Resource->hGlobalShare)
            Resource->hGlobalShare = hResource;
        KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);

        pCreateAllocation->hResource = hResource;
        pCreateAllocation->hGlobalShare = pCreateAllocation->Flags.CreateShared ? Resource->hGlobalShare : 0;
    }
    else
    {
        BOOLEAN AllFreed = TRUE;

        for (Index = 0; Index < Created; Index++)
        {
            PDXGKRNL_ALLOCATION_ENTRY Allocation;

            Allocation = DxgIntAllocationFind(pCreateAllocation->pAllocationInfo[Index].hAllocation);
            if (Allocation)
            {
                NTSTATUS FreeStatus = DxgIntAllocationFree(Device, Allocation, Resource->MiniportResource, FALSE);
                if (!NT_SUCCESS(FreeStatus))
                {
                    AllFreed = FALSE;
                    DPRINT1("DxgKrnl: CreateAllocation rollback fallo liberando alloc 0x%lx: 0x%lx; recurso conservado\n",
                            (ULONG)pCreateAllocation->pAllocationInfo[Index].hAllocation,
                            (ULONG)FreeStatus);
                }
            }
        }

        if (bNewResource && AllFreed)
        {
            KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
            KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);
            Resource->InUse = FALSE;
            KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
        }
    }

    return Status;
}

/*
 * DxgIntDestroyAllocation: las allocations se van. Cuando un recurso se queda
 * sin allocations, el recurso se va tambien.
 */
NTSTATUS
DxgIntDestroyAllocation(
    _In_ const D3DKMT_DESTROYALLOCATION *pDestroyAllocation)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_RESOURCE_ENTRY Resource;
    ULONG Index;
    ULONG Destroyed = 0;
    NTSTATUS Status;

    if (!pDestroyAllocation)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pDestroyAllocation->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    if (pDestroyAllocation->AllocationCount > DXGKRNL_MAX_ALLOCATIONS)
        return STATUS_INVALID_PARAMETER;

    if (pDestroyAllocation->AllocationCount == 0)
    {
        KIRQL OldIrql;

        if (!DxgkMiniportIsWddm() || !pDestroyAllocation->hResource)
            return STATUS_INVALID_PARAMETER;

        Resource = DxgIntResourceFind(pDestroyAllocation->hResource);
        if (!Resource || Resource->hDevice != pDestroyAllocation->hDevice)
            return STATUS_INVALID_HANDLE;

        for (Index = 0; Index < DXGKRNL_MAX_ALLOCATIONS; Index++)
        {
            PDXGKRNL_ALLOCATION_ENTRY Allocation = &DxgAllocations[Index];
            if (Allocation->InUse &&
                Allocation->hDevice == pDestroyAllocation->hDevice &&
                Allocation->hResource == pDestroyAllocation->hResource &&
                Allocation->OwnerProcessId == PsGetCurrentProcessId())
            {
                Status = DxgIntAllocationFree(Device, Allocation,
                                              Resource->MiniportResource, FALSE);
                if (!NT_SUCCESS(Status))
                    return Status;
            }
        }

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);
        Resource->AllocationCount = 0;
        Resource->MiniportResource = NULL;
        Resource->hGlobalShare = 0;
        Resource->InUse = FALSE;
        KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
        return STATUS_SUCCESS;
    }

    if (!pDestroyAllocation->phAllocationList)
        return STATUS_INVALID_PARAMETER;

    if (pDestroyAllocation->hResource != 0)
    {
        Resource = DxgIntResourceFind(pDestroyAllocation->hResource);
        if (!Resource || Resource->hDevice != pDestroyAllocation->hDevice)
            return STATUS_INVALID_HANDLE;
    }
    else if (DxgkMiniportIsWddm())
    {
        Resource = NULL;
    }
    else
    {
        return STATUS_INVALID_HANDLE;
    }

    for (Index = 0; Index < pDestroyAllocation->AllocationCount; Index++)
    {
        PDXGKRNL_ALLOCATION_ENTRY Allocation;
        PDXGKRNL_RESOURCE_ENTRY AllocRes;

        Allocation = DxgIntAllocationFind(pDestroyAllocation->phAllocationList[Index]);
        if (!Allocation)
            return STATUS_INVALID_HANDLE;

        if (Allocation->hDevice != pDestroyAllocation->hDevice ||
            (Resource && Allocation->hResource != pDestroyAllocation->hResource))
        {
            return STATUS_INVALID_HANDLE;
        }

        if (Allocation->OwnerProcessId != PsGetCurrentProcessId())
            return STATUS_INVALID_HANDLE;

        AllocRes = Resource ? Resource : DxgIntResourceFind(Allocation->hResource);
        Status = DxgIntAllocationFree(Device,
                                      Allocation,
                                      AllocRes ? AllocRes->MiniportResource : NULL,
                                      (AllocRes != NULL &&
                                       Index + 1 == pDestroyAllocation->AllocationCount &&
                                       AllocRes->AllocationCount <= pDestroyAllocation->AllocationCount));
        if (!NT_SUCCESS(Status))
            return Status;
        if (!Resource && AllocRes)
        {
            KIRQL OldIrql;
            KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
            KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);
            if (AllocRes->AllocationCount > 0)
                AllocRes->AllocationCount--;
            if (AllocRes->AllocationCount == 0)
                AllocRes->InUse = FALSE;
            KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
        }
        Destroyed++;
    }

    if (Resource && Destroyed > 0)
    {
        KIRQL OldIrql;

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);

        if (Resource->AllocationCount >= Destroyed)
            Resource->AllocationCount -= Destroyed;
        else
            Resource->AllocationCount = 0;

        /* El recurso se va cuando ya no tiene allocations. */
        if (Resource->AllocationCount == 0)
            Resource->InUse = FALSE;

        KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
    }

    return STATUS_SUCCESS;
}

/*
 * DxgIntSetAllocationPriority: la prioridad de las allocations. En este
 * camino no hay scheduler, asi que la prioridad se guarda y se devuelve.
 */
NTSTATUS
DxgIntSetAllocationPriority(
    _In_ const D3DKMT_SETALLOCATIONPRIORITY *pSetAllocationPriority)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_RESOURCE_ENTRY Resource;
    ULONG Index;
    KIRQL OldIrql;

    if (!pSetAllocationPriority)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pSetAllocationPriority->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    if (pSetAllocationPriority->AllocationCount == 0 ||
        pSetAllocationPriority->AllocationCount > DXGKRNL_MAX_ALLOCATIONS)
    {
        return STATUS_INVALID_PARAMETER;
    }

    if (!pSetAllocationPriority->phAllocationList ||
        !pSetAllocationPriority->pPriorities)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Resource = DxgIntResourceFind(pSetAllocationPriority->hResource);
    if (!Resource || Resource->hDevice != pSetAllocationPriority->hDevice)
        return STATUS_INVALID_HANDLE;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);

    for (Index = 0; Index < pSetAllocationPriority->AllocationCount; Index++)
    {
        PDXGKRNL_ALLOCATION_ENTRY Allocation;

        Allocation = DxgIntAllocationFind(pSetAllocationPriority->phAllocationList[Index]);
        if (!Allocation ||
            Allocation->hDevice != pSetAllocationPriority->hDevice ||
            Allocation->hResource != pSetAllocationPriority->hResource ||
            Allocation->OwnerProcessId != PsGetCurrentProcessId())
        {
            KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
            return STATUS_INVALID_HANDLE;
        }

        Allocation->Priority = pSetAllocationPriority->pPriorities[Index];
    }

    KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);

    return STATUS_SUCCESS;
}

/*
 * DxgIntQueryAllocationResidency: donde esta cada allocation. En este
 * camino no hay memoria de video: las que tienen memoria estan en la del
 * sistema y las que no tienen memoria no estan residentes en ninguna parte.
 */
NTSTATUS
DxgIntQueryAllocationResidency(
    _In_ const D3DKMT_QUERYALLOCATIONRESIDENCY *pQueryAllocationResidency)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_RESOURCE_ENTRY Resource;
    ULONG Index;
    KIRQL OldIrql;

    if (!pQueryAllocationResidency)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pQueryAllocationResidency->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    if (pQueryAllocationResidency->AllocationCount == 0 ||
        pQueryAllocationResidency->AllocationCount > DXGKRNL_MAX_ALLOCATIONS)
    {
        return STATUS_INVALID_PARAMETER;
    }

    if (!pQueryAllocationResidency->phAllocationList ||
        !pQueryAllocationResidency->pResidencyStatus)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Resource = DxgIntResourceFind(pQueryAllocationResidency->hResource);
    if (!Resource || Resource->hDevice != pQueryAllocationResidency->hDevice)
        return STATUS_INVALID_HANDLE;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);

    for (Index = 0; Index < pQueryAllocationResidency->AllocationCount; Index++)
    {
        PDXGKRNL_ALLOCATION_ENTRY Allocation;

        Allocation = DxgIntAllocationFind(pQueryAllocationResidency->phAllocationList[Index]);
        if (!Allocation ||
            Allocation->hDevice != pQueryAllocationResidency->hDevice ||
            Allocation->hResource != pQueryAllocationResidency->hResource ||
            Allocation->OwnerProcessId != PsGetCurrentProcessId())
        {
            KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
            return STATUS_INVALID_HANDLE;
        }

        if (Allocation->SegmentId == 2)
        {
            pQueryAllocationResidency->pResidencyStatus[Index] =
                D3DKMT_ALLOCATIONRESIDENCYSTATUS_RESIDENTINGPUMEMORY;
        }
        else if (Allocation->SegmentId == 1 || Allocation->pMemory)
        {
            pQueryAllocationResidency->pResidencyStatus[Index] =
                D3DKMT_ALLOCATIONRESIDENCYSTATUS_RESIDENTINSHAREDMEMORY;
        }
        else
        {
            pQueryAllocationResidency->pResidencyStatus[Index] =
                D3DKMT_ALLOCATIONRESIDENCYSTATUS_NOTRESIDENT;
        }
    }

    KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);

    return STATUS_SUCCESS;
}

/*
 * DxgIntDestroyDeviceAllocations: las allocations y los recursos del device
 * se van con el.
 */
VOID
DxgIntDestroyDeviceAllocations(
    _In_ D3DKMT_HANDLE hDevice)
{
    DXGKRNL_DEVICE_ENTRY *Device = DxgIntFindDevice(hDevice);
    KIRQL OldIrql;
    ULONG Index;

    for (Index = 0; Index < DXGKRNL_MAX_ALLOCATIONS; Index++)
    {
        PDXGKRNL_ALLOCATION_ENTRY Allocation = &DxgAllocations[Index];

        if (Allocation->InUse && Allocation->hDevice == hDevice)
        {
            NTSTATUS FreeStatus = DxgIntAllocationFree(Device, Allocation, NULL, FALSE);
            if (!NT_SUCCESS(FreeStatus))
            {
                DPRINT1("DxgKrnl: DestroyDeviceAllocations alloc idx=%lu fallo 0x%lx; recurso 0x%lx conservado\n",
                        Index, (ULONG)FreeStatus, (ULONG)Allocation->hResource);
            }
        }
    }

    for (Index = 0; Index < DXGKRNL_MAX_RESOURCES; Index++)
    {
        PDXGKRNL_RESOURCE_ENTRY Resource = &DxgResources[Index];
        D3DKMT_HANDLE hResource = DXGKRNL_RESOURCE_HANDLE_TAG | (Index + 1);
        BOOLEAN HasSurvivingAlloc = FALSE;
        ULONG AllocIndex;

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlAllocLock);

        if (Resource->InUse && Resource->hDevice == hDevice)
        {
            for (AllocIndex = 0; AllocIndex < DXGKRNL_MAX_ALLOCATIONS; AllocIndex++)
            {
                if (DxgAllocations[AllocIndex].InUse &&
                    DxgAllocations[AllocIndex].hDevice == hDevice &&
                    DxgAllocations[AllocIndex].hResource == hResource)
                {
                    HasSurvivingAlloc = TRUE;
                    break;
                }
            }

            if (!HasSurvivingAlloc)
            {
                Resource->MiniportResource = NULL;
                Resource->hGlobalShare = 0;
                Resource->InUse = FALSE;
            }
        }

        KeReleaseSpinLock(&g_DxgkrnlAllocLock, OldIrql);
    }
}

NTSTATUS
DxgIntLock(
    _Inout_ D3DKMT_LOCK *pLock)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_ALLOCATION_ENTRY Allocation;

    if (!pLock)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    Device = DxgIntFindDevice(pLock->hDevice);
    if (!Device || Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Allocation = DxgIntAllocationFind(pLock->hAllocation);
    if (!Allocation ||
        Allocation->hDevice != pLock->hDevice ||
        Allocation->OwnerProcessId != PsGetCurrentProcessId())
    {
        return STATUS_INVALID_HANDLE;
    }

    return DxgWddmLockAllocation(Allocation, pLock);
}

NTSTATUS
DxgIntUnlock(
    _In_ const D3DKMT_UNLOCK *pUnlock)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    const D3DKMT_HANDLE *Handles;
    ULONG Index;

    if (!pUnlock)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    Device = DxgIntFindDevice(pUnlock->hDevice);
    if (!Device || Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    if (pUnlock->NumAllocations == 0 || pUnlock->NumAllocations > DXGKRNL_MAX_ALLOCATIONS)
        return STATUS_INVALID_PARAMETER;

    Handles = (const D3DKMT_HANDLE *)(ULONG_PTR)pUnlock->phAllocations;
    if (!Handles)
        return STATUS_INVALID_PARAMETER;

    for (Index = 0; Index < pUnlock->NumAllocations; Index++)
    {
        PDXGKRNL_ALLOCATION_ENTRY Allocation = DxgIntAllocationFind(Handles[Index]);
        if (!Allocation ||
            Allocation->hDevice != pUnlock->hDevice ||
            Allocation->OwnerProcessId != PsGetCurrentProcessId())
        {
            return STATUS_INVALID_HANDLE;
        }
        DxgWddmUnlockAllocation(Allocation);
    }

    return STATUS_SUCCESS;
}

NTSTATUS
DxgIntQueryResourceInfo(
    _Inout_ D3DKMT_QUERYRESOURCEINFO *pQueryResourceInfo)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_RESOURCE_ENTRY Resource;

    if (!pQueryResourceInfo)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    Device = DxgIntFindDevice(pQueryResourceInfo->hDevice);
    if (!Device || Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Resource = DxgIntResourceFind(pQueryResourceInfo->hGlobalShare);
    if (!Resource || Resource->hGlobalShare != pQueryResourceInfo->hGlobalShare)
        return STATUS_INVALID_HANDLE;

    pQueryResourceInfo->NumAllocations = Resource->AllocationCount;
    pQueryResourceInfo->PrivateRuntimeDataSize = Resource->PrivateRuntimeDataSize;
    pQueryResourceInfo->ResourcePrivateDriverDataSize = Resource->ResourcePrivateDriverDataSize;
    pQueryResourceInfo->TotalPrivateDriverDataSize = 0;
    return STATUS_SUCCESS;
}

NTSTATUS
DxgIntOpenResource(
    _Inout_ D3DKMT_OPENRESOURCE *pOpenResource)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_RESOURCE_ENTRY SharedRes;

    if (!pOpenResource)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    Device = DxgIntFindDevice(pOpenResource->hDevice);
    if (!Device || Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    SharedRes = DxgIntResourceFind(pOpenResource->hGlobalShare);
    if (!SharedRes || SharedRes->hGlobalShare != pOpenResource->hGlobalShare)
        return STATUS_INVALID_HANDLE;

    pOpenResource->hResource = pOpenResource->hGlobalShare;
    return STATUS_SUCCESS;
}
