/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test the allocations of dxgkrnl (R1)
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <windows.h>
#include <ntstatus.h>

/*
 * The structures of the D3DKMT interface come from the SDK (the same ones
 * that gdi32.dll uses), so that the layout of what crosses the syscall
 * boundary is the real and not a copy of it.
 */
#include <ddk/d3dkmthk.h>

typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateDevice)(D3DKMT_CREATEDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyDevice)(const D3DKMT_DESTROYDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateAllocation)(D3DKMT_CREATEALLOCATION *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyAllocation)(const D3DKMT_DESTROYALLOCATION *);
typedef NTSTATUS (WINAPI *PD3DKMTQueryAllocationResidency)(const D3DKMT_QUERYALLOCATIONRESIDENCY *);
typedef NTSTATUS (WINAPI *PD3DKMTSetAllocationPriority)(const D3DKMT_SETALLOCATIONPRIORITY *);
typedef NTSTATUS (WINAPI *PDDKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);

START_TEST(DxgkrnlAlloc)
{
    HMODULE hGdi32;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTCreateAllocation pCreateAllocation;
    PD3DKMTDestroyAllocation pDestroyAllocation;
    PD3DKMTQueryAllocationResidency pQueryAllocationResidency;
    PD3DKMTSetAllocationPriority pSetAllocationPriority;
    PDDKMTCloseAdapter pCloseAdapter;
    D3DKMT_OPENADAPTERFROMHDC FromHdc;
    D3DKMT_CREATEDEVICE CreateDevice;
    D3DKMT_DESTROYDEVICE DestroyDevice;
    D3DKMT_CLOSEADAPTER CloseAdapter;
    D3DKMT_CREATEALLOCATION CreateAllocation;
    D3DKMT_CREATESTANDARDALLOCATION StandardAllocation;
    D3DDDI_ALLOCATIONINFO AllocationInfo[2];
    D3DKMT_DESTROYALLOCATION DestroyAllocation;
    D3DKMT_QUERYALLOCATIONRESIDENCY QueryResidency;
    D3DKMT_ALLOCATIONRESIDENCYSTATUS ResidencyStatus[2];
    D3DKMT_SETALLOCATIONPRIORITY SetPriority;
    D3DKMT_HANDLE AllocationList[2];
    UINT Priorities[2];
    /* The memory of one of the allocations is the one of the test. */
    BYTE UserMemory[4096];
    HDC hDc;
    NTSTATUS Status;

    hGdi32 = GetModuleHandleW(L"gdi32.dll");
    ok(hGdi32 != NULL, "GetModuleHandleW(gdi32.dll) failed\n");
    if (!hGdi32)
        return;

    pOpenAdapterFromHdc =
        (PD3DKMTOpenAdapterFromHdc)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromHdc");
    pCreateDevice =
        (PD3DKMTCreateDevice)GetProcAddress(hGdi32, "D3DKMTCreateDevice");
    pDestroyDevice =
        (PD3DKMTDestroyDevice)GetProcAddress(hGdi32, "D3DKMTDestroyDevice");
    pCreateAllocation =
        (PD3DKMTCreateAllocation)GetProcAddress(hGdi32, "D3DKMTCreateAllocation");
    pDestroyAllocation =
        (PD3DKMTDestroyAllocation)GetProcAddress(hGdi32, "D3DKMTDestroyAllocation");
    pQueryAllocationResidency =
        (PD3DKMTQueryAllocationResidency)GetProcAddress(hGdi32, "D3DKMTQueryAllocationResidency");
    pSetAllocationPriority =
        (PD3DKMTSetAllocationPriority)GetProcAddress(hGdi32, "D3DKMTSetAllocationPriority");
    pCloseAdapter =
        (PDDKMTCloseAdapter)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");

    ok(pOpenAdapterFromHdc && pCreateDevice && pDestroyDevice &&
       pCreateAllocation && pDestroyAllocation && pQueryAllocationResidency &&
       pSetAllocationPriority && pCloseAdapter,
       "gdi32.dll does not export the D3DKMT calls of the allocations\n");
    if (!pOpenAdapterFromHdc || !pCreateDevice || !pDestroyDevice ||
        !pCreateAllocation || !pDestroyAllocation || !pQueryAllocationResidency ||
        !pSetAllocationPriority || !pCloseAdapter)
    {
        return;
    }

    hDc = GetDC(NULL);
    ok(hDc != NULL, "GetDC(NULL) failed with error %lu\n", GetLastError());
    if (!hDc)
        return;

    ZeroMemory(&FromHdc, sizeof(FromHdc));
    FromHdc.hDc = hDc;

    Status = pOpenAdapterFromHdc(&FromHdc);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTOpenAdapterFromHdc returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ReleaseDC(NULL, hDc);
        return;
    }

    /* The device: the allocations hang from it. */
    ZeroMemory(&CreateDevice, sizeof(CreateDevice));
    CreateDevice.hAdapter = FromHdc.hAdapter;

    Status = pCreateDevice(&CreateDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }

    /*
     * Two allocations of one resource: one with the memory of the test and
     * the other with the memory that the kernel reserves.
     */
    ZeroMemory(&StandardAllocation, sizeof(StandardAllocation));
    StandardAllocation.Type = D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP;
    StandardAllocation.ExistingHeapData.Size = sizeof(UserMemory);

    ZeroMemory(&AllocationInfo, sizeof(AllocationInfo));
    AllocationInfo[0].pSystemMem = UserMemory;
    AllocationInfo[1].pSystemMem = NULL;

    ZeroMemory(&CreateAllocation, sizeof(CreateAllocation));
    CreateAllocation.hDevice = CreateDevice.hDevice;
    CreateAllocation.hResource = 0;
    CreateAllocation.pStandardAllocation = &StandardAllocation;
    CreateAllocation.NumAllocations = 2;
    CreateAllocation.pAllocationInfo = AllocationInfo;
    CreateAllocation.Flags.CreateResource = 1;

    Status = pCreateAllocation(&CreateAllocation);
    if (Status == STATUS_NOT_SUPPORTED || Status == STATUS_PROCEDURE_NOT_FOUND)
    {
        /* Without dxgkrnl there are no allocations: the emulation of user
         * mode does not have them either. */
        skip("The allocations of dxgkrnl are not available on this system\n");
        goto CleanupDevice;
    }
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateAllocation returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
        goto CleanupDevice;

    ok(CreateAllocation.hResource != 0,
       "D3DKMTCreateAllocation returned an empty resource handle\n");
    ok(AllocationInfo[0].hAllocation != 0 &&
       AllocationInfo[1].hAllocation != 0,
       "D3DKMTCreateAllocation returned an empty allocation handle\n");
    ok(AllocationInfo[0].hAllocation != AllocationInfo[1].hAllocation,
       "The two allocations have the same handle\n");

    /*
     * Where are the allocations? In this path there is no video memory: they
     * are in the memory of the system.
     */
    AllocationList[0] = AllocationInfo[0].hAllocation;
    AllocationList[1] = AllocationInfo[1].hAllocation;

    ZeroMemory(&ResidencyStatus, sizeof(ResidencyStatus));
    ZeroMemory(&QueryResidency, sizeof(QueryResidency));
    QueryResidency.hDevice = CreateDevice.hDevice;
    QueryResidency.hResource = CreateAllocation.hResource;
    QueryResidency.phAllocationList = AllocationList;
    QueryResidency.AllocationCount = 2;
    QueryResidency.pResidencyStatus = ResidencyStatus;

    Status = pQueryAllocationResidency(&QueryResidency);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAllocationResidency returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(ResidencyStatus[0] == D3DKMT_ALLOCATIONRESIDENCYSTATUS_RESIDENTINSHAREDMEMORY,
       "The residency of the first allocation is %lu, expected %lu\n",
       (ULONG)ResidencyStatus[0],
       (ULONG)D3DKMT_ALLOCATIONRESIDENCYSTATUS_RESIDENTINSHAREDMEMORY);
    ok(ResidencyStatus[1] == D3DKMT_ALLOCATIONRESIDENCYSTATUS_RESIDENTINSHAREDMEMORY,
       "The residency of the second allocation is %lu, expected %lu\n",
       (ULONG)ResidencyStatus[1],
       (ULONG)D3DKMT_ALLOCATIONRESIDENCYSTATUS_RESIDENTINSHAREDMEMORY);

    /* The priority: there is no scheduler, but it has to be accepted. */
    Priorities[0] = 1;
    Priorities[1] = 2;

    ZeroMemory(&SetPriority, sizeof(SetPriority));
    SetPriority.hDevice = CreateDevice.hDevice;
    SetPriority.hResource = CreateAllocation.hResource;
    SetPriority.phAllocationList = AllocationList;
    SetPriority.AllocationCount = 2;
    SetPriority.pPriorities = Priorities;

    Status = pSetAllocationPriority(&SetPriority);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetAllocationPriority returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /* The allocations go back. */
    ZeroMemory(&DestroyAllocation, sizeof(DestroyAllocation));
    DestroyAllocation.hDevice = CreateDevice.hDevice;
    DestroyAllocation.hResource = CreateAllocation.hResource;
    DestroyAllocation.phAllocationList = AllocationList;
    DestroyAllocation.AllocationCount = 2;

    Status = pDestroyAllocation(&DestroyAllocation);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyAllocation returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /* The allocations that are gone are not usable any more. */
    ZeroMemory(&ResidencyStatus, sizeof(ResidencyStatus));
    ZeroMemory(&QueryResidency, sizeof(QueryResidency));
    QueryResidency.hDevice = CreateDevice.hDevice;
    QueryResidency.hResource = CreateAllocation.hResource;
    QueryResidency.phAllocationList = AllocationList;
    QueryResidency.AllocationCount = 2;
    QueryResidency.pResidencyStatus = ResidencyStatus;

    Status = pQueryAllocationResidency(&QueryResidency);
    ok(Status == STATUS_INVALID_HANDLE,
       "The residency of a destroyed allocation returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);

    /* The device goes away with what is left of it. */
    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;

    Status = pDestroyDevice(&DestroyDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;

    Status = pCloseAdapter(&CloseAdapter);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ReleaseDC(NULL, hDc);
    return;

CleanupDevice:

    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;
    pDestroyDevice(&DestroyDevice);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;
    pCloseAdapter(&CloseAdapter);

    ReleaseDC(NULL, hDc);
}
