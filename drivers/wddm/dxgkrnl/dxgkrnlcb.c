/*
 * dxgkrnlcb.c: los callbacks (DxgkCb*) que dxgkrnl le entrega al miniport
 * dentro de la DXGKRNL_INTERFACE, mas el constructor de esa tabla.
 *
 * El miniport de Windows de verdad (por ejemplo el de NVIDIA) no es un
 * miniport RDDM: espera el contrato de la era WDDM 1.x, el mismo que
 * documenta el WDK (dispmprt.h). Ese contrato tiene dos piezas:
 *
 *  - el miniport llama a estos DxgkCb* desde su StartDevice y desde el
 *    camino de la GPU (leer el espacio de configuracion del PCI, mapear sus
 *    BAR, pedir el PDO y la lista de recursos, ...);
 *  - la DXGKRNL_INTERFACE lleva Size, Version y DeviceHandle, y el miniport
 *    decide que parte de la tabla usa segun la Version.
 *
 * Por eso el DeviceHandle es el propio PDO del adaptador: con el se
 * localiza el miniport y el hardware al que pertenece la llamada.
 */

#include "dxgkrnl.h"
#include <ntifs.h>
#include <debug.h>

C_ASSERT(FIELD_OFFSET(DXGKARGCB_CREATECONTEXTALLOCATION, hAllocation) == 0x30);
C_ASSERT(FIELD_OFFSET(DXGKARGCB_NOTIFY_INTERRUPT_DATA, DmaCompleted.SubmissionFenceId) == 0x08);
C_ASSERT(FIELD_OFFSET(DXGKARGCB_NOTIFY_INTERRUPT_DATA, DmaCompleted.NodeOrdinal) == 0x0C);

#define DXGK_MAX_NODES 16
#define DXGK_CTX_ALLOC_MAX_BYTES (16 * 1024 * 1024)
#define DXGK_NOTIFY_DPC_DMA   0x00000001
#define DXGK_NOTIFY_DPC_VSYNC 0x00000002


typedef struct _DXGK_MAPPED_MEMORY_ENTRY
{
    LIST_ENTRY ListEntry;
    PVOID VirtualAddress;
    PVOID MappedBase;
    SIZE_T Length;
    PEPROCESS Process;
    BOOLEAN IsUserMode;
} DXGK_MAPPED_MEMORY_ENTRY, *PDXGK_MAPPED_MEMORY_ENTRY;

static LIST_ENTRY g_DxgkrnlCtxAllocs = { &g_DxgkrnlCtxAllocs, &g_DxgkrnlCtxAllocs };
static KSPIN_LOCK g_DxgkrnlCtxAllocLock;
static LIST_ENTRY g_DxgkrnlMappings = { &g_DxgkrnlMappings, &g_DxgkrnlMappings };
static KSPIN_LOCK g_DxgkrnlMapLock;
static KEVENT g_DmaFenceEvent;
static KEVENT g_VsyncEvent;
static volatile BOOLEAN g_CallbacksInitialized = FALSE;
static volatile LONG g_NotifyDpcPending;

static VOID DxgkIntEnsureCallbacksInit(VOID);

extern NTSYSAPI USHORT NTAPI RtlCaptureStackBackTrace(
    _In_ ULONG FramesToSkip,
    _In_ ULONG FramesToCapture,
    _Out_writes_to_(FramesToCapture, return) PVOID *BackTrace,
    _Out_opt_ PULONG BackTraceHash);


/*
 * Callbacks de WIN8 y WDDM 1.3.
 *
 * La tabla DXGKRNL_INTERFACE se compila con la version de DDI mas nueva
 * que soporta este arbol, con lo que tiene entradas de WIN8, WDDM 1.3 y
 * posteriores. Al miniport se le anuncia la version 0x4002 (WDDM 1.3), con
 * lo que puede llamar a los callbacks de WIN8 y WDDM 1.3. Si esos
 * punteros se quedan a NULL, el miniport salta a la direccion cero y el
 * sistema se cae.
 *
 * Por eso se rellenan todos. Los que ReactOS no puede hacer de verdad
 * devuelven un error, que es lo que espera el miniport cuando la
 * operacion no esta soportada.
 */


/*
 * Busca la asignacion de contexto por el handle que dio el driver.
 */
static
PDXGK_CONTEXT_ALLOC_ENTRY
DxgkIntFindContextAllocByDriver(
    _In_ HANDLE hDriverAllocation)
{
    PLIST_ENTRY List;
    PDXGK_CONTEXT_ALLOC_ENTRY Entry = NULL;
    KIRQL OldIrql;

    if (!hDriverAllocation)
        return NULL;

    KeAcquireSpinLock(&g_DxgkrnlCtxAllocLock, &OldIrql);
    for (List = g_DxgkrnlCtxAllocs.Flink;
         List != &g_DxgkrnlCtxAllocs;
         List = List->Flink)
    {
        PDXGK_CONTEXT_ALLOC_ENTRY Candidate =
            CONTAINING_RECORD(List, DXGK_CONTEXT_ALLOC_ENTRY, ListEntry);
        if (Candidate->hDriverAllocation == hDriverAllocation)
        {
            Entry = Candidate;
            break;
        }
    }
    KeReleaseSpinLock(&g_DxgkrnlCtxAllocLock, OldIrql);

    return Entry;
}

/*
 * Le dice al miniport donde esta en la memoria de video la parte del contexto
 * que el driver escribio.  Sin esto, el driver deja la direccion del contexto
 * grafico a cero, y el motor grafico de la GPU la carga desde la direccion 0,
 * con un fallo de PDE y GR_FAULT_DURING_CTXSW que hace fallar todos los
 * renders siguientes.
 *
 * El driver NVIDIA 365.19 es WDDM 1.3: Destination.SegmentAddress lleva el
 * desplazamiento dentro del segmento y Destination.VirtualAddress el backing
 * de CPU, tal como define DXGKARG_BUILDPAGINGBUFFER del WDK 8.1.
 */
NTSTATUS
DxgkIntWvInitContextResource(
    _In_ HANDLE hAllocation)
{
    PDXGK_CONTEXT_ALLOC_ENTRY Entry;
    WV_ARG_BUILDPAGINGBUFFER Arg;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    Entry = DxgkIntFindContextAllocByOsHandle(hAllocation);
    if (!Entry)
    {
        Entry = DxgkIntFindContextAllocByDriver(hAllocation);
    }

    if (!Entry)
    {
        return STATUS_NOT_FOUND;
    }
    if (Entry->InitContextResourceDone)
    {
        return STATUS_SUCCESS;
    }

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_INIT_CONTEXT_RESOURCE;
    Arg.InitContextResource.hAllocation = Entry->hDriverAllocation;
    Arg.InitContextResource.Destination.SegmentId = Entry->SegmentId;
    Arg.InitContextResource.Destination.SegmentAddress = Entry->SegmentAddress;
    Arg.InitContextResource.Destination.VirtualAddress = Entry->BackingBuffer;
    Arg.hSystemContext = DxgkIntWvGetSystemContext();

    /* El primer argumento es hAdapter; hSystemContext va dentro de Arg. */
    DPRINT1("DxgKrnl: InitContextResource(hdrv=%p segment=%lu address=0x%I64x cpu=%p): llamando al miniport\n",
            Entry->hDriverAllocation, (ULONG)Entry->SegmentId,
            Entry->SegmentAddress, Entry->BackingBuffer);
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = WvBuildAndSubmit(g_MiniportDeviceContext, &Arg, "init-ctx");
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: InitContextResource(hdrv=%p va=0x%I64x) FALLO 0x%lx\n",
                Entry->hDriverAllocation, Entry->GpuVirtualAddress, (ULONG)Status);
    }
    else
    {
        Entry->InitContextResourceDone = TRUE;
        DPRINT1("DxgKrnl: InitContextResource(hdrv=%p va=0x%I64x) OK\n",
                Entry->hDriverAllocation, Entry->GpuVirtualAddress);
    }

    return Status;
}

/* Inicializa los recursos creados por el miniport durante CreateContext.
 * La marca se escribe solo tras completar la operacion, para no duplicarla
 * cuando CreateAllocation revisa despues las mismas asignaciones. */
NTSTATUS
DxgkIntWvInitContextResourcesForDevice(
    _In_ HANDLE hDevice,
    _In_ HANDLE hContext)
{
    PDXGK_CONTEXT_ALLOC_ENTRY Entry = NULL;
    PLIST_ENTRY List;
    KIRQL OldIrql;
    HANDLE Allocation = NULL;
    NTSTATUS Status;

    for (;;)
    {
        KeAcquireSpinLock(&g_DxgkrnlCtxAllocLock, &OldIrql);
        for (List = g_DxgkrnlCtxAllocs.Flink;
             List != &g_DxgkrnlCtxAllocs;
             List = List->Flink)
        {
            PDXGK_CONTEXT_ALLOC_ENTRY Candidate =
                CONTAINING_RECORD(List, DXGK_CONTEXT_ALLOC_ENTRY, ListEntry);

            if (Candidate->hDevice != hDevice || Candidate->InitContextResourceDone)
                continue;
            if (hContext && Candidate->hContext && Candidate->hContext != hContext)
                continue;

            Entry = Candidate;
            Allocation = (HANDLE)(ULONG_PTR)Entry->hOsAllocation;
            break;
        }
        KeReleaseSpinLock(&g_DxgkrnlCtxAllocLock, OldIrql);

        if (!Allocation)
            return STATUS_SUCCESS;

        Status = DxgkIntWvInitContextResource(Allocation);
        if (!NT_SUCCESS(Status))
        {
            Entry->InitContextResourceDone = FALSE;
            return Status;
        }
    }
}


/*
 * Busca la asignacion de contexto por el handle que el sistema dio (el que
 * el driver recibe en DxgkCbCreateContextAllocation).
 */
PDXGK_CONTEXT_ALLOC_ENTRY
DxgkIntFindContextAllocByOsHandle(
    _In_ HANDLE OsAllocation)
{
    PLIST_ENTRY List;
    PDXGK_CONTEXT_ALLOC_ENTRY Entry = NULL;
    KIRQL OldIrql;

    if (!OsAllocation)
        return NULL;

    KeAcquireSpinLock(&g_DxgkrnlCtxAllocLock, &OldIrql);
    for (List = g_DxgkrnlCtxAllocs.Flink;
         List != &g_DxgkrnlCtxAllocs;
         List = List->Flink)
    {
        PDXGK_CONTEXT_ALLOC_ENTRY Candidate =
            CONTAINING_RECORD(List, DXGK_CONTEXT_ALLOC_ENTRY, ListEntry);
        if ((HANDLE)(ULONG_PTR)Candidate->hOsAllocation == OsAllocation)
        {
            Entry = Candidate;
            break;
        }
    }
    KeReleaseSpinLock(&g_DxgkrnlCtxAllocLock, OldIrql);

    return Entry;
}

static
NTSTATUS
NTAPI
DxgkCbCreateContextAllocation(
    _Inout_ PDXGKARGCB_CREATECONTEXTALLOCATION Args)
{
    PDXGK_CONTEXT_ALLOC_ENTRY Entry;
    D3DKMT_HANDLE OsHandle;
    KIRQL OldIrql;

    if (!Args || Args->Size == 0)
        return STATUS_INVALID_PARAMETER;

    DPRINT1("DxgKrnl: CreateContextAllocation adapter=%p device=%p context=%p drv=%p size=0x%Ix align=0x%x\n",
            Args->hAdapter, Args->hDevice, Args->hContext,
            Args->hDriverAllocation, Args->Size, Args->Alignment);
    DxgkIntEnsureCallbacksInit();

    Entry = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Entry), 'aCgK');
    if (!Entry)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(Entry, sizeof(*Entry));
    Entry->hAdapter = Args->hAdapter;
    Entry->hDevice = Args->hDevice;
    Entry->hContext = Args->hContext;
    Entry->hDriverAllocation = Args->hDriverAllocation;
    Entry->Size = Args->Size;
    Entry->Alignment = Args->Alignment;
    Entry->SupportedSegmentSet = Args->SupportedSegmentSet;

    if (Args->Size <= DXGK_CTX_ALLOC_MAX_BYTES)
    {
        SIZE_T AllocSize = (Args->Size < PAGE_SIZE) ? PAGE_SIZE : Args->Size;
        Entry->BackingBuffer = ExAllocatePoolWithTag(NonPagedPool, AllocSize, 'bCgK');
        if (!Entry->BackingBuffer)
        {
            ExFreePoolWithTag(Entry, 'aCgK');
            return STATUS_NO_MEMORY;
        }
        RtlZeroMemory(Entry->BackingBuffer, AllocSize);

        Entry->BackingMdl = IoAllocateMdl(Entry->BackingBuffer,
                                          (ULONG)AllocSize,
                                          FALSE,
                                          FALSE,
                                          NULL);
        if (!Entry->BackingMdl)
        {
            ExFreePoolWithTag(Entry->BackingBuffer, 'bCgK');
            ExFreePoolWithTag(Entry, 'aCgK');
            return STATUS_NO_MEMORY;
        }
        MmBuildMdlForNonPagedPool(Entry->BackingMdl);
    }

    OsHandle = DxgkIntCreateHandle('CAxD', Args->hDriverAllocation, (ULONG)Args->Size);
    if (!OsHandle)
    {
        if (Entry->BackingMdl)
            IoFreeMdl(Entry->BackingMdl);
        if (Entry->BackingBuffer)
            ExFreePoolWithTag(Entry->BackingBuffer, 'bCgK');
        ExFreePoolWithTag(Entry, 'aCgK');
        return STATUS_NO_MEMORY;
    }

    Entry->hOsAllocation = OsHandle;

    /*
     * La parte del contexto que va en la memoria de video.  El driver la
     * necesita con su direccion de VRAM: la escribe en el canal del motor
     * grafico, y si no lo tiene, el motor grafico carga el contexto desde la
     * direccion 0 y revienta con un fallo de PDE (GR_FAULT_DURING_CTXSW).
     */
    {
        SIZE_T VramSize = (Args->Size < PAGE_SIZE) ? PAGE_SIZE : Args->Size;

        Entry->SegmentId = WDDM_VRAM_SEGMENT;
        Entry->SegmentAddress = DxgWddmAllocVramSpace(VramSize, Args->Alignment);
        Entry->GpuVirtualAddress = WDDM_VRAM_GPU_BASE + Entry->SegmentAddress;
    }

    KeAcquireSpinLock(&g_DxgkrnlCtxAllocLock, &OldIrql);
    InsertTailList(&g_DxgkrnlCtxAllocs, &Entry->ListEntry);
    KeReleaseSpinLock(&g_DxgkrnlCtxAllocLock, OldIrql);

    Args->hAllocation = (HANDLE)(ULONG_PTR)OsHandle;

    return STATUS_SUCCESS;
}

static
NTSTATUS
NTAPI
DxgkCbDestroyContextAllocation(
    _In_ HANDLE Adapter,
    _In_ HANDLE Allocation)
{
    PLIST_ENTRY List;
    PDXGK_CONTEXT_ALLOC_ENTRY Entry = NULL;
    D3DKMT_HANDLE TargetHandle = (D3DKMT_HANDLE)(ULONG_PTR)Allocation;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(Adapter);

    if (!Allocation)
        return STATUS_INVALID_PARAMETER;

    DxgkIntEnsureCallbacksInit();

    KeAcquireSpinLock(&g_DxgkrnlCtxAllocLock, &OldIrql);
    for (List = g_DxgkrnlCtxAllocs.Flink;
         List != &g_DxgkrnlCtxAllocs;
         List = List->Flink)
    {
        PDXGK_CONTEXT_ALLOC_ENTRY Candidate =
            CONTAINING_RECORD(List, DXGK_CONTEXT_ALLOC_ENTRY, ListEntry);
        if (Candidate->hOsAllocation == TargetHandle)
        {
            RemoveEntryList(&Candidate->ListEntry);
            Entry = Candidate;
            break;
        }
    }
    KeReleaseSpinLock(&g_DxgkrnlCtxAllocLock, OldIrql);

    if (!Entry)
        return STATUS_INVALID_HANDLE;

    DxgkIntDestroyHandle(Entry->hOsAllocation);
    if (Entry->BackingMdl)
        IoFreeMdl(Entry->BackingMdl);
    if (Entry->BackingBuffer)
        ExFreePoolWithTag(Entry->BackingBuffer, 'bCgK');
    ExFreePoolWithTag(Entry, 'aCgK');

    return STATUS_SUCCESS;
}

static
VOID
NTAPI
DxgkCbSetPowerComponentActive(
    _In_ HANDLE Adapter,
    _In_ UINT ComponentIndex)
{
    UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(ComponentIndex);
    DPRINT1("DxgKrnl: CALL DxgkCbSetPowerComponentActive\n");
}

static
VOID
NTAPI
DxgkCbSetPowerComponentIdle(
    _In_ HANDLE Adapter,
    _In_ UINT ComponentIndex)
{
    UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(ComponentIndex);
    DPRINT1("DxgKrnl: CALL DxgkCbSetPowerComponentIdle\n");
}

/*
 * DxgkCbAcquirePostDisplayOwnership: el miniport pide la propiedad del
 * display para poder escribir en el hardware. Si se le deniega, su
 * Resource Manager se queda a medias y luego el driver llama a metodos de
 * un objeto que no se ha inicializado, con lo que el sistema se cae.
 *
 * En ReactOS el modo de display lo lleva el driver VGA, no dxgkrnl, asi que
 * se informa del modo por defecto que se esta usando.
 */
static
NTSTATUS
NTAPI
DxgkCbAcquirePostDisplayOwnership(
    _In_ HANDLE Adapter,
    _Out_ PDXGK_DISPLAY_INFORMATION DisplayInfo)
{
    UNREFERENCED_PARAMETER(Adapter);

    if (!DisplayInfo)
        return STATUS_INVALID_PARAMETER;

    RtlZeroMemory(DisplayInfo, sizeof(*DisplayInfo));

    DisplayInfo->Width = 640;
    DisplayInfo->Height = 480;
    DisplayInfo->Pitch = 640 * 4;
    DisplayInfo->ColorFormat = D3DDDIFMT_X8R8G8B8;
    DisplayInfo->PhysicAddress.QuadPart = 0;
    DisplayInfo->TargetId = 0;
    DisplayInfo->AcpiId = 0;

    DPRINT1("DxgKrnl: CALL DxgkCbAcquirePostDisplayOwnership: 640x480\n");

    return STATUS_SUCCESS;
}

static
NTSTATUS
NTAPI
DxgkCbPowerRuntimeControlRequest(
    _In_ HANDLE Adapter,
    _In_ LPCGUID PowerControlCode,
    _In_opt_ PVOID InBuffer,
    _In_ SIZE_T InBufferSize,
    _Out_opt_ PVOID OutBuffer,
    _In_ SIZE_T OutBufferSize,
    _Out_opt_ PSIZE_T BytesReturned)
{
    UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(PowerControlCode);
    UNREFERENCED_PARAMETER(InBuffer);
    UNREFERENCED_PARAMETER(InBufferSize);
    UNREFERENCED_PARAMETER(OutBuffer);
    UNREFERENCED_PARAMETER(OutBufferSize);
    UNREFERENCED_PARAMETER(BytesReturned);
    DPRINT1("DxgKrnl: CALL DxgkCbPowerRuntimeControlRequest\n");
    return STATUS_NOT_SUPPORTED;
}

static
VOID
NTAPI
DxgkCbSetPowerComponentLatency(
    _In_ HANDLE Adapter,
    _In_ UINT ComponentIndex,
    _In_ ULONGLONG Latency)
{
    UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(ComponentIndex);
    UNREFERENCED_PARAMETER(Latency);
    DPRINT1("DxgKrnl: CALL DxgkCbSetPowerComponentLatency\n");
}

static
VOID
NTAPI
DxgkCbSetPowerComponentResidency(
    _In_ HANDLE Adapter,
    _In_ UINT ComponentIndex,
    _In_ ULONGLONG Residency)
{
    UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(ComponentIndex);
    UNREFERENCED_PARAMETER(Residency);
    DPRINT1("DxgKrnl: CALL DxgkCbSetPowerComponentResidency\n");
}

static
VOID
NTAPI
DxgkCbCompleteFStateTransition(
    _In_ HANDLE Adapter,
    _In_ UINT ComponentIndex)
{
    UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(ComponentIndex);
    DPRINT1("DxgKrnl: CALL DxgkCbCompleteFStateTransition\n");
}

static
VOID
NTAPI
DxgkCbCompletePStateTransition(
    _In_ HANDLE Adapter,
    _In_ UINT ComponentIndex,
    _In_ UINT CompletedPState)
{
    UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(ComponentIndex);
    UNREFERENCED_PARAMETER(CompletedPState);
    DPRINT1("DxgKrnl: CALL DxgkCbCompletePStateTransition\n");
}

/*
 * DxgkIntBuildMiniportInterface: rellena la DXGKRNL_INTERFACE que se le
 * pasa al miniport en su StartDevice.
 *
 * Size es el tamano de la tabla tal y como la ve el miniport. La tabla de
 * este arbol esta compilada para una generacion de DDI concreta
 * (DXGKDDI_INTERFACE_VERSION), asi que el tamano que se anuncia es el de esa
 * tabla: el miniport solo usa los campos que su Version conoce.
 */
VOID
DxgkIntBuildMiniportInterface(
    _Out_ PDXGKRNL_INTERFACE Interface,
    _In_ HANDLE DeviceHandle,
    _In_ ULONG Version)
{
    if (!Interface)
        return;

    RtlZeroMemory(Interface, sizeof(*Interface));

    Interface->Size = sizeof(DXGKRNL_INTERFACE);
    Interface->Version = Version;
    Interface->DeviceHandle = DeviceHandle;

    Interface->DxgkCbEvalAcpiMethod = DxgkCbEvalAcpiMethod;
    Interface->DxgkCbGetDeviceInformation = DxgkCbGetDeviceInformation;
    Interface->DxgkCbIndicateChildStatus = DxgkCbIndicateChildStatus;
    Interface->DxgkCbMapMemory = DxgkCbMapMemory;
    Interface->DxgkCbQueueDpc = DxgkCbQueueDpc;
    Interface->DxgkCbQueryServices = DxgkCbQueryServices;
    Interface->DxgkCbReadDeviceSpace = DxgkCbReadDeviceSpace;
    Interface->DxgkCbSynchronizeExecution = DxgkCbSynchronizeExecution;
    Interface->DxgkCbUnmapMemory = DxgkCbUnmapMemory;
    Interface->DxgkCbWriteDeviceSpace = DxgkCbWriteDeviceSpace;
    Interface->DxgkCbIsDevicePresent = DxgkCbIsDevicePresent;
    Interface->DxgkCbGetHandleData = DxgkCbGetHandleData;
    Interface->DxgkCbGetHandleParent = DxgkCbGetHandleParent;
    Interface->DxgkCbEnumHandleChildren = DxgkCbEnumHandleChildren;
    Interface->DxgkCbNotifyInterrupt = DxgkCbNotifyInterrupt;
    Interface->DxgkCbNotifyDpc = DxgkCbNotifyDpc;
    Interface->DxgkCbQueryVidPnInterface = DxgkCbQueryVidPnInterface;
    Interface->DxgkCbQueryMonitorInterface = DxgkCbQueryMonitorInterface;
    Interface->DxgkCbGetCaptureAddress = DxgkCbGetCaptureAddress;
    Interface->DxgkCbLogEtwEvent = DxgkCbLogEtwEvent;
    Interface->DxgkCbExcludeAdapterAccess = DxgkCbExcludeAdapterAccess;

    /* Los de WIN8 y WDDM 1.3: el miniport negocia la 0x4002, asi que los
       puede llamar. Si se dejan a NULL, salta a la direccion cero. */
    Interface->DxgkCbCreateContextAllocation = DxgkCbCreateContextAllocation;
    Interface->DxgkCbDestroyContextAllocation = DxgkCbDestroyContextAllocation;
    Interface->DxgkCbSetPowerComponentActive = DxgkCbSetPowerComponentActive;
    Interface->DxgkCbSetPowerComponentIdle = DxgkCbSetPowerComponentIdle;
    Interface->DxgkCbAcquirePostDisplayOwnership = DxgkCbAcquirePostDisplayOwnership;
    Interface->DxgkCbPowerRuntimeControlRequest = DxgkCbPowerRuntimeControlRequest;
    Interface->DxgkCbSetPowerComponentLatency = DxgkCbSetPowerComponentLatency;
    Interface->DxgkCbSetPowerComponentResidency = DxgkCbSetPowerComponentResidency;
    Interface->DxgkCbCompleteFStateTransition = DxgkCbCompleteFStateTransition;
    Interface->DxgkCbCompletePStateTransition = DxgkCbCompletePStateTransition;
}

/*
 * DxgkIntPciBusSlot: el bus y el slot (dispositivo/funcion) del PCI al que
 * pertenece un PDO.
 */
static
NTSTATUS
DxgkIntPciBusSlot(
    _In_ PDEVICE_OBJECT Pdo,
    _Out_ PULONG BusNumber,
    _Out_ PULONG SlotNumber)
{
    ULONG Address = 0;
    ULONG Length = 0;

    if (!IoGetDeviceProperty(Pdo,
                             DevicePropertyBusNumber,
                             sizeof(ULONG),
                             BusNumber,
                             &Length))
    {
        return STATUS_UNSUCCESSFUL;
    }

    Length = 0;
    if (!IoGetDeviceProperty(Pdo,
                             DevicePropertyAddress,
                             sizeof(ULONG),
                             &Address,
                             &Length))
    {
        return STATUS_UNSUCCESSFUL;
    }

    /* El formato es el de PCI_SLOT_NUMBER: bus<<16 | dispositivo<<3 | funcion */
    *SlotNumber = Address & 0xFFFF;

    return STATUS_SUCCESS;
}

/*
 * La lista de recursos que se le da al miniport tiene que estar en el
 * layout de Windows, no en el de ReactOS.
 *
 * El kernel de ReactOS construye la lista con el CM_PARTIAL_RESOURCE_DESCRIPTOR
 * que tiene en xdk/cmtypes.h: empaquetado con pshpack4, el descriptor mide
 * 16 bytes y la union empieza en el offset 4, con la forma {Start, Length}.
 * En Windows (MSVC, x86) el descriptor mide 24 bytes y la union empieza en
 * el offset 8. Una lista de ReactOS leida con el layout de Windows da
 * direcciones y longitudes equivocadas: el miniport no encuentra sus BAR
 * y falla.
 *
 * Aqui se convierte la lista de ReactOS a la de Windows. Solo se usa dentro
 * de dxgkrnl: el kernel sigue usando su propio layout.
 */

/* Offsets de la lista que entrega el kernel de ReactOS, con la cuenta de
   la lista en el offset 0:
     0  ResourceList.Count
     4  Full.InterfaceType
     8  Full.BusNumber
    12  PartialList.Version
    14  PartialList.Revision
    16  PartialList.Count
    20  PartialList.PartialDescriptors
   Cada descriptor parcial mide 16 bytes. */
#define DXGK_ROS_DESC_SIZE        16
#define DXGK_ROS_FULL_OFFSET       4
#define DXGK_ROS_PARTIAL_COUNT    12
#define DXGK_ROS_PARTIAL_DESC     16
#define DXGK_ROS_DESC_UNION        4
#define DXGK_ROS_MEMORY_START      4
#define DXGK_ROS_MEMORY_LENGTH    12
#define DXGK_ROS_INT_LEVEL         4
#define DXGK_ROS_INT_VECTOR        8
#define DXGK_ROS_INT_AFFINITY     12
#define DXGK_ROS_DMA_CHANNEL       4
#define DXGK_ROS_DMA_PORT          8
#define DXGK_ROS_DMA_RESERVED     12

/*
 * Layout de Windows (x86). El wdm.h de Windows declara estas cuatro
 * estructuras dentro de pshpack4: sin el, el compilador alinea el
 * PHYSICAL_ADDRESS a 8, la union se va al offset 8, el descriptor mide 24
 * en vez de 16 y la lista del descriptor completo empieza en el 8 en vez
 * del 4. El miniport recorre la lista con el layout empaquetado: 16 bytes
 * por descriptor, la cuenta de parciales en +0x10 y el primero en +0x14.
 */
#include <pshpack4.h>
typedef struct _DXGK_WDK_PARTIAL_DESCRIPTOR {
    UCHAR Type;
    UCHAR ShareDisposition;
    USHORT Flags;
    union {
        struct {
            PHYSICAL_ADDRESS Start;
            ULONG Length;
        } Generic;
        struct {
            PHYSICAL_ADDRESS Start;
            ULONG Length;
        } Port;
        struct {
            PHYSICAL_ADDRESS Start;
            ULONG Length;
        } Memory;
        struct {
            ULONG Level;
            ULONG Vector;
            KAFFINITY Affinity;
        } Interrupt;
        struct {
            ULONG Channel;
            ULONG Port;
            ULONG Reserved1;
        } Dma;
        struct {
            ULONG Data[3];
        } DevicePrivate;
        struct {
            ULONG DataSize;
            ULONG Reserved1;
            ULONG Reserved2;
        } DeviceSpecificData;
        struct {
            ULONG Start;
            ULONG Length;
            ULONG Reserved;
        } BusNumber;
    } u;
} DXGK_WDK_PARTIAL_DESCRIPTOR, *PDXGK_WDK_PARTIAL_DESCRIPTOR;

typedef struct _DXGK_WDK_PARTIAL_LIST {
    USHORT Version;
    USHORT Revision;
    ULONG Count;
    DXGK_WDK_PARTIAL_DESCRIPTOR PartialDescriptors[1];
} DXGK_WDK_PARTIAL_LIST, *PDXGK_WDK_PARTIAL_LIST;

typedef struct _DXGK_WDK_FULL_DESCRIPTOR {
    ULONG InterfaceType;
    ULONG BusNumber;
    DXGK_WDK_PARTIAL_LIST PartialResourceList;
} DXGK_WDK_FULL_DESCRIPTOR, *PDXGK_WDK_FULL_DESCRIPTOR;

typedef struct _DXGK_WDK_RESOURCE_LIST {
    ULONG Count;
    DXGK_WDK_FULL_DESCRIPTOR List[1];
} DXGK_WDK_RESOURCE_LIST, *PDXGK_WDK_RESOURCE_LIST;
#include <poppack.h>

/* El layout que espera el miniport (comprobado contra el WDK de Windows) */
C_ASSERT(sizeof(DXGK_WDK_PARTIAL_DESCRIPTOR) == 16);
C_ASSERT(FIELD_OFFSET(DXGK_WDK_PARTIAL_DESCRIPTOR, u.Memory.Start) == 4);
C_ASSERT(FIELD_OFFSET(DXGK_WDK_PARTIAL_DESCRIPTOR, u.Memory.Length) == 12);
C_ASSERT(FIELD_OFFSET(DXGK_WDK_PARTIAL_DESCRIPTOR, u.Interrupt.Affinity) == 12);
C_ASSERT(FIELD_OFFSET(DXGK_WDK_RESOURCE_LIST, List) == 4);
C_ASSERT(FIELD_OFFSET(DXGK_WDK_RESOURCE_LIST, List[0].PartialResourceList.Count) == 0x10);
C_ASSERT(FIELD_OFFSET(DXGK_WDK_RESOURCE_LIST,
                      List[0].PartialResourceList.PartialDescriptors) == 0x14);

/* Lectura de un ULONG de un buffer que puede no estar alineado */
static
ULONG
DxgkIntReadUlong(
    _In_ PUCHAR Buffer)
{
    ULONG Value;

    RtlCopyMemory(&Value, Buffer, sizeof(Value));
    return Value;
}

/* Lectura de un USHORT de un buffer que puede no estar alineado */
static
USHORT
DxgkIntReadUshort(
    _In_ PUCHAR Buffer)
{
    USHORT Value;

    RtlCopyMemory(&Value, Buffer, sizeof(Value));
    return Value;
}

/*
 * DxgkIntResourceListSize: tamano en bytes de una lista ya convertida.
 */
static
ULONG
DxgkIntResourceListSize(
    _In_ PDXGK_WDK_RESOURCE_LIST List)
{
    ULONG Size;
    ULONG FullIndex;

    if (!List)
        return 0;

    Size = sizeof(DXGK_WDK_RESOURCE_LIST) - sizeof(DXGK_WDK_FULL_DESCRIPTOR);

    for (FullIndex = 0; FullIndex < List->Count; FullIndex++)
    {
        Size += sizeof(DXGK_WDK_FULL_DESCRIPTOR) -
                sizeof(DXGK_WDK_PARTIAL_DESCRIPTOR);
        Size += List->List[FullIndex].PartialResourceList.Count *
                sizeof(DXGK_WDK_PARTIAL_DESCRIPTOR);
    }

    return Size;
}

/*
 * DxgkIntConvertResourceList: convierte una lista de recursos de ReactOS
 * a la de Windows (16 bytes por descriptor, empaquetada a 4). Los dos
 * layouts coinciden en x86, pero la conversion campo a campo deja la lista
 * de Windows independiente de los headers del kernel.
 * Devuelve NULL si no se puede convertir.
 */
static
PDXGK_WDK_RESOURCE_LIST
DxgkIntConvertResourceList(
    _In_ PUCHAR SourceBuffer,
    _In_ ULONG SourceLength)
{
    PDXGK_WDK_RESOURCE_LIST Target;
    ULONG SourceCount;
    ULONG TotalSize;
    ULONG FullIndex;
    PUCHAR Source;

    if (!SourceBuffer || SourceLength < sizeof(ULONG))
        return NULL;

    SourceCount = DxgkIntReadUlong(SourceBuffer);
    if (!SourceCount)
        return NULL;

    /* El tamano de la lista destino: en Windows la cuenta de la lista
       ocupa 4 bytes, sin relleno, y cada descriptor completo son 16 bytes
       de cabecera mas 16 por descriptor parcial. */
    TotalSize = sizeof(DXGK_WDK_RESOURCE_LIST) - sizeof(DXGK_WDK_FULL_DESCRIPTOR);

    /* Recorrido real: se advancede descriptor en descriptor. */
    {
        PUCHAR Cursor = SourceBuffer + DXGK_ROS_FULL_OFFSET;

        for (FullIndex = 0; FullIndex < SourceCount; FullIndex++)
        {
            ULONG PartialCount;
            ULONG Needed;
            ULONG Remaining;

            Remaining = SourceLength - (ULONG)(Cursor - SourceBuffer);
            if (Remaining < DXGK_ROS_PARTIAL_DESC)
                return NULL;

            PartialCount = DxgkIntReadUlong(Cursor + DXGK_ROS_PARTIAL_COUNT);
            Needed = DXGK_ROS_PARTIAL_DESC + PartialCount * DXGK_ROS_DESC_SIZE;
            DPRINT1("DxgKrnl: lista: descriptor %lu en %lu, %lu parciales, quedan %lu\n",
                    FullIndex, (ULONG)(Cursor - SourceBuffer), PartialCount, Remaining);
            if (Remaining < Needed)
                return NULL;

            TotalSize += sizeof(DXGK_WDK_FULL_DESCRIPTOR) -
                         sizeof(DXGK_WDK_PARTIAL_DESCRIPTOR);
            TotalSize += PartialCount * sizeof(DXGK_WDK_PARTIAL_DESCRIPTOR);

            Cursor += Needed;
        }
    }

    Target = ExAllocatePool(NonPagedPool, TotalSize);
    if (!Target)
        return NULL;

    RtlZeroMemory(Target, TotalSize);
    Target->Count = SourceCount;

    Source = SourceBuffer + DXGK_ROS_FULL_OFFSET;

    for (FullIndex = 0; FullIndex < SourceCount; FullIndex++)
    {
        PDXGK_WDK_FULL_DESCRIPTOR TargetFull = &Target->List[FullIndex];
        ULONG PartialCount;
        ULONG PartialIndex;
        PUCHAR SourceDescriptors;

        TargetFull->InterfaceType = DxgkIntReadUlong(Source);
        TargetFull->BusNumber = DxgkIntReadUlong(Source + 4);
        TargetFull->PartialResourceList.Version = DxgkIntReadUshort(Source + 8);
        TargetFull->PartialResourceList.Revision = DxgkIntReadUshort(Source + 10);
        PartialCount = DxgkIntReadUlong(Source + DXGK_ROS_PARTIAL_COUNT);
        TargetFull->PartialResourceList.Count = PartialCount;

        SourceDescriptors = Source + DXGK_ROS_PARTIAL_DESC;

        for (PartialIndex = 0; PartialIndex < PartialCount; PartialIndex++)
        {
            PUCHAR SourcePartial = SourceDescriptors + PartialIndex * DXGK_ROS_DESC_SIZE;
            PDXGK_WDK_PARTIAL_DESCRIPTOR TargetPartial =
                &TargetFull->PartialResourceList.PartialDescriptors[PartialIndex];
            UCHAR Type = SourcePartial[0];

            TargetPartial->Type = Type;
            TargetPartial->ShareDisposition = SourcePartial[1];
            TargetPartial->Flags = DxgkIntReadUshort(SourcePartial + 2);

            switch (Type)
            {
                case CmResourceTypeMemory:
                case CmResourceTypePort:
                    TargetPartial->u.Memory.Start.QuadPart = 0;
                    RtlCopyMemory(&TargetPartial->u.Memory.Start,
                                  SourcePartial + DXGK_ROS_MEMORY_START,
                                  sizeof(PHYSICAL_ADDRESS));
                    TargetPartial->u.Memory.Length =
                        DxgkIntReadUlong(SourcePartial + DXGK_ROS_MEMORY_LENGTH);
                    break;

                case CmResourceTypeInterrupt:
                    TargetPartial->u.Interrupt.Level =
                        DxgkIntReadUlong(SourcePartial + DXGK_ROS_INT_LEVEL);
                    TargetPartial->u.Interrupt.Vector =
                        DxgkIntReadUlong(SourcePartial + DXGK_ROS_INT_VECTOR);
                    TargetPartial->u.Interrupt.Affinity = 0;
                    RtlCopyMemory(&TargetPartial->u.Interrupt.Affinity,
                                  SourcePartial + DXGK_ROS_INT_AFFINITY,
                                  sizeof(KAFFINITY));
                    break;

                case CmResourceTypeDma:
                    TargetPartial->u.Dma.Channel =
                        DxgkIntReadUlong(SourcePartial + DXGK_ROS_DMA_CHANNEL);
                    TargetPartial->u.Dma.Port =
                        DxgkIntReadUlong(SourcePartial + DXGK_ROS_DMA_PORT);
                    TargetPartial->u.Dma.Reserved1 =
                        DxgkIntReadUlong(SourcePartial + DXGK_ROS_DMA_RESERVED);
                    break;

                case CmResourceTypeDeviceSpecific:
                    TargetPartial->u.DeviceSpecificData.DataSize =
                        DxgkIntReadUlong(SourcePartial + DXGK_ROS_MEMORY_LENGTH);
                    break;

                default:
                    break;
            }
        }

        Source += DXGK_ROS_PARTIAL_DESC + PartialCount * DXGK_ROS_DESC_SIZE;
    }

    return Target;
}

/*
 * DxgkCbGetDeviceInformation: el miniport la llama en su StartDevice para
 * saber que adaptador es, cual es su PDO, donde esta su clave de registro y
 * que recursos tiene. Sin esto el miniport no puede mapear sus BAR ni
 * encontrar su hardware.
 */
/*
 * DxgkIntQueryDriverKeyPath: la ruta de registro del driver de un
 * dispositivo, tal y como la tiene el PnP (la clave del servicio). Es la
 * ruta que el miniport necesita para encontrar su configuracion.
 */
static
VOID
DxgkIntQueryDriverKeyPath(
    _In_ PDEVICE_OBJECT Pdo,
    _Out_ PUNICODE_STRING Path)
{
    WCHAR Buffer[512];
    UNICODE_STRING KeyPath;
    ULONG Length = 0;
    NTSTATUS Status;

    if (!Path)
        return;

    RtlInitUnicodeString(&KeyPath, Buffer);

    Status = IoGetDeviceProperty(Pdo,
                                 DevicePropertyDriverKeyName,
                                 0,
                                 Buffer,
                                 &Length);
    if (!NT_SUCCESS(Status) || Length == 0 ||
        Length > sizeof(Buffer) / sizeof(WCHAR))
    {
        /* Sin ruta del PnP se usa la que nos dio el miniport. */
        *Path = g_MiniportRegistryPath;
        return;
    }

    /* Length viene en bytes, sin el terminador. */
    KeyPath.Length = (USHORT)(Length - sizeof(WCHAR));
    KeyPath.MaximumLength = (USHORT)sizeof(Buffer);
    *Path = KeyPath;
}

NTSTATUS
NTAPI
DxgkCbGetDeviceInformation(
    _In_ HANDLE DeviceHandle,
    _Out_ PDXGK_DEVICE_INFO DeviceInfo)
{
    {
        /* Direccion de este callback y del llamante: sirve para poner un
           breakpoint en el kdb (la base del driver se lee del log). */
        PVOID Frames[4];
        USHORT Captured;

        Captured = RtlCaptureStackBackTrace(0, RTL_NUMBER_OF(Frames), Frames, NULL);
        DPRINT1("DxgKrnl: GetDeviceInformation en %p, llamante %p\n",
                (PVOID)(ULONG_PTR)DxgkCbGetDeviceInformation,
                Captured > 1 ? Frames[1] : NULL);
    }
    DPRINT1("DxgKrnl: CALL DxgkCbGetDeviceInformation\n");
    /*
     * El DeviceHandle que recibe el miniport es su FDO. En el camino RDDM
     * ese FDO lo creo dxgkrnl, asi que el PDO se saca de su extension; en
     * el camino WDDM clasico el FDO es del miniport y su extension no es
     * nuestra, asi que el PDO se tiene guardado aparte.
     */
    PDEVICE_OBJECT Pdo;

    if (!DeviceInfo || !DeviceHandle)
        return STATUS_INVALID_PARAMETER;

    /* Diagnostico: que objeto es el que nos pasa el miniport y si es el
       suyo (el FDO que creo en su AddDevice) o el nuestro. */
    {
        PDEVICE_OBJECT Dev = (PDEVICE_OBJECT)DeviceHandle;

        DPRINT1("DxgKrnl: GetDeviceInformation: handle=%p (tipo %x, flags %x) pdo=%p\n",
                DeviceHandle,
                Dev ? (ULONG)Dev->Type : 0,
                Dev ? (ULONG)Dev->Flags : 0,
                g_MiniportPdo);
    }

    if (g_MiniportPdo)
    {
        Pdo = g_MiniportPdo;
    }
    else
    {
        PDXGKRNL_FDO_EXTENSION Ext =
            (PDXGKRNL_FDO_EXTENSION)((PDEVICE_OBJECT)DeviceHandle)->DeviceExtension;

        Pdo = Ext ? Ext->PhysicalDeviceObject : NULL;
    }

    if (!Pdo)
        return STATUS_INVALID_PARAMETER;

    DPRINT1("DxgKrnl: GetDeviceInformation: handle=%p (nuestro DeviceInfo: %u bytes)\n",
            DeviceHandle, (ULONG)sizeof(DXGK_DEVICE_INFO));

    RtlZeroMemory(DeviceInfo, sizeof(*DeviceInfo));

    DeviceInfo->MiniportDeviceContext = g_MiniportDeviceContext;
    DeviceInfo->PhysicalDeviceObject = Pdo;
    DeviceInfo->DockingState = DockStateUnknown;

    /*
     * La ruta del registro del miniport. La que nos da el miniport en su
     * DxgkInitialize viene recortada (el driver de NVIDIA la recorta y no
     * termina en NUL, asi que leerla da basura), asi que se le pide al PnP
     * la clave real del driver, que es la del servicio del miniport.
     */
    DxgkIntQueryDriverKeyPath(Pdo, &DeviceInfo->DeviceRegistryPath);

    /*
     * Tamano de la memoria del sistema y direccion fisica mas alta: el
     * miniport los usa para calcular los limites de su memoria y para
     * decidir donde puede mapear sus buffers. Dejarlos a cero hace que
     * cualquier calculo con ellos produzca direcciones invalidas.
     */
    {
        PPHYSICAL_MEMORY_RANGE Ranges = MmGetPhysicalMemoryRanges();

        if (Ranges)
        {
            PHYSICAL_ADDRESS HighestAddress;
            ULONGLONG TotalBytes = 0;
            ULONG Index;

            HighestAddress.QuadPart = 0;
            for (Index = 0; Ranges[Index].BaseAddress.QuadPart != 0; Index++)
            {
                TotalBytes += (ULONGLONG)Ranges[Index].NumberOfBytes.QuadPart;
                if (Ranges[Index].BaseAddress.QuadPart +
                    Ranges[Index].NumberOfBytes.QuadPart > HighestAddress.QuadPart)
                {
                    HighestAddress.QuadPart = Ranges[Index].BaseAddress.QuadPart +
                                              Ranges[Index].NumberOfBytes.QuadPart;
                }
            }

            DeviceInfo->SystemMemorySize.QuadPart = (LONGLONG)TotalBytes;
            DeviceInfo->HighestPhysicalAddress = HighestAddress;
        }
    }

    /*
     * Los recursos traducidos del dispositivo (sus BAR, su IRQ, sus
     * puertos): el miniport los necesita para saber donde esta su hardware.
     * Los pide el PnP con DevicePropertyAllocatedResources.
     */
    if (!g_MiniportResourceList)
    {
        ULONG Length = 0;
        NTSTATUS Status;

        Status = IoGetDeviceProperty(Pdo,
                                     DevicePropertyAllocatedResources,
                                     0,
                                     NULL,
                                     &Length);
        DPRINT1("DxgKrnl: query de recursos: estado 0x%lx longitud %lu\n",
                (ULONG)Status, Length);

        /*
         * La consulta de tamano se responde con STATUS_BUFFER_TOO_SMALL (o
         * con STATUS_BUFFER_OVERFLOW), no con STATUS_SUCCESS: lo que se
         * pide es saber cuanto ocupa la lista. Si se exige el exito, la
         * lista no llega a leerse y el miniport se queda sin recursos.
         */
        if ((Status == STATUS_BUFFER_TOO_SMALL) || (Status == STATUS_BUFFER_OVERFLOW))
        {
            Status = STATUS_SUCCESS;
        }

        if (NT_SUCCESS(Status) && Length)
        {
            PCM_RESOURCE_LIST Resources = ExAllocatePool(NonPagedPool, Length);

            if (Resources)
            {
                Status = IoGetDeviceProperty(Pdo,
                                             DevicePropertyAllocatedResources,
                                             Length,
                                             Resources,
                                             &Length);
                DPRINT1("DxgKrnl: lectura de recursos: estado 0x%lx longitud %lu\n",
                        (ULONG)Status, Length);
                if (NT_SUCCESS(Status))
                {
                    /*
                     * La lista se convierte aqui y no despues. El miniport
                     * la copia a su propia memoria en cuanto se la damos y
                     * usa la copia, recorriendola con los offsets de
                     * Windows (16 bytes por descriptor, empaquetada a 4).
                     */
                    PDXGK_WDK_RESOURCE_LIST Converted =
                        DxgkIntConvertResourceList((PUCHAR)Resources, Length);

                    if (Converted)
                    {
                        g_MiniportResourceList = (PCM_RESOURCE_LIST)Converted;
                        g_MiniportResourceListLength =
                            DxgkIntResourceListSize(Converted);
                        DPRINT1("DxgKrnl: recursos del dispositivo: %lu bytes, convertidos a %lu\n",
                                Length, g_MiniportResourceListLength);
                    }
                    else
                    {
                        g_MiniportResourceList = Resources;
                        g_MiniportResourceListLength = Length;
                    }
                }
                else
                {
                    ExFreePool(Resources);
                }
            }
        }
    }

    /* La lista ya esta en el formato de Windows: se le entrega tal cual. */
    DeviceInfo->TranslatedResourceList = g_MiniportResourceList;

    if (g_MiniportResourceList)
    {
        PDXGK_WDK_RESOURCE_LIST Converted =
            (PDXGK_WDK_RESOURCE_LIST)g_MiniportResourceList;
        ULONG Idx;

        DPRINT1("DxgKrnl: lista entregada: %lu descriptores\n",
                (ULONG)Converted->Count);
        for (Idx = 0; Idx < Converted->List[0].PartialResourceList.Count; Idx++)
        {
            PDXGK_WDK_PARTIAL_DESCRIPTOR Desc =
                &Converted->List[0].PartialResourceList.PartialDescriptors[Idx];

            if (Desc->Type == CmResourceTypeMemory || Desc->Type == CmResourceTypePort)
            {
                DPRINT1("DxgKrnl:   recurso %lu: tipo %u inicio %lu longitud %lu\n",
                        Idx, (ULONG)Desc->Type,
                        (ULONG)Desc->u.Memory.Start.QuadPart,
                        (ULONG)Desc->u.Memory.Length);
            }
            else
            {
                DPRINT1("DxgKrnl:   recurso %lu: tipo %u\n",
                        Idx, (ULONG)Desc->Type);
            }
        }
    }

    DPRINT1("DxgKrnl: DxgkCbGetDeviceInformation: PDO=%p ctx=%p lista=%p\n",
            Pdo, g_MiniportDeviceContext, DeviceInfo->TranslatedResourceList);

    return STATUS_SUCCESS;
}

/*
 * DxgkCbReadDeviceSpace: el miniport lee aqui el espacio de configuracion
 * del PCI (vendor/device id, BARs, linea de interrupcion). Se pide al
 * driver de bus con IRP_MN_READ_CONFIG, que es el camino que usa el resto
 * de ReactOS.
 */
NTSTATUS
NTAPI
DxgkCbReadDeviceSpace(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG DataType,
    _Out_writes_bytes_to_(Length, *BytesRead) PVOID Buffer,
    _In_ ULONG Offset,
    _In_ ULONG Length,
    _Out_ PULONG BytesRead)
{
    DPRINT1("DxgKrnl: CALL DxgkCbReadDeviceSpace\n");
    PDEVICE_OBJECT Pdo = (PDEVICE_OBJECT)DeviceHandle;
    ULONG BusNumber = 0;
    ULONG SlotNumber = 0;
    ULONG Size = 0;
    NTSTATUS Status;

    if (BytesRead)
        *BytesRead = 0;

    if (!Pdo || !Buffer || !Length)
        return STATUS_INVALID_PARAMETER;

    if (DataType != DXGK_WHICHSPACE_CONFIG)
    {
        DPRINT1("DxgKrnl: DxgkCbReadDeviceSpace: tipo 0x%lx no soportado\n", DataType);
        return STATUS_NOT_SUPPORTED;
    }

    /*
     * La lectura va por el HAL (HalGetBusDataByOffset), que es lo mismo
     * que hace el propio driver de NVIDIA: el IRP_MN_READ_CONFIG del bus
     * de ReactOS responde de forma sincrona pero su completado encola un
     * APC sobre el IRP, y liberarlo antes de que corra ese APC rompe el
     * IRP (ASSERT Irp->Type == IO_TYPE_IRP).
     */
    Status = DxgkIntPciBusSlot(Pdo, &BusNumber, &SlotNumber);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: DxgkCbReadDeviceSpace: no se puede saber el bus/slot\n");
        return Status;
    }

    Size = HalGetBusDataByOffset(PCIConfiguration,
                                 BusNumber,
                                 SlotNumber,
                                 Buffer,
                                 Offset,
                                 Length);

    if (BytesRead)
        *BytesRead = Size;

    Status = (Size == Length) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;

    DPRINT1("DxgKrnl: DxgkCbReadDeviceSpace: offset=0x%lx len=%lu -> 0x%lx (%lu bytes)\n",
            Offset, Length, Status, BytesRead ? *BytesRead : 0);

    return Status;
}

/*
 * DxgkCbWriteDeviceSpace: el miniport escribe en el espacio de
 * configuracion del PCI (por ejemplo para programar los BARs).
 */
NTSTATUS
NTAPI
DxgkCbWriteDeviceSpace(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG DataType,
    _In_reads_bytes_(Length) PVOID Buffer,
    _In_ ULONG Offset,
    _In_ ULONG Length,
    _Out_ PULONG BytesWritten)
{
    DPRINT1("DxgKrnl: CALL DxgkCbWriteDeviceSpace\n");
    PDEVICE_OBJECT Pdo = (PDEVICE_OBJECT)DeviceHandle;
    ULONG BusNumber = 0;
    ULONG SlotNumber = 0;
    ULONG Size = 0;
    NTSTATUS Status;

    if (BytesWritten)
        *BytesWritten = 0;

    if (!Pdo || !Buffer || !Length)
        return STATUS_INVALID_PARAMETER;

    if (DataType != DXGK_WHICHSPACE_CONFIG)
        return STATUS_NOT_SUPPORTED;

    Status = DxgkIntPciBusSlot(Pdo, &BusNumber, &SlotNumber);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: DxgkCbWriteDeviceSpace: no se puede saber el bus/slot\n");
        return Status;
    }

    Size = HalSetBusDataByOffset(PCIConfiguration,
                                 BusNumber,
                                 SlotNumber,
                                 Buffer,
                                 Offset,
                                 Length);

    if (BytesWritten)
        *BytesWritten = Size;

    return (Size == Length) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

/*
 * DxgkCbMapMemory: el miniport mapea aqui sus BAR (la memoria de video).
 * Solo se admite el mapeo en modo kernel: el mapeo a modo usuario de un
 * miniport WDDM exigiria el camino de paginacion de dxgkrnl, que todavia
 * no existe.
 */
NTSTATUS
NTAPI
DxgkCbMapMemory(
    _In_ HANDLE DeviceHandle,
    _In_ PHYSICAL_ADDRESS TranslatedAddress,
    _In_ ULONG Length,
    _In_ BOOLEAN InIoSpace,
    _In_ BOOLEAN MapToUserMode,
    _In_ MEMORY_CACHING_TYPE CacheType,
    _Outptr_ PVOID *VirtualAddress)
{
    PDXGK_MAPPED_MEMORY_ENTRY Entry;
    PVOID Va = NULL;
    PVOID MappedBase = NULL;
    SIZE_T MappedLength = Length;
    PEPROCESS Process = NULL;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(DeviceHandle);
    UNREFERENCED_PARAMETER(InIoSpace);

    if (!VirtualAddress)
        return STATUS_INVALID_PARAMETER;

    *VirtualAddress = NULL;

    if (!Length)
        return STATUS_INVALID_PARAMETER;

    DxgkIntEnsureCallbacksInit();

    if (MapToUserMode)
    {
        OBJECT_ATTRIBUTES ObjAttrs;
        UNICODE_STRING PhysMemName = RTL_CONSTANT_STRING(L"\\Device\\PhysicalMemory");
        HANDLE hSection = NULL;
        LARGE_INTEGER SectionOffset;
        ULONG OffsetInPage = TranslatedAddress.LowPart & (PAGE_SIZE - 1);
        SIZE_T ViewSize = (SIZE_T)(((ULONGLONG)Length + OffsetInPage + PAGE_SIZE - 1) & ~(ULONGLONG)(PAGE_SIZE - 1));
        ULONG Protect;
        NTSTATUS Status;

        SectionOffset.QuadPart = TranslatedAddress.QuadPart & ~((LONGLONG)(PAGE_SIZE - 1));

        switch (CacheType)
        {
            case MmNonCached:
                Protect = PAGE_READWRITE | PAGE_NOCACHE;
                break;
            case MmWriteCombined:
                Protect = PAGE_READWRITE | PAGE_WRITECOMBINE;
                break;
            default:
                Protect = PAGE_READWRITE;
                break;
        }

        InitializeObjectAttributes(&ObjAttrs,
                                   &PhysMemName,
                                   OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                                   NULL,
                                   NULL);

        Status = ZwOpenSection(&hSection, SECTION_ALL_ACCESS, &ObjAttrs);
        if (!NT_SUCCESS(Status))
            return Status;

        Status = ZwMapViewOfSection(hSection,
                                    NtCurrentProcess(),
                                    &MappedBase,
                                    0,
                                    ViewSize,
                                    &SectionOffset,
                                    &ViewSize,
                                    ViewUnmap,
                                    0,
                                    Protect);
        if (!NT_SUCCESS(Status) && CacheType == MmWriteCombined)
        {
            MappedBase = NULL;
            ViewSize = (SIZE_T)(((ULONGLONG)Length + OffsetInPage + PAGE_SIZE - 1) & ~(ULONGLONG)(PAGE_SIZE - 1));
            Status = ZwMapViewOfSection(hSection,
                                        NtCurrentProcess(),
                                        &MappedBase,
                                        0,
                                        ViewSize,
                                        &SectionOffset,
                                        &ViewSize,
                                        ViewUnmap,
                                        0,
                                        PAGE_READWRITE | PAGE_NOCACHE);
        }

        ZwClose(hSection);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: DxgkCbMapMemory(user phys=0x%I64x len=0x%lx cache=%u) FALLO 0x%lx\n",
                    TranslatedAddress.QuadPart, Length, (ULONG)CacheType, (ULONG)Status);
            return Status;
        }

        Va = (PUCHAR)MappedBase + OffsetInPage;
        MappedLength = ViewSize;
        Process = PsGetCurrentProcess();
        ObReferenceObject(Process);
    }
    else
    {
        Va = MmMapIoSpace(TranslatedAddress, Length, CacheType);
        if (!Va)
        {
            DPRINT1("DxgKrnl: DxgkCbMapMemory(kern phys=0x%I64x len=0x%lx cache=%u) FALLO MmMapIoSpace\n",
                    TranslatedAddress.QuadPart, Length, (ULONG)CacheType);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        MappedBase = Va;
    }

    Entry = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Entry), 'mMgK');
    if (!Entry)
    {
        if (MapToUserMode)
        {
            ZwUnmapViewOfSection(NtCurrentProcess(), MappedBase);
            ObDereferenceObject(Process);
        }
        else
        {
            MmUnmapIoSpace(Va, Length);
        }
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Entry->VirtualAddress = Va;
    Entry->MappedBase = MappedBase;
    Entry->Length = MappedLength;
    Entry->Process = Process;
    Entry->IsUserMode = MapToUserMode;

    KeAcquireSpinLock(&g_DxgkrnlMapLock, &OldIrql);
    InsertTailList(&g_DxgkrnlMappings, &Entry->ListEntry);
    KeReleaseSpinLock(&g_DxgkrnlMapLock, OldIrql);

    *VirtualAddress = Va;
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
DxgkCbUnmapMemory(
    _In_ HANDLE DeviceHandle,
    _In_ PVOID VirtualAddress)
{
    PLIST_ENTRY List;
    PDXGK_MAPPED_MEMORY_ENTRY Entry = NULL;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(DeviceHandle);

    if (!VirtualAddress)
        return STATUS_INVALID_PARAMETER;

    DxgkIntEnsureCallbacksInit();

    KeAcquireSpinLock(&g_DxgkrnlMapLock, &OldIrql);
    for (List = g_DxgkrnlMappings.Flink;
         List != &g_DxgkrnlMappings;
         List = List->Flink)
    {
        PDXGK_MAPPED_MEMORY_ENTRY Candidate =
            CONTAINING_RECORD(List, DXGK_MAPPED_MEMORY_ENTRY, ListEntry);
        if (Candidate->VirtualAddress == VirtualAddress)
        {
            RemoveEntryList(&Candidate->ListEntry);
            Entry = Candidate;
            break;
        }
    }
    KeReleaseSpinLock(&g_DxgkrnlMapLock, OldIrql);

    if (!Entry)
        return STATUS_INVALID_PARAMETER;

    if (Entry->IsUserMode)
    {
        if (Entry->Process == PsGetCurrentProcess())
        {
            ZwUnmapViewOfSection(NtCurrentProcess(), Entry->MappedBase);
        }
        else
        {
            KAPC_STATE ApcState;
            KeStackAttachProcess((PKPROCESS)Entry->Process, &ApcState);
            ZwUnmapViewOfSection(NtCurrentProcess(), Entry->MappedBase);
            KeUnstackDetachProcess(&ApcState);
        }
        ObDereferenceObject(Entry->Process);
    }
    else
    {
        MmUnmapIoSpace(Entry->VirtualAddress, Entry->Length);
    }

    ExFreePoolWithTag(Entry, 'mMgK');
    return STATUS_SUCCESS;
}

/*
 * Funciones de la tabla de servicios de display (DxgkCbQueryServices).
 *
 * ReactOS no implementa todavia los servicios de AGP, de informe de depuracion
 * ni de operacion temporizada, pero los punteros tienen que ser validos: un
 * miniport que los deja a NULL (o que encuentra texto en el buffer, como
 * pasaba con el de NVIDIA) los acaba llamando y se cae. Con estas, el miniport
 * recibe un error limpio y puede seguir por su camino.
 */

static
VOID
NTAPI
DxgkIntInterfaceReference(
    _In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static
VOID
NTAPI
DxgkIntInterfaceDereference(
    _In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static
NTSTATUS
APIENTRY
DxgkIntAgpAllocatePool(
    _In_ HANDLE Context,
    _In_ ULONG AllocationSize,
    _In_ MEMORY_CACHING_TYPE CacheType,
    _Out_ PPHYSICAL_ADDRESS PhysicalAddress,
    _Out_ PVOID *VirtualAddress)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(AllocationSize);
    UNREFERENCED_PARAMETER(CacheType);

    if (PhysicalAddress)
        PhysicalAddress->QuadPart = 0;
    if (VirtualAddress)
        *VirtualAddress = NULL;

    return STATUS_NOT_SUPPORTED;
}

static
NTSTATUS
APIENTRY
DxgkIntAgpFreePool(
    _In_ HANDLE Context,
    _In_ PVOID VirtualAddress)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(VirtualAddress);

    return STATUS_NOT_SUPPORTED;
}

static
NTSTATUS
APIENTRY
DxgkIntAgpSetCommand(
    _In_ HANDLE Context,
    _In_ ULONG Command)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Command);

    return STATUS_NOT_SUPPORTED;
}

/*
 * Las funciones de las interfaces de servicio (DebugReport, TimedOperation)
 * son stdcall: el miniport esta compilado con MSVC /Gz, donde un puntero a
 * funcion sin convencion explicita es stdcall, y espera que la funcion
 * limpie sus argumentos. dispmprt.h declara los punteros sin convencion
 * (cdecl para GCC), asi que aqui se marcan NTAPI y se asignan con un cast.
 * Con cdecl la pila del miniport queda desplazada al volver y restaura sus
 * registros con los argumentos que el no limpio.
 */
static
DXGK_DEBUG_REPORT_HANDLE
NTAPI
DxgkIntDbgReportCreate(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG Code,
    _In_ ULONG_PTR Arg1,
    _In_ ULONG_PTR Arg2,
    _In_ ULONG_PTR Arg3,
    _In_ ULONG_PTR Arg4)
{
    UNREFERENCED_PARAMETER(DeviceHandle);
    UNREFERENCED_PARAMETER(Code);
    UNREFERENCED_PARAMETER(Arg1);
    UNREFERENCED_PARAMETER(Arg2);
    UNREFERENCED_PARAMETER(Arg3);
    UNREFERENCED_PARAMETER(Arg4);

    return NULL;
}

static
BOOLEAN
NTAPI
DxgkIntDbgReportSecondaryData(
    _Inout_ DXGK_DEBUG_REPORT_HANDLE Report,
    _In_reads_bytes_(DataSize) PVOID Data,
    _In_ ULONG DataSize)
{
    UNREFERENCED_PARAMETER(Report);
    UNREFERENCED_PARAMETER(Data);
    UNREFERENCED_PARAMETER(DataSize);

    return FALSE;
}

static
VOID
NTAPI
DxgkIntDbgReportComplete(
    _Inout_ DXGK_DEBUG_REPORT_HANDLE Report)
{
    UNREFERENCED_PARAMETER(Report);
}

/*
 * Operaciones temporizadas. El miniport las usa para limitar el tiempo que
 * espera a la GPU: Start guarda el instante de partida y el plazo, y Delay
 * y WaitForSingleObject esperan sin pasarse de ese plazo.
 *
 * El contrato de DXGK_TIMED_OPERATION no es opaco: nvlddmkm lleva su propia
 * copia de estas funciones (seccion _WSVC, RVA 0x4DE49E y 0x4DE638), la usa
 * a IRQL alto y lee los campos que rellena la nuestra. Los campos son:
 *
 *   - Size: lo pone el llamante (0x20) y Start lo exige.
 *   - OwnerTag: la direccion de retorno del que llamo a Start.
 *   - Timeout: el plazo en TICKS del reloj (valor absoluto del intervalo
 *     en 100 ns, con tope de 5 segundos, dividido por el incremento).
 *   - StartTick: KeTickCount al empezar.
 *
 * Lo que queda es Timeout - (KeTickCount - StartTick) ticks. Si aqui se
 * guardan otras unidades, la cuenta del miniport no vence nunca y sus
 * bucles de sondeo se quedan esperando al hardware para siempre.
 *
 * Los intervalos de Delay y WaitForSingleObject van en 100 ns y se aceptan
 * con cualquiera de los dos signos; al kernel se le piden en relativo.
 *
 * Solo se traza cuando vence un plazo: el miniport llama a estas funciones
 * en bucles de sondeo.
 */
#define DXGK_TIMED_OPERATION_TIMEOUT_MAX_100NS \
    ((LONGLONG)DXGK_TIMED_OPERATION_TIMEOUT_MAX_SECONDS * 10000000LL)

static
LONGLONG
DxgkIntAbsInterval(
    _In_ LONGLONG Interval)
{
    return (Interval < 0) ? -Interval : Interval;
}

/* Lo que le queda de plazo a la operacion, en 100 ns (0 si se agoto) */
static
LONGLONG
DxgkIntTimedOperationRemaining(
    _In_ const DXGK_TIMED_OPERATION *Op)
{
    LARGE_INTEGER Now;
    LONGLONG Remaining;

    KeQueryTickCount(&Now);
    Remaining = Op->Timeout.QuadPart - (Now.QuadPart - Op->StartTick.QuadPart);

    return (Remaining <= 0) ? 0 : (Remaining * KeQueryTimeIncrement());
}

/*
 * Marca el plazo como vencido y deja en el log quien estaba esperando: el
 * OwnerTag no sirve para eso (es siempre el envoltorio del miniport), asi
 * que se vuelcan las direcciones de retorno. Solo las primeras veces, para
 * no inundar el puerto serie si el miniport reintenta.
 */
static
VOID
DxgkIntTimedOperationExpired(
    _Inout_ DXGK_TIMED_OPERATION *Op)
{
    static LONG Reported = 0;

    if (!Op->TimeoutTriggered && InterlockedIncrement(&Reported) <= 16)
    {
        PVOID Frames[6] = { NULL };

        RtlCaptureStackBackTrace(2, RTL_NUMBER_OF(Frames), Frames, NULL);
        DPRINT1("DxgKrnl: TimedOperation vencida (plazo %lu ticks), esperaba: %p %p %p %p %p %p\n",
                (ULONG)Op->Timeout.QuadPart,
                Frames[0], Frames[1], Frames[2], Frames[3], Frames[4], Frames[5]);
    }

    Op->TimeoutTriggered = TRUE;
}

/*
 * DxgkIntTimedOperationStart: prepara una operacion temporizada. Devolver
 * un error aqui hace que el miniport aborte su inicializacion.
 */
static
NTSTATUS
NTAPI
DxgkIntTimedOperationStart(
    _Out_ DXGK_TIMED_OPERATION *Op,
    _In_ const LARGE_INTEGER *Timeout,
    _In_ BOOLEAN OsHandled)
{
    LONGLONG Interval;

    if (!Op || Op->Size != sizeof(*Op) || !Timeout)
        return STATUS_INVALID_PARAMETER;

    Op->OwnerTag = (ULONG_PTR)_ReturnAddress();
    Op->OsHandled = OsHandled;
    Op->TimeoutTriggered = FALSE;

    Interval = DxgkIntAbsInterval(Timeout->QuadPart);
    if (Interval > DXGK_TIMED_OPERATION_TIMEOUT_MAX_100NS)
        Interval = DXGK_TIMED_OPERATION_TIMEOUT_MAX_100NS;

    Op->Timeout.QuadPart = Interval / KeQueryTimeIncrement();
    KeQueryTickCount(&Op->StartTick);

    return STATUS_SUCCESS;
}

/*
 * DxgkIntTimedOperationDelay: duerme el intervalo indicado sin pasarse del
 * plazo de la operacion. Si el plazo ya se agoto marca TimeoutTriggered y
 * devuelve STATUS_TIMEOUT.
 */
static
NTSTATUS
NTAPI
DxgkIntTimedOperationDelay(
    _Inout_ DXGK_TIMED_OPERATION *Op,
    _In_ KPROCESSOR_MODE WaitMode,
    _In_ BOOLEAN Alertable,
    _In_opt_ const LARGE_INTEGER *Interval)
{
    LARGE_INTEGER Delay;
    LONGLONG Remaining;
    LONGLONG Wanted;

    if (!Op)
        return STATUS_INVALID_PARAMETER;

    Remaining = DxgkIntTimedOperationRemaining(Op);
    if (Remaining == 0)
    {
        DxgkIntTimedOperationExpired(Op);
        return STATUS_TIMEOUT;
    }

    Wanted = Interval ? DxgkIntAbsInterval(Interval->QuadPart) : 0;
    if (Wanted == 0)
        return STATUS_SUCCESS;
    if (Wanted > Remaining)
        Wanted = Remaining;

    Delay.QuadPart = -Wanted;

    return KeDelayExecutionThread(WaitMode, Alertable, &Delay);
}

/*
 * DxgkIntTimedOperationWaitForSingleObject: espera a que se senalice el
 * objeto, sin pasar del timeout que se indica ni del plazo de la operacion
 * (manda el mas corto). Si lo que vence es el plazo de la operacion se
 * marca TimeoutTriggered.
 */
static
NTSTATUS
NTAPI
DxgkIntTimedOperationWaitForSingleObject(
    _Inout_ DXGK_TIMED_OPERATION *Op,
    _In_ PVOID Object,
    _In_ KWAIT_REASON WaitReason,
    _In_ KPROCESSOR_MODE WaitMode,
    _In_ BOOLEAN Alertable,
    _In_opt_ const LARGE_INTEGER *Timeout)
{
    LARGE_INTEGER WaitTimeout;
    LONGLONG Remaining;
    LONGLONG Wanted;
    NTSTATUS Status;

    if (!Op || !Object)
        return STATUS_INVALID_PARAMETER;

    Remaining = DxgkIntTimedOperationRemaining(Op);
    Wanted = Timeout ? DxgkIntAbsInterval(Timeout->QuadPart) : Remaining;
    if (Wanted > Remaining)
        Wanted = Remaining;

    WaitTimeout.QuadPart = -Wanted;
    Status = KeWaitForSingleObject(Object, WaitReason, WaitMode, Alertable, &WaitTimeout);
    if (Status == STATUS_TIMEOUT && DxgkIntTimedOperationRemaining(Op) == 0)
        DxgkIntTimedOperationExpired(Op);

    return Status;
}

/*
 * DxgkCbQueryServices: el miniport pide aqui servicios (AGP, interrupciones,
 * tablas de firmware).
 *
 * Es importante que la interfaz quede con punteros VALIDOS, no a cero: un
 * miniport que no encuentra el servicio (por ejemplo el de NVIDIA) deja
 * punteros a NULL en sus tablas internas y luego los llama, con lo que se
 * cae. Con punteros a funciones que devuelven error, el miniport puede
 * seguir y CleanUp lo que ha hecho.
 */
NTSTATUS
NTAPI
DxgkCbQueryServices(
    _In_ HANDLE DeviceHandle,
    _In_ DXGK_SERVICES ServicesType,
    _Inout_ PINTERFACE Interface)
{
    USHORT InterfaceSize;

    DPRINT1("DxgKrnl: CALL DxgkCbQueryServices\n");
    {
        /* Diagnostico: quien llama a este callback y con que tipo/size. */
        PVOID Frames[4];
        USHORT Captured;

        Captured = RtlCaptureStackBackTrace(0, RTL_NUMBER_OF(Frames), Frames, NULL);
        DPRINT1("DxgKrnl: QueryServices: tipo=%d size=%u, llamante %p\n",
                (int)ServicesType, Interface ? (ULONG)Interface->Size : 0,
                Captured > 1 ? Frames[1] : NULL);
    }
    if (!Interface)
        return STATUS_INVALID_PARAMETER;

    /*
     * El miniport pone el Size de la interfaz que pide y espera que se
     * rellene el resto. El Size dice de que tipo de interfaz se trata, asi
     * que se guarda antes de limpiar el buffer: el Size esta en el primer
     * byte de la interfaz, asi que al borrarlo se perderia y la
     * comprobacion de cada caso veria un Size de cero y rechazaria la
     * peticion.
     */
    InterfaceSize = Interface->Size;

    /*
     * La interfaz NO se limpia. El miniport la tiene en su propia memoria
     * (suele ser su pila) y puede haberla copiado antes de la llamada,
     * cuando aun no tenia punteros. Si se limpia, esa copia se queda con
     * basura en los punteros y el miniport acaba llamando a uno de ellos.
     *
     * Lo que hay que hacer es rellenar solo los campos que faltan, y
     * respetar el Size y el Version que puso el miniport.
     */

    switch (ServicesType)
    {
        case DxgkServicesAgp:
        {
            PDXGK_AGP_INTERFACE Agp = (PDXGK_AGP_INTERFACE)Interface;

            if (InterfaceSize < sizeof(DXGK_AGP_INTERFACE))
                break;

            Agp->Version = DXGK_AGP_INTERFACE_VERSION_1;
            Agp->Context = NULL;
            Agp->InterfaceReference = DxgkIntInterfaceReference;
            Agp->InterfaceDereference = DxgkIntInterfaceDereference;
            Agp->AgpAllocatePool = DxgkIntAgpAllocatePool;
            Agp->AgpFreePool = DxgkIntAgpFreePool;
            Agp->AgpSetCommand = DxgkIntAgpSetCommand;
            DPRINT1("DxgKrnl: QueryServices: AGP entregada (size %u)\n",
                    (ULONG)Agp->Size);
            return STATUS_SUCCESS;
        }

        case DxgkServicesDebugReport:
        {
            PDXGK_DEBUG_REPORT_INTERFACE Dbg = (PDXGK_DEBUG_REPORT_INTERFACE)Interface;

            if (InterfaceSize < sizeof(DXGK_DEBUG_REPORT_INTERFACE))
                break;

            Dbg->Version = DXGK_DEBUG_REPORT_INTERFACE_VERSION_1;
            Dbg->Context = NULL;
            Dbg->InterfaceReference = DxgkIntInterfaceReference;
            Dbg->InterfaceDereference = DxgkIntInterfaceDereference;
            Dbg->DbgReportCreate = (PVOID)DxgkIntDbgReportCreate;
            Dbg->DbgReportSecondaryData = (PVOID)DxgkIntDbgReportSecondaryData;
            Dbg->DbgReportComplete = (PVOID)DxgkIntDbgReportComplete;
            DPRINT1("DxgKrnl: QueryServices: DebugReport entregada (size %u)\n",
                    (ULONG)Dbg->Size);
            return STATUS_SUCCESS;
        }

        case DxgkServicesTimedOperation:
        {
            PDXGK_TIMED_OPERATION_INTERFACE Timed = (PDXGK_TIMED_OPERATION_INTERFACE)Interface;

            if (InterfaceSize < sizeof(DXGK_TIMED_OPERATION_INTERFACE))
                break;

            Timed->Version = DXGK_TIMED_OPERATION_INTERFACE_VERSION_1;
            Timed->Context = NULL;
            Timed->InterfaceReference = DxgkIntInterfaceReference;
            Timed->InterfaceDereference = DxgkIntInterfaceDereference;
            Timed->TimedOperationStart = (PVOID)DxgkIntTimedOperationStart;
            Timed->TimedOperationDelay = (PVOID)DxgkIntTimedOperationDelay;
            Timed->TimedOperationWaitForSingleObject = (PVOID)DxgkIntTimedOperationWaitForSingleObject;
            DPRINT1("DxgKrnl: QueryServices: TimedOperation entregada (size %u)\n",
                    (ULONG)Timed->Size);
            return STATUS_SUCCESS;
        }

        default:
            break;
    }

    return STATUS_NOT_SUPPORTED;
}

/*
 * DxgkCbIsDevicePresent: el dispositivo esta presente si su PDO lo esta.
 */
NTSTATUS
NTAPI
DxgkCbIsDevicePresent(
    _In_ HANDLE DeviceHandle,
    _In_ PPCI_DEVICE_PRESENCE_PARAMETERS DevicePresenceParameters,
    _Out_ PBOOLEAN DevicePresent)
{
    DPRINT1("DxgKrnl: CALL DxgkCbIsDevicePresent\n");
    PDEVICE_OBJECT Pdo = (PDEVICE_OBJECT)DeviceHandle;

    UNREFERENCED_PARAMETER(DevicePresenceParameters);

    if (!DevicePresent)
        return STATUS_INVALID_PARAMETER;

    *DevicePresent = (Pdo != NULL);
    return STATUS_SUCCESS;
}

/*
 * La interrupcion del adaptador.
 *
 * En WDDM el miniport no conecta su interrupcion: lo hace dxgkrnl, que
 * llama a su DxgkDdiInterruptRoutine desde el ISR y a su DxgkDdiDpcRoutine
 * desde un DPC cuando el miniport lo pide con DxgkCbQueueDpc. Se conecta
 * antes del DxgkDdiStartDevice porque el miniport habilita las
 * interrupciones de la GPU dentro de su arranque: si la linea no tiene
 * quien la atienda y esta compartida, el ISR del otro dispositivo la
 * rechaza, sigue activa y la interrupcion se repite sin fin (la maquina se
 * congela entera, puerto serie incluido).
 *
 * Nada de lo que corre en el ISR o por debajo traza: va a DIRQL.
 */
static PKINTERRUPT g_MiniportInterrupt = NULL;
static KDPC g_MiniportDpc;
static BOOLEAN g_MiniportDpcReady = FALSE;
/* El miniport solo recibe interrupciones mientras su arranque esta en curso
   o ha terminado bien: antes y despues su contexto no es de fiar. */
static volatile BOOLEAN g_MiniportInterruptArmed = FALSE;

/* Contadores de la interrupcion: llamadas al ISR, las que reclamo el
   miniport y DPCs. Los vuelca DxgkIntNotifyDump. */
static volatile LONG g_IsrCalls = 0;
static volatile LONG g_IsrClaimed = 0;
static volatile LONG g_DpcCalls = 0;

static
BOOLEAN
NTAPI
DxgkIntInterruptService(
    _In_ PKINTERRUPT Interrupt,
    _In_opt_ PVOID ServiceContext)
{
    UNREFERENCED_PARAMETER(Interrupt);
    UNREFERENCED_PARAMETER(ServiceContext);

    BOOLEAN Mine;

    InterlockedIncrement(&g_IsrCalls);

    if (!g_MiniportInterruptArmed || !g_MiniportInitData.DxgkDdiInterruptRoutine)
        return FALSE;

    Mine = g_MiniportInitData.DxgkDdiInterruptRoutine(g_MiniportDeviceContext, 0);
    if (Mine)
        InterlockedIncrement(&g_IsrClaimed);
    return Mine;
}

static
VOID
NTAPI
DxgkIntDpcRoutine(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(DeferredContext);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    InterlockedIncrement(&g_DpcCalls);

    if (g_MiniportInterruptArmed && g_MiniportInitData.DxgkDdiDpcRoutine)
        g_MiniportInitData.DxgkDdiDpcRoutine(g_MiniportDeviceContext);

    if (g_NotifyDpcPending)
        DxgkCbNotifyDpc(NULL);
}

/*
 * Encolado del DPC del miniport cuando la cerca avanza.
 *
 * En WDDM 1.2 y posteriores el miniport NO pide su DPC con
 * DxgkCbQueueDpc en cada envio: el kernel sondea la cerca del miniport
 * (DxgkDdiQueryCurrentFence) y, cuando avanza, le encola el DPC para
 * que el miniport de por terminado lo que habia enviado. Sin esto el
 * miniport nunca ve terminar sus envios: su cerca se queda en el valor
 * inicial y el motor de display no actualiza el scanout.
 *
 * EL SONDEO NO SE HACE AQUI: lo hace el hilo del modo, en
 * drivers/wddm/dxgkrnl/dxgwvidpn.c, que ya consulta la cerca después de
 * cada envio y lo hace sin problema. Hacerlo desde un DPC mataba el
 * arranque (el DDI del miniport toca memoria y en ReactOS eso exige
 * APC_LEVEL), y con un hilo propio el miniport tocaba memoria que no
 * esta mapeada.
 */
static volatile LONG g_FenceLast = -1;
static volatile LONG g_FenceAdvanced;
static volatile LONG g_FenceDpcEnqueued;

VOID
DxgkIntFenceAdvanced(VOID)
{
    InterlockedIncrement(&g_FenceAdvanced);

    if (g_MiniportDpcReady && g_MiniportInitData.DxgkDdiDpcRoutine)
    {
        if (KeInsertQueueDpc(&g_MiniportDpc, NULL, NULL))
        {
            InterlockedIncrement(&g_FenceDpcEnqueued);
        }
    }
}

BOOLEAN
DxgkIntFenceMoved(
    _In_ ULONG CurrentFence)
{
    if (g_FenceLast < 0)
    {
        g_FenceLast = (LONG)CurrentFence;
        return FALSE;
    }

    if ((LONG)CurrentFence == g_FenceLast)
        return FALSE;

    DPRINT1("DxgKrnl: cerca avanza %ld -> %ld\n", g_FenceLast, (LONG)CurrentFence);
    g_FenceLast = (LONG)CurrentFence;

    return TRUE;
}

/*
 * DxgkIntConnectInterrupt: conecta la interrupcion del adaptador con los
 * recursos TRADUCIDOS que trae el IRP_MN_START_DEVICE (el vector y el IRQL
 * del sistema, no la IRQ del bus). Un adaptador sin interrupcion no es un
 * error: se queda sin conectar.
 */
NTSTATUS
DxgkIntConnectInterrupt(
    _In_opt_ PCM_RESOURCE_LIST TranslatedResources)
{
    PCM_PARTIAL_RESOURCE_LIST Partials;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor = NULL;
    NTSTATUS Status;
    ULONG Index;

    if (!g_MiniportDpcReady)
    {
        KeInitializeDpc(&g_MiniportDpc, DxgkIntDpcRoutine, NULL);
        g_MiniportDpcReady = TRUE;
    }

    if (g_MiniportInterrupt)
        return STATUS_SUCCESS;

    if (!g_MiniportInitData.DxgkDdiInterruptRoutine)
    {
        DPRINT1("DxgKrnl: el miniport no tiene rutina de interrupcion\n");
        return STATUS_SUCCESS;
    }

    if (!TranslatedResources || TranslatedResources->Count == 0)
    {
        DPRINT1("DxgKrnl: el START no trae recursos traducidos: sin interrupcion\n");
        return STATUS_SUCCESS;
    }

    Partials = &TranslatedResources->List[0].PartialResourceList;
    for (Index = 0; Index < Partials->Count; Index++)
    {
        if (Partials->PartialDescriptors[Index].Type == CmResourceTypeInterrupt)
        {
            Descriptor = &Partials->PartialDescriptors[Index];
            break;
        }
    }

    if (!Descriptor)
    {
        DPRINT1("DxgKrnl: el adaptador no tiene interrupcion\n");
        return STATUS_SUCCESS;
    }

    DPRINT1("DxgKrnl: interrupcion: vector 0x%lx irql %lu afinidad 0x%lx flags 0x%x compartida %d\n",
            Descriptor->u.Interrupt.Vector,
            Descriptor->u.Interrupt.Level,
            (ULONG)Descriptor->u.Interrupt.Affinity,
            (ULONG)Descriptor->Flags,
            Descriptor->ShareDisposition == CmResourceShareShared);

    Status = IoConnectInterrupt(&g_MiniportInterrupt,
                                DxgkIntInterruptService,
                                NULL,
                                NULL,
                                Descriptor->u.Interrupt.Vector,
                                (KIRQL)Descriptor->u.Interrupt.Level,
                                (KIRQL)Descriptor->u.Interrupt.Level,
                                (Descriptor->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ?
                                    Latched : LevelSensitive,
                                Descriptor->ShareDisposition == CmResourceShareShared,
                                Descriptor->u.Interrupt.Affinity,
                                FALSE);
    if (!NT_SUCCESS(Status))
    {
        g_MiniportInterrupt = NULL;
        DPRINT1("DxgKrnl: IoConnectInterrupt fallo 0x%lx\n", (ULONG)Status);
        return Status;
    }

    DPRINT1("DxgKrnl: interrupcion del adaptador conectada\n");

    return STATUS_SUCCESS;
}

/* A partir de aqui el ISR y el DPC llaman al miniport */
VOID
DxgkIntArmInterrupt(
    _In_ BOOLEAN Armed)
{
    g_MiniportInterruptArmed = Armed;
}

/*
 * DxgkIntDisconnectInterrupt: deja de entregar interrupciones al miniport
 * y desconecta. Se llama cuando su arranque falla y al quitar el adaptador.
 */
VOID
DxgkIntDisconnectInterrupt(VOID)
{
    PKINTERRUPT Interrupt = g_MiniportInterrupt;

    g_MiniportInterruptArmed = FALSE;

    if (Interrupt)
    {
        g_MiniportInterrupt = NULL;
        IoDisconnectInterrupt(Interrupt);
        DPRINT1("DxgKrnl: interrupcion del adaptador desconectada\n");
    }

    if (g_MiniportDpcReady)
    {
        KeRemoveQueueDpc(&g_MiniportDpc);
        KeFlushQueuedDpcs();
    }
}

/*
 * DxgkCbSynchronizeExecution: ejecuta una rutina del miniport sincronizada
 * con su ISR (a DIRQL y con el spinlock de la interrupcion). Sin
 * interrupcion conectada no hay ISR con el que competir y se llama directa.
 */
NTSTATUS
NTAPI
DxgkCbSynchronizeExecution(
    _In_ HANDLE DeviceHandle,
    _In_ PKSYNCHRONIZE_ROUTINE SynchronizeRoutine,
    _In_ PVOID Context,
    _In_ ULONG MessageNumber,
    _Out_ PBOOLEAN ReturnValue)
{
    BOOLEAN Result;

    UNREFERENCED_PARAMETER(DeviceHandle);
    UNREFERENCED_PARAMETER(MessageNumber);

    if (!SynchronizeRoutine)
        return STATUS_INVALID_PARAMETER;

    if (g_MiniportInterrupt)
        Result = KeSynchronizeExecution(g_MiniportInterrupt, SynchronizeRoutine, Context);
    else
        Result = SynchronizeRoutine(Context);

    if (ReturnValue)
        *ReturnValue = Result;

    return STATUS_SUCCESS;
}

/*
 * DxgkCbNotifyInterrupt: el miniport avisa desde su ISR de lo que acaba de
 * pasar (vsync, fin de un buffer de DMA). Corre a DIRQL: solo se apunta,
 * DxgkIntNotifyDump lo imprime despues.
 */
/*
 * Lo que notifica el miniport desde su ISR, por tipo (1 DMA terminado,
 * 2 DMA expulsado, 3 vsync, 4 DMA con fallo...). Corre a DIRQL: solo se
 * apunta, DxgkIntNotifyDump lo imprime despues.
 */
#define DXGK_NOTIFY_TYPES 16
static volatile LONG g_NotifyCount[DXGK_NOTIFY_TYPES];
static ULONG g_NotifyLast[DXGK_NOTIFY_TYPES][3];
static volatile LONG g_DmaCompletedFence;
static volatile LONG g_NodeCompletedFence[DXGK_MAX_NODES];
static volatile LONG g_DmaFaultedFence;
static volatile NTSTATUS g_DmaFaultStatus;
static volatile LONG g_VsyncCount;

ULONG
DxgkIntDmaCompletedFence(VOID)
{
    return (ULONG)g_DmaCompletedFence;
}

ULONG
DxgkIntGetNodeCompletedFence(
    _In_ ULONG NodeOrdinal)
{
    if (NodeOrdinal >= DXGK_MAX_NODES)
        return (ULONG)g_DmaCompletedFence;
    return (ULONG)g_NodeCompletedFence[NodeOrdinal];
}

ULONG
DxgkIntGetVsyncCount(VOID)
{
    return (ULONG)g_VsyncCount;
}

static
VOID
DxgkIntRecordCompletedFence(
    _In_ ULONG NodeOrdinal,
    _In_ ULONG FenceId)
{
    LONG Prev;

    if (NodeOrdinal < DXGK_MAX_NODES)
    {
        Prev = g_NodeCompletedFence[NodeOrdinal];
        if ((LONG)(FenceId - (ULONG)Prev) > 0)
            g_NodeCompletedFence[NodeOrdinal] = (LONG)FenceId;
    }

    Prev = g_DmaCompletedFence;
    if ((LONG)(FenceId - (ULONG)Prev) > 0)
        g_DmaCompletedFence = (LONG)FenceId;
}

VOID
NTAPI
DxgkCbNotifyInterrupt(
    _In_ const HANDLE hAdapter,
    _In_ IN_CONST_PDXGKARGCB_NOTIFY_INTERRUPT_DATA InterruptData)
{
    ULONG Type;

    UNREFERENCED_PARAMETER(hAdapter);

    if (!InterruptData)
        return;

    Type = (ULONG)InterruptData->InterruptType;
    if (Type >= DXGK_NOTIFY_TYPES)
        Type = 0;

    InterlockedIncrement(&g_NotifyCount[Type]);
    g_NotifyLast[Type][0] = ((const ULONG *)InterruptData)[1];
    g_NotifyLast[Type][1] = ((const ULONG *)InterruptData)[2];
    g_NotifyLast[Type][2] = ((const ULONG *)InterruptData)[3];

    switch (InterruptData->InterruptType)
    {
        case DXGK_INTERRUPT_DMA_COMPLETED:
            DxgkIntRecordCompletedFence(InterruptData->DmaCompleted.NodeOrdinal,
                                        InterruptData->DmaCompleted.SubmissionFenceId);
            InterlockedOr(&g_NotifyDpcPending, DXGK_NOTIFY_DPC_DMA);
            break;

        case DXGK_INTERRUPT_DMA_PREEMPTED:
            DxgkIntRecordCompletedFence(InterruptData->DmaPreempted.NodeOrdinal,
                                        InterruptData->DmaPreempted.LastCompletedFenceId);
            InterlockedOr(&g_NotifyDpcPending, DXGK_NOTIFY_DPC_DMA);
            break;

        case DXGK_INTERRUPT_DMA_FAULTED:
            g_DmaFaultedFence = (LONG)InterruptData->DmaFaulted.FaultedFenceId;
            g_DmaFaultStatus = InterruptData->DmaFaulted.Status;
            DxgkIntRecordCompletedFence(InterruptData->DmaFaulted.NodeOrdinal,
                                        InterruptData->DmaFaulted.FaultedFenceId);
            InterlockedOr(&g_NotifyDpcPending, DXGK_NOTIFY_DPC_DMA);
            break;

        case DXGK_INTERRUPT_CRTC_VSYNC:
        case DXGK_INTERRUPT_DISPLAYONLY_VSYNC:
            InterlockedIncrement(&g_VsyncCount);
            InterlockedOr(&g_NotifyDpcPending, DXGK_NOTIFY_DPC_VSYNC);
            break;

        default:
            break;
    }
}

VOID
DxgkIntNotifyDump(
    _In_ PCSTR When)
{
    ULONG Type;

    DPRINT1("DxgKrnl: notify [%s]: ISR %ld (reclamadas %ld), DPC %ld, cerca: avances %ld dpc %ld\n",
            When, g_IsrCalls, g_IsrClaimed, g_DpcCalls,
            g_FenceAdvanced, g_FenceDpcEnqueued);

    for (Type = 0; Type < DXGK_NOTIFY_TYPES; Type++)
    {
        if (g_NotifyCount[Type])
        {
            DPRINT1("DxgKrnl: notify [%s]: tipo %lu x%ld, ultimo %08lx %08lx %08lx\n",
                    When, Type, g_NotifyCount[Type],
                    g_NotifyLast[Type][0], g_NotifyLast[Type][1], g_NotifyLast[Type][2]);
        }
    }
}

VOID
NTAPI
DxgkCbNotifyDpc(
    _In_ HANDLE DeviceHandle)
{
    LONG Pending;

    UNREFERENCED_PARAMETER(DeviceHandle);

    if (!g_CallbacksInitialized)
        return;

    Pending = InterlockedExchange(&g_NotifyDpcPending, 0);
    if (Pending & DXGK_NOTIFY_DPC_DMA)
    {
        KeSetEvent(&g_DmaFenceEvent, IO_NO_INCREMENT, FALSE);
        DxgIntSyncOnDmaCompleted((ULONG)g_DmaCompletedFence);
    }
    if (Pending & DXGK_NOTIFY_DPC_VSYNC)
    {
        KeSetEvent(&g_VsyncEvent, IO_NO_INCREMENT, FALSE);
    }
}

NTSTATUS
DxgkIntWaitForFence(
    _In_ ULONG NodeOrdinal,
    _In_ ULONG FenceId,
    _In_ ULONG TimeoutMs)
{
    LARGE_INTEGER StartTick, NowTick;
    ULONGLONG MaxTicks;
    ULONG Increment;

    if (FenceId == 0)
        return STATUS_SUCCESS;

    DxgkIntEnsureCallbacksInit();

    Increment = KeQueryTimeIncrement();
    MaxTicks = ((ULONGLONG)TimeoutMs * 10000ULL) / (Increment ? Increment : 10000ULL);
    KeQueryTickCount(&StartTick);

    for (;;)
    {
        ULONG Completed = DxgkIntGetNodeCompletedFence(NodeOrdinal);
        ULONG GlobalCompleted = (ULONG)g_DmaCompletedFence;
        LARGE_INTEGER WaitStep;

        if ((LONG)(Completed - FenceId) >= 0 || (LONG)(GlobalCompleted - FenceId) >= 0)
            return STATUS_SUCCESS;

        KeQueryTickCount(&NowTick);
        if ((ULONGLONG)(NowTick.QuadPart - StartTick.QuadPart) >= MaxTicks)
            return STATUS_TIMEOUT;

        KeClearEvent(&g_DmaFenceEvent);

        Completed = DxgkIntGetNodeCompletedFence(NodeOrdinal);
        GlobalCompleted = (ULONG)g_DmaCompletedFence;
        if ((LONG)(Completed - FenceId) >= 0 || (LONG)(GlobalCompleted - FenceId) >= 0)
            return STATUS_SUCCESS;

        WaitStep.QuadPart = -100000LL; /* 10 ms */
        KeWaitForSingleObject(&g_DmaFenceEvent, Executive, KernelMode, FALSE, &WaitStep);
    }
}

NTSTATUS
DxgkIntWaitForVsync(
    _In_ ULONG TimeoutMs)
{
    LONG InitialCount;
    LARGE_INTEGER Timeout;

    DxgkIntEnsureCallbacksInit();

    InitialCount = g_VsyncCount;
    KeClearEvent(&g_VsyncEvent);
    if (g_VsyncCount != InitialCount)
        return STATUS_SUCCESS;

    Timeout.QuadPart = -10000LL * (LONGLONG)TimeoutMs;
    KeWaitForSingleObject(&g_VsyncEvent, Executive, KernelMode, FALSE, &Timeout);
    return (g_VsyncCount != InitialCount) ? STATUS_SUCCESS : STATUS_TIMEOUT;
}

/*
 * DxgkCbQueueDpc: el miniport pide, desde su ISR, que se llame a su
 * DxgkDdiDpcRoutine. Devuelve FALSE si el DPC ya estaba encolado. Corre a
 * DIRQL: no se traza.
 */
BOOLEAN
NTAPI
DxgkCbQueueDpc(
    _In_ HANDLE DeviceHandle)
{
    UNREFERENCED_PARAMETER(DeviceHandle);

    if (!g_MiniportDpcReady || !g_MiniportInitData.DxgkDdiDpcRoutine)
        return FALSE;

    return KeInsertQueueDpc(&g_MiniportDpc, NULL, NULL);
}

/*
 * DxgkCbLogEtwEvent: los eventos de ETW del miniport. Sin ETW de display
 * se descartan.
 */
VOID
NTAPI
DxgkCbLogEtwEvent(
    _In_ CONST LPCGUID EventGuid,
    _In_ UCHAR Type,
    _In_ USHORT EventBufferSize,
    _In_reads_bytes_(EventBufferSize) PVOID EventBuffer)
{
    DPRINT1("DxgKrnl: CALL DxgkCbLogEtwEvent\n");
    UNREFERENCED_PARAMETER(EventGuid);
    UNREFERENCED_PARAMETER(Type);
    UNREFERENCED_PARAMETER(EventBufferSize);
    UNREFERENCED_PARAMETER(EventBuffer);
}

/*
 * Tabla de handles del miniport. En Windows el miniport crea sus handles
 * con DxgkCbCreateHandle y el kernel guarda el tag y el buffer; luego el
 * miniport los resuelve con DxgkCbGetHandleData. Sin esto el miniport no
 * puede resolver el hFunctionalVidPn que le pasa en el CommitVidPn, y el
 * commit no hace nada.
 *
 * Los handles de contexto y de asignacion de la administracion de memoria
 * de la GPU siguen sin existir: para esos se devuelve NULL como antes.
 */
static LIST_ENTRY g_DxgkrnlHandles = { &g_DxgkrnlHandles, &g_DxgkrnlHandles };
static KSPIN_LOCK g_DxgkrnlHandleLock;

VOID
DxgkIntCallbacksInit(VOID)
{
    if (g_CallbacksInitialized)
        return;

    KeInitializeSpinLock(&g_DxgkrnlHandleLock);
    InitializeListHead(&g_DxgkrnlHandles);
    KeInitializeSpinLock(&g_DxgkrnlCtxAllocLock);
    InitializeListHead(&g_DxgkrnlCtxAllocs);
    KeInitializeSpinLock(&g_DxgkrnlMapLock);
    InitializeListHead(&g_DxgkrnlMappings);
    KeInitializeEvent(&g_DmaFenceEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&g_VsyncEvent, NotificationEvent, FALSE);
    g_CallbacksInitialized = TRUE;
}

static
VOID
DxgkIntEnsureCallbacksInit(VOID)
{
    if (!g_CallbacksInitialized)
        DxgkIntCallbacksInit();
}

D3DKMT_HANDLE
DxgkIntCreateHandle(
    _In_ ULONG Tag,
    _In_ PVOID Data,
    _In_ ULONG Length)
{
    PDXGK_HANDLE_ENTRY Entry;
    KIRQL OldIrql;

    DxgkIntEnsureCallbacksInit();

    Entry = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Entry), 'vHgK');
    if (!Entry)
        return 0;

    Entry->Magic = DXGK_HANDLE_MAGIC;
    Entry->Tag = Tag;
    Entry->Data = Data;
    Entry->Length = Length;

    KeAcquireSpinLock(&g_DxgkrnlHandleLock, &OldIrql);
    InsertTailList(&g_DxgkrnlHandles, &Entry->ListEntry);
    KeReleaseSpinLock(&g_DxgkrnlHandleLock, OldIrql);

    return (D3DKMT_HANDLE)Entry;
}

BOOLEAN
DxgkIntDestroyHandle(
    _In_ D3DKMT_HANDLE Handle)
{
    PLIST_ENTRY List;
    PDXGK_HANDLE_ENTRY Entry = NULL;
    KIRQL OldIrql;

    if (!Handle)
        return FALSE;

    DxgkIntEnsureCallbacksInit();

    KeAcquireSpinLock(&g_DxgkrnlHandleLock, &OldIrql);
    for (List = g_DxgkrnlHandles.Flink;
         List && (List != &g_DxgkrnlHandles);
         List = List->Flink)
    {
        PDXGK_HANDLE_ENTRY Candidate = CONTAINING_RECORD(List, DXGK_HANDLE_ENTRY, ListEntry);
        if ((D3DKMT_HANDLE)Candidate == Handle)
        {
            RemoveEntryList(&Candidate->ListEntry);
            Entry = Candidate;
            break;
        }
    }
    KeReleaseSpinLock(&g_DxgkrnlHandleLock, OldIrql);

    if (!Entry)
        return FALSE;

    Entry->Magic = 0;
    ExFreePoolWithTag(Entry, 'vHgK');
    return TRUE;
}

PVOID
DxgkIntGetHandleData(
    _In_ D3DKMT_HANDLE Handle,
    _Out_ PULONG Tag,
    _Out_ PULONG Length)
{
    PLIST_ENTRY List;
    PDXGK_HANDLE_ENTRY Entry;
    PVOID Data = NULL;
    KIRQL OldIrql;

    if (!Handle)
        return NULL;

    KeAcquireSpinLock(&g_DxgkrnlHandleLock, &OldIrql);
    for (List = g_DxgkrnlHandles.Flink;
         List && (List != &g_DxgkrnlHandles);
         List = List->Flink)
    {
        Entry = CONTAINING_RECORD(List, DXGK_HANDLE_ENTRY, ListEntry);
        if ((D3DKMT_HANDLE)Entry == Handle)
        {
            if (Tag)
                *Tag = Entry->Tag;
            if (Length)
                *Length = Entry->Length;
            Data = Entry->Data;
            break;
        }
    }
    KeReleaseSpinLock(&g_DxgkrnlHandleLock, OldIrql);

    return Data;
}

/*
 * DxgkCbGetHandleData: el miniport pide los datos privados de un handle
 * suyo (allocation, resource, o handle interno de la tabla generica).
 */
PVOID
NTAPI
DxgkCbGetHandleData(
    _In_ IN_CONST_PDXGKARGCB_GETHANDLEDATA Args)
{
    static volatile LONG LogCount = 0;
    PVOID Data = NULL;

    if (!Args)
        return NULL;

    if (Args->Type == DXGK_HANDLE_ALLOCATION ||
        (Args->hObject & 0xffff0000) == DXGKRNL_ALLOCATION_HANDLE_TAG)
    {
        PDXGKRNL_ALLOCATION_ENTRY Alloc = DxgIntAllocationFind(Args->hObject);
        if (Alloc)
        {
            /*
             * Con Flags.DeviceSpecific=1 el miniport pide la estructura
             * por-dispositivo creada por DxgkDdiOpenAllocation; nunca
             * devolver MiniportAllocation como respaldo (layout distinto).
             */
            if (Args->Flags.DeviceSpecific)
                Data = Alloc->MiniportDeviceAllocation;
            else
                Data = Alloc->MiniportAllocation;
        }
    }
    else if (Args->Type == DXGK_HANDLE_RESOURCE ||
             (Args->hObject & 0xffff0000) == DXGKRNL_RESOURCE_HANDLE_TAG)
    {
        PDXGKRNL_RESOURCE_ENTRY Res = DxgIntResourceFind(Args->hObject);
        if (Res)
            Data = Res->MiniportResource;
    }

    if (!Data)
        Data = DxgkIntGetHandleData(Args->hObject, NULL, NULL);

    if (!Data || InterlockedIncrement(&LogCount) <= 24)
    {
        DPRINT1("DxgKrnl: DxgkCbGetHandleData(h=0x%lx type=%lu flags=0x%lx) -> %p\n",
                (ULONG)Args->hObject, (ULONG)Args->Type, (ULONG)Args->Flags.Value, Data);
    }

    return Data;
}

D3DKMT_HANDLE
NTAPI
DxgkCbGetHandleParent(
    _In_ D3DKMT_HANDLE hAllocation)
{
    PDXGKRNL_ALLOCATION_ENTRY Alloc = DxgIntAllocationFind(hAllocation);
    D3DKMT_HANDLE Parent = Alloc ? Alloc->hResource : 0;

    DPRINT1("DxgKrnl: DxgkCbGetHandleParent(0x%lx) -> 0x%lx\n",
            (ULONG)hAllocation, (ULONG)Parent);
    return Parent;
}

D3DKMT_HANDLE
NTAPI
DxgkCbEnumHandleChildren(
    _In_ IN_CONST_PDXGKARGCB_ENUMHANDLECHILDREN Args)
{
    ULONG Index;
    ULONG Match = 0;

    if (!Args || !Args->hObject)
        return 0;

    for (Index = 0; Index < DXGKRNL_MAX_ALLOCATIONS; Index++)
    {
        if (DxgAllocations[Index].InUse &&
            DxgAllocations[Index].hResource == Args->hObject)
        {
            if (Match == Args->Index)
                return DXGKRNL_ALLOCATION_HANDLE_TAG | (Index + 1);
            Match++;
        }
    }

    return 0;
}

NTSTATUS
NTAPI
DxgkCbIndicateChildStatus(
    _In_ HANDLE DeviceHandle,
    _In_ PDXGK_CHILD_STATUS ChildStatus)
{
    DPRINT1("DxgKrnl: CALL DxgkCbIndicateChildStatus\n");
    UNREFERENCED_PARAMETER(DeviceHandle);
    UNREFERENCED_PARAMETER(ChildStatus);

    return STATUS_NOT_SUPPORTED;
}

/*
 * DxgkCbEvalAcpiMethod: evaluacion de un metodo ACPI. Sin la
 * interoperabilidad ACPI de display no se puede responder.
 */
NTSTATUS
NTAPI
DxgkCbEvalAcpiMethod(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG DeviceUid,
    _In_reads_bytes_(AcpiInputSize) PACPI_EVAL_INPUT_BUFFER_COMPLEX AcpiInputBuffer,
    _In_range_(>=, sizeof(ACPI_EVAL_INPUT_BUFFER_COMPLEX)) ULONG AcpiInputSize,
    _Out_writes_bytes_(AcpiOutputSize) PACPI_EVAL_OUTPUT_BUFFER AcpiOutputBuffer,
    _In_range_(>=, sizeof(ACPI_EVAL_OUTPUT_BUFFER)) ULONG AcpiOutputSize)
{
    DPRINT1("DxgKrnl: CALL DxgkCbEvalAcpiMethod\n");
    UNREFERENCED_PARAMETER(DeviceHandle);
    UNREFERENCED_PARAMETER(DeviceUid);
    UNREFERENCED_PARAMETER(AcpiInputBuffer);
    UNREFERENCED_PARAMETER(AcpiInputSize);
    UNREFERENCED_PARAMETER(AcpiOutputBuffer);
    UNREFERENCED_PARAMETER(AcpiOutputSize);

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
DxgkCbGetCaptureAddress(
    _Inout_ PDXGKARGCB_GETCAPTUREADDRESS Args)
{
    DPRINT1("DxgKrnl: CALL DxgkCbGetCaptureAddress\n");
    if (Args)
    {
        Args->PhysicalAddress.QuadPart = 0;
    }

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
DxgkCbExcludeAdapterAccess(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG Attributes,
    _In_ DXGKDDI_PROTECTED_CALLBACK DxgkProtectedCallback,
    _In_ PVOID ProtectedCallbackContext)
{
    DPRINT1("DxgKrnl: CALL DxgkCbExcludeAdapterAccess\n");
    UNREFERENCED_PARAMETER(DeviceHandle);
    UNREFERENCED_PARAMETER(Attributes);
    UNREFERENCED_PARAMETER(DxgkProtectedCallback);
    UNREFERENCED_PARAMETER(ProtectedCallbackContext);

    return STATUS_NOT_SUPPORTED;
}

/*
 * DxgkCbQueryVidPnInterface: el miniport pregunta por la interfaz de
 * administracion de Video Presenter Network. ReactOS todavia no la tiene, pero
 * la interfaz se deja a cero: el miniport la usa como tabla de punteros.
 */
NTSTATUS
APIENTRY
CALLBACK
DxgkCbQueryVidPnInterface(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const DXGK_VIDPN_INTERFACE_VERSION VidPnInterfaceVersion,
    _Outptr_ const DXGK_VIDPN_INTERFACE** ppVidPnInterface)
{
    UNREFERENCED_PARAMETER(hVidPn);
    UNREFERENCED_PARAMETER(VidPnInterfaceVersion);

    if (!ppVidPnInterface)
        return STATUS_INVALID_PARAMETER;

    /* El miniport de Windows consulta el VidPn con el contrato del WDK */
    if (!DxgkMiniportIsRddm())
    {
        return DxgkIntWvQueryVidPnInterface(hVidPn, VidPnInterfaceVersion,
                                            ppVidPnInterface);
    }

    /*
     * No hay interfaz de VidPn todavia. Se devuelve un puntero nulo en
     * lugar de dejar el puntero del miniport sin tocar: si se deja como
     * estaba, el miniport puede usar como puntero a interfaz los bytes que
     * hubiera en el buffer.
     */
    *ppVidPnInterface = NULL;

    return STATUS_NOT_SUPPORTED;
}

/*
 * DxgkCbQueryMonitorInterface: igual que el anterior, pero para la interfaz
 * de administracion de monitores.
 */
NTSTATUS
APIENTRY
CALLBACK
DxgkCbQueryMonitorInterface(
    _In_ const HANDLE hAdapter,
    _In_ const DXGK_MONITOR_INTERFACE_VERSION MonitorInterfaceVersion,
    _Outptr_ const DXGK_MONITOR_INTERFACE** ppMonitorInterface)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(MonitorInterfaceVersion);

    if (!ppMonitorInterface)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsRddm())
        return DxgkIntWvQueryMonitorInterface(ppMonitorInterface);

    /* Igual que con la interfaz de VidPn: puntero nulo, no buffer sin tocar. */
    *ppMonitorInterface = NULL;

    return STATUS_NOT_SUPPORTED;
}
