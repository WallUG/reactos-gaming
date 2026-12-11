/*
 * PROJECT:     ReactOS WDDM - dxgkrnl
 * PURPOSE:     Diagnostico: vuelca el registro interno de eventos de nvlddmkm
 *
 * nvlddmkm.sys 365.19 (x86) lleva un registro de eventos propio: la rutina
 * de RVA 0xB3BE8 anota en un bufer circular la entrada, la salida y los
 * errores de sus funciones, con su codigo y sus argumentos (entre ellos el
 * estado). Cuando su DxgkDdiStartDevice falla solo devuelve un NTSTATUS;
 * este registro dice que paso interno fallo.
 *
 * El objeto del registro esta en RVA 0x659C08:
 *
 *   +0xD4 + 4*c   numero de identificadores de evento de la categoria c
 *   +0xE4 + 4*c   tabla de mascaras: un ULONG por identificador
 *   +0xF4 + 4*c   numero de registros del bufer circular
 *   +0x118 + 4*c  el bufer (registros de 0x68 bytes)
 *   +0x128 + 4*c  contador de eventos; el ultimo esta en contador % numero
 *
 * La categoria es (codigo >> 28) & 7 y el identificador el byte bajo. Un
 * evento solo se anota si mascara[id] & (codigo >> 8) & 0xFFFFF no es cero,
 * asi que antes del arranque se ponen todas las mascaras a 0xFFFFF.
 *
 * Un registro: +0x00 el codigo, +0x04..+0x20 ocho argumentos, +0x24 el
 * proceso, +0x28 el hilo, +0x30 el contador de rendimiento, +0x38..+0x5C
 * diez argumentos mas.
 *
 * Todo esto vale SOLO para ese binario: se comprueba el tamano de la imagen
 * y su fecha antes de tocar nada. Es una herramienta de diagnostico, no
 * forma parte del contrato con el miniport.
 */

#include "dxgkrnl.h"
#include <debug.h>

#ifdef _M_IX86

#define NVLOG_IMAGE_SIZE       0x00A7F000
#define NVLOG_IMAGE_TIMESTAMP  0x57311C77
#define NVLOG_OBJECT_RVA       0x00659C08
#define NVLOG_CATEGORIES       4
#define NVLOG_RECORD_SIZE      0x68
#define NVLOG_MAX_IDS          4096
#define NVLOG_MAX_RECORDS      0x100000

static PUCHAR g_NvLogObject = NULL;
static ULONG g_NvLogStartCount[NVLOG_CATEGORIES];
static ULONG g_NvLogLastCount[NVLOG_CATEGORIES];

static
BOOLEAN
NvLogValid(
    _In_ PVOID Address,
    _In_ ULONG Length)
{
    return Address &&
           MmIsAddressValid(Address) &&
           MmIsAddressValid((PUCHAR)Address + Length - 1);
}

static
ULONG
NvLogField(
    _In_ ULONG Offset,
    _In_ ULONG Category)
{
    return *(PULONG)(g_NvLogObject + Offset + 4 * Category);
}

/*
 * DxgkIntNvLogPrepare: localiza el registro del miniport y activa todos
 * sus eventos. Si el miniport no es el binario esperado no hace nada.
 */
VOID
DxgkIntNvLogPrepare(VOID)
{
    PUCHAR Base;
    ULONG Category;
    ULONG PeOffset;

    g_NvLogObject = NULL;

    if (!g_MiniportDriverObject ||
        g_MiniportDriverObject->DriverSize != NVLOG_IMAGE_SIZE)
    {
        return;
    }

    Base = (PUCHAR)g_MiniportDriverObject->DriverStart;
    if (!NvLogValid(Base, 0x400))
        return;

    PeOffset = *(PULONG)(Base + 0x3C);
    if (PeOffset > 0x300 || *(PULONG)(Base + PeOffset + 8) != NVLOG_IMAGE_TIMESTAMP)
        return;

    if (!NvLogValid(Base + NVLOG_OBJECT_RVA, 0x140))
        return;

    g_NvLogObject = Base + NVLOG_OBJECT_RVA;

    for (Category = 0; Category < NVLOG_CATEGORIES; Category++)
    {
        ULONG Ids = NvLogField(0xD4, Category);
        PULONG Masks = (PULONG)NvLogField(0xE4, Category);
        ULONG Records = NvLogField(0xF4, Category);
        PVOID Ring = (PVOID)NvLogField(0x118, Category);
        ULONG Enabled = 0;

        g_NvLogStartCount[Category] = NvLogField(0x128, Category);
        g_NvLogLastCount[Category] = g_NvLogStartCount[Category];

        /* Sin bufer el miniport no puede anotar: activar la mascara le
           haria escribir en un puntero nulo. */
        if (Ring && Records && Records <= NVLOG_MAX_RECORDS &&
            Ids && Ids <= NVLOG_MAX_IDS &&
            NvLogValid(Masks, Ids * sizeof(ULONG)))
        {
            ULONG Id;

            for (Id = 0; Id < Ids; Id++)
                Masks[Id] = 0xFFFFF;
            Enabled = Ids;
        }

        DPRINT1("DxgKrnl: nvlog: categoria %lu: %lu ids, %lu registros en %p, contador %lu, activados %lu\n",
                Category, Ids, Records, Ring,
                g_NvLogStartCount[Category], Enabled);
    }
}

/*
 * DxgkIntNvLogDump: vuelca los ultimos eventos de cada categoria, en orden
 * cronologico, contando solo los anotados desde DxgkIntNvLogPrepare.
 */
VOID
DxgkIntNvLogDump(VOID)
{
    /* Cuantos se vuelcan por categoria: la 2 es la de errores */
    static const ULONG Limit[NVLOG_CATEGORIES] = { 140, 40, 40, 16 };
    ULONG Category;

    if (!g_NvLogObject)
        return;

    for (Category = 0; Category < NVLOG_CATEGORIES; Category++)
    {
        ULONG Records = NvLogField(0xF4, Category);
        PUCHAR Ring = (PUCHAR)NvLogField(0x118, Category);
        ULONG Count = NvLogField(0x128, Category);
        ULONG New = Count - g_NvLogStartCount[Category];
        ULONG Shown;
        ULONG Back;

        DPRINT1("DxgKrnl: nvlog: categoria %lu: %lu eventos nuevos\n", Category, New);

        if (!Ring || !Records || Records > NVLOG_MAX_RECORDS)
            continue;

        Shown = New;
        if (Shown > Records)
            Shown = Records;
        if (Shown > Limit[Category])
            Shown = Limit[Category];

        for (Back = Shown; Back > 0; Back--)
        {
            ULONG Index = (Count - (Back - 1)) % Records;
            PULONG Record = (PULONG)(Ring + Index * NVLOG_RECORD_SIZE);

            if (!NvLogValid(Record, NVLOG_RECORD_SIZE))
                break;

            DPRINT1("DxgKrnl: nvlog c%lu %08lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx | %08lx %08lx %08lx %08lx %08lx %08lx\n",
                    Category, Record[0],
                    Record[1], Record[2], Record[3], Record[4],
                    Record[5], Record[6], Record[7], Record[8],
                    Record[14], Record[15], Record[16], Record[17],
                    Record[18], Record[19]);
        }
    }
}

/*
 * DxgkIntNvLogDelta (10.33): vuelca SOLO lo anotado desde la llamada anterior
 * (o desde Prepare), con una etiqueta. Se llama tras cada envio importante:
 * el primer envio tras el cual aparecen eventos nuevos de las categorias 1
 * (avisos), 2 (errores) o 3 (DMA/cola) es el que el driver ha tratado de
 * forma distinta. La categoria 0 (entrada/salida de funciones) es ruido en
 * su mayoria: solo se cuenta y se muestran los ultimos 6.
 */
VOID
DxgkIntNvLogDelta(
    _In_ PCSTR Tag)
{
    static const ULONG Limit[NVLOG_CATEGORIES] = { 6, 16, 16, 24 };
    ULONG Category;

    if (!g_NvLogObject)
        return;

    for (Category = 0; Category < NVLOG_CATEGORIES; Category++)
    {
        ULONG Records = NvLogField(0xF4, Category);
        PUCHAR Ring = (PUCHAR)NvLogField(0x118, Category);
        ULONG Count = NvLogField(0x128, Category);
        ULONG New = Count - g_NvLogLastCount[Category];
        ULONG Shown;
        ULONG Back;

        g_NvLogLastCount[Category] = Count;

        if (!New)
            continue;

        DPRINT1("DxgKrnl: nvlog delta [%s]: categoria %lu: %lu eventos nuevos\n", Tag, Category, New);

        if (!Ring || !Records || Records > NVLOG_MAX_RECORDS)
            continue;

        Shown = New;
        if (Shown > Records)
            Shown = Records;
        if (Shown > Limit[Category])
            Shown = Limit[Category];

        for (Back = Shown; Back > 0; Back--)
        {
            ULONG Index = (Count - (Back - 1)) % Records;
            PULONG Record = (PULONG)(Ring + Index * NVLOG_RECORD_SIZE);

            if (!NvLogValid(Record, NVLOG_RECORD_SIZE))
                break;

            DPRINT1("DxgKrnl: nvlog d c%lu %08lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx | %08lx %08lx %08lx %08lx\n",
                    Category, Record[0],
                    Record[1], Record[2], Record[3], Record[4],
                    Record[5], Record[6], Record[7], Record[8],
                    Record[14], Record[15], Record[16], Record[17]);
            if (Category == 2)
            {
                DPRINT1("DxgKrnl: nvlog d c2+   %08lx %08lx %08lx %08lx %08lx %08lx\n",
                        Record[18], Record[19], Record[20],
                        Record[21], Record[22], Record[23]);
            }
        }
    }
}

#else /* !_M_IX86 */

/*
 * Los desplazamientos y la anchura de los punteros de arriba son los del
 * binario x86; el registro del nvlddmkm x64 esta sin medir, asi que aqui no
 * se toca.
 */
VOID
DxgkIntNvLogPrepare(VOID)
{
}

VOID
DxgkIntNvLogDump(VOID)
{
}

VOID
DxgkIntNvLogDelta(
    _In_ PCSTR Stage)
{
    UNREFERENCED_PARAMETER(Stage);
}

#endif /* !_M_IX86 */
