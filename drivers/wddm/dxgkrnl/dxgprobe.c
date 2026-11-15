/*
 * PROJECT:     ReactOS WDDM - dxgkrnl
 * PURPOSE:     Experimentos sobre la salida de video con nvlddmkm arrancado
 *
 * Con el driver arrancado el monitor pierde la senal. Aqui hay dos
 * experimentos, separados en el tiempo para que uno no tape al otro:
 *
 * C) QUE LA BIOS DE VIDEO VUELVA A ENCENDER LA SALIDA (a los 60 y a los
 *    75 segundos del arranque del miniport). El monitor no se queda en
 *    negro, pierde la senal: ver ProbeBiosSetMode.
 *
 *    Hubo antes un experimento A (commit 6a4c75eb50c) que ponia el bit 0
 *    del registro 0x6194E8 de BAR0 creyendo que devolvia la salida a la
 *    VGA. NO es asi en esta tarjeta: el bit no se queda puesto y la
 *    escritura borra los bits 0x1F0F0000 del registro. Se retiro. Las
 *    lecturas de ese registro se dejan en la traza.
 *
 * B) QUE PIDE EL MINIPORT PARA UNA SUPERFICIE PRIMARIA (a los 90
 *    segundos). Son consultas: DxgkDdiQueryAdapterInfo (capacidades y
 *    segmentos de memoria de video) y
 *    DxgkDdiGetStandardAllocationDriverData (los datos privados de una
 *    primaria compartida). Las estructuras se declaran aqui con el layout
 *    de Windows x86 y las respuestas se vuelcan en crudo.
 *
 * ES DIAGNOSTICO. El experimento C reprograma la tarjeta a espaldas del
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

/*
 * Experimento C: que la BIOS de la tarjeta vuelva a encender la salida.
 *
 * El monitor no se queda en negro: pierde la senal al arrancar el miniport
 * (LED en naranja, "sin senal"). Los registros VGA estan bien programados,
 * lo que falta es la salida. VgaSave fija su modo escribiendo los
 * registros a mano; la BIOS de video (INT 10h) hace ademas lo que es
 * propio de la tarjeta: encender el conversor y las sincronias.
 *
 * Se llama a la BIOS con el emulador x86 de la HAL (x86BiosCall, el mismo
 * que usa videoprt). Primero el modo 12h (640x480, 16 colores) y, en un
 * segundo intento, un modo VBE. Despues de cada uno se escribe un texto
 * con el teletipo de la BIOS, para que haya algo que ver.
 */
typedef struct _PROBE_BIOS_REGISTERS
{
    ULONG Eax;
    ULONG Ecx;
    ULONG Edx;
    ULONG Ebx;
    ULONG Ebp;
    ULONG Esi;
    ULONG Edi;
    USHORT SegDs;
    USHORT SegEs;
} PROBE_BIOS_REGISTERS;

typedef BOOLEAN (NTAPI *PROBE_BIOS_CALL)(ULONG Interrupt, PROBE_BIOS_REGISTERS *Registers);

static PROBE_BIOS_CALL g_ProbeBiosCall = NULL;

static
BOOLEAN
ProbeInt10(
    _In_ ULONG Eax,
    _In_ ULONG Ebx,
    _Out_opt_ PULONG EaxOut,
    _Out_opt_ PULONG EbxOut)
{
    PROBE_BIOS_REGISTERS Registers;
    BOOLEAN Success;

    if (!g_ProbeBiosCall)
    {
        UNICODE_STRING Name = RTL_CONSTANT_STRING(L"x86BiosCall");

        g_ProbeBiosCall = (PROBE_BIOS_CALL)MmGetSystemRoutineAddress(&Name);
        if (!g_ProbeBiosCall)
        {
            DPRINT1("DxgKrnl: probe C: la HAL no exporta x86BiosCall\n");
            return FALSE;
        }
    }

    RtlZeroMemory(&Registers, sizeof(Registers));
    Registers.Eax = Eax;
    Registers.Ebx = Ebx;

    Success = g_ProbeBiosCall(0x10, &Registers);

    if (EaxOut)
        *EaxOut = Registers.Eax;
    if (EbxOut)
        *EbxOut = Registers.Ebx;

    return Success;
}

/* Texto por el teletipo de la BIOS (AH = 0Eh), en blanco */
static
VOID
ProbeBiosPrint(
    _In_ PCSTR Text)
{
    while (*Text)
    {
        ProbeInt10(0x0E00 | (UCHAR)*Text, 0x000F, NULL, NULL);
        Text++;
    }
}

static
VOID
ProbeBiosSetMode(
    _In_ ULONG Attempt)
{
    ULONG Eax = 0, Ebx = 0;
    BOOLEAN Success;

    DxgkIntProbeHardware(Attempt == 0 ? "C1 antes" : "C2 antes");

    /* El modo actual segun la BIOS: sirve para saber que la llamada funciona */
    Success = ProbeInt10(0x0F00, 0, &Eax, &Ebx);
    DPRINT1("DxgKrnl: probe C: INT 10h AH=0Fh -> %d, eax %08lx ebx %08lx (modo actual %02lx)\n",
            Success, Eax, Ebx, Eax & 0xFF);
    if (!Success)
        return;

    if (Attempt == 0)
    {
        DPRINT1("DxgKrnl: probe C1: INT 10h AX=0012h (640x480, 16 colores)...\n");
        Success = ProbeInt10(0x0012, 0, &Eax, &Ebx);
        DPRINT1("DxgKrnl: probe C1: -> %d, eax %08lx\n", Success, Eax);
    }
    else
    {
        DPRINT1("DxgKrnl: probe C2: INT 10h AX=4F02h BX=0101h (VBE 640x480, 256 colores)...\n");
        Success = ProbeInt10(0x4F02, 0x0101, &Eax, &Ebx);
        DPRINT1("DxgKrnl: probe C2: -> %d, eax %08lx (004f = aceptado)\n", Success, Eax);
    }

    ProbeBiosPrint("\r\n\r\n  ReactOS + nvlddmkm: la BIOS de video ha fijado este modo.\r\n");
    ProbeBiosPrint(Attempt == 0 ? "  Experimento C1 (modo 12h).\r\n"
                                : "  Experimento C2 (VBE 101h).\r\n");

    DxgkIntProbeHardware(Attempt == 0 ? "C1 despues" : "C2 despues");
    DPRINT1("DxgKrnl: probe C%lu: MIRA EL MONITOR AHORA\n", Attempt + 1);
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

/*
 * ProbeCreateAllocation: crea la asignacion de la superficie primaria y le
 * dice al driver donde esta, que es el paso que enciende la salida.
 *
 * El miniport ya ha dicho como se crea: GetStandardAllocationDriverData
 * devuelve los datos privados (508 bytes con la firma "NVDA"/"NVKM" de
 * NVIDIA) y el kernel tiene que crear la asignacion con ellos. El driver
 * responde con un handle y con la direccion fisica, que es la que va en
 * SetVidPnSourceAddress.
 *
 * Esto cambia el estado del driver, a diferencia de las consultas. Por eso
 * va en su propio work item (DelayedWorkQueue), no en un DPC: si el miniport
 * encola trabajo y lo espera, el watchdog del kernel ("DPC routine > 1 sec")
 * no salta porque no estamos en un DPC.
 */
static
VOID
ProbeCreateAllocation(VOID)
{
    PROBE_DDI GetStandard = (PROBE_DDI)g_MiniportInitData.DxgkDdiGetStandardAllocationDriverData;
    PROBE_DDI CreateAllocation = (PROBE_DDI)g_MiniportInitData.DxgkDdiCreateAllocation;
    PROBE_DDI SetSourceAddress = (PROBE_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress;
    PVOID Context = g_MiniportDeviceContext;
    PUCHAR PrivateData = NULL;
    ULONG PrivateSize = 0;
    ULONG ResourceSize = 0;
    NTSTATUS Status;
    BOOLEAN GotData = FALSE;

    DPRINT1("DxgKrnl: probe: creando la superficie primaria\n");

    if (!ProbeInMiniport(GetStandard) || !ProbeInMiniport(CreateAllocation))
    {
        DPRINT1("DxgKrnl: probe: el miniport no tiene GetStandardAllocationDriverData o CreateAllocation\n");
        return;
    }

    /* 1. Los datos privados de la primaria */
    {
        PROBE_GETSTANDARDALLOCATION Arg;
        PROBE_SHAREDPRIMARY Primary;

        /*
         * Los datos de la primaria van en pData. Sin ellos el driver
         * busca una superficie que no existe y desreferencia un puntero
         * nulo: con pData = NULL, GetStandardAllocationDriverData lee en
         * [NULL+0x14] y peta (nvlddmkm+0xB39B4, CR2 = 0x14).
         */
        Primary.Width = 1024;
        Primary.Height = 768;
        Primary.Format = 22;            /* X8R8G8B8 */
        Primary.RefreshNumerator = 60;
        Primary.RefreshDenominator = 1;
        Primary.VidPnSourceId = 0;

        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.StandardAllocationType = 1;
        Arg.pData = &Primary;

        /*
         * El protocolo es de dos fases. En la primera el driver solo dice
         * de quantos bytes necesita cada cosa (los llama "tamanos"); en la
         * segunda el kernel le da los buffers y el driver escribe dentro.
         * Con solo la primera fase no hay datos: el puntero sigue a NULL.
         */
        Status = GetStandard(Context, &Arg);
        DPRINT1("DxgKrnl: probe: GetStandardAllocationDriverData (tamanos) -> 0x%lx\n", (ULONG)Status);
        if (!NT_SUCCESS(Status))
            return;

        PrivateSize = Arg.AllocationPrivateDriverDataSize;
        ResourceSize = Arg.ResourcePrivateDriverDataSize;
        DPRINT1("DxgKrnl: probe: datos privados %lu bytes (recurso %lu)\n",
                PrivateSize, ResourceSize);
        GotData = TRUE;

        if ((PrivateSize == 0) || (PrivateSize > 0x800) ||
            (ResourceSize > 0x800))
        {
            DPRINT1("DxgKrnl: probe: tamanos no utilizables\n");
            GotData = FALSE;
        }
    }

    if (GotData)
    {
        /* Segunda fase: los buffers. El de la asignacion en el principio
           del buffer, el del recurso detras. */
        PUCHAR Buffer = ExAllocatePoolWithTag(NonPagedPool, 0x2000, PROBE_TAG);
        PROBE_GETSTANDARDALLOCATION Arg;
        PROBE_SHAREDPRIMARY Primary;

        if (!Buffer)
        {
            DPRINT1("DxgKrnl: probe: sin memoria para los buffers\n");
            return;
        }

        RtlZeroMemory(Buffer, 0x2000);

        Primary.Width = 1024;
        Primary.Height = 768;
        Primary.Format = 22;            /* X8R8G8B8 */
        Primary.RefreshNumerator = 60;
        Primary.RefreshDenominator = 1;
        Primary.VidPnSourceId = 0;

        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.StandardAllocationType = 1;
        Arg.pData = &Primary;
        Arg.pAllocationPrivateDriverData = Buffer;
        Arg.AllocationPrivateDriverDataSize = PrivateSize;
        Arg.pResourcePrivateDriverData = ResourceSize ? (Buffer + 0x1000) : NULL;
        Arg.ResourcePrivateDriverDataSize = ResourceSize;

        Status = GetStandard(Context, &Arg);
        DPRINT1("DxgKrnl: probe: GetStandardAllocationDriverData (datos) -> 0x%lx\n", (ULONG)Status);
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(Buffer, PROBE_TAG);
            return;
        }

        PrivateData = Buffer;
        ProbeDump("primaria", Buffer, min(64, (PrivateSize + 31) / 32 * 8));
    }

    if (!GotData || !PrivateData)
    {
        DPRINT1("DxgKrnl: probe: no hay datos privados utilizables\n");
        return;
    }

    /*
     * 2. La asignacion. El driver contestaba INVALID_PARAMETER, asi que
     * se prueban varias combinaciones en el mismo arranque en vez de uno
     * por arranque. Las diferencias son los flags (CpuVisible solo vale
     * con ExistingSysMem), la alineacion (0 no es una alineacion) y los
     * conjuntos de segmentos (el driver dio 2 segmentos, el bit 0 es el
     * primero).
     */
    {
        /*
         * Variantes. Lo que mas se ha probado ya (flags, alineacion y
         * conjuntos de segmentos) no era: el driver devolvia
         * INVALID_PARAMETER en todos los casos. Lo que queda, y es lo que
         * hace Windows, es pasarle los 508 bytes de datos privados (la
         * firma "NVDA") como pPrivateDriverData de la asignacion: en
         * Windows la superficie primaria lleva esos datos.
         *
         * Ademas se prueba con hResource no nulo (un handle de nuestra
         * tabla), que en Windows es un handle real y no NULL.
         */
        static const struct { ULONG Flags; ULONG Alignment; ULONG SegSet; ULONG Size; BOOLEAN WithPrivate; BOOLEAN WithResource; } Variants[] =
        {
            { 0x00000000,  512, 0x1, 1024 * 768 * 4, TRUE,  FALSE },
            { 0x00000000,  512, 0x1, 1024 * 768 * 4, FALSE, TRUE  },
            { 0x00000000,  512, 0x1, 1024 * 768 * 4, TRUE,  TRUE  },
            { 0x00000001,  512, 0x1, 1024 * 768 * 4, TRUE,  TRUE  },
            { 0x00000011,  512, 0x1, 1024 * 768 * 4, TRUE,  TRUE  },
            { 0x00000000,    0, 0x1, 1024 * 768 * 4, TRUE,  FALSE },
        };
        ULONG Variant;

        for (Variant = 0; Variant < RTL_NUMBER_OF(Variants); Variant++)
        {
            DXGKARG_CREATEALLOCATION Arg;
            DXGK_ALLOCATIONINFO Info;

            RtlZeroMemory(&Arg, sizeof(Arg));
            RtlZeroMemory(&Info, sizeof(Info));

            Arg.pPrivateDriverData = PrivateData;
            Arg.PrivateDriverDataSize = PrivateSize;
            Arg.NumAllocations = 1;
            Arg.pAllocationInfo = &Info;
            Arg.hResource = Variants[Variant].WithResource ?
                (PVOID)DxgkIntCreateHandle(0x52455300 /* 'RES\0' */, PrivateData, PrivateSize) :
                NULL;
            Arg.Flags.Value = 0;

            Info.pPrivateDriverData = Variants[Variant].WithPrivate ? PrivateData : NULL;
            Info.PrivateDriverDataSize = Variants[Variant].WithPrivate ? PrivateSize : 0;
            Info.Alignment = Variants[Variant].Alignment;
            Info.Size = Variants[Variant].Size;
            Info.PreferredSegment.SegmentId0 = 0;
            Info.PreferredSegment.Direction0 = 0;
            Info.SupportedReadSegmentSet = Variants[Variant].SegSet;
            Info.SupportedWriteSegmentSet = Variants[Variant].SegSet;
            Info.EvictionSegmentSet = Variants[Variant].SegSet;
            Info.Flags.Value = Variants[Variant].Flags;

            Status = CreateAllocation(Context, &Arg);
            DPRINT1("DxgKrnl: probe: CreateAllocation[%lu] flags 0x%lx align %lu seg 0x%lx size %lu privado %lu recurso %p -> 0x%lx, handle %p, size %lu\n",
                    Variant, Variants[Variant].Flags, Variants[Variant].Alignment,
                    Variants[Variant].SegSet, Variants[Variant].Size,
                    Variants[Variant].WithPrivate ? PrivateSize : 0,
                    Arg.hResource,
                    (ULONG)Status, Info.hAllocation, (ULONG)Info.Size);
            if (!NT_SUCCESS(Status))
                continue;

            /* 3. El source address: esto es lo que enciende la salida */
            if (ProbeInMiniport(SetSourceAddress))
            {
                DXGKARG_SETVIDPNSOURCEADDRESS SourceArg;

                RtlZeroMemory(&SourceArg, sizeof(SourceArg));
                SourceArg.VidPnSourceId = 0;
                SourceArg.PrimarySegment = 0;
                SourceArg.hAllocation = Info.hAllocation;
                SourceArg.ContextCount = 0;

                Status = SetSourceAddress(Context, &SourceArg);
                DPRINT1("DxgKrnl: probe: SetVidPnSourceAddress[%lu] -> 0x%lx\n",
                        Variant, (ULONG)Status);
                if (NT_SUCCESS(Status))
                    break;
            }
            else
            {
                DPRINT1("DxgKrnl: probe: el miniport no tiene SetVidPnSourceAddress\n");
                break;
            }
        }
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
            /* DXGK_SEGMENTDESCRIPTOR en x86: BaseAddress (8),
               CpuTranslatedAddress (8), Size (8), NbOfBanks (4),
               pBankRangeTable (4), CommitLimit (4), Flags (4) = 40. */
            ULONG Stride = 40;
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
                {
                    ProbeDump("segmento", Buffer + Segment * Stride, 48);
                    ProbeDump("segmento+30", Buffer + Segment * Stride + 30, 16);
                }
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

/*
 * El experimento C (programar la BIOS de video con INT 10h) choca con el
 * miniport en la maquina real: con el modo a medio fijar, un temporizador de
 * nvlddmkm se queda mas de un segundo sondeando un registro y el kernel de
 * depuracion entra en el depurador ("DPC routine > 1 sec"). El sistema se
 * quedaba parado en cada arranque, asi que se desactivo (commit
 * bc5dfdce00e).
 *
 * El experimento B (las consultas al miniport) no programa nada: solo
 * pregunta. Por eso se puede reactivar sin el C.
 */
static BOOLEAN g_ProbeDoBios = FALSE;

static
VOID
NTAPI
ProbeWorker(
    _In_ PVOID Parameter)
{
    LARGE_INTEGER Due;

    UNREFERENCED_PARAMETER(Parameter);

    if (g_ProbeDoBios && (g_ProbeStage < 2))
    {
        ProbeBiosSetMode(g_ProbeStage);
        g_ProbeStage++;

        /* El siguiente paso, 15 segundos despues */
        Due.QuadPart = -15LL * 10000000LL;
        KeSetTimer(&g_ProbeTimer, Due, &g_ProbeDpc);
        return;
    }

    if (g_ProbeStage < 3)
    {
        g_ProbeStage = 3;
        DxgkIntProbeHardware("B");
        ProbeQueries();
        ProbeCreateAllocation();
        DxgkIntProbeHardware("tras crear la primaria");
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

    /* Solo el experimento B: son consultas de solo lectura, asi que no
       tocan el estado del miniport y no pueden colgarlo. Va pronto
       porque es el dato que falta para crear la superficie primaria. */
    Due.QuadPart = -20LL * 10000000LL;
    KeSetTimer(&g_ProbeTimer, Due, &g_ProbeDpc);

    DPRINT1("DxgKrnl: probe: experimento B (consultas) en 20 segundos\n");
}
