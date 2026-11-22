/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Processor freeze support for i386
 * COPYRIGHT:
 */

/* INCLUDES *******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#ifdef CONFIG_SMP

#define KI_FREEZE_RUNNING        0
#define KI_FREEZE_TARGET_FREEZE  1
#define KI_FREEZE_FROZEN         2
#define KI_FREEZE_THAW           3
#define KI_FREEZE_OWNER          4

#define KI_FREEZE_WAIT_LIMIT     20000000UL

static volatile LONG KiFreezeState[MAXIMUM_PROCESSORS];
static PKPRCB volatile KiFreezeOwner = NULL;
static ULONG KiFreezeRecursion = 0;
static KAFFINITY KiFreezeTargetMask = 0;

BOOLEAN
NTAPI
KiIsFreezeRecursive(
    VOID)
{
    return (KiFreezeRecursion > 0);
}

VOID
NTAPI
KiFreezeTargetExecution(
    _In_opt_ PKTRAP_FRAME TrapFrame,
    _In_opt_ PKEXCEPTION_FRAME ExceptionFrame)
{
    ULONG Cpu = KeGetCurrentProcessorNumber();

    if (InterlockedCompareExchange(&KiFreezeState[Cpu],
                                   KI_FREEZE_FROZEN,
                                   KI_FREEZE_TARGET_FREEZE) != KI_FREEZE_TARGET_FREEZE)
    {
        return;
    }

    if (TrapFrame != NULL)
    {
        KiSaveProcessorState(TrapFrame, ExceptionFrame);
    }

    while (KiFreezeState[Cpu] != KI_FREEZE_THAW)
    {
        YieldProcessor();
        KeMemoryBarrier();
    }

    InterlockedExchange(&KiFreezeState[Cpu], KI_FREEZE_RUNNING);
}

VOID
NTAPI
KiPollFreezeExecution(
    VOID)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    ULONG Cpu = Prcb->Number;

    if (InterlockedBitTestAndReset((PLONG)&Prcb->IpiFrozen, IPI_FREEZE) ||
        (KiFreezeState[Cpu] == KI_FREEZE_TARGET_FREEZE))
    {
        KiFreezeTargetExecution(NULL, NULL);
    }
}

VOID
NTAPI
KxFreezeExecution(
    VOID)
{
    PKPRCB CurrentPrcb = KeGetCurrentPrcb();
    ULONG Cpu = CurrentPrcb->Number;
    KAFFINITY TargetMask;
    ULONG i;

    if (KiFreezeOwner == CurrentPrcb)
    {
        KiFreezeRecursion++;
        return;
    }

    while (InterlockedCompareExchangePointer((PVOID *)&KiFreezeOwner,
                                             CurrentPrcb,
                                             NULL) != NULL)
    {
        KiPollFreezeExecution();
        YieldProcessor();
        KeMemoryBarrier();
    }

    KiFreezeFlag = 4;
    InterlockedExchange(&KiFreezeState[Cpu], KI_FREEZE_OWNER);

    TargetMask = KeActiveProcessors & ~CurrentPrcb->SetMember;
    KiFreezeTargetMask = TargetMask;
    if (TargetMask == 0)
    {
        return;
    }

    for (i = 0; i < (ULONG)KeNumberProcessors; i++)
    {
        if (!(TargetMask & AFFINITY_MASK(i)))
            continue;
        if (KiProcessorBlock[i] == NULL)
            continue;

        while (KiFreezeState[i] != KI_FREEZE_RUNNING)
        {
            YieldProcessor();
            KeMemoryBarrier();
        }
        InterlockedExchange(&KiFreezeState[i], KI_FREEZE_TARGET_FREEZE);
    }

    KiIpiSend(TargetMask, IPI_FREEZE);

    for (i = 0; i < (ULONG)KeNumberProcessors; i++)
    {
        ULONG Spin = 0;

        if (!(TargetMask & AFFINITY_MASK(i)))
            continue;
        if (KiProcessorBlock[i] == NULL)
            continue;

        while (KiFreezeState[i] != KI_FREEZE_FROZEN)
        {
            YieldProcessor();
            KeMemoryBarrier();
            if (++Spin >= KI_FREEZE_WAIT_LIMIT)
            {
                KiFreezeFlag |= 2;
                break;
            }
        }
    }
}

VOID
NTAPI
KxThawExecution(
    VOID)
{
    PKPRCB CurrentPrcb = KeGetCurrentPrcb();
    ULONG Cpu = CurrentPrcb->Number;
    KAFFINITY TargetMask;
    KAFFINITY ThawedMask = 0;
    ULONG i;

    if (KiFreezeOwner != CurrentPrcb)
    {
        return;
    }

    if (KiFreezeRecursion > 0)
    {
        KiFreezeRecursion--;
        return;
    }

    TargetMask = KiFreezeTargetMask;
    KiFreezeTargetMask = 0;

    if (TargetMask != 0)
    {
        for (i = 0; i < (ULONG)KeNumberProcessors; i++)
        {
            LONG Prev;

            if (!(TargetMask & AFFINITY_MASK(i)))
                continue;
            if (KiProcessorBlock[i] == NULL)
                continue;

            Prev = InterlockedCompareExchange(&KiFreezeState[i],
                                              KI_FREEZE_RUNNING,
                                              KI_FREEZE_TARGET_FREEZE);
            if (Prev == KI_FREEZE_FROZEN)
            {
                InterlockedExchange(&KiFreezeState[i], KI_FREEZE_THAW);
                ThawedMask |= AFFINITY_MASK(i);
            }
            else if (Prev != KI_FREEZE_TARGET_FREEZE &&
                     Prev != KI_FREEZE_RUNNING)
            {
                InterlockedExchange(&KiFreezeState[i], KI_FREEZE_THAW);
                ThawedMask |= AFFINITY_MASK(i);
            }
        }

        for (i = 0; i < (ULONG)KeNumberProcessors; i++)
        {
            if (!(ThawedMask & AFFINITY_MASK(i)))
                continue;

            while (KiFreezeState[i] != KI_FREEZE_RUNNING)
            {
                YieldProcessor();
                KeMemoryBarrier();
            }
        }
    }

    InterlockedExchange(&KiFreezeState[Cpu], KI_FREEZE_RUNNING);
    InterlockedExchangePointer((PVOID *)&KiFreezeOwner, NULL);
}

#else /* !CONFIG_SMP */

VOID
NTAPI
KxFreezeExecution(
    VOID)
{
}

VOID
NTAPI
KxThawExecution(
    VOID)
{
}

#endif /* CONFIG_SMP */

KCONTINUE_STATUS
NTAPI
KxSwitchKdProcessor(
    _In_ ULONG ProcessorIndex)
{
    UNREFERENCED_PARAMETER(ProcessorIndex);
    return ContinueError;
}
