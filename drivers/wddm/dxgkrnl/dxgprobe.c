/*
 * PROJECT:     ReactOS WDDM - dxgkrnl
 * PURPOSE:     Experimentos sobre la salida de video con nvlddmkm arrancado
 *
 * Con el driver arrancado la pantalla queda en negro. Aqui hay dos
 * experimentos, separados en el tiempo para que uno no tape al otro:
 *
 * A) QUIEN ES EL DUENO DE LA SALIDA (a los 60 segundos del arranque del
 *    miniport, cuando VgaSave ya ha programado su modo). En las GPU de
 *    esta generacion (motor de display tipo GF119, la GK208 lo es) lo que
 *    se escanea no lo decide el CRTC de la VGA sino el motor de display,
 *    que tiene un bit de propiedad: el registro 0x6194E8 de BAR0, bit 0
 *    (1 = la salida es de la VGA), con 0x6100AC como indicador. El dato
 *    sale del driver libre nouveau y NO esta confirmado para esta tarjeta:
 *    por eso primero se lee y se anota, y solo despues se escribe.
 *
 *    El experimento devuelve la propiedad a la VGA. Si el monitor muestra
 *    entonces el escritorio de 640x480, el scanout de la tarjeta funciona
 *    y GDI esta dibujando donde se cree.
 *
 * B) QUE PIDE EL MINIPORT PARA UNA SUPERFICIE PRIMARIA (15 segundos mas
 *    tarde). Son consultas: DxgkDdiQueryAdapterInfo (capacidades y
 *    segmentos de memoria de video) y
 *    DxgkDdiGetStandardAllocationDriverData (los datos privados de una
 *    primaria compartida). Las estructuras se declaran aqui con el layout
 *    de Windows x86 y las respuestas se vuelcan en crudo.
 *
 * ES DIAGNOSTICO. El experimento A escribe en el hardware a espaldas del
 * miniport: el estado en que queda no es de fiar.
 */

#include "dxgkrnl.h"
#include <debug.h>

#define PROBE_TAG 'bpED'

/* BAR0: los registros de la GPU. Se mapean dos trozos. */
#define PROBE_BAR0_SIZE      0x01000000
#define PROBE_DISP_BASE      0x00610000
#define PROBE_DISP_SIZE      0x00010000

static PUCHAR g_ProbePmc = NULL;     /* BAR0 + 0 */
static PUCHAR g_ProbeDisp = NULL;    /* BAR0 + 0x610000 */

static KTIMER g_ProbeTimer;
static KDPC g_ProbeDpc;
static WORK_QUEUE_ITEM g_ProbeWorkItem;
static ULONG g_ProbeStage = 0;
static BOOLEAN g_ProbeArmed = FALSE;

static
ULONG
ProbeDispRead(
    _In_ ULONG Register)
{
    return READ_REGISTER_ULONG((PULONG)(g_ProbeDisp + (Register - PROBE_DISP_BASE)));
}

static
VOID
ProbeDispWrite(
    _In_ ULONG Register,
    _In_ ULONG Value)
{
    WRITE_REGISTER_ULONG((PULONG)(g_ProbeDisp + (Register - PROBE_DISP_BASE)), Value);
}

static
BOOLEAN
ProbeMapBar0(VOID)
{
    PCM_RESOURCE_LIST List = g_MiniportResourceList;
    PCM_PARTIAL_RESOURCE_LIST Partials;
    ULONG Index;

    if (g_ProbeDisp)
        return TRUE;

    if (!List || List->Count == 0)
        return FALSE;

    /* La lista que se le entrega al miniport tiene el mismo layout que la
       de ReactOS (ver dxgkrnlcb.c). BAR0 es la memoria de 16 MB. */
    Partials = &List->List[0].PartialResourceList;
    for (Index = 0; Index < Partials->Count; Index++)
    {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR Desc = &Partials->PartialDescriptors[Index];

        if (Desc->Type == CmResourceTypeMemory &&
            Desc->u.Memory.Length == PROBE_BAR0_SIZE)
        {
            PHYSICAL_ADDRESS Address = Desc->u.Memory.Start;

            g_ProbePmc = MmMapIoSpace(Address, PAGE_SIZE, MmNonCached);
            Address.QuadPart += PROBE_DISP_BASE;
            g_ProbeDisp = MmMapIoSpace(Address, PROBE_DISP_SIZE, MmNonCached);

            DPRINT1("DxgKrnl: probe: BAR0 en 0x%lx, registros en %p y %p\n",
                    Desc->u.Memory.Start.LowPart, g_ProbePmc, g_ProbeDisp);
            return (g_ProbePmc && g_ProbeDisp);
        }
    }

    DPRINT1("DxgKrnl: probe: no se encuentra BAR0 en los recursos\n");
    return FALSE;
}

/*
 * DxgkIntProbeHardware: anota el estado de la salida. Solo lee.
 */
VOID
DxgkIntProbeHardware(
    _In_ PCSTR When)
{
    UCHAR Misc, Sr1, Cr17, Attr;

    if (!ProbeMapBar0())
        return;

    Misc = READ_PORT_UCHAR((PUCHAR)0x3CC);
    WRITE_PORT_UCHAR((PUCHAR)0x3C4, 0x01);
    Sr1 = READ_PORT_UCHAR((PUCHAR)0x3C5);
    WRITE_PORT_UCHAR((PUCHAR)0x3D4, 0x17);
    Cr17 = READ_PORT_UCHAR((PUCHAR)0x3D5);
    Attr = READ_PORT_UCHAR((PUCHAR)0x3C0);

    DPRINT1("DxgKrnl: probe [%s]: BOOT0 %08lx | 6100ac %08lx 610024 %08lx 6194e8 %08lx | VGA misc %02x sr1 %02x cr17 %02x attr %02x\n",
            When,
            READ_REGISTER_ULONG((PULONG)g_ProbePmc),
            ProbeDispRead(0x6100AC),
            ProbeDispRead(0x610024),
            ProbeDispRead(0x6194E8),
            Misc, Sr1, Cr17, Attr);
}

/* Experimento A: devolver la salida a la VGA */
static
VOID
ProbeGiveOutputToVga(VOID)
{
    LARGE_INTEGER Delay;
    ULONG Before, Step;

    if (!ProbeMapBar0())
        return;

    DxgkIntProbeHardware("A antes");

    Before = ProbeDispRead(0x6194E8);
    if (Before & 1)
    {
        DPRINT1("DxgKrnl: probe A: la salida YA es de la VGA (6194e8 = %08lx): no se escribe\n",
                Before);
        return;
    }

    DPRINT1("DxgKrnl: probe A: 6194e8 = %08lx, se pone el bit 0 (salida a la VGA)\n", Before);
    ProbeDispWrite(0x6194E8, Before | 1);

    Delay.QuadPart = -500000;   /* 50 ms */
    for (Step = 0; Step < 4; Step++)
    {
        KeDelayExecutionThread(KernelMode, FALSE, &Delay);
        DPRINT1("DxgKrnl: probe A: +%lu ms: 6194e8 = %08lx\n",
                (Step + 1) * 50, ProbeDispRead(0x6194E8));
    }

    DxgkIntProbeHardware("A despues");
    DPRINT1("DxgKrnl: probe A: MIRA EL MONITOR AHORA\n");
}

/*
 * Experimento B: las consultas. Estructuras de Windows x86 (WDDM 1.3).
 */
typedef NTSTATUS (NTAPI *PROBE_DDI)(PVOID Context, PVOID Argument);

#include <pshpack4.h>
typedef struct _PROBE_QUERYADAPTERINFO
{
    ULONG Type;                 /* 1 capacidades, 2/4/5 segmentos */
    PVOID pInputData;
    ULONG InputDataSize;
    PVOID pOutputData;
    ULONG OutputDataSize;
} PROBE_QUERYADAPTERINFO;

typedef struct _PROBE_QUERYSEGMENTOUT
{
    ULONG NbSegment;
    PVOID pSegmentDescriptor;
    ULONG PagingBufferSegmentId;
    ULONG PagingBufferSize;
    ULONG PagingBufferPrivateDataSize;
} PROBE_QUERYSEGMENTOUT;

typedef struct _PROBE_SHAREDPRIMARY
{
    ULONG Width;
    ULONG Height;
    ULONG Format;
    ULONG RefreshNumerator;
    ULONG RefreshDenominator;
    ULONG VidPnSourceId;
} PROBE_SHAREDPRIMARY;

typedef struct _PROBE_GETSTANDARDALLOCATION
{
    ULONG StandardAllocationType;   /* 1 = primaria compartida */
    PVOID pData;
    PVOID pAllocationPrivateDriverData;
    ULONG AllocationPrivateDriverDataSize;
    PVOID pResourcePrivateDriverData;
    ULONG ResourcePrivateDriverDataSize;
} PROBE_GETSTANDARDALLOCATION;
#include <poppack.h>

static
BOOLEAN
ProbeInMiniport(
    _In_opt_ PVOID Routine)
{
    PUCHAR Start;

    if (!Routine || !g_MiniportDriverObject)
        return FALSE;

    Start = (PUCHAR)g_MiniportDriverObject->DriverStart;
    return ((PUCHAR)Routine >= Start &&
            (PUCHAR)Routine < Start + g_MiniportDriverObject->DriverSize);
}

static
VOID
ProbeDump(
    _In_ PCSTR What,
    _In_ PVOID Buffer,
    _In_ ULONG Dwords)
{
    PULONG Data = Buffer;
    ULONG Index;

    for (Index = 0; Index < Dwords; Index += 8)
    {
        DPRINT1("DxgKrnl: probe B: %s +%03lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                What, Index * 4,
                Data[Index], Data[Index + 1], Data[Index + 2], Data[Index + 3],
                Data[Index + 4], Data[Index + 5], Data[Index + 6], Data[Index + 7]);
    }
}

static
VOID
ProbeQueries(VOID)
{
    static const ULONG SegmentTypes[3] = { 5, 4, 2 };
    PROBE_DDI QueryAdapterInfo = (PROBE_DDI)g_MiniportInitData.DxgkDdiQueryAdapterInfo;
    PROBE_DDI GetStandard = (PROBE_DDI)g_MiniportInitData.DxgkDdiGetStandardAllocationDriverData;
    PVOID Context = g_MiniportDeviceContext;
    PROBE_QUERYADAPTERINFO Query;
    PUCHAR Buffer;
    NTSTATUS Status;
    ULONG Size, Index;

    Buffer = ExAllocatePoolWithTag(NonPagedPool, 0x2000, PROBE_TAG);
    if (!Buffer)
        return;

    if (ProbeInMiniport(QueryAdapterInfo))
    {
        /* Capacidades: el tamano exacto de DXGK_DRIVERCAPS depende de la
           version, asi que se prueba de mayor a menor. */
        Status = STATUS_UNSUCCESSFUL;
        for (Size = 0x200; Size >= 0x20; Size -= 4)
        {
            RtlZeroMemory(Buffer, 0x400);
            RtlZeroMemory(&Query, sizeof(Query));
            Query.Type = 1;
            Query.pOutputData = Buffer;
            Query.OutputDataSize = Size;

            Status = QueryAdapterInfo(Context, &Query);
            if (NT_SUCCESS(Status))
                break;
        }

        DPRINT1("DxgKrnl: probe B: DRIVERCAPS -> 0x%lx con tamano 0x%lx\n",
                (ULONG)Status, Size);
        if (NT_SUCCESS(Status))
            ProbeDump("caps", Buffer, 40);

        /* Segmentos de memoria de video */
        for (Index = 0; Index < RTL_NUMBER_OF(SegmentTypes); Index++)
        {
            PROBE_QUERYSEGMENTOUT Out;
            UCHAR In[24];
            ULONG Stride = (SegmentTypes[Index] == 5) ? 48 : 40;
            ULONG Segment;

            RtlZeroMemory(In, sizeof(In));
            RtlZeroMemory(&Out, sizeof(Out));
            RtlZeroMemory(&Query, sizeof(Query));
            Query.Type = SegmentTypes[Index];
            Query.pInputData = In;
            Query.InputDataSize = sizeof(In);
            Query.pOutputData = &Out;
            Query.OutputDataSize = sizeof(Out);

            Status = QueryAdapterInfo(Context, &Query);
            DPRINT1("DxgKrnl: probe B: QUERYSEGMENT tipo %lu -> 0x%lx: %lu segmentos, paginacion: segmento %lu, %lu bytes, privados %lu\n",
                    SegmentTypes[Index], (ULONG)Status, Out.NbSegment,
                    Out.PagingBufferSegmentId, Out.PagingBufferSize,
                    Out.PagingBufferPrivateDataSize);

            if (!NT_SUCCESS(Status) || Out.NbSegment == 0 || Out.NbSegment > 32)
                continue;

            RtlZeroMemory(Buffer, 0x1000);
            Out.pSegmentDescriptor = Buffer;
            Status = QueryAdapterInfo(Context, &Query);
            DPRINT1("DxgKrnl: probe B: QUERYSEGMENT tipo %lu (descriptores de %lu bytes) -> 0x%lx\n",
                    SegmentTypes[Index], Stride, (ULONG)Status);

            if (NT_SUCCESS(Status))
            {
                for (Segment = 0; Segment < Out.NbSegment; Segment++)
                    ProbeDump("segmento", Buffer + Segment * Stride, 16);
                break;
            }
        }
    }
    else
    {
        DPRINT1("DxgKrnl: probe B: el miniport no tiene QueryAdapterInfo\n");
    }

    if (ProbeInMiniport(GetStandard))
    {
        PROBE_GETSTANDARDALLOCATION Arg;
        PROBE_SHAREDPRIMARY Primary;

        Primary.Width = 1024;
        Primary.Height = 768;
        Primary.Format = 22;            /* X8R8G8B8 */
        Primary.RefreshNumerator = 60;
        Primary.RefreshDenominator = 1;
        Primary.VidPnSourceId = 0;

        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.StandardAllocationType = 1;
        Arg.pData = &Primary;

        Status = GetStandard(Context, &Arg);
        DPRINT1("DxgKrnl: probe B: primaria 1024x768: tamanos -> 0x%lx: asignacion %lu bytes, recurso %lu bytes\n",
                (ULONG)Status, Arg.AllocationPrivateDriverDataSize,
                Arg.ResourcePrivateDriverDataSize);

        if (NT_SUCCESS(Status) &&
            Arg.AllocationPrivateDriverDataSize <= 0x800 &&
            Arg.ResourcePrivateDriverDataSize <= 0x800)
        {
            RtlZeroMemory(Buffer, 0x2000);
            Arg.pAllocationPrivateDriverData =
                Arg.AllocationPrivateDriverDataSize ? Buffer : NULL;
            Arg.pResourcePrivateDriverData =
                Arg.ResourcePrivateDriverDataSize ? Buffer + 0x1000 : NULL;

            Status = GetStandard(Context, &Arg);
            DPRINT1("DxgKrnl: probe B: primaria 1024x768: datos -> 0x%lx\n", (ULONG)Status);
            if (NT_SUCCESS(Status) && Arg.AllocationPrivateDriverDataSize)
            {
                ProbeDump("primaria", Buffer,
                          min(64, (Arg.AllocationPrivateDriverDataSize + 31) / 32 * 8));
            }
        }
    }
    else
    {
        DPRINT1("DxgKrnl: probe B: el miniport no tiene GetStandardAllocationDriverData\n");
    }

    ExFreePoolWithTag(Buffer, PROBE_TAG);
}

static
VOID
NTAPI
ProbeWorker(
    _In_ PVOID Parameter)
{
    LARGE_INTEGER Due;

    UNREFERENCED_PARAMETER(Parameter);

    if (g_ProbeStage == 0)
    {
        g_ProbeStage = 1;
        ProbeGiveOutputToVga();

        /* El experimento B, 15 segundos despues */
        Due.QuadPart = -15LL * 10000000LL;
        KeSetTimer(&g_ProbeTimer, Due, &g_ProbeDpc);
    }
    else if (g_ProbeStage == 1)
    {
        g_ProbeStage = 2;
        DxgkIntProbeHardware("B");
        ProbeQueries();
        DxgkIntNvLogDump();
        DPRINT1("DxgKrnl: probe: experimentos terminados\n");
    }
}

static
VOID
NTAPI
ProbeDpcRoutine(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(DeferredContext);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    ExInitializeWorkItem(&g_ProbeWorkItem, ProbeWorker, NULL);
    ExQueueWorkItem(&g_ProbeWorkItem, DelayedWorkQueue);
}

/*
 * DxgkIntProbeSchedule: programa los experimentos. Se llama una vez, tras
 * un DxgkDdiStartDevice correcto.
 */
VOID
DxgkIntProbeSchedule(VOID)
{
    LARGE_INTEGER Due;

    if (g_ProbeArmed)
        return;
    g_ProbeArmed = TRUE;

    KeInitializeTimer(&g_ProbeTimer);
    KeInitializeDpc(&g_ProbeDpc, ProbeDpcRoutine, NULL);

    /* El experimento A, cuando VgaSave ya ha programado su modo */
    Due.QuadPart = -60LL * 10000000LL;
    KeSetTimer(&g_ProbeTimer, Due, &g_ProbeDpc);

    DPRINT1("DxgKrnl: probe: experimento A en 60 segundos, B en 75\n");
}
