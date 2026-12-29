/*
 * PROJECT:     ReactOS Gaming tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     WDDM 1.3 display miniport with the paging contract measured on a real GPU
 *
 * It drives the VGA of QEMU (1234:1111). The display side is the software engine
 * of BasicDisplay; what is replaced here is what a WDDM 1.x GPU with physical
 * addressing asks from dxgkrnl, as seen with the NVIDIA 365.19 driver on a GT 710:
 *
 *   - Nine nodes. Paging runs on MemoryManagementCaps.PagingNode (6), and the
 *     system context of that node needs the ones of the nodes before it.
 *   - Segment 1 is a cache coherent aperture and segment 2 is video memory that
 *     the processor does not see.
 *   - DxgkDdiBuildPagingBuffer does nothing, and succeeds, without hSystemContext.
 *     Without a DMA buffer it configures the aperture at once.
 *   - The GPU only reads DMA buffers through the aperture. One that comes from
 *     anywhere else, or from pages that are not mapped, hangs its channel.
 *   - DxgkDdiCommitVidPn succeeds without a primary, but does not program the
 *     output: the monitor gets no signal. A source without a primary cannot be
 *     made visible either, and that call succeeds too. The v-sync interrupt that
 *     was enabled before the commit does not reach the head that it lights.
 *   - There is no private interface to show the desktop: it needs its Present.
 *
 * This is a model of the contract, not of the hardware: it finds the mistakes of
 * dxgkrnl before the real PC does, it does not replace the test on the real PC.
 *
 * The size of the VGA memory selects the variant: with 64 MB (vgamem_mb=64) the
 * paging node never completes anything.
 */

#include "softgpu.h"

#undef DxgkInitialize

#define IOCTL_DXGKRNL_GET_FULL_INIT_ENTRY_1X CTL_CODE(0x23, 0x0F, METHOD_NEITHER, FILE_ANY_ACCESS)

typedef NTSTATUS (APIENTRY *PWDDM13_INITIALIZE)(PDRIVER_OBJECT, PUNICODE_STRING, PDRIVER_INITIALIZATION_DATA);

#define SIM_NODES               9
#define SIM_PAGING_NODE         6
#define SIM_APERTURE            1
#define SIM_VIDEO_MEMORY        2
#define SIM_APERTURE_PAGES      0x8004FUL
#define SIM_DMA_SIZE            49152
#define SIM_PRIVATE_SIZE        4112
#define SIM_PRIVATE_HEADER      0x4D0
/* Where the segments are in the address space of the GPU */
#define SIM_APERTURE_VA         0x0000000110000000ULL
#define SIM_VIDEO_MEMORY_VA     0x0000004000000000ULL
#define SIM_RING                256
#define SIM_TAG                 '31DW'
#define SIM_DEAD_VARIANT        (64UL * 1024 * 1024)

#define VBE_INDEX               ((PUSHORT)0x1CE)
#define VBE_DATA                ((PUSHORT)0x1CF)

#define SIM_CMD_MAGIC           0x44434D53UL /* 'SMCD' */

typedef enum _SIM_OP
{
    SimMap = 1,
    SimUnmap,
    SimFill,
    SimTransfer
} SIM_OP;

/* Pages of the system that the GPU reaches; the MDL of dxgkrnl is only lent for the call */
typedef struct _SIM_RANGE
{
    LIST_ENTRY Link;
    SIZE_T FirstPage;
    SIZE_T Pages;
    PMDL Mdl;
    PUCHAR Va;
} SIM_RANGE, *PSIM_RANGE;

typedef struct _SIM_CMD
{
    ULONG Magic;
    ULONG Size;
    SIM_OP Op;
    BOOLEAN Coherent;
    BOOLEAN ToSegment;
    ULONG Pattern;
    SIZE_T FirstPage;
    SIZE_T Pages;
    ULONGLONG Address;
    SIZE_T Bytes;
    PUCHAR SystemVa;
    PSIM_RANGE Range;
    /* Where the command is in the aperture, which only the patch knows. The real
     * driver copies page table entries from its own paging buffer. */
    ULONGLONG Self;
} SIM_CMD, *PSIM_CMD;

typedef struct _SIM_PTE
{
    PUCHAR Va;
    BOOLEAN Coherent;
} SIM_PTE, *PSIM_PTE;

typedef struct _SIM_SUBMIT
{
    ULONG Fence;
    ULONG Segment;
    ULONGLONG Address;
    ULONG Start;
    ULONG End;
    BOOLEAN Paging;
} SIM_SUBMIT;

typedef struct _SIM_NODE
{
    SIM_SUBMIT Ring[SIM_RING];
    ULONG Head;
    ULONG Tail;
    ULONG Completed;
    BOOLEAN Dead;
    BOOLEAN Busy;
    KDPC Dpc;
} SIM_NODE;

/* After the private data of the engine, to know what an allocation is */
typedef struct _SIM_TRAILER
{
    ULONG Magic;
    ULONG Kind;
    D3DDDIFORMAT Format;
} SIM_TRAILER;

typedef struct _SIM_ALLOCATION
{
    LIST_ENTRY Link;
    HANDLE hAllocation;
    ULONG Kind;
    D3DDDIFORMAT Format;
    BOOLEAN Cached;
    BOOLEAN Filled;
} SIM_ALLOCATION, *PSIM_ALLOCATION;

static struct
{
    DRIVER_INITIALIZATION_DATA Engine;
    PSOFTGPU_DEVICE Device;
    PSIM_PTE Pte;
    KSPIN_LOCK Lock;
    LIST_ENTRY Allocations;
    LIST_ENTRY Ranges;
    SIM_NODE Nodes[SIM_NODES];
    PVOID SystemContext[SIM_NODES];
    PHYSICAL_ADDRESS Vram;
    ULONG VramSize;
    BOOLEAN NeverCompletes;
    BOOLEAN Stopped;
    LONG Violations;
    LONG ImmediateMaps;
    LONG ImmediateUnmaps;
    LONG IgnoredOperations;
    LONG Presents;
    volatile LONG PresentCalls;
    LONG PagingPackets;
    /* The head: what it scans out, and whether the monitor sees it */
    HANDLE Primary;
    ULONGLONG PrimaryAddress;
    BOOLEAN AddressProgrammed;
    BOOLEAN OutputOn;
    BOOLEAN Visible;
    BOOLEAN DesktopShown;
    LONG RepeatedFlips;
} Sim;

#define SimPrint(...) DbgPrint("WDDM13: " __VA_ARGS__)
#define SimViolation(...) \
    do { InterlockedIncrement(&Sim.Violations); DbgPrint("WDDM13: VIOLATION: " __VA_ARGS__); } while (0)

/* PLATFORM OF THE ENGINE ****************************************************/

static VOID
SimVbeWrite(
    _In_ USHORT Index,
    _In_ USHORT Value)
{
    WRITE_PORT_USHORT(VBE_INDEX, Index);
    WRITE_PORT_USHORT(VBE_DATA, Value);
}

static NTSTATUS
SimSetMode(
    _Inout_ PSOFTGPU_DEVICE Device,
    _In_ const SOFTGPU_DISPLAY_MODE *Mode)
{
    UNREFERENCED_PARAMETER(Device);

    SimVbeWrite(4, 0);
    SimVbeWrite(1, (USHORT)Mode->Width);
    SimVbeWrite(2, (USHORT)Mode->Height);
    SimVbeWrite(3, 32);
    SimVbeWrite(6, (USHORT)Mode->Width);
    SimVbeWrite(8, 0);
    SimVbeWrite(9, 0);
    SimVbeWrite(4, 0x41);
    return STATUS_SUCCESS;
}

NTSTATUS
SoftGpuPlatformValidatePdo(
    _In_ PDEVICE_OBJECT PhysicalDeviceObject)
{
    return PhysicalDeviceObject != NULL ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

NTSTATUS
SoftGpuPlatformQueryStart(
    _In_ PSOFTGPU_DEVICE Device,
    _In_ PDXGK_INTERFACE DxgkInterface,
    _Out_ PSOFTGPU_PLATFORM_CONFIG Config)
{
    static const SIZE Sizes[] = { { 800, 600 }, { SOFTGPU_DEFAULT_WIDTH, SOFTGPU_DEFAULT_HEIGHT }, { 1280, 720 } };
    DXGK_DISPLAY_INFORMATION Display;
    DXGK_DEVICE_INFO Info;
    NTSTATUS Status;
    ULONG Index;

    RtlZeroMemory(Config, sizeof(*Config));
    RtlZeroMemory(&Info, sizeof(Info));
    Status = DxgkInterface->DxgkCbGetDeviceInformation(DxgkInterface->DeviceHandle, &Info);
    if (!NT_SUCCESS(Status))
        return Status;

    Sim.VramSize = 0;
    if (Info.TranslatedResourceList != NULL && Info.TranslatedResourceList->Count != 0)
    {
        PCM_PARTIAL_RESOURCE_LIST List = &Info.TranslatedResourceList->List[0].PartialResourceList;

        for (Index = 0; Index < List->Count; ++Index)
        {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR Resource = &List->PartialDescriptors[Index];

            if (Resource->Type == CmResourceTypeMemory && Resource->u.Memory.Length > Sim.VramSize)
            {
                Sim.Vram = Resource->u.Memory.Start;
                Sim.VramSize = Resource->u.Memory.Length;
            }
        }
    }
    if (Sim.VramSize < 16 * 1024 * 1024)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    Sim.NeverCompletes = Sim.VramSize == SIM_DEAD_VARIANT;

    RtlZeroMemory(&Display, sizeof(Display));
    Status = DxgkInterface->DxgkCbAcquirePostDisplayOwnership(DxgkInterface->DeviceHandle, &Display);
    SimPrint("boot display 0x%08lx: %lux%lu pitch %lu at 0x%I64x\n",
             Status, Display.Width, Display.Height, Display.Pitch, Display.PhysicAddress.QuadPart);

    Config->SetMode = SimSetMode;
    Config->ModeCount = RTL_NUMBER_OF(Sizes);
    for (Index = 0; Index < RTL_NUMBER_OF(Sizes); ++Index)
    {
        Config->Modes[Index].Width = Sizes[Index].cx;
        Config->Modes[Index].Height = Sizes[Index].cy;
        Config->Modes[Index].Pitch = Sizes[Index].cx * 4;
        if (Sizes[Index].cx == SOFTGPU_DEFAULT_WIDTH && Sizes[Index].cy == SOFTGPU_DEFAULT_HEIGHT)
            Config->CurrentMode = Index;
        Config->ScanoutSize = max(Config->ScanoutSize, (ULONGLONG)Sizes[Index].cx * Sizes[Index].cy * 4);
    }
    SimSetMode(Device, &Config->Modes[Config->CurrentMode]);

    Config->Width = SOFTGPU_DEFAULT_WIDTH;
    Config->Height = SOFTGPU_DEFAULT_HEIGHT;
    Config->Format = D3DDDIFMT_A8R8G8B8;
    Config->ScanoutPhysicalAddress = Sim.Vram;
    Config->ScanoutPitch = SOFTGPU_DEFAULT_WIDTH * 4;
    Config->HighestFrameBufferAddress.QuadPart = 0xFFFFFFFFULL;
    Config->PreferredAllocationSlabSize = 32 * 1024 * 1024;
    return STATUS_SUCCESS;
}

ULONG SoftGpuPlatformDmaBufferPrivateDataSize(VOID) { return SIM_PRIVATE_SIZE; }
ULONG SoftGpuPlatformDmaBufferSegmentSet(VOID) { return 1 << (SIM_APERTURE - 1); }
MEMORY_CACHING_TYPE SoftGpuPlatformSegmentCacheType(VOID) { return MmCached; }

NTSTATUS SoftGpuPlatformStartScanout(_Inout_ PSOFTGPU_DEVICE Device)
{
    UNREFERENCED_PARAMETER(Device);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS SoftGpuPlatformStopScanout(_Inout_ PSOFTGPU_DEVICE Device)
{
    UNREFERENCED_PARAMETER(Device);
    return STATUS_SUCCESS;
}

NTSTATUS
SoftGpuPlatformSetPrimary(
    _Inout_ PSOFTGPU_DEVICE Device,
    _In_ PHYSICAL_ADDRESS PrimaryAddress,
    _In_ ULONG Pitch,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ BOOLEAN Visible)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(PrimaryAddress);
    UNREFERENCED_PARAMETER(Pitch);
    UNREFERENCED_PARAMETER(Width);
    UNREFERENCED_PARAMETER(Height);
    UNREFERENCED_PARAMETER(Visible);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
SoftGpuPlatformPresentDisplayOnly(
    _Inout_ PSOFTGPU_DEVICE Device,
    _In_ const DXGKARG_PRESENT_DISPLAYONLY *PresentDisplayOnly)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(PresentDisplayOnly);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS SoftGpuPlatformUpdatePointer(_Inout_ PSOFTGPU_DEVICE Device)
{
    UNREFERENCED_PARAMETER(Device);
    return STATUS_NOT_SUPPORTED;
}

VOID SoftGpuPlatformScanoutWritten(_Inout_ PSOFTGPU_DEVICE Device, _In_ const RECT *Rect)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(Rect);
}

VOID
SoftGpuPlatformFillNodeMetadata(
    _In_ ULONG NodeOrdinal,
    _Out_ DXGKARG_GETNODEMETADATA *GetNodeMetadata)
{
    GetNodeMetadata->EngineType = NodeOrdinal == 0 ? DXGK_ENGINE_TYPE_3D :
                                  NodeOrdinal == SIM_PAGING_NODE ? DXGK_ENGINE_TYPE_COPY : DXGK_ENGINE_TYPE_OTHER;
}

VOID SoftGpuPlatformInitializeTiming(_Inout_ PSOFTGPU_DEVICE Device)
{
    InterlockedExchange(&Device->ScanoutVBlankAvailable, 0);
}

BOOLEAN SoftGpuPlatformWaitForVerticalBlank(_Inout_ PSOFTGPU_DEVICE Device)
{
    UNREFERENCED_PARAMETER(Device);
    return FALSE;
}

NTSTATUS SoftGpuPlatformQueryScanLine(_In_ PSOFTGPU_DEVICE Device, _Inout_ PDXGKARG_GETSCANLINE GetScanLine)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(GetScanLine);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS SoftGpuPlatformSetDisplayPower(_Inout_ PSOFTGPU_DEVICE Device, _In_ BOOLEAN On)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(On);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
SoftGpuPlatformQueryDescriptor(
    _In_ PSOFTGPU_DEVICE Device,
    _Inout_ PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(DeviceDescriptor);
    return STATUS_MONITOR_NO_DESCRIPTOR;
}

/* THE GPU *******************************************************************/

/* The bytes behind an address of the GPU, up to the end of its page */
static PUCHAR
SimResolve(
    _In_ ULONGLONG Address,
    _Out_ PSIZE_T Left)
{
    PSOFTGPU_DEVICE Device = Sim.Device;
    SIZE_T Offset;

    *Left = PAGE_SIZE - (SIZE_T)(Address & (PAGE_SIZE - 1));
    if (Address >= SIM_VIDEO_MEMORY_VA)
    {
        Address -= SIM_VIDEO_MEMORY_VA;
        return Address < Device->FrameBufferSize ? (PUCHAR)Device->FrameBuffer + Address : NULL;
    }
    if (Address < SIM_APERTURE_VA)
        return NULL;
    Offset = (SIZE_T)(Address - SIM_APERTURE_VA);
    if ((Offset >> PAGE_SHIFT) >= SIM_APERTURE_PAGES || Sim.Pte[Offset >> PAGE_SHIFT].Va == NULL)
        return NULL;
    return Sim.Pte[Offset >> PAGE_SHIFT].Va + (Offset & (PAGE_SIZE - 1));
}

static BOOLEAN
SimCopy(
    _In_ ULONGLONG Destination,
    _In_ ULONGLONG Source,
    _In_ SIZE_T Bytes)
{
    while (Bytes != 0)
    {
        SIZE_T DestinationLeft, SourceLeft, Chunk;
        PUCHAR To = SimResolve(Destination, &DestinationLeft);
        PUCHAR From = SimResolve(Source, &SourceLeft);

        if (To == NULL || From == NULL)
            return FALSE;
        Chunk = min(Bytes, min(DestinationLeft, SourceLeft));
        RtlCopyMemory(To, From, Chunk);
        Destination += Chunk;
        Source += Chunk;
        Bytes -= Chunk;
    }
    return TRUE;
}

static BOOLEAN
SimRead(
    _In_ ULONGLONG Source,
    _Out_writes_bytes_(Bytes) PVOID Buffer,
    _In_ SIZE_T Bytes)
{
    PUCHAR To = Buffer;

    while (Bytes != 0)
    {
        SIZE_T Left, Chunk;
        PUCHAR From = SimResolve(Source, &Left);

        if (From == NULL)
            return FALSE;
        Chunk = min(Bytes, Left);
        RtlCopyMemory(To, From, Chunk);
        To += Chunk;
        Source += Chunk;
        Bytes -= Chunk;
    }
    return TRUE;
}

static PSIM_RANGE
SimCreateRange(
    _In_ PMDL Mdl,
    _In_ SIZE_T MdlPage,
    _In_ SIZE_T FirstPage,
    _In_ SIZE_T Pages)
{
    PSIM_RANGE Range;

    if (MdlPage + Pages > ADDRESS_AND_SIZE_TO_SPAN_PAGES(MmGetMdlVirtualAddress(Mdl), MmGetMdlByteCount(Mdl)))
    {
        SimViolation("page 0x%Ix of an MDL of %lu bytes\n", MdlPage + Pages, MmGetMdlByteCount(Mdl));
        return NULL;
    }
    Range = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Range), SIM_TAG);
    if (Range == NULL)
        return NULL;
    InitializeListHead(&Range->Link);
    Range->FirstPage = FirstPage;
    Range->Pages = Pages;
    Range->Va = NULL;
    Range->Mdl = IoAllocateMdl(NULL, (ULONG)(Pages << PAGE_SHIFT), FALSE, FALSE, NULL);
    if (Range->Mdl != NULL)
    {
        RtlCopyMemory(MmGetMdlPfnArray(Range->Mdl), MmGetMdlPfnArray(Mdl) + MdlPage, Pages * sizeof(PFN_NUMBER));
        Range->Mdl->MdlFlags |= MDL_PAGES_LOCKED;
        Range->Va = MmMapLockedPagesSpecifyCache(Range->Mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
        if (Range->Va != NULL)
            return Range;
        Range->Mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
        IoFreeMdl(Range->Mdl);
    }
    ExFreePoolWithTag(Range, SIM_TAG);
    return NULL;
}

static VOID
SimFreeRange(
    _In_ PSIM_RANGE Range)
{
    MmUnmapLockedPages(Range->Va, Range->Mdl);
    Range->Mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
    IoFreeMdl(Range->Mdl);
    ExFreePoolWithTag(Range, SIM_TAG);
}

/* Drops the mappings that no entry of the page table uses */
static VOID
SimTrimRanges(
    _In_ BOOLEAN All)
{
    LIST_ENTRY Unused;
    PLIST_ENTRY Entry, Next;
    KIRQL OldIrql;

    InitializeListHead(&Unused);
    KeAcquireSpinLock(&Sim.Lock, &OldIrql);
    for (Entry = Sim.Ranges.Flink; Entry != &Sim.Ranges; Entry = Next)
    {
        PSIM_RANGE Range = CONTAINING_RECORD(Entry, SIM_RANGE, Link);
        SIZE_T Page;

        Next = Entry->Flink;
        for (Page = 0; Page < Range->Pages && !All; ++Page)
        {
            if (Sim.Pte[Range->FirstPage + Page].Va == Range->Va + (Page << PAGE_SHIFT))
                break;
        }
        if (Page == Range->Pages || All)
        {
            RemoveEntryList(Entry);
            InsertTailList(&Unused, Entry);
        }
    }
    KeReleaseSpinLock(&Sim.Lock, OldIrql);
    if (IsListEmpty(&Unused))
        return;
    KeFlushQueuedDpcs();
    while (!IsListEmpty(&Unused))
        SimFreeRange(CONTAINING_RECORD(RemoveHeadList(&Unused), SIM_RANGE, Link));
}

static VOID
SimWritePtes(
    _In_ SIZE_T FirstPage,
    _In_ SIZE_T Pages,
    _In_opt_ PUCHAR SystemVa,
    _In_ BOOLEAN Coherent)
{
    SIZE_T Index;

    for (Index = 0; Index < Pages; ++Index)
    {
        Sim.Pte[FirstPage + Index].Coherent = Coherent;
        Sim.Pte[FirstPage + Index].Va = SystemVa != NULL ? SystemVa + (Index << PAGE_SHIFT) : NULL;
    }
}

/* The engine has no display hardware: what lands in the primary is copied to the VGA */
static VOID
SimRefreshScanout(
    _In_ ULONGLONG Address,
    _In_ ULONG Pitch,
    _In_ const RECT *Rect)
{
    PSOFTGPU_DEVICE Device = Sim.Device;
    LONG Row;

    if (!Sim.OutputOn || !Sim.Visible)
        return;
    if (!Device->CurrentPrimaryValid || !Device->ScanoutVisible || Device->Scanout == NULL ||
        Address != SIM_VIDEO_MEMORY_VA + Device->CurrentPrimaryOffset ||
        Rect->right > (LONG)Device->CurrentPrimaryWidth || Rect->bottom > (LONG)Device->CurrentPrimaryHeight)
    {
        return;
    }
    for (Row = Rect->top; Row < Rect->bottom; ++Row)
    {
        RtlCopyMemory((PUCHAR)Device->Scanout + Row * Device->ScanoutPitch + Rect->left * 4,
                      (PUCHAR)Device->FrameBuffer + Device->CurrentPrimaryOffset + Row * Pitch + Rect->left * 4,
                      (Rect->right - Rect->left) * 4);
    }
    if (!Sim.DesktopShown && Rect->right - Rect->left == (LONG)Device->CurrentPrimaryWidth)
    {
        Sim.DesktopShown = TRUE;
        SimPrint("the monitor shows the desktop, %lux%lu\n", Device->CurrentPrimaryWidth, Device->CurrentPrimaryHeight);
    }
}

static BOOLEAN
SimExecuteEngineCommand(
    _In_ const SOFTGPU_CMD *Cmd)
{
    LONG Row, Column;

    switch (Cmd->Op)
    {
        case SOFTGPU_CMD_OP_NOP:
            return TRUE;

        case SOFTGPU_CMD_OP_BLT:
            for (Row = 0; Row < Cmd->DstRect.bottom - Cmd->DstRect.top; ++Row)
            {
                if (!SimCopy(Cmd->DstAddress + (ULONGLONG)(Cmd->DstRect.top + Row) * Cmd->DstPitch + Cmd->DstRect.left * 4,
                             Cmd->SrcAddress + (ULONGLONG)(Cmd->SrcRect.top + Row) * Cmd->SrcPitch + Cmd->SrcRect.left * 4,
                             (Cmd->DstRect.right - Cmd->DstRect.left) * 4))
                {
                    return FALSE;
                }
            }
            SimRefreshScanout(Cmd->DstAddress, Cmd->DstPitch, &Cmd->DstRect);
            return TRUE;

        case SOFTGPU_CMD_OP_FILL:
            for (Row = Cmd->DstRect.top; Row < Cmd->DstRect.bottom; ++Row)
            {
                for (Column = Cmd->DstRect.left; Column < Cmd->DstRect.right; ++Column)
                {
                    SIZE_T Left;
                    PULONG Pixel = (PULONG)SimResolve(Cmd->DstAddress + (ULONGLONG)Row * Cmd->DstPitch + Column * 4, &Left);

                    if (Pixel == NULL)
                        return FALSE;
                    *Pixel = Cmd->Color;
                }
            }
            SimRefreshScanout(Cmd->DstAddress, Cmd->DstPitch, &Cmd->DstRect);
            return TRUE;
    }
    return FALSE;
}

static BOOLEAN
SimExecute(
    _In_ const SIM_SUBMIT *Submit)
{
    ULONGLONG Address = SIM_APERTURE_VA + Submit->Address + Submit->Start;
    ULONGLONG End = SIM_APERTURE_VA + Submit->Address + Submit->End;

    while (Address < End)
    {
        union { SIM_CMD Paging; SOFTGPU_CMD Engine; } Cmd;
        SIZE_T Done, Left;
        PUCHAR Va;

        if (!SimRead(Address, &Cmd, min(sizeof(Cmd), (SIZE_T)(End - Address))))
        {
            SimViolation("the GPU reads commands at 0x%I64x, which the aperture does not map\n", Address);
            return FALSE;
        }
        if (Cmd.Engine.Magic == SOFTGPU_CMD_MAGIC)
        {
            if (!SimExecuteEngineCommand(&Cmd.Engine))
            {
                SimViolation("the GPU cannot run command %lu: 0x%I64x -> 0x%I64x\n",
                             Cmd.Engine.Op, Cmd.Engine.SrcAddress, Cmd.Engine.DstAddress);
                return FALSE;
            }
            Address += Cmd.Engine.Size;
            continue;
        }
        if (Cmd.Paging.Magic == SIM_CMD_MAGIC && SIM_APERTURE_VA + Cmd.Paging.Self != Address)
        {
            SimViolation("the GPU reads page tables at 0x%I64x for the command at 0x%I64x: the paging buffer was not patched\n",
                         SIM_APERTURE_VA + Cmd.Paging.Self, Address);
            return FALSE;
        }
        if (Cmd.Paging.Magic != SIM_CMD_MAGIC)
        {
            SimViolation("garbage 0x%08lx in the commands at 0x%I64x\n", Cmd.Paging.Magic, Address);
            return FALSE;
        }
        switch (Cmd.Paging.Op)
        {
            case SimMap:
            case SimUnmap:
                SimWritePtes(Cmd.Paging.FirstPage, Cmd.Paging.Pages, Cmd.Paging.SystemVa, Cmd.Paging.Coherent);
                break;

            case SimFill:
                for (Done = 0; Done < Cmd.Paging.Bytes; Done += Left)
                {
                    Va = SimResolve(Cmd.Paging.Address + Done, &Left);
                    if (Va == NULL)
                    {
                        SimViolation("fill of 0x%I64x, which nothing maps\n", Cmd.Paging.Address + Done);
                        return FALSE;
                    }
                    Left = min(Left, Cmd.Paging.Bytes - Done);
                    __stosd((PULONG)Va, Cmd.Paging.Pattern, Left / sizeof(ULONG));
                }
                break;

            case SimTransfer:
                for (Done = 0; Done < Cmd.Paging.Bytes; Done += Left)
                {
                    Va = SimResolve(Cmd.Paging.Address + Done, &Left);
                    if (Va == NULL)
                    {
                        SimViolation("transfer with 0x%I64x, which nothing maps\n", Cmd.Paging.Address + Done);
                        return FALSE;
                    }
                    Left = min(Left, Cmd.Paging.Bytes - Done);
                    if (Cmd.Paging.ToSegment)
                        RtlCopyMemory(Va, Cmd.Paging.SystemVa + Done, Left);
                    else
                        RtlCopyMemory(Cmd.Paging.SystemVa + Done, Va, Left);
                }
                SimFreeRange(Cmd.Paging.Range);
                break;
        }
        Address += Cmd.Paging.Size;
    }
    return TRUE;
}

static VOID
NTAPI
SimNodeDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID Context,
    _In_opt_ PVOID Argument1,
    _In_opt_ PVOID Argument2)
{
    ULONG NodeOrdinal = (ULONG)(ULONG_PTR)Context;
    SIM_NODE *Node = &Sim.Nodes[NodeOrdinal];
    DXGKARGCB_NOTIFY_INTERRUPT_DATA Notify;
    BOOLEAN Advanced = FALSE;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(Argument1);
    UNREFERENCED_PARAMETER(Argument2);

    KeAcquireSpinLockAtDpcLevel(&Sim.Lock);
    if (Node->Busy)
    {
        KeReleaseSpinLockFromDpcLevel(&Sim.Lock);
        return;
    }
    Node->Busy = TRUE;
    while (!Sim.Stopped && !Node->Dead && Node->Head != Node->Tail)
    {
        SIM_SUBMIT Submit = Node->Ring[Node->Head % SIM_RING];
        BOOLEAN Executed;

        KeReleaseSpinLockFromDpcLevel(&Sim.Lock);
        if (Submit.Segment != SIM_APERTURE)
        {
            SimViolation("fence %lu of node %lu: DMA buffer in segment %lu, the channel hangs\n",
                         Submit.Fence, NodeOrdinal, Submit.Segment);
            Executed = FALSE;
        }
        else if (Sim.NeverCompletes && NodeOrdinal == SIM_PAGING_NODE)
        {
            SimPrint("fence %lu of node %lu never completes in this variant\n", Submit.Fence, NodeOrdinal);
            Executed = FALSE;
        }
        else
        {
            Executed = SimExecute(&Submit);
        }
        KeAcquireSpinLockAtDpcLevel(&Sim.Lock);
        if (!Executed)
        {
            Node->Dead = TRUE;
            break;
        }
        ++Node->Head;
        Node->Completed = Submit.Fence;
        Advanced = TRUE;
    }
    Node->Busy = FALSE;
    KeReleaseSpinLockFromDpcLevel(&Sim.Lock);

    if (!Advanced)
        return;
    RtlZeroMemory(&Notify, sizeof(Notify));
    Notify.InterruptType = DXGK_INTERRUPT_TYPE_DMA_COMPLETED;
    Notify.DmaCompleted.SubmissionFenceId = Node->Completed;
    Notify.DmaCompleted.NodeOrdinal = NodeOrdinal;
    Sim.Device->DxgkInterface.DxgkCbNotifyInterrupt(Sim.Device->DxgkInterface.DeviceHandle, &Notify);
    Sim.Device->DxgkInterface.DxgkCbNotifyDpc(Sim.Device->DxgkInterface.DeviceHandle);
}

/* ALLOCATIONS ***************************************************************/

static PSIM_ALLOCATION
SimFindAllocation(
    _In_opt_ HANDLE hAllocation)
{
    PSIM_ALLOCATION Found = NULL;
    PLIST_ENTRY Entry;
    KIRQL OldIrql;

    KeAcquireSpinLock(&Sim.Lock, &OldIrql);
    for (Entry = Sim.Allocations.Flink; Entry != &Sim.Allocations && Found == NULL; Entry = Entry->Flink)
    {
        PSIM_ALLOCATION Allocation = CONTAINING_RECORD(Entry, SIM_ALLOCATION, Link);

        if (Allocation->hAllocation == hAllocation)
            Found = Allocation;
    }
    KeReleaseSpinLock(&Sim.Lock, OldIrql);
    return Found;
}

static NTSTATUS
APIENTRY
SimGetStandardAllocationDriverData(
    _In_ PVOID Context,
    _Inout_ PDXGKARG_GETSTANDARDALLOCATIONDRIVERDATA Arg)
{
    UINT Supplied = Arg->AllocationPrivateDriverDataSize;
    PVOID Data = Arg->pAllocationPrivateDriverData;
    NTSTATUS Status;

    if (Data != NULL)
        Arg->AllocationPrivateDriverDataSize = Supplied - sizeof(SIM_TRAILER);
    Status = Sim.Engine.DxgkDdiGetStandardAllocationDriverData(Context, Arg);
    if (!NT_SUCCESS(Status))
        return Status;
    if (Data != NULL)
    {
        SIM_TRAILER *Trailer = (SIM_TRAILER *)((PUCHAR)Data + Arg->AllocationPrivateDriverDataSize);

        Trailer->Magic = SIM_CMD_MAGIC;
        Trailer->Kind = (ULONG)Arg->StandardAllocationType;
        Trailer->Format = Arg->StandardAllocationType == D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE ?
                          Arg->pCreateSharedPrimarySurfaceData->Format : D3DDDIFMT_UNKNOWN;
    }
    Arg->AllocationPrivateDriverDataSize += sizeof(SIM_TRAILER);
    return Status;
}

static VOID
SimPrivateData(
    _In_ PVOID PrivateData,
    _In_ UINT PrivateDataSize,
    _Out_ PULONG Kind,
    _Out_ D3DDDIFORMAT *Format,
    _Out_ PUINT EngineSize)
{
    SIM_TRAILER *Trailer;

    *Kind = 0;
    *Format = D3DDDIFMT_UNKNOWN;
    *EngineSize = PrivateDataSize;
    if (PrivateData == NULL || PrivateDataSize <= sizeof(SIM_TRAILER))
        return;
    Trailer = (SIM_TRAILER *)((PUCHAR)PrivateData + PrivateDataSize - sizeof(SIM_TRAILER));
    if (Trailer->Magic != SIM_CMD_MAGIC)
        return;
    *Kind = Trailer->Kind;
    *Format = Trailer->Format;
    *EngineSize = PrivateDataSize - sizeof(SIM_TRAILER);
}

static NTSTATUS
APIENTRY
SimCreateAllocation(
    _In_ PVOID Context,
    _Inout_ PDXGKARG_CREATEALLOCATION Arg)
{
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG Index;

    for (Index = 0; Index < Arg->NumAllocations; ++Index)
    {
        DXGK_ALLOCATIONINFO *Info = &Arg->pAllocationInfo[Index];
        DXGKARG_CREATEALLOCATION One = *Arg;
        UINT Size = Info->PrivateDriverDataSize;
        PSIM_ALLOCATION Allocation;
        D3DDDIFORMAT Format;
        ULONG Kind;

        SimPrivateData(Info->pPrivateDriverData, Size, &Kind, &Format, &Info->PrivateDriverDataSize);
        One.NumAllocations = 1;
        One.pAllocationInfo = Info;
        Status = Sim.Engine.DxgkDdiCreateAllocation(Context, &One);
        Info->PrivateDriverDataSize = Size;
        if (!NT_SUCCESS(Status))
            return Status;

        Allocation = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Allocation), SIM_TAG);
        if (Allocation == NULL)
            return STATUS_INSUFFICIENT_RESOURCES;
        RtlZeroMemory(Allocation, sizeof(*Allocation));
        Allocation->hAllocation = Info->hAllocation;
        Allocation->Kind = Kind;
        Allocation->Format = Format;

        if (Kind == DXGK_STDALLOCATION_SHAREDPRIMARYSURFACE)
        {
            Info->SupportedReadSegmentSet = 1 << (SIM_VIDEO_MEMORY - 1);
            Info->SupportedWriteSegmentSet = 1 << (SIM_VIDEO_MEMORY - 1);
            Info->PreferredSegment.Value = 0;
            Info->PreferredSegment.SegmentId0 = SIM_VIDEO_MEMORY;
            Info->Flags.Value = 0;
        }
        else if (Info->SupportedReadSegmentSet != 0)
        {
            Info->SupportedReadSegmentSet = 1 << (SIM_APERTURE - 1);
            Info->SupportedWriteSegmentSet = 1 << (SIM_APERTURE - 1);
            Info->EvictionSegmentSet = 1 << (SIM_APERTURE - 1);
            Info->PreferredSegment.Value = 0;
            Info->PreferredSegment.SegmentId0 = SIM_APERTURE;
            Info->Flags.Value = 0;
            Info->Flags.CpuVisible = 1;
            Info->Flags.Cached = Kind == DXGK_STDALLOCATION_SHADOWSURFACE;
        }
        Allocation->Cached = Info->Flags.Cached;
        SimPrint("allocation %p kind %lu size 0x%Ix segments 0x%x cached %u\n",
                 Info->hAllocation, Kind, Info->Size, Info->SupportedWriteSegmentSet, Allocation->Cached);
        ExInterlockedInsertTailList(&Sim.Allocations, &Allocation->Link, &Sim.Lock);
    }
    return Status;
}

static NTSTATUS
APIENTRY
SimDestroyAllocation(
    _In_ PVOID Context,
    _In_ CONST DXGKARG_DESTROYALLOCATION *Arg)
{
    ULONG Index;
    KIRQL OldIrql;

    for (Index = 0; Index < Arg->NumAllocations; ++Index)
    {
        PSIM_ALLOCATION Allocation = SimFindAllocation(Arg->pAllocationList[Index]);

        if (Allocation == NULL)
            continue;
        KeAcquireSpinLock(&Sim.Lock, &OldIrql);
        RemoveEntryList(&Allocation->Link);
        KeReleaseSpinLock(&Sim.Lock, OldIrql);
        ExFreePoolWithTag(Allocation, SIM_TAG);
    }
    return Sim.Engine.DxgkDdiDestroyAllocation(Context, Arg);
}

static NTSTATUS
APIENTRY
SimOpenAllocation(
    _In_ PVOID hDevice,
    _In_ CONST DXGKARG_OPENALLOCATION *Arg)
{
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG Index;

    for (Index = 0; Index < Arg->NumAllocations; ++Index)
    {
        DXGK_OPENALLOCATIONINFO *Info = &Arg->pOpenAllocation[Index];
        DXGKARG_OPENALLOCATION One = *Arg;
        UINT Size = Info->PrivateDriverDataSize;
        DXGKARGCB_GETHANDLEDATA Handle;
        PSIM_ALLOCATION Allocation;
        D3DDDIFORMAT Format;
        ULONG Kind;

        RtlZeroMemory(&Handle, sizeof(Handle));
        Handle.hObject = Info->hAllocation;
        Handle.Type = DXGK_HANDLE_ALLOCATION;
        Allocation = SimFindAllocation(Sim.Device->DxgkInterface.DxgkCbGetHandleData(&Handle));
        if (Allocation == NULL)
            SimViolation("open of handle 0x%x, which DxgkCbGetHandleData does not know\n", Info->hAllocation);
        else if (Allocation->Kind == DXGK_STDALLOCATION_SHAREDPRIMARYSURFACE && !Allocation->Filled)
            SimViolation("open of allocation %p of the video memory before its contents exist\n", Allocation->hAllocation);

        SimPrivateData(Info->pPrivateDriverData, Size, &Kind, &Format, &Info->PrivateDriverDataSize);
        One.NumAllocations = 1;
        One.pOpenAllocation = Info;
        Status = Sim.Engine.DxgkDdiOpenAllocation(hDevice, &One);
        Info->PrivateDriverDataSize = Size;
        if (!NT_SUCCESS(Status))
            break;
    }
    return Status;
}

/* DEVICES AND CONTEXTS ******************************************************/

static NTSTATUS
APIENTRY
SimCreateContext(
    _In_ PVOID hDevice,
    _Inout_ PDXGKARG_CREATECONTEXT Arg)
{
    ULONG Node = Arg->NodeOrdinal;
    ULONG Index;
    NTSTATUS Status;

    if (Node >= SIM_NODES)
        return STATUS_INVALID_PARAMETER;
    if (Arg->Flags.SystemContext)
    {
        for (Index = 0; Index < Node; ++Index)
        {
            if (Sim.SystemContext[Index] == NULL && Node == SIM_PAGING_NODE)
            {
                SimViolation("system context of node %lu without the one of node %lu, as the real driver it crashes here\n",
                             Node, Index);
                (VOID)*(volatile ULONG *)((PUCHAR)Sim.SystemContext[Index] + 0x20);
            }
        }
    }
    Arg->NodeOrdinal = 0;
    Status = Sim.Engine.DxgkDdiCreateContext(hDevice, Arg);
    Arg->NodeOrdinal = Node;
    if (!NT_SUCCESS(Status))
        return Status;
    ((PSOFTGPU_CONTEXT)Arg->hContext)->NodeOrdinal = Node;
    Arg->ContextInfo.DmaBufferSize = SIM_DMA_SIZE;
    if (Arg->Flags.SystemContext)
        Sim.SystemContext[Node] = Arg->hContext;
    SimPrint("context %p node %lu affinity 0x%x system %u\n",
             Arg->hContext, Node, Arg->EngineAffinity, Arg->Flags.SystemContext);
    return Status;
}

static NTSTATUS
APIENTRY
SimDestroyContext(
    _In_ PVOID hContext)
{
    ULONG Node;

    for (Node = 0; Node < SIM_NODES; ++Node)
    {
        if (Sim.SystemContext[Node] == hContext)
            Sim.SystemContext[Node] = NULL;
    }
    return Sim.Engine.DxgkDdiDestroyContext(hContext);
}

/* PAGING ********************************************************************/

static BOOLEAN
SimCheckPrivateData(
    _In_ PCSTR Where,
    _In_ PVOID PrivateData)
{
    /* The driver keeps a pointer into the buffer it was given and follows it later */
    PULONG_PTR Self = PrivateData != NULL ? *(PULONG_PTR *)((PUCHAR)PrivateData + 0xF0) : NULL;

    if (Self != NULL && *Self == SIM_CMD_MAGIC)
        return TRUE;
    SimViolation("%s: the private data %p of the DMA buffer is not the one it was built with\n", Where, PrivateData);
    return FALSE;
}

static VOID
SimInitializePrivateData(
    _In_ PVOID PrivateData,
    _In_opt_ PVOID DmaBuffer,
    _In_opt_ PVOID hContext)
{
    PUCHAR Private = PrivateData;

    RtlZeroMemory(Private, SIM_PRIVATE_HEADER);
    *(PVOID *)(Private + 0x8) = DmaBuffer;
    *(PVOID *)(Private + 0x140) = hContext;
    *(PVOID *)(Private + 0xF0) = Private + SIM_PRIVATE_HEADER;
    *(PULONG_PTR)(Private + SIM_PRIVATE_HEADER) = SIM_CMD_MAGIC;
}

static NTSTATUS
APIENTRY
SimBuildPagingBuffer(
    _In_ PVOID Context,
    _Inout_ PDXGKARG_BUILDPAGINGBUFFER Arg)
{
    PSIM_ALLOCATION Allocation = NULL;
    SIM_CMD Cmd;
    SIZE_T Total = 0;
    BOOLEAN Map;

    UNREFERENCED_PARAMETER(Context);

    if (Arg->hSystemContext == NULL)
    {
        LONG Ignored = InterlockedIncrement(&Sim.IgnoredOperations);

        if (Ignored <= 8)
            SimViolation("paging operation %d without hSystemContext: ignored with success\n", Arg->Operation);
        return STATUS_SUCCESS;
    }

    RtlZeroMemory(&Cmd, sizeof(Cmd));
    Cmd.Magic = SIM_CMD_MAGIC;
    if (((ULONG_PTR)Arg->pDmaBuffer & (PAGE_SIZE - 1)) == 0)
        SimInitializePrivateData(Arg->pDmaBufferPrivateData, Arg->pDmaBuffer, Arg->hSystemContext);

    switch (Arg->Operation)
    {
        case DXGK_OPERATION_MAP_APERTURE_SEGMENT:
        case DXGK_OPERATION_UNMAP_APERTURE_SEGMENT:
            Map = Arg->Operation == DXGK_OPERATION_MAP_APERTURE_SEGMENT;
            if (Map)
            {
                if (Arg->MapApertureSegment.SegmentId != SIM_APERTURE || Arg->MapApertureSegment.pMdl == NULL)
                    return STATUS_INVALID_PARAMETER;
                Cmd.Op = SimMap;
                Cmd.FirstPage = Arg->MapApertureSegment.OffsetInPages;
                Total = Arg->MapApertureSegment.NumberOfPages;
                Cmd.Coherent = Arg->MapApertureSegment.Flags.CacheCoherent;
                Allocation = SimFindAllocation(Arg->MapApertureSegment.hAllocation);
                if (Allocation != NULL && Allocation->Cached != Cmd.Coherent)
                {
                    SimViolation("allocation %p cached %u mapped with CacheCoherent %u\n",
                                 Allocation->hAllocation, Allocation->Cached, Cmd.Coherent);
                }
            }
            else
            {
                if (Arg->UnmapApertureSegment.SegmentId != SIM_APERTURE)
                    return STATUS_INVALID_PARAMETER;
                Cmd.Op = SimUnmap;
                Cmd.FirstPage = Arg->UnmapApertureSegment.OffsetInPages;
                Total = Arg->UnmapApertureSegment.NumberOfPages;
                if (Arg->UnmapApertureSegment.DummyPage.QuadPart == 0)
                    SimViolation("unmap of page 0x%Ix without a dummy page\n", Cmd.FirstPage);
            }
            if (Cmd.FirstPage + Total > SIM_APERTURE_PAGES || Arg->MultipassOffset > Total ||
                (Arg->pDmaBuffer == NULL && Arg->MultipassOffset != 0))
            {
                return STATUS_INVALID_PARAMETER;
            }
            Cmd.Pages = Total - Arg->MultipassOffset;
            if (Arg->pDmaBuffer != NULL)
            {
                if (Arg->DmaSize < 128 + 8)
                    return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
                /* One entry of the page table each eight bytes, as the driver does */
                Cmd.Pages = min(Cmd.Pages, (Arg->DmaSize - 128) / 8);
            }
            Cmd.FirstPage += Arg->MultipassOffset;
            if (Map)
            {
                Cmd.Range = SimCreateRange(Arg->MapApertureSegment.pMdl,
                                           (SIZE_T)Arg->MapApertureSegment.MdlOffset + Arg->MultipassOffset,
                                           Cmd.FirstPage, Cmd.Pages);
                if (Cmd.Range == NULL)
                    return STATUS_INSUFFICIENT_RESOURCES;
                Cmd.SystemVa = Cmd.Range->Va;
            }
            if (Arg->pDmaBuffer == NULL)
            {
                SimWritePtes(Cmd.FirstPage, Total, Cmd.SystemVa, Cmd.Coherent);
                if (Map)
                    ExInterlockedInsertTailList(&Sim.Ranges, &Cmd.Range->Link, &Sim.Lock);
                SimTrimRanges(FALSE);
                if (InterlockedIncrement(Map ? &Sim.ImmediateMaps : &Sim.ImmediateUnmaps) <= 4)
                {
                    SimPrint("%s of 0x%Ix pages at page 0x%Ix without a DMA buffer, coherent %u\n",
                             Map ? "map" : "unmap", Total, Cmd.FirstPage, Cmd.Coherent);
                }
                return STATUS_SUCCESS;
            }
            if (Map)
                ExInterlockedInsertTailList(&Sim.Ranges, &Cmd.Range->Link, &Sim.Lock);
            Cmd.Size = 128 + (ULONG)Cmd.Pages * 8;
            RtlCopyMemory(Arg->pDmaBuffer, &Cmd, sizeof(Cmd));
            Arg->pDmaBuffer = (PUCHAR)Arg->pDmaBuffer + Cmd.Size;
            Arg->MultipassOffset += (UINT)Cmd.Pages;
            return Arg->MultipassOffset == Total ? STATUS_SUCCESS : STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;

        case DXGK_OPERATION_FILL:
            Cmd.Op = SimFill;
            Cmd.Size = 492;
            Cmd.Bytes = Arg->Fill.FillSize;
            Cmd.Pattern = Arg->Fill.FillPattern;
            Cmd.Address = (Arg->Fill.Destination.SegmentId == SIM_APERTURE ? SIM_APERTURE_VA : SIM_VIDEO_MEMORY_VA) +
                          Arg->Fill.Destination.SegmentAddress.QuadPart;
            Allocation = SimFindAllocation(Arg->Fill.hAllocation);
            if (Allocation != NULL)
                Allocation->Filled = TRUE;
            break;

        case DXGK_OPERATION_TRANSFER:
        {
            PMDL Mdl;
            ULONG Segment;
            ULONGLONG Address;

            Cmd.Op = SimTransfer;
            Cmd.Size = 492;
            Cmd.Bytes = Arg->Transfer.TransferSize;
            Cmd.ToSegment = Arg->Transfer.Source.SegmentId == 0;
            Mdl = Cmd.ToSegment ? Arg->Transfer.Source.pMdl : Arg->Transfer.Destination.pMdl;
            Segment = Cmd.ToSegment ? Arg->Transfer.Destination.SegmentId : Arg->Transfer.Source.SegmentId;
            Address = Cmd.ToSegment ? Arg->Transfer.Destination.SegmentAddress.QuadPart
                                    : Arg->Transfer.Source.SegmentAddress.QuadPart;
            if ((Arg->Transfer.Source.SegmentId != 0) == (Arg->Transfer.Destination.SegmentId != 0) || Mdl == NULL)
                return STATUS_NOT_SUPPORTED;
            Cmd.Address = (Segment == SIM_APERTURE ? SIM_APERTURE_VA : SIM_VIDEO_MEMORY_VA) + Address;
            if (Arg->pDmaBuffer == NULL)
                return STATUS_INVALID_PARAMETER;
            if (Arg->DmaSize < Cmd.Size)
                return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
            /* The offset in the MDL is in pages, like in the aperture operations */
            Cmd.Range = SimCreateRange(Mdl, Arg->Transfer.MdlOffset, 0, BYTES_TO_PAGES(Cmd.Bytes));
            if (Cmd.Range == NULL)
                return STATUS_INSUFFICIENT_RESOURCES;
            Cmd.SystemVa = Cmd.Range->Va;
            Allocation = SimFindAllocation(Arg->Transfer.hAllocation);
            if (Allocation != NULL && Cmd.ToSegment)
                Allocation->Filled = TRUE;
            break;
        }

        case DXGK_OPERATION_DISCARD_CONTENT:
            return STATUS_SUCCESS;

        case DXGK_OPERATION_READ_PHYSICAL:
        case DXGK_OPERATION_WRITE_PHYSICAL:
            return STATUS_SUCCESS;

        default:
            return STATUS_NOT_SUPPORTED;
    }

    if (Arg->pDmaBuffer == NULL)
        return STATUS_INVALID_PARAMETER;
    if (Arg->DmaSize < Cmd.Size)
        return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    RtlCopyMemory(Arg->pDmaBuffer, &Cmd, sizeof(Cmd));
    Arg->pDmaBuffer = (PUCHAR)Arg->pDmaBuffer + Cmd.Size;
    return STATUS_SUCCESS;
}

/* RENDERING *****************************************************************/

static NTSTATUS
APIENTRY
SimPresent(
    _In_ PVOID hContext,
    _Inout_ DXGKARG_PRESENT *Arg)
{
    PVOID DmaBuffer = Arg->pDmaBuffer;
    PVOID PrivateData = Arg->pDmaBufferPrivateData;
    NTSTATUS Status;

    if (Sim.PresentCalls < 4)
    {
        InterlockedIncrement(&Sim.PresentCalls);
        SimPrint("present with flags 0x%x\n", Arg->Flags.Value);
    }
    if (PrivateData == NULL || Arg->DmaBufferPrivateDataSize < SIM_PRIVATE_SIZE)
    {
        SimViolation("present with %u bytes of private data\n", Arg->DmaBufferPrivateDataSize);
        return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    }
    Status = Sim.Engine.DxgkDdiPresent(hContext, Arg);
    if (NT_SUCCESS(Status))
        SimInitializePrivateData(PrivateData, DmaBuffer, hContext);
    return Status;
}

static NTSTATUS
APIENTRY
SimRender(
    _In_ PVOID hContext,
    _Inout_ DXGKARG_RENDER *Arg)
{
    PVOID DmaBuffer = Arg->pDmaBuffer;
    PVOID PrivateData = Arg->pDmaBufferPrivateData;
    NTSTATUS Status = Sim.Engine.DxgkDdiRender(hContext, Arg);

    if (NT_SUCCESS(Status) && PrivateData != NULL && Arg->DmaBufferPrivateDataSize >= SIM_PRIVATE_SIZE)
        SimInitializePrivateData(PrivateData, DmaBuffer, hContext);
    return Status;
}

static NTSTATUS
APIENTRY
SimPatch(
    _In_ PVOID Context,
    _In_ CONST DXGKARG_PATCH *Arg)
{
    UINT Index;

    UNREFERENCED_PARAMETER(Context);

    if (Arg->hContext == NULL)
    {
        SimViolation("patch without a context\n");
        return STATUS_INVALID_PARAMETER;
    }
    if (!SimCheckPrivateData("patch", Arg->pDmaBufferPrivateData))
        return STATUS_INVALID_PARAMETER;
    if (Arg->Flags.Paging)
    {
        UINT Offset = Arg->DmaBufferSubmissionStartOffset;

        while (Offset + sizeof(SIM_CMD) <= Arg->DmaBufferSubmissionEndOffset)
        {
            PSIM_CMD Cmd = (PSIM_CMD)((PUCHAR)Arg->pDmaBuffer + Offset);

            if (Cmd->Magic != SIM_CMD_MAGIC || Cmd->Size == 0)
                break;
            Cmd->Self = Arg->DmaBufferPhysicalAddress.QuadPart + Offset;
            Offset += Cmd->Size;
        }
    }
    for (Index = 0; Index < Arg->PatchLocationListSubmissionLength; ++Index)
    {
        CONST D3DDDI_PATCHLOCATIONLIST *Patch = &Arg->pPatchLocationList[Arg->PatchLocationListSubmissionStart + Index];
        CONST DXGK_ALLOCATIONLIST *Allocation;

        if (Patch->AllocationIndex >= Arg->AllocationListSize)
            return STATUS_INVALID_PARAMETER;
        Allocation = &Arg->pAllocationList[Patch->AllocationIndex];
        if (Allocation->SegmentId != SIM_APERTURE && Allocation->SegmentId != SIM_VIDEO_MEMORY)
        {
            SimViolation("patch with an allocation in segment %u\n", Allocation->SegmentId);
            return STATUS_GRAPHICS_ALLOCATION_BUSY;
        }
        *(ULONGLONG UNALIGNED *)((PUCHAR)Arg->pDmaBuffer + Patch->PatchOffset) =
            (Allocation->SegmentId == SIM_APERTURE ? SIM_APERTURE_VA : SIM_VIDEO_MEMORY_VA) +
            Allocation->PhysicalAddress.QuadPart + Patch->AllocationOffset;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
APIENTRY
SimSubmitCommand(
    _In_ PVOID Context,
    _In_ CONST DXGKARG_SUBMITCOMMAND *Arg)
{
    PSOFTGPU_CONTEXT Owner = Arg->hContext;
    SIM_NODE *Node;
    SIM_SUBMIT *Submit;
    KIRQL OldIrql;
    LONG Count;

    UNREFERENCED_PARAMETER(Context);

    if (Arg->NodeOrdinal >= SIM_NODES || Arg->EngineOrdinal != 0 || Owner == NULL ||
        Owner->Magic != SOFTGPU_CONTEXT_MAGIC)
    {
        SimViolation("submission of fence %u with context %p to node %u engine %u\n",
                     Arg->SubmissionFenceId, Owner, Arg->NodeOrdinal, Arg->EngineOrdinal);
        return STATUS_INVALID_PARAMETER;
    }
    if (Owner->NodeOrdinal != Arg->NodeOrdinal || (Arg->Flags.Paging && Arg->NodeOrdinal != SIM_PAGING_NODE))
    {
        SimViolation("submission of fence %u (paging %u) to node %u with a context of node %lu\n",
                     Arg->SubmissionFenceId, Arg->Flags.Paging, Arg->NodeOrdinal, Owner->NodeOrdinal);
    }
    (VOID)SimCheckPrivateData("submit", Arg->pDmaBufferPrivateData);

    Count = InterlockedIncrement(Arg->Flags.Paging ? &Sim.PagingPackets : &Sim.Presents);
    if (Count <= 4 || (!Arg->Flags.Paging && Count % 500 == 0))
    {
        SimPrint("fence %u node %u flags 0x%x: segment %u address 0x%I64x bytes %u..%u; %s %ld, violations %ld\n",
                 Arg->SubmissionFenceId, Arg->NodeOrdinal, Arg->Flags.Value, Arg->DmaBufferSegmentId,
                 Arg->DmaBufferPhysicalAddress.QuadPart, Arg->DmaBufferSubmissionStartOffset,
                 Arg->DmaBufferSubmissionEndOffset, Arg->Flags.Paging ? "paging" : "rendering", Count, Sim.Violations);
    }

    Node = &Sim.Nodes[Arg->NodeOrdinal];
    KeAcquireSpinLock(&Sim.Lock, &OldIrql);
    if (Sim.Stopped || Node->Tail - Node->Head >= SIM_RING)
    {
        KeReleaseSpinLock(&Sim.Lock, OldIrql);
        return STATUS_DEVICE_BUSY;
    }
    Submit = &Node->Ring[Node->Tail % SIM_RING];
    Submit->Fence = Arg->SubmissionFenceId;
    Submit->Segment = Arg->DmaBufferSegmentId;
    Submit->Address = Arg->DmaBufferPhysicalAddress.QuadPart;
    Submit->Start = Arg->DmaBufferSubmissionStartOffset;
    Submit->End = Arg->DmaBufferSubmissionEndOffset;
    Submit->Paging = Arg->Flags.Paging;
    ++Node->Tail;
    KeReleaseSpinLock(&Sim.Lock, OldIrql);
    KeInsertQueueDpc(&Node->Dpc, NULL, NULL);
    return STATUS_SUCCESS;
}

static NTSTATUS
APIENTRY
SimQueryCurrentFence(
    _In_ PVOID Context,
    _Inout_ PDXGKARG_QUERYCURRENTFENCE Arg)
{
    UNREFERENCED_PARAMETER(Context);

    if (Arg->NodeOrdinal >= SIM_NODES || Arg->EngineOrdinal != 0)
        return STATUS_INVALID_PARAMETER;
    Arg->CurrentFence = Sim.Nodes[Arg->NodeOrdinal].Completed;
    return STATUS_SUCCESS;
}

static NTSTATUS
APIENTRY
SimResetFromTimeout(
    _In_ PVOID Context)
{
    ULONG Node;
    KIRQL OldIrql;

    SimPrint("reset from a timeout\n");
    KeAcquireSpinLock(&Sim.Lock, &OldIrql);
    for (Node = 0; Node < SIM_NODES; ++Node)
    {
        Sim.Nodes[Node].Head = Sim.Nodes[Node].Tail;
        Sim.Nodes[Node].Dead = FALSE;
    }
    KeReleaseSpinLock(&Sim.Lock, OldIrql);
    return Sim.Engine.DxgkDdiResetFromTimeout(Context);
}

/* DISPLAY *******************************************************************/

static SIZE_T
SimQueryVidPn(
    _In_ D3DKMDT_HVIDPN hVidPn,
    _Out_ D3DDDIFORMAT *Format)
{
    CONST DXGK_VIDPN_INTERFACE *VidPn;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE *Topology;
    CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *Modes;
    CONST D3DKMDT_VIDPN_SOURCE_MODE *Mode = NULL;
    D3DKMDT_HVIDPNTOPOLOGY hTopology;
    D3DKMDT_HVIDPNSOURCEMODESET hModes;
    SIZE_T Paths = 0;

    *Format = D3DDDIFMT_UNKNOWN;
    if (!NT_SUCCESS(Sim.Device->DxgkInterface.DxgkCbQueryVidPnInterface(hVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &VidPn)) ||
        !NT_SUCCESS(VidPn->pfnGetTopology(hVidPn, &hTopology, &Topology)) ||
        !NT_SUCCESS(Topology->pfnGetNumPaths(hTopology, &Paths)))
    {
        return 0;
    }
    if (Paths != 0 && NT_SUCCESS(VidPn->pfnAcquireSourceModeSet(hVidPn, 0, &hModes, &Modes)))
    {
        if (NT_SUCCESS(Modes->pfnAcquirePinnedModeInfo(hModes, &Mode)) && Mode != NULL)
        {
            *Format = Mode->Format.Graphics.PixelFormat;
            Modes->pfnReleaseModeInfo(hModes, Mode);
        }
        VidPn->pfnReleaseSourceModeSet(hVidPn, hModes);
    }
    return Paths;
}

static NTSTATUS
APIENTRY
SimCommitVidPn(
    _In_ PVOID Context,
    _In_ CONST DXGKARG_COMMITVIDPN *Arg)
{
    DXGKARG_SETVIDPNSOURCEVISIBILITY Hidden = {0};
    PSIM_ALLOCATION Allocation;
    D3DDDIFORMAT Format;
    SIZE_T Paths = SimQueryVidPn(Arg->hFunctionalVidPn, &Format);
    NTSTATUS Status = Sim.Engine.DxgkDdiCommitVidPn(Context, Arg);

    SimPrint("commit of %Iu paths with primary %p, checks %d: 0x%08lx\n", Paths, Arg->hPrimaryAllocation,
             Arg->MonitorConnectivityChecks, Status);
    if (!NT_SUCCESS(Status))
        return Status;
    Sim.Primary = Arg->hPrimaryAllocation;
    Sim.AddressProgrammed = FALSE;
    Sim.Visible = FALSE;
    Sim.DesktopShown = FALSE;
    Sim.OutputOn = Paths != 0 && Arg->hPrimaryAllocation != NULL;
    if (Paths != 0 && !Sim.OutputOn)
        SimViolation("commit without a primary: the output is not programmed and the monitor has no signal\n");
    if (Sim.OutputOn)
    {
        Allocation = SimFindAllocation(Arg->hPrimaryAllocation);
        if (Allocation == NULL || Allocation->Format != Format)
        {
            SimViolation("the primary of the commit has format %d and its mode %d\n",
                         Allocation != NULL ? (int)Allocation->Format : -1, (int)Format);
        }
    }
    (VOID)Sim.Engine.DxgkDdiSetVidPnSourceVisibility(Context, &Hidden);
    (VOID)Sim.Engine.DxgkDdiControlInterrupt(Context, DXGK_INTERRUPT_CRTC_VSYNC, FALSE);
    return Status;
}

static NTSTATUS
APIENTRY
SimSetVidPnSourceVisibility(
    _In_ PVOID Context,
    _In_ CONST DXGKARG_SETVIDPNSOURCEVISIBILITY *Arg)
{
    if (Arg->Visible && Sim.Primary == NULL)
    {
        SimViolation("source %u made visible without a primary, which does nothing\n", Arg->VidPnSourceId);
        return STATUS_SUCCESS;
    }
    if (Arg->Visible && !Sim.AddressProgrammed)
        SimViolation("source %u made visible before the address of its primary\n", Arg->VidPnSourceId);
    if (Sim.Visible != Arg->Visible)
        SimPrint("source %u visible %u\n", Arg->VidPnSourceId, Arg->Visible);
    Sim.Visible = Arg->Visible;
    if (Arg->Visible && !Sim.OutputOn)
        return STATUS_SUCCESS;
    return Sim.Engine.DxgkDdiSetVidPnSourceVisibility(Context, Arg);
}

static NTSTATUS
APIENTRY
SimControlInterrupt(
    _In_ PVOID Context,
    _In_ CONST DXGK_INTERRUPT_TYPE Type,
    _In_ BOOLEAN Enable)
{
    if (Type == DXGK_INTERRUPT_CRTC_VSYNC && Enable)
    {
        SimPrint("v-sync interrupt enabled, the head %s\n", Sim.OutputOn ? "is on" : "is off and does not take it");
        if (!Sim.OutputOn)
            return STATUS_SUCCESS;
    }
    return Sim.Engine.DxgkDdiControlInterrupt(Context, Type, Enable);
}

static NTSTATUS
APIENTRY
SimQueryInterface(
    _In_ PVOID Context,
    _In_ PQUERY_INTERFACE Interface)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Interface);

    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS
APIENTRY
SimSetVidPnSourceAddress(
    _In_ PVOID Context,
    _In_ CONST DXGKARG_SETVIDPNSOURCEADDRESS *Arg)
{
    DXGKARG_SETVIDPNSOURCEADDRESS Address = *Arg;
    PSIM_ALLOCATION Allocation = SimFindAllocation(Arg->hAllocation);
    BOOLEAN Same = Sim.AddressProgrammed && Sim.Primary == Arg->hAllocation &&
                   Sim.PrimaryAddress == (ULONGLONG)Arg->PrimaryAddress.QuadPart;

    if (Arg->PrimarySegment != SIM_VIDEO_MEMORY)
    {
        SimViolation("primary in segment %u\n", Arg->PrimarySegment);
        return STATUS_GRAPHICS_INVALID_ALLOCATION_USAGE;
    }
    if (!Arg->Flags.ModeChange && Same)
    {
        /* The desktop is copied to the primary on screen: there is nothing to flip */
        if (InterlockedIncrement(&Sim.RepeatedFlips) == 1)
            SimViolation("flip to the primary that is already on screen\n");
    }
    else
    {
        SimPrint("scan out %p at 0x%I64x of segment %u, flags 0x%x\n", Arg->hAllocation,
                 Arg->PrimaryAddress.QuadPart, Arg->PrimarySegment, Arg->Flags.Value);
    }
    if (!Arg->Flags.ModeChange && !Sim.AddressProgrammed)
        SimViolation("flip to %p before the mode change of the source\n", Arg->hAllocation);
    if (Allocation == NULL || !Allocation->Filled)
        SimPrint("the primary %p has no contents yet\n", Arg->hAllocation);
    Sim.Primary = Arg->hAllocation;
    Sim.PrimaryAddress = Arg->PrimaryAddress.QuadPart;
    Sim.AddressProgrammed = TRUE;
    Address.PrimarySegment = SOFTGPU_SEGMENT_ID;
    Address.PrimaryAddress.QuadPart += Sim.Device->FrameBufferPhys.QuadPart;
    return Sim.Engine.DxgkDdiSetVidPnSourceAddress(Context, &Address);
}

static NTSTATUS
APIENTRY
SimGetNodeMetadata(
    _In_ PVOID Context,
    _In_ UINT Node,
    _Out_ DXGKARG_GETNODEMETADATA *Arg)
{
    UNREFERENCED_PARAMETER(Context);

    if (Node >= SIM_NODES)
        return STATUS_INVALID_PARAMETER;
    SoftGpuPlatformFillNodeMetadata(Node, Arg);
    return STATUS_SUCCESS;
}

/* ADAPTER *******************************************************************/

static NTSTATUS
APIENTRY
SimQueryAdapterInfo(
    _In_ PVOID Context,
    _In_ CONST DXGKARG_QUERYADAPTERINFO *Arg)
{
    PSOFTGPU_DEVICE Device = Context;
    DXGKARG_QUERYADAPTERINFO Full;
    PDXGK_QUERYSEGMENTOUT3 Out;
    PDXGK_DRIVERCAPS Caps;
    NTSTATUS Status;

    switch (Arg->Type)
    {
        case DXGKQAITYPE_DRIVERCAPS:
            /* The structure of WDDM 1.3 is shorter than the one the engine fills */
            Caps = ExAllocatePoolWithTag(PagedPool, sizeof(*Caps), SIM_TAG);
            if (Caps == NULL)
                return STATUS_INSUFFICIENT_RESOURCES;
            Full = *Arg;
            Full.pOutputData = Caps;
            Full.OutputDataSize = sizeof(*Caps);
            Status = Sim.Engine.DxgkDdiQueryAdapterInfo(Context, &Full);
            if (!NT_SUCCESS(Status))
            {
                ExFreePoolWithTag(Caps, SIM_TAG);
                return Status;
            }
            Caps->HighestAcceptableAddress.QuadPart = 0xFFFFFFFFFFULL;
            Caps->SchedulingCaps.MultiEngineAware = 1;
            Caps->GpuEngineTopology.NbAsymetricProcessingNodes = SIM_NODES;
            Caps->MemoryManagementCaps.Value = 0x11;
            Caps->MemoryManagementCaps.PagingNode = SIM_PAGING_NODE;
            RtlCopyMemory(Arg->pOutputData, Caps, min(Arg->OutputDataSize, sizeof(*Caps)));
            ExFreePoolWithTag(Caps, SIM_TAG);
            return STATUS_SUCCESS;

        case DXGKQAITYPE_QUERYSEGMENT3:
            Out = Arg->pOutputData;
            if (Out == NULL || Arg->OutputDataSize < sizeof(*Out))
                return STATUS_INVALID_PARAMETER;
            if (Out->pSegmentDescriptor != NULL)
            {
                PDXGK_SEGMENTDESCRIPTOR3 Segment = Out->pSegmentDescriptor;

                RtlZeroMemory(Segment, 2 * sizeof(*Segment));
                Segment[0].Flags.Value = 0x191;
                Segment[0].Size = (SIZE_T)SIM_APERTURE_PAGES << PAGE_SHIFT;
                Segment[0].CommitLimit = Segment[0].Size;
                Segment[1].Flags.Value = 0x400;
                Segment[1].Size = Device->FrameBufferSize;
                Segment[1].CommitLimit = Segment[1].Size;
            }
            Out->NbSegment = 2;
            Out->PagingBufferSegmentId = SIM_APERTURE;
            Out->PagingBufferSize = 0x10000;
            Out->PagingBufferPrivateDataSize = SIM_PRIVATE_SIZE;
            return STATUS_SUCCESS;

        case DXGKQAITYPE_QUERYSEGMENT:
            return STATUS_NOT_SUPPORTED;

        default:
            return Sim.Engine.DxgkDdiQueryAdapterInfo(Context, Arg);
    }
}

static NTSTATUS
APIENTRY
SimStartDevice(
    _In_ PVOID Context,
    _In_ PDXGK_START_INFO StartInfo,
    _In_ PDXGK_INTERFACE Interface,
    _Out_ PULONG Sources,
    _Out_ PULONG Children)
{
    NTSTATUS Status;
    ULONG Node;

    if (Sim.Pte == NULL)
        Sim.Pte = ExAllocatePoolWithTag(NonPagedPool, SIM_APERTURE_PAGES * sizeof(SIM_PTE), SIM_TAG);
    if (Sim.Pte == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(Sim.Pte, SIM_APERTURE_PAGES * sizeof(SIM_PTE));
    RtlZeroMemory(Sim.Nodes, sizeof(Sim.Nodes));
    RtlZeroMemory(Sim.SystemContext, sizeof(Sim.SystemContext));
    for (Node = 0; Node < SIM_NODES; ++Node)
        KeInitializeDpc(&Sim.Nodes[Node].Dpc, SimNodeDpc, (PVOID)(ULONG_PTR)Node);
    Sim.Device = Context;
    Sim.Stopped = FALSE;
    Sim.Primary = NULL;
    Sim.AddressProgrammed = FALSE;
    Sim.OutputOn = FALSE;
    Sim.Visible = FALSE;
    Status = Sim.Engine.DxgkDdiStartDevice(Context, StartInfo, Interface, Sources, Children);
    SimPrint("start 0x%08lx, %lu MB of VGA memory%s\n", Status, Sim.VramSize >> 20,
             Sim.NeverCompletes ? ", the paging node never completes" : "");
    return Status;
}

static NTSTATUS
APIENTRY
SimStopDevice(
    _In_ PVOID Context)
{
    ULONG Node, Mapped = 0, Page;
    KIRQL OldIrql;

    KeAcquireSpinLock(&Sim.Lock, &OldIrql);
    Sim.Stopped = TRUE;
    KeReleaseSpinLock(&Sim.Lock, OldIrql);
    for (Node = 0; Node < SIM_NODES; ++Node)
        KeRemoveQueueDpc(&Sim.Nodes[Node].Dpc);
    KeFlushQueuedDpcs();
    for (Page = 0; Page < SIM_APERTURE_PAGES; ++Page)
        Mapped += Sim.Pte[Page].Va != NULL;
    SimPrint("stop: the monitor %s, repeated flips %ld\n",
             Sim.OutputOn && Sim.DesktopShown ? "showed the desktop" : "did not show the desktop", Sim.RepeatedFlips);
    SimPrint("stop: violations %ld, immediate maps %ld and unmaps %ld, ignored %ld, paging packets %ld, "
             "rendering packets %ld, aperture pages still mapped %lu\n",
             Sim.Violations, Sim.ImmediateMaps, Sim.ImmediateUnmaps, Sim.IgnoredOperations,
             Sim.PagingPackets, Sim.Presents, Mapped);
    RtlZeroMemory(Sim.Pte, SIM_APERTURE_PAGES * sizeof(SIM_PTE));
    SimTrimRanges(TRUE);
    return Sim.Engine.DxgkDdiStopDevice(Context);
}

/* ENTRY POINT ***************************************************************/

/* What the display library that Windows links into a WDDM 1.x miniport does */
static NTSTATUS
SimQueryInitializeEntry(
    _Out_ PWDDM13_INITIALIZE *Initialize)
{
    UNICODE_STRING Service = RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\DXGKrnl");
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\DxgKrnl");
    PDEVICE_OBJECT DeviceObject;
    PFILE_OBJECT FileObject;
    IO_STATUS_BLOCK IoStatus;
    PVOID Entry = NULL;
    NTSTATUS Status;
    KEVENT Event;
    PIRP Irp;

    Status = ZwLoadDriver(&Service);
    if (!NT_SUCCESS(Status) && Status != STATUS_IMAGE_ALREADY_LOADED)
        return Status;
    Status = IoGetDeviceObjectPointer(&Name, FILE_READ_DATA, &FileObject, &DeviceObject);
    if (!NT_SUCCESS(Status))
        return Status;
    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Irp = IoBuildDeviceIoControlRequest(IOCTL_DXGKRNL_GET_FULL_INIT_ENTRY_1X, DeviceObject, NULL, 0,
                                        &Entry, sizeof(Entry), TRUE, &Event, &IoStatus);
    if (Irp == NULL)
    {
        ObDereferenceObject(FileObject);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Status = IoCallDriver(DeviceObject, Irp);
    if (Status == STATUS_PENDING)
    {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = IoStatus.Status;
    }
    ObDereferenceObject(FileObject);
    if (NT_SUCCESS(Status) && Entry == NULL)
        Status = STATUS_NOT_SUPPORTED;
    *Initialize = (PWDDM13_INITIALIZE)Entry;
    return Status;
}

/* The DriverEntry of the engine calls this one instead of DxgkInitialize */
NTSTATUS
APIENTRY
Wddm13Initialize(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PDRIVER_INITIALIZATION_DATA InitData)
{
    PWDDM13_INITIALIZE Initialize;
    NTSTATUS Status;

    KeInitializeSpinLock(&Sim.Lock);
    InitializeListHead(&Sim.Allocations);
    InitializeListHead(&Sim.Ranges);
    Sim.Engine = *InitData;

    InitData->DxgkDdiStartDevice = SimStartDevice;
    InitData->DxgkDdiStopDevice = SimStopDevice;
    InitData->DxgkDdiQueryAdapterInfo = SimQueryAdapterInfo;
    InitData->DxgkDdiGetNodeMetadata = SimGetNodeMetadata;
    InitData->DxgkDdiGetStandardAllocationDriverData = SimGetStandardAllocationDriverData;
    InitData->DxgkDdiCreateAllocation = SimCreateAllocation;
    InitData->DxgkDdiDestroyAllocation = SimDestroyAllocation;
    InitData->DxgkDdiOpenAllocation = SimOpenAllocation;
    InitData->DxgkDdiCreateContext = SimCreateContext;
    InitData->DxgkDdiDestroyContext = SimDestroyContext;
    InitData->DxgkDdiBuildPagingBuffer = SimBuildPagingBuffer;
    InitData->DxgkDdiPresent = SimPresent;
    InitData->DxgkDdiRender = SimRender;
    InitData->DxgkDdiPatch = SimPatch;
    InitData->DxgkDdiSubmitCommand = SimSubmitCommand;
    InitData->DxgkDdiQueryCurrentFence = SimQueryCurrentFence;
    InitData->DxgkDdiResetFromTimeout = SimResetFromTimeout;
    InitData->DxgkDdiSetVidPnSourceAddress = SimSetVidPnSourceAddress;
    InitData->DxgkDdiSetVidPnSourceVisibility = SimSetVidPnSourceVisibility;
    InitData->DxgkDdiCommitVidPn = SimCommitVidPn;
    InitData->DxgkDdiControlInterrupt = SimControlInterrupt;
    InitData->DxgkDdiQueryInterface = SimQueryInterface;

    /* The table of the real driver ends with the ones of WDDM 1.3, and has no
     * multiplane overlays: the desktop has to go through its Present. */
    InitData->DxgkDdiSetDisplayPrivateDriverFormat = NULL;
    InitData->DxgkDdiCancelCommand = NULL;
    InitData->DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay = NULL;
    InitData->DxgkDdiNotifySurpriseRemoval = NULL;
    InitData->DxgkDdiCheckMultiPlaneOverlaySupport = NULL;
    RtlZeroMemory((PUCHAR)InitData + FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRenderGdi),
                  sizeof(*InitData) - FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRenderGdi));

    Status = SimQueryInitializeEntry(&Initialize);
    if (NT_SUCCESS(Status))
        Status = Initialize(DriverObject, RegistryPath, InitData);
    SimPrint("interface 0x%x registered: 0x%08lx\n", InitData->Version, Status);
    return Status;
}
