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

#define HBD_VERBOSE 0

#if HBD_VERBOSE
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
        for (i = 0; i < IOP_WI_STAT_SLOTS; i++)
        {
            if (IopWorkItemStat[i].Routine && IopWorkItemStat[i].Count > 50)
                DPRINT1("HBD-IOWI: rutina=%p encolada=%ld veces\n",
                        IopWorkItemStat[i].Routine, IopWorkItemStat[i].Count);
        }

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
            PKWAIT_BLOCK Wb = *(PKWAIT_BLOCK volatile *)&T->WaitBlockList;
            PVOID WaitObj = (Wb && MmIsAddressValid(Wb)) ? Wb->Object : NULL;

            if (T->State == Waiting && WaitObj == (PVOID)&ExWorkerQueue[0].WorkerQueue)
                continue;
            if (T->State == Waiting && WaitObj == (PVOID)&ExWorkerQueue[1].WorkerQueue)
                continue;
            if (T->State == Waiting && WaitObj == (PVOID)&ExWorkerQueue[2].WorkerQueue)
                continue;
            if (T->State == Waiting && T->WaitReason == WrQueue)
                continue;

            DPRINT1("HBD-SYS: thr=%p state=%u wait=%u obj=%p start=%p kt=%lu ut=%lu\n",
                    T, (ULONG)T->State, (ULONG)T->WaitReason,
                    WaitObj,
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

/*
 * Muestreador de hilos que consumen CPU: cada 4 s recorre todos los hilos de
 * todos los procesos, calcula cuanto tiempo de kernel y de usuario han gastado
 * desde la muestra anterior y escribe los 8 mayores. Dice que hilo satura una
 * CPU y si lo hace en modo kernel o usuario. Corre en un hilo de sistema para
 * poder recorrer las listas de procesos de forma segura.
 */
#define HBD_MAX_TRACK 1024

typedef struct _HBD_TRACK
{
    PVOID Thread;
    ULONG Kernel;
    ULONG User;
} HBD_TRACK;

static HBD_TRACK HbdTrack[HBD_MAX_TRACK];
static ULONG HbdTrackCount;

static
VOID
NTAPI
HbdSamplerThread(
    _In_ PVOID Context)
{
    LARGE_INTEGER Delay;

    UNREFERENCED_PARAMETER(Context);
    Delay.QuadPart = -40000000LL;

    for (;;)
    {
        PEPROCESS Process;
        struct
        {
            ULONG Delta, Dk, Du;
            PETHREAD Thread;
            CHAR Name[16];
            HANDLE Pid, Tid;
            ULONG State, Wait;
            PVOID Start, Start32;
            ULONG Syscall;
            ULONG UserEip;
        } Top[8];
        ULONG TopCount = 0, i, NewCount = 0;
        static HBD_TRACK NewTrack[HBD_MAX_TRACK];

        KeDelayExecutionThread(KernelMode, FALSE, &Delay);
        RtlZeroMemory(Top, sizeof(Top));

        for (Process = PsGetNextProcess(NULL); Process; Process = PsGetNextProcess(Process))
        {
            PETHREAD Thread;

            for (Thread = PsGetNextProcessThread(Process, NULL);
                 Thread;
                 Thread = PsGetNextProcessThread(Process, Thread))
            {
                ULONG Kernel = Thread->Tcb.KernelTime, User = Thread->Tcb.UserTime;
                ULONG PrevK = Kernel, PrevU = User, Dk, Du, Delta, Pos;

                for (i = 0; i < HbdTrackCount; i++)
                {
                    if (HbdTrack[i].Thread == Thread)
                    {
                        PrevK = HbdTrack[i].Kernel;
                        PrevU = HbdTrack[i].User;
                        break;
                    }
                }
                if (NewCount < HBD_MAX_TRACK)
                {
                    NewTrack[NewCount].Thread = Thread;
                    NewTrack[NewCount].Kernel = Kernel;
                    NewTrack[NewCount].User = User;
                    NewCount++;
                }

                Dk = Kernel - PrevK;
                Du = User - PrevU;
                Delta = Dk + Du;
                if (!Delta) continue;

                /* Insertar en el top ordenado */
                for (Pos = 0; Pos < TopCount && Top[Pos].Delta >= Delta; Pos++) NOTHING;
                if (Pos >= 8) continue;
                if (TopCount < 8) TopCount++;
                for (i = TopCount - 1; i > Pos; i--) Top[i] = Top[i - 1];
                Top[Pos].Delta = Delta;
                Top[Pos].Dk = Dk;
                Top[Pos].Du = Du;
                Top[Pos].Thread = Thread;
                RtlCopyMemory(Top[Pos].Name, Process->ImageFileName, 15);
                Top[Pos].Name[15] = 0;
                Top[Pos].Pid = Thread->Cid.UniqueProcess;
                Top[Pos].Tid = Thread->Cid.UniqueThread;
                Top[Pos].State = (ULONG)Thread->Tcb.State;
                Top[Pos].Wait = (ULONG)Thread->Tcb.WaitReason;
                Top[Pos].Start = Thread->StartAddress;
                Top[Pos].Start32 = Thread->Win32StartAddress;
                Top[Pos].Syscall = 0;
                Top[Pos].UserEip = 0;

                /*
                 * TrapFrame vive en el kernel stack del hilo. Si el hilo ya
                 * termino (PspReapRoutine libera el stack pero deja TrapFrame
                 * colgando) o su stack esta fuera de memoria, desreferenciarlo
                 * provoca bugcheck 0x50. Proteger con RundownProtect + rango
                 * de stack + MmIsAddressValid.
                 */
                if (ExAcquireRundownProtection(&Thread->RundownProtect))
                {
                    if (Thread->Tcb.State != Terminated &&
                        Thread->Tcb.KernelStackResident)
                    {
                        PKTRAP_FRAME TrapFrame = *(PKTRAP_FRAME volatile *)&Thread->Tcb.TrapFrame;
                        PVOID StackLimit = *(PVOID volatile *)&Thread->Tcb.StackLimit;
                        PVOID InitialStack = *(PVOID volatile *)&Thread->Tcb.InitialStack;

                        if (TrapFrame && InitialStack &&
                            (ULONG_PTR)TrapFrame >= (ULONG_PTR)StackLimit &&
                            (ULONG_PTR)TrapFrame + sizeof(KTRAP_FRAME) <= (ULONG_PTR)InitialStack &&
                            MmIsAddressValid(TrapFrame) &&
                            MmIsAddressValid((PUCHAR)TrapFrame + sizeof(KTRAP_FRAME) - 1))
                        {
                            Top[Pos].Syscall = TrapFrame->Eax;
                            if (TrapFrame->SegCs & 3)
                                Top[Pos].UserEip = TrapFrame->Eip;
                        }
                    }

                    ExReleaseRundownProtection(&Thread->RundownProtect);
                }
            }
        }

        RtlCopyMemory(HbdTrack, NewTrack, NewCount * sizeof(HBD_TRACK));
        HbdTrackCount = NewCount;

        for (i = 0; i < TopCount; i++)
        {
            DPRINT1("HBD-TOP%lu: %s pid=%p tid=%p kernel=%lu usuario=%lu estado=%lu espera=%lu inicio=%p inicio32=%p syscall=%lx eip=%lx\n",
                    i, Top[i].Name, Top[i].Pid, Top[i].Tid, Top[i].Dk, Top[i].Du,
                    Top[i].State, Top[i].Wait, Top[i].Start, Top[i].Start32,
                    Top[i].Syscall, Top[i].UserEip);
        }
    }
}
#endif /* HBD_VERBOSE */

VOID
NTAPI
HbdInit(VOID)
{
#if HBD_VERBOSE
    LARGE_INTEGER DueTime;

    KeInitializeTimer(&HbdTimer);
    KeInitializeDpc(&HbdDpc, HbdDpcRoutine, NULL);

    /* First fire in 2 seconds, then periodic every 2 seconds */
    DueTime.QuadPart = -20000000LL;
    KeSetTimerEx(&HbdTimer, DueTime, 2000, &HbdDpc);

    {
        HANDLE ThreadHandle;

        if (NT_SUCCESS(PsCreateSystemThread(&ThreadHandle, THREAD_ALL_ACCESS, NULL,
                                            NULL, NULL, HbdSamplerThread, NULL)))
            ZwClose(ThreadHandle);
    }

    DPRINT1("HEARTBEAT: watchdog started (2s period)\n");
#endif
    /* Build marker: every gaming-fix kernel prints its build date here, so
     * serial logs always prove which binaries are actually running. */
    DPRINT1("GAMING-BUILD " __DATE__ " " __TIME__ "\n");
}
