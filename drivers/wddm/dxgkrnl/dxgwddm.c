#include "dxgkrnl.h"
#include <ntifs.h>
#include <ntstrsafe.h>
#include <pseh/pseh2.h>
#include <reactos/rddm/dxgcompositor.h>
#include <debug.h>

#define WDDM_TAG 'dwXD'

typedef NTSTATUS (NTAPI *WDDM_DDI)(PVOID Context, PVOID Argument);
typedef NTSTATUS (NTAPI *WDDM_DDI_1)(PVOID Handle);

#if !defined(_AMD64_)
#include <pshpack4.h>
#endif
typedef struct _WDDM_ARG_QUERYADAPTERINFO
{
    ULONG Type;
    PVOID pInputData;
    ULONG InputDataSize;
    PVOID pOutputData;
    ULONG OutputDataSize;
} WDDM_ARG_QUERYADAPTERINFO;

typedef struct _WDDM_QUERYSEGMENTOUT
{
    ULONG NbSegment;
    PVOID pSegmentDescriptor;
    ULONG PagingBufferSegmentId;
    ULONG PagingBufferSize;
    ULONG PagingBufferPrivateDataSize;
} WDDM_QUERYSEGMENTOUT;

typedef struct _WDDM_ARG_CREATEDEVICE
{
    PVOID hDevice;
    union
    {
        ULONG Flags;
        PVOID pInfo;
    };
} WDDM_ARG_CREATEDEVICE;

typedef struct _WDDM_ARG_CREATECONTEXT
{
    PVOID hContext;
    ULONG NodeOrdinal;
    ULONG EngineAffinity;
    ULONG Flags;
    PVOID pPrivateDriverData;
    ULONG PrivateDriverDataSize;
    ULONG DmaBufferSize;
    ULONG DmaBufferSegmentSet;
    ULONG DmaBufferPrivateDataSize;
    ULONG AllocationListSize;
    ULONG PatchLocationListSize;
    ULONG DmaBufferAllocationGroup;
} WDDM_ARG_CREATECONTEXT;

typedef struct _WDDM_ARG_DESTROYALLOCATION
{
    ULONG NumAllocations;
    const PVOID *pAllocationList;
    PVOID hResource;
    ULONG Flags;
} WDDM_ARG_DESTROYALLOCATION;

typedef struct _WDDM_OPENALLOCATIONINFO
{
    PVOID hAllocation;
    PVOID pPrivateDriverData;
    ULONG PrivateDriverDataSize;
    PVOID hDeviceSpecificAllocation;
} WDDM_OPENALLOCATIONINFO;

typedef struct _WDDM_ARG_OPENALLOCATION
{
    ULONG NumAllocations;
    WDDM_OPENALLOCATIONINFO *pOpenAllocation;
    PVOID pPrivateDriverData;
    ULONG PrivateDriverSize;
    ULONG Flags;
    ULONG SubresourceIndex;
    SIZE_T SubresourceOffset;
    ULONG Pitch;
} WDDM_ARG_OPENALLOCATION;

typedef struct _WDDM_ARG_CLOSEALLOCATION
{
    ULONG NumAllocations;
    const PVOID *pOpenHandleList;
} WDDM_ARG_CLOSEALLOCATION;

typedef struct _WDDM_ARG_GETSTANDARDALLOCATION
{
    ULONG StandardAllocationType;
    PVOID pData;
    PVOID pAllocationPrivateDriverData;
    ULONG AllocationPrivateDriverDataSize;
    PVOID pResourcePrivateDriverData;
    ULONG ResourcePrivateDriverDataSize;
} WDDM_ARG_GETSTANDARDALLOCATION;

typedef struct _WDDM_ARG_ESCAPE
{
    PVOID hDevice;
    ULONG Flags;
    PVOID pPrivateDriverData;
    ULONG PrivateDriverDataSize;
    PVOID hContext;
} WDDM_ARG_ESCAPE;
#if !defined(_AMD64_)
#include <poppack.h>
#endif

typedef struct _WDDM_ALLOCATIONLIST
{
    PVOID hDeviceSpecificAllocation;
    struct
    {
        UINT WriteOperation : 1;
        UINT SegmentId : 5;
        UINT Reserved : 26;
    };
    ULONGLONG PhysicalAddress;
} WDDM_ALLOCATIONLIST;

typedef struct _WDDM_ARG_RENDER
{
    const VOID *pCommand;
    UINT CommandLength;
    PVOID pDmaBuffer;
    UINT DmaSize;
    PVOID pDmaBufferPrivateData;
    UINT DmaBufferPrivateDataSize;
    WDDM_ALLOCATIONLIST *pAllocationList;
    UINT AllocationListSize;
    D3DDDI_PATCHLOCATIONLIST *pPatchLocationListIn;
    UINT PatchLocationListInSize;
    D3DDDI_PATCHLOCATIONLIST *pPatchLocationListOut;
    UINT PatchLocationListOutSize;
    UINT MultipassOffset;
    UINT DmaBufferSegmentId;
    ULONGLONG DmaBufferPhysicalAddress;
} WDDM_ARG_RENDER;

typedef struct _WDDM_ARG_PATCH
{
    PVOID hContext;
    UINT DmaBufferSegmentId;
    ULONGLONG DmaBufferPhysicalAddress;
    PVOID pDmaBuffer;
    UINT DmaBufferSize;
    UINT DmaBufferSubmissionStartOffset;
    UINT DmaBufferSubmissionEndOffset;
    PVOID pDmaBufferPrivateData;
    UINT DmaBufferPrivateDataSize;
    UINT DmaBufferPrivateDataSubmissionStartOffset;
    UINT DmaBufferPrivateDataSubmissionEndOffset;
    const WDDM_ALLOCATIONLIST *pAllocationList;
    UINT AllocationListSize;
    const D3DDDI_PATCHLOCATIONLIST *pPatchLocationList;
    UINT PatchLocationListSize;
    UINT PatchLocationListSubmissionStart;
    UINT PatchLocationListSubmissionLength;
    UINT SubmissionFenceId;
    UINT Flags;
    UINT EngineOrdinal;
} WDDM_ARG_PATCH;

typedef struct _WDDM_ARG_SUBMITCOMMAND
{
    PVOID hContext;
    ULONG DmaBufferSegmentId;
    ULONGLONG DmaBufferPhysicalAddress;
    ULONG DmaBufferSize;
    ULONG DmaBufferSubmissionStartOffset;
    ULONG DmaBufferSubmissionEndOffset;
    PVOID pDmaBufferPrivateData;
    ULONG DmaBufferPrivateDataSize;
    ULONG DmaBufferPrivateDataSubmissionStartOffset;
    ULONG DmaBufferPrivateDataSubmissionEndOffset;
    ULONG SubmissionFenceId;
    ULONG VidPnSourceId;
    ULONG FlipInterval;
    ULONG Flags;
    ULONG EngineOrdinal;
    ULONGLONG DmaBufferVirtualAddress;
    ULONG NodeOrdinal;
} WDDM_ARG_SUBMITCOMMAND;

typedef struct _WDDM_ARG_PRESENT
{
    PVOID pDmaBuffer;
    UINT DmaSize;
    PVOID pDmaBufferPrivateData;
    UINT DmaBufferPrivateDataSize;
    WDDM_ALLOCATIONLIST *pAllocationList;
    D3DDDI_PATCHLOCATIONLIST *pPatchLocationListOut;
    UINT PatchLocationListOutSize;
    UINT MultipassOffset;
    UINT Color;
    RECT DstRect;
    RECT SrcRect;
    UINT SubRectCnt;
    const RECT *pDstSubRects;
    UINT FlipInterval;
    UINT Flags;
    UINT DmaBufferSegmentId;
    ULONGLONG DmaBufferPhysicalAddress;
    UINT Reserved;
} WDDM_ARG_PRESENT;

#if defined(_AMD64_)
C_ASSERT(FIELD_OFFSET(WDDM_ALLOCATIONLIST, PhysicalAddress) == 0x10);
C_ASSERT(sizeof(WDDM_ALLOCATIONLIST) == 0x18);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_RENDER, DmaBufferPhysicalAddress) == 0x68);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PATCH, DmaBufferPhysicalAddress) == 0x10);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PATCH, SubmissionFenceId) == 0x6C);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_SUBMITCOMMAND, SubmissionFenceId) == 0x3C);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_SUBMITCOMMAND, NodeOrdinal) == 0x58);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PRESENT, DmaBufferPhysicalAddress) == 0x78);
C_ASSERT(sizeof(WDDM_ARG_GETSTANDARDALLOCATION) == 0x30);
#else
C_ASSERT(FIELD_OFFSET(WDDM_ALLOCATIONLIST, PhysicalAddress) == 0x08);
C_ASSERT(sizeof(WDDM_ALLOCATIONLIST) == 0x10);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_RENDER, DmaBufferPhysicalAddress) == 0x38);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PATCH, DmaBufferPhysicalAddress) == 0x08);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PATCH, SubmissionFenceId) == 0x48);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_SUBMITCOMMAND, SubmissionFenceId) == 0x2C);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_SUBMITCOMMAND, NodeOrdinal) == 0x48);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PRESENT, DmaBufferPhysicalAddress) == 0x58);
C_ASSERT(sizeof(WDDM_ARG_GETSTANDARDALLOCATION) == 0x18);
#endif

#define WDDM_APERTURE_SEGMENT   1
#define WDDM_VRAM_SEGMENT       2
#define WDDM_APERTURE_GPU_BASE  0x110000000ULL
#define WDDM_VRAM_GPU_BASE      0x050000000ULL
#define WDDM_APERTURE_START     0x01000000ULL
#define WDDM_APERTURE_LIMIT     0x40000000ULL
#define WDDM_VRAM_START         0x01000000ULL
#define WDDM_VRAM_LIMIT         0x08000000ULL
#define WDDM_VRAM_MAX_LIMIT     0x70000000ULL
#define WDDM_FREE_RANGE_MAX     1024

typedef struct _WDDM_FREE_RANGE
{
    ULONGLONG Base;
    ULONGLONG Size;
} WDDM_FREE_RANGE;

typedef struct _WDDM_RANGE_POOL
{
    ULONGLONG Start;
    ULONGLONG Limit;
    ULONGLONG Cursor;
    ULONG FreeCount;
    WDDM_FREE_RANGE Free[WDDM_FREE_RANGE_MAX];
} WDDM_RANGE_POOL;

static WDDM_RANGE_POOL g_WddmAperturePool = {
    WDDM_APERTURE_START, WDDM_APERTURE_LIMIT, WDDM_APERTURE_START, 0
};
static WDDM_RANGE_POOL g_WddmVramPool = {
    WDDM_VRAM_START, WDDM_VRAM_LIMIT, WDDM_VRAM_START, 0
};
static volatile LONG g_WddmRangeFailLog = 0;
static LONG g_WddmNodeFence[DXGK_MAX_NODES];
static KMUTEX g_WddmSubmissionMutex;
static volatile LONG g_WddmSubmissionMutexState;

VOID
DxgWddmLockSubmission(VOID)
{
    if (InterlockedCompareExchange(&g_WddmSubmissionMutexState, 1, 0) == 0)
    {
        KeInitializeMutex(&g_WddmSubmissionMutex, 0);
        InterlockedExchange(&g_WddmSubmissionMutexState, 2);
    }
    while (InterlockedCompareExchange(&g_WddmSubmissionMutexState, 0, 0) != 2)
        YieldProcessor();
    KeWaitForSingleObject(&g_WddmSubmissionMutex, Executive, KernelMode, FALSE, NULL);
}

VOID
DxgWddmUnlockSubmission(VOID)
{
    KeReleaseMutex(&g_WddmSubmissionMutex, FALSE);
}

ULONG
DxgWddmNextSubmissionFence(
    _In_ ULONG NodeOrdinal)
{
    ULONG Slot = (NodeOrdinal < DXGK_MAX_NODES) ? NodeOrdinal : 0;
    return (ULONG)InterlockedIncrement(&g_WddmNodeFence[Slot]);
}

VOID
DxgWddmRollbackSubmissionFence(
    _In_ ULONG NodeOrdinal,
    _In_ ULONG FenceId)
{
    ULONG Slot = (NodeOrdinal < DXGK_MAX_NODES) ? NodeOrdinal : 0;
    InterlockedCompareExchange(&g_WddmNodeFence[Slot], (LONG)(FenceId - 1), (LONG)FenceId);
}

/* Referencias del primary de arranque, independientes por dispositivo. */
#define WDDM_PRIMARY_REFERENCE_SLOTS 8
typedef struct _WDDM_PRIMARY_REFERENCE
{
    PVOID Device;
    PVOID Allocation;
    PVOID Reference;
    D3DKMT_HANDLE OsHandle;
} WDDM_PRIMARY_REFERENCE;

static WDDM_PRIMARY_REFERENCE g_WddmPrimaryReferences[WDDM_PRIMARY_REFERENCE_SLOTS];

/* Una superficie staging real por dispositivo para VRAM -> compositor. */
#define WDDM_STAGING_SLOTS 8
#define WDDM_STAGING_WIDTH 1024
#define WDDM_STAGING_HEIGHT 768

typedef struct _WDDM_STAGING_SURFACE
{
    PVOID Device;
    D3DKMT_HANDLE Handle;
    ULONG Pitch;
} WDDM_STAGING_SURFACE;

static WDDM_STAGING_SURFACE g_WddmStaging[WDDM_STAGING_SLOTS];
static KMUTEX g_WddmCompositorMutex;
static volatile LONG g_WddmCompositorMutexState;

static
VOID
DxgWddmLockCompositor(VOID)
{
    if (InterlockedCompareExchange(&g_WddmCompositorMutexState, 1, 0) == 0)
    {
        KeInitializeMutex(&g_WddmCompositorMutex, 0);
        InterlockedExchange(&g_WddmCompositorMutexState, 2);
    }
    while (InterlockedCompareExchange(&g_WddmCompositorMutexState, 0, 0) != 2)
        YieldProcessor();

    KeWaitForSingleObject(&g_WddmCompositorMutex, Executive, KernelMode, FALSE, NULL);
}

static
VOID
DxgWddmUnlockCompositor(VOID)
{
    KeReleaseMutex(&g_WddmCompositorMutex, FALSE);
}

static
BOOLEAN
DxgWddmDdiValid(
    _In_opt_ PVOID Routine)
{
    PUCHAR Start;

    if (!Routine || !g_MiniportDriverObject)
        return FALSE;

    Start = (PUCHAR)g_MiniportDriverObject->DriverStart;
    return ((PUCHAR)Routine >= Start &&
            (PUCHAR)Routine < Start + g_MiniportDriverObject->DriverSize);
}

static KMUTEX g_WddmRangeMutex;
static volatile LONG g_WddmRangeMutexState;

static
VOID
DxgWddmLockRanges(VOID)
{
    if (InterlockedCompareExchange(&g_WddmRangeMutexState, 1, 0) == 0)
    {
        KeInitializeMutex(&g_WddmRangeMutex, 0);
        InterlockedExchange(&g_WddmRangeMutexState, 2);
    }
    while (InterlockedCompareExchange(&g_WddmRangeMutexState, 0, 0) != 2)
        YieldProcessor();
    KeWaitForSingleObject(&g_WddmRangeMutex, Executive, KernelMode, FALSE, NULL);
}

static
VOID
DxgWddmPoolFreeLocked(
    _Inout_ WDDM_RANGE_POOL *Pool,
    _In_ ULONGLONG Base,
    _In_ ULONGLONG Size)
{
    ULONG Pos, i;

    if (!Base || !Size || Base < Pool->Start || Base + Size > Pool->Limit)
        return;

    /* Buscar posicion ordenada por Base */
    Pos = 0;
    while (Pos < Pool->FreeCount && Pool->Free[Pos].Base < Base)
        Pos++;

    /* Coalescer con el bloque anterior si son adyacentes */
    if (Pos > 0 && Pool->Free[Pos - 1].Base + Pool->Free[Pos - 1].Size == Base)
    {
        Pool->Free[Pos - 1].Size += Size;
        if (Pos < Pool->FreeCount &&
            Pool->Free[Pos - 1].Base + Pool->Free[Pos - 1].Size == Pool->Free[Pos].Base)
        {
            Pool->Free[Pos - 1].Size += Pool->Free[Pos].Size;
            for (i = Pos; i + 1 < Pool->FreeCount; i++)
                Pool->Free[i] = Pool->Free[i + 1];
            Pool->FreeCount--;
        }
    }
    else if (Pos < Pool->FreeCount && Base + Size == Pool->Free[Pos].Base)
    {
        /* Coalescer con el bloque siguiente */
        Pool->Free[Pos].Base = Base;
        Pool->Free[Pos].Size += Size;
    }
    else if (Pool->FreeCount < WDDM_FREE_RANGE_MAX)
    {
        for (i = Pool->FreeCount; i > Pos; i--)
            Pool->Free[i] = Pool->Free[i - 1];
        Pool->Free[Pos].Base = Base;
        Pool->Free[Pos].Size = Size;
        Pool->FreeCount++;
    }

    /* Si el ultimo hueco libre toca el cursor, encoger el cursor */
    while (Pool->FreeCount > 0 &&
           Pool->Free[Pool->FreeCount - 1].Base + Pool->Free[Pool->FreeCount - 1].Size == Pool->Cursor)
    {
        Pool->Cursor = Pool->Free[Pool->FreeCount - 1].Base;
        Pool->FreeCount--;
    }
}

static
ULONGLONG
DxgWddmPoolAllocLocked(
    _Inout_ WDDM_RANGE_POOL *Pool,
    _In_ ULONGLONG AlignedSize,
    _In_ ULONGLONG Align)
{
    ULONG i, j;
    ULONGLONG Base;

    if (!AlignedSize)
        AlignedSize = Align;

    /* First-fit sobre la lista libre respetando alineacion */
    for (i = 0; i < Pool->FreeCount; i++)
    {
        ULONGLONG rBase = Pool->Free[i].Base;
        ULONGLONG rEnd = rBase + Pool->Free[i].Size;
        ULONGLONG aBase = (rBase + Align - 1) & ~(Align - 1);

        if (aBase >= rBase && aBase + AlignedSize <= rEnd)
        {
            ULONGLONG Prefix = aBase - rBase;
            ULONGLONG Suffix = rEnd - (aBase + AlignedSize);

            if (Prefix == 0 && Suffix == 0)
            {
                for (j = i; j + 1 < Pool->FreeCount; j++)
                    Pool->Free[j] = Pool->Free[j + 1];
                Pool->FreeCount--;
                return aBase;
            }
            if (Prefix > 0 && Suffix == 0)
            {
                Pool->Free[i].Size = Prefix;
                return aBase;
            }
            if (Prefix == 0 && Suffix > 0)
            {
                Pool->Free[i].Base = aBase + AlignedSize;
                Pool->Free[i].Size = Suffix;
                return aBase;
            }
            if (Pool->FreeCount < WDDM_FREE_RANGE_MAX)
            {
                Pool->Free[i].Size = Prefix;
                for (j = Pool->FreeCount; j > i + 1; j--)
                    Pool->Free[j] = Pool->Free[j - 1];
                Pool->Free[i + 1].Base = aBase + AlignedSize;
                Pool->Free[i + 1].Size = Suffix;
                Pool->FreeCount++;
                return aBase;
            }
        }
    }

    /* Fallback: avanzar cursor */
    Base = (Pool->Cursor + Align - 1) & ~(Align - 1);
    if (Base < Pool->Cursor || Base + AlignedSize > Pool->Limit)
        return 0;

    if (Base > Pool->Cursor)
        DxgWddmPoolFreeLocked(Pool, Pool->Cursor, Base - Pool->Cursor);

    Pool->Cursor = Base + AlignedSize;
    return Base;
}

static
ULONGLONG
DxgWddmAllocApertureSpace(
    _In_ SIZE_T Bytes,
    _Out_opt_ PULONGLONG ReservedOut)
{
    ULONGLONG Aligned = (Bytes + PAGE_SIZE - 1) & ~((ULONGLONG)PAGE_SIZE - 1);
    ULONGLONG Base;

    if (!Aligned)
        Aligned = PAGE_SIZE;

    DxgWddmLockRanges();
    Base = DxgWddmPoolAllocLocked(&g_WddmAperturePool, Aligned, PAGE_SIZE);
    KeReleaseMutex(&g_WddmRangeMutex, FALSE);

    if (ReservedOut)
        *ReservedOut = Base ? Aligned : 0;
    if (!Base && InterlockedIncrement(&g_WddmRangeFailLog) <= 8)
    {
        DPRINT1("DxgWddm: APERTURE agotada para 0x%llx B (cursor=0x%llx limit=0x%llx free=%lu)\n",
                Aligned, g_WddmAperturePool.Cursor, g_WddmAperturePool.Limit, g_WddmAperturePool.FreeCount);
    }
    return Base;
}

static
VOID
DxgWddmFreeApertureSpace(
    _In_ ULONGLONG Base,
    _In_ ULONGLONG Size)
{
    if (!Base || !Size)
        return;

    DxgWddmLockRanges();
    DxgWddmPoolFreeLocked(&g_WddmAperturePool, Base, Size);
    KeReleaseMutex(&g_WddmRangeMutex, FALSE);
}

static
ULONGLONG
DxgWddmAllocVramSpace(
    _In_ SIZE_T Bytes,
    _In_ ULONG Alignment,
    _Out_opt_ PULONGLONG ReservedOut)
{
    ULONGLONG Align = (Alignment > PAGE_SIZE) ? Alignment : 0x20000ULL;
    ULONGLONG AlignedSize;
    ULONGLONG Base;

    /* Asegurar potencia de 2 en Align */
    if (Align & (Align - 1))
        Align = 0x20000ULL;

    AlignedSize = (Bytes + Align - 1) & ~(Align - 1);
    if (!AlignedSize)
        AlignedSize = Align;

    DxgWddmLockRanges();
    Base = DxgWddmPoolAllocLocked(&g_WddmVramPool, AlignedSize, Align);
    KeReleaseMutex(&g_WddmRangeMutex, FALSE);

    if (ReservedOut)
        *ReservedOut = Base ? AlignedSize : 0;
    if (!Base && InterlockedIncrement(&g_WddmRangeFailLog) <= 8)
    {
        DPRINT1("DxgWddm: VRAM agotada para 0x%llx B align=0x%llx (cursor=0x%llx limit=0x%llx free=%lu)\n",
                AlignedSize, Align, g_WddmVramPool.Cursor, g_WddmVramPool.Limit, g_WddmVramPool.FreeCount);
    }
    return Base;
}

static
VOID
DxgWddmFreeVramSpace(
    _In_ ULONGLONG Base,
    _In_ ULONGLONG Size)
{
    if (!Base || !Size)
        return;

    DxgWddmLockRanges();
    DxgWddmPoolFreeLocked(&g_WddmVramPool, Base, Size);
    KeReleaseMutex(&g_WddmRangeMutex, FALSE);
}

static
NTSTATUS
DxgWddmReadRegStringFromKey(
    _In_ HANDLE hKey,
    _In_ PCWSTR ValueName,
    _Out_writes_bytes_(BufferSize) PWSTR Buffer,
    _In_ ULONG BufferSize)
{
    UNICODE_STRING ValName;
    PKEY_VALUE_PARTIAL_INFORMATION Info;
    ULONG InfoSize = sizeof(KEY_VALUE_PARTIAL_INFORMATION) + BufferSize;
    ULONG ResultLength = 0;
    NTSTATUS Status;

    Info = ExAllocatePoolWithTag(PagedPool, InfoSize, WDDM_TAG);
    if (!Info)
        return STATUS_NO_MEMORY;

    RtlInitUnicodeString(&ValName, ValueName);
    Status = ZwQueryValueKey(hKey,
                             &ValName,
                             KeyValuePartialInformation,
                             Info,
                             InfoSize,
                             &ResultLength);
    if (NT_SUCCESS(Status) &&
        (Info->Type == REG_SZ || Info->Type == REG_MULTI_SZ || Info->Type == REG_EXPAND_SZ) &&
        Info->DataLength >= sizeof(WCHAR))
    {
        ULONG CopyBytes = min(Info->DataLength, BufferSize - sizeof(WCHAR));
        RtlZeroMemory(Buffer, BufferSize);
        RtlCopyMemory(Buffer, Info->Data, CopyBytes);
    }
    else if (NT_SUCCESS(Status))
    {
        Status = STATUS_OBJECT_TYPE_MISMATCH;
    }

    ExFreePoolWithTag(Info, WDDM_TAG);
    return Status;
}

NTSTATUS
DxgWddmReadDeviceRegString(
    _In_ PCWSTR ValueName,
    _Out_writes_bytes_(BufferSize) PWSTR Buffer,
    _In_ ULONG BufferSize)
{
    WCHAR KeyPathBuf[256];
    UNICODE_STRING KeyPath;
    OBJECT_ATTRIBUTES ObjAttrs;
    HANDLE hKey = NULL;
    NTSTATUS Status = STATUS_OBJECT_NAME_NOT_FOUND;

    if (!Buffer || BufferSize < sizeof(WCHAR))
        return STATUS_INVALID_PARAMETER;

    if (g_MiniportPdo &&
        NT_SUCCESS(IoOpenDeviceRegistryKey(g_MiniportPdo,
                                           PLUGPLAY_REGKEY_DRIVER,
                                           KEY_READ,
                                           &hKey)))
    {
        Status = DxgWddmReadRegStringFromKey(hKey, ValueName, Buffer, BufferSize);
        ZwClose(hKey);
        hKey = NULL;
        if (NT_SUCCESS(Status))
            return Status;
    }

    if (!g_DxgkrnlMiniportName[0])
        return Status;

    _snwprintf(KeyPathBuf,
               RTL_NUMBER_OF(KeyPathBuf) - 1,
               L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\%ls\\Device0",
               g_DxgkrnlMiniportName);
    KeyPathBuf[RTL_NUMBER_OF(KeyPathBuf) - 1] = L'\0';
    RtlInitUnicodeString(&KeyPath, KeyPathBuf);

    InitializeObjectAttributes(&ObjAttrs,
                               &KeyPath,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);

    Status = ZwOpenKey(&hKey, KEY_READ, &ObjAttrs);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgWddmReadRegStringFromKey(hKey, ValueName, Buffer, BufferSize);
    ZwClose(hKey);
    return Status;
}

static
NTSTATUS
DxgWddmReadRegDwordFromKey(
    _In_ HANDLE hKey,
    _In_ PCWSTR ValueName,
    _Out_ PULONG ValueOut)
{
    UNICODE_STRING ValName;
    UCHAR InfoBuf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION Info = (PKEY_VALUE_PARTIAL_INFORMATION)InfoBuf;
    ULONG ResultLength = 0;
    NTSTATUS Status;

    RtlInitUnicodeString(&ValName, ValueName);
    Status = ZwQueryValueKey(hKey,
                             &ValName,
                             KeyValuePartialInformation,
                             Info,
                             sizeof(InfoBuf),
                             &ResultLength);
    if (NT_SUCCESS(Status) && Info->Type == REG_DWORD && Info->DataLength == sizeof(ULONG))
    {
        *ValueOut = *(PULONG)Info->Data;
        return STATUS_SUCCESS;
    }
    return NT_SUCCESS(Status) ? STATUS_OBJECT_TYPE_MISMATCH : Status;
}

static
NTSTATUS
DxgWddmReadDeviceRegDword(
    _In_ PCWSTR ValueName,
    _Out_ PULONG ValueOut)
{
    WCHAR KeyPathBuf[256];
    UNICODE_STRING KeyPath;
    OBJECT_ATTRIBUTES ObjAttrs;
    HANDLE hKey = NULL;
    NTSTATUS Status = STATUS_OBJECT_NAME_NOT_FOUND;

    if (!ValueOut)
        return STATUS_INVALID_PARAMETER;

    if (g_MiniportPdo &&
        NT_SUCCESS(IoOpenDeviceRegistryKey(g_MiniportPdo,
                                           PLUGPLAY_REGKEY_DRIVER,
                                           KEY_READ,
                                           &hKey)))
    {
        Status = DxgWddmReadRegDwordFromKey(hKey, ValueName, ValueOut);
        ZwClose(hKey);
        hKey = NULL;
        if (NT_SUCCESS(Status))
            return Status;
    }

    if (!g_DxgkrnlMiniportName[0])
        return Status;

    _snwprintf(KeyPathBuf,
               RTL_NUMBER_OF(KeyPathBuf) - 1,
               L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\%ls\\Device0",
               g_DxgkrnlMiniportName);
    KeyPathBuf[RTL_NUMBER_OF(KeyPathBuf) - 1] = L'\0';
    RtlInitUnicodeString(&KeyPath, KeyPathBuf);

    InitializeObjectAttributes(&ObjAttrs,
                               &KeyPath,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);

    Status = ZwOpenKey(&hKey, KEY_READ, &ObjAttrs);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgWddmReadRegDwordFromKey(hKey, ValueName, ValueOut);
    ZwClose(hKey);
    return Status;
}

typedef struct _WDDM_SEGMENT_DESCRIPTOR3
{
    ULONG Flags;
    ULONGLONG BaseAddress;
    ULONGLONG CpuTranslatedAddress;
    SIZE_T Size;
    ULONG NbOfBanks;
    SIZE_T *BankRangeTable;
    SIZE_T CommitLimit;
    SIZE_T SystemMemoryEndAddress;
    SIZE_T Reserved;
} WDDM_SEGMENT_DESCRIPTOR3;

#if defined(_AMD64_)
C_ASSERT(sizeof(WDDM_SEGMENT_DESCRIPTOR3) == 72);
#else
C_ASSERT(sizeof(WDDM_SEGMENT_DESCRIPTOR3) == 48);
#endif
C_ASSERT(FIELD_OFFSET(WDDM_SEGMENT_DESCRIPTOR3, Size) == 0x18);

static volatile LONG g_WddmSegmentSizesState = 0;

static
NTSTATUS
DxgWddmQuerySegmentSizes(
    _Out_ D3DKMT_SEGMENTSIZEINFO *Info)
{
    static const ULONG SegmentTypes[3] = { 5, 4, 2 };
    WDDM_DDI QueryAdapterInfo = (WDDM_DDI)g_MiniportInitData.DxgkDdiQueryAdapterInfo;
    PUCHAR Buffer;
    ULONG Index;
    NTSTATUS Status = STATUS_NOT_SUPPORTED;

    RtlZeroMemory(Info, sizeof(*Info));
    Info->DedicatedVideoMemorySize = 64ULL * 1024ULL * 1024ULL;
    Info->DedicatedSystemMemorySize = 0;
    Info->SharedSystemMemorySize = 512ULL * 1024ULL * 1024ULL;

    if (!DxgWddmDdiValid(QueryAdapterInfo))
        return STATUS_SUCCESS;

    Buffer = ExAllocatePoolWithTag(NonPagedPool, 0x1000, WDDM_TAG);
    if (!Buffer)
        return STATUS_SUCCESS;

    for (Index = 0; Index < RTL_NUMBER_OF(SegmentTypes); Index++)
    {
        WDDM_ARG_QUERYADAPTERINFO Query;
        WDDM_QUERYSEGMENTOUT Out;
        UCHAR In[24];
        DXGKRNL_LOCKSTATE LockState;

        RtlZeroMemory(In, sizeof(In));
        RtlZeroMemory(&Out, sizeof(Out));
        RtlZeroMemory(&Query, sizeof(Query));
        Query.Type = SegmentTypes[Index];
        Query.pInputData = In;
        Query.InputDataSize = sizeof(In);
        Query.pOutputData = &Out;
        Query.OutputDataSize = sizeof(Out);

        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = QueryAdapterInfo(g_MiniportDeviceContext, &Query);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

        if (!NT_SUCCESS(Status) || Out.NbSegment == 0 || Out.NbSegment > 32)
            continue;

        RtlZeroMemory(Buffer, 0x1000);
        Out.pSegmentDescriptor = Buffer;

        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = QueryAdapterInfo(g_MiniportDeviceContext, &Query);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

        if (NT_SUCCESS(Status))
        {
            ULONG Seg;
            ULONGLONG DedicatedVram = 0;
            ULONGLONG SharedSys = 0;

            for (Seg = 0; Seg < Out.NbSegment; Seg++)
            {
                WDDM_SEGMENT_DESCRIPTOR3 *Desc =
                    (WDDM_SEGMENT_DESCRIPTOR3 *)Buffer + Seg;

                if (Desc->Flags & 0x1)
                    SharedSys += Desc->Size;
                else
                    DedicatedVram += Desc->Size;
            }

            if (DedicatedVram)
            {
                Info->DedicatedVideoMemorySize = DedicatedVram;
                if (DedicatedVram > WDDM_VRAM_START + 0x02000000ULL)
                {
                    ULONGLONG NewLimit = DedicatedVram - 0x01000000ULL;
                    if (NewLimit > WDDM_VRAM_MAX_LIMIT)
                        NewLimit = WDDM_VRAM_MAX_LIMIT;
                    DxgWddmLockRanges();
                    if (NewLimit > g_WddmVramPool.Limit)
                        g_WddmVramPool.Limit = NewLimit;
                    KeReleaseMutex(&g_WddmRangeMutex, FALSE);
                }
            }
            if (SharedSys)
                Info->SharedSystemMemorySize = SharedSys;
            break;
        }
    }

    ExFreePoolWithTag(Buffer, WDDM_TAG);
    return STATUS_SUCCESS;
}

static
VOID
DxgWddmEnsureSegmentSizes(VOID)
{
    D3DKMT_SEGMENTSIZEINFO Info;

    if (InterlockedCompareExchange(&g_WddmSegmentSizesState, 1, 0) == 0)
    {
        (VOID)DxgWddmQuerySegmentSizes(&Info);
        InterlockedExchange(&g_WddmSegmentSizesState, 2);
        DPRINT1("DxgWddm: memoria dedicada=0x%llx compartida=0x%llx, limite VRAM=0x%llx\n",
                Info.DedicatedVideoMemorySize, Info.SharedSystemMemorySize,
                g_WddmVramPool.Limit);
    }
    while (InterlockedCompareExchange(&g_WddmSegmentSizesState, 0, 0) == 1)
        YieldProcessor();
}

NTSTATUS
DxgWddmQueryAdapterInfo(
    _Inout_ const D3DKMT_QUERYADAPTERINFO *pQueryAdapterInfo)
{
    WDDM_DDI QueryAdapterInfo = (WDDM_DDI)g_MiniportInitData.DxgkDdiQueryAdapterInfo;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (!pQueryAdapterInfo || !DxgkMiniportIsWddm())
        return STATUS_DEVICE_NOT_CONNECTED;

    switch (pQueryAdapterInfo->Type)
    {
        case KMTQAITYPE_UMDRIVERPRIVATE:
        {
            WDDM_ARG_QUERYADAPTERINFO Arg;

            if (!DxgIntFindAdapter(pQueryAdapterInfo->hAdapter))
                return STATUS_INVALID_HANDLE;

            if (!DxgWddmDdiValid(QueryAdapterInfo))
                return STATUS_NOT_SUPPORTED;

            RtlZeroMemory(&Arg, sizeof(Arg));
            Arg.Type = 0;
            Arg.pOutputData = pQueryAdapterInfo->pPrivateDriverData;
            Arg.OutputDataSize = pQueryAdapterInfo->PrivateDriverDataSize;

            DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
            Status = QueryAdapterInfo(g_MiniportDeviceContext, &Arg);
            DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
            return Status;
        }

        case KMTQAITYPE_UMDRIVERNAME:
        {
            WCHAR RegVal[MAX_PATH];

            if (!pQueryAdapterInfo->pPrivateDriverData)
                return STATUS_INVALID_PARAMETER;

            if (pQueryAdapterInfo->PrivateDriverDataSize >= sizeof(D3DKMT_UMDFILENAMEINFO))
            {
                D3DKMT_UMDFILENAMEINFO *UmdInfo =
                    (D3DKMT_UMDFILENAMEINFO *)pQueryAdapterInfo->pPrivateDriverData;
                WCHAR MultiBuf[MAX_PATH * 3];
                PWSTR Selected = NULL;

                RtlZeroMemory(MultiBuf, sizeof(MultiBuf));
                if (NT_SUCCESS(DxgWddmReadDeviceRegString(L"UserModeDriverName",
                                                          MultiBuf,
                                                          sizeof(MultiBuf))))
                {
                    ULONG Idx = 0;
                    PWSTR Cur = MultiBuf;
                    Selected = Cur;
                    while (*Cur && Idx < (ULONG)UmdInfo->Version)
                    {
                        Cur += wcslen(Cur) + 1;
                        if (*Cur)
                        {
                            Selected = Cur;
                            Idx++;
                        }
                    }
                }

                RtlZeroMemory(UmdInfo->UmdFileName, sizeof(UmdInfo->UmdFileName));
                if (Selected && Selected[0])
                {
                    wcsncpy(UmdInfo->UmdFileName, Selected, MAX_PATH - 1);
                }
                else
                {
                    wcsncpy(UmdInfo->UmdFileName, g_DxgkrnlMiniportName, MAX_PATH - 1);
                }
                return STATUS_SUCCESS;
            }

            RtlZeroMemory(RegVal, sizeof(RegVal));
            if (NT_SUCCESS(DxgWddmReadDeviceRegString(L"UserModeDriverName",
                                                      RegVal,
                                                      sizeof(RegVal))) &&
                RegVal[0])
            {
                SIZE_T Bytes = (wcslen(RegVal) + 1) * sizeof(WCHAR);
                if (pQueryAdapterInfo->PrivateDriverDataSize < Bytes)
                    return STATUS_BUFFER_TOO_SMALL;
                RtlCopyMemory(pQueryAdapterInfo->pPrivateDriverData, RegVal, Bytes);
                return STATUS_SUCCESS;
            }

            if (g_DxgkrnlMiniportName[0])
            {
                SIZE_T Bytes = (wcslen(g_DxgkrnlMiniportName) + 1) * sizeof(WCHAR);
                if (pQueryAdapterInfo->PrivateDriverDataSize < Bytes)
                    return STATUS_BUFFER_TOO_SMALL;
                RtlCopyMemory(pQueryAdapterInfo->pPrivateDriverData, g_DxgkrnlMiniportName, Bytes);
                return STATUS_SUCCESS;
            }
            return STATUS_NOT_SUPPORTED;
        }

        case KMTQAITYPE_UMOPENGLINFO:
        {
            D3DKMT_OPENGLINFO *OglInfo;
            ULONG Val = 0;

            if (!pQueryAdapterInfo->pPrivateDriverData ||
                pQueryAdapterInfo->PrivateDriverDataSize < sizeof(D3DKMT_OPENGLINFO))
            {
                return STATUS_BUFFER_TOO_SMALL;
            }

            OglInfo = (D3DKMT_OPENGLINFO *)pQueryAdapterInfo->pPrivateDriverData;
            RtlZeroMemory(OglInfo, sizeof(*OglInfo));

            if (!NT_SUCCESS(DxgWddmReadDeviceRegString(L"OpenGLDriverName",
                                                       OglInfo->UmdOpenGlIcdFileName,
                                                       sizeof(OglInfo->UmdOpenGlIcdFileName))))
            {
                return STATUS_OBJECT_NAME_NOT_FOUND;
            }

            if (NT_SUCCESS(DxgWddmReadDeviceRegDword(L"OpenGLVersion", &Val)))
                OglInfo->Version = Val;
            else
                OglInfo->Version = 0x1000;

            if (NT_SUCCESS(DxgWddmReadDeviceRegDword(L"OpenGLFlags", &Val)))
                OglInfo->Flags = Val;
            else
                OglInfo->Flags = 0x3;

            DPRINT1("DxgWddm: KMTQAITYPE_UMOPENGLINFO -> '%ls' ver=0x%lx flags=0x%lx\n",
                    OglInfo->UmdOpenGlIcdFileName, OglInfo->Version, OglInfo->Flags);
            return STATUS_SUCCESS;
        }

        case KMTQAITYPE_GETSEGMENTSIZE:
        {
            if (!pQueryAdapterInfo->pPrivateDriverData ||
                pQueryAdapterInfo->PrivateDriverDataSize < sizeof(D3DKMT_SEGMENTSIZEINFO))
            {
                return STATUS_BUFFER_TOO_SMALL;
            }
            DxgWddmEnsureSegmentSizes();
            return DxgWddmQuerySegmentSizes((D3DKMT_SEGMENTSIZEINFO *)pQueryAdapterInfo->pPrivateDriverData);
        }

        case KMTQAITYPE_ADAPTERREGISTRYINFO:
        {
            D3DKMT_ADAPTERREGISTRYINFO *RegInfo;

            if (!pQueryAdapterInfo->pPrivateDriverData ||
                pQueryAdapterInfo->PrivateDriverDataSize < sizeof(D3DKMT_ADAPTERREGISTRYINFO))
            {
                return STATUS_BUFFER_TOO_SMALL;
            }

            RegInfo = (D3DKMT_ADAPTERREGISTRYINFO *)pQueryAdapterInfo->pPrivateDriverData;
            RtlZeroMemory(RegInfo, sizeof(*RegInfo));
            if (!NT_SUCCESS(DxgWddmReadDeviceRegString(L"Device Description",
                                                       RegInfo->AdapterString,
                                                       sizeof(RegInfo->AdapterString))))
            {
                wcsncpy(RegInfo->AdapterString, g_DxgkrnlMiniportName, MAX_PATH - 1);
            }
            wcsncpy(RegInfo->ChipType, L"NVIDIA WDDM", MAX_PATH - 1);
            wcsncpy(RegInfo->DacType, L"Integrated RAMDAC", MAX_PATH - 1);
            return STATUS_SUCCESS;
        }

        case KMTQAITYPE_CURRENTDISPLAYMODE:
        {
            D3DKMT_CURRENTDISPLAYMODE *ModeInfo;
            ULONG Width = 1024, Height = 768;

            if (!pQueryAdapterInfo->pPrivateDriverData ||
                pQueryAdapterInfo->PrivateDriverDataSize < sizeof(D3DKMT_CURRENTDISPLAYMODE))
            {
                return STATUS_BUFFER_TOO_SMALL;
            }

            DxgkIntWvGetActiveMode(&Width, &Height);
            ModeInfo = (D3DKMT_CURRENTDISPLAYMODE *)pQueryAdapterInfo->pPrivateDriverData;
            RtlZeroMemory(&ModeInfo->DisplayMode, sizeof(ModeInfo->DisplayMode));
            ModeInfo->DisplayMode.Width = Width;
            ModeInfo->DisplayMode.Height = Height;
            ModeInfo->DisplayMode.Format = D3DDDIFMT_X8R8G8B8;
            ModeInfo->DisplayMode.IntegerRefreshRate = 60;
            ModeInfo->DisplayMode.RefreshRate.Numerator = 60;
            ModeInfo->DisplayMode.RefreshRate.Denominator = 1;
            ModeInfo->DisplayMode.ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
            ModeInfo->DisplayMode.DisplayOrientation = D3DDDI_ROTATION_IDENTITY;
            return STATUS_SUCCESS;
        }

        case KMTQAITYPE_CHECKDRIVERUPDATESTATUS:
        {
            if (!pQueryAdapterInfo->pPrivateDriverData ||
                pQueryAdapterInfo->PrivateDriverDataSize < sizeof(BOOL))
            {
                return STATUS_BUFFER_TOO_SMALL;
            }
            *(BOOL *)pQueryAdapterInfo->pPrivateDriverData = FALSE;
            return STATUS_SUCCESS;
        }

        case KMTQAITYPE_DRIVERVERSION:
        {
            if (!pQueryAdapterInfo->pPrivateDriverData ||
                pQueryAdapterInfo->PrivateDriverDataSize < sizeof(ULONG))
            {
                return STATUS_BUFFER_TOO_SMALL;
            }
            *(PULONG)pQueryAdapterInfo->pPrivateDriverData =
                (g_MiniportDdiVersion >= DXGKDDI_INTERFACE_VERSION_WDDM1_3) ? 1300 : 1200;
            return STATUS_SUCCESS;
        }

        case KMTQAITYPE_ADAPTERTYPE:
        {
            D3DKMT_ADAPTERTYPE *TypeInfo;

            if (!pQueryAdapterInfo->pPrivateDriverData ||
                pQueryAdapterInfo->PrivateDriverDataSize < sizeof(D3DKMT_ADAPTERTYPE))
            {
                return STATUS_BUFFER_TOO_SMALL;
            }
            TypeInfo = (D3DKMT_ADAPTERTYPE *)pQueryAdapterInfo->pPrivateDriverData;
            TypeInfo->Value = 0;
            TypeInfo->RenderSupported = 1;
            TypeInfo->DisplaySupported = 1;
            TypeInfo->PostDevice = 1;
            return STATUS_SUCCESS;
        }

        default:
            DPRINT1("DxgWddm: QueryAdapterInfo UNSUPPORTED type=%lu size=%lu\n",
                    (ULONG)pQueryAdapterInfo->Type, (ULONG)pQueryAdapterInfo->PrivateDriverDataSize);
            return STATUS_NOT_SUPPORTED;
    }
}

NTSTATUS
DxgWddmCreateDevice(
    _In_ D3DKMT_HANDLE KernelDeviceHandle,
    _Out_ PVOID *MiniportDeviceOut)
{
    static volatile LONG LogCount = 0;
    WDDM_DDI CreateDevice = (WDDM_DDI)g_MiniportInitData.DxgkDdiCreateDevice;
    WDDM_ARG_CREATEDEVICE Arg;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    *MiniportDeviceOut = NULL;
    if (!DxgkMiniportIsWddm() || !DxgWddmDdiValid(CreateDevice))
        return STATUS_SUCCESS;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.hDevice = (PVOID)(ULONG_PTR)KernelDeviceHandle;
    Arg.Flags = 0;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = CreateDevice(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (NT_SUCCESS(Status))
        *MiniportDeviceOut = Arg.hDevice;

    if (!NT_SUCCESS(Status) || InterlockedIncrement(&LogCount) <= 16)
    {
        DPRINT1("DxgWddm: CreateDevice(h=0x%lx) -> 0x%lx miniport=%p\n",
                (ULONG)KernelDeviceHandle, (ULONG)Status, *MiniportDeviceOut);
    }

    return Status;
}

VOID
DxgWddmReleasePrimaryReferences(
    _In_opt_ PVOID MiniportDeviceHandle)
{
    WDDM_DDI CloseAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiCloseAllocation;
    DXGKRNL_LOCKSTATE LockState;
    ULONG Index;

    for (Index = 0; Index < WDDM_PRIMARY_REFERENCE_SLOTS; Index++)
    {
        PVOID SlotDevice;
        PVOID SlotRef;
        D3DKMT_HANDLE SlotOsHandle;

        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        SlotDevice = g_WddmPrimaryReferences[Index].Device;
        if (!SlotDevice || (MiniportDeviceHandle && SlotDevice != MiniportDeviceHandle))
        {
            DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
            continue;
        }

        SlotRef = g_WddmPrimaryReferences[Index].Reference;
        SlotOsHandle = g_WddmPrimaryReferences[Index].OsHandle;
        RtlZeroMemory(&g_WddmPrimaryReferences[Index],
                      sizeof(g_WddmPrimaryReferences[Index]));

        if (SlotRef && DxgWddmDdiValid(CloseAlloc))
        {
            WDDM_ARG_CLOSEALLOCATION CloseArg;
            PVOID OpenHandle = SlotRef;

            RtlZeroMemory(&CloseArg, sizeof(CloseArg));
            CloseArg.NumAllocations = 1;
            CloseArg.pOpenHandleList = &OpenHandle;
            CloseAlloc(SlotDevice, &CloseArg);
        }
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

        if (SlotOsHandle)
            DxgkIntDestroyHandle(SlotOsHandle);
    }
}

VOID
DxgWddmDestroyDevice(
    _In_opt_ PVOID MiniportDeviceHandle)
{
    WDDM_DDI_1 DestroyDevice = (WDDM_DDI_1)g_MiniportInitData.DxgkDdiDestroyDevice;
    DXGKRNL_LOCKSTATE LockState;

    if (!MiniportDeviceHandle || !DxgkMiniportIsWddm() || !DxgWddmDdiValid(DestroyDevice))
        return;

    {
        ULONG Index;

        /* DxgIntDestroyDeviceAllocations ya destruyo el staging; solo se
         * invalida su indice para que un device nuevo no herede el handle. */
        for (Index = 0; Index < WDDM_STAGING_SLOTS; Index++)
        {
            if (g_WddmStaging[Index].Device == MiniportDeviceHandle)
                RtlZeroMemory(&g_WddmStaging[Index], sizeof(g_WddmStaging[Index]));
        }

        DxgWddmReleasePrimaryReferences(MiniportDeviceHandle);
    }

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    DestroyDevice(MiniportDeviceHandle);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
}

NTSTATUS
DxgWddmCreateAllocation(
    _In_ PDXGKRNL_DEVICE_ENTRY Device,
    _Inout_ PDXGKRNL_RESOURCE_ENTRY Resource,
    _Inout_ D3DKMT_CREATEALLOCATION *pCreate,
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY *AllocEntries)
{
    WDDM_DDI CreateAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiCreateAllocation;
    WDDM_DDI OpenAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiOpenAllocation;
    DXGKARG_CREATEALLOCATION CreateArg;
    DXGK_ALLOCATIONINFO *AllocInfos = NULL;
    WDDM_OPENALLOCATIONINFO *OpenInfos = NULL;
    DXGKRNL_LOCKSTATE LockState;
    ULONG Index;
    NTSTATUS Status;

    if (!DxgkMiniportIsWddm() || !DxgWddmDdiValid(CreateAlloc))
        return STATUS_SUCCESS;

    DxgWddmEnsureSegmentSizes();

    AllocInfos = ExAllocatePoolWithTag(NonPagedPool,
                                       pCreate->NumAllocations * sizeof(DXGK_ALLOCATIONINFO),
                                       WDDM_TAG);
    if (!AllocInfos)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(AllocInfos, pCreate->NumAllocations * sizeof(DXGK_ALLOCATIONINFO));
    RtlZeroMemory(&CreateArg, sizeof(CreateArg));

    CreateArg.pPrivateDriverData = (PVOID)(ULONG_PTR)pCreate->pPrivateDriverData;
    CreateArg.PrivateDriverDataSize = pCreate->PrivateDriverDataSize;
    CreateArg.NumAllocations = pCreate->NumAllocations;
    CreateArg.pAllocationInfo = AllocInfos;
    CreateArg.hResource = Resource->MiniportResource;
    CreateArg.Flags.Resource = pCreate->Flags.CreateResource;
    if (pCreate->Flags.CreateShared)
        CreateArg.Flags.Value |= 0x2;

    for (Index = 0; Index < pCreate->NumAllocations; Index++)
    {
        AllocInfos[Index].pPrivateDriverData =
            (PVOID)(ULONG_PTR)pCreate->pAllocationInfo[Index].pPrivateDriverData;
        AllocInfos[Index].PrivateDriverDataSize =
            pCreate->pAllocationInfo[Index].PrivateDriverDataSize;
    }

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = CreateAlloc(g_MiniportDeviceContext, &CreateArg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgWddm: CreateAllocation(num=%lu priv=%lu flags=0x%lx) FALLO 0x%lx\n",
                (ULONG)pCreate->NumAllocations, (ULONG)pCreate->PrivateDriverDataSize,
                (ULONG)CreateArg.Flags.Value, (ULONG)Status);
        ExFreePoolWithTag(AllocInfos, WDDM_TAG);
        return Status;
    }

    if (CreateArg.hResource)
        Resource->MiniportResource = CreateArg.hResource;

    OpenInfos = ExAllocatePoolWithTag(NonPagedPool,
                                      pCreate->NumAllocations * sizeof(WDDM_OPENALLOCATIONINFO),
                                      WDDM_TAG);

    for (Index = 0; Index < pCreate->NumAllocations; Index++)
    {
        PDXGKRNL_ALLOCATION_ENTRY Entry = AllocEntries[Index];
        SIZE_T AllocSize = AllocInfos[Index].Size ? AllocInfos[Index].Size : Entry->Size;
        ULONG PrefSeg = AllocInfos[Index].PreferredSegment.SegmentId0;
        ULONG ReadMask = AllocInfos[Index].SupportedReadSegmentSet;
        BOOLEAN UseAperture;

        Entry->MiniportAllocation = AllocInfos[Index].hAllocation;
        if (AllocSize)
            Entry->Size = AllocSize;

        Entry->MiniportOsHandle = DxgkIntCreateHandle('LAxD',
                                                      Entry->MiniportAllocation,
                                                      (ULONG)Entry->Size);

        UseAperture = (PrefSeg == WDDM_APERTURE_SEGMENT) ||
                      (PrefSeg == 0 && (ReadMask & (1 << (WDDM_APERTURE_SEGMENT - 1)))) ||
                      AllocInfos[Index].Flags.CpuVisible ||
                      Entry->bUserMemory;

        if (UseAperture)
        {
            SIZE_T BackingBytes = (Entry->Size < PAGE_SIZE) ? PAGE_SIZE :
                                  ((Entry->Size + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1));
            BOOLEAN WantWc = (!AllocInfos[Index].Flags.Cached && !Entry->bUserMemory);

            /*
             * Reservar paginas fisicas via MmAllocatePagesForMdlEx para todas
             * las allocations de apertura respaldadas por kernel (WC y cacheadas).
             * Asi se evita agotar o fragmentar la NonPagedPool de 32 bits bajo
             * cargas multi-proceso (DWM + navegadores/CEF + shaders/texturas).
             * Para Flags.Cached == 0 (PTE GPU SYS_NCOH), usar MmWriteCombined
             * garantiza coherencia CPU->GPU sin cache snooping.
             */
            if (!Entry->pMemory && !Entry->bUserMemory && BackingBytes <= (128 * 1024 * 1024))
            {
                PHYSICAL_ADDRESS Low, High, Skip;
                MEMORY_CACHING_TYPE CacheType = WantWc ? MmWriteCombined : MmCached;
                PMDL PagesMdl;

                Low.QuadPart = 0;
                High.QuadPart = 0xFFFFFFFFULL;
                Skip.QuadPart = 0;
                PagesMdl = MmAllocatePagesForMdlEx(Low, High, Skip, BackingBytes, CacheType, 0);
                if (PagesMdl && MmGetMdlByteCount(PagesMdl) >= BackingBytes)
                {
                    ULONGLONG AperReserved = 0;
                    ULONGLONG AperOff = DxgWddmAllocApertureSpace(BackingBytes, &AperReserved);
                    if (!AperOff)
                    {
                        MmFreePagesFromMdl(PagesMdl);
                        ExFreePool(PagesMdl);
                        Status = STATUS_INSUFFICIENT_RESOURCES;
                        goto AllocationFailed;
                    }
                    Entry->BackingMdl = PagesMdl;
                    Entry->PagesFromMdl = TRUE;
                    Entry->WriteCombined = WantWc;
                    Entry->MdlLocked = FALSE;
                    Entry->bUserMemory = FALSE;
                    Entry->SegmentId = WDDM_APERTURE_SEGMENT;
                    Entry->SegmentAddress = AperOff;
                    Entry->SegmentReservedSize = AperReserved;
                    Entry->GpuVirtualAddress = WDDM_APERTURE_GPU_BASE + AperOff;

                    DxgkIntWvMapAperture(Entry->MiniportAllocation,
                                         Entry->BackingMdl,
                                         (SIZE_T)(AperOff / PAGE_SIZE),
                                         BackingBytes / PAGE_SIZE);
                }
                else if (PagesMdl)
                {
                    MmFreePagesFromMdl(PagesMdl);
                    ExFreePool(PagesMdl);
                }
            }

            if (!Entry->BackingMdl && !Entry->pMemory && BackingBytes <= (64 * 1024 * 1024))
            {
                Entry->pMemory = ExAllocatePoolWithTag(NonPagedPool, BackingBytes, 'dXaM');
                if (Entry->pMemory)
                {
                    RtlZeroMemory(Entry->pMemory, BackingBytes);
                    Entry->bUserMemory = FALSE;
                }
            }

            if (!Entry->BackingMdl && Entry->pMemory && !Entry->bUserMemory)
            {
                Entry->BackingMdl = IoAllocateMdl(Entry->pMemory,
                                                  (ULONG)BackingBytes,
                                                  FALSE,
                                                  FALSE,
                                                  NULL);
                if (Entry->BackingMdl)
                {
                    ULONGLONG AperReserved = 0;
                    ULONGLONG AperOff = DxgWddmAllocApertureSpace(BackingBytes, &AperReserved);
                    if (!AperOff)
                    {
                        Status = STATUS_INSUFFICIENT_RESOURCES;
                        goto AllocationFailed;
                    }
                    MmBuildMdlForNonPagedPool(Entry->BackingMdl);
                    Entry->MdlLocked = FALSE;
                    Entry->SegmentId = WDDM_APERTURE_SEGMENT;
                    Entry->SegmentAddress = AperOff;
                    Entry->SegmentReservedSize = AperReserved;
                    Entry->GpuVirtualAddress = WDDM_APERTURE_GPU_BASE + AperOff;

                    DxgkIntWvMapAperture(Entry->MiniportAllocation,
                                         Entry->BackingMdl,
                                         (SIZE_T)(AperOff / PAGE_SIZE),
                                         BackingBytes / PAGE_SIZE);
                }
            }
            else if (!Entry->BackingMdl && Entry->pMemory && Entry->bUserMemory && BackingBytes <= (64 * 1024 * 1024))
            {
                PMDL UserMdl = IoAllocateMdl(Entry->pMemory,
                                             (ULONG)BackingBytes,
                                             FALSE,
                                             FALSE,
                                             NULL);
                if (UserMdl)
                {
                    BOOLEAN LockedOk = FALSE;
                    _SEH2_TRY
                    {
                        MmProbeAndLockPages(UserMdl, UserMode, IoModifyAccess);
                        LockedOk = TRUE;
                    }
                    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
                    {
                        LockedOk = FALSE;
                    }
                    _SEH2_END;

                    if (LockedOk)
                    {
                        ULONGLONG AperReserved = 0;
                        ULONGLONG AperOff = DxgWddmAllocApertureSpace(BackingBytes, &AperReserved);
                        if (!AperOff)
                        {
                            MmUnlockPages(UserMdl);
                            IoFreeMdl(UserMdl);
                            Status = STATUS_INSUFFICIENT_RESOURCES;
                            goto AllocationFailed;
                        }
                        Entry->BackingMdl = UserMdl;
                        Entry->MdlLocked = TRUE;
                        Entry->SegmentId = WDDM_APERTURE_SEGMENT;
                        Entry->SegmentAddress = AperOff;
                        Entry->SegmentReservedSize = AperReserved;
                        Entry->GpuVirtualAddress = WDDM_APERTURE_GPU_BASE + AperOff;

                        DxgkIntWvMapAperture(Entry->MiniportAllocation,
                                             Entry->BackingMdl,
                                             (SIZE_T)(AperOff / PAGE_SIZE),
                                             BackingBytes / PAGE_SIZE);
                    }
                    else
                    {
                        IoFreeMdl(UserMdl);
                    }
                }
            }

            if (!Entry->BackingMdl && !Entry->bUserMemory)
            {
                DPRINT1("DxgWddm: CreateAllocation sin respaldo de apertura (sz=0x%Ix wc=%u)\n",
                        BackingBytes, WantWc ? 1 : 0);
                Status = STATUS_NO_MEMORY;
                goto AllocationFailed;
            }
        }
        else
        {
            SIZE_T FillSize = Entry->Size ? Entry->Size : PAGE_SIZE;
            ULONGLONG VramReserved = 0;
            ULONGLONG VramOff = DxgWddmAllocVramSpace(FillSize,
                                                      AllocInfos[Index].Alignment,
                                                      &VramReserved);
            if (!VramOff)
            {
                Status = STATUS_INSUFFICIENT_RESOURCES;
                goto AllocationFailed;
            }

            Entry->SegmentId = WDDM_VRAM_SEGMENT;
            Entry->SegmentAddress = VramOff;
            Entry->SegmentReservedSize = VramReserved;
            Entry->GpuVirtualAddress = WDDM_VRAM_GPU_BASE + VramOff;

            /* FillVram se ejecuta tras OpenAllocation: para un Context Save
             * Area, OpenAllocation asocia primero la allocation con su canal. */
        }

        DPRINT("DxgWddm: CreateAllocation[%lu] h=0x%lx mp=%p sz=0x%Ix pref=%lu seg=%lu addr=0x%llx user=%u fl=0x%lx wc=%u\n",
               Index, (ULONG)pCreate->pAllocationInfo[Index].hAllocation,
               Entry->MiniportAllocation, Entry->Size, PrefSeg,
               Entry->SegmentId, Entry->SegmentAddress, Entry->bUserMemory ? 1 : 0,
               (ULONG)AllocInfos[Index].Flags.Value, Entry->WriteCombined ? 1 : 0);

        if (OpenInfos)
        {
            RtlZeroMemory(&OpenInfos[Index], sizeof(WDDM_OPENALLOCATIONINFO));
            OpenInfos[Index].hAllocation = (PVOID)(ULONG_PTR)pCreate->pAllocationInfo[Index].hAllocation;
            /*
             * DxgkDdiCreateAllocation puede limpiar pPrivateDriverData/Size en
             * AllocInfos[]; usar siempre el buffer original de pCreate->pAllocationInfo[].
             */
            OpenInfos[Index].pPrivateDriverData =
                (PVOID)(ULONG_PTR)pCreate->pAllocationInfo[Index].pPrivateDriverData;
            OpenInfos[Index].PrivateDriverDataSize =
                pCreate->pAllocationInfo[Index].PrivateDriverDataSize;
        }
    }

    if (OpenInfos && Device->MiniportDeviceHandle && DxgWddmDdiValid(OpenAlloc))
    {
        WDDM_ARG_OPENALLOCATION OpenArg;
        NTSTATUS OpenStatus;

        RtlZeroMemory(&OpenArg, sizeof(OpenArg));
        OpenArg.NumAllocations = pCreate->NumAllocations;
        OpenArg.pOpenAllocation = OpenInfos;
        OpenArg.pPrivateDriverData = (PVOID)(ULONG_PTR)pCreate->pPrivateDriverData;
        OpenArg.PrivateDriverSize = pCreate->PrivateDriverDataSize;
        OpenArg.Flags = 1; /* Create = 1 */

        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        OpenStatus = OpenAlloc(Device->MiniportDeviceHandle, &OpenArg);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

        if (NT_SUCCESS(OpenStatus))
        {
            for (Index = 0; Index < pCreate->NumAllocations; Index++)
            {
                PDXGKRNL_ALLOCATION_ENTRY Entry = AllocEntries[Index];

                Entry->MiniportDeviceAllocation =
                    OpenInfos[Index].hDeviceSpecificAllocation;

                if (Entry->SegmentId == WDDM_VRAM_SEGMENT)
                {
                    SIZE_T FillSize = Entry->Size ? Entry->Size : PAGE_SIZE;
                    NTSTATUS FillStatus;

                    /* WDDM 1.3: el Fill de paginacion actualiza las referencias
                     * y despues promueve el Context Save Area. Hacerlo antes de
                     * OpenAllocation dejaba getContextChannel()==NULL y la
                     * promocion retornaba sin enlazar grctx. */
                    FillStatus = DxgkIntWvFillVram(Entry->MiniportAllocation,
                                                   WDDM_VRAM_SEGMENT,
                                                   Entry->SegmentAddress,
                                                   FillSize);
                    if (!NT_SUCCESS(FillStatus))
                    {
                        DPRINT1("DxgWddm: FillVram tras OpenAllocation(mp=%p off=0x%llx sz=0x%Ix) -> 0x%lx\n",
                                Entry->MiniportAllocation, Entry->SegmentAddress,
                                FillSize, (ULONG)FillStatus);
                    }
                }
            }

            DPRINT("DxgWddm: OpenAllocation OK num=%lu h[0]=0x%lx devAlloc[0]=%p\n",
                   (ULONG)pCreate->NumAllocations,
                   (ULONG)pCreate->pAllocationInfo[0].hAllocation,
                   AllocEntries[0]->MiniportDeviceAllocation);
        }
        else
        {
            static volatile LONG OpenFailLogCount = 0;
            PUCHAR DevBytes = (PUCHAR)Device->MiniportDeviceHandle;
            PUCHAR MpBytes = (PUCHAR)AllocEntries[0]->MiniportAllocation;
            PULONG PrivWords = (PULONG)OpenInfos[0].pPrivateDriverData;

            if (InterlockedIncrement(&OpenFailLogCount) <= 4)
            {
                DPRINT1("DxgWddm: OpenAllocation(num=%lu h[0]=0x%lx) FALLO 0x%lx priv=%p sz=0x%lx devAlloc=%p\n",
                        (ULONG)pCreate->NumAllocations,
                        (ULONG)pCreate->pAllocationInfo[0].hAllocation,
                        (ULONG)OpenStatus,
                        OpenInfos[0].pPrivateDriverData,
                        (ULONG)OpenInfos[0].PrivateDriverDataSize,
                        OpenInfos[0].hDeviceSpecificAllocation);
                if (DevBytes && MpBytes)
                {
                    DPRINT1("DxgWddm:   dev f4=%u 13d=%u ctxCnt=%lu | mp 1c=0x%08lx 5d..5f=%02x,%02x,%02x 8c=0x%lx\n",
                            DevBytes[0xf4], DevBytes[0x13d], *(PULONG)(DevBytes + 0x8c),
                            *(PULONG)(MpBytes + 0x1c), MpBytes[0x5d], MpBytes[0x5e], MpBytes[0x5f],
                            *(PULONG)(MpBytes + 0x8c));
                }
                if (PrivWords && OpenInfos[0].PrivateDriverDataSize >= 0x30)
                {
                    DPRINT1("DxgWddm:   priv[0..5]=%08lx %08lx %08lx %08lx %08lx %08lx [0x28]=%08lx\n",
                            PrivWords[0], PrivWords[1], PrivWords[2], PrivWords[3],
                            PrivWords[4], PrivWords[5], PrivWords[10]);
                }
                DxgkIntNvLogDelta("OpenAllocation FALLO");
            }
            ExFreePoolWithTag(OpenInfos, WDDM_TAG);
            ExFreePoolWithTag(AllocInfos, WDDM_TAG);
            return OpenStatus;
        }
    }

    if (OpenInfos)
        ExFreePoolWithTag(OpenInfos, WDDM_TAG);
    ExFreePoolWithTag(AllocInfos, WDDM_TAG);
    return STATUS_SUCCESS;

AllocationFailed:
    if (OpenInfos)
        ExFreePoolWithTag(OpenInfos, WDDM_TAG);
    ExFreePoolWithTag(AllocInfos, WDDM_TAG);
    return Status;
}

NTSTATUS
DxgWddmDestroyAllocation(
    _In_opt_ PDXGKRNL_DEVICE_ENTRY Device,
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY Entry,
    _In_opt_ PVOID MiniportResource,
    _In_ BOOLEAN DestroyResource)
{
    WDDM_DDI CloseAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiCloseAllocation;
    WDDM_DDI DestroyAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiDestroyAllocation;
    DXGKRNL_LOCKSTATE LockState;

    if (!MiniportResource)
        MiniportResource = Entry->MiniportResource;

    if (Entry->Locked && Entry->UserLockAddress && Entry->BackingMdl)
    {
        MmUnmapLockedPages(Entry->UserLockAddress, Entry->BackingMdl);
        Entry->UserLockAddress = NULL;
        Entry->Locked = FALSE;
    }

    if (DxgkMiniportIsWddm())
    {
        if (Entry->SegmentId == WDDM_APERTURE_SEGMENT && Entry->BackingMdl)
        {
            SIZE_T Pages = (Entry->Size + PAGE_SIZE - 1) / PAGE_SIZE;
            NTSTATUS Status;

            if (Pages == 0) Pages = 1;
            Status = DxgkIntWvUnmapAperture(Entry->MiniportAllocation,
                                            (SIZE_T)(Entry->SegmentAddress / PAGE_SIZE),
                                            Pages);
            if (!NT_SUCCESS(Status))
            {
                DPRINT1("DxgWddm: DestroyAllocation conserva MDL/allocation tras unmap fallido 0x%lx\n",
                        (ULONG)Status);
                return Status;
            }
        }

        if (Entry->MiniportDeviceAllocation && Device && Device->MiniportDeviceHandle &&
            DxgWddmDdiValid(CloseAlloc))
        {
            WDDM_ARG_CLOSEALLOCATION CloseArg;
            PVOID OpenHandle = Entry->MiniportDeviceAllocation;

            CloseArg.NumAllocations = 1;
            CloseArg.pOpenHandleList = &OpenHandle;

            DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
            CloseAlloc(Device->MiniportDeviceHandle, &CloseArg);
            DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
            Entry->MiniportDeviceAllocation = NULL;
        }

        if (Entry->MiniportAllocation && DxgWddmDdiValid(DestroyAlloc))
        {
            WDDM_ARG_DESTROYALLOCATION DestroyArg;
            PVOID AllocHandle = Entry->MiniportAllocation;

            RtlZeroMemory(&DestroyArg, sizeof(DestroyArg));
            DestroyArg.NumAllocations = 1;
            DestroyArg.pAllocationList = &AllocHandle;
            DestroyArg.hResource = MiniportResource;
            DestroyArg.Flags = DestroyResource ? 1 : 0;

            DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
            DestroyAlloc(g_MiniportDeviceContext, &DestroyArg);
            DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
            Entry->MiniportAllocation = NULL;
        }
    }
    if (Entry->MiniportOsHandle)
    {
        DxgkIntDestroyHandle(Entry->MiniportOsHandle);
        Entry->MiniportOsHandle = 0;
    }
    Entry->MiniportResource = NULL;

    if (Entry->SegmentAddress && Entry->SegmentReservedSize)
    {
        if (Entry->SegmentId == WDDM_APERTURE_SEGMENT)
            DxgWddmFreeApertureSpace(Entry->SegmentAddress, Entry->SegmentReservedSize);
        else if (Entry->SegmentId == WDDM_VRAM_SEGMENT)
            DxgWddmFreeVramSpace(Entry->SegmentAddress, Entry->SegmentReservedSize);
        Entry->SegmentAddress = 0;
        Entry->SegmentReservedSize = 0;
        Entry->GpuVirtualAddress = 0;
    }

    if (Entry->BackingMdl)
    {
        if (Entry->PagesFromMdl)
        {
            if (Entry->BackingMdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)
            {
                MmUnmapLockedPages(Entry->BackingMdl->MappedSystemVa, Entry->BackingMdl);
            }
            MmFreePagesFromMdl(Entry->BackingMdl);
            ExFreePool(Entry->BackingMdl);
            Entry->PagesFromMdl = FALSE;
        }
        else
        {
            if (Entry->MdlLocked)
            {
                MmUnlockPages(Entry->BackingMdl);
                Entry->MdlLocked = FALSE;
            }
            IoFreeMdl(Entry->BackingMdl);
        }
        Entry->BackingMdl = NULL;
    }
    Entry->WriteCombined = FALSE;

    if (Entry->PrivateDriverData)
    {
        ExFreePoolWithTag(Entry->PrivateDriverData, WDDM_TAG);
        Entry->PrivateDriverData = NULL;
        Entry->PrivateDriverDataSize = 0;
    }
    return STATUS_SUCCESS;
}

NTSTATUS
DxgWddmLockAllocation(
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY Entry,
    _Inout_ D3DKMT_LOCK *pLock)
{
    if (!Entry || !pLock)
        return STATUS_INVALID_PARAMETER;

    if (Entry->bUserMemory && Entry->pMemory)
    {
        pLock->pData = Entry->pMemory;
        pLock->GpuVirtualAddress = Entry->GpuVirtualAddress;
        Entry->Locked = TRUE;
        return STATUS_SUCCESS;
    }

    if (!Entry->BackingMdl && !Entry->pMemory && Entry->Size > 0 && Entry->Size <= (128 * 1024 * 1024))
    {
        SIZE_T AllocBytes = (Entry->Size + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1);
        PHYSICAL_ADDRESS Low, High, Skip;
        MEMORY_CACHING_TYPE CacheType = Entry->WriteCombined ? MmWriteCombined : MmCached;
        PMDL PagesMdl;

        Low.QuadPart = 0;
        High.QuadPart = 0xFFFFFFFFULL;
        Skip.QuadPart = 0;
        PagesMdl = MmAllocatePagesForMdlEx(Low, High, Skip, AllocBytes, CacheType, 0);
        if (PagesMdl && MmGetMdlByteCount(PagesMdl) >= AllocBytes)
        {
            Entry->BackingMdl = PagesMdl;
            Entry->PagesFromMdl = TRUE;
            Entry->MdlLocked = FALSE;
            Entry->bUserMemory = FALSE;
        }
        else
        {
            if (PagesMdl)
            {
                MmFreePagesFromMdl(PagesMdl);
                ExFreePool(PagesMdl);
            }
            if (AllocBytes <= (64 * 1024 * 1024))
            {
                Entry->pMemory = ExAllocatePoolWithTag(NonPagedPool, AllocBytes, 'dXaM');
                if (!Entry->pMemory)
                {
                    DPRINT1("DxgWddm: Lock sin memoria h=0x%lx seg=%lu sz=0x%Ix\n",
                            (ULONG)pLock->hAllocation, Entry->SegmentId, AllocBytes);
                    return STATUS_NO_MEMORY;
                }
                RtlZeroMemory(Entry->pMemory, AllocBytes);
                Entry->bUserMemory = FALSE;
            }
            else
            {
                DPRINT1("DxgWddm: Lock sin paginas MDL h=0x%lx seg=%lu sz=0x%Ix\n",
                        (ULONG)pLock->hAllocation, Entry->SegmentId, AllocBytes);
                return STATUS_NO_MEMORY;
            }
        }
    }

    if (Entry->pMemory && !Entry->BackingMdl)
    {
        SIZE_T AllocBytes = (Entry->Size < PAGE_SIZE) ? PAGE_SIZE :
                            ((Entry->Size + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1));
        Entry->BackingMdl = IoAllocateMdl(Entry->pMemory, (ULONG)AllocBytes, FALSE, FALSE, NULL);
        if (!Entry->BackingMdl)
        {
            DPRINT1("DxgWddm: Lock sin MDL h=0x%lx seg=%lu sz=0x%Ix\n",
                    (ULONG)pLock->hAllocation, Entry->SegmentId, AllocBytes);
            return STATUS_NO_MEMORY;
        }
        MmBuildMdlForNonPagedPool(Entry->BackingMdl);
    }

    if (!Entry->BackingMdl)
    {
        DPRINT1("DxgWddm: Lock no soportado h=0x%lx seg=%lu sz=0x%Ix\n",
                (ULONG)pLock->hAllocation, Entry->SegmentId, Entry->Size);
        return STATUS_NOT_SUPPORTED;
    }

    if (!Entry->UserLockAddress)
    {
        PVOID UserVa = NULL;
        _SEH2_TRY
        {
            UserVa = MmMapLockedPagesSpecifyCache(Entry->BackingMdl,
                                                  UserMode,
                                                  Entry->WriteCombined ? MmWriteCombined : MmCached,
                                                  NULL,
                                                  FALSE,
                                                  NormalPagePriority);
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            UserVa = NULL;
        }
        _SEH2_END;

        if (!UserVa)
            return STATUS_INSUFFICIENT_RESOURCES;

        Entry->UserLockAddress = UserVa;
    }

    Entry->Locked = TRUE;
    pLock->pData = Entry->UserLockAddress;
    pLock->GpuVirtualAddress = Entry->GpuVirtualAddress;
    DPRINT("DxgWddm: Lock OK h=0x%lx seg=%lu ptr=%p gpuVA=0x%llx fl=0x%lx\n",
           (ULONG)pLock->hAllocation, Entry->SegmentId,
           pLock->pData, pLock->GpuVirtualAddress, (ULONG)pLock->Flags.Value);
    return STATUS_SUCCESS;
}

NTSTATUS
DxgWddmUnlockAllocation(
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY Entry)
{
    if (!Entry)
        return STATUS_INVALID_PARAMETER;

    if (Entry->Locked && Entry->UserLockAddress && Entry->BackingMdl)
    {
        MmUnmapLockedPages(Entry->UserLockAddress, Entry->BackingMdl);
        Entry->UserLockAddress = NULL;
    }
    Entry->Locked = FALSE;
    return STATUS_SUCCESS;
}

/* Lo que pueden ocupar en total los bufferes de DMA de un contexto. */
#define WDDM_DMA_RING_BYTES (4 * 1024 * 1024)

static KSPIN_LOCK g_WddmDmaRingLock;

static
VOID
DxgWddmDeleteDmaBuffer(
    _In_ SIZE_T DmaSize,
    _Inout_ PDXGKRNL_DMA_BUFFER Buffer)
{
    if (Buffer->ApertureOffset)
    {
        if (DxgkMiniportIsWddm())
            DxgkIntWvUnmapAperture(NULL, (SIZE_T)(Buffer->ApertureOffset / PAGE_SIZE), DmaSize / PAGE_SIZE);
        DxgWddmFreeApertureSpace(Buffer->ApertureOffset, DmaSize);
    }
    if (Buffer->Mdl) IoFreeMdl(Buffer->Mdl);
    if (Buffer->DmaBuffer) ExFreePoolWithTag(Buffer->DmaBuffer, WDDM_TAG);
    if (Buffer->PrivateData) ExFreePoolWithTag(Buffer->PrivateData, WDDM_TAG);
    RtlZeroMemory(Buffer, sizeof(*Buffer));
}

/* Otro bufer de DMA como el que se crea con el contexto. */
static
NTSTATUS
DxgWddmCreateDmaBuffer(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Out_ PDXGKRNL_DMA_BUFFER Buffer)
{
    SIZE_T DmaSize = ROUND_TO_PAGES(Context->DmaBufferSize);
    SIZE_T PrivateSize = (Context->DmaBufferPrivateDataSize + 15) & ~((SIZE_T)15);
    NTSTATUS Status = STATUS_INSUFFICIENT_RESOURCES;

    RtlZeroMemory(Buffer, sizeof(*Buffer));

    Buffer->DmaBuffer = ExAllocatePoolWithTag(NonPagedPool, DmaSize, WDDM_TAG);
    Buffer->PrivateData = ExAllocatePoolWithTag(NonPagedPool, PrivateSize, WDDM_TAG);
    if (Buffer->DmaBuffer && Buffer->PrivateData)
        Buffer->Mdl = IoAllocateMdl(Buffer->DmaBuffer, (ULONG)DmaSize, FALSE, FALSE, NULL);
    if (Buffer->Mdl)
    {
        MmBuildMdlForNonPagedPool(Buffer->Mdl);
        Buffer->ApertureOffset = DxgWddmAllocApertureSpace(DmaSize, NULL);
    }
    if (Buffer->ApertureOffset)
    {
        Status = DxgkIntWvMapAperture(NULL,
                                      Buffer->Mdl,
                                      (SIZE_T)(Buffer->ApertureOffset / PAGE_SIZE),
                                      DmaSize / PAGE_SIZE);
    }

    if (!NT_SUCCESS(Status))
        DxgWddmDeleteDmaBuffer(DmaSize, Buffer);
    return Status;
}

/*
 * DxgWddmAcquireDmaBuffer: un bufer de DMA que la GPU ya no lee.
 *
 * El miniport escribe las ordenes en el bufer y la GPU las lee hasta que pasa
 * la valla del envio. Con un solo bufer por contexto, dos envios seguidos
 * borraban las ordenes del primero mientras la GPU las leia. Aqui se crea otro
 * bufer si los que hay siguen en uso, y solo se espera con todos ocupados.
 *
 * Se llama sin g_DxgkrnlMiniportLock: el DPC que avisa de la valla no lo
 * necesita, pero crear un bufer pasa por la cola de paginacion.
 */
static
NTSTATUS
DxgWddmAcquireDmaBuffer(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Out_ PULONG Slot)
{
    DXGK_DMA_RING_RESULT Result;
    LARGE_INTEGER Delay;
    NTSTATUS Status;
    ULONG Fence, Tries;
    KIRQL OldIrql;

    for (Tries = 0; Tries < 2000;)
    {
        KeAcquireSpinLock(&g_WddmDmaRingLock, &OldIrql);
        Result = DxgkDmaRingAcquire(&Context->DmaRing,
                                    DxgkIntGetNodeCompletedFence(Context->NodeOrdinal),
                                    Slot,
                                    &Fence);
        KeReleaseSpinLock(&g_WddmDmaRingLock, OldIrql);

        switch (Result)
        {
            case DxgkDmaRingReady:
                return STATUS_SUCCESS;

            case DxgkDmaRingGrow:
                Status = STATUS_INSUFFICIENT_RESOURCES;
                if ((*Slot + 1) * ROUND_TO_PAGES(Context->DmaBufferSize) <= WDDM_DMA_RING_BYTES)
                    Status = DxgWddmCreateDmaBuffer(Context, &Context->DmaBuffers[*Slot]);
                if (NT_SUCCESS(Status))
                    return STATUS_SUCCESS;

                KeAcquireSpinLock(&g_WddmDmaRingLock, &OldIrql);
                DxgkDmaRingGrowFailed(&Context->DmaRing, *Slot);
                KeReleaseSpinLock(&g_WddmDmaRingLock, OldIrql);
                break;

            case DxgkDmaRingWait:
                Status = DxgkIntWaitForFence(Context->NodeOrdinal, Fence, 2000);
                if (Status == STATUS_SUCCESS)
                    break;

                DPRINT1("DxgWddm: contexto 0x%lx nodo %lu: la valla %lu no llega (va por %lu)\n",
                        (ULONG)Context->hContext, Context->NodeOrdinal, Fence,
                        DxgkIntGetNodeCompletedFence(Context->NodeOrdinal));
                KeAcquireSpinLock(&g_WddmDmaRingLock, &OldIrql);
                DxgkDmaRingTimedOut(&Context->DmaRing, Fence);
                KeReleaseSpinLock(&g_WddmDmaRingLock, OldIrql);
                break;

            default:
                /* Otros hilos estan escribiendo en todos: acaban enseguida */
                Delay.QuadPart = -10000LL;
                KeDelayExecutionThread(KernelMode, FALSE, &Delay);
                Tries++;
                break;
        }
    }

    return STATUS_DEVICE_BUSY;
}

/* Fence: la valla del envio, o 0 si el bufer no llego a la GPU. */
static
VOID
DxgWddmReleaseDmaBuffer(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ ULONG Slot,
    _In_ ULONG Fence)
{
    KIRQL OldIrql;

    KeAcquireSpinLock(&g_WddmDmaRingLock, &OldIrql);
    DxgkDmaRingRelease(&Context->DmaRing, Slot, Fence);
    KeReleaseSpinLock(&g_WddmDmaRingLock, OldIrql);
}

NTSTATUS
DxgWddmCreateContext(
    _In_ PDXGKRNL_DEVICE_ENTRY Device,
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Inout_ D3DKMT_CREATECONTEXT *pCreateContext)
{
    WDDM_DDI CreateContext = (WDDM_DDI)g_MiniportInitData.DxgkDdiCreateContext;
    WDDM_ARG_CREATECONTEXT Arg;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;
    SIZE_T CmdSize, AllocBytes, PatchBytes, DmaSize, PrivSize;
    PVOID UserCmd = NULL, UserAlloc = NULL, UserPatch = NULL;

    if (!DxgkMiniportIsWddm() || !Device->MiniportDeviceHandle || !DxgWddmDdiValid(CreateContext))
        return STATUS_SUCCESS;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.hContext = (PVOID)(ULONG_PTR)Context->hContext;
    Arg.NodeOrdinal = pCreateContext->NodeOrdinal;
    Arg.EngineAffinity = pCreateContext->EngineAffinity ? pCreateContext->EngineAffinity : 1;
    /*
     * D3DDDI_CREATECONTEXTFLAGS (modo usuario: bit 0 = NullRendering, bit 1 = InitialData)
     * no coincide con DXGK_CREATECONTEXTFLAGS (kernel: bit 0 = SystemContext, bit 1 = GdiContext).
     * Pasar pCreateContext->Flags.Value en crudo hacia que un contexto NullRendering del UMD se
     * crease como SystemContext, pisando Adapter->PagingContext[NodeOrdinal] (+0x1eb4) y dejandolo
     * colgado al destruirse (BSOD CR2=0x10e4 en OpenAllocation). Un contexto UMD nunca es SystemContext.
     */
    Arg.Flags = 0;
    Arg.pPrivateDriverData = pCreateContext->pPrivateDriverData;
    Arg.PrivateDriverDataSize = pCreateContext->PrivateDriverDataSize;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = CreateContext(Device->MiniportDeviceHandle, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status))
    {
        static volatile LONG CtxFailLogCount = 0;
        if (InterlockedIncrement(&CtxFailLogCount) <= 4)
        {
            PUCHAR DevBytes = (PUCHAR)Device->MiniportDeviceHandle;
            PUCHAR ClientBytes = DevBytes ? *(PUCHAR *)(DevBytes + 0x3c) : NULL;
            PULONG PrivWords = (PULONG)Arg.pPrivateDriverData;

            DPRINT1("DxgWddm: CreateContext(node=%lu aff=0x%lx flags=0x%lx priv=%lu) FALLO 0x%lx\n",
                    (ULONG)Arg.NodeOrdinal, (ULONG)Arg.EngineAffinity, (ULONG)Arg.Flags,
                    (ULONG)Arg.PrivateDriverDataSize, (ULONG)Status);
            if (DevBytes)
            {
                DPRINT1("DxgWddm:   dev=%p 13d=%u ctxCnt=%lu client=%p client+48=0x%lx\n",
                        DevBytes, DevBytes[0x13d], *(PULONG)(DevBytes + 0x8c),
                        ClientBytes, ClientBytes ? *(PULONG)(ClientBytes + 0x48) : 0UL);
            }
            if (PrivWords && Arg.PrivateDriverDataSize >= 0x20)
            {
                DPRINT1("DxgWddm:   ctxPriv[0..7]=%08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                        PrivWords[0], PrivWords[1], PrivWords[2], PrivWords[3],
                        PrivWords[4], PrivWords[5], PrivWords[6], PrivWords[7]);
            }
            DxgkIntNvLogDelta("CreateContext FALLO");
        }
        return Status;
    }

    Context->MiniportContext = Arg.hContext;
    Context->MiniportDeviceHandle = Device->MiniportDeviceHandle;
    Context->WaitForCompletion = FALSE;
    Context->NodeOrdinal = Arg.NodeOrdinal;
    Context->EngineAffinity = Arg.EngineAffinity;
    Context->DmaBufferSize = Arg.DmaBufferSize ? Arg.DmaBufferSize : (64 * 1024);
    Context->DmaBufferSegmentSet = Arg.DmaBufferSegmentSet;
    Context->DmaBufferPrivateDataSize = Arg.DmaBufferPrivateDataSize ? Arg.DmaBufferPrivateDataSize : 4096;
    Context->AllocationListSize = Arg.AllocationListSize ? Arg.AllocationListSize : 256;
    Context->PatchLocationListSize = Arg.PatchLocationListSize ? Arg.PatchLocationListSize : 512;

    CmdSize = (Context->DmaBufferSize + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1);
    AllocBytes = (Context->AllocationListSize * sizeof(D3DDDI_ALLOCATIONLIST) + PAGE_SIZE - 1) &
                 ~((SIZE_T)PAGE_SIZE - 1);
    PatchBytes = (Context->PatchLocationListSize * sizeof(D3DDDI_PATCHLOCATIONLIST) + PAGE_SIZE - 1) &
                 ~((SIZE_T)PAGE_SIZE - 1);

    Status = ZwAllocateVirtualMemory(NtCurrentProcess(), &UserCmd, 0, &CmdSize,
                                     MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (NT_SUCCESS(Status))
    {
        Status = ZwAllocateVirtualMemory(NtCurrentProcess(), &UserAlloc, 0, &AllocBytes,
                                         MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    }
    if (NT_SUCCESS(Status))
    {
        Status = ZwAllocateVirtualMemory(NtCurrentProcess(), &UserPatch, 0, &PatchBytes,
                                         MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    }

    DmaSize = (Context->DmaBufferSize + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1);
    PrivSize = (Context->DmaBufferPrivateDataSize + 15) & ~((SIZE_T)15);

    if (NT_SUCCESS(Status))
    {
        Context->DmaBufferKernel = ExAllocatePoolWithTag(NonPagedPool, DmaSize, WDDM_TAG);
        Context->DmaPrivateKernel = ExAllocatePoolWithTag(NonPagedPool, PrivSize, WDDM_TAG);
        if (!Context->DmaBufferKernel || !Context->DmaPrivateKernel)
            Status = STATUS_NO_MEMORY;
    }

    if (!NT_SUCCESS(Status))
    {
        SIZE_T Zero = 0;
        if (UserCmd) ZwFreeVirtualMemory(NtCurrentProcess(), &UserCmd, &Zero, MEM_RELEASE);
        if (UserAlloc) ZwFreeVirtualMemory(NtCurrentProcess(), &UserAlloc, &Zero, MEM_RELEASE);
        if (UserPatch) ZwFreeVirtualMemory(NtCurrentProcess(), &UserPatch, &Zero, MEM_RELEASE);
        if (Context->DmaBufferKernel) ExFreePoolWithTag(Context->DmaBufferKernel, WDDM_TAG);
        if (Context->DmaPrivateKernel) ExFreePoolWithTag(Context->DmaPrivateKernel, WDDM_TAG);
        Context->DmaBufferKernel = NULL;
        Context->DmaPrivateKernel = NULL;
        DxgWddmDestroyContext(Context);
        return Status;
    }

    RtlZeroMemory(Context->DmaBufferKernel, DmaSize);
    RtlZeroMemory(Context->DmaPrivateKernel, PrivSize);

    Context->DmaBufferMdl = IoAllocateMdl(Context->DmaBufferKernel, (ULONG)DmaSize, FALSE, FALSE, NULL);
    if (!Context->DmaBufferMdl)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
    }
    else
    {
        ULONGLONG AperOff = DxgWddmAllocApertureSpace(DmaSize, NULL);
        if (!AperOff)
        {
            Status = STATUS_INSUFFICIENT_RESOURCES;
        }
        else
        {
            MmBuildMdlForNonPagedPool(Context->DmaBufferMdl);
            Context->DmaBufferApertureOffset = AperOff;
            Status = DxgkIntWvMapAperture(NULL,
                                          Context->DmaBufferMdl,
                                          (SIZE_T)(AperOff / PAGE_SIZE),
                                          DmaSize / PAGE_SIZE);
        }
    }

    if (!NT_SUCCESS(Status))
    {
        SIZE_T Zero = 0;
        if (UserCmd) ZwFreeVirtualMemory(NtCurrentProcess(), &UserCmd, &Zero, MEM_RELEASE);
        if (UserAlloc) ZwFreeVirtualMemory(NtCurrentProcess(), &UserAlloc, &Zero, MEM_RELEASE);
        if (UserPatch) ZwFreeVirtualMemory(NtCurrentProcess(), &UserPatch, &Zero, MEM_RELEASE);
        DxgWddmDestroyContext(Context);
        return Status;
    }

    Context->DmaBuffers[0].DmaBuffer = Context->DmaBufferKernel;
    Context->DmaBuffers[0].PrivateData = Context->DmaPrivateKernel;
    Context->DmaBuffers[0].Mdl = Context->DmaBufferMdl;
    Context->DmaBuffers[0].ApertureOffset = Context->DmaBufferApertureOffset;

    Context->UserCommandBuffer = UserCmd;
    Context->UserAllocationList = UserAlloc;
    Context->UserPatchLocationList = UserPatch;

    pCreateContext->pCommandBuffer = UserCmd;
    pCreateContext->CommandBufferSize = Context->DmaBufferSize;
    pCreateContext->pAllocationList = (D3DDDI_ALLOCATIONLIST *)UserAlloc;
    pCreateContext->AllocationListSize = Context->AllocationListSize;
    pCreateContext->pPatchLocationList = (D3DDDI_PATCHLOCATIONLIST *)UserPatch;
    pCreateContext->PatchLocationListSize = Context->PatchLocationListSize;
    pCreateContext->CommandBuffer = WDDM_APERTURE_GPU_BASE + Context->DmaBufferApertureOffset;

    DPRINT("DxgWddm: CreateContext OK h=0x%lx mp=%p node=%lu ufl=0x%lx priv=%lu dma=%lu alloc=%lu patch=%lu aper=0x%llx\n",
           (ULONG)Context->hContext, Context->MiniportContext, Context->NodeOrdinal,
           (ULONG)pCreateContext->Flags.Value, (ULONG)pCreateContext->PrivateDriverDataSize,
           Context->DmaBufferSize, Context->AllocationListSize, Context->PatchLocationListSize,
           Context->DmaBufferApertureOffset);

    return STATUS_SUCCESS;
}

VOID
DxgWddmDestroyContext(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context)
{
    WDDM_DDI_1 DestroyCtx = (WDDM_DDI_1)g_MiniportInitData.DxgkDdiDestroyContext;
    DXGKRNL_LOCKSTATE LockState;
    ULONG i;

    /* El primero se suelta con los campos del contexto */
    for (i = 1; i < DXGK_DMA_RING_SLOTS; i++)
        DxgWddmDeleteDmaBuffer(ROUND_TO_PAGES(Context->DmaBufferSize), &Context->DmaBuffers[i]);
    RtlZeroMemory(&Context->DmaBuffers[0], sizeof(Context->DmaBuffers[0]));

    if (Context->DmaBufferMdl)
    {
        SIZE_T Pages = (Context->DmaBufferSize + PAGE_SIZE - 1) / PAGE_SIZE;
        if (DxgkMiniportIsWddm() && Pages && Context->DmaBufferApertureOffset)
            DxgkIntWvUnmapAperture(NULL, (SIZE_T)(Context->DmaBufferApertureOffset / PAGE_SIZE), Pages);
        if (Context->DmaBufferApertureOffset && Pages)
            DxgWddmFreeApertureSpace(Context->DmaBufferApertureOffset, (ULONGLONG)Pages * PAGE_SIZE);
        Context->DmaBufferApertureOffset = 0;
        IoFreeMdl(Context->DmaBufferMdl);
        Context->DmaBufferMdl = NULL;
    }

    if (Context->DmaBufferKernel)
    {
        ExFreePoolWithTag(Context->DmaBufferKernel, WDDM_TAG);
        Context->DmaBufferKernel = NULL;
    }
    if (Context->DmaPrivateKernel)
    {
        ExFreePoolWithTag(Context->DmaPrivateKernel, WDDM_TAG);
        Context->DmaPrivateKernel = NULL;
    }

    if (Context->MiniportContext && DxgkMiniportIsWddm() && DxgWddmDdiValid(DestroyCtx))
    {
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        DestroyCtx(Context->MiniportContext);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        Context->MiniportContext = NULL;
    }

    if (Context->OwnerProcessId == PsGetCurrentProcessId())
    {
        SIZE_T Zero = 0;
        if (Context->UserCommandBuffer)
            ZwFreeVirtualMemory(NtCurrentProcess(), &Context->UserCommandBuffer, &Zero, MEM_RELEASE);
        if (Context->UserAllocationList)
            ZwFreeVirtualMemory(NtCurrentProcess(), &Context->UserAllocationList, &Zero, MEM_RELEASE);
        if (Context->UserPatchLocationList)
            ZwFreeVirtualMemory(NtCurrentProcess(), &Context->UserPatchLocationList, &Zero, MEM_RELEASE);
    }

    Context->UserCommandBuffer = NULL;
    Context->UserAllocationList = NULL;
    Context->UserPatchLocationList = NULL;
}

NTSTATUS
DxgWddmRender(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Inout_ D3DKMT_RENDER *pRender)
{
    WDDM_DDI RenderDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiRender;
    WDDM_DDI PatchDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiPatch;
    WDDM_DDI SubmitDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiSubmitCommand;
    PUCHAR CmdCopy = NULL;
    SIZE_T CmdCopyLen = 0;
    WDDM_ALLOCATIONLIST *DxgAllocList = NULL;
    D3DDDI_PATCHLOCATIONLIST *PatchIn = NULL;
    D3DDDI_PATCHLOCATIONLIST *PatchOut = NULL;
    ULONG AllocCount = pRender->AllocationCount;
    ULONG PatchCount = pRender->PatchLocationCount;
    WDDM_ARG_RENDER RenderArg;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status = STATUS_SUCCESS;
    PDXGKRNL_DMA_BUFFER Buffer = NULL;
    ULONG BufferSlot = 0, BufferFence = 0;
    ULONG i;

    if (!Context->MiniportContext || !Context->DmaBufferKernel || !DxgWddmDdiValid(RenderDdi))
        return STATUS_DEVICE_NOT_READY;

    if (pRender->CommandLength > Context->DmaBufferSize ||
        pRender->CommandOffset + pRender->CommandLength > Context->DmaBufferSize)
    {
        return STATUS_INVALID_PARAMETER;
    }

    if (AllocCount > Context->AllocationListSize || PatchCount > Context->PatchLocationListSize)
        return STATUS_INVALID_PARAMETER;

    if (pRender->CommandLength > 0)
    {
        PVOID SrcUser = pRender->Flags.RenderKm ?
                        (PVOID)(ULONG_PTR)pRender->pNewCommandBuffer :
                        Context->UserCommandBuffer;
        SIZE_T CopyLen = pRender->CommandLength;

        if (!SrcUser)
            return STATUS_INVALID_PARAMETER;

        /*
         * En WDDM, DxgkDdiRender recibe normalmente el puntero directo al
         * UserCommandBuffer completo (DmaBufferSize bytes). El ICD nvoglv32
         * envia CommandLength=17 (0x11) mientras deposita la cabecera NVDA
         * extendida completa (>0x268 bytes) en UserCommandBuffer, y nvlddmkm
         * (0xdd728 / 0xded5e) solo comprueba CommandLength >= 0x10 y lee mas
         * alla de +0x10. Copiar solo CommandLength truncaba la cabecera y
         * provocaba lecturas de basura del pool (0xc00000e8 / 0xc000000d).
         */
        if (pRender->CommandOffset < Context->DmaBufferSize)
            CopyLen = Context->DmaBufferSize - pRender->CommandOffset;

        CmdCopy = ExAllocatePoolWithTag(NonPagedPool, CopyLen, WDDM_TAG);
        if (!CmdCopy)
            return STATUS_NO_MEMORY;
        CmdCopyLen = CopyLen;

        _SEH2_TRY
        {
            ProbeForRead((PUCHAR)SrcUser + pRender->CommandOffset, CopyLen, 1);
            RtlCopyMemory(CmdCopy, (PUCHAR)SrcUser + pRender->CommandOffset, CopyLen);
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = STATUS_ACCESS_VIOLATION;
        }
        _SEH2_END;

        if (!NT_SUCCESS(Status))
            goto Cleanup;
    }

    if (AllocCount > 0)
    {
        D3DDDI_ALLOCATIONLIST *UserAl = pRender->Flags.RenderKm ?
                                        (D3DDDI_ALLOCATIONLIST *)(ULONG_PTR)pRender->pNewAllocationList :
                                        (D3DDDI_ALLOCATIONLIST *)Context->UserAllocationList;
        D3DDDI_ALLOCATIONLIST *TmpAl;

        if (!UserAl)
        {
            Status = STATUS_INVALID_PARAMETER;
            goto Cleanup;
        }

        TmpAl = ExAllocatePoolWithTag(NonPagedPool, AllocCount * sizeof(D3DDDI_ALLOCATIONLIST), WDDM_TAG);
        DxgAllocList = ExAllocatePoolWithTag(NonPagedPool, AllocCount * sizeof(WDDM_ALLOCATIONLIST), WDDM_TAG);
        if (!TmpAl || !DxgAllocList)
        {
            if (TmpAl) ExFreePoolWithTag(TmpAl, WDDM_TAG);
            Status = STATUS_NO_MEMORY;
            goto Cleanup;
        }

        _SEH2_TRY
        {
            ProbeForRead(UserAl, AllocCount * sizeof(D3DDDI_ALLOCATIONLIST), 1);
            RtlCopyMemory(TmpAl, UserAl, AllocCount * sizeof(D3DDDI_ALLOCATIONLIST));
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = STATUS_ACCESS_VIOLATION;
        }
        _SEH2_END;

        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(TmpAl, WDDM_TAG);
            goto Cleanup;
        }

        RtlZeroMemory(DxgAllocList, AllocCount * sizeof(WDDM_ALLOCATIONLIST));
        for (i = 0; i < AllocCount; i++)
        {
            PDXGKRNL_ALLOCATION_ENTRY Alloc = DxgIntAllocationFind(TmpAl[i].hAllocation);
            if (Alloc)
            {
                DxgAllocList[i].hDeviceSpecificAllocation =
                    Alloc->MiniportDeviceAllocation ? Alloc->MiniportDeviceAllocation : Alloc->MiniportAllocation;
                DxgAllocList[i].WriteOperation = TmpAl[i].WriteOperation;
                DxgAllocList[i].SegmentId = Alloc->SegmentId;
                DxgAllocList[i].PhysicalAddress = Alloc->SegmentAddress;
            }
        }
        ExFreePoolWithTag(TmpAl, WDDM_TAG);
    }

    if (PatchCount > 0)
    {
        D3DDDI_PATCHLOCATIONLIST *UserPl = pRender->Flags.RenderKm ?
                                           (D3DDDI_PATCHLOCATIONLIST *)(ULONG_PTR)pRender->pNewPatchLocationList :
                                           (D3DDDI_PATCHLOCATIONLIST *)Context->UserPatchLocationList;
        if (!UserPl)
        {
            Status = STATUS_INVALID_PARAMETER;
            goto Cleanup;
        }

        PatchIn = ExAllocatePoolWithTag(NonPagedPool, PatchCount * sizeof(D3DDDI_PATCHLOCATIONLIST), WDDM_TAG);
        if (!PatchIn)
        {
            Status = STATUS_NO_MEMORY;
            goto Cleanup;
        }

        _SEH2_TRY
        {
            ProbeForRead(UserPl, PatchCount * sizeof(D3DDDI_PATCHLOCATIONLIST), 1);
            RtlCopyMemory(PatchIn, UserPl, PatchCount * sizeof(D3DDDI_PATCHLOCATIONLIST));
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = STATUS_ACCESS_VIOLATION;
        }
        _SEH2_END;

        if (!NT_SUCCESS(Status))
            goto Cleanup;
    }

    PatchOut = ExAllocatePoolWithTag(NonPagedPool,
                                     Context->PatchLocationListSize * sizeof(D3DDDI_PATCHLOCATIONLIST),
                                     WDDM_TAG);
    if (!PatchOut)
    {
        Status = STATUS_NO_MEMORY;
        goto Cleanup;
    }
    RtlZeroMemory(PatchOut, Context->PatchLocationListSize * sizeof(D3DDDI_PATCHLOCATIONLIST));

    Status = DxgWddmAcquireDmaBuffer(Context, &BufferSlot);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    Buffer = &Context->DmaBuffers[BufferSlot];
    RtlZeroMemory(Buffer->DmaBuffer, Context->DmaBufferSize);
    RtlZeroMemory(Buffer->PrivateData, Context->DmaBufferPrivateDataSize);

    RtlZeroMemory(&RenderArg, sizeof(RenderArg));
    RenderArg.pCommand = CmdCopy;
    RenderArg.CommandLength = pRender->CommandLength;
    RenderArg.pDmaBuffer = Buffer->DmaBuffer;
    RenderArg.DmaSize = Context->DmaBufferSize;
    RenderArg.pDmaBufferPrivateData = Buffer->PrivateData;
    RenderArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
    RenderArg.pAllocationList = DxgAllocList;
    RenderArg.AllocationListSize = AllocCount;
    RenderArg.pPatchLocationListIn = PatchIn;
    RenderArg.PatchLocationListInSize = PatchCount;
    RenderArg.pPatchLocationListOut = PatchOut;
    RenderArg.PatchLocationListOutSize = Context->PatchLocationListSize;
    RenderArg.MultipassOffset = 0;
    RenderArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
    RenderArg.DmaBufferPhysicalAddress = Buffer->ApertureOffset;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = RenderDdi(Context->MiniportContext, &RenderArg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (NT_SUCCESS(Status))
    {
        static volatile LONG RenderLogCount = 0;
        ULONG DmaWritten = (ULONG)((PUCHAR)RenderArg.pDmaBuffer - (PUCHAR)Buffer->DmaBuffer);
        ULONG PrivWritten = (ULONG)((PUCHAR)RenderArg.pDmaBufferPrivateData - (PUCHAR)Buffer->PrivateData);
        ULONG PatchOutUsed = (ULONG)(RenderArg.pPatchLocationListOut - PatchOut);
        ULONG FenceId;
        NTSTATUS PatchStatus = STATUS_SUCCESS;
        NTSTATUS SubmitStatus = STATUS_SUCCESS;

        /* Orden global de locks: g_DxgkrnlMiniportLock -> SubmissionMutex */
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        DxgWddmLockSubmission();
        FenceId = 0;

        /* nvlddmkm escribe su cabecera privada en pDmaBufferPrivateData sin avanzar el puntero */
        if (PrivWritten == 0 || PrivWritten > Context->DmaBufferPrivateDataSize)
            PrivWritten = Context->DmaBufferPrivateDataSize;

        if (DmaWritten > 0 && DmaWritten <= Context->DmaBufferSize)
        {
            BOOLEAN Submitted = FALSE;

            FenceId = DxgWddmNextSubmissionFence(Context->NodeOrdinal);
            if (DxgWddmDdiValid(PatchDdi))
            {
                WDDM_ARG_PATCH PatchArg;

                RtlZeroMemory(&PatchArg, sizeof(PatchArg));
                PatchArg.hContext = Context->MiniportContext;
                PatchArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
                PatchArg.DmaBufferPhysicalAddress = Buffer->ApertureOffset;
                PatchArg.pDmaBuffer = Buffer->DmaBuffer;
                PatchArg.DmaBufferSize = Context->DmaBufferSize;
                PatchArg.DmaBufferSubmissionStartOffset = 0;
                PatchArg.DmaBufferSubmissionEndOffset = DmaWritten;
                PatchArg.pDmaBufferPrivateData = Buffer->PrivateData;
                PatchArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
                PatchArg.DmaBufferPrivateDataSubmissionStartOffset = 0;
                PatchArg.DmaBufferPrivateDataSubmissionEndOffset = PrivWritten;
                PatchArg.pAllocationList = DxgAllocList;
                PatchArg.AllocationListSize = AllocCount;
                PatchArg.pPatchLocationList = PatchOut;
                PatchArg.PatchLocationListSize = Context->PatchLocationListSize;
                PatchArg.PatchLocationListSubmissionStart = 0;
                PatchArg.PatchLocationListSubmissionLength = PatchOutUsed;
                PatchArg.SubmissionFenceId = FenceId;
                PatchArg.Flags = 0;
                PatchArg.EngineOrdinal = 0;

                Status = PatchDdi(g_MiniportDeviceContext, &PatchArg);
                PatchStatus = Status;
            }

            if (NT_SUCCESS(Status) && DxgWddmDdiValid(SubmitDdi))
            {
                WDDM_ARG_SUBMITCOMMAND SubmitArg;
                KIRQL OldIrql;

                RtlZeroMemory(&SubmitArg, sizeof(SubmitArg));
                SubmitArg.hContext = Context->MiniportContext;
                SubmitArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
                SubmitArg.DmaBufferPhysicalAddress = Buffer->ApertureOffset;
                SubmitArg.DmaBufferSize = Context->DmaBufferSize;
                SubmitArg.DmaBufferSubmissionStartOffset = 0;
                SubmitArg.DmaBufferSubmissionEndOffset = DmaWritten;
                SubmitArg.pDmaBufferPrivateData = Buffer->PrivateData;
                SubmitArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
                SubmitArg.DmaBufferPrivateDataSubmissionStartOffset = 0;
                SubmitArg.DmaBufferPrivateDataSubmissionEndOffset = PrivWritten;
                SubmitArg.SubmissionFenceId = FenceId;
                SubmitArg.Flags = 0;
                SubmitArg.EngineOrdinal = 0;
                SubmitArg.DmaBufferVirtualAddress = WDDM_APERTURE_GPU_BASE + Buffer->ApertureOffset;
                SubmitArg.NodeOrdinal = Context->NodeOrdinal;

                KeMemoryBarrier();
                KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
                Status = SubmitDdi(g_MiniportDeviceContext, &SubmitArg);
                KeLowerIrql(OldIrql);
                SubmitStatus = Status;

                if (NT_SUCCESS(Status))
                {
                    Context->LastSubmittedFence = FenceId;
                    BufferFence = FenceId;
                    Submitted = TRUE;
                }
            }

            if (!Submitted)
                DxgWddmRollbackSubmissionFence(Context->NodeOrdinal, FenceId);
        }
        DxgWddmUnlockSubmission();
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

        if (!NT_SUCCESS(Status) && InterlockedIncrement(&RenderLogCount) <= 8)
        {
            DPRINT1("DxgWddm: Render(ctx=0x%lx cmd=%lu alloc=%lu patch=%lu) dma=%lu patchOut=%lu patch=0x%lx submit=0x%lx fence=%lu\n",
                    (ULONG)Context->hContext, (ULONG)pRender->CommandLength, AllocCount, PatchCount,
                    DmaWritten, PatchOutUsed, (ULONG)PatchStatus, (ULONG)SubmitStatus, FenceId);
            DxgkIntProbeGpuFault("Render+Submit");
        }
    }
    else
    {
        static volatile LONG RenderFailLogCount = 0;
        DPRINT1("DxgWddm: DxgkDdiRender(ctx=0x%lx off=%lu cmd=%lu alloc=%lu patch=%lu fl=0x%lx) FALLO 0x%lx\n",
                (ULONG)Context->hContext, (ULONG)pRender->CommandOffset, (ULONG)pRender->CommandLength,
                AllocCount, PatchCount, *(const ULONG *)&pRender->Flags, (ULONG)Status);
        if (InterlockedIncrement(&RenderFailLogCount) <= 4)
        {
            if (CmdCopy && CmdCopyLen >= 48)
            {
                const ULONG *W = (const ULONG *)CmdCopy;
                DPRINT1("DxgWddm:   cmd[0..7]=%08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                        W[0], W[1], W[2], W[3], W[4], W[5], W[6], W[7]);
                DPRINT1("DxgWddm:   cmd[8..11]=%08lx %08lx %08lx %08lx\n",
                        W[8], W[9], W[10], W[11]);
            }
            if (DxgAllocList && AllocCount > 0)
            {
                ULONG Lim = min(AllocCount, 6UL);
                for (i = 0; i < Lim; i++)
                {
                    PUCHAR Da = (PUCHAR)DxgAllocList[i].hDeviceSpecificAllocation;
                    ULONGLONG DaVa = Da ? *(const ULONGLONG *)(Da + 0x18) : 0ULL;
                    DPRINT1("DxgWddm:   al[%lu] dev=%p seg=%u addr=0x%llx daVa=0x%llx\n",
                            i, Da, DxgAllocList[i].SegmentId, DxgAllocList[i].PhysicalAddress, DaVa);
                }
            }
            DxgkIntNvLogDelta("Render FALLO");
            DxgkIntProbeGpuFault("Render FALLO");
            DxgkIntProbeChannels("Render FALLO");
        }
    }

    if (NT_SUCCESS(Status))
    {
        pRender->pNewCommandBuffer = Context->UserCommandBuffer;
        pRender->NewCommandBufferSize = Context->DmaBufferSize;
        pRender->pNewAllocationList = (D3DDDI_ALLOCATIONLIST *)Context->UserAllocationList;
        pRender->NewAllocationListSize = Context->AllocationListSize;
        pRender->pNewPatchLocationList = (D3DDDI_PATCHLOCATIONLIST *)Context->UserPatchLocationList;
        pRender->NewPatchLocationListSize = Context->PatchLocationListSize;
        pRender->QueuedBufferCount = 0;
        pRender->NewCommandBuffer = WDDM_APERTURE_GPU_BASE + Context->DmaBufferApertureOffset;
    }

Cleanup:
    if (Buffer) DxgWddmReleaseDmaBuffer(Context, BufferSlot, BufferFence);
    if (PatchOut) ExFreePoolWithTag(PatchOut, WDDM_TAG);
    if (PatchIn) ExFreePoolWithTag(PatchIn, WDDM_TAG);
    if (DxgAllocList) ExFreePoolWithTag(DxgAllocList, WDDM_TAG);
    if (CmdCopy) ExFreePoolWithTag(CmdCopy, WDDM_TAG);
    return Status;
}

NTSTATUS
DxgWddmInitializePresentContext(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ PVOID MiniportDeviceHandle,
    _In_ PVOID MiniportContext,
    _In_ ULONG NodeOrdinal,
    _In_ ULONG DmaBufferSize,
    _In_ ULONG DmaBufferPrivateDataSize,
    _In_ ULONG AllocationListSize,
    _In_ ULONG PatchLocationListSize)
{
    SIZE_T DmaSize, PrivateSize;
    ULONGLONG AperOff;
    NTSTATUS Status;

    if (!Context || !MiniportDeviceHandle || !MiniportContext)
        return STATUS_INVALID_PARAMETER;

    if (Context->DmaBufferKernel)
        return (Context->MiniportContext == MiniportContext &&
                Context->MiniportDeviceHandle == MiniportDeviceHandle) ?
               STATUS_SUCCESS : STATUS_INVALID_HANDLE;

    if (!DmaBufferSize)
        DmaBufferSize = 64 * 1024;
    if (!DmaBufferPrivateDataSize)
        DmaBufferPrivateDataSize = 4096;
    if (!AllocationListSize)
        AllocationListSize = 256;
    if (!PatchLocationListSize)
        PatchLocationListSize = 512;

    DmaSize = (DmaBufferSize + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1);
    PrivateSize = (DmaBufferPrivateDataSize + 15) & ~((SIZE_T)15);

    Context->DmaBufferKernel = ExAllocatePoolWithTag(NonPagedPool, DmaSize, WDDM_TAG);
    Context->DmaPrivateKernel = ExAllocatePoolWithTag(NonPagedPool, PrivateSize, WDDM_TAG);
    if (!Context->DmaBufferKernel || !Context->DmaPrivateKernel)
    {
        Status = STATUS_NO_MEMORY;
        goto Cleanup;
    }

    RtlZeroMemory(Context->DmaBufferKernel, DmaSize);
    RtlZeroMemory(Context->DmaPrivateKernel, PrivateSize);

    Context->DmaBufferMdl = IoAllocateMdl(Context->DmaBufferKernel,
                                          (ULONG)DmaSize,
                                          FALSE,
                                          FALSE,
                                          NULL);
    if (!Context->DmaBufferMdl)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }

    MmBuildMdlForNonPagedPool(Context->DmaBufferMdl);
    AperOff = DxgWddmAllocApertureSpace(DmaSize, NULL);
    if (!AperOff)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }
    Status = DxgkIntWvMapAperture(NULL,
                                  Context->DmaBufferMdl,
                                  (SIZE_T)(AperOff / PAGE_SIZE),
                                  DmaSize / PAGE_SIZE);
    if (!NT_SUCCESS(Status))
    {
        DxgWddmFreeApertureSpace(AperOff, DmaSize);
        goto Cleanup;
    }

    Context->MiniportDeviceHandle = MiniportDeviceHandle;
    Context->MiniportContext = MiniportContext;
    Context->NodeOrdinal = NodeOrdinal;
    Context->DmaBufferSize = DmaBufferSize;
    Context->DmaBufferPrivateDataSize = DmaBufferPrivateDataSize;
    Context->AllocationListSize = AllocationListSize;
    Context->PatchLocationListSize = PatchLocationListSize;
    Context->DmaBufferApertureOffset = AperOff;
    Context->LastSubmittedFence = 0;
    Context->WaitForCompletion = TRUE;

    DPRINT1("DxgWddm: contexto Present sistema mp=%p dev=%p node=%lu dma=%lu aper=0x%llx\n",
            MiniportContext, MiniportDeviceHandle, NodeOrdinal,
            DmaBufferSize, AperOff);
    return STATUS_SUCCESS;

Cleanup:
    if (Context->DmaBufferMdl)
    {
        IoFreeMdl(Context->DmaBufferMdl);
        Context->DmaBufferMdl = NULL;
    }
    if (Context->DmaBufferKernel)
    {
        ExFreePoolWithTag(Context->DmaBufferKernel, WDDM_TAG);
        Context->DmaBufferKernel = NULL;
    }
    if (Context->DmaPrivateKernel)
    {
        ExFreePoolWithTag(Context->DmaPrivateKernel, WDDM_TAG);
        Context->DmaPrivateKernel = NULL;
    }
    return Status;
}

ULONG
DxgWddmQueryShadowPitch(
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    WDDM_DDI GetStandard = (WDDM_DDI)g_MiniportInitData.DxgkDdiGetStandardAllocationDriverData;
    WDDM_ARG_GETSTANDARDALLOCATION Arg;
    D3DKMDT_SHADOWSURFACEDATA ShadowData;
    PUCHAR PrivateData = NULL;
    ULONG MinPitch = Width * sizeof(ULONG);
    ULONG PrivateSize, ResourceSize;
    NTSTATUS Status;
    DXGKRNL_LOCKSTATE LockState;

    if (!Width || !Height || !g_MiniportDeviceContext || !DxgWddmDdiValid(GetStandard))
        return MinPitch;

    RtlZeroMemory(&ShadowData, sizeof(ShadowData));
    ShadowData.Width = Width;
    ShadowData.Height = Height;
    ShadowData.Format = D3DDDIFMT_X8R8G8B8;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
    Arg.pData = &ShadowData;
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = GetStandard(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    if (!NT_SUCCESS(Status))
        return MinPitch;

    if (ShadowData.Pitch >= MinPitch && (ShadowData.Pitch & 3) == 0)
        return ShadowData.Pitch;

    PrivateSize = Arg.AllocationPrivateDriverDataSize;
    ResourceSize = Arg.ResourcePrivateDriverDataSize;
    if (!PrivateSize || PrivateSize > 0x800 || ResourceSize > 0x800)
        return MinPitch;

    PrivateData = ExAllocatePoolWithTag(NonPagedPool, PrivateSize + ResourceSize, WDDM_TAG);
    if (!PrivateData)
        return MinPitch;
    RtlZeroMemory(PrivateData, PrivateSize + ResourceSize);

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
    Arg.pData = &ShadowData;
    Arg.pAllocationPrivateDriverData = PrivateData;
    Arg.AllocationPrivateDriverDataSize = PrivateSize;
    Arg.pResourcePrivateDriverData = ResourceSize ? PrivateData + PrivateSize : NULL;
    Arg.ResourcePrivateDriverDataSize = ResourceSize;
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = GetStandard(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    ExFreePoolWithTag(PrivateData, WDDM_TAG);
    if (NT_SUCCESS(Status) && ShadowData.Pitch >= MinPitch && (ShadowData.Pitch & 3) == 0)
        return ShadowData.Pitch;

    return MinPitch;
}

NTSTATUS
DxgWddmCreateShadowSurface(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ PVOID ShadowMemory,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Pitch,
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY ShadowEntry)
{
    WDDM_DDI GetStandard = (WDDM_DDI)g_MiniportInitData.DxgkDdiGetStandardAllocationDriverData;
    WDDM_DDI CreateAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiCreateAllocation;
    WDDM_DDI OpenAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiOpenAllocation;
    DXGKRNL_DEVICE_ENTRY Device;
    WDDM_ARG_GETSTANDARDALLOCATION Arg;
    D3DKMDT_SHADOWSURFACEDATA ShadowData;
    DXGKARG_CREATEALLOCATION CreateArg;
    DXGK_ALLOCATIONINFO Info;
    WDDM_ARG_OPENALLOCATION OpenArg;
    WDDM_OPENALLOCATIONINFO OpenInfo;
    PUCHAR PrivateData = NULL;
    ULONG PrivateSize, ResourceSize, ShadowBytes, BackingBytes;
    ULONG EffectivePitch;
    ULONGLONG AperOff;
    NTSTATUS Status;
    DXGKRNL_LOCKSTATE LockState;

    if (!Context || !Context->MiniportDeviceHandle || !ShadowMemory ||
        !Width || !Height || !ShadowEntry ||
        !DxgWddmDdiValid(GetStandard) || !DxgWddmDdiValid(CreateAlloc) ||
        !DxgWddmDdiValid(OpenAlloc))
    {
        return STATUS_INVALID_PARAMETER;
    }

    EffectivePitch = Pitch ? Pitch : (Width * sizeof(ULONG));
    if (EffectivePitch < Width * sizeof(ULONG) || (EffectivePitch & 3) != 0)
        return STATUS_INVALID_PARAMETER;

    ShadowBytes = EffectivePitch * Height;
    BackingBytes = (ShadowBytes + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    RtlZeroMemory(ShadowEntry, sizeof(*ShadowEntry));
    RtlZeroMemory(&Device, sizeof(Device));
    Device.MiniportDeviceHandle = Context->MiniportDeviceHandle;

    RtlZeroMemory(&ShadowData, sizeof(ShadowData));
    ShadowData.Width = Width;
    ShadowData.Height = Height;
    ShadowData.Format = D3DDDIFMT_X8R8G8B8;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
    Arg.pData = &ShadowData;
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = GetStandard(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    if (!NT_SUCCESS(Status))
        return Status;

    PrivateSize = Arg.AllocationPrivateDriverDataSize;
    ResourceSize = Arg.ResourcePrivateDriverDataSize;
    if (!PrivateSize || PrivateSize > 0x800 || ResourceSize > 0x800)
        return STATUS_INVALID_BUFFER_SIZE;

    PrivateData = ExAllocatePoolWithTag(NonPagedPool,
                                        PrivateSize + ResourceSize,
                                        WDDM_TAG);
    if (!PrivateData)
        return STATUS_NO_MEMORY;
    RtlZeroMemory(PrivateData, PrivateSize + ResourceSize);
    ShadowEntry->PrivateDriverData = PrivateData;
    ShadowEntry->PrivateDriverDataSize = PrivateSize;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
    Arg.pData = &ShadowData;
    Arg.pAllocationPrivateDriverData = PrivateData;
    Arg.AllocationPrivateDriverDataSize = PrivateSize;
    Arg.pResourcePrivateDriverData = ResourceSize ? PrivateData + PrivateSize : NULL;
    Arg.ResourcePrivateDriverDataSize = ResourceSize;
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = GetStandard(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    /* El miniport puede pedir un pitch alineado (> Width*4, p.ej. 1360x768).
     * WvAllocateShadow ya consulto este mismo pitch y reservo ShadowMemory con
     * ese stride para que win32k/cdddisp y la GPU compartan el mismo layout. */
    if (ShadowData.Pitch != EffectivePitch)
    {
        DPRINT1("DxgWddm: SHADOW pitch distinto al reservado (%lu vs %lu para %lux%lu)\n",
                ShadowData.Pitch, EffectivePitch, Width, Height);
        Status = STATUS_INVALID_BUFFER_SIZE;
        goto Cleanup;
    }

    RtlZeroMemory(&Info, sizeof(Info));
    Info.pPrivateDriverData = PrivateData;
    Info.PrivateDriverDataSize = PrivateSize;
    Info.Alignment = PAGE_SIZE;
    Info.PreferredSegment.SegmentId0 = WDDM_APERTURE_SEGMENT;
    Info.SupportedReadSegmentSet = 1;
    Info.SupportedWriteSegmentSet = 1;
    Info.EvictionSegmentSet = 1;

    RtlZeroMemory(&CreateArg, sizeof(CreateArg));
    CreateArg.pPrivateDriverData = ResourceSize ? PrivateData + PrivateSize : NULL;
    CreateArg.PrivateDriverDataSize = ResourceSize;
    CreateArg.NumAllocations = 1;
    CreateArg.pAllocationInfo = &Info;
    CreateArg.Flags.Resource = ResourceSize ? 1 : 0;
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = CreateAlloc(g_MiniportDeviceContext, &CreateArg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    ShadowEntry->MiniportAllocation = Info.hAllocation;
    ShadowEntry->MiniportResource = CreateArg.hResource;
    if (!NT_SUCCESS(Status) || !Info.hAllocation || Info.Size < BackingBytes)
    {
        if (NT_SUCCESS(Status))
        {
            DPRINT1("DxgWddm: SHADOW CreateAllocation tamano insuficiente (%lu < %lu)\n",
                    (ULONG)Info.Size, BackingBytes);
            Status = STATUS_INVALID_BUFFER_SIZE;
        }
        goto Cleanup;
    }

    ShadowEntry->Size = BackingBytes;
    ShadowEntry->pMemory = ShadowMemory;
    ShadowEntry->bUserMemory = FALSE;
    ShadowEntry->MiniportOsHandle = DxgkIntCreateHandle('LAxD',
                                                        Info.hAllocation,
                                                        BackingBytes);
    if (!ShadowEntry->MiniportOsHandle)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }

    ShadowEntry->BackingMdl = IoAllocateMdl(ShadowMemory,
                                            BackingBytes,
                                            FALSE,
                                            FALSE,
                                            NULL);
    if (!ShadowEntry->BackingMdl)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }
    MmBuildMdlForNonPagedPool(ShadowEntry->BackingMdl);

    AperOff = DxgWddmAllocApertureSpace(BackingBytes, &ShadowEntry->SegmentReservedSize);
    if (!AperOff)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }
    Status = DxgkIntWvMapAperture(ShadowEntry->MiniportAllocation,
                                  ShadowEntry->BackingMdl,
                                  (SIZE_T)(AperOff / PAGE_SIZE),
                                  BackingBytes / PAGE_SIZE);
    if (!NT_SUCCESS(Status))
    {
        DxgWddmFreeApertureSpace(AperOff, ShadowEntry->SegmentReservedSize);
        ShadowEntry->SegmentReservedSize = 0;
        goto Cleanup;
    }

    ShadowEntry->SegmentId = WDDM_APERTURE_SEGMENT;
    ShadowEntry->SegmentAddress = AperOff;
    ShadowEntry->GpuVirtualAddress = WDDM_APERTURE_GPU_BASE + AperOff;

    RtlZeroMemory(&OpenInfo, sizeof(OpenInfo));
    OpenInfo.hAllocation = (PVOID)(ULONG_PTR)ShadowEntry->MiniportOsHandle;
    OpenInfo.pPrivateDriverData = PrivateData;
    OpenInfo.PrivateDriverDataSize = PrivateSize;
    RtlZeroMemory(&OpenArg, sizeof(OpenArg));
    OpenArg.NumAllocations = 1;
    OpenArg.pOpenAllocation = &OpenInfo;
    OpenArg.pPrivateDriverData = ResourceSize ? PrivateData + PrivateSize : NULL;
    OpenArg.PrivateDriverSize = ResourceSize;
    OpenArg.Flags = 1;
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = OpenAlloc(Context->MiniportDeviceHandle, &OpenArg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    ShadowEntry->MiniportDeviceAllocation = OpenInfo.hDeviceSpecificAllocation;
    if (!NT_SUCCESS(Status) || !OpenInfo.hDeviceSpecificAllocation)
    {
        if (NT_SUCCESS(Status))
            Status = STATUS_INVALID_HANDLE;
        goto Cleanup;
    }

    DPRINT1("DxgWddm: SHADOW NVIDIA OK mp=%p ref=%p mem=%p pitch=%lu seg=%lu off=0x%llx\n",
            ShadowEntry->MiniportAllocation,
            ShadowEntry->MiniportDeviceAllocation,
            ShadowMemory, ShadowData.Pitch,
            ShadowEntry->SegmentId, ShadowEntry->SegmentAddress);
    return STATUS_SUCCESS;

Cleanup:
    DPRINT1("DxgWddm: SHADOW NVIDIA fallo 0x%lx; PRAMIN queda como fallback\n",
            (ULONG)Status);
    {
        NTSTATUS DestroyStatus = DxgWddmDestroyAllocation(&Device, ShadowEntry, NULL,
                                                          ShadowEntry->MiniportResource != NULL);
        if (NT_SUCCESS(DestroyStatus))
            RtlZeroMemory(ShadowEntry, sizeof(*ShadowEntry));
    }
    return Status;
}

NTSTATUS
DxgWddmDestroyShadowSurface(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY ShadowEntry)
{
    DXGKRNL_DEVICE_ENTRY Device;
    NTSTATUS Status;

    if (!ShadowEntry)
        return STATUS_INVALID_PARAMETER;

    RtlZeroMemory(&Device, sizeof(Device));
    Device.MiniportDeviceHandle = Context ? Context->MiniportDeviceHandle : NULL;
    Status = DxgWddmDestroyAllocation(&Device, ShadowEntry, NULL,
                                      ShadowEntry->MiniportResource != NULL);
    if (NT_SUCCESS(Status))
        RtlZeroMemory(ShadowEntry, sizeof(*ShadowEntry));
    return Status;
}

NTSTATUS
DxgWddmDestroyPresentContext(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context)
{
    WDDM_DDI_1 DestroyCtx = (WDDM_DDI_1)g_MiniportInitData.DxgkDdiDestroyContext;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status = STATUS_SUCCESS;

    if (!Context)
        return STATUS_INVALID_PARAMETER;

    if (Context->LastSubmittedFence)
    {
        Status = DxgkIntWaitForFence(Context->NodeOrdinal,
                                     Context->LastSubmittedFence,
                                     2000);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgWddm: teardown Present sistema fence=%lu no confirmado: 0x%lx\n",
                    Context->LastSubmittedFence, (ULONG)Status);
            return Status;
        }
    }

    if (Context->DmaBufferMdl)
    {
        SIZE_T Pages = (Context->DmaBufferSize + PAGE_SIZE - 1) / PAGE_SIZE;
        Status = DxgkIntWvUnmapAperture(NULL,
                                        (SIZE_T)(Context->DmaBufferApertureOffset / PAGE_SIZE),
                                        Pages);
        if (!NT_SUCCESS(Status))
            return Status;
        if (Context->DmaBufferApertureOffset && Pages)
            DxgWddmFreeApertureSpace(Context->DmaBufferApertureOffset, (ULONGLONG)Pages * PAGE_SIZE);
        IoFreeMdl(Context->DmaBufferMdl);
        Context->DmaBufferMdl = NULL;
    }
    if (Context->DmaBufferKernel)
    {
        ExFreePoolWithTag(Context->DmaBufferKernel, WDDM_TAG);
        Context->DmaBufferKernel = NULL;
    }
    if (Context->DmaPrivateKernel)
    {
        ExFreePoolWithTag(Context->DmaPrivateKernel, WDDM_TAG);
        Context->DmaPrivateKernel = NULL;
    }
    if (Context->MiniportContext && DxgWddmDdiValid(DestroyCtx))
    {
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        DestroyCtx(Context->MiniportContext);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    }

    Context->MiniportContext = NULL;
    Context->MiniportDeviceHandle = NULL;
    Context->DmaBufferApertureOffset = 0;
    Context->LastSubmittedFence = 0;
    Context->WaitForCompletion = FALSE;
    return STATUS_SUCCESS;
}

static
NTSTATUS
DxgWddmGetPrimaryReference(
    _In_ PDXGKRNL_DEVICE_ENTRY Device,
    _In_ PVOID PrimaryAllocation,
    _In_ PVOID PrimaryPrivateData,
    _In_ ULONG PrimaryPrivateSize,
    _Out_ PVOID *PrimaryReference)
{
    WDDM_DDI OpenAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiOpenAllocation;
    WDDM_ARG_OPENALLOCATION OpenArg;
    WDDM_OPENALLOCATIONINFO OpenInfo;
    WDDM_PRIMARY_REFERENCE *Entry = NULL;
    DXGKRNL_LOCKSTATE LockState;
    D3DKMT_HANDLE OsHandle;
    NTSTATUS Status;
    ULONG Index, FreeIndex = WDDM_PRIMARY_REFERENCE_SLOTS;
    ULONG Width = 1024, Height = 768;

    if (!Device || !Device->MiniportDeviceHandle || !PrimaryAllocation ||
        !PrimaryPrivateData || !PrimaryPrivateSize ||
        !PrimaryReference || !DxgWddmDdiValid(OpenAlloc))
    {
        return STATUS_INVALID_PARAMETER;
    }

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    for (Index = 0; Index < WDDM_PRIMARY_REFERENCE_SLOTS; Index++)
    {
        if (g_WddmPrimaryReferences[Index].Device == Device->MiniportDeviceHandle &&
            g_WddmPrimaryReferences[Index].Allocation == PrimaryAllocation)
        {
            Entry = &g_WddmPrimaryReferences[Index];
            break;
        }
        if (!g_WddmPrimaryReferences[Index].Device && FreeIndex == WDDM_PRIMARY_REFERENCE_SLOTS)
            FreeIndex = Index;
    }

    if (Entry)
    {
        *PrimaryReference = Entry->Reference;
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return STATUS_SUCCESS;
    }
    if (FreeIndex == WDDM_PRIMARY_REFERENCE_SLOTS)
    {
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Entry = &g_WddmPrimaryReferences[FreeIndex];
    DxgkIntWvGetActiveMode(&Width, &Height);
    OsHandle = DxgkIntCreateHandle('LAxD', PrimaryAllocation, Width * Height * 4);
    if (!OsHandle)
    {
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    RtlZeroMemory(&OpenInfo, sizeof(OpenInfo));
    OpenInfo.hAllocation = (PVOID)(ULONG_PTR)OsHandle;
    OpenInfo.pPrivateDriverData = PrimaryPrivateData;
    OpenInfo.PrivateDriverDataSize = PrimaryPrivateSize;
    RtlZeroMemory(&OpenArg, sizeof(OpenArg));
    OpenArg.NumAllocations = 1;
    OpenArg.pOpenAllocation = &OpenInfo;
    OpenArg.Flags = 0; /* El primary ya existe: no es un CreateAllocation. */

    Status = OpenAlloc(Device->MiniportDeviceHandle, &OpenArg);
    if (!NT_SUCCESS(Status) || !OpenInfo.hDeviceSpecificAllocation)
    {
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        DPRINT1("DxgWddm: OpenAllocation(primary) FALLO 0x%lx ref=%p\n",
                (ULONG)Status, OpenInfo.hDeviceSpecificAllocation);
        DxgkIntDestroyHandle(OsHandle);
        return NT_SUCCESS(Status) ? STATUS_INVALID_HANDLE : Status;
    }

    Entry->Device = Device->MiniportDeviceHandle;
    Entry->Allocation = PrimaryAllocation;
    Entry->Reference = OpenInfo.hDeviceSpecificAllocation;
    Entry->OsHandle = OsHandle;
    *PrimaryReference = Entry->Reference;

    DPRINT1("DxgWddm: OpenAllocation(primary) OK dev=%p os=0x%lx ref=%p\n",
            Entry->Device, (ULONG)OsHandle, Entry->Reference);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    return STATUS_SUCCESS;
}

static
NTSTATUS
DxgWddmGetStagingSurface(
    _In_ PDXGKRNL_DEVICE_ENTRY Device,
    _In_ D3DKMT_HANDLE KernelDeviceHandle,
    _Out_ D3DKMT_HANDLE *StagingHandle,
    _Out_ PDXGKRNL_ALLOCATION_ENTRY *StagingEntry,
    _Out_ ULONG *StagingPitch)
{
    WDDM_DDI GetStandard = (WDDM_DDI)g_MiniportInitData.DxgkDdiGetStandardAllocationDriverData;
    WDDM_ARG_GETSTANDARDALLOCATION Arg;
    D3DKMDT_STAGINGSURFACEDATA StagingData;
    D3DKMT_CREATEALLOCATION Create;
    D3DDDI_ALLOCATIONINFO Info;
    PDXGKRNL_ALLOCATION_ENTRY Entry;
    PUCHAR PrivateData = NULL;
    PUCHAR ResourceData = NULL;
    ULONG PrivateSize, ResourceSize;
    ULONG Index, FreeIndex = WDDM_STAGING_SLOTS;
    NTSTATUS Status;
    DXGKRNL_LOCKSTATE LockState;

    if (!Device || !Device->MiniportDeviceHandle || !StagingHandle ||
        !StagingEntry || !StagingPitch || !DxgWddmDdiValid(GetStandard))
    {
        return STATUS_INVALID_PARAMETER;
    }

    for (Index = 0; Index < WDDM_STAGING_SLOTS; Index++)
    {
        if (g_WddmStaging[Index].Device == Device->MiniportDeviceHandle)
        {
            Entry = DxgIntAllocationFind(g_WddmStaging[Index].Handle);
            if (Entry)
            {
                *StagingHandle = g_WddmStaging[Index].Handle;
                *StagingEntry = Entry;
                *StagingPitch = g_WddmStaging[Index].Pitch;
                return STATUS_SUCCESS;
            }
            RtlZeroMemory(&g_WddmStaging[Index], sizeof(g_WddmStaging[Index]));
        }
        if (!g_WddmStaging[Index].Device && FreeIndex == WDDM_STAGING_SLOTS)
            FreeIndex = Index;
    }
    if (FreeIndex == WDDM_STAGING_SLOTS)
        return STATUS_INSUFFICIENT_RESOURCES;

    RtlZeroMemory(&StagingData, sizeof(StagingData));
    StagingData.Width = WDDM_STAGING_WIDTH;
    StagingData.Height = WDDM_STAGING_HEIGHT;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE;
    Arg.pData = &StagingData;
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = GetStandard(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    if (!NT_SUCCESS(Status))
        return Status;

    PrivateSize = Arg.AllocationPrivateDriverDataSize;
    ResourceSize = Arg.ResourcePrivateDriverDataSize;
    if (!PrivateSize || PrivateSize > 0x800 || ResourceSize > 0x800)
        return STATUS_INVALID_BUFFER_SIZE;

    PrivateData = ExAllocatePoolWithTag(NonPagedPool, PrivateSize + ResourceSize, WDDM_TAG);
    if (!PrivateData)
        return STATUS_NO_MEMORY;
    RtlZeroMemory(PrivateData, PrivateSize + ResourceSize);
    ResourceData = ResourceSize ? PrivateData + PrivateSize : NULL;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE;
    Arg.pData = &StagingData;
    Arg.pAllocationPrivateDriverData = PrivateData;
    Arg.AllocationPrivateDriverDataSize = PrivateSize;
    Arg.pResourcePrivateDriverData = ResourceData;
    Arg.ResourcePrivateDriverDataSize = ResourceSize;
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = GetStandard(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    if (!StagingData.Pitch)
    {
        Status = STATUS_DEVICE_NOT_READY;
        goto Cleanup;
    }

    RtlZeroMemory(&Create, sizeof(Create));
    RtlZeroMemory(&Info, sizeof(Info));
    Create.hDevice = KernelDeviceHandle;
    Create.pPrivateDriverData = PrivateData;
    Create.PrivateDriverDataSize = PrivateSize;
    Create.NumAllocations = 1;
    Create.pAllocationInfo = &Info;
    Info.pPrivateDriverData = PrivateData;
    Info.PrivateDriverDataSize = PrivateSize;

    Status = DxgIntCreateAllocation(&Create);
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    Entry = DxgIntAllocationFind(Info.hAllocation);
    if (!Entry || !Entry->MiniportDeviceAllocation ||
        (!Entry->pMemory && !Entry->BackingMdl))
    {
        D3DKMT_DESTROYALLOCATION Destroy;

        RtlZeroMemory(&Destroy, sizeof(Destroy));
        Destroy.hDevice = KernelDeviceHandle;
        Destroy.hResource = Create.hResource;
        Destroy.phAllocationList = &Info.hAllocation;
        Destroy.AllocationCount = 1;
        DxgIntDestroyAllocation(&Destroy);
        Status = STATUS_DEVICE_NOT_READY;
        goto Cleanup;
    }

    g_WddmStaging[FreeIndex].Device = Device->MiniportDeviceHandle;
    g_WddmStaging[FreeIndex].Handle = Info.hAllocation;
    g_WddmStaging[FreeIndex].Pitch = StagingData.Pitch;
    *StagingHandle = Info.hAllocation;
    *StagingEntry = Entry;
    *StagingPitch = StagingData.Pitch;

    DPRINT1("DxgWddm: staging OK h=0x%lx ref=%p mem=%p mdl=%p size=0x%Ix seg=%lu pitch=%lu\n",
            (ULONG)Info.hAllocation, Entry->MiniportDeviceAllocation,
            Entry->pMemory, Entry->BackingMdl, Entry->Size,
            Entry->SegmentId, StagingData.Pitch);

Cleanup:
    ExFreePoolWithTag(PrivateData, WDDM_TAG);
    return Status;
}

static
NTSTATUS
DxgWddmComposeWithCompositor(
    _In_ PDXGKRNL_ALLOCATION_ENTRY Source,
    _In_ const WDDM_ARG_PRESENT *Present,
    _In_ ULONG SourcePitch,
    _In_ ULONG_PTR Window)
{
    static volatile LONG Sequence = 0;
    static volatile LONG TraceCount = 0;
    static volatile LONG RejectTraceCount = 0;
    static const WCHAR SectionName[] = L"\\BaseNamedObjects\\DxgKrnlCompositorSurface";
    WCHAR WindowSectionName[96];
    OBJECT_ATTRIBUTES Attributes;
    UNICODE_STRING Name;
    HANDLE Section = NULL;
    HANDLE WindowSection = NULL;
    PDXGKRNL_REDIRECTION_HEADER ControlHeader = NULL;
    PDXGKRNL_REDIRECTION_HEADER Header = NULL;
    PVOID Pixels;
    PVOID SourceAddress = Source ? Source->pMemory : NULL;
    NTSTATUS Status;
    ULONG SequenceValue;
    ULONG Row;
    SIZE_T ViewSize = DXGKRNL_REDIRECTION_PIXEL_OFFSET + WDDM_STAGING_WIDTH * WDDM_STAGING_HEIGHT * 4;
    SIZE_T Pitch = SourcePitch ? SourcePitch :
                   (SIZE_T)(Present->SrcRect.right - Present->SrcRect.left) * 4;
    SIZE_T Height = (SIZE_T)(Present->SrcRect.bottom - Present->SrcRect.top);
    ULONG SourceWidth = (ULONG)(Present->SrcRect.right - Present->SrcRect.left);
    LARGE_INTEGER Offset;

    if (!SourceAddress && Source && Source->BackingMdl)
        SourceAddress = MmGetSystemAddressForMdlSafe(Source->BackingMdl,
                                                      NormalPagePriority);

    if (!SourceAddress || !SourceWidth || !Height ||
        SourceWidth > WDDM_STAGING_WIDTH || Height > WDDM_STAGING_HEIGHT ||
        Pitch < (SIZE_T)SourceWidth * 4 ||
        (Height - 1) * Pitch + (SIZE_T)SourceWidth * 4 > Source->Size)
    {
        if (InterlockedIncrement(&RejectTraceCount) <= 8)
        {
            DPRINT1("DxgWddm: compositor rechaza fuente=%p mem=%p mdl=%p map=%p size=0x%Ix seg=%lu rect=[%ld,%ld-%ld,%ld] bytes=0x%Ix mdlfl=0x%lx mdlbytes=%lu\n",
                    Source, Source ? Source->pMemory : NULL,
                    Source ? Source->BackingMdl : NULL, SourceAddress,
                    Source ? Source->Size : 0, Source ? Source->SegmentId : 0,
                    Present->SrcRect.left, Present->SrcRect.top,
                    Present->SrcRect.right, Present->SrcRect.bottom,
                    (SIZE_T)SourceWidth * Height * 4,
                    Source && Source->BackingMdl ? (ULONG)Source->BackingMdl->MdlFlags : 0,
                    Source && Source->BackingMdl ? Source->BackingMdl->ByteCount : 0);
        }
        return STATUS_INVALID_PARAMETER;
    }

    RtlInitUnicodeString(&Name, SectionName);
    InitializeObjectAttributes(&Attributes, &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    Status = ZwOpenSection(&Section, SECTION_ALL_ACCESS, &Attributes);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgWddm: compositor ZwOpenSection -> 0x%lx\n", (ULONG)Status);
        return Status;
    }

    Offset.QuadPart = 0;
    Status = ZwMapViewOfSection(Section, NtCurrentProcess(),
                                (PVOID *)&ControlHeader, 0, ViewSize,
                                &Offset, &ViewSize, ViewUnmap,
                                0, PAGE_READWRITE);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgWddm: compositor ZwMapViewOfSection -> 0x%lx\n", (ULONG)Status);
        ZwClose(Section);
        return Status;
    }
    Header = ControlHeader;

    if (Window)
    {
        HANDLE Opened = NULL;

        RtlStringCchPrintfW(WindowSectionName,
                            RTL_NUMBER_OF(WindowSectionName),
                            L"\\BaseNamedObjects\\DxgKrnlWindowSurface_%08lx_%08x",
                            (ULONG)(ULONG_PTR)PsGetCurrentProcessId(),
                            (ULONG)Window);
        RtlInitUnicodeString(&Name, WindowSectionName);
        InitializeObjectAttributes(&Attributes, &Name,
                                   OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                                   NULL, NULL);
        Status = ZwOpenSection(&Opened, SECTION_ALL_ACCESS, &Attributes);
        if (NT_SUCCESS(Status))
        {
            Offset.QuadPart = 0;
            Status = ZwMapViewOfSection(Opened, NtCurrentProcess(),
                                        (PVOID *)&Header, 0, ViewSize,
                                        &Offset, &ViewSize, ViewUnmap,
                                        0, PAGE_READWRITE);
            if (NT_SUCCESS(Status))
                WindowSection = Opened;
            else
                ZwClose(Opened);
        }

        if (!WindowSection)
        {
            Header = ControlHeader;
            Status = STATUS_SUCCESS;
        }
    }

    Pixels = (PUCHAR)Header + DXGKRNL_REDIRECTION_PIXEL_OFFSET;
    for (Row = 0; Row < Height; Row++)
    {
        RtlCopyMemory((PUCHAR)Pixels + Row * WDDM_STAGING_WIDTH * 4,
                      (PUCHAR)SourceAddress + Row * Pitch,
                      (SIZE_T)SourceWidth * 4);
    }

    RtlZeroMemory(Header, sizeof(*Header));
    Header->Magic = DXGKRNL_REDIRECTION_MAGIC;
    Header->Size = sizeof(*Header);
    Header->Sequence = (ULONG)InterlockedIncrement(&Sequence);
    Header->Width = WDDM_STAGING_WIDTH;
    Header->Height = WDDM_STAGING_HEIGHT;
    Header->BytesPerPixel = 4;
    Header->Pitch = WDDM_STAGING_WIDTH * 4;
    Header->SourceRect.Left = Present->SrcRect.left;
    Header->SourceRect.Top = Present->SrcRect.top;
    Header->SourceRect.Right = Present->SrcRect.right;
    Header->SourceRect.Bottom = Present->SrcRect.bottom;
    Header->TargetRect.Left = Present->DstRect.left;
    Header->TargetRect.Top = Present->DstRect.top;
    Header->TargetRect.Right = Present->DstRect.right;
    Header->TargetRect.Bottom = Present->DstRect.bottom;
    if (WindowSection)
    {
        Header->WindowProcessId = (ULONG)(ULONG_PTR)PsGetCurrentProcessId();
        Header->WindowHandle = (ULONG)Window;
        /* La cabecera global se publica dentro del handover, despues de
         * drenar cualquier ack pendiente de un frame que haya expirado. */
    }
    else
    {
        Header->WindowProcessId = 0;
        Header->WindowHandle = 0;
    }
    KeMemoryBarrier();

    Status = DxgIntCompositorHandover(DXGKRNL_COMPOSITOR_TIMEOUT, Header);
    SequenceValue = Header->Sequence;
    if (Status == STATUS_SUCCESS && Header->ComposedSequence != SequenceValue)
        Status = STATUS_DATA_ERROR;
    if (Status == STATUS_SUCCESS)
    {
        for (Row = 0; Row < Height; Row++)
        {
            RtlCopyMemory((PUCHAR)SourceAddress + Row * Pitch,
                          (PUCHAR)Pixels + Row * WDDM_STAGING_WIDTH * 4,
                          (SIZE_T)SourceWidth * 4);
        }
        KeMemoryBarrier();
    }

    if (WindowSection)
    {
        ZwUnmapViewOfSection(NtCurrentProcess(), Header);
        ZwClose(WindowSection);
    }
    ZwUnmapViewOfSection(NtCurrentProcess(), ControlHeader);
    ZwClose(Section);

    if (InterlockedIncrement(&TraceCount) <= 8)
    {
        DPRINT1("DxgWddm: compositor seq=%lu src=%p rect=[%ld,%ld-%ld,%ld] -> 0x%lx\n",
                SequenceValue, SourceAddress,
                Present->SrcRect.left, Present->SrcRect.top,
                Present->SrcRect.right, Present->SrcRect.bottom,
                (ULONG)Status);
    }

    return Status;
}

static
NTSTATUS
DxgWddmPresentDirectInternal(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ const D3DKMT_PRESENT *pPresent,
    _In_opt_ PDXGKRNL_ALLOCATION_ENTRY SourceOverride)
{
    static volatile LONG PresentLogCount = 0;
    static volatile LONG PresentEntryLogCount = 0;
    WDDM_DDI PresentDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiPresent;
    WDDM_DDI PatchDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiPatch;
    WDDM_DDI SubmitDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiSubmitCommand;
    WDDM_ALLOCATIONLIST AllocList[3];
    WDDM_ARG_PRESENT PresentArg;
    D3DDDI_PATCHLOCATIONLIST *PatchOut = NULL;
    ULONG PatchListSize;
    RECT DefaultSubRect;
    DXGKRNL_LOCKSTATE LockState;
    PDXGKRNL_ALLOCATION_ENTRY SrcAlloc;
    PDXGKRNL_ALLOCATION_ENTRY DstAlloc = NULL;
    DXGKRNL_DEVICE_ENTRY Device;
    NTSTATUS Status;
    NTSTATUS PatchStatus = STATUS_SUCCESS;
    NTSTATUS SubmitStatus = STATUS_SUCCESS;
    ULONG DmaWritten = 0, PatchOutUsed = 0, FenceId = 0;

    if (!Context || !Context->MiniportContext || !Context->DmaBufferKernel ||
        !DxgWddmDdiValid(PresentDdi))
    {
        return STATUS_NOT_SUPPORTED;
    }

    RtlZeroMemory(&Device, sizeof(Device));
    Device.MiniportDeviceHandle = Context->MiniportDeviceHandle;

    if (Context->WaitForCompletion && Context->LastSubmittedFence)
    {
        Status = DxgkIntWaitForFence(Context->NodeOrdinal,
                                     Context->LastSubmittedFence,
                                     2000);
        if (!NT_SUCCESS(Status))
            return Status;
    }

    RtlZeroMemory(AllocList, sizeof(AllocList));

    if (pPresent->hDestination)
        DstAlloc = DxgIntAllocationFind(pPresent->hDestination);

    if (DstAlloc)
    {
        AllocList[2].hDeviceSpecificAllocation =
            DstAlloc->MiniportDeviceAllocation ? DstAlloc->MiniportDeviceAllocation : DstAlloc->MiniportAllocation;
        AllocList[2].WriteOperation = 1;
        AllocList[2].SegmentId = DstAlloc->SegmentId;
        AllocList[2].PhysicalAddress = DstAlloc->SegmentAddress;
    }
    else
    {
        PVOID PrimaryAlloc = NULL;
        PVOID PrimaryRef = NULL;
        ULONG PrimarySeg = 0;
        ULONGLONG PrimaryPhys = 0;
        NTSTATUS PrimaryStatus;

        PVOID PrimaryPrivateData = NULL;
        ULONG PrimaryPrivateSize = 0;

        if (!DxgkIntWvGetPrimaryInfo(&PrimaryAlloc, &PrimarySeg, &PrimaryPhys,
                                     &PrimaryPrivateData, &PrimaryPrivateSize))
            return STATUS_DEVICE_NOT_READY;

        PrimaryStatus = DxgWddmGetPrimaryReference(&Device,
                                                   PrimaryAlloc, PrimaryPrivateData,
                                                   PrimaryPrivateSize, &PrimaryRef);
        if (!NT_SUCCESS(PrimaryStatus))
            return PrimaryStatus;

        AllocList[2].hDeviceSpecificAllocation = PrimaryRef;
        AllocList[2].WriteOperation = 1;
        AllocList[2].SegmentId = PrimarySeg;
        AllocList[2].PhysicalAddress = PrimaryPhys;
    }

    SrcAlloc = SourceOverride ? SourceOverride : DxgIntAllocationFind(pPresent->hSource);
    if (SrcAlloc)
    {
        AllocList[1].hDeviceSpecificAllocation =
            SrcAlloc->MiniportDeviceAllocation ? SrcAlloc->MiniportDeviceAllocation : SrcAlloc->MiniportAllocation;
        AllocList[1].SegmentId = SrcAlloc->SegmentId;
        AllocList[1].PhysicalAddress = SrcAlloc->SegmentAddress;
    }

    {
        LONG LogCount = InterlockedIncrement(&PresentEntryLogCount);

        if (LogCount <= 4)
        {
            DPRINT("DxgWddm: Present entrada #%ld src=0x%lx/%p dst=0x%lx/%p al[0]=%p al[1]=%p al[2]=%p fl=0x%lx\n",
                   LogCount,
                   (ULONG)pPresent->hSource, SrcAlloc,
                   (ULONG)pPresent->hDestination, DstAlloc,
                   AllocList[0].hDeviceSpecificAllocation,
                   AllocList[1].hDeviceSpecificAllocation,
                   AllocList[2].hDeviceSpecificAllocation,
                   (ULONG)pPresent->Flags.Value);
        }
    }

    if ((pPresent->hSource && !SrcAlloc) ||
        (pPresent->hDestination && !DstAlloc))
    {
        DPRINT1("DxgWddm: Present rechazado: allocation de usuario no resuelta\n");
        return STATUS_INVALID_HANDLE;
    }

    PatchListSize = Context->PatchLocationListSize ? Context->PatchLocationListSize : 64;
    PatchOut = ExAllocatePoolWithTag(NonPagedPool,
                                     PatchListSize * sizeof(D3DDDI_PATCHLOCATIONLIST),
                                     WDDM_TAG);
    if (!PatchOut)
        return STATUS_NO_MEMORY;
    RtlZeroMemory(PatchOut, PatchListSize * sizeof(D3DDDI_PATCHLOCATIONLIST));

    RtlZeroMemory(Context->DmaBufferKernel, Context->DmaBufferSize);
    RtlZeroMemory(Context->DmaPrivateKernel, Context->DmaBufferPrivateDataSize);

    RtlZeroMemory(&PresentArg, sizeof(PresentArg));
    PresentArg.pDmaBuffer = Context->DmaBufferKernel;
    PresentArg.DmaSize = Context->DmaBufferSize;
    PresentArg.pDmaBufferPrivateData = Context->DmaPrivateKernel;
    PresentArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
    PresentArg.pAllocationList = AllocList;
    PresentArg.pPatchLocationListOut = PatchOut;
    PresentArg.PatchLocationListOutSize = PatchListSize;
    PresentArg.Color = pPresent->Color;
    PresentArg.DstRect = pPresent->DstRect;
    PresentArg.SrcRect = pPresent->SrcRect;
    {
        ULONG ModeW = 1024, ModeH = 768;
        RECT ClampedSubRects[64];
        ULONG ClampedCount = 0;

        DxgkIntWvGetActiveMode(&ModeW, &ModeH);

        if (PresentArg.DstRect.right <= PresentArg.DstRect.left ||
            PresentArg.DstRect.bottom <= PresentArg.DstRect.top)
        {
            PresentArg.DstRect.left = 0;
            PresentArg.DstRect.top = 0;
            PresentArg.DstRect.right = (LONG)ModeW;
            PresentArg.DstRect.bottom = (LONG)ModeH;
        }
        if (PresentArg.SrcRect.right <= PresentArg.SrcRect.left ||
            PresentArg.SrcRect.bottom <= PresentArg.SrcRect.top)
        {
            PresentArg.SrcRect.left = 0;
            PresentArg.SrcRect.top = 0;
            PresentArg.SrcRect.right = PresentArg.DstRect.right - PresentArg.DstRect.left;
            PresentArg.SrcRect.bottom = PresentArg.DstRect.bottom - PresentArg.DstRect.top;
        }

        if (pPresent->SubRectCnt > 0 && pPresent->pSrcSubRects)
        {
            const RECT *InRects = (const RECT *)(ULONG_PTR)pPresent->pSrcSubRects;
            ULONG r;

            for (r = 0; r < pPresent->SubRectCnt && ClampedCount < RTL_NUMBER_OF(ClampedSubRects); r++)
            {
                RECT C;
                C.left = max(InRects[r].left, PresentArg.DstRect.left);
                C.top = max(InRects[r].top, PresentArg.DstRect.top);
                C.right = min(InRects[r].right, PresentArg.DstRect.right);
                C.bottom = min(InRects[r].bottom, PresentArg.DstRect.bottom);
                if (!pPresent->hDestination)
                {
                    if (C.left < 0) C.left = 0;
                    if (C.top < 0) C.top = 0;
                    if (C.right > (LONG)ModeW) C.right = (LONG)ModeW;
                    if (C.bottom > (LONG)ModeH) C.bottom = (LONG)ModeH;
                }
                if (C.right > C.left && C.bottom > C.top)
                    ClampedSubRects[ClampedCount++] = C;
            }

            if (ClampedCount == 0)
            {
                ExFreePoolWithTag(PatchOut, WDDM_TAG);
                return STATUS_SUCCESS;
            }

            PresentArg.SubRectCnt = ClampedCount;
            PresentArg.pDstSubRects = ClampedSubRects;
        }
        else
        {
            DefaultSubRect = PresentArg.DstRect;
            if (!pPresent->hDestination)
            {
                if (DefaultSubRect.left < 0) DefaultSubRect.left = 0;
                if (DefaultSubRect.top < 0) DefaultSubRect.top = 0;
                if (DefaultSubRect.right > (LONG)ModeW) DefaultSubRect.right = (LONG)ModeW;
                if (DefaultSubRect.bottom > (LONG)ModeH) DefaultSubRect.bottom = (LONG)ModeH;
            }
            if (DefaultSubRect.right <= DefaultSubRect.left ||
                DefaultSubRect.bottom <= DefaultSubRect.top)
            {
                ExFreePoolWithTag(PatchOut, WDDM_TAG);
                return STATUS_SUCCESS;
            }
            PresentArg.SubRectCnt = 1;
            PresentArg.pDstSubRects = &DefaultSubRect;
        }

        PresentArg.FlipInterval = pPresent->FlipInterval;
        {
            /* Traducir D3DKMT_PRESENTFLAGS (UMD) a DXGK_PRESENTFLAGS (KMD) */
            ULONG KmdFlags = 0;
            if (pPresent->Flags.Blt)           KmdFlags |= 0x0001;
            if (pPresent->Flags.ColorFill)     KmdFlags |= 0x0002;
            if (pPresent->Flags.Flip)          KmdFlags |= 0x0004;
            if (pPresent->Flags.FlipDoNotWait) KmdFlags |= 0x0008;
            if (pPresent->Flags.SrcColorKey)   KmdFlags |= 0x0010;
            if (pPresent->Flags.DstColorKey)   KmdFlags |= 0x0020;
            if (pPresent->Flags.LinearToSrgb)  KmdFlags |= 0x0040;
            if (pPresent->Flags.Rotate)        KmdFlags |= 0x0080;
            PresentArg.Flags = KmdFlags;
        }
        PresentArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
        PresentArg.DmaBufferPhysicalAddress = Context->DmaBufferApertureOffset;

        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = PresentDdi(Context->MiniportContext, &PresentArg);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    }

    if (NT_SUCCESS(Status))
    {
        PUCHAR DmaBase = (PUCHAR)Context->DmaBufferKernel;
        PUCHAR PrivateBase = (PUCHAR)Context->DmaPrivateKernel;
        PUCHAR DmaEnd = (PUCHAR)PresentArg.pDmaBuffer;
        PUCHAR PrivateEnd = (PUCHAR)PresentArg.pDmaBufferPrivateData;
        PUCHAR PatchEnd = (PUCHAR)PresentArg.pPatchLocationListOut;

        if (!DmaEnd || DmaEnd < DmaBase || DmaEnd > DmaBase + Context->DmaBufferSize ||
            !PrivateEnd || PrivateEnd < PrivateBase ||
            PrivateEnd > PrivateBase + Context->DmaBufferPrivateDataSize ||
            !PatchEnd || PatchEnd < (PUCHAR)PatchOut ||
            PatchEnd > (PUCHAR)PatchOut + PatchListSize * sizeof(*PatchOut))
        {
            Status = STATUS_DEVICE_DATA_ERROR;
        }
        else
        {
            ULONG PrivWritten = (ULONG)(PrivateEnd - PrivateBase);

            DmaWritten = (ULONG)(DmaEnd - DmaBase);
            PatchOutUsed = (ULONG)((D3DDDI_PATCHLOCATIONLIST *)PatchEnd - PatchOut);
            if (PrivWritten == 0 || PrivWritten > Context->DmaBufferPrivateDataSize)
                PrivWritten = Context->DmaBufferPrivateDataSize;

            DxgWddmLockSubmission();
            FenceId = 0;

            if (!DmaWritten || DmaWritten > Context->DmaBufferSize)
            {
                Status = STATUS_DEVICE_DATA_ERROR;
            }
            else if (PatchOutUsed && !DxgWddmDdiValid(PatchDdi))
            {
                Status = STATUS_NOT_SUPPORTED;
            }
            else if (!DxgWddmDdiValid(SubmitDdi))
            {
                Status = STATUS_NOT_SUPPORTED;
            }
            else
            {
                BOOLEAN Submitted = FALSE;

                FenceId = DxgWddmNextSubmissionFence(Context->NodeOrdinal);
                if (DxgWddmDdiValid(PatchDdi))
                {
                    WDDM_ARG_PATCH PatchArg;
                    RtlZeroMemory(&PatchArg, sizeof(PatchArg));
                    PatchArg.hContext = Context->MiniportContext;
                    PatchArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
                    PatchArg.DmaBufferPhysicalAddress = Context->DmaBufferApertureOffset;
                    PatchArg.pDmaBuffer = Context->DmaBufferKernel;
                    PatchArg.DmaBufferSize = Context->DmaBufferSize;
                    PatchArg.DmaBufferSubmissionEndOffset = DmaWritten;
                    PatchArg.pDmaBufferPrivateData = Context->DmaPrivateKernel;
                    PatchArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
                    PatchArg.DmaBufferPrivateDataSubmissionEndOffset = PrivWritten;
                    PatchArg.pAllocationList = AllocList;
                    PatchArg.AllocationListSize = 3;
                    PatchArg.pPatchLocationList = PatchOut;
                    PatchArg.PatchLocationListSize = PatchListSize;
                    PatchArg.PatchLocationListSubmissionStart = 0;
                    PatchArg.PatchLocationListSubmissionLength = PatchOutUsed;
                    PatchArg.SubmissionFenceId = FenceId;
                    PatchArg.Flags = 2; /* Present = 1 */

                    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
                    Status = PatchDdi(g_MiniportDeviceContext, &PatchArg);
                    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
                    PatchStatus = Status;
                }

                if (NT_SUCCESS(Status))
                {
                    WDDM_ARG_SUBMITCOMMAND SubmitArg;
                    KIRQL OldIrql;

                    RtlZeroMemory(&SubmitArg, sizeof(SubmitArg));
                    SubmitArg.hContext = Context->MiniportContext;
                    SubmitArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
                    SubmitArg.DmaBufferPhysicalAddress = Context->DmaBufferApertureOffset;
                    SubmitArg.DmaBufferSize = Context->DmaBufferSize;
                    SubmitArg.DmaBufferSubmissionEndOffset = DmaWritten;
                    SubmitArg.pDmaBufferPrivateData = Context->DmaPrivateKernel;
                    SubmitArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
                    SubmitArg.DmaBufferPrivateDataSubmissionEndOffset = PrivWritten;
                    SubmitArg.SubmissionFenceId = FenceId;
                    SubmitArg.VidPnSourceId = pPresent->VidPnSourceId;
                    SubmitArg.FlipInterval = pPresent->FlipInterval;
                    SubmitArg.Flags = 2; /* Present = 1 */
                    SubmitArg.DmaBufferVirtualAddress = WDDM_APERTURE_GPU_BASE + Context->DmaBufferApertureOffset;
                    SubmitArg.NodeOrdinal = Context->NodeOrdinal;

                    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
                    Status = SubmitDdi(g_MiniportDeviceContext, &SubmitArg);
                    KeLowerIrql(OldIrql);
                    SubmitStatus = Status;

                    if (NT_SUCCESS(Status))
                    {
                        Context->LastSubmittedFence = FenceId;
                        Submitted = TRUE;
                    }
                }

                if (!Submitted)
                    DxgWddmRollbackSubmissionFence(Context->NodeOrdinal, FenceId);
            }
            DxgWddmUnlockSubmission();
        }
    }

    if (!NT_SUCCESS(Status) || InterlockedIncrement(&PresentLogCount) <= 4)
    {
        DPRINT1("DxgWddm: Present(src=0x%lx dst=0x%lx hwnd=%p fl=0x%lx rect=[%ld,%ld-%ld,%ld] sub=%lu) -> 0x%lx dma=%lu patch=%lu(0x%lx) sub=0x%lx\n",
                (ULONG)pPresent->hSource, (ULONG)pPresent->hDestination,
                (PVOID)(ULONG_PTR)pPresent->hWindow, (ULONG)pPresent->Flags.Value,
                PresentArg.DstRect.left, PresentArg.DstRect.top,
                PresentArg.DstRect.right, PresentArg.DstRect.bottom,
                (ULONG)PresentArg.SubRectCnt, (ULONG)Status, DmaWritten,
                PatchOutUsed, (ULONG)PatchStatus, (ULONG)SubmitStatus);
    }

    ExFreePoolWithTag(PatchOut, WDDM_TAG);
    return Status;
}

static
NTSTATUS
DxgWddmPresentDirect(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ const D3DKMT_PRESENT *pPresent)
{
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = DxgWddmPresentDirectInternal(Context, pPresent, NULL);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    return Status;
}

NTSTATUS
DxgWddmPresentShadow(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ PDXGKRNL_ALLOCATION_ENTRY ShadowEntry,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    D3DKMT_PRESENT Present;
    RECT SubRects[128];
    ULONG SubRectCount;

    if (!Context || !ShadowEntry || !Width || !Height)
        return STATUS_INVALID_PARAMETER;

    SubRectCount = DxgkIntWvGetShadowClipRects(SubRects,
                                                RTL_NUMBER_OF(SubRects),
                                                Width,
                                                Height);
    if (!SubRectCount)
        return STATUS_SUCCESS;

    RtlZeroMemory(&Present, sizeof(Present));
    Present.Flags.Blt = 1;
    Present.FlipInterval = D3DDDI_FLIPINTERVAL_ONE;
    Present.SrcRect.right = (LONG)Width;
    Present.SrcRect.bottom = (LONG)Height;
    Present.DstRect = Present.SrcRect;
    Present.SubRectCnt = SubRectCount;
    Present.pSrcSubRects = SubRects;

    KeMemoryBarrier();
    {
        DXGKRNL_LOCKSTATE LockState;
        NTSTATUS Status;

        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = DxgWddmPresentDirectInternal(Context, &Present, ShadowEntry);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return Status;
    }
}

NTSTATUS
DxgWddmPresentScene(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ PDXGKRNL_ALLOCATION_ENTRY ShadowEntry,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    D3DKMT_PRESENT Present;
    RECT FullRect;

    if (!Context || !ShadowEntry || !Width || !Height)
        return STATUS_INVALID_PARAMETER;

    FullRect.left = 0;
    FullRect.top = 0;
    FullRect.right = (LONG)Width;
    FullRect.bottom = (LONG)Height;

    RtlZeroMemory(&Present, sizeof(Present));
    Present.Flags.Blt = 1;
    Present.FlipInterval = D3DDDI_FLIPINTERVAL_ONE;
    Present.SrcRect = FullRect;
    Present.DstRect = FullRect;
    Present.SubRectCnt = 1;
    Present.pSrcSubRects = &FullRect;

    KeMemoryBarrier();
    {
        DXGKRNL_LOCKSTATE LockState;
        NTSTATUS Status;

        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = DxgWddmPresentDirectInternal(Context, &Present, ShadowEntry);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
        return Status;
    }
}

NTSTATUS
DxgWddmPresent(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ const D3DKMT_PRESENT *pPresent)
{
    PDXGKRNL_DEVICE_ENTRY Device;
    PDXGKRNL_ALLOCATION_ENTRY Source;
    PDXGKRNL_ALLOCATION_ENTRY StagingEntry = NULL;
    D3DKMT_PRESENT StageRequest;
    D3DKMT_HANDLE StagingHandle = 0;
    WDDM_ARG_PRESENT ComposeArgs;
    RECT SourceRect;
    ULONG StagingPitch = 0;
    ULONG Width, Height;
    ULONG PreviousFence, StagingFence;
    NTSTATUS Status;

    if (Context && pPresent && !pPresent->hDestination)
    {
        const RECT *VisRects = NULL;
        ULONG VisCount = 0;
        BOOLEAN IsOccluded = FALSE;

        if (pPresent->SubRectCnt > 0 && pPresent->pSrcSubRects)
        {
            const RECT *InRects = (const RECT *)(ULONG_PTR)pPresent->pSrcSubRects;

            if (pPresent->SubRectCnt == 1 &&
                (InRects[0].right <= InRects[0].left ||
                 InRects[0].bottom <= InRects[0].top))
            {
                IsOccluded = TRUE;
            }
            else
            {
                VisRects = InRects;
                VisCount = pPresent->SubRectCnt;
            }
        }
        else
        {
            VisRects = &pPresent->DstRect;
            VisCount = 1;
        }

        DxgkIntWvNoteApplicationContext(Context->hContext,
                                        (ULONG_PTR)pPresent->hWindow,
                                        VisRects,
                                        VisCount);
        if (IsOccluded)
            return STATUS_SUCCESS;
    }

    if (!Context || !pPresent || pPresent->hDestination ||
        !DxgIntCompositorIsRegistered())
    {
        return DxgWddmPresentDirect(Context, pPresent);
    }

    Device = DxgIntFindDevice(Context->hDevice);
    Source = DxgIntAllocationFind(pPresent->hSource);
    if (!Device || !Device->MiniportDeviceHandle || !Source)
        return DxgWddmPresentDirect(Context, pPresent);

    SourceRect = pPresent->SrcRect;
    Width = (ULONG)(SourceRect.right - SourceRect.left);
    Height = (ULONG)(SourceRect.bottom - SourceRect.top);
    if ((LONG)Width <= 0 || (LONG)Height <= 0)
    {
        LONG DstWidth = pPresent->DstRect.right - pPresent->DstRect.left;
        LONG DstHeight = pPresent->DstRect.bottom - pPresent->DstRect.top;

        if (DstWidth <= 0 || DstHeight <= 0)
        {
            ULONG ModeW = WDDM_STAGING_WIDTH, ModeH = WDDM_STAGING_HEIGHT;
            DxgkIntWvGetActiveMode(&ModeW, &ModeH);
            DstWidth = (LONG)ModeW;
            DstHeight = (LONG)ModeH;
        }
        SourceRect.left = 0;
        SourceRect.top = 0;
        SourceRect.right = DstWidth;
        SourceRect.bottom = DstHeight;
        Width = (ULONG)DstWidth;
        Height = (ULONG)DstHeight;
    }
    if (!Width || !Height || Width > WDDM_STAGING_WIDTH || Height > WDDM_STAGING_HEIGHT)
        return DxgWddmPresentDirect(Context, pPresent);

    DxgWddmLockCompositor();

    Status = DxgWddmGetStagingSurface(Device, Context->hDevice, &StagingHandle,
                                      &StagingEntry, &StagingPitch);
    if (NT_SUCCESS(Status))
    {
        StageRequest = *pPresent;
        StageRequest.hDestination = StagingHandle;
        StageRequest.SrcRect = SourceRect;
        StageRequest.DstRect.left = 0;
        StageRequest.DstRect.top = 0;
        StageRequest.DstRect.right = (LONG)Width;
        StageRequest.DstRect.bottom = (LONG)Height;
        StageRequest.SubRectCnt = 0;
        StageRequest.pSrcSubRects = NULL;

        PreviousFence = Context->LastSubmittedFence;
        Status = DxgWddmPresentDirect(Context, &StageRequest);
        StagingFence = Context->LastSubmittedFence;
        if (NT_SUCCESS(Status) && StagingFence && StagingFence != PreviousFence)
        {
            Status = DxgkIntWaitForFence(Context->NodeOrdinal, StagingFence, 2000);
        }
        else if (NT_SUCCESS(Status))
        {
            Status = STATUS_DEVICE_NOT_READY;
        }
    }

    if (NT_SUCCESS(Status))
    {
        RtlZeroMemory(&ComposeArgs, sizeof(ComposeArgs));
        ComposeArgs.SrcRect.left = 0;
        ComposeArgs.SrcRect.top = 0;
        ComposeArgs.SrcRect.right = (LONG)Width;
        ComposeArgs.SrcRect.bottom = (LONG)Height;
        /* La seccion contiene una ventana local. Usar aqui las coordenadas de
         * pantalla solapa origen/destino y el memmove por filas repite pixeles.
         * El Blit staging->primary aplica despues la posicion en el escritorio. */
        ComposeArgs.DstRect = ComposeArgs.SrcRect;

        Status = DxgWddmComposeWithCompositor(StagingEntry, &ComposeArgs,
                                              StagingPitch,
                                              (ULONG_PTR)pPresent->hWindow);
    }

    if (NT_SUCCESS(Status))
    {
        DXGKRNL_COMPOSITOR_PRESENT PresentScene;
        ULONG SceneWidth = WDDM_STAGING_WIDTH;
        ULONG SceneHeight = WDDM_STAGING_HEIGHT;

        /* La ventana ya se compuso dentro de una escena de escritorio. Las
         * dimensiones de su staging no describen la seccion de escena: si se
         * usan aqui, el modo ventana falla la validacion y vuelve al Present
         * directo, saltandose z-order y alternando con los frames compuestos. */
        DxgkIntWvGetActiveMode(&SceneWidth, &SceneHeight);
        PresentScene.Size = sizeof(PresentScene);
        PresentScene.Width = SceneWidth;
        PresentScene.Height = SceneHeight;
        PresentScene.Sequence = (ULONG)(ULONG_PTR)pPresent->hSource;
        Status = DxgkIntCompositorPresent(&PresentScene);
    }

    DxgWddmUnlockCompositor();

    if (!NT_SUCCESS(Status))
    {
        static volatile LONG FallbackLogCount = 0;

        if (InterlockedIncrement(&FallbackLogCount) <= 8)
        {
            DPRINT1("DxgWddm: staging/composicion -> 0x%lx; Present directo original\n",
                    (ULONG)Status);
        }
        return DxgWddmPresentDirect(Context, pPresent);
    }

    return Status;
}

NTSTATUS
DxgWddmGetSharedPrimaryHandle(
    _Inout_ D3DKMT_GETSHAREDPRIMARYHANDLE *pGetSharedPrimary)
{
    static D3DKMT_HANDLE s_SharedPrimaryHandle = 0;
    PVOID PrimaryAlloc = NULL;
    ULONG PrimarySeg = 0;
    ULONGLONG PrimaryPhys = 0;
    ULONG Index;

    if (!pGetSharedPrimary)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    if (!DxgIntFindAdapter(pGetSharedPrimary->hAdapter))
        return STATUS_INVALID_HANDLE;

    if (!DxgkIntWvGetPrimaryInfo(&PrimaryAlloc, &PrimarySeg, &PrimaryPhys, NULL, NULL))
    {
        pGetSharedPrimary->hSharedPrimary = 0;
        return STATUS_DEVICE_NOT_READY;
    }

    if (!s_SharedPrimaryHandle)
    {
        ULONG ResSlot = DXGKRNL_MAX_RESOURCES;
        ULONG AllocSlot = DXGKRNL_MAX_ALLOCATIONS;

        for (Index = 0; Index < DXGKRNL_MAX_RESOURCES; Index++)
        {
            if (InterlockedCompareExchange(&DxgResources[Index].InUse, 1, 0) == 0)
            {
                ResSlot = Index;
                break;
            }
        }

        if (ResSlot < DXGKRNL_MAX_RESOURCES)
        {
            for (Index = 0; Index < DXGKRNL_MAX_ALLOCATIONS; Index++)
            {
                if (InterlockedCompareExchange(&DxgAllocations[Index].InUse, 1, 0) == 0)
                {
                    AllocSlot = Index;
                    break;
                }
            }
        }

        if (ResSlot < DXGKRNL_MAX_RESOURCES && AllocSlot < DXGKRNL_MAX_ALLOCATIONS)
        {
            D3DKMT_HANDLE hRes = DXGKRNL_RESOURCE_HANDLE_TAG | (ResSlot + 1);
            ULONG Width = 1024, Height = 768;

            DxgkIntWvGetActiveMode(&Width, &Height);
            RtlZeroMemory(&DxgResources[ResSlot], sizeof(DxgResources[ResSlot]));
            DxgResources[ResSlot].InUse = TRUE;
            DxgResources[ResSlot].AllocationCount = 1;
            DxgResources[ResSlot].hGlobalShare = hRes;

            RtlZeroMemory(&DxgAllocations[AllocSlot], sizeof(DxgAllocations[AllocSlot]));
            DxgAllocations[AllocSlot].InUse = TRUE;
            DxgAllocations[AllocSlot].hAdapter = pGetSharedPrimary->hAdapter;
            DxgAllocations[AllocSlot].hResource = hRes;
            DxgAllocations[AllocSlot].Size = (SIZE_T)Width * Height * 4;
            DxgAllocations[AllocSlot].MiniportAllocation = PrimaryAlloc;
            DxgAllocations[AllocSlot].SegmentId = PrimarySeg;
            DxgAllocations[AllocSlot].SegmentAddress = PrimaryPhys;
            DxgAllocations[AllocSlot].GpuVirtualAddress = WDDM_VRAM_GPU_BASE + PrimaryPhys;

            s_SharedPrimaryHandle = hRes;
            DPRINT1("DxgWddm: GetSharedPrimaryHandle creado h=0x%lx mp=%p seg=%lu phys=0x%llx\n",
                    (ULONG)hRes, PrimaryAlloc, PrimarySeg, PrimaryPhys);
        }
        else if (ResSlot < DXGKRNL_MAX_RESOURCES)
        {
            DxgResources[ResSlot].InUse = FALSE;
        }
    }

    pGetSharedPrimary->hSharedPrimary = s_SharedPrimaryHandle;
    return s_SharedPrimaryHandle ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS
DxgWddmEscape(
    _In_ const D3DKMT_ESCAPE *pEscape)
{
    static volatile LONG EscapeLogCount = 0;
    WDDM_DDI EscapeDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiEscape;
    WDDM_ARG_ESCAPE Arg;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (!pEscape)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm() || !DxgWddmDdiValid(EscapeDdi))
        return STATUS_NOT_SUPPORTED;

    if (!DxgIntFindAdapter(pEscape->hAdapter))
        return STATUS_INVALID_HANDLE;

    RtlZeroMemory(&Arg, sizeof(Arg));
    if (pEscape->hDevice)
    {
        PDXGKRNL_DEVICE_ENTRY Dev = DxgIntFindDevice(pEscape->hDevice);
        if (!Dev || Dev->OwnerProcessId != PsGetCurrentProcessId())
            return STATUS_INVALID_HANDLE;
        Arg.hDevice = Dev->MiniportDeviceHandle;
    }

    if (pEscape->hContext)
    {
        ULONG Index = (pEscape->hContext & 0x0000ffff) - 1;
        if ((pEscape->hContext & 0xffff0000) == DXGKRNL_CONTEXT_HANDLE_TAG &&
            Index < DXGKRNL_MAX_CONTEXTS &&
            DxgContexts[Index].InUse &&
            DxgContexts[Index].OwnerProcessId == PsGetCurrentProcessId())
        {
            Arg.hContext = DxgContexts[Index].MiniportContext;
        }
    }

    Arg.Flags = pEscape->Flags.Value;
    Arg.pPrivateDriverData = (PVOID)(ULONG_PTR)pEscape->pPrivateDriverData;
    Arg.PrivateDriverDataSize = pEscape->PrivateDriverDataSize;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = EscapeDdi(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status) && InterlockedIncrement(&EscapeLogCount) <= 8)
    {
        DPRINT1("DxgWddm: Escape(type=%lu udev=0x%lx uctx=0x%lx dev=%p ctx=%p sz=%lu fl=0x%lx) -> 0x%lx\n",
                (ULONG)pEscape->Type, (ULONG)pEscape->hDevice, (ULONG)pEscape->hContext,
                Arg.hDevice, Arg.hContext, (ULONG)Arg.PrivateDriverDataSize,
                (ULONG)Arg.Flags, (ULONG)Status);
    }

    return Status;
}
