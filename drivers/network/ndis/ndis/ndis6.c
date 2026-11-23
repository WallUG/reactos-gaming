/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS NDIS library
 * FILE:        ndis/ndis6.c
 * PURPOSE:     NDIS 6 miniport driver services (the Windows Vista miniport model)
 *
 * See include/ndis6.h for how an NDIS 6 miniport sits on the NDIS 5 logical adapter.
 */

#include "ndissys.h"

#include <intrin.h>

#define NDIS6_TAG       '6SDN'
#define NDIS6_POOL_SIG  'lPbN'
#define NDIS6_TIMER_SIG 'mTbN'
#define NDIS6_WI_SIG    'IWbN'

/* Ethernet header that NDIS 5 protocols get as "header buffer" */
#define NDIS6_ETH_HEADER_SIZE 14

static LONG Ndis6NextIfIndex = 0;
static LONG Ndis6NextLuidIndex = 0;

/* ------------------------------------------------------------------------- */
/* Handles                                                                   */
/* ------------------------------------------------------------------------- */

PNDIS_M_DRIVER_BLOCK
MiniLookupDriverHandle(
    NDIS_HANDLE Handle)
/*
 * FUNCTION: Tells whether an NDIS handle is a miniport driver handle
 * RETURNS:
 *     The driver block, or NULL if the handle is not a registered driver
 */
{
    PNDIS_M_DRIVER_BLOCK Found = NULL;
    PLIST_ENTRY Entry;
    KIRQL OldIrql;

    KeAcquireSpinLock(&MiniportListLock, &OldIrql);
    for (Entry = MiniportListHead.Flink; Entry != &MiniportListHead; Entry = Entry->Flink)
    {
        if (CONTAINING_RECORD(Entry, NDIS_M_DRIVER_BLOCK, ListEntry) == Handle)
        {
            Found = Handle;
            break;
        }
    }
    KeReleaseSpinLock(&MiniportListLock, OldIrql);

    return Found;
}

static
PDEVICE_OBJECT
Ndis6HandleToDeviceObject(
    NDIS_HANDLE Handle)
{
    PNDIS_M_DRIVER_BLOCK Driver = MiniLookupDriverHandle(Handle);

    if (Driver)
    {
        /* A driver handle: any device of the driver keeps it loaded */
        return Driver->DriverObject->DeviceObject;
    }

    return ((PLOGICAL_ADAPTER)Handle)->NdisMiniportBlock.DeviceObject;
}

static
BOOLEAN
Ndis6CheckHeader(
    PNDIS_OBJECT_HEADER Header,
    UCHAR Type,
    UCHAR MinRevision,
    USHORT MinSize)
{
    return (Header != NULL &&
            Header->Type == Type &&
            Header->Revision >= MinRevision &&
            Header->Size >= MinSize);
}

/* ------------------------------------------------------------------------- */
/* Memory, MDL                                                               */
/* ------------------------------------------------------------------------- */

/*
 * @implemented
 */
PVOID
EXPORT
NdisAllocateMemoryWithTagPriority(
    IN NDIS_HANDLE NdisHandle,
    IN UINT Length,
    IN ULONG Tag,
    IN EX_POOL_PRIORITY Priority)
{
    UNREFERENCED_PARAMETER(NdisHandle);

    /* Memory from NdisAllocateMemoryWithTagPriority is freed with NdisFreeMemory(Va, 0, 0) */
    return ExAllocatePoolWithTagPriority(NonPagedPool, Length, Tag, Priority);
}

/*
 * @implemented
 */
PMDL
EXPORT
NdisAllocateMdl(
    IN NDIS_HANDLE NdisHandle,
    IN PVOID VirtualAddress,
    IN UINT Length)
{
    PMDL Mdl;

    UNREFERENCED_PARAMETER(NdisHandle);

    /* The buffer must be nonpaged (MSDN), so the MDL is built here */
    Mdl = IoAllocateMdl(VirtualAddress, Length, FALSE, FALSE, NULL);
    if (Mdl)
        MmBuildMdlForNonPagedPool(Mdl);

    return Mdl;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisFreeMdl(
    IN PMDL Mdl)
{
    IoFreeMdl(Mdl);
}

/* ------------------------------------------------------------------------- */
/* NET_BUFFER_LIST pools                                                     */
/* ------------------------------------------------------------------------- */

typedef struct _NDIS6_NBL_POOL {
    ULONG Signature;
    NDIS_HANDLE OwnerHandle;
    NET_BUFFER_LIST_POOL_PARAMETERS Parameters;
    LONG Outstanding;
} NDIS6_NBL_POOL, *PNDIS6_NBL_POOL;

/* An NBL and its NET_BUFFER allocated together, followed by the context area */
typedef struct _NDIS6_NBL_BLOCK {
    NET_BUFFER_LIST Nbl;
    NET_BUFFER Nb;
} NDIS6_NBL_BLOCK, *PNDIS6_NBL_BLOCK;

/*
 * @implemented
 */
NDIS_HANDLE
EXPORT
NdisAllocateNetBufferListPool(
    IN NDIS_HANDLE NdisHandle,
    IN PNET_BUFFER_LIST_POOL_PARAMETERS Parameters)
{
    PNDIS6_NBL_POOL Pool;

    if (!Ndis6CheckHeader(&Parameters->Header,
                          NDIS_OBJECT_TYPE_DEFAULT,
                          NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1,
                          NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1))
    {
        NDIS_DbgPrint(MIN_TRACE, ("Bad NET_BUFFER_LIST_POOL_PARAMETERS header\n"));
        return NULL;
    }

    Pool = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Pool),
                                 Parameters->PoolTag ? Parameters->PoolTag : NDIS6_TAG);
    if (!Pool)
        return NULL;

    RtlZeroMemory(Pool, sizeof(*Pool));
    Pool->Signature = NDIS6_POOL_SIG;
    Pool->OwnerHandle = NdisHandle;
    Pool->Parameters = *Parameters;
    Pool->Parameters.ContextSize = (USHORT)ALIGN_UP_BY(Parameters->ContextSize,
                                                       MEMORY_ALLOCATION_ALIGNMENT);

    return Pool;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisFreeNetBufferListPool(
    IN NDIS_HANDLE PoolHandle)
{
    PNDIS6_NBL_POOL Pool = PoolHandle;

    ASSERT(Pool->Signature == NDIS6_POOL_SIG);

    if (Pool->Outstanding != 0)
    {
        /* Freeing a pool with NBLs still allocated is a driver bug (Windows asserts too) */
        NDIS_DbgPrint(MIN_TRACE, ("Pool %p freed with %ld NBLs outstanding\n",
                                  Pool, Pool->Outstanding));
        ASSERT(Pool->Outstanding == 0);
    }

    Pool->Signature = 0;
    ExFreePool(Pool);
}

static
VOID
Ndis6SetNetBufferMdl(
    PNET_BUFFER Nb,
    PMDL MdlChain,
    ULONG DataOffset,
    SIZE_T DataLength)
{
    PMDL Mdl = MdlChain;
    ULONG Offset = DataOffset;

    /* CurrentMdl is the MDL where the data starts, CurrentMdlOffset the offset in it */
    while (Mdl && Offset >= MmGetMdlByteCount(Mdl) && Mdl->Next)
    {
        Offset -= MmGetMdlByteCount(Mdl);
        Mdl = Mdl->Next;
    }

    Nb->Next = NULL;
    Nb->MdlChain = MdlChain;
    Nb->CurrentMdl = Mdl;
    Nb->CurrentMdlOffset = Offset;
    Nb->DataOffset = DataOffset;
    Nb->stDataLength = DataLength;
}

/*
 * @implemented
 */
PNET_BUFFER_LIST
EXPORT
NdisAllocateNetBufferAndNetBufferList(
    IN NDIS_HANDLE PoolHandle,
    IN USHORT ContextSize,
    IN USHORT ContextBackFill,
    IN PMDL MdlChain,
    IN ULONG DataOffset,
    IN SIZE_T DataLength)
{
    PNDIS6_NBL_POOL Pool = PoolHandle;
    PNDIS6_NBL_BLOCK Block;
    PNET_BUFFER_LIST_CONTEXT Context;
    ULONG ContextTotal, Used;

    ASSERT(Pool->Signature == NDIS6_POOL_SIG);

    /* Only pools created with fAllocateNetBuffer can give an NB with the NBL */
    if (!Pool->Parameters.fAllocateNetBuffer)
    {
        NDIS_DbgPrint(MIN_TRACE, ("Pool %p does not allocate NET_BUFFERs\n", Pool));
        return NULL;
    }

    Used = ALIGN_UP_BY(ContextSize, MEMORY_ALLOCATION_ALIGNMENT);
    ContextTotal = Used + ContextBackFill;
    if (ContextTotal < Pool->Parameters.ContextSize)
        ContextTotal = Pool->Parameters.ContextSize;
    ContextTotal = ALIGN_UP_BY(ContextTotal, MEMORY_ALLOCATION_ALIGNMENT);

    Block = ExAllocatePoolWithTag(NonPagedPool,
                                  sizeof(NDIS6_NBL_BLOCK) +
                                  (ContextTotal ? sizeof(NET_BUFFER_LIST_CONTEXT) + ContextTotal : 0),
                                  Pool->Parameters.PoolTag ? Pool->Parameters.PoolTag : NDIS6_TAG);
    if (!Block)
        return NULL;

    RtlZeroMemory(Block, sizeof(NDIS6_NBL_BLOCK));

    if (ContextTotal)
    {
        /* Used context data sits at the end, the backfill grows towards the start */
        Context = (PNET_BUFFER_LIST_CONTEXT)(Block + 1);
        Context->Next = NULL;
        Context->Size = (USHORT)ContextTotal;
        Context->Offset = (USHORT)(ContextTotal - Used);
        RtlZeroMemory(Context->ContextData, ContextTotal);
        Block->Nbl.Context = Context;
    }

    Ndis6SetNetBufferMdl(&Block->Nb, MdlChain, DataOffset, DataLength);
    Block->Nb.NdisPoolHandle = Pool;

    Block->Nbl.FirstNetBuffer = &Block->Nb;
    Block->Nbl.NdisPoolHandle = Pool;
    *((PUCHAR)&NET_BUFFER_LIST_INFO(&Block->Nbl, NetBufferListProtocolId)) =
        Pool->Parameters.ProtocolId;

    InterlockedIncrement(&Pool->Outstanding);

    return &Block->Nbl;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisFreeNetBufferList(
    IN PNET_BUFFER_LIST NetBufferList)
{
    PNDIS6_NBL_BLOCK Block = CONTAINING_RECORD(NetBufferList, NDIS6_NBL_BLOCK, Nbl);
    PNDIS6_NBL_POOL Pool = NetBufferList->NdisPoolHandle;

    ASSERT(Pool->Signature == NDIS6_POOL_SIG);

    /* Only the NET_BUFFER allocated with the NBL may still be attached */
    ASSERT(NetBufferList->FirstNetBuffer == NULL ||
           (NetBufferList->FirstNetBuffer == &Block->Nb && Block->Nb.Next == NULL));

    InterlockedDecrement(&Pool->Outstanding);
    ExFreePool(Block);
}

/* ------------------------------------------------------------------------- */
/* Timer objects                                                             */
/* ------------------------------------------------------------------------- */

typedef struct _NDIS6_TIMER {
    ULONG Signature;
    KTIMER Timer;
    KDPC Dpc;
    PNDIS_TIMER_FUNCTION TimerFunction;
    PVOID FunctionContext;
} NDIS6_TIMER, *PNDIS6_TIMER;

static
VOID
NTAPI
Ndis6TimerDpc(
    PKDPC Dpc,
    PVOID DeferredContext,
    PVOID SystemArgument1,
    PVOID SystemArgument2)
{
    PNDIS6_TIMER Timer = DeferredContext;

    /* NDIS_TIMER_FUNCTION(SystemSpecific1, FunctionContext, SystemSpecific2, SystemSpecific3) */
    Timer->TimerFunction(NULL, Timer->FunctionContext, NULL, NULL);
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisAllocateTimerObject(
    IN NDIS_HANDLE NdisHandle,
    IN PNDIS_TIMER_CHARACTERISTICS TimerCharacteristics,
    OUT PNDIS_HANDLE pTimerObject)
{
    PNDIS6_TIMER Timer;

    UNREFERENCED_PARAMETER(NdisHandle);

    if (!Ndis6CheckHeader(&TimerCharacteristics->Header,
                          NDIS_OBJECT_TYPE_TIMER_CHARACTERISTICS,
                          NDIS_TIMER_CHARACTERISTICS_REVISION_1,
                          NDIS_SIZEOF_TIMER_CHARACTERISTICS_REVISION_1) ||
        !TimerCharacteristics->TimerFunction)
    {
        return NDIS_STATUS_INVALID_PARAMETER;
    }

    Timer = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Timer),
                                  TimerCharacteristics->AllocationTag ?
                                  TimerCharacteristics->AllocationTag : NDIS6_TAG);
    if (!Timer)
        return NDIS_STATUS_RESOURCES;

    Timer->Signature = NDIS6_TIMER_SIG;
    Timer->TimerFunction = TimerCharacteristics->TimerFunction;
    Timer->FunctionContext = TimerCharacteristics->FunctionContext;
    KeInitializeTimer(&Timer->Timer);
    KeInitializeDpc(&Timer->Dpc, Ndis6TimerDpc, Timer);

    *pTimerObject = Timer;
    return NDIS_STATUS_SUCCESS;
}

/*
 * @implemented
 */
BOOLEAN
EXPORT
NdisSetTimerObject(
    IN NDIS_HANDLE TimerObject,
    IN LARGE_INTEGER DueTime,
    IN LONG MillisecondsPeriod,
    IN PVOID FunctionContext)
{
    PNDIS6_TIMER Timer = TimerObject;

    ASSERT(Timer->Signature == NDIS6_TIMER_SIG);

    /* A non-NULL FunctionContext replaces the one given at allocation */
    if (FunctionContext)
        Timer->FunctionContext = FunctionContext;

    /* TRUE if the timer was already in the queue (and is reset) */
    return KeSetTimerEx(&Timer->Timer, DueTime, MillisecondsPeriod, &Timer->Dpc);
}

/*
 * @implemented
 */
BOOLEAN
EXPORT
NdisCancelTimerObject(
    IN NDIS_HANDLE TimerObject)
{
    PNDIS6_TIMER Timer = TimerObject;

    ASSERT(Timer->Signature == NDIS6_TIMER_SIG);

    return KeCancelTimer(&Timer->Timer);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisFreeTimerObject(
    IN NDIS_HANDLE TimerObject)
{
    PNDIS6_TIMER Timer = TimerObject;

    ASSERT(Timer->Signature == NDIS6_TIMER_SIG);

    KeCancelTimer(&Timer->Timer);

    /* Do not free the memory under a DPC that is still running it */
    if (KeGetCurrentIrql() < DISPATCH_LEVEL)
        KeFlushQueuedDpcs();

    Timer->Signature = 0;
    ExFreePool(Timer);
}

/* ------------------------------------------------------------------------- */
/* I/O work items                                                            */
/* ------------------------------------------------------------------------- */

typedef struct _NDIS6_IO_WORKITEM {
    ULONG Signature;
    PIO_WORKITEM IoWorkItem;
    NDIS_IO_WORKITEM_ROUTINE Routine;
    PVOID Context;
} NDIS6_IO_WORKITEM, *PNDIS6_IO_WORKITEM;

static
VOID
NTAPI
Ndis6IoWorkItemRoutine(
    PDEVICE_OBJECT DeviceObject,
    PVOID Context)
{
    PNDIS6_IO_WORKITEM WorkItem = Context;

    UNREFERENCED_PARAMETER(DeviceObject);

    /* The routine may free the work item, so nothing is touched afterwards */
    WorkItem->Routine(WorkItem->Context, WorkItem);
}

/*
 * @implemented
 */
NDIS_HANDLE
EXPORT
NdisAllocateIoWorkItem(
    IN NDIS_HANDLE NdisObjectHandle)
{
    PNDIS6_IO_WORKITEM WorkItem;
    PDEVICE_OBJECT DeviceObject = Ndis6HandleToDeviceObject(NdisObjectHandle);

    if (!DeviceObject)
    {
        NDIS_DbgPrint(MIN_TRACE, ("No device object for handle %p\n", NdisObjectHandle));
        return NULL;
    }

    WorkItem = ExAllocatePoolWithTag(NonPagedPool, sizeof(*WorkItem), NDIS6_TAG);
    if (!WorkItem)
        return NULL;

    WorkItem->IoWorkItem = IoAllocateWorkItem(DeviceObject);
    if (!WorkItem->IoWorkItem)
    {
        ExFreePool(WorkItem);
        return NULL;
    }

    WorkItem->Signature = NDIS6_WI_SIG;
    WorkItem->Routine = NULL;
    WorkItem->Context = NULL;
    return WorkItem;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisQueueIoWorkItem(
    IN NDIS_HANDLE NdisIoWorkItemHandle,
    IN NDIS_IO_WORKITEM_ROUTINE Routine,
    IN PVOID WorkItemContext)
{
    PNDIS6_IO_WORKITEM WorkItem = NdisIoWorkItemHandle;

    ASSERT(WorkItem->Signature == NDIS6_WI_SIG);

    WorkItem->Routine = Routine;
    WorkItem->Context = WorkItemContext;
    IoQueueWorkItem(WorkItem->IoWorkItem, Ndis6IoWorkItemRoutine, DelayedWorkQueue, WorkItem);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisFreeIoWorkItem(
    IN NDIS_HANDLE NdisIoWorkItemHandle)
{
    PNDIS6_IO_WORKITEM WorkItem = NdisIoWorkItemHandle;

    ASSERT(WorkItem->Signature == NDIS6_WI_SIG);

    WorkItem->Signature = 0;
    IoFreeWorkItem(WorkItem->IoWorkItem);
    ExFreePool(WorkItem);
}

/* ------------------------------------------------------------------------- */
/* Processor information                                                     */
/* ------------------------------------------------------------------------- */

typedef struct _NDIS6_CPU_TOPOLOGY {
    ULONG ApicId;
    ULONG ThreadsPerPackage;
    ULONG CoresPerPackage;
} NDIS6_CPU_TOPOLOGY;

static
VOID
Ndis6QueryCpuTopology(
    NDIS_PROCESSOR_VENDOR Vendor,
    NDIS6_CPU_TOPOLOGY *Topology)
{
#if defined(_M_IX86) || defined(_M_AMD64)
    INT Regs[4];
    ULONG MaxLeaf;

    __cpuid(Regs, 0);
    MaxLeaf = Regs[0];

    __cpuid(Regs, 1);
    Topology->ApicId = ((ULONG)Regs[1] >> 24) & 0xFF;
    /* EDX.HTT: EBX[23:16] is the number of logical processors in the package */
    Topology->ThreadsPerPackage = (Regs[3] & (1 << 28)) ? (((ULONG)Regs[1] >> 16) & 0xFF) : 1;
    if (Topology->ThreadsPerPackage == 0)
        Topology->ThreadsPerPackage = 1;

    Topology->CoresPerPackage = 1;
    if (Vendor == NdisProcessorVendorGenuinIntel && MaxLeaf >= 4)
    {
        __cpuidex(Regs, 4, 0);
        if (Regs[0] & 0x1F)
            Topology->CoresPerPackage = (((ULONG)Regs[0] >> 26) & 0x3F) + 1;
    }
    else if (Vendor == NdisProcessorVendorAuthenticAMD)
    {
        __cpuid(Regs, 0x80000000);
        if ((ULONG)Regs[0] >= 0x80000008)
        {
            __cpuid(Regs, 0x80000008);
            Topology->CoresPerPackage = ((ULONG)Regs[2] & 0xFF) + 1;
        }
    }
    else if (Topology->ThreadsPerPackage > 1)
    {
        Topology->CoresPerPackage = Topology->ThreadsPerPackage;
    }

    if (Topology->CoresPerPackage > Topology->ThreadsPerPackage)
        Topology->CoresPerPackage = Topology->ThreadsPerPackage;
#else
    Topology->ApicId = KeGetCurrentProcessorNumber();
    Topology->ThreadsPerPackage = 1;
    Topology->CoresPerPackage = 1;
#endif
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisGetProcessorInformation(
    IN OUT PNDIS_SYSTEM_PROCESSOR_INFO SystemProcessorInfo)
{
    NDIS6_CPU_TOPOLOGY Topology;
    NDIS_PROCESSOR_VENDOR Vendor = NdisProcessorVendorUnknown;
    ULONG Count, i, j, ThreadsPerCore, MaxPackage = 0, MaxCoreInPackage = 0;
    ULONG PackageIds[MAXIMUM_PROCESSORS];
    ULONG CoreIds[MAXIMUM_PROCESSORS];
    ULONG Packages = 0, Cores = 0;
#if defined(_M_IX86) || defined(_M_AMD64)
    INT Regs[4];
#endif

    PAGED_CODE();

    if (!Ndis6CheckHeader(&SystemProcessorInfo->Header,
                          NDIS_OBJECT_TYPE_DEFAULT,
                          NDIS_SYSTEM_PROCESSOR_INFO_REVISION_1,
                          NDIS_SIZEOF_SYSTEM_PROCESSOR_INFO_REVISION_1))
    {
        return NDIS_STATUS_INVALID_PARAMETER;
    }

#if defined(_M_IX86) || defined(_M_AMD64)
    __cpuid(Regs, 0);
    if (Regs[1] == 0x756E6547 && Regs[3] == 0x49656E69 && Regs[2] == 0x6C65746E)
        Vendor = NdisProcessorVendorGenuinIntel;       /* "GenuineIntel" */
    else if (Regs[1] == 0x68747541 && Regs[3] == 0x69746E65 && Regs[2] == 0x444D4163)
        Vendor = NdisProcessorVendorAuthenticAMD;      /* "AuthenticAMD" */
#endif

    Count = (ULONG)KeNumberProcessors;
    if (Count > MAXIMUM_PROC_PER_GROUP)
        Count = MAXIMUM_PROC_PER_GROUP;

    /* Initial APIC id of each processor, read on that processor */
    for (i = 0; i < Count; i++)
    {
        KeSetSystemAffinityThread((KAFFINITY)1 << i);
        Ndis6QueryCpuTopology(Vendor, &Topology);

        ThreadsPerCore = Topology.ThreadsPerPackage / Topology.CoresPerPackage;
        if (ThreadsPerCore == 0)
            ThreadsPerCore = 1;

        PackageIds[i] = Topology.ApicId / Topology.ThreadsPerPackage;
        CoreIds[i] = (Topology.ApicId % Topology.ThreadsPerPackage) / ThreadsPerCore;

        SystemProcessorInfo->CpuInfo[i].CpuNumber = i;
        SystemProcessorInfo->CpuInfo[i].PhysicalPackageId = PackageIds[i];
        SystemProcessorInfo->CpuInfo[i].CoreId = CoreIds[i];
        SystemProcessorInfo->CpuInfo[i].HyperThreadID = Topology.ApicId % ThreadsPerCore;
    }
    KeRevertToUserAffinityThread();

    /* Count the distinct packages and the distinct (package, core) pairs */
    for (i = 0; i < Count; i++)
    {
        for (j = 0; j < i; j++)
            if (PackageIds[j] == PackageIds[i])
                break;
        if (j == i)
            Packages++;

        for (j = 0; j < i; j++)
            if (PackageIds[j] == PackageIds[i] && CoreIds[j] == CoreIds[i])
                break;
        if (j == i)
            Cores++;

        if (PackageIds[i] > MaxPackage)
            MaxPackage = PackageIds[i];
        if (CoreIds[i] > MaxCoreInPackage)
            MaxCoreInPackage = CoreIds[i];
    }

    SystemProcessorInfo->Flags = 0;
    SystemProcessorInfo->ProcessorVendor = Vendor;
    SystemProcessorInfo->NumPhysicalPackages = Packages;
    SystemProcessorInfo->NumCores = Cores;
    SystemProcessorInfo->NumCoresPerPhysicalPackage = Packages ? (Cores + Packages - 1) / Packages : 0;
    SystemProcessorInfo->MaxHyperThreadingCpusPerCore = Cores ? (Count + Cores - 1) / Cores : 1;
    SystemProcessorInfo->RssBaseCpu = 0;
    SystemProcessorInfo->RssCpuCount = Count;
    SystemProcessorInfo->RssProcessors = NULL;

    NDIS_DbgPrint(MID_TRACE, ("%lu CPUs, %lu packages, %lu cores, vendor %d\n",
                              Count, Packages, Cores, Vendor));

    return NDIS_STATUS_SUCCESS;
}

/* ------------------------------------------------------------------------- */
/* Miniport driver registration                                              */
/* ------------------------------------------------------------------------- */

static
VOID
NTAPI
Ndis6DriverUnload(
    PDRIVER_OBJECT DriverObject)
{
    PNDIS_M_DRIVER_BLOCK *MiniportPtr;

    MiniportPtr = IoGetDriverObjectExtension(DriverObject, (PVOID)'NMID');
    if (MiniportPtr && *MiniportPtr && (*MiniportPtr)->Ndis6.Chars.UnloadHandler)
    {
        /* MiniportDriverUnload calls NdisMDeregisterMiniportDriver */
        (*MiniportPtr)->Ndis6.Chars.UnloadHandler(DriverObject);
    }
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMRegisterMiniportDriver(
    IN PDRIVER_OBJECT DriverObject,
    IN PUNICODE_STRING RegistryPath,
    IN NDIS_HANDLE MiniportDriverContext,
    IN PNDIS_MINIPORT_DRIVER_CHARACTERISTICS MiniportDriverCharacteristics,
    OUT PNDIS_HANDLE NdisMiniportDriverHandle)
{
    PNDIS_MINIPORT_DRIVER_CHARACTERISTICS Chars = MiniportDriverCharacteristics;
    PNDIS_M_DRIVER_BLOCK Miniport;
    PNDIS_M_DRIVER_BLOCK *MiniportPtr;
    NDIS_HANDLE WrapperHandle;
    NDIS_STATUS Status;
    ULONG CopySize;
    ULONG i;

    PAGED_CODE();

    *NdisMiniportDriverHandle = NULL;

    if (!Ndis6CheckHeader(&Chars->Header,
                          NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS,
                          NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1,
                          NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1))
    {
        NDIS_DbgPrint(MIN_TRACE, ("Bad NDIS_MINIPORT_DRIVER_CHARACTERISTICS header\n"));
        return NDIS_STATUS_BAD_CHARACTERISTICS;
    }

    if (Chars->MajorNdisVersion != 6 ||
        (Chars->MinorNdisVersion != 0 && Chars->MinorNdisVersion != 1 &&
         Chars->MinorNdisVersion != 20))
    {
        NDIS_DbgPrint(MIN_TRACE, ("Unsupported NDIS version %u.%u\n",
                                  Chars->MajorNdisVersion, Chars->MinorNdisVersion));
        return NDIS_STATUS_BAD_VERSION;
    }

    /* The handlers NDIS calls unconditionally */
    if (!Chars->InitializeHandlerEx || !Chars->HaltHandlerEx || !Chars->PauseHandler ||
        !Chars->RestartHandler || !Chars->OidRequestHandler ||
        !Chars->SendNetBufferListsHandler || !Chars->ReturnNetBufferListsHandler ||
        !Chars->CancelSendHandler || !Chars->ShutdownHandlerEx ||
        !Chars->CancelOidRequestHandler || !Chars->DevicePnPEventNotifyHandler)
    {
        NDIS_DbgPrint(MIN_TRACE, ("Mandatory NDIS 6 miniport handler missing\n"));
        return NDIS_STATUS_BAD_CHARACTERISTICS;
    }

    if (Chars->Flags & NDIS_INTERMEDIATE_DRIVER)
    {
        /* NdisIMInitializeDeviceInstanceEx and friends do not exist here */
        NDIS_DbgPrint(MIN_TRACE, ("NDIS 6 intermediate drivers are not supported\n"));
        return NDIS_STATUS_NOT_SUPPORTED;
    }

    NdisInitializeWrapper(&WrapperHandle, DriverObject, RegistryPath, NULL);
    Miniport = WrapperHandle;
    if (!Miniport)
        return NDIS_STATUS_RESOURCES;

    Miniport->Ndis6.IsNdis6 = TRUE;
    Miniport->Ndis6.MiniportDriverContext = MiniportDriverContext;
    CopySize = min(Chars->Header.Size, sizeof(Miniport->Ndis6.Chars));
    RtlCopyMemory(&Miniport->Ndis6.Chars, Chars, CopySize);
    if (Chars->MinorNdisVersion < 1 || Chars->Header.Revision < 2)
    {
        /* NDIS 6.0: the direct OID handlers do not exist in the caller's structure */
        RtlZeroMemory((PUCHAR)&Miniport->Ndis6.Chars + NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1,
                      sizeof(Miniport->Ndis6.Chars) - NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1);
    }

    Status = IoAllocateDriverObjectExtension(DriverObject, (PVOID)'NMID',
                                             sizeof(PNDIS_M_DRIVER_BLOCK), (PVOID*)&MiniportPtr);
    if (!NT_SUCCESS(Status))
    {
        NDIS_DbgPrint(MIN_TRACE, ("Can't allocate driver object extension.\n"));
        NdisMDeregisterMiniportDriver(Miniport);
        return NDIS_STATUS_RESOURCES;
    }
    *MiniportPtr = Miniport;

    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++)
        DriverObject->MajorFunction[i] = NdisGenericIrpHandler;

    DriverObject->DriverExtension->AddDevice = NdisIAddDevice;
    DriverObject->DriverUnload = Ndis6DriverUnload;

    NDIS_DbgPrint(MIN_TRACE, ("NDIS %u.%u miniport driver %wZ (driver version %u.%u)\n",
                              Chars->MajorNdisVersion, Chars->MinorNdisVersion,
                              Miniport->RegistryPath,
                              Chars->MajorDriverVersion, Chars->MinorDriverVersion));

    /* MiniportSetOptions registers the optional handlers (NdisSetOptionalHandlers) */
    if (Chars->SetOptionsHandler)
    {
        Status = Chars->SetOptionsHandler(Miniport, MiniportDriverContext);
        if (Status != NDIS_STATUS_SUCCESS)
        {
            NDIS_DbgPrint(MIN_TRACE, ("MiniportSetOptions failed (0x%lx)\n", Status));
            *MiniportPtr = NULL;
            DriverObject->DriverExtension->AddDevice = NULL;
            DriverObject->DriverUnload = NULL;
            NdisMDeregisterMiniportDriver(Miniport);
            return Status;
        }
    }

    *NdisMiniportDriverHandle = Miniport;
    return NDIS_STATUS_SUCCESS;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMDeregisterMiniportDriver(
    IN NDIS_HANDLE NdisMiniportDriverHandle)
{
    PNDIS_M_DRIVER_BLOCK Miniport = NdisMiniportDriverHandle;
    PNDIS_M_DRIVER_BLOCK *MiniportPtr;

    PAGED_CODE();

    if (!MiniLookupDriverHandle(Miniport))
    {
        NDIS_DbgPrint(MIN_TRACE, ("Unknown miniport driver handle %p\n", Miniport));
        return;
    }

    ASSERT(IsListEmpty(&Miniport->DeviceList));

    MiniportPtr = IoGetDriverObjectExtension(Miniport->DriverObject, (PVOID)'NMID');
    if (MiniportPtr && *MiniportPtr == Miniport)
        *MiniportPtr = NULL;

    ExInterlockedRemoveEntryList(&Miniport->ListEntry, &MiniportListLock);

    ExFreePool(Miniport->RegistryPath->Buffer);
    ExFreePool(Miniport->RegistryPath);
    ExFreePool(Miniport);
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisSetOptionalHandlers(
    IN NDIS_HANDLE NdisHandle,
    IN PNDIS_DRIVER_OPTIONAL_HANDLERS OptionalHandlers)
{
    PNDIS_M_DRIVER_BLOCK Miniport = MiniLookupDriverHandle(NdisHandle);
    PNDIS_MINIPORT_PNP_CHARACTERISTICS PnpChars;

    PAGED_CODE();

    if (!Miniport || !Miniport->Ndis6.IsNdis6 || !OptionalHandlers)
        return NDIS_STATUS_INVALID_PARAMETER;

    switch (OptionalHandlers->Header.Type)
    {
        case NDIS_OBJECT_TYPE_MINIPORT_PNP_CHARACTERISTICS:
            PnpChars = (PNDIS_MINIPORT_PNP_CHARACTERISTICS)OptionalHandlers;
            if (!Ndis6CheckHeader(&PnpChars->Header,
                                  NDIS_OBJECT_TYPE_MINIPORT_PNP_CHARACTERISTICS,
                                  NDIS_MINIPORT_PNP_CHARACTERISTICS_REVISION_1,
                                  NDIS_SIZEOF_MINIPORT_PNP_CHARACTERISTICS_REVISION_1))
            {
                return NDIS_STATUS_INVALID_PARAMETER;
            }

            if (PnpChars->MiniportStartDeviceHandler)
            {
                /* Not wired into IRP_MN_START_DEVICE: refuse instead of never calling it */
                NDIS_DbgPrint(MIN_TRACE, ("MiniportStartDevice is not supported\n"));
                return NDIS_STATUS_NOT_SUPPORTED;
            }

            Miniport->Ndis6.PnpChars = *PnpChars;
            Miniport->Ndis6.HasPnpCharacteristics = TRUE;
            NDIS_DbgPrint(MID_TRACE, ("PnP characteristics: AddDevice %p RemoveDevice %p Filter %p\n",
                                      PnpChars->MiniportAddDeviceHandler,
                                      PnpChars->MiniportRemoveDeviceHandler,
                                      PnpChars->MiniportFilterResourceRequirementsHandler));
            return NDIS_STATUS_SUCCESS;

        default:
            /* TCP chimney, CoNDIS, ... are not implemented */
            NDIS_DbgPrint(MIN_TRACE, ("Optional handlers of type 0x%x are not supported\n",
                                      OptionalHandlers->Header.Type));
            return NDIS_STATUS_NOT_SUPPORTED;
    }
}

/* ------------------------------------------------------------------------- */
/* Configuration                                                             */
/* ------------------------------------------------------------------------- */

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisOpenConfigurationEx(
    IN PNDIS_CONFIGURATION_OBJECT ConfigObject,
    OUT PNDIS_HANDLE ConfigurationHandle)
{
    PNDIS_M_DRIVER_BLOCK Miniport;
    PLOGICAL_ADAPTER Adapter;
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING Parameters = RTL_CONSTANT_STRING(L"Parameters");
    HANDLE ServiceKey, Key;
    NTSTATUS Status;

    PAGED_CODE();

    *ConfigurationHandle = NULL;

    if (!Ndis6CheckHeader(&ConfigObject->Header,
                          NDIS_OBJECT_TYPE_CONFIGURATION_OBJECT,
                          NDIS_CONFIGURATION_OBJECT_REVISION_1,
                          NDIS_SIZEOF_CONFIGURATION_OBJECT_REVISION_1))
    {
        return NDIS_STATUS_INVALID_PARAMETER;
    }

    if (ConfigObject->Flags & NDIS_CONFIG_FLAG_FILTER_INSTANCE_CONFIGURATION)
    {
        /* There are no NDIS 6 filter modules */
        return NDIS_STATUS_NOT_SUPPORTED;
    }

    Miniport = MiniLookupDriverHandle(ConfigObject->NdisHandle);
    if (Miniport)
    {
        /* Driver handle: HKLM\...\Services\<driver>\Parameters */
        InitializeObjectAttributes(&ObjectAttributes, Miniport->RegistryPath,
                                   OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
        Status = ZwOpenKey(&ServiceKey, KEY_READ, &ObjectAttributes);
        if (!NT_SUCCESS(Status))
            return NDIS_STATUS_FAILURE;

        InitializeObjectAttributes(&ObjectAttributes, &Parameters,
                                   OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, ServiceKey, NULL);
        Status = ZwCreateKey(&Key, KEY_ALL_ACCESS, &ObjectAttributes, 0, NULL,
                             REG_OPTION_NON_VOLATILE, NULL);
        ZwClose(ServiceKey);
    }
    else
    {
        /* Miniport adapter handle: the driver (instance) key of the adapter */
        Adapter = ConfigObject->NdisHandle;
        Status = IoOpenDeviceRegistryKey(Adapter->NdisMiniportBlock.PhysicalDeviceObject,
                                         PLUGPLAY_REGKEY_DRIVER, KEY_ALL_ACCESS, &Key);
    }

    if (!NT_SUCCESS(Status))
    {
        NDIS_DbgPrint(MIN_TRACE, ("Failed to open the configuration key (0x%lx)\n", Status));
        return NDIS_STATUS_FAILURE;
    }

    return NdisIOpenConfigurationFromKey(Key, ConfigurationHandle);
}

/* ------------------------------------------------------------------------- */
/* Attributes                                                                */
/* ------------------------------------------------------------------------- */

static
ULONG
Ndis6TranslateAttributeFlags(
    ULONG Flags)
{
    ULONG Ndis5Flags = NDIS_ATTRIBUTE_DESERIALIZE;   /* every NDIS 6 miniport is */

    if (Flags & NDIS_MINIPORT_ATTRIBUTES_BUS_MASTER)
        Ndis5Flags |= NDIS_ATTRIBUTE_BUS_MASTER;
    if (Flags & NDIS_MINIPORT_ATTRIBUTES_NO_HALT_ON_SUSPEND)
        Ndis5Flags |= NDIS_ATTRIBUTE_NO_HALT_ON_SUSPEND;
    if (Flags & NDIS_MINIPORT_ATTRIBUTES_SURPRISE_REMOVE_OK)
        Ndis5Flags |= NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK;
    if (Flags & NDIS_MINIPORT_ATTRIBUTES_NOT_CO_NDIS)
        Ndis5Flags |= NDIS_ATTRIBUTE_NOT_CO_NDIS;
    if (Flags & NDIS_MINIPORT_ATTRIBUTES_DO_NOT_BIND_TO_ALL_CO)
        Ndis5Flags |= NDIS_ATTRIBUTE_DO_NOT_BIND_TO_ALL_CO;

    return Ndis5Flags;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMSetMiniportAttributes(
    IN NDIS_HANDLE NdisMiniportHandle,
    IN PNDIS_MINIPORT_ADAPTER_ATTRIBUTES MiniportAttributes)
{
    PLOGICAL_ADAPTER Adapter = NdisMiniportHandle;
    PNDIS6_ADAPTER A6 = &Adapter->Ndis6;
    PNDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES Reg;
    PNDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES Gen;
    PNDIS_OID OidList;
    ULONG Size;

    PAGED_CODE();

    switch (MiniportAttributes->Header.Type)
    {
        case NDIS_OBJECT_TYPE_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES:
            if (!Ndis6CheckHeader(&MiniportAttributes->Header,
                                  NDIS_OBJECT_TYPE_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES,
                                  NDIS_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES_REVISION_1,
                                  NDIS_SIZEOF_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES_REVISION_1) ||
                Adapter->NdisMiniportBlock.PnPDeviceState != NdisPnPDeviceAdded)
            {
                return NDIS_STATUS_INVALID_PARAMETER;
            }
            A6->MiniportAddDeviceContext =
                MiniportAttributes->AddDeviceRegistrationAttributes.MiniportAddDeviceContext;
            return NDIS_STATUS_SUCCESS;

        case NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES:
            Reg = &MiniportAttributes->RegistrationAttributes;
            if (!Ndis6CheckHeader(&Reg->Header,
                                  NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES,
                                  NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1,
                                  NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1) ||
                A6->State != Ndis6StateInitializing)
            {
                return NDIS_STATUS_INVALID_PARAMETER;
            }

            Adapter->NdisMiniportBlock.MiniportAdapterContext = Reg->MiniportAdapterContext;
            Adapter->NdisMiniportBlock.Flags = Ndis6TranslateAttributeFlags(Reg->AttributeFlags);
            Adapter->NdisMiniportBlock.AdapterType = Reg->InterfaceType;
            if (Reg->CheckForHangTimeInSeconds > 0)
                Adapter->NdisMiniportBlock.CheckForHangSeconds = (USHORT)Reg->CheckForHangTimeInSeconds;
            A6->RegistrationAttributesSet = TRUE;

            NDIS_DbgPrint(MID_TRACE, ("Registration attributes: context %p flags 0x%lx hang %u s\n",
                                      Reg->MiniportAdapterContext, Reg->AttributeFlags,
                                      Reg->CheckForHangTimeInSeconds));
            return NDIS_STATUS_SUCCESS;

        case NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES:
            Gen = &MiniportAttributes->GeneralAttributes;
            if (!Ndis6CheckHeader(&Gen->Header,
                                  NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES,
                                  NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_1,
                                  NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_1) ||
                !A6->RegistrationAttributesSet || A6->State != Ndis6StateInitializing ||
                Gen->MacAddressLength > NDIS_MAX_PHYS_ADDRESS_LENGTH)
            {
                return NDIS_STATUS_INVALID_PARAMETER;
            }

            /* Deep copy: the miniport may free its own copy after MiniportInitializeEx */
            OidList = NULL;
            if (Gen->SupportedOidList && Gen->SupportedOidListLength)
            {
                OidList = ExAllocatePoolWithTag(NonPagedPool, Gen->SupportedOidListLength, NDIS6_TAG);
                if (!OidList)
                    return NDIS_STATUS_RESOURCES;
                RtlCopyMemory(OidList, Gen->SupportedOidList, Gen->SupportedOidListLength);
            }
            if (A6->SupportedOidList)
                ExFreePool(A6->SupportedOidList);
            A6->SupportedOidList = OidList;
            A6->SupportedOidListLength = OidList ? Gen->SupportedOidListLength : 0;

            Size = min(Gen->Header.Size, sizeof(A6->General));
            RtlZeroMemory(&A6->General, sizeof(A6->General));
            RtlCopyMemory(&A6->General, Gen, Size);
            A6->General.SupportedOidList = NULL;
            A6->General.RecvScaleCapabilities = NULL;
            A6->General.PowerManagementCapabilities = NULL;
#if NDIS_SUPPORT_NDIS620
            A6->General.PowerManagementCapabilitiesEx = NULL;
#endif
            if (Gen->PowerManagementCapabilities)
            {
                A6->PmCapabilities = *Gen->PowerManagementCapabilities;
                A6->HasPmCapabilities = TRUE;
            }

            A6->LinkState.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
            A6->LinkState.Header.Revision = NDIS_LINK_STATE_REVISION_1;
            A6->LinkState.Header.Size = NDIS_SIZEOF_LINK_STATE_REVISION_1;
            A6->LinkState.MediaConnectState = Gen->MediaConnectState;
            A6->LinkState.MediaDuplexState = Gen->MediaDuplexState;
            A6->LinkState.XmitLinkSpeed = Gen->XmitLinkSpeed;
            A6->LinkState.RcvLinkSpeed = Gen->RcvLinkSpeed;
            A6->LinkState.PauseFunctions = NdisPauseFunctionsUnknown;
            A6->LinkState.AutoNegotiationFlags = Gen->AutoNegotiationFlags;
            A6->CurrentLookahead = Gen->LookaheadSize;
            A6->GeneralAttributesSet = TRUE;

            NDIS_DbgPrint(MIN_TRACE, ("General attributes: media %d mtu %lu mac %02x:%02x:%02x:%02x:%02x:%02x link %d\n",
                                      Gen->MediaType, Gen->MtuSize,
                                      Gen->CurrentMacAddress[0], Gen->CurrentMacAddress[1],
                                      Gen->CurrentMacAddress[2], Gen->CurrentMacAddress[3],
                                      Gen->CurrentMacAddress[4], Gen->CurrentMacAddress[5],
                                      Gen->MediaConnectState));
            return NDIS_STATUS_SUCCESS;

        case NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES:
            if (!Ndis6CheckHeader(&MiniportAttributes->Header,
                                  NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES,
                                  NDIS_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES_REVISION_1,
                                  NDIS_SIZEOF_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES_REVISION_1) ||
                A6->State != Ndis6StateInitializing)
            {
                return NDIS_STATUS_INVALID_PARAMETER;
            }
            /*
             * Accepted. The NDIS 5 protocols bound to the adapter never ask for an
             * offload in the NET_BUFFER_LIST info, so the miniport sends what it gets
             * and the transport computes its own checksums.
             */
            return NDIS_STATUS_SUCCESS;

        default:
            /* Native 802.11 and later attribute types are not implemented */
            NDIS_DbgPrint(MIN_TRACE, ("Attributes of type 0x%x are not supported\n",
                                      MiniportAttributes->Header.Type));
            return NDIS_STATUS_INVALID_PARAMETER;
    }
}

/* ------------------------------------------------------------------------- */
/* Bus data                                                                  */
/* ------------------------------------------------------------------------- */

/*
 * @implemented
 */
ULONG
EXPORT
NdisMGetBusData(
    IN NDIS_HANDLE NdisMiniportHandle,
    IN ULONG WhichSpace,
    IN ULONG Offset,
    OUT PVOID Buffer,
    IN ULONG Length)
{
    PLOGICAL_ADAPTER Adapter = NdisMiniportHandle;

    if (Adapter->BusInterface.GetBusData)
    {
        return Adapter->BusInterface.GetBusData(Adapter->BusInterface.Context,
                                                WhichSpace, Buffer, Offset, Length);
    }

    if (WhichSpace == PCI_WHICHSPACE_CONFIG &&
        Adapter->NdisMiniportBlock.BusType == NdisInterfacePci)
    {
        return HalGetBusDataByOffset(PCIConfiguration,
                                     Adapter->NdisMiniportBlock.BusNumber,
                                     Adapter->NdisMiniportBlock.SlotNumber,
                                     Buffer, Offset, Length);
    }

    return 0;
}

/*
 * @implemented
 */
ULONG
EXPORT
NdisMSetBusData(
    IN NDIS_HANDLE NdisMiniportHandle,
    IN ULONG WhichSpace,
    IN ULONG Offset,
    IN PVOID Buffer,
    IN ULONG Length)
{
    PLOGICAL_ADAPTER Adapter = NdisMiniportHandle;

    if (Adapter->BusInterface.SetBusData)
    {
        return Adapter->BusInterface.SetBusData(Adapter->BusInterface.Context,
                                                WhichSpace, Buffer, Offset, Length);
    }

    if (WhichSpace == PCI_WHICHSPACE_CONFIG &&
        Adapter->NdisMiniportBlock.BusType == NdisInterfacePci)
    {
        return HalSetBusDataByOffset(PCIConfiguration,
                                     Adapter->NdisMiniportBlock.BusNumber,
                                     Adapter->NdisMiniportBlock.SlotNumber,
                                     Buffer, Offset, Length);
    }

    return 0;
}

/* ------------------------------------------------------------------------- */
/* Interrupts                                                                */
/* ------------------------------------------------------------------------- */

static
VOID
NTAPI
Ndis6InterruptDpc(
    PKDPC Dpc,
    PVOID DeferredContext,
    PVOID SystemArgument1,
    PVOID SystemArgument2)
{
    PNDIS6_INTERRUPT Interrupt = DeferredContext;
    PLOGICAL_ADAPTER Adapter = Interrupt->Adapter;
#if NDIS_SUPPORT_NDIS620
    NDIS_RECEIVE_THROTTLE_PARAMETERS Throttle;
#endif
    PVOID Reserved1 = NULL;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument2);

#if NDIS_SUPPORT_NDIS620
    if (Adapter->NdisMiniportBlock.DriverHandle->Ndis6.Chars.MinorNdisVersion >= 20)
    {
        /* NDIS 6.20 miniports read the receive throttle from NdisReserved1 */
        Throttle.MaxNblsToIndicate = NDIS_INDICATE_ALL_NBLS;
        Throttle.MoreNblsPending = 0;
        Reserved1 = &Throttle;
    }
#endif

    Interrupt->Chars.InterruptDpcHandler(Interrupt->MiniportInterruptContext,
                                         SystemArgument1, Reserved1, NULL);

#if NDIS_SUPPORT_NDIS620
    if (Reserved1 && Throttle.MoreNblsPending)
    {
        /* The miniport has more to indicate: run the DPC again */
        if (KeInsertQueueDpc(Dpc, SystemArgument1, NULL))
            InterlockedIncrement(&Interrupt->DpcsInFlight);
    }
#endif

    InterlockedDecrement(&Interrupt->DpcsInFlight);
}

static
BOOLEAN
NTAPI
Ndis6InterruptService(
    PKINTERRUPT InterruptObject,
    PVOID ServiceContext)
{
    PNDIS6_INTERRUPT Interrupt = ServiceContext;
    BOOLEAN QueueDpc = FALSE;
    ULONG TargetProcessors = 0;
    BOOLEAN Recognized;
    ULONG Cpu;

    UNREFERENCED_PARAMETER(InterruptObject);

    Recognized = Interrupt->Chars.InterruptHandler(Interrupt->MiniportInterruptContext,
                                                   &QueueDpc, &TargetProcessors);
    if (QueueDpc)
    {
        Cpu = KeGetCurrentProcessorNumber();
        if (Cpu >= Interrupt->DpcCount)
            Cpu = 0;
        if (KeInsertQueueDpc(&Interrupt->Dpc[Cpu], NULL, NULL))
            InterlockedIncrement(&Interrupt->DpcsInFlight);
    }
    else if (TargetProcessors)
    {
        NdisMQueueDpc(Interrupt, 0, TargetProcessors, NULL);
    }

    return Recognized;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMRegisterInterruptEx(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN NDIS_HANDLE MiniportInterruptContext,
    IN PNDIS_MINIPORT_INTERRUPT_CHARACTERISTICS MiniportInterruptCharacteristics,
    OUT PNDIS_HANDLE NdisInterruptHandle)
{
    PLOGICAL_ADAPTER Adapter = MiniportAdapterHandle;
    PNDIS_MINIPORT_INTERRUPT_CHARACTERISTICS Chars = MiniportInterruptCharacteristics;
    PCM_PARTIAL_RESOURCE_LIST Resources;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor = NULL;
    PNDIS6_INTERRUPT Interrupt;
    NTSTATUS Status;
    ULONG i;

    PAGED_CODE();

    *NdisInterruptHandle = NULL;

    if (!Ndis6CheckHeader(&Chars->Header,
                          NDIS_OBJECT_TYPE_MINIPORT_INTERRUPT,
                          NDIS_MINIPORT_INTERRUPT_REVISION_1,
                          NDIS_SIZEOF_MINIPORT_INTERRUPT_CHARACTERISTICS_REVISION_1) ||
        !Chars->InterruptHandler || !Chars->InterruptDpcHandler)
    {
        return NDIS_STATUS_INVALID_PARAMETER;
    }

    if (Adapter->Ndis6.Interrupt)
        return NDIS_STATUS_RESOURCE_CONFLICT;

    /* Line based interrupt from the translated resources */
    if (Adapter->NdisMiniportBlock.AllocatedResourcesTranslated)
    {
        Resources = &Adapter->NdisMiniportBlock.AllocatedResourcesTranslated->List[0].PartialResourceList;
        for (i = 0; i < Resources->Count; i++)
        {
            if (Resources->PartialDescriptors[i].Type == CmResourceTypeInterrupt &&
                !(Resources->PartialDescriptors[i].Flags & CM_RESOURCE_INTERRUPT_MESSAGE))
            {
                Descriptor = &Resources->PartialDescriptors[i];
                break;
            }
        }
    }

    if (!Descriptor)
    {
        NDIS_DbgPrint(MIN_TRACE, ("No line based interrupt in the adapter resources\n"));
        return NDIS_STATUS_RESOURCES;
    }

    Interrupt = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Interrupt), NDIS6_TAG);
    if (!Interrupt)
        return NDIS_STATUS_RESOURCES;

    RtlZeroMemory(Interrupt, sizeof(*Interrupt));
    Interrupt->Adapter = Adapter;
    Interrupt->MiniportInterruptContext = MiniportInterruptContext;
    Interrupt->Chars = *Chars;

    Interrupt->DpcCount = min((ULONG)KeNumberProcessors, MAXIMUM_PROCESSORS);
    for (i = 0; i < Interrupt->DpcCount; i++)
    {
        KeInitializeDpc(&Interrupt->Dpc[i], Ndis6InterruptDpc, Interrupt);
        KeSetTargetProcessorDpc(&Interrupt->Dpc[i], (CCHAR)i);
        KeSetImportanceDpc(&Interrupt->Dpc[i], HighImportance);
    }

    NDIS_DbgPrint(MIN_TRACE, ("Connecting interrupt: vector %lu level %lu affinity 0x%lx %s %s\n",
                              Descriptor->u.Interrupt.Vector, Descriptor->u.Interrupt.Level,
                              (ULONG)Descriptor->u.Interrupt.Affinity,
                              (Descriptor->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? "latched" : "level",
                              (Descriptor->ShareDisposition == CmResourceShareShared) ? "shared" : "exclusive"));

    Status = IoConnectInterrupt(&Interrupt->InterruptObject,
                                Ndis6InterruptService,
                                Interrupt,
                                NULL,
                                Descriptor->u.Interrupt.Vector,
                                (KIRQL)Descriptor->u.Interrupt.Level,
                                (KIRQL)Descriptor->u.Interrupt.Level,
                                (Descriptor->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? Latched : LevelSensitive,
                                Descriptor->ShareDisposition == CmResourceShareShared,
                                Descriptor->u.Interrupt.Affinity,
                                FALSE);
    if (!NT_SUCCESS(Status))
    {
        NDIS_DbgPrint(MIN_TRACE, ("IoConnectInterrupt failed (0x%lx)\n", Status));
        ExFreePool(Interrupt);
        return NDIS_STATUS_RESOURCE_CONFLICT;
    }

    /* NDIS reports back how the interrupt was connected */
    Chars->InterruptType = NDIS_CONNECT_LINE_BASED;
    Chars->MessageInfoTable = NULL;

    Adapter->Ndis6.Interrupt = Interrupt;
    *NdisInterruptHandle = Interrupt;
    return NDIS_STATUS_SUCCESS;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMDeregisterInterruptEx(
    IN NDIS_HANDLE NdisInterruptHandle)
{
    PNDIS6_INTERRUPT Interrupt = NdisInterruptHandle;
    ULONG i;

    PAGED_CODE();

    IoDisconnectInterrupt(Interrupt->InterruptObject);

    /* No DPC of this interrupt may run after the memory is gone */
    for (i = 0; i < Interrupt->DpcCount; i++)
    {
        if (KeRemoveQueueDpc(&Interrupt->Dpc[i]))
            InterlockedDecrement(&Interrupt->DpcsInFlight);
    }
    KeFlushQueuedDpcs();

    if (Interrupt->Adapter->Ndis6.Interrupt == Interrupt)
        Interrupt->Adapter->Ndis6.Interrupt = NULL;

    ExFreePool(Interrupt);
}

/*
 * @implemented
 */
BOOLEAN
EXPORT
NdisMSynchronizeWithInterruptEx(
    IN NDIS_HANDLE NdisInterruptHandle,
    IN ULONG MessageId,
    IN PVOID SynchronizeFunction,
    IN PVOID SynchronizeContext)
{
    PNDIS6_INTERRUPT Interrupt = NdisInterruptHandle;

    UNREFERENCED_PARAMETER(MessageId);   /* line based: there is one interrupt object */

    return KeSynchronizeExecution(Interrupt->InterruptObject,
                                  (PKSYNCHRONIZE_ROUTINE)SynchronizeFunction,
                                  SynchronizeContext);
}

/*
 * @implemented
 */
ULONG
EXPORT
NdisMQueueDpc(
    IN NDIS_HANDLE NdisInterruptHandle,
    IN ULONG MessageId,
    IN ULONG TargetProcessors,
    IN PVOID MiniportDpcContext)
{
    PNDIS6_INTERRUPT Interrupt = NdisInterruptHandle;
    ULONG Queued = 0;
    ULONG i;

    UNREFERENCED_PARAMETER(MessageId);

    /* Returns the processors where the DPC was queued (it was not already queued) */
    for (i = 0; i < Interrupt->DpcCount && i < 32; i++)
    {
        if (TargetProcessors & (1UL << i))
        {
            if (KeInsertQueueDpc(&Interrupt->Dpc[i], MiniportDpcContext, NULL))
            {
                InterlockedIncrement(&Interrupt->DpcsInFlight);
                Queued |= (1UL << i);
            }
        }
    }

    return Queued;
}

/* ------------------------------------------------------------------------- */
/* Scatter/gather DMA                                                        */
/* ------------------------------------------------------------------------- */

typedef struct _NDIS6_SG_CONTEXT {
    PNDIS6_DMA Dma;
    PVOID Context;
} NDIS6_SG_CONTEXT, *PNDIS6_SG_CONTEXT;

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMRegisterScatterGatherDma(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN OUT PNDIS_SG_DMA_DESCRIPTION DmaDescription,
    OUT PNDIS_HANDLE NdisMiniportDmaHandle)
{
    PLOGICAL_ADAPTER Adapter = MiniportAdapterHandle;
    DEVICE_DESCRIPTION DeviceDescription;
    PNDIS6_DMA Dma;
    ULONG MapRegisters;

    PAGED_CODE();

    *NdisMiniportDmaHandle = NULL;

    if (!Ndis6CheckHeader(&DmaDescription->Header,
                          NDIS_OBJECT_TYPE_SG_DMA_DESCRIPTION,
                          NDIS_SG_DMA_DESCRIPTION_REVISION_1,
                          NDIS_SIZEOF_SG_DMA_DESCRIPTION_REVISION_1) ||
        !DmaDescription->ProcessSGListHandler ||
        DmaDescription->MaximumPhysicalMapping == 0)
    {
        return NDIS_STATUS_INVALID_PARAMETER;
    }

    /* Bus mastering must have been declared in the registration attributes */
    if (!(Adapter->NdisMiniportBlock.Flags & NDIS_ATTRIBUTE_BUS_MASTER))
        return NDIS_STATUS_NOT_SUPPORTED;

    if (Adapter->Ndis6.Dma)
        return NDIS_STATUS_RESOURCE_CONFLICT;

    RtlZeroMemory(&DeviceDescription, sizeof(DeviceDescription));
    DeviceDescription.Version = DEVICE_DESCRIPTION_VERSION;
    DeviceDescription.Master = TRUE;
    DeviceDescription.ScatterGather = TRUE;
    DeviceDescription.Dma32BitAddresses = TRUE;
    DeviceDescription.Dma64BitAddresses = (DmaDescription->Flags & NDIS_SG_DMA_64_BIT_ADDRESS) != 0;
    DeviceDescription.InterfaceType = (INTERFACE_TYPE)Adapter->NdisMiniportBlock.BusType;
    DeviceDescription.BusNumber = Adapter->NdisMiniportBlock.BusNumber;
    DeviceDescription.MaximumLength = DmaDescription->MaximumPhysicalMapping;

    Dma = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Dma), NDIS6_TAG);
    if (!Dma)
        return NDIS_STATUS_RESOURCES;

    RtlZeroMemory(Dma, sizeof(*Dma));
    Dma->Adapter = Adapter;

    Dma->DmaAdapter = IoGetDmaAdapter(Adapter->NdisMiniportBlock.PhysicalDeviceObject,
                                      &DeviceDescription, &MapRegisters);
    if (!Dma->DmaAdapter)
    {
        NDIS_DbgPrint(MIN_TRACE, ("IoGetDmaAdapter failed\n"));
        ExFreePool(Dma);
        return NDIS_STATUS_RESOURCES;
    }
    Dma->NumberOfMapRegisters = MapRegisters;

    {
        NTSTATUS Status;
        Status = Dma->DmaAdapter->DmaOperations->CalculateScatterGatherList(
                     Dma->DmaAdapter,
                     NULL,
                     UlongToPtr(PAGE_SIZE - 1),
                     DmaDescription->MaximumPhysicalMapping,
                     &DmaDescription->ScatterGatherListSize,
                     NULL);
        if (!NT_SUCCESS(Status))
        {
            NDIS_DbgPrint(MIN_TRACE, ("CalculateScatterGatherList failed (0x%lx)\n", Status));
            Dma->DmaAdapter->DmaOperations->PutDmaAdapter(Dma->DmaAdapter);
            ExFreePool(Dma);
            return NDIS_STATUS_RESOURCES;
        }
    }
    Dma->Description = *DmaDescription;

    /* NdisMAllocateSharedMemory and NdisMGetDmaAlignment use the system adapter object */
    if (!Adapter->NdisMiniportBlock.SystemAdapterObject)
        Adapter->NdisMiniportBlock.SystemAdapterObject = Dma->DmaAdapter;

    NDIS_DbgPrint(MIN_TRACE, ("SG DMA: max mapping %lu, %lu map registers, SG list %lu bytes, 64-bit %d\n",
                              DmaDescription->MaximumPhysicalMapping, MapRegisters,
                              DmaDescription->ScatterGatherListSize,
                              DeviceDescription.Dma64BitAddresses));

    Adapter->Ndis6.Dma = Dma;
    *NdisMiniportDmaHandle = Dma;
    return NDIS_STATUS_SUCCESS;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMDeregisterScatterGatherDma(
    IN NDIS_HANDLE NdisMiniportDmaHandle)
{
    PNDIS6_DMA Dma = NdisMiniportDmaHandle;
    PLOGICAL_ADAPTER Adapter = Dma->Adapter;

    PAGED_CODE();

    if (Adapter->NdisMiniportBlock.SystemAdapterObject == Dma->DmaAdapter)
        Adapter->NdisMiniportBlock.SystemAdapterObject = NULL;
    if (Adapter->Ndis6.Dma == Dma)
        Adapter->Ndis6.Dma = NULL;

    Dma->DmaAdapter->DmaOperations->PutDmaAdapter(Dma->DmaAdapter);
    ExFreePool(Dma);
}

static
VOID
NTAPI
Ndis6ProcessSgList(
    PDEVICE_OBJECT DeviceObject,
    PIRP Irp,
    PSCATTER_GATHER_LIST ScatterGather,
    PVOID Context)
{
    PNDIS6_DMA Dma = ((PNDIS6_SG_CONTEXT)Context)->Dma;
    PVOID MiniportContext = ((PNDIS6_SG_CONTEXT)Context)->Context;

    UNREFERENCED_PARAMETER(Irp);

    ExFreePool(Context);
    Dma->Description.ProcessSGListHandler(DeviceObject, NULL, ScatterGather, MiniportContext);
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMAllocateNetBufferSGList(
    IN NDIS_HANDLE NdisMiniportDmaHandle,
    IN PNET_BUFFER NetBuffer,
    IN PVOID Context,
    IN ULONG Flags,
    IN PVOID ScatterGatherListBuffer,
    IN ULONG ScatterGatherListBufferSize)
{
    PNDIS6_DMA Dma = NdisMiniportDmaHandle;
    PNDIS6_SG_CONTEXT SgContext;
    PMDL Mdl = NET_BUFFER_CURRENT_MDL(NetBuffer);
    NTSTATUS Status;

    ASSERT(KeGetCurrentIrql() == DISPATCH_LEVEL);

    if (!Mdl || NET_BUFFER_DATA_LENGTH(NetBuffer) == 0)
        return NDIS_STATUS_INVALID_PARAMETER;

    SgContext = ExAllocatePoolWithTag(NonPagedPool, sizeof(*SgContext), NDIS6_TAG);
    if (!SgContext)
        return NDIS_STATUS_RESOURCES;

    SgContext->Dma = Dma;
    SgContext->Context = Context;

    KeFlushIoBuffers(Mdl, !(Flags & NDIS_SG_LIST_WRITE_TO_DEVICE), TRUE);

    /* The list is built over the NB data: from CurrentMdl at CurrentMdlOffset */
    if (ScatterGatherListBuffer && ScatterGatherListBufferSize)
    {
        Status = Dma->DmaAdapter->DmaOperations->BuildScatterGatherList(
                     Dma->DmaAdapter,
                     Dma->Adapter->NdisMiniportBlock.PhysicalDeviceObject,
                     Mdl,
                     (PUCHAR)MmGetMdlVirtualAddress(Mdl) + NET_BUFFER_CURRENT_MDL_OFFSET(NetBuffer),
                     NET_BUFFER_DATA_LENGTH(NetBuffer),
                     Ndis6ProcessSgList,
                     SgContext,
                     (Flags & NDIS_SG_LIST_WRITE_TO_DEVICE) != 0,
                     ScatterGatherListBuffer,
                     ScatterGatherListBufferSize);
    }
    else
    {
        Status = Dma->DmaAdapter->DmaOperations->GetScatterGatherList(
                     Dma->DmaAdapter,
                     Dma->Adapter->NdisMiniportBlock.PhysicalDeviceObject,
                     Mdl,
                     (PUCHAR)MmGetMdlVirtualAddress(Mdl) + NET_BUFFER_CURRENT_MDL_OFFSET(NetBuffer),
                     NET_BUFFER_DATA_LENGTH(NetBuffer),
                     Ndis6ProcessSgList,
                     SgContext,
                     (Flags & NDIS_SG_LIST_WRITE_TO_DEVICE) != 0);
    }

    if (!NT_SUCCESS(Status))
    {
        NDIS_DbgPrint(MIN_TRACE, ("Building the SG list failed (0x%lx)\n", Status));
        ExFreePool(SgContext);
        return (Status == STATUS_INSUFFICIENT_RESOURCES || Status == STATUS_BUFFER_TOO_SMALL) ?
               NDIS_STATUS_RESOURCES : NDIS_STATUS_FAILURE;
    }

    return NDIS_STATUS_SUCCESS;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMFreeNetBufferSGList(
    IN NDIS_HANDLE NdisMiniportDmaHandle,
    IN PSCATTER_GATHER_LIST pSGL,
    IN PNET_BUFFER NetBuffer)
{
    PNDIS6_DMA Dma = NdisMiniportDmaHandle;

    UNREFERENCED_PARAMETER(NetBuffer);

    ASSERT(KeGetCurrentIrql() == DISPATCH_LEVEL);

    /* WriteToDevice is the direction the list was mapped for; it only matters for flushing */
    Dma->DmaAdapter->DmaOperations->PutScatterGatherList(Dma->DmaAdapter, pSGL, TRUE);
}

/* ------------------------------------------------------------------------- */
/* Send and receive (bridge to the NDIS 5 protocols)                         */
/* ------------------------------------------------------------------------- */

NDIS_STATUS
Ndis6SendPackets(
    PLOGICAL_ADAPTER Adapter,
    PPNDIS_PACKET PacketArray,
    UINT NumberOfPackets,
    BOOLEAN CompleteOnFailure)
/*
 * FUNCTION: Sends NDIS 5 packets through MiniportSendNetBufferLists
 * RETURNS:
 *     NDIS_STATUS_PENDING: every packet will be completed with MiniSendComplete
 *     other: the first packet could not be sent (only with CompleteOnFailure FALSE and
 *            NumberOfPackets 1, as NdisSend wants it)
 */
{
    PNDIS_M_DRIVER_BLOCK Driver = Adapter->NdisMiniportBlock.DriverHandle;
    PNET_BUFFER_LIST Head = NULL, Tail = NULL, Nbl;
    NDIS_STATUS Status = NDIS_STATUS_PENDING;
    UINT PacketLength, i;
    KIRQL OldIrql;

    for (i = 0; i < NumberOfPackets; i++)
    {
        Status = NDIS_STATUS_PENDING;

        if (Adapter->Ndis6.State != Ndis6StateRunning)
        {
            Status = NDIS_STATUS_PAUSED;
        }
        else
        {
            NdisQueryPacket(PacketArray[i], NULL, NULL, NULL, &PacketLength);
            if (PacketLength == 0 || !PacketArray[i]->Private.Head)
            {
                Status = NDIS_STATUS_INVALID_PACKET;
            }
            else
            {
                Nbl = NdisAllocateNetBufferAndNetBufferList(Adapter->Ndis6.SendNblPool, 0, 0,
                                                            PacketArray[i]->Private.Head,
                                                            0, PacketLength);
                if (!Nbl)
                {
                    Status = NDIS_STATUS_RESOURCES;
                }
                else
                {
                    /* NdisReserved belongs to NDIS: remember the packet behind the NBL */
                    Nbl->SourceHandle = Adapter;
                    Nbl->NdisReserved[0] = PacketArray[i];
                    if (Tail)
                        Tail->Next = Nbl;
                    else
                        Head = Nbl;
                    Tail = Nbl;
                    InterlockedIncrement(&Adapter->Ndis6.OutstandingSends);
                }
            }
        }

        if (Status != NDIS_STATUS_PENDING)
        {
            if (!CompleteOnFailure)
            {
                ASSERT(NumberOfPackets == 1);
                return Status;
            }
            MiniSendComplete(Adapter, PacketArray[i], Status);
        }
    }

    if (Head)
    {
        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        Driver->Ndis6.Chars.SendNetBufferListsHandler(Adapter->NdisMiniportBlock.MiniportAdapterContext,
                                                      Head, NDIS_DEFAULT_PORT_NUMBER,
                                                      NDIS_SEND_FLAGS_DISPATCH_LEVEL);
        KeLowerIrql(OldIrql);
    }

    return NDIS_STATUS_PENDING;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMSendNetBufferListsComplete(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN PNET_BUFFER_LIST NetBufferList,
    IN ULONG SendCompleteFlags)
{
    PLOGICAL_ADAPTER Adapter = MiniportAdapterHandle;
    PNET_BUFFER_LIST Nbl, Next;
    PNDIS_PACKET Packet;
    NDIS_STATUS Status;

    UNREFERENCED_PARAMETER(SendCompleteFlags);

    for (Nbl = NetBufferList; Nbl; Nbl = Next)
    {
        Next = Nbl->Next;
        Nbl->Next = NULL;

        ASSERT(Nbl->SourceHandle == Adapter);
        Packet = Nbl->NdisReserved[0];
        Status = NET_BUFFER_LIST_STATUS(Nbl);

        NdisFreeNetBufferList(Nbl);
        InterlockedDecrement(&Adapter->Ndis6.OutstandingSends);

        MiniSendComplete(Adapter, Packet, Status);
    }
}

static
VOID
Ndis6IndicateFrame(
    PLOGICAL_ADAPTER Adapter,
    PUCHAR Frame,
    UINT Length)
{
    PNDIS_PACKET Packet = NULL;
    PNDIS_BUFFER Buffer = NULL;
    NDIS_STATUS Status;
    ULONG Cpu = KeGetCurrentProcessorNumber();

    /* A packet over the copy so that NdisTransferData works (ProTransferData) */
    NdisAllocatePacket(&Status, &Packet, Adapter->Ndis6.ReceivePacketPool);
    if (Status == NDIS_STATUS_SUCCESS)
    {
        NdisAllocateBuffer(&Status, &Buffer, Adapter->Ndis6.ReceiveBufferPool, Frame, Length);
        if (Status == NDIS_STATUS_SUCCESS)
        {
            NdisChainBufferAtFront(Packet, Buffer);
        }
        else
        {
            NdisFreePacket(Packet);
            Packet = NULL;
        }
    }
    else
    {
        Packet = NULL;
    }

    KeAcquireSpinLockAtDpcLevel(&Adapter->NdisMiniportBlock.Lock);
    Adapter->NdisMiniportBlock.IndicatedPacket[Cpu] = Packet;
    KeReleaseSpinLockFromDpcLevel(&Adapter->NdisMiniportBlock.Lock);

    MiniIndicateData(Adapter, NULL, Frame, NDIS6_ETH_HEADER_SIZE,
                     Frame + NDIS6_ETH_HEADER_SIZE, Length - NDIS6_ETH_HEADER_SIZE,
                     Length - NDIS6_ETH_HEADER_SIZE);

    KeAcquireSpinLockAtDpcLevel(&Adapter->NdisMiniportBlock.Lock);
    Adapter->NdisMiniportBlock.IndicatedPacket[Cpu] = NULL;
    KeReleaseSpinLockFromDpcLevel(&Adapter->NdisMiniportBlock.Lock);

    if (Packet)
    {
        NdisUnchainBufferAtFront(Packet, &Buffer);
        NdisFreeBuffer(Buffer);
        NdisFreePacket(Packet);
    }
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMIndicateReceiveNetBufferLists(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN PNET_BUFFER_LIST NetBufferList,
    IN NDIS_PORT_NUMBER PortNumber,
    IN ULONG NumberOfNetBufferLists,
    IN ULONG ReceiveFlags)
{
    PLOGICAL_ADAPTER Adapter = MiniportAdapterHandle;
    PNDIS_M_DRIVER_BLOCK Driver = Adapter->NdisMiniportBlock.DriverHandle;
    PNET_BUFFER_LIST Nbl;
    PNET_BUFFER Nb;
    PLIST_ENTRY Entry;
    PADAPTER_BINDING Binding;
    PUCHAR Frame;
    ULONG Length, Copied;
    BOOLEAN Indicated = FALSE;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(PortNumber);
    UNREFERENCED_PARAMETER(NumberOfNetBufferLists);

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);

    for (Nbl = NetBufferList; Nbl; Nbl = Nbl->Next)
    {
        if (Adapter->Ndis6.State != Ndis6StateRunning &&
            Adapter->Ndis6.State != Ndis6StatePausing)
        {
            continue;
        }

        for (Nb = Nbl->FirstNetBuffer; Nb; Nb = Nb->Next)
        {
            Length = NET_BUFFER_DATA_LENGTH(Nb);
            if (Length <= NDIS6_ETH_HEADER_SIZE)
                continue;

            /*
             * The NDIS 5 protocols want a contiguous header and lookahead. The data is
             * copied, so the NBLs go back to the miniport as soon as this returns.
             */
            Frame = ExAllocatePoolWithTag(NonPagedPool, Length, NDIS6_TAG);
            if (!Frame)
                continue;

            Copied = CopyBufferChainToBuffer(Frame, NET_BUFFER_CURRENT_MDL(Nb),
                                             NET_BUFFER_CURRENT_MDL_OFFSET(Nb), Length);
            if (Copied == Length)
            {
                Ndis6IndicateFrame(Adapter, Frame, Length);
                Indicated = TRUE;
            }

            ExFreePool(Frame);
        }
    }

    if (Indicated)
    {
        KeAcquireSpinLockAtDpcLevel(&Adapter->NdisMiniportBlock.Lock);
        for (Entry = Adapter->ProtocolListHead.Flink; Entry != &Adapter->ProtocolListHead;
             Entry = Entry->Flink)
        {
            Binding = CONTAINING_RECORD(Entry, ADAPTER_BINDING, AdapterListEntry);
            (*Binding->ProtocolBinding->Chars.ReceiveCompleteHandler)(
                Binding->NdisOpenBlock.ProtocolBindingContext);
        }
        KeReleaseSpinLockFromDpcLevel(&Adapter->NdisMiniportBlock.Lock);
    }

    /* With NDIS_RECEIVE_FLAGS_RESOURCES the miniport takes them back on return */
    if (!(ReceiveFlags & NDIS_RECEIVE_FLAGS_RESOURCES))
    {
        Driver->Ndis6.Chars.ReturnNetBufferListsHandler(Adapter->NdisMiniportBlock.MiniportAdapterContext,
                                                        NetBufferList,
                                                        NDIS_RETURN_FLAGS_DISPATCH_LEVEL);
    }

    KeLowerIrql(OldIrql);
}

/* ------------------------------------------------------------------------- */
/* OID requests                                                              */
/* ------------------------------------------------------------------------- */

static
VOID
Ndis6CopyRequestResult(
    PNDIS_OID_REQUEST OidRequest,
    PNDIS_REQUEST NdisRequest)
{
    if (NdisRequest->RequestType == NdisRequestSetInformation)
    {
        NdisRequest->DATA.SET_INFORMATION.BytesRead = OidRequest->DATA.SET_INFORMATION.BytesRead;
        NdisRequest->DATA.SET_INFORMATION.BytesNeeded = OidRequest->DATA.SET_INFORMATION.BytesNeeded;
    }
    else
    {
        NdisRequest->DATA.QUERY_INFORMATION.BytesWritten = OidRequest->DATA.QUERY_INFORMATION.BytesWritten;
        NdisRequest->DATA.QUERY_INFORMATION.BytesNeeded = OidRequest->DATA.QUERY_INFORMATION.BytesNeeded;
    }
}

static
NDIS_STATUS
Ndis6QueryFromAttributes(
    PLOGICAL_ADAPTER Adapter,
    PNDIS_REQUEST NdisRequest,
    PBOOLEAN Handled)
/*
 * FUNCTION: Answers the OIDs that NDIS handles itself for NDIS 6 miniports, from the
 *           attributes given in MiniportInitializeEx and the last link state indication
 */
{
    PNDIS6_ADAPTER A6 = &Adapter->Ndis6;
    PNDIS_M_DRIVER_BLOCK Driver = Adapter->NdisMiniportBlock.DriverHandle;
    NDIS_OID Oid = NdisRequest->DATA.QUERY_INFORMATION.Oid;
    PVOID Buffer = NdisRequest->DATA.QUERY_INFORMATION.InformationBuffer;
    ULONG BufferLength = NdisRequest->DATA.QUERY_INFORMATION.InformationBufferLength;
    ULONG Value = 0;
    PVOID Source = &Value;
    ULONG Size = sizeof(ULONG);
    ULONG64 Speed;

    *Handled = TRUE;

    switch (Oid)
    {
        case OID_GEN_SUPPORTED_LIST:
            Source = A6->SupportedOidList;
            Size = A6->SupportedOidListLength;
            break;

        case OID_GEN_HARDWARE_STATUS:
            Value = NdisHardwareStatusReady;
            break;

        case OID_GEN_MEDIA_SUPPORTED:
        case OID_GEN_MEDIA_IN_USE:
            Value = A6->General.MediaType;
            break;

        case OID_GEN_PHYSICAL_MEDIUM:
            Value = A6->General.PhysicalMediumType;
            break;

        case OID_GEN_MAXIMUM_LOOKAHEAD:
            Value = A6->General.LookaheadSize;
            break;

        case OID_GEN_CURRENT_LOOKAHEAD:
            Value = A6->CurrentLookahead;
            break;

        case OID_GEN_MAXIMUM_FRAME_SIZE:
            Value = A6->General.MtuSize;
            break;

        case OID_GEN_MAXIMUM_TOTAL_SIZE:
            Value = A6->General.MtuSize + NDIS6_ETH_HEADER_SIZE;
            break;

        case OID_GEN_LINK_SPEED:
            /* NDIS 5 reports it in units of 100 bps */
            Speed = A6->LinkState.XmitLinkSpeed;
            if (Speed == NDIS_LINK_SPEED_UNKNOWN)
                Speed = 0;
            Speed /= 100;
            Value = (Speed > MAXULONG) ? MAXULONG : (ULONG)Speed;
            break;

        case OID_GEN_MEDIA_CONNECT_STATUS:
            Value = (A6->LinkState.MediaConnectState == MediaConnectStateConnected) ?
                    NdisMediaStateConnected : NdisMediaStateDisconnected;
            break;

        case OID_GEN_MAC_OPTIONS:
            Value = A6->General.MacOptions;
            break;

        case OID_GEN_MAXIMUM_SEND_PACKETS:
            /* Each NdisSend becomes one NET_BUFFER_LIST */
            Value = 1;
            break;

        case OID_GEN_DRIVER_VERSION:
            Value = ((ULONG)Driver->Ndis6.Chars.MajorNdisVersion << 8) |
                    Driver->Ndis6.Chars.MinorNdisVersion;
            Size = sizeof(USHORT);
            break;

        case OID_GEN_LINK_STATE:
            Source = &A6->LinkState;
            Size = sizeof(A6->LinkState);
            break;

        case OID_802_3_PERMANENT_ADDRESS:
            Source = A6->General.PermanentMacAddress;
            Size = A6->General.MacAddressLength;
            break;

        case OID_802_3_CURRENT_ADDRESS:
            Source = A6->General.CurrentMacAddress;
            Size = A6->General.MacAddressLength;
            break;

        case OID_802_3_MAXIMUM_LIST_SIZE:
            Value = A6->General.MaxMulticastListSize;
            break;

        case OID_PNP_CAPABILITIES:
            if (!A6->HasPmCapabilities)
            {
                *Handled = FALSE;
                return NDIS_STATUS_NOT_SUPPORTED;
            }
            Source = &A6->PmCapabilities;
            Size = sizeof(A6->PmCapabilities);
            break;

        default:
            *Handled = FALSE;
            return NDIS_STATUS_NOT_SUPPORTED;
    }

    if (BufferLength < Size)
    {
        NdisRequest->DATA.QUERY_INFORMATION.BytesWritten = 0;
        NdisRequest->DATA.QUERY_INFORMATION.BytesNeeded = Size;
        return NDIS_STATUS_BUFFER_TOO_SHORT;
    }

    if (Size)
        RtlCopyMemory(Buffer, Source, Size);
    NdisRequest->DATA.QUERY_INFORMATION.BytesWritten = Size;
    NdisRequest->DATA.QUERY_INFORMATION.BytesNeeded = 0;
    return NDIS_STATUS_SUCCESS;
}

NDIS_STATUS
Ndis6DoRequest(
    PLOGICAL_ADAPTER Adapter,
    PNDIS_REQUEST NdisRequest)
/*
 * FUNCTION: Runs an NDIS 5 request on an NDIS 6 miniport
 * NOTES:
 *     A PENDING request is completed with MiniRequestComplete from NdisMOidRequestComplete
 */
{
    PNDIS_M_DRIVER_BLOCK Driver = Adapter->NdisMiniportBlock.DriverHandle;
    PNDIS6_OID_WRAPPER Wrapper;
    NDIS_STATUS Status;
    BOOLEAN Handled;

    if (NdisRequest->RequestType == NdisRequestQueryInformation ||
        NdisRequest->RequestType == NdisRequestQueryStatistics)
    {
        Status = Ndis6QueryFromAttributes(Adapter, NdisRequest, &Handled);
        if (Handled)
            return Status;
    }
    else if (NdisRequest->RequestType != NdisRequestSetInformation)
    {
        return NDIS_STATUS_NOT_SUPPORTED;
    }

    if (Adapter->Ndis6.State != Ndis6StatePaused &&
        Adapter->Ndis6.State != Ndis6StateRunning &&
        Adapter->Ndis6.State != Ndis6StateRestarting &&
        Adapter->Ndis6.State != Ndis6StatePausing)
    {
        return NDIS_STATUS_ADAPTER_NOT_READY;
    }

    Wrapper = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Wrapper), NDIS6_TAG);
    if (!Wrapper)
        return NDIS_STATUS_RESOURCES;

    RtlZeroMemory(Wrapper, sizeof(*Wrapper));
    Wrapper->NdisRequest = NdisRequest;
    Wrapper->OidRequest.Header.Type = NDIS_OBJECT_TYPE_OID_REQUEST;
    Wrapper->OidRequest.Header.Revision = NDIS_OID_REQUEST_REVISION_1;
    Wrapper->OidRequest.Header.Size = NDIS_SIZEOF_OID_REQUEST_REVISION_1;
    Wrapper->OidRequest.RequestType = (NdisRequest->RequestType == NdisRequestSetInformation) ?
                                      NdisRequestSetInformation : NdisRequestQueryInformation;
    Wrapper->OidRequest.PortNumber = NDIS_DEFAULT_PORT_NUMBER;
    Wrapper->OidRequest.Timeout = 0;
    Wrapper->OidRequest.RequestId = Wrapper;
    Wrapper->OidRequest.RequestHandle = Adapter;

    /* QUERY_INFORMATION and SET_INFORMATION have the same layout up to BytesNeeded */
    Wrapper->OidRequest.DATA.QUERY_INFORMATION.Oid = NdisRequest->DATA.QUERY_INFORMATION.Oid;
    Wrapper->OidRequest.DATA.QUERY_INFORMATION.InformationBuffer =
        NdisRequest->DATA.QUERY_INFORMATION.InformationBuffer;
    Wrapper->OidRequest.DATA.QUERY_INFORMATION.InformationBufferLength =
        NdisRequest->DATA.QUERY_INFORMATION.InformationBufferLength;

    Status = Driver->Ndis6.Chars.OidRequestHandler(Adapter->NdisMiniportBlock.MiniportAdapterContext,
                                                   &Wrapper->OidRequest);
    if (Status == NDIS_STATUS_PENDING)
        return Status;

    Ndis6CopyRequestResult(&Wrapper->OidRequest, NdisRequest);

    if (Status == NDIS_STATUS_SUCCESS &&
        NdisRequest->RequestType == NdisRequestSetInformation &&
        NdisRequest->DATA.SET_INFORMATION.Oid == OID_GEN_CURRENT_LOOKAHEAD &&
        NdisRequest->DATA.SET_INFORMATION.InformationBufferLength >= sizeof(ULONG))
    {
        Adapter->Ndis6.CurrentLookahead = *(PULONG)NdisRequest->DATA.SET_INFORMATION.InformationBuffer;
    }

    ExFreePool(Wrapper);
    return Status;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMOidRequestComplete(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN PNDIS_OID_REQUEST OidRequest,
    IN NDIS_STATUS Status)
{
    PLOGICAL_ADAPTER Adapter = MiniportAdapterHandle;
    PNDIS6_OID_WRAPPER Wrapper = CONTAINING_RECORD(OidRequest, NDIS6_OID_WRAPPER, OidRequest);
    PNDIS_REQUEST NdisRequest = Wrapper->NdisRequest;

    ASSERT(OidRequest->RequestHandle == Adapter);

    Ndis6CopyRequestResult(OidRequest, NdisRequest);

    if (Status == NDIS_STATUS_SUCCESS &&
        NdisRequest->RequestType == NdisRequestSetInformation &&
        NdisRequest->DATA.SET_INFORMATION.Oid == OID_GEN_CURRENT_LOOKAHEAD &&
        NdisRequest->DATA.SET_INFORMATION.InformationBufferLength >= sizeof(ULONG))
    {
        Adapter->Ndis6.CurrentLookahead = *(PULONG)NdisRequest->DATA.SET_INFORMATION.InformationBuffer;
    }

    ExFreePool(Wrapper);

    /* Same completion as NdisMQueryInformationComplete/NdisMSetInformationComplete */
    MiniRequestComplete(Adapter, Status);
}

/* ------------------------------------------------------------------------- */
/* Status indications                                                        */
/* ------------------------------------------------------------------------- */

/*
 * @implemented
 */
VOID
EXPORT
NdisMIndicateStatusEx(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN PNDIS_STATUS_INDICATION StatusIndication)
{
    PLOGICAL_ADAPTER Adapter = MiniportAdapterHandle;
    PNDIS_LINK_STATE LinkState;
    NDIS_MEDIA_CONNECT_STATE OldState;

    if (!Ndis6CheckHeader(&StatusIndication->Header,
                          NDIS_OBJECT_TYPE_STATUS_INDICATION,
                          NDIS_STATUS_INDICATION_REVISION_1,
                          NDIS_SIZEOF_STATUS_INDICATION_REVISION_1))
    {
        NDIS_DbgPrint(MIN_TRACE, ("Bad NDIS_STATUS_INDICATION header\n"));
        return;
    }

    switch (StatusIndication->StatusCode)
    {
        case NDIS_STATUS_LINK_STATE:
            if (StatusIndication->StatusBufferSize < NDIS_SIZEOF_LINK_STATE_REVISION_1 ||
                !StatusIndication->StatusBuffer)
            {
                return;
            }

            LinkState = StatusIndication->StatusBuffer;
            OldState = Adapter->Ndis6.LinkState.MediaConnectState;
            Adapter->Ndis6.LinkState.MediaConnectState = LinkState->MediaConnectState;
            Adapter->Ndis6.LinkState.MediaDuplexState = LinkState->MediaDuplexState;
            Adapter->Ndis6.LinkState.XmitLinkSpeed = LinkState->XmitLinkSpeed;
            Adapter->Ndis6.LinkState.RcvLinkSpeed = LinkState->RcvLinkSpeed;
            Adapter->Ndis6.LinkState.PauseFunctions = LinkState->PauseFunctions;
            Adapter->Ndis6.LinkState.AutoNegotiationFlags = LinkState->AutoNegotiationFlags;

            NDIS_DbgPrint(MIN_TRACE, ("Link state: %d, %I64u bps, duplex %d\n",
                                      LinkState->MediaConnectState, LinkState->XmitLinkSpeed,
                                      LinkState->MediaDuplexState));

            /* The NDIS 5 protocols know it as media connect/disconnect */
            if (OldState != LinkState->MediaConnectState &&
                LinkState->MediaConnectState != MediaConnectStateUnknown)
            {
                MiniStatus(Adapter,
                           (LinkState->MediaConnectState == MediaConnectStateConnected) ?
                           NDIS_STATUS_MEDIA_CONNECT : NDIS_STATUS_MEDIA_DISCONNECT,
                           NULL, 0);
                MiniStatusComplete(Adapter);
            }
            break;

        case NDIS_STATUS_MEDIA_SPECIFIC_INDICATION:
            MiniStatus(Adapter, StatusIndication->StatusCode,
                       StatusIndication->StatusBuffer, StatusIndication->StatusBufferSize);
            MiniStatusComplete(Adapter);
            break;

        default:
            /* NDIS 6 only status codes mean nothing to an NDIS 5 protocol */
            NDIS_DbgPrint(MID_TRACE, ("Status 0x%lx not forwarded to NDIS 5 protocols\n",
                                      StatusIndication->StatusCode));
            break;
    }
}

/* ------------------------------------------------------------------------- */
/* State machine: initialize, pause, restart, halt                           */
/* ------------------------------------------------------------------------- */

/*
 * @implemented
 */
VOID
EXPORT
NdisMPauseComplete(
    IN NDIS_HANDLE MiniportAdapterHandle)
{
    PLOGICAL_ADAPTER Adapter = MiniportAdapterHandle;

    ASSERT(Adapter->Ndis6.State == Ndis6StatePausing);
    KeSetEvent(&Adapter->Ndis6.PauseCompleteEvent, IO_NO_INCREMENT, FALSE);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMRestartComplete(
    IN NDIS_HANDLE MiniportAdapterHandle,
    IN NDIS_STATUS Status)
{
    PLOGICAL_ADAPTER Adapter = MiniportAdapterHandle;

    ASSERT(Adapter->Ndis6.State == Ndis6StateRestarting);
    Adapter->Ndis6.RestartStatus = Status;
    KeSetEvent(&Adapter->Ndis6.RestartCompleteEvent, IO_NO_INCREMENT, FALSE);
}

static
VOID
NTAPI
Ndis6BugcheckCallback(
    IN PVOID Buffer,
    IN ULONG Length)
{
    PLOGICAL_ADAPTER Adapter = Buffer;

    UNREFERENCED_PARAMETER(Length);

    Adapter->NdisMiniportBlock.DriverHandle->Ndis6.Chars.ShutdownHandlerEx(
        Adapter->NdisMiniportBlock.MiniportAdapterContext, NdisShutdownBugCheck);
}

static
VOID
Ndis6FreeAdapterResources(
    PLOGICAL_ADAPTER Adapter)
{
    PNDIS6_ADAPTER A6 = &Adapter->Ndis6;

    if (A6->BugcheckRegistered)
    {
        KeDeregisterBugCheckCallback(&A6->BugcheckRecord);
        A6->BugcheckRegistered = FALSE;
    }
    if (A6->ShutdownRegistered)
    {
        IoUnregisterShutdownNotification(Adapter->NdisMiniportBlock.DeviceObject);
        A6->ShutdownRegistered = FALSE;
    }
    if (A6->SendNblPool)
    {
        NdisFreeNetBufferListPool(A6->SendNblPool);
        A6->SendNblPool = NULL;
    }
    if (A6->ReceivePacketPool)
    {
        NdisFreePacketPool(A6->ReceivePacketPool);
        A6->ReceivePacketPool = NULL;
    }
    if (A6->ReceiveBufferPool)
    {
        NdisFreeBufferPool(A6->ReceiveBufferPool);
        A6->ReceiveBufferPool = NULL;
    }
    if (A6->SupportedOidList)
    {
        ExFreePool(A6->SupportedOidList);
        A6->SupportedOidList = NULL;
        A6->SupportedOidListLength = 0;
    }
    A6->RegistrationAttributesSet = FALSE;
    A6->GeneralAttributesSet = FALSE;
}

static
ULONG
Ndis6ReadIfType(
    PLOGICAL_ADAPTER Adapter)
{
    NDIS_CONFIGURATION_OBJECT ConfigObject;
    NDIS_HANDLE ConfigHandle;
    PNDIS_CONFIGURATION_PARAMETER Parameter;
    NDIS_STRING Keyword = RTL_CONSTANT_STRING(L"*IfType");
    NDIS_STATUS Status;
    ULONG IfType = IF_TYPE_ETHERNET_CSMACD;

    ConfigObject.Header.Type = NDIS_OBJECT_TYPE_CONFIGURATION_OBJECT;
    ConfigObject.Header.Revision = NDIS_CONFIGURATION_OBJECT_REVISION_1;
    ConfigObject.Header.Size = NDIS_SIZEOF_CONFIGURATION_OBJECT_REVISION_1;
    ConfigObject.NdisHandle = Adapter;
    ConfigObject.Flags = 0;

    if (NdisOpenConfigurationEx(&ConfigObject, &ConfigHandle) == NDIS_STATUS_SUCCESS)
    {
        /* An NDIS 6 INF gives the interface type of the adapter */
        NdisReadConfiguration(&Status, &Parameter, ConfigHandle, &Keyword, NdisParameterInteger);
        if (Status == NDIS_STATUS_SUCCESS)
            IfType = Parameter->ParameterData.IntegerData;
        NdisCloseConfiguration(ConfigHandle);
    }

    return IfType;
}

NTSTATUS
Ndis6InitializeAdapter(
    PLOGICAL_ADAPTER Adapter)
/*
 * FUNCTION: Calls MiniportInitializeEx for an adapter whose device is starting
 * NOTES:
 *     On success the adapter is in the Paused state with the NDIS 5 side ready
 */
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;
    PNDIS6_ADAPTER A6 = &Adapter->Ndis6;
    NDIS_MINIPORT_INIT_PARAMETERS Parameters;
    NET_BUFFER_LIST_POOL_PARAMETERS PoolParameters;
    NDIS_STATUS Status;

    PAGED_CODE();

    A6->IsNdis6 = TRUE;
    KeInitializeSpinLock(&A6->StateLock);
    KeInitializeEvent(&A6->PauseCompleteEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&A6->RestartCompleteEvent, NotificationEvent, FALSE);

    if (A6->IfIndex == 0)
    {
        A6->IfIndex = InterlockedIncrement(&Ndis6NextIfIndex);
        A6->NetLuid.Value = 0;
        A6->NetLuid.Info.NetLuidIndex = InterlockedIncrement(&Ndis6NextLuidIndex);
        A6->NetLuid.Info.IfType = Ndis6ReadIfType(Adapter);
    }

    RtlZeroMemory(&Parameters, sizeof(Parameters));
    Parameters.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_INIT_PARAMETERS;
    Parameters.Header.Revision = NDIS_MINIPORT_INIT_PARAMETERS_REVISION_1;
    Parameters.Header.Size = NDIS_SIZEOF_MINIPORT_INIT_PARAMETER_REVISION_1;
    Parameters.Flags = 0;
    Parameters.AllocatedResources = Adapter->NdisMiniportBlock.AllocatedResourcesTranslated ?
        &Adapter->NdisMiniportBlock.AllocatedResourcesTranslated->List[0].PartialResourceList : NULL;
    Parameters.IMDeviceInstanceContext = NULL;
    Parameters.MiniportAddDeviceContext = A6->MiniportAddDeviceContext;
    Parameters.IfIndex = A6->IfIndex;
    Parameters.NetLuid = A6->NetLuid;
    Parameters.DefaultPortAuthStates = NULL;
    Parameters.PciDeviceCustomProperties = NULL;

    A6->State = Ndis6StateInitializing;

    NDIS_DbgPrint(MIN_TRACE, ("Calling MiniportInitializeEx (IfIndex %lu)\n", A6->IfIndex));
    Status = Driver->Chars.InitializeHandlerEx(Adapter, Driver->MiniportDriverContext, &Parameters);
    NDIS_DbgPrint(MIN_TRACE, ("MiniportInitializeEx returned 0x%lx\n", Status));

    if (Status != NDIS_STATUS_SUCCESS)
    {
        /* The miniport released what it had; nothing of the adapter is left running */
        A6->State = Ndis6StateHalted;
        Ndis6FreeAdapterResources(Adapter);
        return Status;
    }

    if (!A6->RegistrationAttributesSet || !A6->GeneralAttributesSet)
    {
        NDIS_DbgPrint(MIN_TRACE, ("MiniportInitializeEx did not set the mandatory attributes\n"));
        Status = NDIS_STATUS_FAILURE;
        goto Fail;
    }

    PoolParameters.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    PoolParameters.Header.Revision = NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    PoolParameters.Header.Size = NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    PoolParameters.ProtocolId = NDIS_PROTOCOL_ID_DEFAULT;
    PoolParameters.fAllocateNetBuffer = TRUE;
    PoolParameters.ContextSize = 0;
    PoolParameters.PoolTag = NDIS6_TAG;
    PoolParameters.DataSize = 0;
    A6->SendNblPool = NdisAllocateNetBufferListPool(Adapter, &PoolParameters);

    NdisAllocatePacketPool(&Status, &A6->ReceivePacketPool, 4 * MAXIMUM_PROCESSORS, 0);
    if (Status == NDIS_STATUS_SUCCESS)
        NdisAllocateBufferPool(&Status, &A6->ReceiveBufferPool, 4 * MAXIMUM_PROCESSORS);

    if (!A6->SendNblPool || Status != NDIS_STATUS_SUCCESS)
    {
        Status = NDIS_STATUS_RESOURCES;
        goto Fail;
    }

    /* MiniportShutdownEx on shutdown and on bugcheck */
    if (IoRegisterShutdownNotification(Adapter->NdisMiniportBlock.DeviceObject) == STATUS_SUCCESS)
        A6->ShutdownRegistered = TRUE;
    KeInitializeCallbackRecord(&A6->BugcheckRecord);
    A6->BugcheckRegistered = KeRegisterBugCheckCallback(&A6->BugcheckRecord, Ndis6BugcheckCallback,
                                                        Adapter, sizeof(*Adapter),
                                                        (PUCHAR)"Ndis6 Miniport");

    A6->State = Ndis6StatePaused;
    return NDIS_STATUS_SUCCESS;

Fail:
    A6->State = Ndis6StateHalted;
    Driver->Chars.HaltHandlerEx(Adapter->NdisMiniportBlock.MiniportAdapterContext,
                                NdisHaltDeviceInitializationFailed);
    Ndis6FreeAdapterResources(Adapter);
    return Status;
}

NDIS_STATUS
Ndis6RestartAdapter(
    PLOGICAL_ADAPTER Adapter)
/*
 * FUNCTION: Paused -> Restarting -> Running (MiniportRestart)
 */
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;
    NDIS_MINIPORT_RESTART_PARAMETERS Parameters;
    NDIS_STATUS Status;

    PAGED_CODE();

    if (Adapter->Ndis6.State != Ndis6StatePaused)
        return NDIS_STATUS_INVALID_DEVICE_REQUEST;

    RtlZeroMemory(&Parameters, sizeof(Parameters));
    Parameters.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    Parameters.Header.Revision = NDIS_MINIPORT_RESTART_PARAMETERS_REVISION_1;
    Parameters.Header.Size = NDIS_SIZEOF_MINIPORT_RESTART_PARAMETERS_REVISION_1;
    Parameters.RestartAttributes = NULL;
    Parameters.Flags = 0;

    KeClearEvent(&Adapter->Ndis6.RestartCompleteEvent);
    Adapter->Ndis6.State = Ndis6StateRestarting;

    Status = Driver->Chars.RestartHandler(Adapter->NdisMiniportBlock.MiniportAdapterContext, &Parameters);
    if (Status == NDIS_STATUS_PENDING)
    {
        KeWaitForSingleObject(&Adapter->Ndis6.RestartCompleteEvent, Executive, KernelMode, FALSE, NULL);
        Status = Adapter->Ndis6.RestartStatus;
    }

    Adapter->Ndis6.State = (Status == NDIS_STATUS_SUCCESS) ? Ndis6StateRunning : Ndis6StatePaused;
    NDIS_DbgPrint(MIN_TRACE, ("MiniportRestart: 0x%lx\n", Status));
    return Status;
}

static
VOID
Ndis6PauseAdapter(
    PLOGICAL_ADAPTER Adapter,
    ULONG PauseReason)
/*
 * FUNCTION: Running -> Pausing -> Paused (MiniportPause)
 */
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;
    NDIS_MINIPORT_PAUSE_PARAMETERS Parameters;
    NDIS_STATUS Status;

    PAGED_CODE();

    if (Adapter->Ndis6.State != Ndis6StateRunning)
        return;

    RtlZeroMemory(&Parameters, sizeof(Parameters));
    Parameters.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    Parameters.Header.Revision = NDIS_MINIPORT_PAUSE_PARAMETERS_REVISION_1;
    Parameters.Header.Size = NDIS_SIZEOF_MINIPORT_PAUSE_PARAMETERS_REVISION_1;
    Parameters.Flags = 0;
    Parameters.PauseReason = PauseReason;

    KeClearEvent(&Adapter->Ndis6.PauseCompleteEvent);
    Adapter->Ndis6.State = Ndis6StatePausing;

    /* The miniport completes its pending sends and gets its receives back before completing */
    Status = Driver->Chars.PauseHandler(Adapter->NdisMiniportBlock.MiniportAdapterContext, &Parameters);
    if (Status == NDIS_STATUS_PENDING)
        KeWaitForSingleObject(&Adapter->Ndis6.PauseCompleteEvent, Executive, KernelMode, FALSE, NULL);

    ASSERT(Adapter->Ndis6.OutstandingSends == 0);
    Adapter->Ndis6.State = Ndis6StatePaused;
}

VOID
Ndis6HaltAdapter(
    PLOGICAL_ADAPTER Adapter,
    NDIS_HALT_ACTION HaltAction)
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;
    ULONG PauseReason;

    PAGED_CODE();

    if (Adapter->Ndis6.State == Ndis6StateHalted)
        return;

    PauseReason = (HaltAction == NdisHaltDeviceDisabled ||
                   HaltAction == NdisHaltDeviceSurpriseRemoved) ?
                  NDIS_PAUSE_MINIPORT_DEVICE_REMOVE : NDIS_PAUSE_NDIS_INTERNAL;
    Ndis6PauseAdapter(Adapter, PauseReason);

    NDIS_DbgPrint(MIN_TRACE, ("Calling MiniportHaltEx (action %d)\n", HaltAction));
    Driver->Chars.HaltHandlerEx(Adapter->NdisMiniportBlock.MiniportAdapterContext, HaltAction);
    Adapter->Ndis6.State = Ndis6StateHalted;

    Ndis6FreeAdapterResources(Adapter);
}

VOID
Ndis6ShutdownAdapter(
    PLOGICAL_ADAPTER Adapter,
    NDIS_SHUTDOWN_ACTION ShutdownAction)
{
    if (Adapter->Ndis6.State == Ndis6StateHalted)
        return;

    Adapter->NdisMiniportBlock.DriverHandle->Ndis6.Chars.ShutdownHandlerEx(
        Adapter->NdisMiniportBlock.MiniportAdapterContext, ShutdownAction);
}

BOOLEAN
Ndis6CheckForHang(
    PLOGICAL_ADAPTER Adapter)
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;

    if (!Driver->Chars.CheckForHangHandlerEx ||
        (Adapter->Ndis6.State != Ndis6StateRunning && Adapter->Ndis6.State != Ndis6StatePaused))
    {
        return FALSE;
    }

    return Driver->Chars.CheckForHangHandlerEx(Adapter->NdisMiniportBlock.MiniportAdapterContext);
}

NDIS_STATUS
Ndis6Reset(
    PLOGICAL_ADAPTER Adapter,
    PBOOLEAN AddressingReset)
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;

    *AddressingReset = FALSE;

    if (!Driver->Chars.ResetHandlerEx)
        return NDIS_STATUS_NOT_RESETTABLE;

    /* Completed with NdisMResetComplete when it pends, like NDIS 5 */
    return Driver->Chars.ResetHandlerEx(Adapter->NdisMiniportBlock.MiniportAdapterContext,
                                        AddressingReset);
}

/* ------------------------------------------------------------------------- */
/* PnP                                                                       */
/* ------------------------------------------------------------------------- */

NTSTATUS
Ndis6AddDevice(
    PLOGICAL_ADAPTER Adapter)
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;
    NDIS_STATUS Status;

    Adapter->Ndis6.IsNdis6 = TRUE;
    Adapter->Ndis6.State = Ndis6StateHalted;

    if (!Driver->HasPnpCharacteristics || !Driver->PnpChars.MiniportAddDeviceHandler)
        return STATUS_SUCCESS;

    Status = Driver->PnpChars.MiniportAddDeviceHandler(Adapter, Driver->MiniportDriverContext);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_DbgPrint(MIN_TRACE, ("MiniportAddDevice failed (0x%lx)\n", Status));
        return STATUS_UNSUCCESSFUL;
    }

    return STATUS_SUCCESS;
}

VOID
Ndis6RemoveDevice(
    PLOGICAL_ADAPTER Adapter)
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;

    if (Driver->HasPnpCharacteristics && Driver->PnpChars.MiniportAddDeviceHandler &&
        Driver->PnpChars.MiniportRemoveDeviceHandler)
    {
        Driver->PnpChars.MiniportRemoveDeviceHandler(Adapter->Ndis6.MiniportAddDeviceContext);
    }
}

NTSTATUS
Ndis6FilterResourceRequirements(
    PLOGICAL_ADAPTER Adapter,
    PIRP Irp,
    NTSTATUS LowerStatus)
/*
 * FUNCTION: MiniportFilterResourceRequirements, once the drivers below had the IRP
 * NOTES:
 *     Irp->IoStatus.Information is the IO_RESOURCE_REQUIREMENTS_LIST (the one the bus
 *     driver built, or the original when no driver below filters it)
 */
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;
    NDIS_STATUS Status;

    if (!Driver->HasPnpCharacteristics ||
        !Driver->PnpChars.MiniportFilterResourceRequirementsHandler ||
        Irp->IoStatus.Information == 0)
    {
        return LowerStatus;
    }

    Status = Driver->PnpChars.MiniportFilterResourceRequirementsHandler(
                 Adapter->Ndis6.MiniportAddDeviceContext, Irp);

    NDIS_DbgPrint(MIN_TRACE, ("MiniportFilterResourceRequirements: 0x%lx\n", Status));

    return (Status == NDIS_STATUS_SUCCESS) ? STATUS_SUCCESS : (NTSTATUS)Status;
}

VOID
Ndis6DevicePnPEventNotify(
    PLOGICAL_ADAPTER Adapter,
    NDIS_DEVICE_PNP_EVENT PnPEvent,
    PVOID InformationBuffer,
    ULONG InformationBufferLength)
{
    PNDIS6_DRIVER Driver = &Adapter->NdisMiniportBlock.DriverHandle->Ndis6;
    NET_DEVICE_PNP_EVENT Event;

    PAGED_CODE();

    if (Adapter->Ndis6.State == Ndis6StateHalted ||
        !Driver->Chars.DevicePnPEventNotifyHandler)
    {
        return;
    }

    RtlZeroMemory(&Event, sizeof(Event));
    Event.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    Event.Header.Revision = NET_DEVICE_PNP_EVENT_REVISION_1;
    Event.Header.Size = NDIS_SIZEOF_NET_DEVICE_PNP_EVENT_REVISION_1;
    Event.PortNumber = NDIS_DEFAULT_PORT_NUMBER;
    Event.DevicePnPEvent = PnPEvent;
    Event.InformationBuffer = InformationBuffer;
    Event.InformationBufferLength = InformationBufferLength;

    NDIS_DbgPrint(MIN_TRACE, ("MiniportDevicePnPEventNotify: event %d\n", PnPEvent));
    Driver->Chars.DevicePnPEventNotifyHandler(
        Adapter->NdisMiniportBlock.MiniportAdapterContext,
        &Event);
}

NTSTATUS
Ndis6QueryRemoveAdapter(
    PLOGICAL_ADAPTER Adapter,
    BOOLEAN IsStop)
{
    PAGED_CODE();

    if (IsStop)
    {
        if (Adapter->NdisMiniportBlock.PnPFlags & NDIS_DEVICE_NOT_STOPPABLE)
            return STATUS_UNSUCCESSFUL;
    }
    else
    {
        if (Adapter->NdisMiniportBlock.PnPFlags & NDIS_DEVICE_NOT_REMOVEABLE)
            return STATUS_UNSUCCESSFUL;
    }

    if (Adapter->Ndis6.State == Ndis6StateRunning)
    {
        Ndis6PauseAdapter(Adapter,
                          IsStop ? NDIS_PAUSE_NDIS_INTERNAL : NDIS_PAUSE_MINIPORT_DEVICE_REMOVE);
    }

    if (Adapter->Ndis6.State != Ndis6StateHalted)
    {
        Ndis6DevicePnPEventNotify(Adapter,
                                  IsStop ? NdisDevicePnPEventQueryStopped : NdisDevicePnPEventQueryRemoved,
                                  NULL, 0);
    }

    return STATUS_SUCCESS;
}

VOID
Ndis6CancelRemoveAdapter(
    PLOGICAL_ADAPTER Adapter)
{
    PAGED_CODE();

    if (Adapter->Ndis6.State == Ndis6StatePaused &&
        Adapter->NdisMiniportBlock.PnPDeviceState == NdisPnPDeviceStarted)
    {
        Ndis6RestartAdapter(Adapter);
    }
}

/* EOF */
