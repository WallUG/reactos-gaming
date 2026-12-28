/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Driver that checks the DPCs for other processors
 *
 * drvrun.c loads it; the result is in C:\dpc.txt. Build: see drv.sh
 */
#include <ntifs.h>
#include <ntstrsafe.h>

#define PASADAS 50

NTKERNELAPI VOID NTAPI KeGenericCallDpc(PKDEFERRED_ROUTINE Routine, PVOID Context);
NTKERNELAPI VOID NTAPI KeSignalCallDpcDone(PVOID SystemArgument1);
NTKERNELAPI LOGICAL NTAPI KeSignalCallDpcSynchronize(PVOID SystemArgument2);

static CHAR Texto[4096];
static ULONG Fallos, Pruebas;

static VOID Di(PCSTR Formato, ...)
{
    CHAR Linea[160];
    va_list Lista;

    va_start(Lista, Formato);
    RtlStringCbVPrintfA(Linea, sizeof(Linea), Formato, Lista);
    va_end(Lista);
    RtlStringCbCatA(Texto, sizeof(Texto), Linea);
}

#define MIRA(Bien, ...) do { ++Pruebas; if (!(Bien)) { ++Fallos; Di("FALLO: " __VA_ARGS__); } } while (0)

typedef struct _DATOS
{
    KEVENT Hecho;
    LARGE_INTEGER Cuando;
    ULONG Cpu;
    ULONG Espera;
    volatile LONG Acabado;
} DATOS, *PDATOS;

static VOID NTAPI Rutina(PKDPC Dpc, PVOID Contexto, PVOID Uno, PVOID Dos)
{
    PDATOS Datos = Contexto;

    Datos->Cuando = KeQueryPerformanceCounter(NULL);
    Datos->Cpu = KeGetCurrentProcessorNumber();
    if (Datos->Espera) KeStallExecutionProcessor(Datos->Espera);
    InterlockedIncrement(&Datos->Acabado);
    KeSetEvent(&Datos->Hecho, 0, FALSE);
}

static VOID Remotas(KDPC_IMPORTANCE Importancia, PCSTR Nombre)
{
    LARGE_INTEGER Antes, Frecuencia, Limite, Pausa;
    LONGLONG Suma, Este, Menor, Mayor;
    ULONG Cpu, i, Mal, Lentas;
    DATOS Datos;
    KDPC Dpc;

    Limite.QuadPart = -10000000;
    Pausa.QuadPart = -20000;
    for (Cpu = 0; Cpu < (ULONG)KeNumberProcessors; ++Cpu)
    {
        KeInitializeDpc(&Dpc, Rutina, &Datos);
        KeSetTargetProcessorDpc(&Dpc, (CCHAR)Cpu);
        KeSetImportanceDpc(&Dpc, Importancia);
        Suma = Mayor = 0;
        Menor = MAXLONGLONG;
        for (i = 0, Mal = 0, Lentas = 0; i < PASADAS; ++i)
        {
            RtlZeroMemory(&Datos, sizeof(Datos));
            KeInitializeEvent(&Datos.Hecho, NotificationEvent, FALSE);
            KeDelayExecutionThread(KernelMode, FALSE, &Pausa);
            Antes = KeQueryPerformanceCounter(&Frecuencia);
            KeInsertQueueDpc(&Dpc, NULL, NULL);
            if (KeWaitForSingleObject(&Datos.Hecho, Executive, KernelMode, FALSE, &Limite) != STATUS_SUCCESS)
            {
                KeRemoveQueueDpc(&Dpc);
                ++Mal;
            }
            else
            {
                Este = (Datos.Cuando.QuadPart - Antes.QuadPart) * 1000000 / Frecuencia.QuadPart;
                Suma += Este;
                Menor = min(Menor, Este);
                Mayor = max(Mayor, Este);
                if (Este > 1000) ++Lentas;
                if (Datos.Cpu != Cpu) ++Mal;
            }
        }
        Di("  %s en la CPU %lu: media %ld us, de %ld a %ld, %lu de mas de 1 ms\n", Nombre, Cpu,
           (LONG)Suma / PASADAS, (LONG)Menor, (LONG)Mayor, Lentas);
        MIRA(Mal == 0, "%lu de %u DPC perdidas o en otra CPU\n", Mal, PASADAS);
        MIRA(Lentas <= PASADAS / 10, "esperan al siguiente tic del reloj\n");
    }
}

static VOID Vaciar(BOOLEAN ConAfinidad)
{
    ULONG Cpu, i;
    DATOS Datos;
    KDPC Dpc;

    for (Cpu = 0; Cpu < (ULONG)KeNumberProcessors; ++Cpu)
    {
        for (i = 0; i < 2; ++i)
        {
            RtlZeroMemory(&Datos, sizeof(Datos));
            KeInitializeEvent(&Datos.Hecho, NotificationEvent, FALSE);
            Datos.Espera = 3000;
            KeInitializeDpc(&Dpc, Rutina, &Datos);
            KeSetTargetProcessorDpc(&Dpc, (CCHAR)Cpu);
            KeSetImportanceDpc(&Dpc, HighImportance);
            if (ConAfinidad) KeSetSystemAffinityThread(1);
            KeInsertQueueDpc(&Dpc, NULL, NULL);

            /* The second time, once it is out of the queue and running */
            if (i) KeStallExecutionProcessor(1000);
            KeFlushQueuedDpcs();
            MIRA(Datos.Acabado == 1, "KeFlushQueuedDpcs vuelve con la DPC de la CPU %lu a medias\n", Cpu);
            KeWaitForSingleObject(&Datos.Hecho, Executive, KernelMode, FALSE, NULL);
            KeStallExecutionProcessor(50);
            if (ConAfinidad)
            {
                MIRA(KeGetCurrentProcessorNumber() == 0, "KeFlushQueuedDpcs cambia la afinidad\n");
                KeRevertToUserAffinityThread();
            }
        }
    }
}

static volatile LONG EnCada;
static volatile LONG Mascara;

static VOID NTAPI General(PKDPC Dpc, PVOID Contexto, PVOID Uno, PVOID Dos)
{
    InterlockedIncrement(&EnCada);
    InterlockedOr(&Mascara, 1 << KeGetCurrentProcessorNumber());
    KeSignalCallDpcSynchronize(Dos);
    KeSignalCallDpcDone(Uno);
}

static ULONG_PTR NTAPI Ipi(ULONG_PTR Contexto)
{
    InterlockedIncrement(&EnCada);
    return Contexto;
}

static VOID Quitar(VOID)
{
    DATOS Datos;
    KIRQL Irql;
    KDPC Dpc;
    BOOLEAN Metida, Otra, Quitada, Nada;

    RtlZeroMemory(&Datos, sizeof(Datos));
    KeInitializeEvent(&Datos.Hecho, NotificationEvent, FALSE);
    KeInitializeDpc(&Dpc, Rutina, &Datos);
    KeRaiseIrql(DISPATCH_LEVEL, &Irql);
    Metida = KeInsertQueueDpc(&Dpc, NULL, NULL);
    Otra = KeInsertQueueDpc(&Dpc, NULL, NULL);
    Quitada = KeRemoveQueueDpc(&Dpc);
    Nada = KeRemoveQueueDpc(&Dpc);
    KeLowerIrql(Irql);
    KeFlushQueuedDpcs();
    MIRA(Metida && !Otra && Quitada && !Nada && !Datos.Acabado, "meter y quitar: %u %u %u %u %ld\n",
         Metida, Otra, Quitada, Nada, Datos.Acabado);
}

static VOID Escribe(VOID)
{
    UNICODE_STRING Nombre = RTL_CONSTANT_STRING(L"\\??\\C:\\dpc.txt");
    OBJECT_ATTRIBUTES Atributos;
    IO_STATUS_BLOCK Estado;
    HANDLE Fichero;

    InitializeObjectAttributes(&Atributos, &Nombre, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateFile(&Fichero, GENERIC_WRITE | SYNCHRONIZE, &Atributos, &Estado, NULL,
                                FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF,
                                FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0)))
    {
        ZwWriteFile(Fichero, NULL, NULL, NULL, &Estado, Texto, (ULONG)strlen(Texto), NULL, NULL);
        ZwClose(Fichero);
    }
}

static VOID NTAPI Descarga(PDRIVER_OBJECT Driver)
{
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING Registro)
{
    Driver->DriverUnload = Descarga;
    Di("%u CPU\n", (ULONG)KeNumberProcessors);
    Quitar();
    Remotas(HighImportance, "alta");
    Remotas(MediumHighImportance, "media alta");
    Remotas(MediumImportance, "media");
    Vaciar(FALSE);
    Vaciar(TRUE);

    KeGenericCallDpc(General, NULL);
    MIRA(EnCada == KeNumberProcessors && Mascara == (1 << KeNumberProcessors) - 1,
         "KeGenericCallDpc: %ld veces, mascara %lx\n", EnCada, Mascara);
    EnCada = 0;
    KeIpiGenericCall(Ipi, 0);
    MIRA(EnCada == KeNumberProcessors, "KeIpiGenericCall: %ld veces\n", EnCada);

    Di("%lu pruebas, %lu fallos\n", Pruebas, Fallos);
    Escribe();
    return STATUS_SUCCESS;
}
