#include "dxgkrnl.h"
#include <ntifs.h>
#include <pseh/pseh2.h>
#include <debug.h>

#define WDDM_TAG 'dwXD'

typedef NTSTATUS (NTAPI *WDDM_DDI)(PVOID Context, PVOID Argument);
typedef NTSTATUS (NTAPI *WDDM_DDI_1)(PVOID Handle);

#include <pshpack4.h>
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

typedef struct _WDDM_ARG_ESCAPE
{
    PVOID hDevice;
    ULONG Flags;
    PVOID pPrivateDriverData;
    ULONG PrivateDriverDataSize;
    PVOID hContext;
} WDDM_ARG_ESCAPE;

/*
 * DXGK_DRIVERCAPS: lo que devuelve el miniport en la consulta de tipo
 * DXGKQAITYPE_DRIVERCAPS (1). Solo se modelan los campos que hacen falta
 * para saber cuantos nodos tiene el adaptador y cual es el nodo de
 * paginacion. Los offsets estan fijados con C_ASSERT, con el layout del WDK
 * (la copia de d3dkmddi.h que trae el *drop* del driver lo usa asi:
 * GpuEngineTopology.NbAsymetricProcessingNodes = m_ulNodeCount).
 */
typedef struct _WDDM_DRIVERCAPS
{
    ULONGLONG HighestAcceptableAddress;   /* 0x00 */
    ULONG MaxAllocationListSlotId;         /* 0x08 */
    ULONG ApertureSegmentCommitLimit;      /* 0x0c */
    ULONG MaxPointerWidth;                 /* 0x10 */
    ULONG MaxPointerHeight;                /* 0x14 */
    ULONG PointerCaps;                     /* 0x18 */
    ULONG InterruptMessageNumber;          /* 0x1c */
    ULONG NumberOfSwizzlingRanges;         /* 0x20 */
    ULONG MaxOverlays;                     /* 0x24 */
    ULONG GammaRampCaps;                   /* 0x28 */
    ULONG PresentationCaps;                /* 0x2c */
    ULONG MaxQueuedFlipOnVSync;            /* 0x30 */
    ULONG FlipCaps;                        /* 0x34 */
    ULONG SchedulingCaps;                  /* 0x38 */
    ULONG MemoryManagementCaps;            /* 0x3c */
    ULONG PagingNode;                      /* 0x40 */
    ULONG NbAsymetricProcessingNodes;      /* 0x44 */
    ULONG Reserved[64];                    /* 0x48 */
} WDDM_DRIVERCAPS;
#include <poppack.h>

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

/*
 * DXGKARG_PREEMPTCOMMAND (WDDM 1.x).  El 365.19 lo lee en el binario:
 * NvLDDM_PreemptCommand (objdump 0x5d5b0) pasa a CNvLAdapter::preempt los
 * tres primeros campos del argumento: la cerca (0x00), el nodo (0x04) y el
 * motor (0x08).  El cuarto (Flags) no lo usa.
 */
typedef struct _WDDM_ARG_PREEMPTCOMMAND
{
    ULONG PreemptionFenceId;   /* 0x00 */
    ULONG NodeOrdinal;         /* 0x04 */
    ULONG EngineOrdinal;       /* 0x08 */
    ULONG Flags;               /* 0x0c */
} WDDM_ARG_PREEMPTCOMMAND;

/*
 * DXGK_SEGMENTDESCRIPTOR (WDDM 1.x).  El driver 365.19 lo rellena en la
 * consulta de tipo DXGKQAITYPE_QUERYSEGMENT (2) y lo copia desde
 * m_SegmentData.SegmentDesc[] (memoryCfgMgrWoI.cpp:2366).  El descriptor i
 * es el segmento i+1 (la fuente enumera los segmentos desde 1).
 */
typedef struct _WDDM_SEGMENTDESCRIPTOR
{
    ULONGLONG BaseAddress;          /* 0x00: base logica de GPU del segmento */
    ULONGLONG CpuTranslatedAddress; /* 0x08 */
    ULONG Size;                     /* 0x10 */
    ULONG NbOfBanks;                /* 0x14 */
    SIZE_T *pBankRangeTable;        /* 0x18 */
    SIZE_T CommitLimit;             /* 0x1c */
    ULONG Flags;                    /* 0x20 */
} WDDM_SEGMENTDESCRIPTOR;

C_ASSERT(FIELD_OFFSET(WDDM_ALLOCATIONLIST, PhysicalAddress) == 0x08);
C_ASSERT(sizeof(WDDM_ALLOCATIONLIST) == 0x10);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PREEMPTCOMMAND, NodeOrdinal) == 0x04);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PREEMPTCOMMAND, EngineOrdinal) == 0x08);
C_ASSERT(FIELD_OFFSET(WDDM_SEGMENTDESCRIPTOR, Size) == 0x10);
C_ASSERT(FIELD_OFFSET(WDDM_SEGMENTDESCRIPTOR, Flags) == 0x20);
/*
 * En x86 (ABI de MSVC, la que usa el driver) la struct mide 0x28: los dos
 * PHYSICAL_ADDRESS (8 bytes) alinean la struct a 8, asi que despues de Flags
 * (0x20) quedan 4 bytes de relleno.  Ese es el paso con el que el driver
 * rellena el array de descriptores.
 */
C_ASSERT(sizeof(WDDM_SEGMENTDESCRIPTOR) == 0x28);
C_ASSERT(FIELD_OFFSET(WDDM_DRIVERCAPS, PagingNode) == 0x40);
C_ASSERT(FIELD_OFFSET(WDDM_DRIVERCAPS, NbAsymetricProcessingNodes) == 0x44);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_RENDER, DmaBufferPhysicalAddress) == 0x38);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PATCH, DmaBufferPhysicalAddress) == 0x08);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PATCH, SubmissionFenceId) == 0x48);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_SUBMITCOMMAND, SubmissionFenceId) == 0x2C);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_SUBMITCOMMAND, NodeOrdinal) == 0x48);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_PRESENT, DmaBufferPhysicalAddress) == 0x58);

#define WDDM_APERTURE_SEGMENT   1
#define WDDM_APERTURE_GPU_BASE  0x110000000ULL
#define WDDM_APERTURE_START     0x01000000ULL
#define WDDM_APERTURE_LIMIT     0x40000000ULL

/*
 * El estado que devuelve el miniport cuando su comando no cabe en el buffer
 * de DMA. No es un error: el sistema agranda el buffer y vuelve a llamar al
 * DDI (la fuente real del driver: "insufficient DMA buffer space is perfectly
 * legal", nvlddm.cpp:1779).
 */
#define WDDM_STATUS_INSUFFICIENT_DMA_BUFFER ((NTSTATUS)0xC01E0001L)

/*
 * Cuantos intentos se le dan al miniport con un buffer de DMA mas grande y
 * hasta donde llega ese buffer. Es un tope para no entrar en un bucle: si el
 * comando no cabe ni en el buffer maximo, el estado se propaga al UMD.
 */
#define WDDM_RENDER_DMA_RETRIES  3
#define WDDM_MAX_DMA_BUFFER_SIZE (4 * 1024 * 1024)

/*
 * El tipo de la consulta de capacidades del driver (DXGKQAITYPE_DRIVERCAPS).
 * Los demas tipos que usa este puente estan en DxgWddmQuerySegmentSizes.
 */
#define WDDM_QAITYPE_DRIVERCAPS 1

/*
 * El tipo de la consulta de los descriptores de segmento
 * (DXGKQAITYPE_QUERYSEGMENT).  Devuelve la base logica de GPU de cada
 * segmento y su tamano: es la unica fuente que tiene el OS de la direccion
 * real de la VRAM.
 */
#define WDDM_QAITYPE_QUERYSEGMENT 2

/*
 * Cuanto se espera por la cerca del contexto antes de reutilizar su buffer
 * de DMA.  La primera espera es corta (el trabajo anterior tiene que estar
 * terminado casi siempre); si no lo esta, se espera mas y se preempta.
 */
#define WDDM_DMA_FENCE_WAIT_MS      100
#define WDDM_DMA_FENCE_WAIT_LONG_MS 2000

/* Cuantos descriptores de segmento se admiten. */
#define WDDM_MAX_SEGMENTS 32

/*
 * Los segmentos del adaptador, tal y como los declara el driver.  El
 * indice es el SegmentId menos uno (el driver enumera los segmentos desde 1).
 */
typedef struct _WDDM_SEGMENT_INFO
{
    ULONGLONG BaseAddress;
    ULONGLONG Size;
    ULONG Flags;
    BOOLEAN Valid;
} WDDM_SEGMENT_INFO;

static ULONGLONG g_WddmApertureCursor = WDDM_APERTURE_START;
static ULONGLONG g_WddmVramCursor = WDDM_VRAM_START;
static LONG g_WddmNextFence = 1000;

/* La cerca de cada preemption que se le pide al driver. */
static volatile LONG g_WddmPreemptFence = 0;

/* Usuario y preemption nunca entran en el rango reservado al paginador. El
 * CAS evita que dos hilos se repartan un valor justo en el umbral. */
static
ULONG
DxgWddmAllocateUserFence(
    _Inout_ volatile LONG *Counter,
    _In_ ULONG FirstValue)
{
    LONG Current, Next;

    for (;;)
    {
        Current = *Counter;
        Next = Current + 1;
        if (Next >= DXGK_PAGING_FENCE_BASE || Next <= 0)
            Next = (LONG)FirstValue;

        if (InterlockedCompareExchange(Counter, Next, Current) == Current)
            return (ULONG)Next;
    }
}

/* Los segmentos que declara el driver (consulta DXGKQAITYPE_QUERYSEGMENT). */
static WDDM_SEGMENT_INFO g_WddmSegments[WDDM_MAX_SEGMENTS];
static volatile LONG g_WddmSegmentsQueried = 0;

/*
 * El mutex que serializa las entregas a la GPU (Render -> Patch ->
 * SubmitCommand) y la presentacion.  Sin el, dos hilos del mismo contexto
 * se pisan: ambos escriben en el mismo buffer de DMA del contexto.
 */
static KMUTEX g_WddmDeliverMutex;
static volatile LONG g_WddmDeliverMutexInit = 0;

static
VOID
DxgWddmReleaseRetiredDma(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context);


/*
 * La topologia de motores y nodos del adaptador, tal y como la dice el
 * miniport (DXGKQAITYPE_DRIVERCAPS). El numero de nodos lo usa el driver
 * para rechazar un contexto de un nodo que no existe (miniport WDDM 1.3),
 * asi que conviene tenerlo antes de crear el contexto y no adivinarlo.
 */
static volatile LONG g_WddmEngineTopologyQueried = 0;
static ULONG g_WddmNodeCount = 1;
static ULONG g_WddmPagingNode = 0;
static BOOLEAN g_WddmMultiEngineAware = FALSE;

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

ULONGLONG
DxgWddmAllocApertureSpace(
    _In_ SIZE_T Bytes)
{
    ULONGLONG Aligned = (Bytes + PAGE_SIZE - 1) & ~((ULONGLONG)PAGE_SIZE - 1);
    ULONGLONG Base;

    if (g_WddmApertureCursor + Aligned > WDDM_APERTURE_LIMIT)
        g_WddmApertureCursor = WDDM_APERTURE_START;

    Base = g_WddmApertureCursor;
    g_WddmApertureCursor += Aligned;
    return Base;
}

ULONGLONG
DxgWddmAllocVramSpace(
    _In_ SIZE_T Bytes,
    _In_ ULONG Alignment)
{
    ULONGLONG Align = (Alignment > PAGE_SIZE) ? Alignment : 0x20000ULL;
    ULONGLONG AlignedSize = (Bytes + Align - 1) & ~(Align - 1);
    ULONGLONG Base;

    Base = (g_WddmVramCursor + Align - 1) & ~(Align - 1);
    if (Base + AlignedSize > WDDM_VRAM_LIMIT)
        Base = WDDM_VRAM_START;

    g_WddmVramCursor = Base + AlignedSize;
    return Base;
}

/*
 * DxgWddmEnsureDeliverMutex: el mutex que serializa las entregas.
 */
static
VOID
DxgWddmEnsureDeliverMutex(VOID)
{
    if (InterlockedCompareExchange(&g_WddmDeliverMutexInit, 1, 0) == 0)
        KeInitializeMutex(&g_WddmDeliverMutex, 0);
}

/*
 * DxgWddmQueryRealSegments: le pregunta al driver por los segmentos que
 * declara (DXGKQAITYPE_QUERYSEGMENT, tipo 2).
 *
 * El driver copia aqui m_SegmentData.SegmentDesc[] (memoryCfgMgrWoI.cpp:2366),
 * y el descriptor i es el segmento i+1 (la fuente enumera desde 1).  De cada
 * segmento nos interesa:
 *
 *  - BaseAddress: la base logica de GPU del segmento.  Es el valor que el
 *    driver suma al desplazamiento de una asignacion cuando calcula la
 *    direccion que va a poner en el command buffer (miniport WDDM 1.3:
 *    getPatchOffset(SegmentId, PhysicalAddress) = qwPhysVirtMapping +
 *    PhysicalAddress, con qwPhysVirtMapping en el +0 de m_SegmentInfo[]).
 *  - Size: el tamano real del segmento.  Sirve para no dar offsets fuera del
 *    segmento (el cursor de VRAM de este repositorio es propio y provisional).
 *
 * Lo que NO se hace aqui es cambiar la direccion de GPU que el repositorio
 * da al UMD: esa base (WDDM_VRAM_GPU_BASE) la invento el repositorio y
 * conectarla con la base real del driver exige medir en la placa que la
 * direccion que el driver pone en el comando parcheado es
 * BaseAddress + desplazamiento.  Queda documentado en el plan (3.4).
 */
static
VOID
DxgWddmQueryRealSegments(VOID)
{
    WDDM_DDI QueryAdapterInfo = (WDDM_DDI)g_MiniportInitData.DxgkDdiQueryAdapterInfo;
    WDDM_ARG_QUERYADAPTERINFO Query;
    WDDM_QUERYSEGMENTOUT Out;
    WDDM_SEGMENTDESCRIPTOR *Desc;
    DXGKRNL_LOCKSTATE LockState;
    ULONG Count, Index;
    NTSTATUS Status;

    if (InterlockedCompareExchange(&g_WddmSegmentsQueried, 1, 0) != 0)
        return;

    if (!DxgWddmDdiValid(QueryAdapterInfo))
        return;

    Desc = ExAllocatePoolWithTag(NonPagedPool,
                                  WDDM_MAX_SEGMENTS * sizeof(WDDM_SEGMENTDESCRIPTOR),
                                  WDDM_TAG);
    if (!Desc)
        return;

    RtlZeroMemory(Desc, WDDM_MAX_SEGMENTS * sizeof(WDDM_SEGMENTDESCRIPTOR));
    RtlZeroMemory(&Out, sizeof(Out));
    RtlZeroMemory(&Query, sizeof(Query));
    Query.Type = WDDM_QAITYPE_QUERYSEGMENT;
    Query.pOutputData = &Out;
    Query.OutputDataSize = sizeof(Out);

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = QueryAdapterInfo(g_MiniportDeviceContext, &Query);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status) || Out.NbSegment == 0 || Out.NbSegment > WDDM_MAX_SEGMENTS)
    {
        DPRINT1("DxgWddm: la consulta de los segmentos del driver (tipo %lu) no sirve: 0x%lx, %lu segmentos\n",
                (ULONG)Query.Type, (ULONG)Status, (ULONG)Out.NbSegment);
        ExFreePoolWithTag(Desc, WDDM_TAG);
        return;
    }

    Count = Out.NbSegment;
    Out.pSegmentDescriptor = Desc;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = QueryAdapterInfo(g_MiniportDeviceContext, &Query);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgWddm: la consulta de los descriptores de segmento fallo 0x%lx\n", (ULONG)Status);
        ExFreePoolWithTag(Desc, WDDM_TAG);
        return;
    }

    for (Index = 0; Index < Count; Index++)
    {
        ULONGLONG Size = Desc[Index].Size;

        /*
         * Los descriptores se validan antes de usarlos: si el paso del
         * array no fuera el del WDK, los valores serian basura.  Un tamano
         * de segmento tiene que ser de megabytes y la base tiene que estar
         * alineada y por debajo de los 4 GB.
         */
        if (Size < (1ULL << 20) || Size > (4ULL << 30) ||
            (Desc[Index].BaseAddress & 0xFFF) != 0 ||
            Desc[Index].BaseAddress > 0xFFFFFFFFULL)
        {
            DPRINT1("DxgWddm: el descriptor de segmento %lu del driver no es creible (base 0x%llx, tamano 0x%llx): no se usa\n",
                    (ULONG)(Index + 1), Desc[Index].BaseAddress, Size);
            continue;
        }

        g_WddmSegments[Index].BaseAddress = Desc[Index].BaseAddress;
        g_WddmSegments[Index].Size = Size;
        g_WddmSegments[Index].Flags = Desc[Index].Flags;
        g_WddmSegments[Index].Valid = TRUE;

        DPRINT1("DxgWddm: segmento %lu del driver: base de GPU 0x%llx, tamano 0x%llx, flags 0x%lx\n",
                (ULONG)(Index + 1), Desc[Index].BaseAddress,
                Size, (ULONG)Desc[Index].Flags);
    }

    ExFreePoolWithTag(Desc, WDDM_TAG);
}

/*
 * DxgWddmGetSegmentBase: la base logica de GPU que declara el driver para
 * un segmento, o 0 si no la ha declarado.
 */
static
ULONGLONG
DxgWddmGetSegmentBase(
    _In_ ULONG SegmentId)
{
    if (SegmentId == 0 || SegmentId > WDDM_MAX_SEGMENTS)
        return 0;

    if (!g_WddmSegments[SegmentId - 1].Valid)
        return 0;

    return g_WddmSegments[SegmentId - 1].BaseAddress;
}

/*
 * DxgWddmGetSegmentSize: el tamano real del segmento, o 0 si no se sabe.
 */
static
ULONGLONG
DxgWddmGetSegmentSize(
    _In_ ULONG SegmentId)
{
    if (SegmentId == 0 || SegmentId > WDDM_MAX_SEGMENTS)
        return 0;

    if (!g_WddmSegments[SegmentId - 1].Valid)
        return 0;

    return g_WddmSegments[SegmentId - 1].Size;
}

/*
 * DxgWddmIsDriverSegment: TRUE si el driver ha declarado ese segmento con
 * una base y un tamano creibles.  Es el criterio que se usa para saber si un
 * segmento es una superficie de VRAM real (y no una direccion provisional
 * que se ha inventado este repositorio).
 */
BOOLEAN
DxgWddmIsDriverSegment(
    _In_ ULONG SegmentId)
{
    if (SegmentId == 0 || SegmentId > WDDM_MAX_SEGMENTS)
        return FALSE;

    return g_WddmSegments[SegmentId - 1].Valid ? TRUE : FALSE;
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
                PUCHAR Desc = Buffer + Seg * 48;
                ULONG Flags = *(PULONG)(Desc + 0x00);
                ULONG Size32 = *(PULONG)(Desc + 0x14);
                if (Flags & 0x1)
                    SharedSys += Size32;
                else
                    DedicatedVram += Size32;
            }

            if (DedicatedVram)
                Info->DedicatedVideoMemorySize = DedicatedVram;
            if (SharedSys)
                Info->SharedSystemMemorySize = SharedSys;
            break;
        }
    }

    ExFreePoolWithTag(Buffer, WDDM_TAG);
    return STATUS_SUCCESS;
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
    if (!DxgkMiniportIsWddm())
        return STATUS_SUCCESS;

    /*
     * Contrato WDDM 1.x: no hay DxgkDdiCreateDevice. El modelo de WDDM 2.0
     * crea un "device grafico con contexto" por proceso, y el miniport WDDM
     * 1.x no lo tiene: su unidad es el adaptador. Asi que el handle del
     * miniport es el handle del adaptador (el contexto que devolvio su
     * DxgkDdiAddDevice), no NULL: con NULL la tuberia de la GPU queda
     * muerta en silencio (CreateAllocation, CreateContext, Render y Present
     * se omiten uno a uno sin decir nada).
     */
    if (DxgkMiniportIsWddm1x())
    {
        *MiniportDeviceOut = g_MiniportDeviceContext;
        DPRINT1("DxgWddm: miniport WDDM 1.x: sin DxgkDdiCreateDevice, se usa el handle del adaptador 0x%lx\n",
                (ULONG_PTR)*MiniportDeviceOut);
        return STATUS_SUCCESS;
    }

    /*
     * Contrato WDDM 2.x: sin DxgkDdiCreateDevice valido el device no se puede
     * crear. Antes esto devolvia STATUS_SUCCESS con el handle a NULL y el
     * pipeline se quedaba muerto sin diagnostico; ahora es un error
     * explicito, que es lo que el llamante necesita para no seguir como si
     * nada.
     */
    if (!DxgWddmDdiValid(CreateDevice))
    {
        DPRINT1("DxgWddm: el miniport WDDM 2.x no trae DxgkDdiCreateDevice: no se puede crear el device\n");
        return STATUS_NOT_SUPPORTED;
    }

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

    if (!NT_SUCCESS(Status))
    {
        /*
         * El miniport fallo al crear el device: no se puede fingir que el
         * device existe. El error sube al llamante (wddminterface.c), que
         * libera la entrada del device y devuelve el fallo al modo usuario.
         */
        DPRINT1("DxgWddm: CreateDevice fallo 0x%lx: el device no se crea y la llamada de modo usuario falla\n",
                (ULONG)Status);
    }

    return Status;
}

VOID
DxgWddmDestroyDevice(
    _In_opt_ PVOID MiniportDeviceHandle)
{
    WDDM_DDI_1 DestroyDevice = (WDDM_DDI_1)g_MiniportInitData.DxgkDdiDestroyDevice;
    DXGKRNL_LOCKSTATE LockState;

    if (!MiniportDeviceHandle || !DxgkMiniportIsWddm())
        return;

    /*
     * Contrato WDDM 1.x: no hay DxgkDdiDestroyDevice (el device grafico con
     * contexto es de WDDM 2.0). El handle del miniport es el del adaptador y
     * lo destruye el propio miniport en su RemoveDevice.
     */
    if (DxgkMiniportIsWddm1x())
    {
        DPRINT1("DxgWddm: miniport WDDM 1.x: sin DxgkDdiDestroyDevice, no se hace nada\n");
        return;
    }

    if (!DxgWddmDdiValid(DestroyDevice))
        return;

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

    /*
     * El driver de NVIDIA pide la parte del contexto que va en la memoria de
     * video con DxgkCbCreateContextAllocation, desde dentro de
     * DxgkDdiCreateAllocation.  Ahora que ya no tiene el lock del miniport, se
     * le dice donde esta esa parte en la VRAM, que es lo que espera con la
     * operacion INIT_CONTEXT_RESOURCE del BuildPagingBuffer.  Sin esto, el
     * contexto grafico se queda con la direccion 0 y el motor grafico de la
     * GPU carga desde ahi, con un fallo de PDE y GR_FAULT_DURING_CTXSW que
     * hace fallar todos los renders con 0xc00000e8.
     */
    if (NT_SUCCESS(Status))
    {
        for (Index = 0; Index < pCreate->NumAllocations; Index++)
        {
            DxgkIntWvInitContextResource((HANDLE)(ULONG_PTR)pCreate->pAllocationInfo[Index].hAllocation);
        }
    }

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

    /*
     * Los segmentos que declara el driver: su base logica de GPU y su
     * tamano.  Es la unica fuente real de donde vive la VRAM (el resto de
     * las direcciones de este repositorio son provisionales).
     */
    DxgWddmQueryRealSegments();

    for (Index = 0; Index < pCreate->NumAllocations; Index++)
    {
        static volatile LONG AllocLogCount = 0;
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
             * Si nvlddmkm solicita apertura NO cacheable (Flags.Cached == 0,
             * PTE GPU 0x6 = SYS_NCOH), la GPU NO hace snoop de la cache CPU.
             * Reservar paginas con MmWriteCombined evita que las escrituras de
             * nvoglv32 (shaders/estado/comandos) queden atrapadas en la cache
             * L1/L2/L3 y la GPU lea ceros de la RAM.
             */
            if (WantWc && !Entry->pMemory && BackingBytes <= (64 * 1024 * 1024))
            {
                PHYSICAL_ADDRESS Low, High, Skip;
                PMDL WcMdl;

                Low.QuadPart = 0;
                High.QuadPart = 0xFFFFFFFFULL;
                Skip.QuadPart = 0;
                WcMdl = MmAllocatePagesForMdlEx(Low, High, Skip, BackingBytes, MmWriteCombined, 0);
                if (WcMdl && MmGetMdlByteCount(WcMdl) >= BackingBytes)
                {
                    ULONGLONG AperOff = DxgWddmAllocApertureSpace(BackingBytes);
                    Entry->BackingMdl = WcMdl;
                    Entry->PagesFromMdl = TRUE;
                    Entry->WriteCombined = TRUE;
                    Entry->MdlLocked = FALSE;
                    Entry->bUserMemory = FALSE;
                    Entry->SegmentId = WDDM_APERTURE_SEGMENT;
                    Entry->SegmentAddress = AperOff;
                    Entry->GpuVirtualAddress = WDDM_APERTURE_GPU_BASE + AperOff;

                    DxgkIntWvMapAperture(Entry->MiniportAllocation,
                                         Entry->BackingMdl,
                                         (SIZE_T)(AperOff / PAGE_SIZE),
                                         BackingBytes / PAGE_SIZE);
                }
                else if (WcMdl)
                {
                    MmFreePagesFromMdl(WcMdl);
                    ExFreePool(WcMdl);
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
                    ULONGLONG AperOff = DxgWddmAllocApertureSpace(BackingBytes);
                    MmBuildMdlForNonPagedPool(Entry->BackingMdl);
                    Entry->MdlLocked = FALSE;
                    Entry->SegmentId = WDDM_APERTURE_SEGMENT;
                    Entry->SegmentAddress = AperOff;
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
                        ULONGLONG AperOff = DxgWddmAllocApertureSpace(BackingBytes);
                        Entry->BackingMdl = UserMdl;
                        Entry->MdlLocked = TRUE;
                        Entry->SegmentId = WDDM_APERTURE_SEGMENT;
                        Entry->SegmentAddress = AperOff;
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

            /*
             * RESIDENCIA REAL: una asignacion de usuario que esta en RAM se
             * puede hacer residente en la VRAM.  En WDDM 1.x eso se hace con
             * DXGK_OPERATION_TRANSFER (contrato WDDM 1.3), que es lo que
             * hace este repositorio con DxgkIntWvTransferPages.
             *
             * NO se hace por defecto: la direccion de GPU que veria el UMD
             * cambia, y eso toca el camino que hoy funciona en la placa.  Se
             * hace solo con el valor de registro "PromoteToVram" = 1 en la
             * clave del driver, y si la copia falla la asignacion se queda en
             * la apertura (el comportamiento anterior).
             */
            if (Entry->BackingMdl && Entry->bUserMemory)
            {
                ULONG Promote = 0;

                if (NT_SUCCESS(DxgWddmReadDeviceRegDword(L"PromoteToVram", &Promote)) &&
                    Promote == 1 &&
                    !AllocInfos[Index].Flags.CpuVisible &&
                    DxgWddmIsDriverSegment(WDDM_VRAM_SEGMENT))
                {
                    SIZE_T Pages = BackingBytes / PAGE_SIZE;
                    ULONGLONG VramOff;
                    NTSTATUS FillStatus;
                    NTSTATUS TransferStatus;

                    VramOff = DxgWddmAllocVramSpace(Entry->Size ? Entry->Size : PAGE_SIZE,
                                                    AllocInfos[Index].Alignment);

                    /* El Fill fija en el driver donde vive la asignacion. */
                    FillStatus = DxgkIntWvFillVram(Entry->MiniportAllocation,
                                                   WDDM_VRAM_SEGMENT,
                                                   VramOff,
                                                   Entry->Size ? Entry->Size : PAGE_SIZE);

                    /* Y el Transfer copia las paginas del sistema. */
                    TransferStatus = DxgkIntWvTransferPages(Entry->MiniportAllocation,
                                                            Entry->BackingMdl,
                                                            0,
                                                            Pages,
                                                            WDDM_VRAM_SEGMENT,
                                                            VramOff);

                    if (NT_SUCCESS(FillStatus) && NT_SUCCESS(TransferStatus))
                    {
                        DPRINT1("DxgWddm: CreateAllocation[%lu] RESIDENTE EN VRAM: desplazamiento 0x%llx en el segmento %lu, %lu paginas copiadas con TRANSFER (direccion de GPU 0x%llx)\n",
                                Index, VramOff, (ULONG)WDDM_VRAM_SEGMENT, (ULONG)Pages,
                                WDDM_VRAM_GPU_BASE + VramOff);

                        Entry->SegmentId = WDDM_VRAM_SEGMENT;
                        Entry->SegmentAddress = VramOff;
                        Entry->GpuVirtualAddress = WDDM_VRAM_GPU_BASE + VramOff;
                    }
                    else
                    {
                        DPRINT1("DxgWddm: CreateAllocation[%lu] la promocion a VRAM ha fallado (fill 0x%lx, transfer 0x%lx): la asignacion se queda en la apertura\n",
                                Index, (ULONG)FillStatus, (ULONG)TransferStatus);
                    }
                }
            }
        }
        else
        {
            SIZE_T FillSize = Entry->Size ? Entry->Size : PAGE_SIZE;
            ULONGLONG VramOff = DxgWddmAllocVramSpace(FillSize,
                                                      AllocInfos[Index].Alignment);
            ULONGLONG RealBase = DxgWddmGetSegmentBase(WDDM_VRAM_SEGMENT);
            NTSTATUS FillStatus;

            Entry->SegmentId = WDDM_VRAM_SEGMENT;
            Entry->SegmentAddress = VramOff;
            Entry->GpuVirtualAddress = WDDM_VRAM_GPU_BASE + VramOff;

            /*
             * Aqui hay que distinguir dos direcciones:
             *
             *  - SegmentAddress (VramOff) es el DESPLAZAMIENTO de la
             *    asignacion dentro del segmento.  Es el valor que va en
             *    DXGK_ALLOCATIONLIST.PhysicalAddress, y el driver le suma la
             *    base logica del segmento para obtener la direccion de GPU
             *    real (miniport WDDM 1.3).  Ese desplazamiento lo elige este
             *    repositorio con su propio cursor: es PROVISIONAL, porque en
             *    Windows el espacio del segmento lo reparte el gestor de
             *    memoria del sistema (Dxgmms1/VidMm), que este arbol no
             *    tiene.
             *  - GpuVirtualAddress es lo que el UMD ve.  La base la invento
             *    este repositorio (WDDM_VRAM_GPU_BASE): tambien es
             *    PROVISIONAL hasta que se pueda comprobar en la placa que la
             *    direccion que el driver pone en el comando parcheado es
             *    (base real del segmento + desplazamiento).  La base real
             *    que declara el driver esta en g_WddmSegments y se registra
             *    en la traza de abajo.
             */
            if (InterlockedIncrement(&AllocLogCount) <= 16)
            {
                DPRINT1("DxgWddm: CreateAllocation[%lu] VRAM: desplazamiento 0x%llx en el segmento %lu (PROVISIONAL), base real del driver 0x%llx, tamano real 0x%llx, direccion de GPU que ve el UMD 0x%llx (PROVISIONAL)\n",
                        Index, VramOff, (ULONG)WDDM_VRAM_SEGMENT, RealBase,
                        DxgWddmGetSegmentSize(WDDM_VRAM_SEGMENT),
                        Entry->GpuVirtualAddress);
            }

            /*
             * Hacer residente la asignacion VRAM en nvlddmkm via
             * DxgkDdiBuildPagingBuffer(DXGK_OPERATION_FILL) antes de
             * OpenAllocation: fija CNvLAllocation->SegmentId=2 y su direccion
             * fisica (0x12f36e) para que OpenAllocation (0x6c09fd) mapee sus
             * PTEs en el VAS GPU del dispositivo y Render #1 no sufra fallo
             * MMU (RC 0x1f).
             */
            FillStatus = DxgkIntWvFillVram(Entry->MiniportAllocation,
                                           WDDM_VRAM_SEGMENT,
                                           VramOff,
                                           FillSize);
            if (!NT_SUCCESS(FillStatus))
            {
                DPRINT1("DxgWddm: FillVram(mp=%p seg=2 off=0x%llx sz=0x%Ix) FALLO 0x%lx\n",
                        Entry->MiniportAllocation, VramOff, FillSize, (ULONG)FillStatus);
            }
        }

        if (InterlockedIncrement(&AllocLogCount) <= 16)
        {
            DPRINT1("DxgWddm: CreateAllocation[%lu] h=0x%lx mp=%p sz=0x%Ix pref=%lu seg=%lu addr=0x%llx user=%u fl=0x%lx wc=%u\n",
                    Index, (ULONG)pCreate->pAllocationInfo[Index].hAllocation,
                    Entry->MiniportAllocation, Entry->Size, PrefSeg,
                    Entry->SegmentId, Entry->SegmentAddress, Entry->bUserMemory ? 1 : 0,
                    (ULONG)AllocInfos[Index].Flags.Value, Entry->WriteCombined ? 1 : 0);
        }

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
        static volatile LONG OpenLogCount = 0;
        WDDM_ARG_OPENALLOCATION OpenArg;
        NTSTATUS OpenStatus;

        /*
         * Contrato WDDM 1.x: no hay DxgkDdiOpenAllocation (los handles de
         * allocation por proceso son del modelo WDDM 2.0). En WDDM 1.x la
         * allocation se maneja con el handle del recurso: la operacion se
         * deja sin hacer con una traza explicita y la entrada se queda con
         * el handle NULL, que es lo que espera el miniport de esa
         * generacion.
         */
        if (DxgkMiniportIsWddm1x())
        {
            DPRINT1("DxgWddm: miniport WDDM 1.x: sin DxgkDdiOpenAllocation, no se hace nada\n");
        }
        else
        {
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
                    AllocEntries[Index]->MiniportDeviceAllocation =
                        OpenInfos[Index].hDeviceSpecificAllocation;

                if (InterlockedIncrement(&OpenLogCount) <= 16)
                {
                    DPRINT1("DxgWddm: OpenAllocation OK num=%lu h[0]=0x%lx devAlloc[0]=%p\n",
                            (ULONG)pCreate->NumAllocations,
                            (ULONG)pCreate->pAllocationInfo[0].hAllocation,
                            AllocEntries[0]->MiniportDeviceAllocation);
                }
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
    }

    if (OpenInfos)
        ExFreePoolWithTag(OpenInfos, WDDM_TAG);
    ExFreePoolWithTag(AllocInfos, WDDM_TAG);
    return STATUS_SUCCESS;
}

VOID
DxgWddmDestroyAllocation(
    _In_opt_ PDXGKRNL_DEVICE_ENTRY Device,
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY Entry,
    _In_opt_ PVOID MiniportResource,
    _In_ BOOLEAN DestroyResource)
{
    WDDM_DDI CloseAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiCloseAllocation;
    WDDM_DDI DestroyAlloc = (WDDM_DDI)g_MiniportInitData.DxgkDdiDestroyAllocation;
    DXGKRNL_LOCKSTATE LockState;

    if (Entry->Locked && Entry->UserLockAddress && Entry->BackingMdl)
    {
        MmUnmapLockedPages(Entry->UserLockAddress, Entry->BackingMdl);
        Entry->UserLockAddress = NULL;
        Entry->Locked = FALSE;
    }

    if (Entry->MiniportOsHandle)
    {
        DxgkIntDestroyHandle(Entry->MiniportOsHandle);
        Entry->MiniportOsHandle = 0;
    }

    if (DxgkMiniportIsWddm())
    {
        if (Entry->SegmentId == WDDM_APERTURE_SEGMENT && Entry->BackingMdl)
        {
            SIZE_T Pages = (Entry->Size + PAGE_SIZE - 1) / PAGE_SIZE;
            if (Pages == 0) Pages = 1;
            DxgkIntWvUnmapAperture(Entry->MiniportAllocation,
                                   (SIZE_T)(Entry->SegmentAddress / PAGE_SIZE),
                                   Pages);
        }

        if (Entry->MiniportDeviceAllocation && Device && Device->MiniportDeviceHandle &&
            DxgWddmDdiValid(CloseAlloc))
        {
            WDDM_ARG_CLOSEALLOCATION CloseArg;
            PVOID OpenHandle = Entry->MiniportDeviceAllocation;

            /*
             * Contrato WDDM 1.x: no hay DxgkDdiCloseAllocation (los handles de
             * allocation por proceso son del modelo WDDM 2.0). La operacion
             * se deja sin hacer con una traza explicita.
             */
            if (DxgkMiniportIsWddm1x())
            {
                DPRINT1("DxgWddm: miniport WDDM 1.x: sin DxgkDdiCloseAllocation, no se hace nada\n");
            }
            else
            {
                CloseArg.NumAllocations = 1;
                CloseArg.pOpenHandleList = &OpenHandle;

                DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
                CloseAlloc(Device->MiniportDeviceHandle, &CloseArg);
                DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
            }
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

    if (Entry->BackingMdl)
    {
        if (Entry->PagesFromMdl)
        {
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

    if (!Entry->BackingMdl && !Entry->pMemory && Entry->Size > 0 && Entry->Size <= (64 * 1024 * 1024))
    {
        SIZE_T AllocBytes = (Entry->Size + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1);
        Entry->pMemory = ExAllocatePoolWithTag(NonPagedPool, AllocBytes, 'dXaM');
        if (!Entry->pMemory)
            return STATUS_NO_MEMORY;
        RtlZeroMemory(Entry->pMemory, AllocBytes);
        Entry->bUserMemory = FALSE;
    }

    if (Entry->pMemory && !Entry->BackingMdl)
    {
        SIZE_T AllocBytes = (Entry->Size < PAGE_SIZE) ? PAGE_SIZE :
                            ((Entry->Size + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1));
        Entry->BackingMdl = IoAllocateMdl(Entry->pMemory, (ULONG)AllocBytes, FALSE, FALSE, NULL);
        if (!Entry->BackingMdl)
            return STATUS_NO_MEMORY;
        MmBuildMdlForNonPagedPool(Entry->BackingMdl);
    }

    if (!Entry->BackingMdl)
        return STATUS_NOT_SUPPORTED;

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
    {
        static volatile LONG LockLogCount = 0;
        if (InterlockedIncrement(&LockLogCount) <= 12)
        {
            DPRINT1("DxgWddm: Lock OK h=0x%lx seg=%lu ptr=%p gpuVA=0x%llx fl=0x%lx\n",
                    (ULONG)pLock->hAllocation, Entry->SegmentId,
                    pLock->pData, pLock->GpuVirtualAddress, (ULONG)pLock->Flags.Value);
        }
    }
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

/*
 * DxgWddmQueryEngineTopology: le pregunta al miniport cuantos nodos tiene
 * el adaptador y en cual esta el nodo de paginacion.
 *
 * El driver lo responde en la consulta de tipo DXGKQAITYPE_DRIVERCAPS (1):
 * GpuEngineTopology.NbAsymetricProcessingNodes = m_ulNodeCount y
 * MemoryManagementCaps.PagingNode = el nodo de paginacion
 * (miniport WDDM 1.3 y :1562). Con eso el repo deja de fijar el nodo y el
 * motor a ciegas.
 *
 * El valor se valida antes de usarlo: si el offset no fuera el del WDK, el
 * numero de nodos estaria fuera de rango y se seguiria con el valor por
 * defecto (un nodo), que es lo que hacia el repo hasta ahora.
 */
static
VOID
DxgWddmQueryEngineTopology(VOID)
{
    WDDM_DDI QueryAdapterInfo = (WDDM_DDI)g_MiniportInitData.DxgkDdiQueryAdapterInfo;
    WDDM_ARG_QUERYADAPTERINFO Query;
    WDDM_DRIVERCAPS Caps;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (InterlockedCompareExchange(&g_WddmEngineTopologyQueried, 1, 0) != 0)
        return;

    if (!DxgWddmDdiValid(QueryAdapterInfo))
        return;

    RtlZeroMemory(&Caps, sizeof(Caps));
    RtlZeroMemory(&Query, sizeof(Query));
    Query.Type = WDDM_QAITYPE_DRIVERCAPS;
    Query.pOutputData = &Caps;
    Query.OutputDataSize = sizeof(Caps);

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = QueryAdapterInfo(g_MiniportDeviceContext, &Query);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgWddm: la consulta de las capacidades del driver (tipo %lu) fallo 0x%lx\n",
                (ULONG)Query.Type, (ULONG)Status);
        return;
    }

    g_WddmMultiEngineAware = (Caps.SchedulingCaps & 1) != 0;
    g_WddmPagingNode = Caps.PagingNode;

    if (Caps.NbAsymetricProcessingNodes >= 1 && Caps.NbAsymetricProcessingNodes <= 16)
        g_WddmNodeCount = Caps.NbAsymetricProcessingNodes;

    DPRINT1("DxgWddm: capacidades del driver: nodos=%lu (se usan %lu), nodo de paginacion=%lu, multi-motor=%lu\n",
            Caps.NbAsymetricProcessingNodes, g_WddmNodeCount, g_WddmPagingNode,
            (ULONG)g_WddmMultiEngineAware);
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
    ULONG i;

    if (!DxgkMiniportIsWddm() || !Device->MiniportDeviceHandle)
        return STATUS_SUCCESS;

    DxgWddmQueryEngineTopology();
    DxgWddmQueryRealSegments();

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.hContext = (PVOID)(ULONG_PTR)Context->hContext;
    Arg.NodeOrdinal = pCreateContext->NodeOrdinal;
    Arg.EngineAffinity = pCreateContext->EngineAffinity ? pCreateContext->EngineAffinity : 1;

    /*
     * El miniport rechaza un contexto de un nodo que no existe
     * (miniport WDDM 1.3: "Invalid context node"). El UMD de WDDM 1.x no
     * dice en que nodo quiere el contexto (su NodeOrdinal es 0), asi que el
     * nodo se comprueba contra el numero de nodos que dice el driver.
     */
    if (Arg.NodeOrdinal >= g_WddmNodeCount)
    {
        DPRINT1("DxgWddm: el nodo %lu no existe (el driver dice %lu nodos): se usa el nodo 0\n",
                Arg.NodeOrdinal, g_WddmNodeCount);
        Arg.NodeOrdinal = 0;
    }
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

    if (DxgkMiniportIsWddm1x())
    {
        /*
         * Contrato WDDM 1.x: no hay DxgkDdiCreateContext. En WDDM 1.x el
         * contexto no es un objeto del miniport: es el propio device (asi lo
         * dice la documentacion de DxgkDdiRender: "si el driver no soporta la
         * creacion de contexto, el subsistema reemplaza el handle del contexto
         * por el handle del device"). El handle del miniport es el del adaptador
         * (que en este contrato es el handle del device), asi que el contexto
         * que se le pasa al miniport es ese mismo.
         *
         * El resto del contexto (tamanos por defecto, buffer de comandos, DMA
         * buffer) se prepara igual: el contexto tiene que quedar usable, si no
         * el camino de ejecucion se queda muerto sin llegar al miniport.
         */
        Arg.hContext = Device->MiniportDeviceHandle;
        Status = STATUS_SUCCESS;
        DPRINT1("DxgWddm: miniport WDDM 1.x: sin DxgkDdiCreateContext, el contexto es el handle del adaptador 0x%lx\n",
                (ULONG_PTR)Arg.hContext);
    }
    else
    {
        if (!DxgWddmDdiValid(CreateContext))
        {
            DPRINT1("DxgWddm: el miniport WDDM 2.x no trae DxgkDdiCreateContext: no se puede crear el contexto\n");
            return STATUS_NOT_SUPPORTED;
        }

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
    }

    Context->MiniportContext = Arg.hContext;
    Context->NodeOrdinal = Arg.NodeOrdinal;
    Context->EngineAffinity = Arg.EngineAffinity;
    /*
     * El motor lo deduce el miniport de la afinidad: recorre los motores y
     * se queda con el primero cuyo bit esta en EngineAffinity
     * (miniport WDDM 1.3). Aqui se calcula igual, para no dejar el
     * EngineOrdinal del SubmitCommand a cero a ciegas.
     */
    Context->EngineOrdinal = 0;
    for (i = 0; i < 16; i++)
    {
        if ((Arg.EngineAffinity & (1UL << i)) != 0)
        {
            Context->EngineOrdinal = i;
            break;
        }
    }
    Context->DmaBufferSize = Arg.DmaBufferSize ? Arg.DmaBufferSize : (64 * 1024);
    Context->DmaBufferSegmentSet = Arg.DmaBufferSegmentSet;
    Context->DmaBufferPrivateDataSize = Arg.DmaBufferPrivateDataSize ? Arg.DmaBufferPrivateDataSize : 4096;
    Context->AllocationListSize = Arg.AllocationListSize ? Arg.AllocationListSize : 256;
    Context->PatchLocationListSize = Arg.PatchLocationListSize ? Arg.PatchLocationListSize : 512;
    Context->RetiredDmaCount = 0;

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
    Context->DmaBufferKernelSize = (ULONG)DmaSize;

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
    if (Context->DmaBufferMdl)
    {
        ULONGLONG AperOff = DxgWddmAllocApertureSpace(DmaSize);
        MmBuildMdlForNonPagedPool(Context->DmaBufferMdl);
        Context->DmaBufferApertureOffset = AperOff;
        DxgkIntWvMapAperture(NULL,
                             Context->DmaBufferMdl,
                             (SIZE_T)(AperOff / PAGE_SIZE),
                             DmaSize / PAGE_SIZE);
    }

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

    DPRINT1("DxgWddm: CreateContext OK h=0x%lx mp=%p node=%lu motor=%lu aff=0x%lx ufl=0x%lx priv=%lu dma=%lu alloc=%lu patch=%lu aper=0x%llx nodos=%lu\n",
            (ULONG)Context->hContext, Context->MiniportContext, Context->NodeOrdinal,
            Context->EngineOrdinal, (ULONG)Context->EngineAffinity,
            (ULONG)pCreateContext->Flags.Value, (ULONG)pCreateContext->PrivateDriverDataSize,
            Context->DmaBufferSize, Context->AllocationListSize, Context->PatchLocationListSize,
            Context->DmaBufferApertureOffset, g_WddmNodeCount);

    {
        static volatile LONG ChanDumpCount = 0;
        if (InterlockedIncrement(&ChanDumpCount) <= 3)
            DxgkIntProbeChannels("CreateContext");
    }

    return STATUS_SUCCESS;
}

VOID
DxgWddmDestroyContext(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context)
{
    WDDM_DDI_1 DestroyCtx = (WDDM_DDI_1)g_MiniportInitData.DxgkDdiDestroyContext;
    DXGKRNL_LOCKSTATE LockState;

    if (Context->DmaBufferMdl)
    {
        SIZE_T Pages = (Context->DmaBufferSize + PAGE_SIZE - 1) / PAGE_SIZE;
        if (DxgkMiniportIsWddm() && Pages)
            DxgkIntWvUnmapAperture(NULL, (SIZE_T)(Context->DmaBufferApertureOffset / PAGE_SIZE), Pages);
        IoFreeMdl(Context->DmaBufferMdl);
        Context->DmaBufferMdl = NULL;
    }

    /*
     * Los buffers de DMA apartados cuando el miniport pidio uno mas grande.
     * Se sueltan aqui, con el contexto: la GPU ya no puede estar leyendolos.
     */
    DxgWddmReleaseRetiredDma(Context);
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

    if (Context->MiniportContext && DxgkMiniportIsWddm())
    {
        /*
         * Contrato WDDM 1.x: no hay DxgkDdiDestroyContext (el contexto no es
         * un objeto del miniport). Se suelta el handle, que es el del
         * adaptador, y no se invoca ninguna DDI.
         */
        if (DxgkMiniportIsWddm1x())
        {
            DPRINT1("DxgWddm: miniport WDDM 1.x: sin DxgkDdiDestroyContext, no se hace nada\n");
            Context->MiniportContext = NULL;
        }
        else if (DxgWddmDdiValid(DestroyCtx))
        {
            DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
            DestroyCtx(Context->MiniportContext);
            DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
            Context->MiniportContext = NULL;
        }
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

/*
 * DxgWddmReleaseRetiredDma: suelta los buffers de DMA apartados.
 *
 * Solo se puede hacer cuando la cerca del contexto ha llegado: la cerca la
 * pone el driver cuando la GPU ha terminado el trabajo, asi que cuando ha
 * llegado, todo lo que se habia entregado antes tambien ha terminado y
 * ningun buffer apartado lo esta leyendo la GPU.
 */
static
VOID
DxgWddmReleaseRetiredDma(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context)
{
    ULONG i;

    for (i = 0; i < Context->RetiredDmaCount; i++)
    {
        SIZE_T Pages = (Context->RetiredDma[i].Size + PAGE_SIZE - 1) / PAGE_SIZE;

        if (DxgkMiniportIsWddm() && Pages)
        {
            DxgkIntWvUnmapAperture(NULL,
                                    (SIZE_T)(Context->RetiredDma[i].ApertureOffset / PAGE_SIZE),
                                    Pages);
        }
        if (Context->RetiredDma[i].Mdl)
            IoFreeMdl(Context->RetiredDma[i].Mdl);
        if (Context->RetiredDma[i].Buffer)
            ExFreePoolWithTag(Context->RetiredDma[i].Buffer, WDDM_TAG);
        Context->RetiredDma[i].Mdl = NULL;
        Context->RetiredDma[i].Buffer = NULL;
    }

    Context->RetiredDmaCount = 0;
}

/*
 * DxgWddmGrowDmaBuffer: el miniport ha dicho que su comando no cabe en el
 * buffer de DMA del contexto (STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER). En
 * Windows eso es legal: el sistema agranda el buffer del contexto y vuelve a
 * llamar al DDI (la fuente real del driver lo dice: "insufficient DMA buffer
 * space is perfectly legal", nvlddm.cpp:1779).
 *
 * El buffer viejo no se suelta aqui: la GPU puede estar leyendolo todavia,
 * asi que se aparta a los buffers retirados del contexto.  Se sueltan cuando
 * llega la cerca del contexto (DxgWddmReleaseRetiredDma) o cuando el
 * contexto se destruye.
 */
static
NTSTATUS
DxgWddmGrowDmaBuffer(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ ULONG NewSize)
{
    PVOID Buffer;
    PMDL Mdl;
    SIZE_T Bytes = (NewSize + PAGE_SIZE - 1) & ~((SIZE_T)PAGE_SIZE - 1);
    ULONGLONG AperOff;
    PDXGKRNL_RETIRED_DMA Retired;

    if (Context->RetiredDmaCount >= WDDM_MAX_RETIRED_DMA_BUFFERS)
        return STATUS_INSUFFICIENT_RESOURCES;

    Buffer = ExAllocatePoolWithTag(NonPagedPool, Bytes, WDDM_TAG);
    if (!Buffer)
        return STATUS_NO_MEMORY;
    RtlZeroMemory(Buffer, Bytes);

    Mdl = IoAllocateMdl(Buffer, (ULONG)Bytes, FALSE, FALSE, NULL);
    if (!Mdl)
    {
        ExFreePoolWithTag(Buffer, WDDM_TAG);
        return STATUS_NO_MEMORY;
    }
    MmBuildMdlForNonPagedPool(Mdl);

    AperOff = DxgWddmAllocApertureSpace(Bytes);
    DxgkIntWvMapAperture(NULL, Mdl, (SIZE_T)(AperOff / PAGE_SIZE), Bytes / PAGE_SIZE);

    /* El buffer viejo pasa a la lista de retirados. */
    Retired = &Context->RetiredDma[Context->RetiredDmaCount++];
    Retired->Buffer = Context->DmaBufferKernel;
    Retired->Mdl = Context->DmaBufferMdl;
    Retired->ApertureOffset = Context->DmaBufferApertureOffset;
    Retired->Size = Context->DmaBufferKernelSize;

    Context->DmaBufferKernel = Buffer;
    Context->DmaBufferMdl = Mdl;
    Context->DmaBufferKernelSize = (ULONG)Bytes;
    Context->DmaBufferApertureOffset = AperOff;

    DPRINT1("DxgWddm: buffer de DMA ampliado a %lu bytes (apertura 0x%llx), retirados %lu\n",
            (ULONG)Bytes, AperOff, Context->RetiredDmaCount);

    return STATUS_SUCCESS;
}

/*
 * DxgWddmPreemptContext: le pide al driver que preempta el trabajo que tiene
 * pendiente en un nodo/motor.
 *
 * El 365.19 lo implementa (trampolin RVA 0x011779C, real 0x004D5B0, objdump
 * 0x5d5b0).  Su NvLDDM_PreemptCommand pasa a CNvLAdapter::preemptCommand los
 * tres primeros campos del argumento: la cerca de preemption (0x00), el nodo
 * (0x04) y el motor (0x08).  El driver exige (miniport WDDM 1.3):
 *
 *  - que no haya ya una preemption en ese nodo/motor,
 *  - que la cerca de preemption sea un identificador unico,
 *  - IRQL DISPATCH_LEVEL.
 *
 * Cuando la preemption se completa, el driver avisa con
 * DXGK_INTERRUPT_DMA_PREEMPTED y la cerca del trabajo interrumpido
 * (miniport WDDM 1.3), que el repo ya sabe recibir (dxgkrnlcb.c:2313).
 */

/*
 * TDR: la via hacia el miniport.
 *
 * El 365.19 implementa las cuatro DDI del TDR:
 *
 *  - DxgkDdiResetFromTimeout  (nvlddm.cpp:2975): resetea el adaptador
 *    entero.  Solo se puede llamar con STATUS_SUCCESS.
 *  - DxgkDdiRestartFromTimeout (nvlddm.cpp:3088): rearranca el adaptador
 *    despues del reset.  Solo STATUS_SUCCESS.
 *  - DxgkDdiQueryEngineStatus (nvlddm.cpp:5667): el planificador se la
 *    llama para los motores que no estan ociosos; el driver pone a 1 el bit
 *    Responsive si el motor esta avanzando y a 0 si esta colgado
 *    (miniport WDDM 1.3, CNvLScheduler::queryEngineStatus).
 *  - DxgkDdiResetEngine (nvlddm.cpp:5753): resetea un motor concreto y
 *    devuelve en LastAbortedFenceId la cerca del ultimo paquete abortionado.
 *
 * El layout de los argumentos es el del WDK 8.1 (d3dkmddi.h:4911 y :4931):
 * QueryEngineStatus = {NodeOrdinal, EngineOrdinal, EngineStatus} y
 * ResetEngine = {NodeOrdinal, EngineOrdinal, LastAbortedFenceId}.
 */
typedef struct _WDDM_ARG_QUERYENGINESTATUS
{
    ULONG NodeOrdinal;        /* 0x00 */
    ULONG EngineOrdinal;      /* 0x04 */
    ULONG EngineStatus;       /* 0x08: bit 0 = Responsive */
} WDDM_ARG_QUERYENGINESTATUS;

typedef struct _WDDM_ARG_RESETENGINE
{
    ULONG NodeOrdinal;        /* 0x00 */
    ULONG EngineOrdinal;      /* 0x04 */
    ULONG LastAbortedFenceId; /* 0x08 */
} WDDM_ARG_RESETENGINE;

C_ASSERT(FIELD_OFFSET(WDDM_ARG_QUERYENGINESTATUS, EngineStatus) == 0x08);
C_ASSERT(FIELD_OFFSET(WDDM_ARG_RESETENGINE, LastAbortedFenceId) == 0x08);

/*
 * DxgWddmQueryEngineStatus: pregunta al driver si el motor esta avanzando.
 */
NTSTATUS
DxgWddmQueryEngineStatus(
    _In_ ULONG NodeOrdinal,
    _In_ ULONG EngineOrdinal,
    _Out_ PBOOLEAN Responsive)
{
    WDDM_DDI QueryStatus = (WDDM_DDI)g_MiniportInitData.DxgkDdiQueryEngineStatus;
    WDDM_ARG_QUERYENGINESTATUS Arg;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (Responsive)
        *Responsive = TRUE;

    if (!DxgWddmDdiValid(QueryStatus))
        return STATUS_NOT_SUPPORTED;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.NodeOrdinal = NodeOrdinal;
    Arg.EngineOrdinal = EngineOrdinal;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = QueryStatus(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (Responsive)
        *Responsive = (Arg.EngineStatus & 1) ? TRUE : FALSE;

    DPRINT1("DxgWddm: QueryEngineStatus(nodo %lu, motor %lu) -> 0x%lx, responsable %u\n",
            NodeOrdinal, EngineOrdinal, (ULONG)Status,
            (Arg.EngineStatus & 1) ? 1 : 0);

    return Status;
}

/*
 * DxgWddmResetEngine: resetea un motor colgado.  El driver devuelve la cerca
 * del ultimo paquete que ha abortado, que es la que hay que dar por terminada
 * (el driver deja el motor listo para aceptar packets nuevos).
 */
NTSTATUS
DxgWddmResetEngine(
    _In_ ULONG NodeOrdinal,
    _In_ ULONG EngineOrdinal,
    _Out_opt_ PULONG LastAbortedFenceId)
{
    WDDM_DDI Reset = (WDDM_DDI)g_MiniportInitData.DxgkDdiResetEngine;
    WDDM_ARG_RESETENGINE Arg;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (LastAbortedFenceId)
        *LastAbortedFenceId = 0;

    if (!DxgWddmDdiValid(Reset))
        return STATUS_NOT_SUPPORTED;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.NodeOrdinal = NodeOrdinal;
    Arg.EngineOrdinal = EngineOrdinal;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = Reset(g_MiniportDeviceContext, &Arg);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (LastAbortedFenceId)
        *LastAbortedFenceId = Arg.LastAbortedFenceId;

    DPRINT1("DxgWddm: ResetEngine(nodo %lu, motor %lu) -> 0x%lx, ultima cerca abortada %lu\n",
            NodeOrdinal, EngineOrdinal, (ULONG)Status, Arg.LastAbortedFenceId);

    return Status;
}

/*
 * DxgWddmResetFromTimeout: el reset del adaptador entero.  El driver solo
 * admite STATUS_SUCCESS (nvlddm.cpp:3030), asi que un fallo se queda en la
 * traza: no se puede hacer nada mas con el adaptador.
 */
NTSTATUS
DxgWddmResetFromTimeout(VOID)
{
    WDDM_DDI_1 Reset = (WDDM_DDI_1)g_MiniportInitData.DxgkDdiResetFromTimeout;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (!DxgWddmDdiValid(Reset))
        return STATUS_NOT_SUPPORTED;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = Reset(g_MiniportDeviceContext);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    DPRINT1("DxgWddm: ResetFromTimeout -> 0x%lx\n", (ULONG)Status);

    return Status;
}

/*
 * DxgWddmRestartFromTimeout: el rearranque del adaptador despues del reset.
 */
NTSTATUS
DxgWddmRestartFromTimeout(VOID)
{
    WDDM_DDI_1 Restart = (WDDM_DDI_1)g_MiniportInitData.DxgkDdiRestartFromTimeout;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (!DxgWddmDdiValid(Restart))
        return STATUS_NOT_SUPPORTED;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = Restart(g_MiniportDeviceContext);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    DPRINT1("DxgWddm: RestartFromTimeout -> 0x%lx\n", (ULONG)Status);

    return Status;
}

static
NTSTATUS
DxgWddmPreemptContext(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context)
{
    WDDM_DDI Preempt = (WDDM_DDI)g_MiniportInitData.DxgkDdiPreemptCommand;
    WDDM_ARG_PREEMPTCOMMAND PreemptArg;
    DXGKRNL_LOCKSTATE LockState;
    KIRQL OldIrql;
    NTSTATUS Status;

    if (!DxgWddmDdiValid(Preempt))
        return STATUS_NOT_SUPPORTED;

    if (Context->PreemptPending)
        return STATUS_DEVICE_BUSY;

    RtlZeroMemory(&PreemptArg, sizeof(PreemptArg));
    PreemptArg.PreemptionFenceId = DxgWddmAllocateUserFence(&g_WddmPreemptFence, 1);
    PreemptArg.NodeOrdinal = Context->NodeOrdinal;
    PreemptArg.EngineOrdinal = Context->EngineOrdinal;
    PreemptArg.Flags = 0;

    Context->PreemptPending = TRUE;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    Status = Preempt(g_MiniportDeviceContext, &PreemptArg);
    KeLowerIrql(OldIrql);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status))
        Context->PreemptPending = FALSE;

    DPRINT1("DxgWddm: preemption pedida al driver: nodo %lu, motor %lu, cerca %lu -> 0x%lx\n",
            (ULONG)Context->NodeOrdinal, (ULONG)Context->EngineOrdinal,
            (ULONG)PreemptArg.PreemptionFenceId, (ULONG)Status);

    return Status;
}

/*
 * DxgWddmWaitContextFence: espera a que la GPU termine el trabajo que este
 * contexto le entrego antes.
 *
 * El buffer de DMA del contexto es UNO SOLO: lo escribe el driver (Render) y
 * lo lee la GPU.  Si el repositorio lo pone a cero mientras la GPU lo esta
 * leyendo, el comando que la GPU ejecuta es basura.  Por eso, antes de tocar
 * ese buffer, hay que esperar a la cerca que el driver pone en la
 * interrupcion DXGK_INTERRUPT_DMA_COMPLETED (dxgkrnlcb.c:2297).
 *
 * El mecanismo de cerca del driver puede no existir en un adaptador (si el
 * driver no avisa de ninguna DMA completada, DxgkIntDmaCompletedFence() se
 * queda en 0).  En ese caso no se espera y no se cambia nada: se mantiene el
 * comportamiento anterior y se deja traza, para no romper lo que ya funciona.
 *
 * Cuando la cerca llega, se sueltan los buffers de DMA apartados: la GPU ha
 * terminado todo lo que se le entrego de este contexto.
 */
static
NTSTATUS
DxgWddmWaitContextFence(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ ULONG TimeoutMs,
    _In_ BOOLEAN MayPreempt)
{
    NTSTATUS Status;
    ULONG Fence = Context->LastSubmittedFence;

    if (Fence == 0)
        return STATUS_SUCCESS;

    if (Context->FenceWaitUseless)
    {
        /*
         * Antes se comprobo que el driver no avisaba de DMA completadas (o
         * que no avisaba de las de este contexto).  No se espera: si el
         * driver ha empezado a avisar, se vuelve a intentarlo.
         */
        if (DxgkIntDmaCompletedFence() == 0)
            return STATUS_SUCCESS;
        Context->FenceWaitUseless = FALSE;
    }

    Status = DxgkIntWaitForFence(Context->NodeOrdinal, Fence, TimeoutMs);
    if (NT_SUCCESS(Status))
    {
        Context->FenceWaitUseful = TRUE;
        Context->PreemptPending = FALSE;
        DxgWddmReleaseRetiredDma(Context);
        return STATUS_SUCCESS;
    }

    if (DxgkIntDmaCompletedFence() == 0)
    {
        /*
         * El driver no ha avisado de NINGUNA DMA completada: en este
         * adaptador no hay mecanismo de cerca.  No se espera mas y no se
         * aparta el buffer (se comporta como antes), pero queda traza.
         */
        static volatile LONG NoFenceLogCount = 0;

        Context->FenceWaitUseless = TRUE;

        if (InterlockedIncrement(&NoFenceLogCount) <= 8)
        {
            DPRINT1("DxgWddm: el driver no ha avisado de ninguna DMA completada: el buffer de DMA del contexto %lu se reutiliza sin esperar (cerca %lu)\n",
                    (ULONG)Context->hContext, (ULONG)Fence);
        }
        return STATUS_SUCCESS;
    }

    /* No hay salida temprana para el primer timeout de un contexto. Devolver
     * exito aqui reutilizaba el DMA y ademas impedia llegar al TDR, incluso
     * cuando el driver si estaba completando trabajo de otros contextos. */

    if (!MayPreempt)
        return STATUS_TIMEOUT;

    /*
     * La cerca no ha llegado y el driver si avisa de las finalizaciones:
     * la GPU sigue con el trabajo anterior.  Se le pide que lo preempta.
     */
    DxgWddmPreemptContext(Context);

    Status = DxgkIntWaitForFence(Context->NodeOrdinal, Fence, TimeoutMs);
    if (NT_SUCCESS(Status))
    {
        Context->PreemptPending = FALSE;
        DxgWddmReleaseRetiredDma(Context);
        return STATUS_SUCCESS;
    }

    /*
     * TDR: la preemption no ha servido y el trabajo sigue sin terminar.  Este
     * es el punto donde un watchdog de Windows habria pedido el reset del
     * motor.  Aqui no hay watchdog, asi que el disparador minimo es este
     * mismo sitio: se pregunta al driver si el motor esta avanzando
     * (DxgkDdiQueryEngineStatus, que el 365.19 implementa) y, si dice que
     * no, se le pide el reset del motor (DxgkDdiResetEngine).
     *
     * Si el driver no sabe (no tiene la DDI o no contesta), no se hace nada:
     * se mantiene el comportamiento anterior (STATUS_TIMEOUT) para no tocar
     * lo que ya funciona.
     */
    if (Context->TdrChecks < WDDM_MAX_TDR_CHECKS)
    {
        BOOLEAN Responsive = TRUE;

        Context->TdrChecks++;

        Status = DxgWddmQueryEngineStatus(Context->NodeOrdinal,
                                           Context->EngineOrdinal,
                                           &Responsive);
        if (NT_SUCCESS(Status) && !Responsive)
        {
            ULONG LastAborted = 0;

            DPRINT1("DxgWddm: TDR: el motor %lu del nodo %lu no responde (cerca %lu): se pide el reset del motor\n",
                    Context->EngineOrdinal, Context->NodeOrdinal, Fence);

            Status = DxgWddmResetEngine(Context->NodeOrdinal,
                                        Context->EngineOrdinal,
                                        &LastAborted);
            if (NT_SUCCESS(Status))
            {
                Context->TdrHung = TRUE;
                Context->PreemptPending = FALSE;

                /*
                 * La cerca del trabajo abortionado la da el driver.  A partir
                 * de aqui el motor esta listo paraAcceptar trabajo nuevo, asi
                 * que el buffer de DMA se puede reutilizar.
                 */
                if (LastAborted)
                    DPRINT1("DxgWddm: TDR: motor %lu reseteado, ultima cerca abortada %lu\n",
                            Context->EngineOrdinal, LastAborted);
                DxgWddmReleaseRetiredDma(Context);
                return STATUS_SUCCESS;
            }

            /*
             * El reset por motor no ha valido: se prueba el reset del
             * adaptador entero (ResetFromTimeout + RestartFromTimeout), que
             * es lo que hace el watchdog de Windows cuando el reset por motor
             * no basta.
             */
            DPRINT1("DxgWddm: TDR: el reset del motor no ha valido (0x%lx): se pide el reset del adaptador\n",
                    (ULONG)Status);
            if (NT_SUCCESS(DxgWddmResetFromTimeout()))
                DxgWddmRestartFromTimeout();
        }
    }

    return STATUS_TIMEOUT;
}

/*
 * DxgWddmFillAllocationList: mete una asignacion del repositorio en la lista
 * de allocations que ve el miniport (DXGK_ALLOCATIONLIST).
 *
 * Lo que el driver hace con cada entrada (miniport WDDM 1.3):
 *
 *  - hDeviceSpecificAllocation: lo resuelve con toAllocReference() y saca de
 *    ahi la asignacion del driver (de la que saca su direccion de GPU).
 *  - SegmentId: el segmento donde vive la asignacion.
 *  - PhysicalAddress: el DESPLAZAMIENTO de la asignacion DENTRO del
 *    segmento.  El driver lo suma a la base logica del segmento para
 *    obtener la direccion de GPU que pone en el command buffer
 *    (miniport WDDM 1.3: getPatchOffset(SegmentId, PhysicalAddress), que en
 *    el 365.19 es el +0 de m_SegmentInfo[] mas el desplazamiento, objdump
 *    0xd3f5d).
 *
 * Por eso aqui va el desplazamiento del segmento (Alloc->SegmentAddress) y
 * no la direccion de GPU entera: la base la pone el driver.
 */
static
VOID
DxgWddmFillAllocationList(
    _Out_ WDDM_ALLOCATIONLIST *Entry,
    _In_ PDXGKRNL_ALLOCATION_ENTRY Alloc,
    _In_ BOOLEAN WriteOperation)
{
    Entry->hDeviceSpecificAllocation =
        Alloc->MiniportDeviceAllocation ? Alloc->MiniportDeviceAllocation
                                         : Alloc->MiniportAllocation;
    Entry->WriteOperation = WriteOperation ? 1 : 0;
    Entry->SegmentId = Alloc->SegmentId;
    Entry->PhysicalAddress = Alloc->SegmentAddress;
}

/*
 * DxgWddmDeliverCommand: la entrega del trabajo a la GPU por el camino WDDM
 * 1.x: Render (el miniport escribe sus comandos en el buffer de DMA), Patch
 * (el miniport recibe la lista de parches que ha generado) y SubmitCommand
 * (el trabajo se manda a la GPU).
 *
 * Lo usan los dos caminos de entrada del command buffer: el de D3D9
 * (DxgWddmRender, con el command buffer que el UMD escribe en el buffer del
 * contexto) y el de D3D11 (DxgWddmSubmitCommand, con el command buffer que
 * el UMD ya escribio en una allocation).
 */
static
NTSTATUS
DxgWddmDeliverCommand(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Inout_ WDDM_ARG_RENDER *pRenderArg,
    _In_opt_ WDDM_ALLOCATIONLIST *pAllocList,
    _In_ ULONG AllocCount,
    _In_opt_ D3DDDI_PATCHLOCATIONLIST *pPatchIn,
    _In_ ULONG PatchCount)
{
    WDDM_DDI RenderDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiRender;
    WDDM_DDI PatchDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiPatch;
    WDDM_DDI SubmitDdi = (WDDM_DDI)g_MiniportInitData.DxgkDdiSubmitCommand;
    D3DDDI_PATCHLOCATIONLIST *PatchOut;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;
    NTSTATUS FenceStatus;
    ULONG Attempt;

    if (!DxgWddmDdiValid(RenderDdi))
        return STATUS_DEVICE_NOT_READY;

    PatchOut = ExAllocatePoolWithTag(NonPagedPool,
                                      Context->PatchLocationListSize * sizeof(D3DDDI_PATCHLOCATIONLIST),
                                      WDDM_TAG);
    if (!PatchOut)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(PatchOut, Context->PatchLocationListSize * sizeof(D3DDDI_PATCHLOCATIONLIST));

    pRenderArg->pAllocationList = pAllocList;
    pRenderArg->AllocationListSize = AllocCount;
    pRenderArg->pPatchLocationListIn = pPatchIn;
    pRenderArg->PatchLocationListInSize = PatchCount;
    pRenderArg->PatchLocationListOutSize = Context->PatchLocationListSize;

    /*
     * Las entregas del mismo contexto no se pisan: el buffer de DMA del
     * contexto es uno solo y lo escriben el driver (Render) y la GPU
     * (SubmitCommand).  Con dos hilos a la vez, uno pondria a cero el buffer
     * mientras el otro esta en mitad de la secuencia Render -> Patch ->
     * SubmitCommand.
     */
    DxgWddmEnsureDeliverMutex();
    KeWaitForSingleObject(&g_WddmDeliverMutex, Executive, KernelMode, FALSE, NULL);

    /*
     * Antes de tocar el buffer de DMA hay que estar seguro de que la GPU ya
     * ha terminado el trabajo anterior (punto 2 del encargo).  Si la cerca
     * no llega, se espera mas y se preempta; si tampoco, se aparta el buffer
     * viejo (el driver pide uno mas grande y este lo deja aparte) para no
     * pisar lo que la GPU esta leyendo.
     */
    FenceStatus = DxgWddmWaitContextFence(Context, WDDM_DMA_FENCE_WAIT_MS, FALSE);
    if (FenceStatus == STATUS_TIMEOUT)
    {
        FenceStatus = DxgWddmWaitContextFence(Context, WDDM_DMA_FENCE_WAIT_LONG_MS, TRUE);
        if (FenceStatus == STATUS_TIMEOUT)
        {
            DPRINT1("DxgWddm: la cerca %lu del contexto %lu no ha llegado: se aparta el buffer de DMA para no pisarlo\n",
                    (ULONG)Context->LastSubmittedFence, (ULONG)Context->hContext);

            Status = DxgWddmGrowDmaBuffer(Context, Context->DmaBufferKernelSize);
            if (!NT_SUCCESS(Status))
            {
                DPRINT1("DxgWddm: no se pudo apartar el buffer de DMA: 0x%lx\n", (ULONG)Status);
                KeReleaseMutex(&g_WddmDeliverMutex, FALSE);
                ExFreePoolWithTag(PatchOut, WDDM_TAG);
                return Status;
            }
        }
    }

    /*
     * El miniport puede decir que su comando no cabe en el buffer de DMA.
     * Eso no es un error: el buffer se agranda y se le vuelve a llamar, con
     * un tope de intentos para no entrar en un bucle.
     */
    for (Attempt = 0; Attempt <= WDDM_RENDER_DMA_RETRIES; Attempt++)
    {
        RtlZeroMemory(Context->DmaBufferKernel, Context->DmaBufferKernelSize);
        RtlZeroMemory(Context->DmaPrivateKernel, Context->DmaBufferPrivateDataSize);
        RtlZeroMemory(PatchOut, Context->PatchLocationListSize * sizeof(D3DDDI_PATCHLOCATIONLIST));

        pRenderArg->pDmaBuffer = Context->DmaBufferKernel;
        pRenderArg->DmaSize = Context->DmaBufferKernelSize;
        pRenderArg->pDmaBufferPrivateData = Context->DmaPrivateKernel;
        pRenderArg->DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
        pRenderArg->pPatchLocationListOut = PatchOut;
        pRenderArg->MultipassOffset = 0;
        pRenderArg->DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
        pRenderArg->DmaBufferPhysicalAddress = Context->DmaBufferApertureOffset;

        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = RenderDdi(Context->MiniportContext, pRenderArg);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

        if (Status != WDDM_STATUS_INSUFFICIENT_DMA_BUFFER)
            break;

        if (Attempt == WDDM_RENDER_DMA_RETRIES ||
            Context->DmaBufferKernelSize >= WDDM_MAX_DMA_BUFFER_SIZE)
        {
            DPRINT1("DxgWddm: el miniport pide un buffer de DMA mas grande y no hay mas sitio (intentos %lu, buffer %lu)\n",
                    Attempt, Context->DmaBufferKernelSize);
            break;
        }

        {
            ULONG NewSize = Context->DmaBufferKernelSize * 2;

            if (NewSize > WDDM_MAX_DMA_BUFFER_SIZE)
                NewSize = WDDM_MAX_DMA_BUFFER_SIZE;

            DPRINT1("DxgWddm: STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER: se amplia el buffer de DMA de %lu a %lu bytes\n",
                    Context->DmaBufferKernelSize, NewSize);

            Status = DxgWddmGrowDmaBuffer(Context, NewSize);
            if (!NT_SUCCESS(Status))
            {
                DPRINT1("DxgWddm: no se pudo ampliar el buffer de DMA: 0x%lx\n", (ULONG)Status);
                break;
            }
        }
    }

    if (NT_SUCCESS(Status))
    {
        static volatile LONG RenderLogCount = 0;
        ULONG DmaWritten = (ULONG)((PUCHAR)pRenderArg->pDmaBuffer - (PUCHAR)Context->DmaBufferKernel);
        ULONG PrivWritten = (ULONG)((PUCHAR)pRenderArg->pDmaBufferPrivateData - (PUCHAR)Context->DmaPrivateKernel);
        ULONG PatchOutUsed = (ULONG)(pRenderArg->pPatchLocationListOut - PatchOut);
        ULONG FenceId = DxgWddmAllocateUserFence(&g_WddmNextFence, 1001);
        NTSTATUS PatchStatus = STATUS_SUCCESS;
        NTSTATUS SubmitStatus = STATUS_SUCCESS;

        /* nvlddmkm escribe su cabecera privada en pDmaBufferPrivateData sin avanzar el puntero */
        if (PrivWritten == 0 || PrivWritten > Context->DmaBufferPrivateDataSize)
            PrivWritten = Context->DmaBufferPrivateDataSize;

        if (DmaWritten > 0 && DmaWritten <= Context->DmaBufferKernelSize)
        {
            if (DxgWddmDdiValid(PatchDdi))
            {
                WDDM_ARG_PATCH PatchArg;
                D3DDDI_PATCHLOCATIONLIST *PatchList;
                ULONG PatchEntries;

                /*
                 * La lista de parches que se le da al miniport es la que
                 * genero el UMD (pPatchIn): el driver la copia a su lista de
                 * salida durante el Render (miniport WDDM 1.3) y la aplica
                 * el mismo en el Patch (miniport WDDM 1.3), escribiendo en
                 * el command buffer la direccion de GPU de cada asignacion.
                 *
                 * PatchLocationListSubmissionStart y
                 * PatchLocationListSubmissionLength son un INDICE y un
                 * NUMERO DE ENTRADAS, no bytes: el 365.19 multiplica el
                 * indice por 0x18 (objdump 0xd415a, imul $0x18) y lo usa
                 * sobre pPatchLocationList.
                 */
                PatchList = PatchOut;
                PatchEntries = PatchOutUsed;

                if (PatchCount > 0)
                {
                    ULONG Index;
                    BOOLEAN Valid = (pAllocList != NULL && AllocCount > 0);

                    /*
                     * Cada entrada de parche busca su asignacion por el
                     * AllocationIndex.  Si el indice se sale de la lista de
                     * allocations, el driver leeria fuera de ella: mejor
                     * quedarse sin parches que dejar que el driver lea de mas.
                     */
                    for (Index = 0; Valid && Index < PatchCount; Index++)
                    {
                        if (pPatchIn[Index].AllocationIndex >= AllocCount)
                            Valid = FALSE;
                    }

                    if (Valid)
                    {
                        PatchList = pPatchIn;
                        PatchEntries = PatchCount;
                    }
                    else
                    {
                        DPRINT1("DxgWddm: la lista de parches no encaja con la de allocations (parches %lu, allocations %lu): no se parchea\n",
                                (ULONG)PatchCount, (ULONG)AllocCount);
                        PatchList = NULL;
                        PatchEntries = 0;
                    }
                }

                RtlZeroMemory(&PatchArg, sizeof(PatchArg));
                PatchArg.hContext = Context->MiniportContext;
                PatchArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
                PatchArg.DmaBufferPhysicalAddress = Context->DmaBufferApertureOffset;
                PatchArg.pDmaBuffer = Context->DmaBufferKernel;
                PatchArg.DmaBufferSize = Context->DmaBufferKernelSize;
                PatchArg.DmaBufferSubmissionStartOffset = 0;
                PatchArg.DmaBufferSubmissionEndOffset = DmaWritten;
                PatchArg.pDmaBufferPrivateData = Context->DmaPrivateKernel;
                PatchArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
                PatchArg.DmaBufferPrivateDataSubmissionStartOffset = 0;
                PatchArg.DmaBufferPrivateDataSubmissionEndOffset = PrivWritten;
                PatchArg.pAllocationList = pAllocList;
                PatchArg.AllocationListSize = AllocCount;
                PatchArg.pPatchLocationList = PatchList;
                PatchArg.PatchLocationListSize = Context->PatchLocationListSize;
                PatchArg.PatchLocationListSubmissionStart = 0;
                PatchArg.PatchLocationListSubmissionLength = PatchEntries;
                PatchArg.SubmissionFenceId = FenceId;
                PatchArg.Flags = 0;
                PatchArg.EngineOrdinal = Context->EngineOrdinal;

                DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
                Status = PatchDdi(g_MiniportDeviceContext, &PatchArg);
                DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
                PatchStatus = Status;
            }

            if (NT_SUCCESS(Status) && DxgWddmDdiValid(SubmitDdi))
            {
                WDDM_ARG_SUBMITCOMMAND SubmitArg;
                KIRQL OldIrql;

                RtlZeroMemory(&SubmitArg, sizeof(SubmitArg));
                SubmitArg.hContext = Context->MiniportContext;
                SubmitArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
                SubmitArg.DmaBufferPhysicalAddress = Context->DmaBufferApertureOffset;
                SubmitArg.DmaBufferSize = Context->DmaBufferKernelSize;
                SubmitArg.DmaBufferSubmissionStartOffset = 0;
                SubmitArg.DmaBufferSubmissionEndOffset = DmaWritten;
                SubmitArg.pDmaBufferPrivateData = Context->DmaPrivateKernel;
                SubmitArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
                SubmitArg.DmaBufferPrivateDataSubmissionStartOffset = 0;
                SubmitArg.DmaBufferPrivateDataSubmissionEndOffset = PrivWritten;
                SubmitArg.SubmissionFenceId = FenceId;
                SubmitArg.Flags = 0;
                SubmitArg.EngineOrdinal = Context->EngineOrdinal;
                SubmitArg.DmaBufferVirtualAddress = WDDM_APERTURE_GPU_BASE + Context->DmaBufferApertureOffset;
                SubmitArg.NodeOrdinal = Context->NodeOrdinal;

                KeMemoryBarrier();
                KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
                Status = SubmitDdi(g_MiniportDeviceContext, &SubmitArg);
                KeLowerIrql(OldIrql);
                SubmitStatus = Status;

                if (NT_SUCCESS(Status))
                    Context->LastSubmittedFence = FenceId;
            }
        }

        if (!NT_SUCCESS(Status) || InterlockedIncrement(&RenderLogCount) <= 16)
        {
            DPRINT1("DxgWddm: Render(ctx=0x%lx cmd=%lu alloc=%lu patch=%lu) dma=%lu patchOut=%lu patch=0x%lx submit=0x%lx fence=%lu nodo=%lu motor=%lu\n",
                    (ULONG)Context->hContext, (ULONG)pRenderArg->CommandLength, AllocCount, PatchCount,
                    DmaWritten, PatchOutUsed, (ULONG)PatchStatus, (ULONG)SubmitStatus, FenceId,
                    Context->NodeOrdinal, Context->EngineOrdinal);
            if (RenderLogCount <= 2 && NT_SUCCESS(SubmitStatus))
            {
                const ULONG *Dw = (const ULONG *)Context->DmaBufferKernel;
                LARGE_INTEGER Delay;
                ULONG i;

                DPRINT1("DxgWddm:   dma[0..3]=%08lx %08lx %08lx %08lx\n",
                        Dw[0], Dw[1], Dw[2], Dw[3]);
                for (i = 0; i < min(PatchOutUsed, 4UL); i++)
                {
                    DPRINT1("DxgWddm:   po[%lu] al=%u drv=0x%x alOff=0x%x pOff=0x%x\n",
                            i, PatchOut[i].AllocationIndex, PatchOut[i].DriverId,
                            PatchOut[i].AllocationOffset, PatchOut[i].PatchOffset);
                }
                Delay.QuadPart = -500000LL; /* 50 ms */
                KeDelayExecutionThread(KernelMode, FALSE, &Delay);
                DxgkIntNvLogDelta("Render+Submit");
                DxgkIntProbeGpuFault("Render+Submit");
                DxgkIntProbeChannels("Render+Submit");
            }
        }
    }

    ExFreePoolWithTag(PatchOut, WDDM_TAG);
    return Status;
}

NTSTATUS
DxgWddmRender(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Inout_ D3DKMT_RENDER *pRender)
{
    PUCHAR CmdCopy = NULL;
    SIZE_T CmdCopyLen = 0;
    WDDM_ALLOCATIONLIST *DxgAllocList = NULL;
    D3DDDI_PATCHLOCATIONLIST *PatchIn = NULL;
    ULONG AllocCount = pRender->AllocationCount;
    ULONG PatchCount = pRender->PatchLocationCount;
    WDDM_ARG_RENDER RenderArg;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG i;

    if (!Context->MiniportContext || !Context->DmaBufferKernel)
        return STATUS_DEVICE_NOT_READY;

    /*
     * Contrato WDDM 1.x: no hay DxgkDdiRender de superficie (el del modelo
     * WDDM 2.0). El equivalente de WDDM 1.x es DxgkDdiRenderKm (GDI hardware
     * acceleration), que este puente todavia no implementa: la operacion se
     * deja sin hacer con una traza explicita, en vez de fingir que se hizo.
     */
    if (DxgkMiniportIsWddm1x())
    {
        DPRINT1("DxgWddm: miniport WDDM 1.x: sin DxgkDdiRender de superficie, no se hace nada\n");
        return STATUS_NOT_SUPPORTED;
    }

    if (!DxgWddmDdiValid((WDDM_DDI)g_MiniportInitData.DxgkDdiRender))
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
                DxgWddmFillAllocationList(&DxgAllocList[i], Alloc, TmpAl[i].WriteOperation);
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

    RtlZeroMemory(&RenderArg, sizeof(RenderArg));
    RenderArg.pCommand = CmdCopy;
    RenderArg.CommandLength = pRender->CommandLength;

    Status = DxgWddmDeliverCommand(Context, &RenderArg, DxgAllocList, AllocCount,
                                    PatchIn, PatchCount);

    if (!NT_SUCCESS(Status))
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
    if (PatchIn) ExFreePoolWithTag(PatchIn, WDDM_TAG);
    if (DxgAllocList) ExFreePoolWithTag(DxgAllocList, WDDM_TAG);
    if (CmdCopy) ExFreePoolWithTag(CmdCopy, WDDM_TAG);
    return Status;
}

/*
 * DxgWddmFindAllocationByGpuVa: la allocation que contiene una direccion de
 * GPU. El command buffer de D3D11 vive en una allocation, y su direccion de
 * GPU es lo unico que dice de que contexto es el envio (D3DKMT_SUBMITCOMMAND
 * no lleva hAdapter ni hContext).
 */
static
PDXGKRNL_ALLOCATION_ENTRY
DxgWddmFindAllocationByGpuVa(
    _In_ ULONGLONG GpuVa,
    _Out_ PULONG pIndex)
{
    ULONG Index;

    for (Index = 0; Index < DXGKRNL_MAX_ALLOCATIONS; Index++)
    {
        PDXGKRNL_ALLOCATION_ENTRY Alloc = &DxgAllocations[Index];

        if (!Alloc->InUse || !Alloc->GpuVirtualAddress)
            continue;

        if (Alloc->GpuVirtualAddress == GpuVa ||
            (GpuVa > Alloc->GpuVirtualAddress &&
             GpuVa - Alloc->GpuVirtualAddress < Alloc->Size))
        {
            if (pIndex)
                *pIndex = Index;
            return Alloc;
        }
    }

    return NULL;
}

/*
 * DxgWddmSubmitCommand: el envio del command buffer de D3D11 (WDDM 1.2).
 *
 * El UMD ya ha escrito el command buffer en una allocation y pasa su
 * direccion de GPU. En Windows el planificador (VidSch) lo recibe, ejecuta
 * el manejador de parches y lo entrega al miniport por el camino WDDM 1.x
 * (Render -> Patch -> SubmitCommand).
 *
 * La lista de allocations que ve el miniport se construye con lo que el
 * UMD dice en el propio SubmitCommand:
 *
 *  - la allocation donde vive el command buffer (la que se encuentra por la
 *    direccion de GPU que pasa el UMD), y
 *  - las WrittenPrimaries, que son las superficies que el comando escribe.
 *
 * Con la lista de allocations, el driver puede resolver los handles de sus
 * propias asignaciones (toAllocReference, miniport WDDM 1.3) y calcular la
 * direccion de GPU de cada una.  Lo que NO se puede todavia es la lista de
 * parches: D3DKMT_SUBMITCOMMAND no lleva ninguna, y el manejador de parches
 * (el codigo del UMD que el OS ejecuta antes del SubmitCommand en Windows)
 * no existe en este arbol.  Queda con traza y documentado en el plan
 * (3.4.4.2): sin parches, las direcciones que el comando usa son las que
 * el UMD escribio, no las que el OS resolvio.
 */
NTSTATUS
DxgWddmSubmitCommand(
    _In_ const D3DKMT_SUBMITCOMMAND *pSubmit)
{
    PDXGKRNL_ALLOCATION_ENTRY Alloc;
    D3DKMT_HANDLE AllocHandle = 0;
    ULONG AllocIndex = 0;
    PDXGKRNL_CONTEXT_ENTRY Context = NULL;
    PVOID KernelView = NULL;
    PUCHAR CmdCopy = NULL;
    SIZE_T CmdCopyLen;
    ULONG CmdOffset = 0;
    WDDM_ARG_RENDER RenderArg;
    WDDM_ALLOCATIONLIST *DxgAllocList = NULL;
    ULONG DxgAllocCount = 0;
    ULONG MaxAlloc;
    ULONG NumPrimaries;
    NTSTATUS Status;
    ULONG Index;
    static volatile LONG SubmitLogCount = 0;

    if (!pSubmit)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    if (pSubmit->CommandLength == 0 || pSubmit->Commands == 0)
        return STATUS_INVALID_PARAMETER;

    Alloc = DxgWddmFindAllocationByGpuVa(pSubmit->Commands, &AllocIndex);
    if (!Alloc)
    {
        DPRINT1("DxgWddm: SubmitCommand: la direccion de GPU 0x%llx no es de ninguna allocation\n",
                pSubmit->Commands);
        return STATUS_INVALID_PARAMETER;
    }

    AllocHandle = DXGKRNL_ALLOCATION_HANDLE_TAG | (AllocIndex + 1);

    if (Alloc->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    /* El contexto es el del device al que pertenece la allocation. */
    for (Index = 0; Index < DXGKRNL_MAX_CONTEXTS; Index++)
    {
        PDXGKRNL_CONTEXT_ENTRY Candidate = &DxgContexts[Index];

        if (!Candidate->InUse || Candidate->hDevice != Alloc->hDevice)
            continue;

        if (Candidate->OwnerProcessId != PsGetCurrentProcessId())
            continue;

        Context = Candidate;
        break;
    }

    if (!Context)
    {
        DPRINT1("DxgWddm: SubmitCommand: la allocation 0x%lx (gpu 0x%llx) no tiene contexto\n",
                (ULONG)AllocHandle, pSubmit->Commands);
        return STATUS_INVALID_HANDLE;
    }

    if (!Context->MiniportContext || !Context->DmaBufferKernel)
        return STATUS_DEVICE_NOT_READY;

    /*
     * El command buffer esta en la memoria de la allocation. Se trae a
     * memoria del kernel para poderlo pasar al miniport (que lo lee en su
     * propio espacio, como haria en Windows con el buffer del UMD).
     */
    if (!Alloc->BackingMdl)
    {
        DPRINT1("DxgWddm: SubmitCommand: la allocation 0x%lx no tiene paginas en CPU\n",
                (ULONG)AllocHandle);
        return STATUS_NOT_SUPPORTED;
    }

    /* El command buffer puede empezar dentro de la allocation, no en su
     * principio: el desplazamiento es el mismo en el espacio de la GPU y en
     * las paginas de la allocation. */
    if (pSubmit->Commands < Alloc->GpuVirtualAddress)
        return STATUS_INVALID_PARAMETER;

    CmdOffset = (ULONG)(pSubmit->Commands - Alloc->GpuVirtualAddress);
    if (CmdOffset >= Alloc->Size)
    {
        DPRINT1("DxgWddm: SubmitCommand: el command buffer (gpu 0x%llx) esta fuera de la allocation 0x%lx\n",
                pSubmit->Commands, (ULONG)AllocHandle);
        return STATUS_INVALID_PARAMETER;
    }

    CmdCopyLen = pSubmit->CommandLength;
    if (CmdCopyLen > Alloc->Size - CmdOffset)
    {
        CmdCopyLen = (ULONG)(Alloc->Size - CmdOffset);
        DPRINT1("DxgWddm: SubmitCommand: el command buffer (%lu bytes) no cabe en la allocation 0x%lx: se recorta a %lu\n",
                (ULONG)pSubmit->CommandLength, (ULONG)AllocHandle, CmdCopyLen);
    }

    if (CmdCopyLen == 0)
        return STATUS_INVALID_PARAMETER;

    KernelView = MmMapLockedPagesSpecifyCache(Alloc->BackingMdl,
                                               KernelMode,
                                               Alloc->WriteCombined ? MmWriteCombined : MmCached,
                                               NULL,
                                               FALSE,
                                               NormalPagePriority);
    if (!KernelView)
        return STATUS_INSUFFICIENT_RESOURCES;

    CmdCopy = ExAllocatePoolWithTag(NonPagedPool, CmdCopyLen, WDDM_TAG);
    if (!CmdCopy)
    {
        MmUnmapLockedPages(KernelView, Alloc->BackingMdl);
        return STATUS_NO_MEMORY;
    }

    RtlCopyMemory(CmdCopy, (PUCHAR)KernelView + CmdOffset, CmdCopyLen);
    MmUnmapLockedPages(KernelView, Alloc->BackingMdl);

    /*
     * La lista de allocations que ve el miniport: la del command buffer y las
     * WrittenPrimaries.  El miniport la usa para resolver los handles de sus
     * asignaciones y para saber que resources toca el comando.
     */
    MaxAlloc = Context->AllocationListSize ? Context->AllocationListSize : 1;
    NumPrimaries = pSubmit->NumPrimaries;
    if (NumPrimaries > D3DDDI_MAX_WRITTEN_PRIMARIES)
        NumPrimaries = D3DDDI_MAX_WRITTEN_PRIMARIES;
    if (MaxAlloc > (NumPrimaries + 1))
        MaxAlloc = NumPrimaries + 1;

    DxgAllocList = ExAllocatePoolWithTag(NonPagedPool,
                                          MaxAlloc * sizeof(WDDM_ALLOCATIONLIST),
                                          WDDM_TAG);
    if (!DxgAllocList)
    {
        ExFreePoolWithTag(CmdCopy, WDDM_TAG);
        return STATUS_NO_MEMORY;
    }

    RtlZeroMemory(DxgAllocList, MaxAlloc * sizeof(WDDM_ALLOCATIONLIST));

    /* La allocation del command buffer: el UMD escribe en ella, no la GPU. */
    DxgWddmFillAllocationList(&DxgAllocList[0], Alloc, FALSE);
    DxgAllocCount = 1;

    /* Las superficies que el comando escribe. */
    for (Index = 0; Index < NumPrimaries && DxgAllocCount < MaxAlloc; Index++)
    {
        PDXGKRNL_ALLOCATION_ENTRY Primary =
            DxgIntAllocationFind(pSubmit->WrittenPrimaries[Index]);

        if (!Primary)
            continue;

        DxgWddmFillAllocationList(&DxgAllocList[DxgAllocCount], Primary, TRUE);
        DxgAllocCount++;
    }

    if (InterlockedIncrement(&SubmitLogCount) <= 16)
    {
        DPRINT1("DxgWddm: SubmitCommand: allocations %lu de %lu declaradas (command buffer + %lu written primaries)\n",
                (ULONG)DxgAllocCount, (ULONG)MaxAlloc, (ULONG)NumPrimaries);
    }

    RtlZeroMemory(&RenderArg, sizeof(RenderArg));
    RenderArg.pCommand = CmdCopy;
    RenderArg.CommandLength = (UINT)CmdCopyLen;

    Status = DxgWddmDeliverCommand(Context, &RenderArg, DxgAllocList, DxgAllocCount,
                                    NULL, 0);

    if (InterlockedIncrement(&SubmitLogCount) <= 16)
    {
        DPRINT1("DxgWddm: SubmitCommand(gpu=0x%llx len=%lu ctx=0x%lx nodo=%lu motor=%lu alloc=%lu) -> 0x%lx\n",
                pSubmit->Commands, (ULONG)CmdCopyLen, (ULONG)Context->hContext,
                Context->NodeOrdinal, Context->EngineOrdinal, (ULONG)DxgAllocCount,
                (ULONG)Status);
    }

    ExFreePoolWithTag(DxgAllocList, WDDM_TAG);
    ExFreePoolWithTag(CmdCopy, WDDM_TAG);
    return Status;
}

NTSTATUS
DxgWddmPresent(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ const D3DKMT_PRESENT *pPresent)
{
    static volatile LONG PresentLogCount = 0;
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
    NTSTATUS Status;
    NTSTATUS PatchStatus = STATUS_SUCCESS;
    NTSTATUS SubmitStatus = STATUS_SUCCESS;
    ULONG DmaWritten = 0, PatchOutUsed = 0, FenceId = 0;

    if (!Context || !Context->MiniportContext || !Context->DmaBufferKernel)
    {
        return STATUS_NOT_SUPPORTED;
    }

    /*
     * Contrato WDDM 1.x: no hay DxgkDdiPresent de superficie (el del modelo
     * WDDM 2.0). En WDDM 1.x la presentacion va por el camino del VidPn
     * (DxgkDdiSetVidPnSourceAddress + DxgkDdiCommitVidPn), que es el que
     * usa el puente de presentacion. Aqui la operacion se deja sin hacer con
     * una traza explicita.
     */
    if (DxgkMiniportIsWddm1x())
    {
        DPRINT1("DxgWddm: miniport WDDM 1.x: sin DxgkDdiPresent de superficie, no se hace nada\n");
        return STATUS_NOT_SUPPORTED;
    }

    if (!DxgWddmDdiValid(PresentDdi))
    {
        return STATUS_NOT_SUPPORTED;
    }

    RtlZeroMemory(AllocList, sizeof(AllocList));

    if (pPresent->hDestination)
        DstAlloc = DxgIntAllocationFind(pPresent->hDestination);

    if (DstAlloc)
    {
        DxgWddmFillAllocationList(&AllocList[0], DstAlloc, TRUE);
    }
    else
    {
        PVOID PrimaryAlloc = NULL;
        ULONG PrimarySeg = 0;
        ULONGLONG PrimaryPhys = 0;

        if (DxgkIntWvGetPrimaryInfo(&PrimaryAlloc, &PrimarySeg, &PrimaryPhys))
        {
            AllocList[0].hDeviceSpecificAllocation = PrimaryAlloc;
            AllocList[0].WriteOperation = 1;
            AllocList[0].SegmentId = PrimarySeg;
            AllocList[0].PhysicalAddress = PrimaryPhys;
        }
    }

    SrcAlloc = DxgIntAllocationFind(pPresent->hSource);
    if (SrcAlloc)
    {
        DxgWddmFillAllocationList(&AllocList[1], SrcAlloc, FALSE);
    }

    PatchListSize = Context->PatchLocationListSize ? Context->PatchLocationListSize : 64;
    PatchOut = ExAllocatePoolWithTag(NonPagedPool,
                                     PatchListSize * sizeof(D3DDDI_PATCHLOCATIONLIST),
                                     WDDM_TAG);
    if (!PatchOut)
        return STATUS_NO_MEMORY;
    RtlZeroMemory(PatchOut, PatchListSize * sizeof(D3DDDI_PATCHLOCATIONLIST));

    /*
     * La presentacion usa el mismo buffer de DMA del contexto que los
     * renders: hay que serializarla con ellos y no pisarlo mientras la GPU
     * lo esta leyendo.
     */
    DxgWddmEnsureDeliverMutex();
    KeWaitForSingleObject(&g_WddmDeliverMutex, Executive, KernelMode, FALSE, NULL);

    if (DxgWddmWaitContextFence(Context, WDDM_DMA_FENCE_WAIT_MS, FALSE) == STATUS_TIMEOUT)
    {
        if (DxgWddmWaitContextFence(Context, WDDM_DMA_FENCE_WAIT_LONG_MS, TRUE) == STATUS_TIMEOUT)
        {
            DPRINT1("DxgWddm: la cerca %lu del contexto %lu no ha llegado: se aparta el buffer de DMA para no pisarlo\n",
                    (ULONG)Context->LastSubmittedFence, (ULONG)Context->hContext);

            Status = DxgWddmGrowDmaBuffer(Context, Context->DmaBufferKernelSize);
            if (!NT_SUCCESS(Status))
            {
                DPRINT1("DxgWddm: no se pudo apartar el buffer de DMA: 0x%lx\n", (ULONG)Status);
                KeReleaseMutex(&g_WddmDeliverMutex, FALSE);
                ExFreePoolWithTag(PatchOut, WDDM_TAG);
                return Status;
            }
        }
    }

    RtlZeroMemory(Context->DmaBufferKernel, Context->DmaBufferKernelSize);
    RtlZeroMemory(Context->DmaPrivateKernel, Context->DmaBufferPrivateDataSize);

    RtlZeroMemory(&PresentArg, sizeof(PresentArg));
    PresentArg.pDmaBuffer = Context->DmaBufferKernel;
    PresentArg.DmaSize = Context->DmaBufferKernelSize;
    PresentArg.pDmaBufferPrivateData = Context->DmaPrivateKernel;
    PresentArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
    PresentArg.pAllocationList = AllocList;
    PresentArg.pPatchLocationListOut = PatchOut;
    PresentArg.PatchLocationListOutSize = PatchListSize;
    PresentArg.Color = pPresent->Color;
    PresentArg.DstRect = pPresent->DstRect;
    PresentArg.SrcRect = pPresent->SrcRect;
    if (PresentArg.DstRect.right <= PresentArg.DstRect.left ||
        PresentArg.DstRect.bottom <= PresentArg.DstRect.top)
    {
        ULONG ModeW = 1024, ModeH = 768;
        DxgkIntWvGetActiveMode(&ModeW, &ModeH);
        PresentArg.DstRect.left = 0;
        PresentArg.DstRect.top = 0;
        PresentArg.DstRect.right = (LONG)ModeW;
        PresentArg.DstRect.bottom = (LONG)ModeH;
    }
    if (PresentArg.SrcRect.right <= PresentArg.SrcRect.left ||
        PresentArg.SrcRect.bottom <= PresentArg.SrcRect.top)
    {
        PresentArg.SrcRect = PresentArg.DstRect;
    }
    if (pPresent->SubRectCnt > 0 && pPresent->pSrcSubRects)
    {
        PresentArg.SubRectCnt = pPresent->SubRectCnt;
        PresentArg.pDstSubRects = (const RECT *)(ULONG_PTR)pPresent->pSrcSubRects;
    }
    else
    {
        DefaultSubRect = PresentArg.DstRect;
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

    if (NT_SUCCESS(Status))
    {
        ULONG PrivWritten = (ULONG)((PUCHAR)PresentArg.pDmaBufferPrivateData - (PUCHAR)Context->DmaPrivateKernel);
        DmaWritten = (ULONG)((PUCHAR)PresentArg.pDmaBuffer - (PUCHAR)Context->DmaBufferKernel);
        PatchOutUsed = (ULONG)(PresentArg.pPatchLocationListOut - PatchOut);
        FenceId = DxgWddmAllocateUserFence(&g_WddmNextFence, 1001);

        if (PrivWritten == 0 || PrivWritten > Context->DmaBufferPrivateDataSize)
            PrivWritten = Context->DmaBufferPrivateDataSize;

        if (DmaWritten > 0 && DmaWritten <= Context->DmaBufferKernelSize)
        {
            if (DxgWddmDdiValid(PatchDdi))
            {
                WDDM_ARG_PATCH PatchArg;
                RtlZeroMemory(&PatchArg, sizeof(PatchArg));
                PatchArg.hContext = Context->MiniportContext;
                PatchArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
                PatchArg.DmaBufferPhysicalAddress = Context->DmaBufferApertureOffset;
                PatchArg.pDmaBuffer = Context->DmaBufferKernel;
                PatchArg.DmaBufferSize = Context->DmaBufferKernelSize;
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

            if (NT_SUCCESS(Status) && DxgWddmDdiValid(SubmitDdi))
            {
                WDDM_ARG_SUBMITCOMMAND SubmitArg;
                KIRQL OldIrql;

                RtlZeroMemory(&SubmitArg, sizeof(SubmitArg));
                SubmitArg.hContext = Context->MiniportContext;
                SubmitArg.DmaBufferSegmentId = WDDM_APERTURE_SEGMENT;
                SubmitArg.DmaBufferPhysicalAddress = Context->DmaBufferApertureOffset;
                SubmitArg.DmaBufferSize = Context->DmaBufferKernelSize;
                SubmitArg.DmaBufferSubmissionEndOffset = DmaWritten;
                SubmitArg.pDmaBufferPrivateData = Context->DmaPrivateKernel;
                SubmitArg.DmaBufferPrivateDataSize = Context->DmaBufferPrivateDataSize;
                SubmitArg.DmaBufferPrivateDataSubmissionEndOffset = PrivWritten;
                SubmitArg.SubmissionFenceId = FenceId;
                SubmitArg.VidPnSourceId = pPresent->VidPnSourceId;
                SubmitArg.FlipInterval = pPresent->FlipInterval;
                SubmitArg.Flags = 2; /* Present = 1 */
                SubmitArg.EngineOrdinal = Context->EngineOrdinal;
                SubmitArg.DmaBufferVirtualAddress = WDDM_APERTURE_GPU_BASE + Context->DmaBufferApertureOffset;
                SubmitArg.NodeOrdinal = Context->NodeOrdinal;

                KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
                Status = SubmitDdi(g_MiniportDeviceContext, &SubmitArg);
                KeLowerIrql(OldIrql);
                SubmitStatus = Status;

                if (NT_SUCCESS(Status))
                    Context->LastSubmittedFence = FenceId;
            }
        }
    }

    if (!NT_SUCCESS(Status) || InterlockedIncrement(&PresentLogCount) <= 16)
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
    KeReleaseMutex(&g_WddmDeliverMutex, FALSE);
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

    if (!DxgkIntWvGetPrimaryInfo(&PrimaryAlloc, &PrimarySeg, &PrimaryPhys))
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

/*
 * Busca el dispositivo del miniport que corresponde a un adaptador, entre los
 * que creo el proceso actual.  El driver de NVIDIA usa un solo dispositivo por
 * proceso, asi que con esto basta.
 */
static
PDXGKRNL_DEVICE_ENTRY
DxgWddmFindDefaultDevice(
    _In_ D3DKMT_HANDLE hAdapter)
{
    ULONG i;

    for (i = 0; i < DXGKRNL_MAX_DEVICES; i++)
    {
        PDXGKRNL_DEVICE_ENTRY Dev = &DxgDevices[i];

        if (!Dev->InUse)
            continue;

        if (Dev->hAdapter != hAdapter)
            continue;

        if (Dev->OwnerProcessId != PsGetCurrentProcessId())
            continue;

        if (!Dev->MiniportDeviceHandle)
            continue;

        return Dev;
    }

    return NULL;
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
    else
    {
        /*
         * El ICD de OpenGL de NVIDIA manda sus escapes sin hDevice (solo con
         * el hAdapter), porque en su momento todavia no ha creado el device.
         * El miniport necesita el hDevice para saber sobre que dispositivo
         * trabaja, asi que se le da el del proceso actual.  Sin esto, esos
         * escapes se responden con STATUS_INVALID_PARAMETER y el ICD se queda
         * sin configurar, que es lo que hacia que el contexto grafico de la
         * GPU se quedara sin direccion (valor 0) y el motor grafico cargara
         * desde la direccion 0.
         */
        PDXGKRNL_DEVICE_ENTRY Dev = DxgWddmFindDefaultDevice(pEscape->hAdapter);
        if (Dev)
        {
            Arg.hDevice = Dev->MiniportDeviceHandle;
        }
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

    if (!NT_SUCCESS(Status) || InterlockedIncrement(&EscapeLogCount) <= 16)
    {
        DPRINT1("DxgWddm: Escape(type=%lu udev=0x%lx uctx=0x%lx dev=%p ctx=%p sz=%lu fl=0x%lx) -> 0x%lx\n",
                (ULONG)pEscape->Type, (ULONG)pEscape->hDevice, (ULONG)pEscape->hContext,
                Arg.hDevice, Arg.hContext, (ULONG)Arg.PrivateDriverDataSize,
                (ULONG)Arg.Flags, (ULONG)Status);
        if (!NT_SUCCESS(Status) && Arg.pPrivateDriverData && Arg.PrivateDriverDataSize >= 32)
        {
            _SEH2_TRY
            {
                const ULONG *W = (const ULONG *)Arg.pPrivateDriverData;
                ProbeForRead((PVOID)W, 32, 1);
                DPRINT1("DxgWddm:   esc[0..7]=%08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                        W[0], W[1], W[2], W[3], W[4], W[5], W[6], W[7]);
            }
            _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
            {
            }
            _SEH2_END;
        }
    }

    return Status;
}
