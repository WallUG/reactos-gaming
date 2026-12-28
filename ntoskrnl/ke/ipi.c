/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/ke/ipi.c
 * PURPOSE:         Inter-Processor Packet Interface
 * PROGRAMMERS:     Alex Ionescu (alex.ionescu@reactos.org)
 */

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* GLOBALS *******************************************************************/

extern KSPIN_LOCK KiReverseStallIpiLock;

/* PRIVATE FUNCTIONS *********************************************************/

#ifndef _M_AMD64

typedef struct _KIPI_GENERIC_CALL_CONTEXT
{
    PKIPI_BROADCAST_WORKER Function;
    ULONG_PTR Argument;
} KIPI_GENERIC_CALL_CONTEXT, *PKIPI_GENERIC_CALL_CONTEXT;

VOID
NTAPI
KiIpiGenericCallTarget(IN PKIPI_CONTEXT PacketContext,
                       IN PVOID BroadcastFunction,
                       IN PVOID Argument,
                       IN PVOID Count)
{
    PKIPI_GENERIC_CALL_CONTEXT Context = (PKIPI_GENERIC_CALL_CONTEXT)PacketContext;

    UNREFERENCED_PARAMETER(BroadcastFunction);
    UNREFERENCED_PARAMETER(Argument);
    UNREFERENCED_PARAMETER(Count);

    Context->Function(Context->Argument);
}

VOID
FASTCALL
KiIpiSend(IN KAFFINITY TargetProcessors,
          IN ULONG IpiRequest)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    PKPRCB TargetPrcb;
    KAFFINITY TargetMask = 0;
    KAFFINITY Current;
    LONG i;

    for (i = 0, Current = 1; i < 32; i++, Current <<= 1)
    {
        if (!(TargetProcessors & Current)) continue;
        if (Current == Prcb->SetMember) continue;

        TargetPrcb = (i < KeNumberProcessors) ? KiProcessorBlock[i] : NULL;
        if (TargetPrcb == NULL) continue;

        InterlockedBitTestAndSet((PLONG)&TargetPrcb->IpiFrozen, IpiRequest);
        TargetMask |= Current;
    }

    if (TargetMask != 0)
    {
        HalRequestIpi(TargetMask);
    }
}

VOID
NTAPI
KiIpiSendPacket(IN KAFFINITY TargetProcessors,
                IN PKIPI_WORKER WorkerFunction,
                IN PKIPI_BROADCAST_WORKER BroadcastFunction,
                IN ULONG_PTR Context,
                IN PULONG Count)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    PKPRCB TargetPrcb;
    KAFFINITY TargetMask = 0;
    KAFFINITY Current;
    LONG i;
    ULONG TargetCount = 0;

    UNREFERENCED_PARAMETER(BroadcastFunction);
    UNREFERENCED_PARAMETER(Count);

    for (i = 0, Current = 1; i < 32; i++, Current <<= 1)
    {
        if (!(TargetProcessors & Current)) continue;
        if (Current == Prcb->SetMember) continue;

        TargetPrcb = (i < KeNumberProcessors) ? KiProcessorBlock[i] : NULL;
        if (TargetPrcb == NULL) continue;

        TargetMask |= Current;
        TargetCount++;
    }

    if (TargetCount == 0) return;

    Prcb->TargetSet = TargetMask;
    Prcb->WorkerRoutine = WorkerFunction;
    Prcb->CurrentPacket[0] = (PVOID)Context;
    Prcb->CurrentPacket[1] = (PVOID)(ULONG_PTR)TargetCount;
    Prcb->CurrentPacket[2] = (PVOID)0;
    KeMemoryBarrier();

    for (i = 0, Current = 1; i < 32; i++, Current <<= 1)
    {
        if (!(TargetMask & Current)) continue;

        TargetPrcb = KiProcessorBlock[i];

        {
            ULONG Spin = 0;
            while (InterlockedCompareExchangeUL((PULONG)&TargetPrcb->SignalDone,
                                                (ULONG)Prcb,
                                                0) != 0)
            {
#if defined(_M_IX86) && defined(CONFIG_SMP)
                KiPollFreezeExecution();
#endif
                YieldProcessor();
                if (++Spin > 10000000UL)
                {
                    DbgPrint("KiIpiSendPacket: SignalDone of cpu %lu stuck %p, still waiting\n",
                             (ULONG)i, (PVOID)TargetPrcb->SignalDone);
                    Spin = 0;
                }
            }
        }

        InterlockedBitTestAndSet((PLONG)&TargetPrcb->IpiFrozen, IPI_SYNCH_REQUEST);
    }

    HalRequestIpi(TargetMask);
}

VOID
FASTCALL
KiIpiSignalPacketDone(IN PKIPI_CONTEXT PacketContext)
{
    UNREFERENCED_PARAMETER(PacketContext);
    KeMemoryBarrierWithoutFence();
}

VOID
FASTCALL
KiIpiSignalPacketDoneAndStall(IN PKIPI_CONTEXT PacketContext,
                              IN volatile PULONG ReverseStall)
{
    KiIpiSignalPacketDone(PacketContext);

    while (*ReverseStall != 0)
    {
        YieldProcessor();
        KeMemoryBarrierWithoutFence();
    }
}

#if 0
VOID
NTAPI
KiIpiSendRequest(IN KAFFINITY TargetSet,
                 IN ULONG IpiRequest)
{
#ifdef CONFIG_SMP
    LONG i;
    PKPRCB Prcb;
    KAFFINITY Current;

    for (i = 0, Current = 1; i < KeNumberProcessors; i++, Current <<= 1)
    {
        if (TargetSet & Current)
        {
            /* Get the PRCB for this CPU */
            Prcb = KiProcessorBlock[i];

            InterlockedBitTestAndSet((PLONG)&Prcb->IpiFrozen, IpiRequest);
            HalRequestIpi(i);
        }
    }
#endif
}

VOID
NTAPI
KiIpiSendPacket(IN KAFFINITY TargetSet,
                IN PKIPI_BROADCAST_WORKER WorkerRoutine,
                IN ULONG_PTR Argument,
                IN ULONG Count,
                IN BOOLEAN Synchronize)
{
#ifdef CONFIG_SMP
    KAFFINITY Processor;
    LONG i;
    PKPRCB Prcb, CurrentPrcb;
    KIRQL oldIrql;

    ASSERT(KeGetCurrentIrql() == SYNCH_LEVEL);

    CurrentPrcb = KeGetCurrentPrcb();
    (void)InterlockedExchangeUL(&CurrentPrcb->TargetSet, TargetSet);
    (void)InterlockedExchangeUL(&CurrentPrcb->WorkerRoutine, (ULONG_PTR)WorkerRoutine);
    (void)InterlockedExchangePointer(&CurrentPrcb->CurrentPacket[0], Argument);
    (void)InterlockedExchangeUL(&CurrentPrcb->CurrentPacket[1], Count);
    (void)InterlockedExchangeUL(&CurrentPrcb->CurrentPacket[2], Synchronize ? 1 : 0);

    for (i = 0, Processor = 1; i < KeNumberProcessors; i++, Processor <<= 1)
    {
        if (TargetSet & Processor)
        {
            Prcb = KiProcessorBlock[i];
            while (0 != InterlockedCompareExchangeUL(&Prcb->SignalDone, (LONG)CurrentPrcb, 0));
            InterlockedBitTestAndSet((PLONG)&Prcb->IpiFrozen, IPI_SYNCH_REQUEST);
            if (Processor != CurrentPrcb->SetMember)
            {
                HalRequestIpi(i);
            }
        }
    }
    if (TargetSet & CurrentPrcb->SetMember)
    {
        KeRaiseIrql(IPI_LEVEL, &oldIrql);
        KiIpiServiceRoutine(NULL, NULL);
        KeLowerIrql(oldIrql);
    }
#endif
}
#endif

/* PUBLIC FUNCTIONS **********************************************************/

/*
 * @implemented
 */
BOOLEAN
NTAPI
KiIpiServiceRoutine(IN PKTRAP_FRAME TrapFrame,
                    IN PKEXCEPTION_FRAME ExceptionFrame)
{
#ifdef CONFIG_SMP
    PKPRCB Prcb;
    ASSERT(KeGetCurrentIrql() == IPI_LEVEL);

    Prcb = KeGetCurrentPrcb();

#if defined(_M_IX86)
    if (InterlockedBitTestAndReset((PLONG)&Prcb->IpiFrozen, IPI_FREEZE))
    {
        KiFreezeTargetExecution(TrapFrame, ExceptionFrame);
    }
#endif

    if (InterlockedBitTestAndReset((PLONG)&Prcb->IpiFrozen, IPI_APC))
    {
        HalRequestSoftwareInterrupt(APC_LEVEL);
    }

    if (InterlockedBitTestAndReset((PLONG)&Prcb->IpiFrozen, IPI_DPC))
    {
        /* Who queued a DPC has set DpcInterruptRequested. Setting it here could be
           after the queue is empty again, and the next DPC would not interrupt. */
        HalRequestSoftwareInterrupt(DISPATCH_LEVEL);
    }

    if (InterlockedBitTestAndReset((PLONG)&Prcb->IpiFrozen, IPI_SYNCH_REQUEST))
    {
#if defined(_M_ARM) || defined(_M_AMD64)
        DbgBreakPoint();
#else
        PKPRCB SignalDone = (PKPRCB)Prcb->SignalDone;
        if (SignalDone != NULL)
        {
            BOOLEAN Sync = (InterlockedCompareExchangeUL(&SignalDone->CurrentPacket[2], 0, 0) != 0);
            (void)InterlockedDecrementUL(&SignalDone->CurrentPacket[1]);
            if (Sync)
            {
                while (0 != InterlockedCompareExchangeUL(&SignalDone->CurrentPacket[1], 0, 0))
                {
#if defined(_M_IX86)
                    KiPollFreezeExecution();
#endif
                    YieldProcessor();
                }
            }
            SignalDone->WorkerRoutine(SignalDone->CurrentPacket[0],
                                      NULL,
                                      NULL,
                                      NULL);
            (void)InterlockedExchangePointer((PVOID*)&Prcb->SignalDone, NULL);
            InterlockedBitTestAndReset((PLONG)&SignalDone->TargetSet, KeGetCurrentProcessorNumber());
            if (Sync)
            {
                while (0 != InterlockedCompareExchangeUL(&SignalDone->TargetSet, 0, 0))
                {
#if defined(_M_IX86)
                    KiPollFreezeExecution();
#endif
                    YieldProcessor();
                }
            }
        }
#endif // _M_ARM
    }
#endif
   return TRUE;
}

/*
 * @implemented
 */
ULONG_PTR
NTAPI
KeIpiGenericCall(IN PKIPI_BROADCAST_WORKER Function,
                 IN ULONG_PTR Argument)
{
    ULONG_PTR Status;
    KIRQL OldIrql, OldIrql2;
#ifdef CONFIG_SMP
    KIPI_GENERIC_CALL_CONTEXT CallContext;
    KAFFINITY Affinity;
    ULONG Count;
    PKPRCB Prcb = KeGetCurrentPrcb();
#endif

    /* Raise to DPC level if required */
    OldIrql = KeGetCurrentIrql();
    if (OldIrql < DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);

#ifdef CONFIG_SMP
    /* Get current processor count and affinity */
    Count = KeNumberProcessors;
    Affinity = KeActiveProcessors;

    /* Exclude ourselves */
    Affinity &= ~Prcb->SetMember;
#endif

    /* Acquire the IPI lock */
    KeAcquireSpinLockAtDpcLevel(&KiReverseStallIpiLock);

#ifdef CONFIG_SMP
    /* Make sure this is MP */
    if (Affinity)
    {
        CallContext.Function = Function;
        CallContext.Argument = Argument;

        /* Send an IPI */
        KiIpiSendPacket(Affinity,
                        KiIpiGenericCallTarget,
                        Function,
                        (ULONG_PTR)&CallContext,
                        &Count);

        {
            ULONG Spin = 0;
            while (Prcb->CurrentPacket[1] != NULL)
            {
                YieldProcessor();
                KeMemoryBarrierWithoutFence();
                if (++Spin > 10000000UL)
                {
                    DbgPrint("KeIpiGenericCall: target arrival %lu stuck, continuing degraded\n",
                             (ULONG)(ULONG_PTR)Prcb->CurrentPacket[1]);
                    Prcb->CurrentPacket[1] = NULL;
                    break;
                }
            }
        }
    }
#endif

    /* Raise to IPI level */
    KeRaiseIrql(IPI_LEVEL, &OldIrql2);

    /* Call the function */
    Status = Function(Argument);

#ifdef CONFIG_SMP
    /* If this is MP, wait for the other processors to finish */
    if (Affinity)
    {
        /* Sanity check */
        ASSERT(Prcb == KeGetCurrentPrcb());

        {
            ULONG Spin = 0;
            while (Prcb->TargetSet != 0)
            {
#if defined(_M_IX86) && defined(CONFIG_SMP)
                KiPollFreezeExecution();
#endif
                YieldProcessor();
                KeMemoryBarrierWithoutFence();
                if (++Spin > 10000000UL)
                {
                    DbgPrint("KeIpiGenericCall: target(s) %lx never acked, continuing degraded\n",
                             (ULONG)Prcb->TargetSet);
                    Prcb->TargetSet = 0;
                    break;
                }
            }
        }
    }
#endif

    /* Release the lock */
    KeReleaseSpinLockFromDpcLevel(&KiReverseStallIpiLock);

    /* Lower IRQL back */
    KeLowerIrql(OldIrql);
    return Status;
}

#endif // !_M_AMD64
