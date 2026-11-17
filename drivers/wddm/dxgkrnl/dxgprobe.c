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

/*
 * Lee de la VRAM por la ventana PRAMIN de BAR0. Es lo contrario de
 * DxgkIntProbeVramWrite: sirve para leer lo que hay en la apertura, que
 * es donde el driver pone la tabla de paginas.
 */
VOID
DxgkIntProbeVramRead(
    _In_ ULONGLONG Physical,
    _Out_writes_(Words) ULONG *Data,
    _In_ ULONG Words)
{
    if (!ProbeMapWholeBar0())
        return;

    ProbeVramAccess(Physical, Data, Words, FALSE, FALSE);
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
    _In_ ULONG Y)
{
#define B(v, k) (((v) >> (k)) & 1)
    ULONG Key = (B(X, 3) << 12) | (B(X, 4) << 11) | (B(X, 6) << 10) |
                (B(X, 8) << 9) | (B(X, 9) << 8) |
                (B(Y, 2) << 7) | (B(Y, 3) << 6) | (B(Y, 4) << 5) | (B(Y, 5) << 4) |
                (B(Y, 6) << 3) | (B(Y, 7) << 2) | (B(Y, 8) << 1) | B(Y, 9);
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

                    Block[ProbeSwizzleLocal(X, Y)] =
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

/*
 * Estado del planificador de la GPU (Kepler), solo lecturas de BAR0:
 * interrupciones pendientes, PFIFO, fallos de MMU, estado de motores y de
 * PBDMA, y la tabla de canales. Se imprimen solo los grupos no nulos.
 */
static
VOID
ProbeGpuRange(
    _In_ PCSTR When,
    _In_ PCSTR Name,
    _In_ ULONG Start,
    _In_ ULONG End)
{
    ULONG Register;

    for (Register = Start; Register < End; Register += 16)
    {
        ULONG W0 = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Register));
        ULONG W1 = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Register + 4));
        ULONG W2 = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Register + 8));
        ULONG W3 = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Register + 12));

        if ((W0 | W1 | W2 | W3) == 0)
            continue;

        DPRINT1("DxgKrnl: gpu [%s] %s %06lx: %08lx %08lx %08lx %08lx\n",
                When, Name, Register, W0, W1, W2, W3);
    }
}

VOID
DxgkIntProbeGpuState(
    _In_ PCSTR When)
{
    ULONG Pbdma;

    if (!ProbeMapWholeBar0())
        return;

    ProbeGpuRange(When, "pmc", 0x000100, 0x000110);
    ProbeGpuRange(When, "pmc", 0x000140, 0x000150);
    ProbeGpuRange(When, "pmc", 0x000200, 0x000210);
    ProbeGpuRange(When, "fifo", 0x002100, 0x002110);
    ProbeGpuRange(When, "fifo", 0x002140, 0x002150);
    ProbeGpuRange(When, "fifo", 0x002250, 0x002290);
    ProbeGpuRange(When, "fifo", 0x002390, 0x0023a0);
    ProbeGpuRange(When, "fifo", 0x002520, 0x002530);
    ProbeGpuRange(When, "fifo", 0x002590, 0x0025a0);
    ProbeGpuRange(When, "fifo", 0x002630, 0x002680);
    ProbeGpuRange(When, "fifo", 0x002a00, 0x002a40);
    ProbeGpuRange(When, "mmu", 0x002800, 0x002900);
    ProbeGpuRange(When, "pbst", 0x003080, 0x0030a0);

    for (Pbdma = 0; Pbdma < 3; Pbdma++)
    {
        ULONG Base = 0x040000 + Pbdma * 0x2000;

        ProbeGpuRange(When, "pbdma", Base + 0x000, Base + 0x060);
        ProbeGpuRange(When, "pbdma", Base + 0x080, Base + 0x0a0);
        ProbeGpuRange(When, "pbdma", Base + 0x100, Base + 0x150);
    }

    ProbeGpuRange(When, "chan", 0x800000, 0x800400);
}

static
VOID
ProbeReadPhysical(
    _In_ ULONGLONG Physical,
    _In_ ULONG Target,
    _Out_writes_(Words) PULONG Data,
    _In_ ULONG Words)
{
    RtlZeroMemory(Data, Words * sizeof(ULONG));

    if (Target == 0)
    {
        ProbeVramAccess(Physical, Data, Words, FALSE, FALSE);
    }
    else
    {
        PHYSICAL_ADDRESS Address;
        PULONG Mapped;

        if (Physical >> 32)
            return;

        Address.QuadPart = (LONGLONG)Physical;
        Mapped = MmMapIoSpace(Address, Words * sizeof(ULONG), MmNonCached);
        if (Mapped)
        {
            RtlCopyMemory(Data, Mapped, Words * sizeof(ULONG));
            MmUnmapIoSpace(Mapped, Words * sizeof(ULONG));
        }
    }
}

static
BOOLEAN
ProbeTranslateVa(
    _In_ PCSTR When,
    _In_ ULONG Chid,
    _In_ ULONGLONG Va,
    _Out_ PULONGLONG Physical,
    _Out_ PULONG Target)
{
    ULONG Channel = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + 0x800000 + Chid * 8));
    ULONGLONG Instance = (ULONGLONG)(Channel & 0x0FFFFFFF) << 12;
    ULONG Pdb[2], Pde[2], Pte[2];
    ULONGLONG PdbAddress, Table;
    ULONG PdbTarget;

    ProbeReadPhysical(Instance + 0x200, (Channel >> 28) & 3, Pdb, 2);
    PdbAddress = ((ULONGLONG)(Pdb[1] & 0xFF) << 32) | (Pdb[0] & 0xFFFFF000);
    PdbTarget = Pdb[0] & 3;

    ProbeReadPhysical(PdbAddress + (Va >> 27) * 8, PdbTarget, Pde, 2);

    if (Pde[1] & 3)
    {
        Table = (ULONGLONG)(Pde[1] & 0xFFFFFFF0) << 8;
        ProbeReadPhysical(Table + ((Va >> 12) & 0x7FFF) * 8, (Pde[1] & 3) == 1 ? 0 : 2, Pte, 2);
        if (Pte[0] & 1)
        {
            *Physical = ((ULONGLONG)(Pte[0] & 0xFFFFFFF0) << 8) | (Va & 0xFFF);
            goto Found;
        }
    }

    if (Pde[0] & 3)
    {
        Table = (ULONGLONG)(Pde[0] & 0xFFFFFFF0) << 8;
        ProbeReadPhysical(Table + ((Va >> 17) & 0x3FF) * 8, (Pde[0] & 3) == 1 ? 0 : 2, Pte, 2);
        if (Pte[0] & 1)
        {
            *Physical = ((ULONGLONG)(Pte[0] & 0xFFFFFFF0) << 8) | (Va & 0x1FFFF);
            goto Found;
        }
    }

    DPRINT1("DxgKrnl: gpu [%s] va 0x%llx canal %lu: sin traducir (canal %08lx pdb %08lx %08lx pde %08lx %08lx)\n",
            When, Va, Chid, Channel, Pdb[0], Pdb[1], Pde[0], Pde[1]);
    return FALSE;

Found:
    *Target = (Pte[1] >> 1) & 3;
    DPRINT1("DxgKrnl: gpu [%s] va 0x%llx canal %lu -> fisica 0x%llx (pte %08lx %08lx, pde %08lx %08lx)\n",
            When, Va, Chid, *Physical, Pte[0], Pte[1], Pde[0], Pde[1]);
    return TRUE;
}

static
VOID
ProbeDumpGpuVa(
    _In_ PCSTR When,
    _In_ PCSTR Name,
    _In_ ULONG Chid,
    _In_ ULONGLONG Va,
    _In_ ULONG Words)
{
    ULONG Data[32];
    ULONGLONG Physical;
    ULONG Target;
    ULONG Index;

    if (!ProbeTranslateVa(When, Chid, Va, &Physical, &Target))
        return;

    Words = min(Words, 32);
    Words = min(Words, (ULONG)((PAGE_SIZE - (Physical & (PAGE_SIZE - 1))) / 4));
    ProbeReadPhysical(Physical, Target, Data, Words);

    for (Index = 0; Index < Words; Index += 4)
    {
        DPRINT1("DxgKrnl: gpu [%s] %s +%02lx: %08lx %08lx %08lx %08lx\n",
                When, Name, Index * 4, Data[Index],
                Index + 1 < Words ? Data[Index + 1] : 0,
                Index + 2 < Words ? Data[Index + 2] : 0,
                Index + 3 < Words ? Data[Index + 3] : 0);
    }
}

/*
 * Donde se ha parado el PBDMA 1: su entrada de GPFIFO actual, el
 * pushbuffer que apunta y la memoria del semaforo que espera.
 */
VOID
DxgkIntProbeGpuStall(
    _In_ PCSTR When)
{
    const ULONG Base = 0x042000;
    ULONG Chid, GpGet, GpPut, GpBaseLo, GpBaseHi, Entry[2], Mask, Index, Count = 0;
    ULONGLONG GpVa, PbVa, Physical;
    ULONG Target;

    if (!ProbeMapWholeBar0())
        return;

    ProbeGpuRange(When, "pbdma1", Base + 0x000, Base + 0x200);
    ProbeGpuRange(When, "topo", 0x022700, 0x022780);
    ProbeGpuRange(When, "gr", 0x400100, 0x400120);
    ProbeGpuRange(When, "gr", 0x400700, 0x400720);
    ProbeGpuRange(When, "ce0", 0x104900, 0x104920);
    ProbeGpuRange(When, "ce0", 0x104f10, 0x104f20);
    ProbeGpuRange(When, "ce1", 0x105900, 0x105920);
    ProbeGpuRange(When, "ce1", 0x105f10, 0x105f20);
    ProbeGpuRange(When, "ce2", 0x106900, 0x106920);
    ProbeGpuRange(When, "ce2", 0x106f10, 0x106f20);

    Chid = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Base + 0x120)) & 0xFFF;
    GpGet = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Base + 0x014));
    GpBaseLo = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Base + 0x048));
    GpBaseHi = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Base + 0x04c));

    GpPut = READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Base + 0x000));
    Mask = (1u << ((GpBaseHi >> 16) & 0x1F)) - 1;

    for (Index = GpGet - 1; Index != GpPut && Count < 40; Index = (Index + 1) & Mask, Count++)
    {
        GpVa = (((ULONGLONG)(GpBaseHi & 0xFF) << 32) | GpBaseLo) + (ULONGLONG)(Index & Mask) * 8;
        if (!ProbeTranslateVa(When, Chid, GpVa, &Physical, &Target))
            return;

        ProbeReadPhysical(Physical, Target, Entry, 2);
        DPRINT1("DxgKrnl: gpu [%s] gpfifo[%lu] va 0x%llx: %08lx %08lx\n",
                When, Index, GpVa, Entry[0], Entry[1]);

        PbVa = ((ULONGLONG)(Entry[1] & 0xFF) << 32) | (Entry[0] & 0xFFFFFFFC);
        ProbeDumpGpuVa(When, "pushbuffer", Chid, PbVa, min((Entry[1] >> 10) & 0x1FFFFF, 32));
    }

    for (Index = 0; Index < 0x2000; Index += PAGE_SIZE)
    {
        ULONG Page[16];
        ULONG Offset;

        if (!ProbeTranslateVa(When, Chid, 0x100000000ULL + Index, &Physical, &Target))
            continue;

        for (Offset = 0; Offset < PAGE_SIZE; Offset += sizeof(Page))
        {
            ULONG Word;

            ProbeReadPhysical(Physical + Offset, Target, Page, 16);
            for (Word = 0; Word < 16; Word += 4)
            {
                if ((Page[Word] | Page[Word + 1] | Page[Word + 2] | Page[Word + 3]) == 0)
                    continue;
                DPRINT1("DxgKrnl: gpu [%s] semaforos +%04lx: %08lx %08lx %08lx %08lx\n",
                        When, Index + Offset + Word * 4, Page[Word], Page[Word + 1], Page[Word + 2], Page[Word + 3]);
            }
        }
    }

    ProbeDumpGpuVa(When, "semaforo 038", Chid,
                   ((ULONGLONG)(READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Base + 0x038)) & 0xFF) << 32) |
                   READ_REGISTER_ULONG((PULONG)(g_ProbeBar0 + Base + 0x03c)), 4);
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
