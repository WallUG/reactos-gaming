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
VOID
DxgkIntProbeChannelDump(VOID)
{
    ULONG Ch, Shown = 0;

    if (!ProbeMapWholeBar0())
        return;

    DPRINT1("DxgKrnl: canales: ===== PCCSR -> bloque de instancia -> PDB -> PDE (solo lectura) =====\n");
    for (Ch = 0; Ch < 512 && Shown < 12; Ch++)
    {
        ULONG Inst = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x800000 + Ch * 8));
        ULONG Ctl = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x800004 + Ch * 8));
        ULONGLONG InstAddr;
        ULONG Blk[4], Pdb[4], Target;

        if (!Inst && !Ctl)
            continue;
        Shown++;
        Target = (Inst >> 28) & 3;
        InstAddr = (ULONGLONG)(Inst & 0x0FFFFFFF) << 12;
        DPRINT1("DxgKrnl: canales: canal %lu: INST %08lx CTL %08lx -> bloque 0x%llx destino %lu\n",
                Ch, Inst, Ctl, InstAddr, Target);
        if (Target != 0 || !(Inst & 0x80000000))
            continue;

        RtlZeroMemory(Blk, sizeof(Blk));
        ProbeVramAccess(InstAddr + 0x200, Blk, 4, FALSE, FALSE);
        DPRINT1("DxgKrnl: canales: canal %lu: instancia+0x200: %08lx %08lx %08lx %08lx (PDB lo/hi, limite lo/hi)\n",
                Ch, Blk[0], Blk[1], Blk[2], Blk[3]);
        {
            ULONGLONG Pd = ((ULONGLONG)Blk[1] << 32) | (Blk[0] & 0xFFFFF000);
            static ULONG Pdes[512];
            ULONG Idx, NonZero = 0;

            if (Pd == 0 || Pd > 0x200000000ull || (Blk[0] & 6))
                continue;   /* PDB en memoria del sistema o vacio */
            RtlZeroMemory(Pdb, sizeof(Pdb));
            ProbeVramAccess(Pd, Pdb, 4, FALSE, FALSE);
            DPRINT1("DxgKrnl: canales: canal %lu: PDB 0x%llx: %08lx %08lx %08lx %08lx\n", Ch, Pd, Pdb[0], Pdb[1], Pdb[2], Pdb[3]);

            /* MAPA COMPLETO: las 256 PDE (2 KB), cada una cubre 128 MB (VA = indice << 27). */
            RtlZeroMemory(Pdes, sizeof(Pdes));
            ProbeVramAccess(Pd, Pdes, 512, FALSE, FALSE);
            for (Idx = 0; Idx < 256; Idx++)
            {
                ULONG D0 = Pdes[Idx * 2], D1 = Pdes[Idx * 2 + 1];
                ULONGLONG Big = (ULONGLONG)(D0 & 0xFFFFFFF0) << 8;
                ULONGLONG Small = (ULONGLONG)(D1 & 0xFFFFFFF0) << 8;
                ULONG t;

                if (!D0 && !D1)
                    continue;
                NonZero++;
                DPRINT1("DxgKrnl: canales: canal %lu: PDE[%lu] VA 0x%llx..0x%llx en 0x%llx: %08lx %08lx -> tabla grande 0x%llx (valida %lu), tabla pequena 0x%llx\n",
                        Ch, Idx, (ULONGLONG)Idx << 27, ((ULONGLONG)Idx << 27) + 0x07FFFFFF, Pd + Idx * 8, D0, D1,
                        Big, D0 & 1, Small);
                /* Crudo en decimal y las 3 decodificaciones del puntero (sin desplazar, << 8, << 12). */
                DPRINT1("DxgKrnl: canales: canal %lu: PDE[%lu] CRUDO dword0 %08lx (%lu) dword1 %08lx (%lu); puntero grande: sin desplazar 0x%lx, <<8 0x%llx, <<12 0x%llx; pequeno: sin desplazar 0x%lx, <<8 0x%llx, <<12 0x%llx\n",
                        Ch, Idx, D0, D0, D1, D1,
                        D0 & 0xFFFFFFF0, (ULONGLONG)(D0 & 0xFFFFFFF0) << 8, (ULONGLONG)(D0 & 0xFFFFFFF0) << 12,
                        D1 & 0xFFFFFFF0, (ULONGLONG)(D1 & 0xFFFFFFF0) << 8, (ULONGLONG)(D1 & 0xFFFFFFF0) << 12);
                /*
                 * La tabla grande de la PDE[10] (VA 0x50000000, PTE de 128 KB, 8 bytes): SIN cabecera.
                 * Se vuelcan la 0..63 completas y la 72..79 (donde escribia por error el experimento viejo).
                 * dword1 de la PDE = puntero a la tabla PEQUENA (>>4<<12), no un limite.
                 */
                if (Idx == 10 && Big && Big < 0x200000000ull)
                {
                    ULONG P[16], q;

                    for (q = 0; q < 9; q++)
                    {
                        ULONG First = (q < 8) ? q * 8 : 72;

                        RtlZeroMemory(P, sizeof(P));
                        ProbeVramAccess(Big + First * 8, P, 16, FALSE, FALSE);
                        DPRINT1("DxgKrnl: canales: canal %lu: PDE[10] tabla grande PTE %lu..%lu (0x%llx): %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx\n",
                                Ch, First, First + 7, Big + First * 8,
                                P[0], P[1], P[2], P[3], P[4], P[5], P[6], P[7], P[8], P[9], P[10], P[11], P[12], P[13], P[14], P[15]);
                    }
                }
                /* Primeras PTEs de cada tabla, en crudo. Apertura de la PDE: 0 invalida, 1 VRAM, 2/3 sistema. */
                for (t = 0; t < 2; t++)
                {
                    ULONGLONG Tab = t ? Small : Big;
                    ULONG Ap = (t ? D1 : D0) & 3;
                    ULONG Pte[64], n, Show = 8;

                    if (!Tab || !Ap || (Ap == 1 && Tab > 0x200000000ull))
                        continue;
                    if (Ap >= 2 && Ch != 0)
                        continue;   /* tablas en RAM: solo se mapean para el canal 0 */
                    /* 10.28: PDE[10] pequena (0x7FAA0000) y PDE[34] (sombra, en RAM): 32 entradas */
                    if (Ch == 0 && (Idx == 10 || Idx == 34 || Idx == 8) && t)
                        Show = 32;
                    ProbeReadTable(Ap, Tab, Pte, Show * 2);
                    for (n = 0; n < Show; n += 8)
                        DPRINT1("DxgKrnl: canales: canal %lu: PDE[%lu] tabla %s (apertura %lu) 0x%llx PTE %lu..%lu: %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx %08lx:%08lx\n",
                                Ch, Idx, t ? "pequena" : "grande", Ap, Tab + n * 8, n, n + 7,
                                Pte[n * 2], Pte[n * 2 + 1], Pte[n * 2 + 2], Pte[n * 2 + 3], Pte[n * 2 + 4], Pte[n * 2 + 5], Pte[n * 2 + 6], Pte[n * 2 + 7],
                                Pte[n * 2 + 8], Pte[n * 2 + 9], Pte[n * 2 + 10], Pte[n * 2 + 11], Pte[n * 2 + 12], Pte[n * 2 + 13], Pte[n * 2 + 14], Pte[n * 2 + 15]);
                }
            }
            DPRINT1("DxgKrnl: canales: canal %lu: %lu PDE no vacias de 256\n", Ch, NonZero);
        }
    }
    DPRINT1("DxgKrnl: canales: ===== FIN =====\n");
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
     * 20/21 de la direccion ABSOLUTA: (Base>>20) + (Y>>8). Con base 0 es
     * identico a la calibracion original.
     */
    ULONG Hi = ((Base >> 20) + (Y >> 8)) & 3;

#define B(v, k) (((v) >> (k)) & 1)
    ULONG Key = (B(X, 3) << 12) | (B(X, 4) << 11) | (B(X, 6) << 10) |
                (B(X, 8) << 9) | (B(X, 9) << 8) |
                (B(Y, 2) << 7) | (B(Y, 3) << 6) | (B(Y, 4) << 5) | (B(Y, 5) << 4) |
                (B(Y, 6) << 3) | (B(Y, 7) << 2) | ((Hi & 1) << 1) | ((Hi >> 1) & 1);
    ULONG Pair = (g_ProbeSwizzleTable[Key >> 2] >> ((Key & 3) * 2)) & 3;
    ULONG Index = B(X, 0) | (B(X, 1) << 1) | (B(Y, 0) << 2) |
                  ((B(X, 2) ^ B(Y, 1)) << 3) | ((B(X, 2) ^ B(Y, 2)) << 4) |
                  (B(Y, 5) << 7) | (B(Y, 2) << 8) | (B(X, 3) << 9) | (B(Y, 6) << 10);
#undef B

    return (Index ^ 8) | (Pair << 5);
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

                    Block[ProbeSwizzleLocal(X, Y, (ULONG)Physical)] =
                        (X < Width && Y < Height) ? Source[Y * Stride + X] : 0;
                }
            }

            ProbeVramAccess(Physical +
                            (ULONGLONG)(BlockY * BlocksPerRow + BlockX) * PROBE_BLOCK_BYTES,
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

    ProbeDump("primaria", PrivateData, min(64, (PrivateSize + 31) / 32 * 8));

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
