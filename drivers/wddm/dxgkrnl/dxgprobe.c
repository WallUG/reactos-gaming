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

/* Lee Words dwords de la VRAM de una vez, tras un solo asentamiento (a diferencia de Read1, que tarda 350 ms por dword). */
VOID
DxgkIntProbeVramRead(
    _In_ ULONGLONG Physical,
    _Out_writes_(Words) PULONG Data,
    _In_ ULONG Words)
{
    ULONG Done = 0;

    RtlZeroMemory(Data, Words * sizeof(ULONG));
    if (!ProbeMapWholeBar0())
        return;

    ProbeSettleDelay(150);
    while (Done < Words)
    {
        ULONG n = min(Words - Done, 0x1000);

        ProbeVramAccess(Physical + (ULONGLONG)Done * 4, Data + Done, n, FALSE, FALSE);
        Done += n;
    }
}

/*
 * Cuenta cuantos de Words dwords de la VRAM en Physical valen Match (y cuantos Other), tras dejar
 * asentar la escritura de la GPU. Words <= 0x10000 (256 KB). Sirve para ver SI la GPU copio algo
 * sin depender del layout (GOB/swizzle) con que lo dejo.
 */
VOID
DxgkIntProbeVramCount(
    _In_ ULONGLONG Physical,
    _In_ ULONG Words,
    _In_ ULONG Match,
    _In_ ULONG Other,
    _Out_ PULONG Matches,
    _Out_ PULONG Others)
{
    static ULONG Buf[0x1000];
    ULONG Done = 0, k;

    *Matches = 0;
    *Others = 0;
    if (!ProbeMapWholeBar0())
        return;

    ProbeSettleDelay(300);
    while (Done < Words)
    {
        ULONG n = min(Words - Done, 0x1000);

        ProbeVramAccess(Physical + (ULONGLONG)Done * 4, Buf, n, FALSE, FALSE);
        for (k = 0; k < n; k++)
        {
            if (Buf[k] == Match)
                (*Matches)++;
            else if (Buf[k] != Other)
                (*Others)++;
        }
        Done += n;
    }
}

/* Lee Bytes de la memoria fisica del sistema (< 4 GB) con un mapeo temporal. */
BOOLEAN
DxgkIntProbeReadRam(
    _In_ ULONGLONG Physical,
    _Out_writes_bytes_(Bytes) PVOID Buffer,
    _In_ ULONG Bytes)
{
    PHYSICAL_ADDRESS Pa;
    PVOID Map;

    if (Physical >= 0x100000000ull)
        return FALSE;
    Pa.QuadPart = (LONGLONG)Physical;
    Map = MmMapIoSpace(Pa, Bytes, MmNonCached);
    if (!Map)
        return FALSE;
    RtlCopyMemory(Buffer, Map, Bytes);
    MmUnmapIoSpace(Map, Bytes);
    return TRUE;
}

/*
 * Busca el PDB (directorio de paginas) del primer canal activo: PCCSR (BAR0 + 0x800000 + 8*canal),
 * bit 31 = habilitado, bits 27:0 = bloque de instancia >> 12, bits 29:28 = destino. En la instancia,
 * +0x200/+0x204 = PDB (lo: direccion en 31:12, bits 1:0 = destino, hi). Solo vale si el PDB esta en
 * la VRAM (destino 0 o 1, que es como esta en este driver). TRUE y *Pdb rellenado si lo encuentra.
 */
BOOLEAN
DxgkIntProbeFindPdb(
    _Out_ PULONGLONG Pdb)
{
    ULONG Ch;

    *Pdb = 0;
    if (!ProbeMapWholeBar0())
        return FALSE;

    for (Ch = 0; Ch < 512; Ch++)
    {
        ULONG Inst = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x800000 + Ch * 8));
        ULONG Blk[2];
        ULONGLONG Pd;

        if (!(Inst & 0x80000000) || ((Inst >> 28) & 3) != 0)
            continue;

        ProbeVramAccess((ULONGLONG)(Inst & 0x0FFFFFFF) << 12 | 0x200, Blk, 2, FALSE, FALSE);
        Pd = ((ULONGLONG)Blk[1] << 32) | (Blk[0] & 0xFFFFF000);
        if (Pd && Pd < 0x200000000ull && ((Blk[0] & 3) <= 1))
        {
            DPRINT1("DxgKrnl: probe: canal %lu: PDB 0x%llx (instancia +0x200: %08lx %08lx)%s\n", Ch, Pd, Blk[0], Blk[1],
                    *Pdb ? " [otro canal activo]" : " [el elegido]");
            if (!*Pdb)
                *Pdb = Pd;
        }
    }
    return *Pdb != 0;
}

/*
 * TLB invalidate por registros (BAR0), sin pasar por el canal (lo que hace el RM en Maxwell):
 *   0x100CB8: bits 31:4 = PDB >> 12;  0x100CBC: bit 31 TRIGGER | bit 1 ALL_PDB | bit 0 ALL_VA;
 *   0x100C80 bit 15 = la invalidacion termino.
 */
VOID
DxgkIntProbeMmuInvalidate(
    _In_ ULONGLONG Pdb)
{
    ULONG Ctl = 0, Spin;

    if (!ProbeMapWholeBar0())
        return;

    WRITE_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x100CB8), (ULONG)((Pdb >> 12) << 4));
    WRITE_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x100CBC), 0x80000003);
    for (Spin = 0; Spin < 100000; Spin++)
    {
        Ctl = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x100C80));
        if (Ctl & 0x8000)
            break;
        KeStallExecutionProcessor(1);
    }
    DPRINT1("DxgKrnl: probe: MMU invalidate: PDB 0x%llx, 0x100C80 = %08lx (%s)\n",
            Pdb, Ctl, (Ctl & 0x8000) ? "terminado" : "SIN TERMINAR");
}

/*
 * Paso 15 (233703.txt): el RC del canal 3D es 0x2c = ROBUST_CHANNEL_GR_FAULT_DURING_CTXSW (Xid 44),
 * un fallo MMU de PGRAPH/FECS al cargar el contexto del canal. Para saber QUE direccion GPU falta,
 * se leen (solo lectura, BAR0) los registros de fallo MMU de Kepler que el RM deja latcheados:
 *   0x2800 + 0x10*unidad: instancia (>>12), 0x2804/0x2808: VA lo/hi, 0x280c: tipo
 *   (bits 3:0 motivo: 0 PDE, 1 PDE_SIZE, 2 PTE, 3 VA_LIMIT, 4 UNBOUND_INST, 5 PRIV, 6 RO,
 *   7 WO, 8 PITCH, 9 WORK_CREATION, 10 APERTURA, 11 COMPRESION, 12 KIND, 13 REGION;
 *   bit 6 hub, bit 7 escritura, 12:8 cliente, 28:24 GPC),
 * mas el estado de PFIFO/PGRAPH/FECS y, para la primera instancia en VRAM, el bloque de
 * instancia (+0x200 PDB, +0x208 limite, +0x210 puntero al contexto GR).
 */
VOID
DxgkIntProbeGpuFault(
    _In_ PCSTR When)
{
    static LONG InstDumps = 0;
    ULONG Unit, Found = 0;

    if (!ProbeMapWholeBar0())
        return;

#define PRB(r) READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + (r)))
    DPRINT1("DxgKrnl: gpufault [%s]: PFIFO intr=%08lx en=%08lx sched=%08lx fltPend=%08lx | PGRAPH intr=%08lx trap=%08lx status=%08lx\n",
            When, PRB(0x2100), PRB(0x2140), PRB(0x254c), PRB(0x259c), PRB(0x400100), PRB(0x400108), PRB(0x400700));
    DPRINT1("DxgKrnl: gpufault [%s]: FECS st=%08lx mb0=%08lx mb1=%08lx mb2=%08lx mb3=%08lx cur=%08lx next=%08lx intr=%08lx\n",
            When, PRB(0x409400), PRB(0x409800), PRB(0x409804), PRB(0x409808), PRB(0x40980c),
            PRB(0x409b00), PRB(0x409b04), PRB(0x409008));
    DPRINT1("DxgKrnl: gpufault [%s]: engst gr=%08lx 1=%08lx 2=%08lx 3=%08lx 4=%08lx 5=%08lx 6=%08lx | pbdma0 intr=%08lx 1=%08lx\n",
            When, PRB(0x2640), PRB(0x2648), PRB(0x2650), PRB(0x2658), PRB(0x2660), PRB(0x2668), PRB(0x2670),
            PRB(0x40108), PRB(0x42108));

    for (Unit = 0; Unit < 32; Unit++)
    {
        ULONG Inst = PRB(0x2800 + Unit * 0x10);
        ULONG VaLo = PRB(0x2804 + Unit * 0x10);
        ULONG VaHi = PRB(0x2808 + Unit * 0x10);
        ULONG Type = PRB(0x280c + Unit * 0x10);
        ULONG Prev;
        BOOLEAN Dup = FALSE;

        if (!Inst && !VaLo && !VaHi && !Type)
            continue;
        if (Inst == 0xbadf1100 || (Inst & 0xfff00000) == 0xbad00000)
            continue;

        /* 171246.txt: en GK208 muchas unidades devuelven el mismo valor sin inicializar; solo la primera aparicion */
        for (Prev = 0; Prev < Unit; Prev++)
        {
            if (PRB(0x2800 + Prev * 0x10) == Inst && PRB(0x2804 + Prev * 0x10) == VaLo &&
                PRB(0x2808 + Prev * 0x10) == VaHi && PRB(0x280c + Prev * 0x10) == Type)
            {
                Dup = TRUE;
                break;
            }
        }
        if (Dup)
            continue;

        Found++;
        DPRINT1("DxgKrnl: gpufault [%s]: MMU unidad %lu: inst=%08lx (0x%llx) va=0x%08lx%08lx tipo=%08lx motivo=%lu cliente=%lu gpc=%lu hub=%lu escritura=%lu\n",
                When, Unit, Inst, (ULONGLONG)(Inst & 0x0FFFFFFF) << 12, VaHi, VaLo, Type,
                Type & 0xF, (Type >> 8) & 0x1F, (Type >> 24) & 0x1F, (Type >> 6) & 1, (Type >> 7) & 1);

        if (((Inst >> 28) & 3) == 0 && (Inst & 0x0FFFFFFF) && InterlockedIncrement(&InstDumps) <= 2)
        {
            ULONG Blk[8];

            ProbeVramAccess(((ULONGLONG)(Inst & 0x0FFFFFFF) << 12) | 0x200, Blk, 8, FALSE, FALSE);
            DPRINT1("DxgKrnl: gpufault [%s]:   instancia+0x200: pdb=%08lx %08lx lim=%08lx %08lx grctx=%08lx %08lx +0x218=%08lx %08lx\n",
                    When, Blk[0], Blk[1], Blk[2], Blk[3], Blk[4], Blk[5], Blk[6], Blk[7]);
        }
    }
#undef PRB

    if (!Found)
        DPRINT1("DxgKrnl: gpufault [%s]: sin registros de fallo MMU latcheados\n", When);
}

/*
 * Paso 16 (171246.txt): la instancia del fallo GR (0x7f5a4000) tiene el puntero al contexto GR
 * (+0x210/+0x214) = 0x00000004 / 0 (valido, VA 0). Para saber si es el canal 3D y CUANDO (o si
 * nunca) el RM enlaza el contexto, se recorre PCCSR (BAR0 + 0x800000 + 8*canal: +0 instancia,
 * bit 31 enlazado, 29:28 destino, 27:0 instancia >> 12; +4 control/estado) y, para cada canal
 * enlazado con instancia en VRAM, se vuelca instancia+0x200..+0x21c (PDB, limite, contexto GR).
 */
VOID
DxgkIntProbeChannels(
    _In_ PCSTR When)
{
    ULONG Ch, Count = 0;

    if (!ProbeMapWholeBar0())
        return;

    for (Ch = 0; Ch < 512; Ch++)
    {
        ULONG Inst = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x800000 + Ch * 8));
        ULONG Ctl = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x800004 + Ch * 8));
        ULONG Blk[8];

        if (!(Inst & 0x80000000) || (Inst & 0xfff00000) == 0xbad00000)
            continue;

        Count++;
        if (((Inst >> 28) & 3) != 0 || !(Inst & 0x0FFFFFFF))
        {
            DPRINT1("DxgKrnl: canales [%s]: ch %lu inst=%08lx ctl=%08lx (instancia fuera de VRAM)\n",
                    When, Ch, Inst, Ctl);
            continue;
        }

        ProbeVramAccess(((ULONGLONG)(Inst & 0x0FFFFFFF) << 12) | 0x200, Blk, 8, FALSE, FALSE);
        DPRINT1("DxgKrnl: canales [%s]: ch %lu inst=0x%llx ctl=%08lx pdb=%08lx%08lx lim=%08lx%08lx grctx=%08lx%08lx%s\n",
                When, Ch, (ULONGLONG)(Inst & 0x0FFFFFFF) << 12, Ctl, Blk[1], Blk[0], Blk[3], Blk[2],
                Blk[5], Blk[4],
                (Blk[4] & 4) && !(Blk[4] & ~0xFFFul) && !Blk[5] ? " <- CONTEXTO GR SIN ENLAZAR (VA 0)" : "");
    }

    DPRINT1("DxgKrnl: canales [%s]: %lu canales enlazados\n", When, Count);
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
 * 10.46 (confirmado en hardware, cuadrante azul): el patron de bloques depende de
 * los bits 20..22 de la direccion fisica (Sum & 7). La tabla Pair solo tiene 4
 * columnas (Key & 3 = Hi, un byte = 4 pares de 2 bits), asi que los 8 patrones
 * se reducen a 4 columnas: los bits 20/21 eligen la columna y el bit 22 la
 * permuta con XOR 1 (0,1,2,3 -> 1,0,3,2). La columna Hi=3 no estaba calibrada
 * y se completa como el valor que falta de la fila (cuadrado latino).
 */
static const UCHAR g_ProbePatternColumn[8] = { 0, 1, 2, 3, 1, 0, 3, 2 };

static
ULONG
ProbeSwizzleLocal(
    _In_ ULONG X,
    _In_ ULONG Y,
    _In_ ULONG Base)
{
    /*
     * X/Y son relativos a la superficie. Los bits 8/9 de Y hacen de bits 20/21
     * de la direccion; con una base distinta de cero hay que usar los bits
     * 20..22 de la direccion ABSOLUTA: (Base>>20) + (Y>>8).
     */
    ULONG Hi = g_ProbePatternColumn[((Base >> 20) + (Y >> 8)) & 7];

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

    if ((Key & 3) == 3)
    {
        /* Hi=3 sin calibrar: la fila es una permutacion de 0..3 (0+1+2+3 = 6). */
        Pair = 6 - ((Entry & 3) + ((Entry >> 2) & 3) + ((Entry >> 4) & 3));
    }

    return (Index ^ 8) | (Pair << 5);
}

/* Desplazamiento en bytes (desde Physical) donde el layout de la primaria deja el pixel (X,Y). */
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
    ULONG Word = ProbeSwizzleLocal(X, Y, Physical);

    UNREFERENCED_PARAMETER(Height);
    return (BlockY * BlocksPerRow + BlockX) * PROBE_BLOCK_BYTES + Word * 4;
}

/* Actualiza la cache de la sombra y devuelve cuantos bloques cambiaron, sin
 * tocar registros ni VRAM. Se usa para decidir si hace falta un Present GPU. */
ULONG
DxgkIntProbeShadowChanged(
    _In_reads_(Stride * Height) const ULONG *Pixels,
    _Inout_updates_(Stride * Height) PULONG Front,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Stride)
{
    ULONG BlocksPerRow = (Width + 15) / 16;
    ULONG BlockX, BlockY;
    ULONG ChangedBlocks = 0;

    for (BlockY = 0; BlockY * PROBE_BLOCK_ROWS < Height; BlockY++)
    {
        for (BlockX = 0; BlockX < BlocksPerRow; BlockX++)
        {
            ULONG X0 = BlockX * 16;
            ULONG Columns = min(16, Width - X0);
            ULONG Row;
            BOOLEAN Changed = FALSE;

            for (Row = 0; Row < PROBE_BLOCK_ROWS; Row++)
            {
                ULONG Y = BlockY * PROBE_BLOCK_ROWS + Row;

                if (Y >= Height)
                    break;

                if (RtlCompareMemory(&Pixels[Y * Stride + X0],
                                     &Front[Y * Stride + X0],
                                     Columns * sizeof(ULONG)) != Columns * sizeof(ULONG))
                {
                    Changed = TRUE;
                    RtlCopyMemory(&Front[Y * Stride + X0],
                                  &Pixels[Y * Stride + X0],
                                  Columns * sizeof(ULONG));
                }
            }

            if (Changed)
                ChangedBlocks++;
        }
    }

    return ChangedBlocks;
}

/*
 * Copia Pixels (Width x Height, Stride en pixeles) a la VRAM en Physical con el layout del panel:
 * bloques de 16x128 pixeles (8 KB) en orden de filas y swizzle de 3 bits dentro del bloque.
 * Front es la cache de lo ya escrito: solo se envian los bloques que cambian. Devuelve los bloques escritos.
 */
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

                    Block[ProbeSwizzleLocal(X, Y, (ULONG)Physical)] = Value;
                }
            }

            ProbeVramAccess(Physical + (ULONGLONG)(BlockY * BlocksPerRow + BlockX) * PROBE_BLOCK_BYTES,
                            Block, PROBE_BLOCK_BYTES / 4, TRUE, FALSE);
            Written++;
        }
    }

    return Written;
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

/*
 * Empaquetadas a 4 solo en x86. En amd64 los argumentos de Windows tienen
 * alineacion natural: con pshpack4, pData de GETSTANDARDALLOCATION quedaba
 * en +4 en vez de +8 y nvlddmkm x64 leia la mitad alta de un puntero
 * (0xFFFFF880) y paraba con 0x7E en el hilo de modeset.
 */
#if !defined(_AMD64_)
#include <pshpack4.h>
#endif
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

typedef struct _PROBE_DESTROYALLOCATION
{
    ULONG NumAllocations;
    const PVOID *pAllocationList;
    PVOID hResource;
    ULONG Flags;
} PROBE_DESTROYALLOCATION;

typedef struct _PROBE_GETSTANDARDALLOCATION
{
    ULONG StandardAllocationType;   /* 1 = primaria compartida */
    PVOID pData;
    PVOID pAllocationPrivateDriverData;
    ULONG AllocationPrivateDriverDataSize;
    PVOID pResourcePrivateDriverData;
    ULONG ResourcePrivateDriverDataSize;
} PROBE_GETSTANDARDALLOCATION;
#if !defined(_AMD64_)
#include <poppack.h>
#endif

/* Los offsets del WDK de Windows */
#if defined(_AMD64_)
C_ASSERT(FIELD_OFFSET(PROBE_GETSTANDARDALLOCATION, pData) == 0x08);
C_ASSERT(FIELD_OFFSET(PROBE_GETSTANDARDALLOCATION, pAllocationPrivateDriverData) == 0x10);
C_ASSERT(FIELD_OFFSET(PROBE_GETSTANDARDALLOCATION, AllocationPrivateDriverDataSize) == 0x18);
C_ASSERT(FIELD_OFFSET(PROBE_GETSTANDARDALLOCATION, pResourcePrivateDriverData) == 0x20);
C_ASSERT(FIELD_OFFSET(PROBE_QUERYADAPTERINFO, pInputData) == 0x08);
C_ASSERT(FIELD_OFFSET(PROBE_DESTROYALLOCATION, pAllocationList) == 0x08);
#else
C_ASSERT(FIELD_OFFSET(PROBE_GETSTANDARDALLOCATION, pData) == 0x04);
C_ASSERT(FIELD_OFFSET(PROBE_GETSTANDARDALLOCATION, pResourcePrivateDriverData) == 0x10);
#endif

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
DxgkIntProbeCreateSurface(
    _In_ PVOID Context,
    _In_ ULONG Width,
    _In_ ULONG Height,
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
    Primary.Width = Width;
    Primary.Height = Height;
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
        /* La primaria y la sombra comparten el mismo stride alineado. Usar
         * Width*Height*4 trunca modos cuyo pitch supera Width*4 (p.ej.
         * 1360x768: 5504*768, no 4096*768). */
        Info->Size = (SIZE_T)DxgWddmQueryShadowPitch(Width, Height) * Height;
        Info->PreferredSegment.SegmentId0 = 2;
        Info->PreferredSegment.Direction0 = 0;
        Info->SupportedReadSegmentSet = 0x2;
        Info->SupportedWriteSegmentSet = 0x2;
        Info->EvictionSegmentSet = 0x2;
        Info->Flags.Value = 0;

        Status = CreateAllocation(Context, &CreateArg);
        /* El miniport puede limpiar estos campos al devolver. El primary se
         * abrira despues para Present y necesita los mismos datos privados. */
        Info->pPrivateDriverData = PrivateData;
        Info->PrivateDriverDataSize = PrivateSize;
        DPRINT1("DxgKrnl: probe: CreateAllocation -> 0x%lx, handle %p, size %lu, priv=%p/%lu\n",
                (ULONG)Status, Info->hAllocation, (ULONG)Info->Size,
                Info->pPrivateDriverData, Info->PrivateDriverDataSize);
    }
}

/* La superficie primaria del modo elegido. */
VOID
DxgkIntProbeCreatePrimarySurface(
    _In_ PVOID Context,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _Out_ DXGK_ALLOCATIONINFO *Info)
{
    DxgkIntProbeCreateSurface(Context, Width, Height, Info);
}

VOID
DxgkIntProbeDestroyPrimarySurface(
    _In_ PVOID Context,
    _In_ PVOID hAllocation,
    _In_ PVOID PrivateData)
{
    PROBE_DDI DestroyAllocation = (PROBE_DDI)g_MiniportInitData.DxgkDdiDestroyAllocation;

    if (hAllocation && ProbeInMiniport(DestroyAllocation))
    {
        PROBE_DESTROYALLOCATION Arg;

        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.NumAllocations = 1;
        Arg.pAllocationList = &hAllocation;
        DestroyAllocation(Context, &Arg);
    }
    if (PrivateData)
        ExFreePoolWithTag(PrivateData, PROBE_TAG);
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
