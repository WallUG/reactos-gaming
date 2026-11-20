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
 * Acceso a la VRAM por direccion fisica con la ventana PRAMIN de BAR0.
 *
 * BAR0 + 0x700000 es una ventana de 1 MB sobre la VRAM fisica; el registro
 * 0x1700 de BAR0 dice donde empieza (direccion >> 16). El miniport tambien
 * la usa, asi que se guarda y se repone el registro con las interrupciones
 * cortadas.
 */
#define PROBE_BAR0_WINDOW    0x00001700
#define PROBE_PRAMIN_BASE    0x00700000
#define PROBE_PRAMIN_CHUNK   32

static PUCHAR g_ProbeBar0 = NULL;

static
BOOLEAN
ProbeMapWholeBar0(VOID)
{
    PCM_PARTIAL_RESOURCE_LIST Partials;
    ULONG Index;

    if (g_ProbeBar0)
        return TRUE;

    if (!g_MiniportResourceList || g_MiniportResourceList->Count == 0)
        return FALSE;

    Partials = &g_MiniportResourceList->List[0].PartialResourceList;
    for (Index = 0; Index < Partials->Count; Index++)
    {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR Desc = &Partials->PartialDescriptors[Index];

        if (Desc->Type == CmResourceTypeMemory &&
            Desc->u.Memory.Length == PROBE_BAR0_SIZE)
        {
            g_ProbeBar0 = MmMapIoSpace(Desc->u.Memory.Start, PROBE_BAR0_SIZE, MmNonCached);
            return (g_ProbeBar0 != NULL);
        }
    }

    return FALSE;
}

static
VOID
ProbeVramAccess(
    _In_ ULONGLONG Physical,
    _Inout_updates_(Words) PULONG Data,
    _In_ ULONG Words,
    _In_ BOOLEAN Write,
    _In_ BOOLEAN Repeat)
{
    PULONG Window = (PULONG)(g_ProbeBar0 + PROBE_BAR0_WINDOW);
    PUCHAR Pramin = g_ProbeBar0 + PROBE_PRAMIN_BASE + (ULONG)(Physical & 0xFFFF);
    ULONG Done = 0;

    /*
     * Las interrupciones se cortan solo PROBE_PRAMIN_CHUNK palabras cada
     * vez: con un bloque entero de 8 KB seguido (milisegundos, y 384
     * bloques en un volcado completo) el controlador USB del disco de
     * arranque pierde transacciones.
     */
    while (Done < Words)
    {
        ULONG Count = min(Words - Done, PROBE_PRAMIN_CHUNK);
        KIRQL OldIrql;
        ULONG Saved;
        ULONG Index;

        KeRaiseIrql(HIGH_LEVEL, &OldIrql);
        Saved = READ_REGISTER_ULONG(Window);
        WRITE_REGISTER_ULONG(Window, (ULONG)(Physical >> 16));

        for (Index = Done; Index < Done + Count; Index++)
        {
            if (Write)
                WRITE_REGISTER_ULONG((PULONG)(Pramin + Index * 4), Repeat ? Data[0] : Data[Index]);
            else
                Data[Index] = READ_REGISTER_ULONG((PULONG)(Pramin + Index * 4));
        }

        WRITE_REGISTER_ULONG(Window, Saved);
        KeLowerIrql(OldIrql);

        Done += Count;
    }
}

VOID
DxgkIntProbeVramDump(
    _In_ PCSTR When,
    _In_ ULONGLONG Physical,
    _In_ ULONG Words)
{
    ULONG Data[16];
    ULONG Index;

    if (!ProbeMapWholeBar0())
        return;

    Words = min(Words, 16);
    RtlZeroMemory(Data, sizeof(Data));
    ProbeVramAccess(Physical, Data, Words, FALSE, FALSE);

    for (Index = 0; Index < Words; Index += 4)
    {
        DPRINT1("DxgKrnl: vram [%s] fisica 0x%llx: %08lx %08lx %08lx %08lx (ventana 0x%lx)\n",
                When, Physical + Index * 4,
                Data[Index], Data[Index + 1], Data[Index + 2], Data[Index + 3],
                READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + PROBE_BAR0_WINDOW)));
    }
}

static
VOID
ProbeSettleDelay(
    _In_ LONG Milliseconds)
{
    LARGE_INTEGER Interval;

    if (KeGetCurrentIrql() > APC_LEVEL)
        return;
    Interval.QuadPart = -10000LL * Milliseconds;
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
}

/*
 * 20-nov: lectura "asentada". Si la GPU esta ejecutando un comando que escribe
 * en la VRAM y la leemos por PRAMIN (un puerto compartido) demasiado pronto,
 * vemos el valor viejo. Se espera 150 ms, se lee tres veces con 100 ms entre
 * medias y se devuelve la ULTIMA lectura. Si las tres difieren, se registra
 * (eso seria la prueba de que la GPU escribia durante la lectura).
 */
ULONG
DxgkIntProbeVramRead1(
    _In_ ULONGLONG Physical)
{
    ULONG Data[3] = { 0, 0, 0 };
    ULONG k;

    if (!ProbeMapWholeBar0())
        return 0;

    ProbeSettleDelay(150);
    for (k = 0; k < 3; k++)
    {
        if (k)
            ProbeSettleDelay(100);
        ProbeVramAccess(Physical, &Data[k], 1, FALSE, FALSE);
    }

    if (Data[0] != Data[2] || Data[1] != Data[2])
        DPRINT1("DxgKrnl: vram lectura 0x%llx CAMBIA con el tiempo: %08lx %08lx %08lx (usa la ultima)\n",
                Physical, Data[0], Data[1], Data[2]);
    return Data[2];
}

/* Lee Words dwords de una tabla segun la apertura de la PDE: 1 = VRAM, 2/3 = memoria del sistema. */
static
VOID
ProbeReadTable(
    _In_ ULONG Aperture,
    _In_ ULONGLONG Address,
    _Out_writes_(Words) PULONG Data,
    _In_ ULONG Words)
{
    RtlZeroMemory(Data, Words * sizeof(ULONG));
    if (Aperture == 1)
    {
        ProbeVramAccess(Address, Data, Words, FALSE, FALSE);
    }
    else if (Aperture >= 2 && Address < 0x100000000ull)
    {
        PHYSICAL_ADDRESS Pa;
        PULONG Map;

        Pa.QuadPart = (LONGLONG)Address;
        Map = MmMapIoSpace(Pa, Words * sizeof(ULONG), MmNonCached);
        if (Map)
        {
            RtlCopyMemory(Data, Map, Words * sizeof(ULONG));
            MmUnmapIoSpace(Map, Words * sizeof(ULONG));
        }
    }
}

/*
 * 20-nov, via 3: de donde sale la tabla de paginas de la GPU. Solo LECTURA.
 * PCCSR (BAR0 + 0x800000 + 8*canal): bit 31 = habilitado?, bits 27:0 = bloque
 * de instancia >> 12, bits 29:28 = destino (0 VRAM, 2/3 sistema). En el bloque
 * de instancia (Fermi/Maxwell), +0x200/+0x204 = PDB (lo: direccion >> 12 en
 * bits 31:12, bit 0 = destino/volatil...; hi) y +0x208/+0x20C = limite de VA.
 * Con el PDB se lee la PDE de la VA 0x50300000 (indice VA >> 27 = 10, 8 bytes
 * por PDE) y de la VA 0x810000 (indice 0): dicen que tabla de PTE usa cada
 * una y en que direccion fisica esta. Se imprimen en crudo, sin decodificar.
 */
/*
 * 10.32 (B1): una PTE (8 bytes) de una tabla leida segun la apertura de la PDE.
 * Imprime la PTE que cubre Va (tabla grande: 128 KB por PTE; pequena: 4 KB) y las 3 siguientes.
 */
static
VOID
ProbeShowPteForVa(
    _In_ ULONG Ch,
    _In_ ULONGLONG Va,
    _In_ PCSTR Which,
    _In_ ULONG Aperture,
    _In_ ULONGLONG Table,
    _In_ ULONG PageShift)
{
    ULONG Index = (ULONG)((Va & 0x07FFFFFF) >> PageShift);
    ULONG Pte[8];

    if (!Table || !Aperture)
    {
        DPRINT1("DxgKrnl: canales: canal %lu: VA 0x%llx: tabla %s no existe (apertura %lu)\n", Ch, Va, Which, Aperture);
        return;
    }
    ProbeReadTable(Aperture, Table + (ULONGLONG)Index * 8, Pte, 8);
    DPRINT1("DxgKrnl: canales: canal %lu: VA 0x%llx tabla %s (apertura %lu) 0x%llx PTE %lu en 0x%llx: %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx -> PTE: valida %lu, fisica 0x%llx, apertura %lu, kind 0x%lx\n",
            Ch, Va, Which, Aperture, Table, Index, Table + (ULONGLONG)Index * 8,
            Pte[0], Pte[1], Pte[2], Pte[3], Pte[4], Pte[5], Pte[6], Pte[7],
            Pte[0] & 1, (ULONGLONG)(Pte[0] & 0xFFFFFFF0) << 8, (Pte[1] >> 1) & 3, (Pte[1] >> 4) & 0xFF);
}

/* Resumen de la PDE que cubre Va: cual es, y las PTE de la VA en las dos tablas. */
static
VOID
ProbeSummarizeVa(
    _In_ ULONG Ch,
    _In_ ULONGLONG Pd,
    _In_ ULONG PdAperture,
    _In_ ULONGLONG Va,
    _In_ PCSTR Name)
{
    ULONG Idx = (ULONG)(Va >> 27);
    ULONG Pde[2];
    ULONG BigAp, SmallAp;
    ULONGLONG Big, Small;

    ProbeReadTable(PdAperture, Pd + (ULONGLONG)Idx * 8, Pde, 2);
    /* En una PDE: dword0 = tabla grande, dword1 = tabla pequena; bits 2:1 = apertura (1 = VRAM en esta decodificacion). */
    Big = (ULONGLONG)(Pde[0] & 0xFFFFFFF0) << 8;
    Small = (ULONGLONG)(Pde[1] & 0xFFFFFFF0) << 8;
    BigAp = Pde[0] & 3;
    SmallAp = Pde[1] & 3;
    DPRINT1("DxgKrnl: canales: canal %lu: [%s] VA 0x%llx -> PDE[%lu] en 0x%llx: %08lx %08lx: tabla grande 0x%llx (apertura %lu), tabla pequena 0x%llx (apertura %lu)%s\n",
            Ch, Name, Va, Idx, Pd + (ULONGLONG)Idx * 8, Pde[0], Pde[1], Big, BigAp, Small, SmallAp,
            (!Pde[0] && !Pde[1]) ? " *** LA PDE NO EXISTE: la VA NO esta paginada en este contexto ***" : "");
    if (Pde[0] || Pde[1])
    {
        ProbeShowPteForVa(Ch, Va, "grande", BigAp, Big, 17);
        ProbeShowPteForVa(Ch, Va, "pequena", SmallAp, Small, 12);
    }
}

/*
 * Vuelca un PDB (en VRAM o en RAM) con el mapa completo de las PDE y, aparte, el resumen
 * de las VA que importan: 0x810000 (sombra), 0x800000 (apertura), 0x8000000 (indice 1),
 * 0x50300000 (la VRAM mapeada, indice 10) y la zona de la PDE[34] (RAM del driver).
 */
static
VOID
ProbeDumpPdb(
    _In_ ULONG Ch,
    _In_ ULONGLONG Pd,
    _In_ ULONG PdAperture)
{
    static ULONG Pdes[512];
    ULONG Pdb[4], Idx, NonZero = 0;

    RtlZeroMemory(Pdb, sizeof(Pdb));
    ProbeReadTable(PdAperture, Pd, Pdb, 4);
    DPRINT1("DxgKrnl: canales: canal %lu: PDB 0x%llx (apertura %lu): %08lx %08lx %08lx %08lx\n", Ch, Pd, PdAperture, Pdb[0], Pdb[1], Pdb[2], Pdb[3]);

    RtlZeroMemory(Pdes, sizeof(Pdes));
    ProbeReadTable(PdAperture, Pd, Pdes, 512);
    for (Idx = 0; Idx < 256; Idx++)
    {
        ULONG D0 = Pdes[Idx * 2], D1 = Pdes[Idx * 2 + 1];

        if (!D0 && !D1)
            continue;
        NonZero++;
        DPRINT1("DxgKrnl: canales: canal %lu: PDE[%lu] VA 0x%llx..0x%llx en 0x%llx: %08lx %08lx -> tabla grande 0x%llx (apertura %lu), tabla pequena 0x%llx (apertura %lu)\n",
                Ch, Idx, (ULONGLONG)Idx << 27, ((ULONGLONG)Idx << 27) + 0x07FFFFFF, Pd + Idx * 8, D0, D1,
                (ULONGLONG)(D0 & 0xFFFFFFF0) << 8, D0 & 3, (ULONGLONG)(D1 & 0xFFFFFFF0) << 8, D1 & 3);
    }
    DPRINT1("DxgKrnl: canales: canal %lu: %lu PDE no vacias de 256\n", Ch, NonZero);

    ProbeSummarizeVa(Ch, Pd, PdAperture, 0x810000, "sombra 0x810000");
    ProbeSummarizeVa(Ch, Pd, PdAperture, 0x800000, "apertura 0x800000");
    ProbeSummarizeVa(Ch, Pd, PdAperture, 0x8000000, "indice 1 (0x8000000)");
    ProbeSummarizeVa(Ch, Pd, PdAperture, 0x50300000, "VRAM mapeada 0x50300000");
    ProbeSummarizeVa(Ch, Pd, PdAperture, 2ull << 27, "indice 2 (0x10000000)");
    ProbeSummarizeVa(Ch, Pd, PdAperture, 34ull << 27, "PDE[34] (RAM del driver)");
    /* 8 MB despues del inicio de la apertura: indice 2048, fuera de los 16 KB de la tabla de 0xbd1000. */
    ProbeSummarizeVa(Ch, Pd, PdAperture, (34ull << 27) + 0x800000, "apertura +8MB (0x110800000)");
}

/*
 * 10.32: PTEs de RAM de la tabla del driver (apertura 3, kind 0) en crudo y decodificadas.
 * Table = fisica de la tabla; First/Count = indices de PTE (8 bytes cada una, 4 KB de VA cada una).
 */
VOID
DxgkIntProbeRamPtes(
    _In_ ULONGLONG Table,
    _In_ ULONG First,
    _In_ ULONG Count,
    _In_ PCSTR Name)
{
    ULONG Pte[16], k, n = min(Count, 8);

    RtlZeroMemory(Pte, sizeof(Pte));
    ProbeReadTable(3, Table + (ULONGLONG)First * 8, Pte, n * 2);
    for (k = 0; k < n; k++)
        DPRINT1("DxgKrnl: ptes: [%s] tabla 0x%llx PTE %lu en 0x%llx: %08lx:%08lx -> valida %lu, fisica 0x%llx, apertura %lu, kind 0x%lx (VA 0x%llx)\n",
                Name, Table, First + k, Table + (ULONGLONG)(First + k) * 8, Pte[k * 2], Pte[k * 2 + 1],
                Pte[k * 2] & 1, (ULONGLONG)(Pte[k * 2] & 0xFFFFFFF0) << 8, (Pte[k * 2 + 1] >> 1) & 3,
                (Pte[k * 2 + 1] >> 4) & 0xFF, 0x110000000ull + ((ULONGLONG)(First + k) << 12));
}

VOID
DxgkIntProbeChannelDump(VOID)
{
    static ULONGLONG Seen[16];
    ULONG Ch, Shown = 0, NSeen = 0, k;

    if (!ProbeMapWholeBar0())
        return;

    DPRINT1("DxgKrnl: canales: ===== 10.32 B1: PCCSR -> bloque de instancia -> PDB -> PDE (todos los canales, solo lectura) =====\n");
    for (Ch = 0; Ch < 512 && Shown < 64; Ch++)
    {
        ULONG Inst = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x800000 + Ch * 8));
        ULONG Ctl = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x800004 + Ch * 8));
        ULONGLONG InstAddr, Pd;
        ULONG Blk[4], Target, PdAp;

        if (!Inst && !Ctl)
            continue;
        Shown++;
        Target = (Inst >> 28) & 3;
        InstAddr = (ULONGLONG)(Inst & 0x0FFFFFFF) << 12;
        DPRINT1("DxgKrnl: canales: canal %lu: INST %08lx CTL %08lx -> bloque 0x%llx destino %lu\n",
                Ch, Inst, Ctl, InstAddr, Target);
        if (!(Inst & 0x80000000))
            continue;

        /* El bloque de instancia en VRAM (destino 0) o en RAM (2/3). */
        RtlZeroMemory(Blk, sizeof(Blk));
        ProbeReadTable(Target == 0 ? 1 : Target, InstAddr + 0x200, Blk, 4);
        DPRINT1("DxgKrnl: canales: canal %lu: instancia+0x200: %08lx %08lx %08lx %08lx (PDB lo/hi, limite lo/hi)\n",
                Ch, Blk[0], Blk[1], Blk[2], Blk[3]);

        /* PDB: bits 1:0 de dword0 = destino (0 VRAM, 2/3 sistema), bit 2 = volatil. */
        PdAp = (Blk[0] & 3) ? (Blk[0] & 3) : 1;
        Pd = ((ULONGLONG)Blk[1] << 32) | (Blk[0] & 0xFFFFF000);
        if (Pd == 0 || (PdAp == 1 && Pd > 0x200000000ull) || (PdAp >= 2 && Pd >= 0x100000000ull))
            continue;
        for (k = 0; k < NSeen; k++)
            if (Seen[k] == (Pd | PdAp))
                break;
        if (k < NSeen)
        {
            DPRINT1("DxgKrnl: canales: canal %lu: PDB 0x%llx ya volcado (mismo PDB que otro canal)\n", Ch, Pd);
            continue;
        }
        if (NSeen < 16)
            Seen[NSeen++] = Pd | PdAp;
        ProbeDumpPdb(Ch, Pd, PdAp);
    }
    DPRINT1("DxgKrnl: canales: ===== FIN (%lu canales, %lu PDB distintos) =====\n", Shown, NSeen);
}

/*
 * 20-nov (10.28): TLB INVALIDATE POR REGISTROS (BAR0), sin pasar por el canal.
 * Es lo que hace el RM de NVIDIA en Maxwell (dev_fb.h de gm200):
 *   NV_PFB_PRI_MMU_INVALIDATE_PDB (0x100CB8): bits 31:4 = PDB >> 12, bit 1 = apertura (1 = sistema)
 *   NV_PFB_PRI_MMU_INVALIDATE     (0x100CBC): bit0 ALL_VA, bit1 ALL_PDB, bit2 HUBTLB_ONLY, bit31 TRIGGER
 *   NV_PFB_PRI_MMU_CTRL           (0x100C80): bit 15 PRI_FIFO_EMPTY (la invalidacion termino)
 * El invalidate de canal (MEM_OP_B 0x2c, 0x48000001) solo lo emite el driver para el canal del
 * contexto de sistema 0 y lo despacha el motor; este vale para todos los canales.
 */
VOID
DxgkIntProbeMmuInvalidate(
    _In_ ULONGLONG Pdb)
{
    ULONG Ctl = 0, Spin;

    if (!ProbeMapWholeBar0())
        return;

    WRITE_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x100CB8), (ULONG)((Pdb >> 12) << 4));
    WRITE_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x100CBC), 0x80000003);   /* TRIGGER | ALL_PDB | ALL_VA */
    for (Spin = 0; Spin < 100000; Spin++)
    {
        Ctl = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x100C80));
        if (Ctl & 0x8000)
            break;
        KeStallExecutionProcessor(1);
    }
    DPRINT1("DxgKrnl: MMU invalidate por registros: PDB 0x%llx, 0x100C80 = %08lx (%s), 0x100CBC = %08lx\n",
            Pdb, Ctl, (Ctl & 0x8000) ? "terminado" : "SIN TERMINAR",
            READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x100CBC)));
}

/*
 * 20-nov (10.30): FALLOS DE LA MMU, solo lectura. Es lo que lee gf100_fifo_intr_fault de nouveau:
 * PFIFO_INTR (0x2100) bit 28 = fallo de MMU; 0x259C = unidades que han fallado; por unidad u,
 * 0x2800 + u*0x10: +0 instancia, +4/+8 VA (lo/hi), +0xC estado (bit 31 = valido, bits 3:0 =
 * motivo, bit 6 = escritura, bits 12:8 = cliente). Dice POR QUE la copia no lee la ranura.
 * No se limpia nada: solo se imprime.
 */
VOID
DxgkIntProbeMmuFaultDump(
    _In_ PCSTR When)
{
    ULONG Intr, Units, u, Shown = 0;

    if (!ProbeMapWholeBar0())
        return;
    Intr = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x2100));
    Units = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x259C));
    DPRINT1("DxgKrnl: fallos MMU [%s]: PFIFO_INTR 0x2100 = %08lx (bit 28 = fallo MMU: %lu), unidades 0x259C = %08lx\n",
            When, Intr, (Intr >> 28) & 1, Units);
    for (u = 0; u < 32 && Shown < 8; u++)
    {
        ULONG Inst, Lo, Hi, St;

        if (!(Units & (1u << u)))
            continue;
        Shown++;
        Inst = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x2800 + u * 0x10));
        Lo = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x2804 + u * 0x10));
        Hi = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x2808 + u * 0x10));
        St = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x280C + u * 0x10));
        DPRINT1("DxgKrnl: fallos MMU [%s]: unidad %lu: instancia %08lx VA %08lx:%08lx estado %08lx (motivo %lu, escritura %lu, cliente %lu)\n",
                When, u, Inst, Hi, Lo, St, St & 0xF, (St >> 6) & 1, (St >> 8) & 0x1F);
    }
}

VOID
DxgkIntProbeVramWrite(
    _In_ ULONGLONG Physical,
    _In_reads_(Words) const ULONG *Data,
    _In_ ULONG Words)
{
    if (!ProbeMapWholeBar0())
        return;

    ProbeVramAccess(Physical, (PULONG)Data, Words, TRUE, FALSE);
}


/* Bandas de 64 KB de colores, escritas por la CPU en la VRAM fisica */
/* 10.32: rellena Words dwords de VRAM (por PRAMIN) con Value. */
VOID
DxgkIntProbeVramFill(
    _In_ ULONGLONG Physical,
    _In_ ULONG Words,
    _In_ ULONG Value)
{
    ULONG Done = 0;

    if (!ProbeMapWholeBar0())
        return;
    while (Done < Words)
    {
        ULONG n = min(Words - Done, 0x1000);

        ProbeVramAccess(Physical + (ULONGLONG)Done * 4, &Value, n, TRUE, TRUE);
        Done += n;
    }
}

/*
 * 10.32 (B3): cuenta los dwords distintos de Fill en [Physical, +Words*4) y busca el centinela.
 * Devuelve el numero de cambiados; *SentOff = desplazamiento en bytes de la primera aparicion
 * del centinela (0xFFFFFFFF si no aparece).
 */
ULONG
DxgkIntProbeVramScan(
    _In_ ULONGLONG Physical,
    _In_ ULONG Words,
    _In_ ULONG Fill,
    _In_ ULONG Sentinel,
    _Out_ PULONG SentOff)
{
    static ULONG Buf[0x400];
    ULONG Done = 0, Changed = 0, k;

    *SentOff = 0xFFFFFFFF;
    if (!ProbeMapWholeBar0())
        return 0;
    ProbeSettleDelay(150);
    while (Done < Words)
    {
        ULONG n = min(Words - Done, 0x400);

        ProbeVramAccess(Physical + (ULONGLONG)Done * 4, Buf, n, FALSE, FALSE);
        for (k = 0; k < n; k++)
        {
            if (Buf[k] != Fill)
                Changed++;
            if (Buf[k] == Sentinel && *SentOff == 0xFFFFFFFF)
                *SentOff = (Done + k) * 4;
        }
        Done += n;
    }
    return Changed;
}

VOID
DxgkIntProbeVramPattern(
    _In_ ULONGLONG Physical,
    _In_ ULONG Size)
{
    static const ULONG Palette[8] =
    {
        0x00FF0000, 0x0000FF00, 0x000000FF, 0x00FFFFFF,
        0x00FF00FF, 0x0000FFFF, 0x00FFFF00, 0x00808080
    };
    ULONG Offset;

    if (!ProbeMapWholeBar0())
        return;

    for (Offset = 0; Offset < Size; Offset += 0x10000)
    {
        ULONG Color = Palette[(Offset >> 16) & 7];

        ProbeVramAccess(Physical + Offset, &Color, 0x10000 / 4, TRUE, TRUE);
    }
}

/*
 * Vuelca una imagen lineal de 32 bpp en la primaria por PRAMIN.
 *
 * La disposicion de la primaria se midio con la capturadora (planos de bits
 * de la direccion, 16-nov): bloques de 16 pixeles por 128 filas, 8 KB
 * contiguos, en orden de filas. Dentro del bloque el indice de palabra es
 *
 *   bit 0 = x0, 1 = x1, 2 = y0, 3 = x2^y1, 4 = x2^y2, 7 = y5, 8 = y2,
 *   bit 9 = x3, 10 = y6, todo con un XOR 8,
 *
 * y los bits 5 y 6 salen de una tabla indexada por x3 x4 x6 x8 x9 y2..y9.
 * Solo vale para 1024 pixeles de ancho (64 bloques por fila).
 */
#define PROBE_GOB_BYTES      512
#define PROBE_BLOCK_GOBS     16
#define PROBE_BLOCK_BYTES    (PROBE_GOB_BYTES * PROBE_BLOCK_GOBS)
#define PROBE_BLOCK_ROWS     (8 * PROBE_BLOCK_GOBS)

static const UCHAR g_ProbeSwizzleTable[2048] =
{
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39,
    0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C,
    0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13,
    0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24, 0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E,
    0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31, 0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B,
    0x0E, 0x13, 0x24, 0x39, 0x13, 0x24, 0x39, 0x0E, 0x24, 0x39, 0x0E, 0x13, 0x39, 0x0E, 0x13, 0x24,
    0x1B, 0x06, 0x31, 0x2C, 0x06, 0x31, 0x2C, 0x1B, 0x31, 0x2C, 0x1B, 0x06, 0x2C, 0x1B, 0x06, 0x31,
};

/*
 * 10.45: Modo del swizzle (la tabla Pair solo se calibro con Hi = 0..2: en base 0 y
 * 768 filas, Y>>8 llega a 2; la entrada Hi = 3 vale 0 en las 2048 filas):
 *   0 = original (Hi&3, la entrada Hi=3 de la tabla = 0)
 *   1 = Hi=3 completado como el valor que falta de la fila (cuadrado latino); bit 22 ignorado
 *   2 = como 1, y el bit 22 de la direccion se aplica con XOR al bit 0 de Hi
 *   3 = como 1, y el bit 22 de la direccion se aplica con XOR al bit 1 de Hi
 */
#ifndef WV_SWZ_MODE
#define WV_SWZ_MODE 1
#endif
/* 10.45: experimento de los 4 cuadrantes (fondo de color y modo distinto en cada uno). */
#ifndef WV_BLIT_QUAD
#define WV_BLIT_QUAD 1
#endif

static
ULONG
ProbeSwizzleLocal(
    _In_ ULONG X,
    _In_ ULONG Y,
    _In_ ULONG Base,
    _In_ ULONG Mode)
{
    /*
     * X/Y son relativos a la superficie. Los bits 8/9 de Y hacen de bits 20/21
     * de la direccion; con una base distinta de cero hay que usar los bits
     * 20/21 de la direccion ABSOLUTA: (Base>>20) + (Y>>8). Con base 0 es
     * identico a la calibracion original.
     */
    ULONG Sum = (Base >> 20) + (Y >> 8);
    ULONG Hi = Sum & 3;

    if (Mode == 2)
        Hi ^= (Sum >> 2) & 1;
    else if (Mode == 3)
        Hi ^= ((Sum >> 2) & 1) << 1;

#define B(v, k) (((v) >> (k)) & 1)
    ULONG Key = (B(X, 3) << 12) | (B(X, 4) << 11) | (B(X, 6) << 10) |
                (B(X, 8) << 9) | (B(X, 9) << 8) |
                (B(Y, 2) << 7) | (B(Y, 3) << 6) | (B(Y, 4) << 5) | (B(Y, 5) << 4) |
                (B(Y, 6) << 3) | (B(Y, 7) << 2) | ((Hi & 1) << 1) | ((Hi >> 1) & 1);
    ULONG Entry = g_ProbeSwizzleTable[Key >> 2];
    ULONG Pair = (Entry >> ((Key & 3) * 2)) & 3;
    ULONG Index = B(X, 0) | (B(X, 1) << 1) | (B(Y, 0) << 2) |
                  ((B(X, 2) ^ B(Y, 1)) << 3) | ((B(X, 2) ^ B(Y, 2)) << 4) |
                  (B(Y, 5) << 7) | (B(Y, 2) << 8) | (B(X, 3) << 9) | (B(Y, 6) << 10);
#undef B

    if (Mode != 0 && (Key & 3) == 3)
    {
        /* Hi=3 sin calibrar: la fila es una permutacion de 0..3 (0+1+2+3 = 6). */
        Pair = 6 - ((Entry & 3) + ((Entry >> 2) & 3) + ((Entry >> 4) & 3));
    }

    return (Index ^ 8) | (Pair << 5);
}

/*
 * 10.45: cuadrante de un bloque (0 arriba-izq, 1 arriba-der, 2 abajo-izq, 3 abajo-der)
 * y sus parametros del experimento: modo del swizzle y color de fondo.
 */
static
ULONG
ProbeQuadrant(
    _In_ ULONG X,
    _In_ ULONG Y,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    return (X >= Width / 2 ? 1 : 0) | (Y >= Height / 2 ? 2 : 0);
}

static
ULONG
ProbeModeAt(
    _In_ ULONG X,
    _In_ ULONG Y,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    /* Q0 = original (control), Q1 = Hi=3 completado, Q2 = + bit22 en Hi0, Q3 = + bit22 en Hi1 */
    if (WV_BLIT_QUAD)
        return ProbeQuadrant(X, Y, Width, Height);
    return WV_SWZ_MODE;
}

/*
 * 10.44: orden de los bloques de 8 KB en la memoria, segun WV_BLIT_VARIANT:
 *   0 = por filas (el de 10.42, la foto 1 "casi bien")
 *   1 = por teselas de 16x2 bloques (256x256 px), bloques por filas dentro de la tesela
 *   2 = igual pero en zigzag (las filas impares de bloques de la tesela, al reves)
 *   3 = como 0; la variante solo escribe los bloques con direccion < 0x400000 (diagnostico bit 22)
 * Con un ancho que no es multiplo de 16 bloques se cae al orden por filas.
 */
static
ULONG
ProbeBlockSlot(
    _In_ ULONG BlockX,
    _In_ ULONG BlockY,
    _In_ ULONG BlocksPerRow)
{
#if (WV_BLIT_VARIANT == 1) || (WV_BLIT_VARIANT == 2)
    if ((BlocksPerRow & 15) == 0)
    {
        ULONG Tile = (BlockY >> 1) * (BlocksPerRow >> 4) + (BlockX >> 4);
        ULONG Cx = BlockX & 15;

#if WV_BLIT_VARIANT == 2
        if (BlockY & 1)
            Cx = 15 - Cx;
#endif
        return Tile * 32 + (BlockY & 1) * 16 + Cx;
    }
#endif
    return BlockY * BlocksPerRow + BlockX;
}

/* 10.35: desplazamiento en bytes (desde Physical) donde el layout de la primaria deja el pixel (X,Y). */
ULONG
DxgkIntProbeExpectedOffset(
    _In_ ULONG Physical,
    _In_ ULONG X,
    _In_ ULONG Y,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    ULONG BlocksPerRow = (Width + 15) / 16;
    ULONG BlockX = X / 16, BlockY = Y / PROBE_BLOCK_ROWS;
    ULONG Word = ProbeSwizzleLocal(X, Y, Physical, ProbeModeAt(X, Y, Width, Height));

    return ProbeBlockSlot(BlockX, BlockY, BlocksPerRow) * PROBE_BLOCK_BYTES + Word * 4;
}

ULONG
DxgkIntProbeVramBlit(
    _In_ ULONGLONG Physical,
    _In_reads_(Stride * Height) const ULONG *Pixels,
    _Inout_updates_opt_(Stride * Height) PULONG Front,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Stride)
{
    static ULONG Block[PROBE_BLOCK_BYTES / 4];
    ULONG BlocksPerRow = (Width + 15) / 16;
    ULONG BlockX, BlockY;
    ULONG Written = 0;

    if (!ProbeMapWholeBar0())
        return 0;

    /*
     * 10.43: PATRON DE INDICES (diagnostico). Si WV_BLIT_INDEX_PATTERN esta a 1,
     * en vez de la imagen se escribe en cada bloque de 8 KB un color que codifica
     * su indice LINEAL en la memoria (R = indice & 0xFF, G = (indice >> 8) & 0xFF,
     * B = 0x40). El panel lo muestra como una rejilla de colores: con la foto se
     * ve EXACTAMENTE como lee el panel los bloques (si el swizzle se aplica, los
     * colores salen reordenados; si no, salen en orden). El patron se escribe
     * lineal (sin swizzle dentro del bloque) y los 16 primeros dwords de cada
     * bloque, para que se vean aunque el panel lea bloques pequenos.
     */
    if (WV_BLIT_INDEX_PATTERN && !WV_BLIT_LINEAR)
    {
        for (BlockY = 0; BlockY * PROBE_BLOCK_ROWS < Height; BlockY++)
        {
            for (BlockX = 0; BlockX < BlocksPerRow; BlockX++)
            {
                ULONG Index = BlockY * BlocksPerRow + BlockX;
                ULONG Colour = (Index & 0xFF) | (((Index >> 8) & 0xFF) << 8) | 0x00400000;

                RtlFillMemory(Block, PROBE_BLOCK_BYTES, Colour);
                ProbeVramAccess(Physical +
                                (ULONGLONG)(BlockY * BlocksPerRow + BlockX) * PROBE_BLOCK_BYTES,
                                Block, 16, TRUE, FALSE);
                Written++;
            }
        }
        return Written;
    }

    /*
     * 10.43: modo LINEAL. Cada pixel a Physical + (Y*Width + X)*4, sin swizzle ni
     * orden de bloques. Se escribe por filas, solo las que cambian respecto a Front.
     */
    if (WV_BLIT_LINEAR)
    {
        ULONG Y;

        for (Y = 0; Y < Height; Y++)
        {
            if (Front)
            {
                if (RtlCompareMemory(&Pixels[Y * Stride], &Front[Y * Stride], Width * 4) == Width * 4)
                    continue;
                RtlCopyMemory(&Front[Y * Stride], &Pixels[Y * Stride], Width * 4);
            }
            ProbeVramAccess(Physical + (ULONGLONG)Y * Width * 4,
                            (PULONG)&(Front ? Front : (PULONG)Pixels)[Y * Stride], Width, TRUE, FALSE);
            Written++;
        }
        return Written;
    }

    for (BlockY = 0; BlockY * PROBE_BLOCK_ROWS < Height; BlockY++)
    {
        for (BlockX = 0; BlockX < BlocksPerRow; BlockX++)
        {
            ULONG X0 = BlockX * 16;
            ULONG Columns = min(16, Width - X0);
            ULONG Row, Column;

            if (Front)
            {
                BOOLEAN Changed = FALSE;

                for (Row = 0; Row < PROBE_BLOCK_ROWS; Row++)
                {
                    ULONG Y = BlockY * PROBE_BLOCK_ROWS + Row;

                    if (Y >= Height)
                        break;

                    if (RtlCompareMemory(&Pixels[Y * Stride + X0], &Front[Y * Stride + X0],
                                         Columns * 4) != Columns * 4)
                    {
                        Changed = TRUE;
                        RtlCopyMemory(&Front[Y * Stride + X0], &Pixels[Y * Stride + X0],
                                      Columns * 4);
                    }
                }

                if (!Changed)
                    continue;
            }

            for (Row = 0; Row < PROBE_BLOCK_ROWS; Row++)
            {
                ULONG Y = BlockY * PROBE_BLOCK_ROWS + Row;
                const ULONG *Source = Front ? Front : Pixels;

                for (Column = 0; Column < 16; Column++)
                {
                    ULONG X = X0 + Column;
                    ULONG Value = (X < Width && Y < Height) ? Source[Y * Stride + X] : 0;

                    if (WV_BLIT_QUAD && X < Width && Y < Height)
                    {
                        /* El fondo (el color del pixel 0,0) se tine del color del cuadrante; el detalle se deja. */
                        static const ULONG Tint[4] = { 0x00D02020, 0x0020C020, 0x002020D0, 0x00D0D020 };

                        if (((Value ^ Source[0]) & 0xFFFFFF) == 0)
                            Value = Tint[ProbeQuadrant(X, Y, Width, Height)];
                    }

                    Block[ProbeSwizzleLocal(X, Y, (ULONG)Physical, ProbeModeAt(X, Y, Width, Height))] = Value;
                }
            }

#if WV_BLIT_VARIANT == 3
            if (Physical + (ULONGLONG)ProbeBlockSlot(BlockX, BlockY, BlocksPerRow) * PROBE_BLOCK_BYTES >= 0x400000)
                continue;
#endif
            ProbeVramAccess(Physical +
                            (ULONGLONG)ProbeBlockSlot(BlockX, BlockY, BlocksPerRow) * PROBE_BLOCK_BYTES,
                            Block, PROBE_BLOCK_BYTES / 4, TRUE, FALSE);
            Written++;
        }
    }

    return Written;
}

/*
 * Calibracion: en todos los bloques de 8 KB, la palabra de indice I se pone
 * en blanco si tiene puesto el bit Bit de I (o toda blanca / toda negra con
 * Bit = 32 / 33). Con las 11 imagenes se lee en la capturadora que indice
 * de palabra muestra cada pixel del bloque.
 */
ULONG
DxgkIntProbeVramBitPlane(
    _In_ ULONGLONG Physical,
    _In_ ULONG Blocks,
    _In_ ULONG Bit)
{
    static ULONG Block[PROBE_BLOCK_BYTES / 4];
    static ULONG Check[PROBE_BLOCK_BYTES / 4];
    ULONG Mismatches = 0;
    ULONG Index;
    ULONG Word;

    if (!ProbeMapWholeBar0())
        return 0xFFFFFFFF;

    for (Index = 0; Index < Blocks; Index++)
    {
        for (Word = 0; Word < PROBE_BLOCK_BYTES / 4; Word++)
        {
            ULONG Global = Index * (PROBE_BLOCK_BYTES / 4) + Word;
            BOOLEAN White = (Bit == 32) ? TRUE : (Bit == 33) ? FALSE : ((Global >> Bit) & 1);

            Block[Word] = White ? 0x00FFFFFF : 0x00000000;
        }

        ProbeVramAccess(Physical + (ULONGLONG)Index * PROBE_BLOCK_BYTES,
                        Block, PROBE_BLOCK_BYTES / 4, TRUE, FALSE);
    }

    for (Index = 0; Index < Blocks; Index++)
    {
        ProbeVramAccess(Physical + (ULONGLONG)Index * PROBE_BLOCK_BYTES,
                        Check, PROBE_BLOCK_BYTES / 4, FALSE, FALSE);

        for (Word = 0; Word < PROBE_BLOCK_BYTES / 4; Word++)
        {
            ULONG Global = Index * (PROBE_BLOCK_BYTES / 4) + Word;
            BOOLEAN White = (Bit == 32) ? TRUE : (Bit == 33) ? FALSE : ((Global >> Bit) & 1);

            if (Check[Word] != (White ? 0x00FFFFFFUL : 0x00000000UL))
                Mismatches++;
        }
    }

    return Mismatches;
}

/* El estado armado del motor de display: nucleo (cabezas) y canales base */
VOID
DxgkIntProbeDisplayDump(
    _In_ PCSTR When)
{
    static const struct { ULONG Start; ULONG End; } Ranges[] =
    {
        { 0x660400, 0x660480 },
        { 0x660700, 0x660780 },
        { 0x661080, 0x6610D0 },
        { 0x661400, 0x661420 },
        { 0x662080, 0x6620D0 },
        { 0x662400, 0x662420 },
    };
    ULONG Range;
    ULONG Register;

    if (!ProbeMapWholeBar0())
        return;

    for (Range = 0; Range < RTL_NUMBER_OF(Ranges); Range++)
    {
        for (Register = Ranges[Range].Start; Register < Ranges[Range].End; Register += 16)
        {
            DPRINT1("DxgKrnl: disp [%s] %06lx: %08lx %08lx %08lx %08lx\n",
                    When, Register,
                    READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Register)),
                    READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Register + 4)),
                    READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Register + 8)),
                    READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Register + 12)));
        }
    }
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

/* 10.43: volcado hexadecimal completo, 16 bytes por linea con el offset. */
static
VOID
ProbeHexDump(
    _In_ PCSTR What,
    _In_ PVOID Buffer,
    _In_ ULONG Bytes)
{
    PULONG Data = Buffer;
    ULONG Offset;

    for (Offset = 0; Offset < Bytes; Offset += 16)
    {
        ULONG D = Offset / 4;

        DPRINT1("DxgKrnl: privados %s [%lu bytes] +%03lx: %08lx %08lx %08lx %08lx\n",
                What, Bytes, Offset, Data[D], Data[D + 1], Data[D + 2], Data[D + 3]);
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
VOID
DxgkIntProbeCreatePrimarySurface(
    _In_ PVOID Context,
    _Out_ DXGK_ALLOCATIONINFO *Info)
{
    PROBE_DDI GetStandard = (PROBE_DDI)g_MiniportInitData.DxgkDdiGetStandardAllocationDriverData;
    PROBE_DDI CreateAllocation = (PROBE_DDI)g_MiniportInitData.DxgkDdiCreateAllocation;
    PROBE_GETSTANDARDALLOCATION Arg;
    PROBE_SHAREDPRIMARY Primary;
    PUCHAR PrivateData = NULL;
    ULONG PrivateSize = 0;
    ULONG ResourceSize = 0;
    NTSTATUS Status;

    RtlZeroMemory(Info, sizeof(*Info));

    if (!ProbeInMiniport(GetStandard) || !ProbeInMiniport(CreateAllocation))
    {
        DPRINT1("DxgKrnl: probe: el miniport no tiene GetStandardAllocationDriverData o CreateAllocation\n");
        return;
    }

    /* Los datos de la primaria van en pData. Sin ellos el driver busca una
       superficie que no existe y desreferencia un puntero nulo. */
    Primary.Width = 1024;
    Primary.Height = 768;
    Primary.Format = 22;            /* X8R8G8B8 */
    Primary.RefreshNumerator = 60;
    Primary.RefreshDenominator = 1;
    Primary.VidPnSourceId = 0;

    /* Fase 1: el driver dice de quantos bytes necesita cada cosa. */
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.StandardAllocationType = 1;
    Arg.pData = &Primary;

    Status = GetStandard(Context, &Arg);
    DPRINT1("DxgKrnl: probe: GetStandardAllocationDriverData (tamanos) -> 0x%lx\n", (ULONG)Status);
    if (!NT_SUCCESS(Status))
        return;

    PrivateSize = Arg.AllocationPrivateDriverDataSize;
    ResourceSize = Arg.ResourcePrivateDriverDataSize;
    DPRINT1("DxgKrnl: probe: datos privados %lu bytes (recurso %lu)\n",
            PrivateSize, ResourceSize);

    if ((PrivateSize == 0) || (PrivateSize > 0x800) || (ResourceSize > 0x800))
    {
        DPRINT1("DxgKrnl: probe: tamanos no utilizables\n");
        return;
    }

    /* Fase 2: el kernel da los buffers y el driver escribe dentro. */
    PrivateData = ExAllocatePoolWithTag(NonPagedPool, 0x2000, PROBE_TAG);
    if (!PrivateData)
        return;
    RtlZeroMemory(PrivateData, 0x2000);

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.StandardAllocationType = 1;
    Arg.pData = &Primary;
    Arg.pAllocationPrivateDriverData = PrivateData;
    Arg.AllocationPrivateDriverDataSize = PrivateSize;
    Arg.pResourcePrivateDriverData = ResourceSize ? (PrivateData + 0x1000) : NULL;
    Arg.ResourcePrivateDriverDataSize = ResourceSize;

    Status = GetStandard(Context, &Arg);
    DPRINT1("DxgKrnl: probe: GetStandardAllocationDriverData (datos) -> 0x%lx\n", (ULONG)Status);
    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(PrivateData, PROBE_TAG);
        return;
    }

    ProbeHexDump("primaria(recurso 0)", PrivateData, (PrivateSize + 15) & ~15);

    /* La asignacion. Los 508 bytes de datos privados (la firma "NVDA") van
       en pPrivateDriverData: es lo que hace Windows para la superficie
       primaria, y es lo que hacia que el driver lo aceptara. */
    {
        DXGKARG_CREATEALLOCATION CreateArg;

        RtlZeroMemory(&CreateArg, sizeof(CreateArg));
        RtlZeroMemory(Info, sizeof(*Info));

        CreateArg.pPrivateDriverData = PrivateData;
        CreateArg.PrivateDriverDataSize = PrivateSize;
        CreateArg.NumAllocations = 1;
        CreateArg.pAllocationInfo = Info;
        CreateArg.hResource = NULL;
        CreateArg.Flags.Value = 0;

        Info->pPrivateDriverData = PrivateData;
        Info->PrivateDriverDataSize = PrivateSize;
        Info->Alignment = 512;
        Info->Size = 1024 * 768 * 4;
        Info->PreferredSegment.SegmentId0 = 0;
        Info->PreferredSegment.Direction0 = 0;
        Info->SupportedReadSegmentSet = 1;
        Info->SupportedWriteSegmentSet = 1;
        Info->EvictionSegmentSet = 1;
        Info->Flags.Value = 0;

        Status = CreateAllocation(Context, &CreateArg);
        DPRINT1("DxgKrnl: probe: CreateAllocation -> 0x%lx, handle %p, size %lu\n",
                (ULONG)Status, Info->hAllocation, (ULONG)Info->Size);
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
            /*
             * DXGK_SEGMENTDESCRIPTOR3 (WDK 8.1), 48 bytes:
             *   +0x00 DXGK_SEGMENTFLAGS Flags
             *   +0x04 PHYSICAL_ADDRESS BaseAddress        (base logica de la GPU)
             *   +0x0C PHYSICAL_ADDRESS CpuTranslatedAddress (si es visible por la CPU)
             *   +0x14 SIZE_T Size
             *   +0x18 UINT NbOfBanks
             *   +0x1C SIZE_T *pBankRangeTable   (rangos de las bandas)
             *   +0x20 SIZE_T CommitLimit
             *   +0x24 SIZE_T SystemMemoryEndAddress
             *
             * Antes se usaba el stride de 40 del layout antiguo, con lo que
             * los descriptores salian desalineados y las direcciones no
             * quadraban con nada.
             */
            ULONG Stride = 48;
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
                    PUCHAR Desc = Buffer + Segment * Stride;

                    ProbeDump("segmento", Desc, 48);

                    /*
                     * El layout del descriptor que usa este driver no es
                     * ni el de WDDM 1.x ni el de WDDM 2.0: el "size" no
                     * cae donde el WDK 8.1 lo pone. Por eso se vuelca en
                     * crudo, con el offset de cada palabra, y lo
                     * interpreta quien sepa del tema.
                     */
                    {
                        ULONG Word;

                        for (Word = 0; Word < 56; Word += 4)
                        {
                            DPRINT1("DxgKrnl: probe B: seg %lu +0x%02lx: %08lx\n",
                                    Segment, Word, *(PULONG)(Desc + Word));
                        }
                    }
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
                ProbeHexDump("primaria(probe B)", Buffer,
                             (Arg.AllocationPrivateDriverDataSize + 15) & ~15);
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
