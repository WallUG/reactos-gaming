/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     TEMP-DEBUG (remove after hang debug): periodic heartbeat DPC.
 *
 * A DPC fires every 2 seconds and logs the current thread and IRQL to the
 * debug log. When the system hangs, this tells us whether the kernel is
 * still alive (heartbeats continue => display/GPU stuck) or fully wedged
 * (heartbeats stop => note the last lines before the stop).
 */

#include <ntoskrnl.h>

#define NDEBUG
#include <debug.h>

static KTIMER HbdTimer;
static KDPC HbdDpc;
static ULONG HbdTick = 0;

/*
 * Diagnostico de carga (cada tick): quien estaba corriendo en esta CPU, los
 * contadores de tiempo de cada CPU (kernel/usuario/DPC/interrupcion, en ticks;
 * la diferencia entre dos lineas dice donde se va el 100%) y, cada 5 ticks,
 * el estado de las colas de trabajo y en que espera cada hilo del sistema que
 * ejecuta trabajo (para ver quien bloquea a quien cuando CurrentCount se queda
 * fijo).
 */
extern EX_WORK_QUEUE ExWorkerQueue[MaximumWorkQueue];

static
VOID
HbdDumpLoad(VOID)
{
    ULONG i;
    PKTHREAD Cur = KeGetCurrentThread();
    PEPROCESS CurProc = (PEPROCESS)Cur->ApcState.Process;

    DPRINT1("HBD-CPU: interrumpido=%p proc=%.15s pid=%p tid=%p kt=%lu ut=%lu\n",
            Cur,
            CurProc ? (PCHAR)CurProc->ImageFileName : "?",
            PsGetThreadProcessId(CONTAINING_RECORD(Cur, ETHREAD, Tcb)),
            PsGetThreadId(CONTAINING_RECORD(Cur, ETHREAD, Tcb)),
            Cur->KernelTime, Cur->UserTime);

    for (i = 0; i < (ULONG)KeNumberProcessors; i++)
    {
        PKPRCB Prcb = KiProcessorBlock[i];
        PKTHREAD T;

        if (!Prcb) continue;
        T = Prcb->CurrentThread;
        DPRINT1("HBD-CPU%lu: k=%lu u=%lu dpc=%lu int=%lu irql-cur=%p idle=%p\n",
                i, Prcb->KernelTime, Prcb->UserTime, Prcb->DpcTime,
                Prcb->InterruptTime, T, Prcb->IdleThread);
    }

    if ((HbdTick % 5) == 0)
    {
        PLIST_ENTRY Entry;
        ULONG n = 0;

        for (i = 0; i < MaximumWorkQueue; i++)
        {
            PEX_WORK_QUEUE Q = &ExWorkerQueue[i];
            DPRINT1("HBD-WQ%lu: current=%lu max=%lu dynamic=%ld entries=%s\n",
                    i, Q->WorkerQueue.CurrentCount, Q->WorkerQueue.MaximumCount,
                    Q->DynamicThreadCount,
                    IsListEmpty(&Q->WorkerQueue.EntryListHead) ? "vacia" : "PENDIENTES");
        }

        /* Hilos del proceso System que no estan en espera de cola de trabajo */
        for (Entry = PsInitialSystemProcess->Pcb.ThreadListHead.Flink;
             Entry != &PsInitialSystemProcess->Pcb.ThreadListHead && n < 200;
             Entry = Entry->Flink, n++)
        {
            PKTHREAD T = CONTAINING_RECORD(Entry, KTHREAD, ThreadListEntry);

            if (T->State == Waiting && T->WaitBlockList &&
                T->WaitBlockList->Object == (PVOID)&ExWorkerQueue[0].WorkerQueue)
                continue;
            if (T->State == Waiting && T->WaitBlockList &&
                T->WaitBlockList->Object == (PVOID)&ExWorkerQueue[1].WorkerQueue)
                continue;
            if (T->State == Waiting && T->WaitBlockList &&
                T->WaitBlockList->Object == (PVOID)&ExWorkerQueue[2].WorkerQueue)
                continue;
            if (T->State == Waiting && T->WaitReason == WrQueue)
                continue;

            DPRINT1("HBD-SYS: thr=%p state=%u wait=%u obj=%p start=%p kt=%lu ut=%lu\n",
                    T, (ULONG)T->State, (ULONG)T->WaitReason,
                    T->WaitBlockList ? T->WaitBlockList->Object : NULL,
                    ((PETHREAD)CONTAINING_RECORD(T, ETHREAD, Tcb))->StartAddress,
                    T->KernelTime, T->UserTime);
        }
    }
}

static
VOID
NTAPI
HbdDpcRoutine(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID Context,
    _In_opt_ PVOID Arg1,
    _In_opt_ PVOID Arg2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Arg1);
    UNREFERENCED_PARAMETER(Arg2);

    HbdTick++;
    DPRINT1("HEARTBEAT: tick=%lu Thread=%p Irql=%lu\n",
            HbdTick,
            KeGetCurrentThread(),
            (ULONG)KeGetCurrentIrql());

    HbdDumpLoad();
}

VOID
NTAPI
HbdInit(VOID)
{
    LARGE_INTEGER DueTime;

    KeInitializeTimer(&HbdTimer);
    KeInitializeDpc(&HbdDpc, HbdDpcRoutine, NULL);

    /* First fire in 2 seconds, then periodic every 2 seconds */
    DueTime.QuadPart = -20000000LL;
    KeSetTimerEx(&HbdTimer, DueTime, 2000, &HbdDpc);

    DPRINT1("HEARTBEAT: watchdog started (2s period)\n");
    /* Build marker: every gaming-fix kernel prints its build date here, so
     * serial logs always prove which binaries are actually running. */
    DPRINT1("GAMING-BUILD " __DATE__ " " __TIME__ "\n");
}
