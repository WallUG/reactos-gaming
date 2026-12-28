/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Processor freeze support for x64
 * COPYRIGHT:   Copyright 2023-2024 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

/*

 IpiFrozen state graph (based on Windows behavior):

    +-----------------+     Freeze request      +-----------------+
    | RUNNING         |------------------------>| TARGET_FREEZE   |
    +-----------------+<---------               +-----------------+
            |^                  | Resume                |
     Freeze || Thaw        +-----------+ Thaw request   | Freeze IPI
            v|             | THAW      |<-----------\   v
    +-----------------+    +-----------+        +-----------------+
    | OWNER + ACTIVE  |         ^               | FROZEN          |
    +-----------------+         |               +-----------------+
            ^                   |                       ^
            | Kd proc switch    |                       | Kd proc switch
            v                   |                       v
    +-----------------+         |               +-----------------+
    | OWNER           |---------+               | FROZEN + ACTIVE |
    +-----------------+ Thaw request            +-----------------+

 */

/* INCLUDES *******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* GLOBALS ********************************************************************/

/* Saving its state: neither running nor yet to be looked at by the owner */
#define IPI_FROZEN_STATE_SAVING 1

/* How many times to look at a processor before asking with an NMI (it runs with
   the IPIs masked), and before going on without it */
#define KI_FREEZE_NMI_SPINS     0x00200000
#define KI_FREEZE_MAX_SPINS     0x04000000

PKPRCB KiFreezeOwner;
static ULONG KiFreezeRecursion;
static KAFFINITY KiFreezeTargets;

/* FUNCTIONS *****************************************************************/

BOOLEAN
NTAPI
KiIsFreezeRecursive(VOID)
{
    return KiFreezeRecursion != 0;
}

/* Takes the freeze request of this processor. The NMI may come while the IPI is
   being handled: only one of them does it. */
static
BOOLEAN
KiClaimFreezeRequest(
    _Inout_ PKPRCB Prcb)
{
    return InterlockedCompareExchange((PLONG)&Prcb->IpiFrozen,
                                      IPI_FROZEN_STATE_SAVING,
                                      IPI_FROZEN_STATE_TARGET_FREEZE) == IPI_FROZEN_STATE_TARGET_FREEZE;
}

/* The state is saved: lets the owner see it and waits until it releases us */
static
VOID
KiFreezeWaitForThaw(
    _Inout_ PKPRCB CurrentPrcb)
{
    /* We are frozen now */
    InterlockedExchange((PLONG)&CurrentPrcb->IpiFrozen, IPI_FROZEN_STATE_FROZEN);

    /* Wait for the freeze owner to release us */
    while (CurrentPrcb->IpiFrozen != IPI_FROZEN_STATE_THAW)
    {
        /* Check for Kd processor switch */
        if (CurrentPrcb->IpiFrozen & IPI_FROZEN_FLAG_ACTIVE)
        {
            KCONTINUE_STATUS ContinueStatus;

            /* Enter the debugger */
            ContinueStatus = KdReportProcessorChange();

            /* Set the state back to frozen */
            CurrentPrcb->IpiFrozen = IPI_FROZEN_STATE_FROZEN;

            /* If the status is ContinueSuccess, we need to release the freeze owner */
            if (ContinueStatus == ContinueSuccess)
            {
                /* Release the freeze owner */
                KiFreezeOwner->IpiFrozen = IPI_FROZEN_STATE_THAW;
            }
        }

        YieldProcessor();
        KeMemoryBarrier();
    }

    /* The owner does not ask the frozen processors to flush their TB */
    KeFlushCurrentTb();
}

BOOLEAN
KiProcessorFreezeHandler(
    _In_ PKTRAP_FRAME TrapFrame,
    _In_ PKEXCEPTION_FRAME ExceptionFrame)
{
    PKPRCB CurrentPrcb = KeGetCurrentPrcb();

    if (!KiClaimFreezeRequest(CurrentPrcb))
    {
        /* The NMI may arrive when the IPI has already done the work.
           Otherwise it is not a freeze: return FALSE to signal it is unhandled */
        return CurrentPrcb->IpiFrozen != IPI_FROZEN_STATE_RUNNING;
    }

    /* Save the processor state and wait */
    KiSaveProcessorState(TrapFrame, ExceptionFrame);
    KiFreezeWaitForThaw(CurrentPrcb);

    /* Restore the processor state */
    KiRestoreProcessorState(TrapFrame, ExceptionFrame);

    /* We are running again now */
    InterlockedExchange((PLONG)&CurrentPrcb->IpiFrozen, IPI_FROZEN_STATE_RUNNING);

    /* Return TRUE to signal that we handled the freeze */
    return TRUE;
}

/* The same without a trap frame, for the IPI and for who waits with it masked */
VOID
NTAPI
KiFreezeIfRequested(VOID)
{
    PKPRCB CurrentPrcb = KeGetCurrentPrcb();
    BOOLEAN Enable;

    if (CurrentPrcb->IpiFrozen != IPI_FROZEN_STATE_TARGET_FREEZE)
        return;

    Enable = KeDisableInterrupts();
    if (KiClaimFreezeRequest(CurrentPrcb))
    {
        RtlCaptureContext(&CurrentPrcb->ProcessorState.ContextFrame);
        KiSaveProcessorControlState(&CurrentPrcb->ProcessorState);
        KiFreezeWaitForThaw(CurrentPrcb);
        KiRestoreProcessorControlState(&CurrentPrcb->ProcessorState);
        InterlockedExchange((PLONG)&CurrentPrcb->IpiFrozen, IPI_FROZEN_STATE_RUNNING);
    }
    KeRestoreInterrupts(Enable);
}

VOID
NTAPI
KxFreezeExecution(
    VOID)
{
    PKPRCB CurrentPrcb = KeGetCurrentPrcb();
    PKPRCB TargetPrcb;
    KAFFINITY Remaining;
    ULONG i, Spins;

    /* Avoid blocking on recursive debug action */
    if (KiFreezeOwner == CurrentPrcb)
    {
        KiFreezeRecursion++;
        return;
    }

    /* Try to acquire the freeze owner */
    while (InterlockedCompareExchangePointer((PVOID*)&KiFreezeOwner, CurrentPrcb, NULL))
    {
        /* Someone else was faster, and it waits for us to freeze */
        KiFreezeIfRequested();
        YieldProcessor();
    }

    /* We are the owner now and active */
    KiFreezeFlag = 4;
    CurrentPrcb->IpiFrozen = IPI_FROZEN_STATE_OWNER | IPI_FROZEN_FLAG_ACTIVE;

    /* Loop all processors */
    KiFreezeTargets = KeActiveProcessors & ~CurrentPrcb->SetMember;
    Remaining = KiFreezeTargets;
    while (BitScanForwardAffinity(&i, Remaining))
    {
        Remaining &= Remaining - 1;
        TargetPrcb = KiProcessorBlock[i];

        /* Only the active processor is allowed to change IpiFrozen */
        ASSERT(TargetPrcb->IpiFrozen == IPI_FROZEN_STATE_RUNNING);

        /* Request target to freeze */
        InterlockedExchange((PLONG)&TargetPrcb->IpiFrozen, IPI_FROZEN_STATE_TARGET_FREEZE);
    }

    if (!KiFreezeTargets)
        return;

    /* Send the freeze IPI. It does not stop who holds a lock at HIGH_LEVEL, like
       the ones of the debugger, until it releases it. */
    KiIpiSend(KiFreezeTargets, IPI_FREEZE);

    /* Wait for all targets to be frozen */
    Remaining = KiFreezeTargets;
    while (BitScanForwardAffinity(&i, Remaining))
    {
        Remaining &= Remaining - 1;
        TargetPrcb = KiProcessorBlock[i];

        for (Spins = 0; TargetPrcb->IpiFrozen != IPI_FROZEN_STATE_FROZEN; Spins++)
        {
            if (Spins == KI_FREEZE_NMI_SPINS)
            {
                HalSendNMI(TargetPrcb->SetMember);
            }
            else if (Spins >= KI_FREEZE_MAX_SPINS &&
                     InterlockedCompareExchange((PLONG)&TargetPrcb->IpiFrozen,
                                                IPI_FROZEN_STATE_RUNNING,
                                                IPI_FROZEN_STATE_TARGET_FREEZE) == IPI_FROZEN_STATE_TARGET_FREEZE)
            {
                /* It does not answer: go on without it */
                KiFreezeFlag |= 2;
                KiFreezeTargets &= ~TargetPrcb->SetMember;
                break;
            }

            YieldProcessor();
            KeMemoryBarrier();
        }
    }

    /* All targets are frozen, we can continue */
}

VOID
NTAPI
KxThawExecution(
    VOID)
{
    PKPRCB CurrentPrcb = KeGetCurrentPrcb();
    PKPRCB TargetPrcb;
    KAFFINITY Remaining;
    ULONG i;

    if (KiFreezeOwner != CurrentPrcb)
        return;

    if (KiFreezeRecursion)
    {
        KiFreezeRecursion--;
        return;
    }

    ASSERT(CurrentPrcb->IpiFrozen & IPI_FROZEN_FLAG_ACTIVE);

    /* Loop all processors */
    Remaining = KiFreezeTargets;
    while (BitScanForwardAffinity(&i, Remaining))
    {
        Remaining &= Remaining - 1;
        TargetPrcb = KiProcessorBlock[i];

        /* Make sure they are still frozen */
        ASSERT(TargetPrcb->IpiFrozen == IPI_FROZEN_STATE_FROZEN);

        /* Request target to thaw */
        InterlockedExchange((PLONG)&TargetPrcb->IpiFrozen, IPI_FROZEN_STATE_THAW);
    }

    /* Wait for all targets to be running */
    Remaining = KiFreezeTargets;
    while (BitScanForwardAffinity(&i, Remaining))
    {
        Remaining &= Remaining - 1;
        TargetPrcb = KiProcessorBlock[i];

        /* Wait for the target to be running again */
        while (TargetPrcb->IpiFrozen != IPI_FROZEN_STATE_RUNNING)
        {
            YieldProcessor();
            KeMemoryBarrier();
        }
    }

    /* We are running again now */
    KiFreezeTargets = 0;
    CurrentPrcb->IpiFrozen = IPI_FROZEN_STATE_RUNNING;

    /* Release the freeze owner */
    InterlockedExchangePointer((PVOID*)&KiFreezeOwner, NULL);
}

KCONTINUE_STATUS
NTAPI
KxSwitchKdProcessor(
    _In_ ULONG ProcessorIndex)
{
    PKPRCB CurrentPrcb = KeGetCurrentPrcb();
    PKPRCB TargetPrcb;

    /* Make sure that the processor index is valid */
    ASSERT(ProcessorIndex < KeNumberProcessors);

    /* We are no longer active */
    ASSERT(CurrentPrcb->IpiFrozen & IPI_FROZEN_FLAG_ACTIVE);
    CurrentPrcb->IpiFrozen &= ~IPI_FROZEN_FLAG_ACTIVE;

    /* Inform the target processor that it's his turn now */
    TargetPrcb = KiProcessorBlock[ProcessorIndex];
    TargetPrcb->IpiFrozen |= IPI_FROZEN_FLAG_ACTIVE;

    /* If we are not the freeze owner, we return back to the freeze loop */
    if (KiFreezeOwner != CurrentPrcb)
    {
        return ContinueNextProcessor;
    }

    /* Loop until it's our turn again */
    while (CurrentPrcb->IpiFrozen == IPI_FROZEN_STATE_OWNER)
    {
        YieldProcessor();
        KeMemoryBarrier();
    }

    /* Check if we have been thawed */
    if (CurrentPrcb->IpiFrozen == IPI_FROZEN_STATE_THAW)
    {
        /* Another CPU has completed, we can leave the debugger now */
        KdpDprintf("[%u] KxSwitchKdProcessor: ContinueSuccess\n", KeGetCurrentProcessorNumber());
        CurrentPrcb->IpiFrozen = IPI_FROZEN_STATE_OWNER | IPI_FROZEN_FLAG_ACTIVE;
        return ContinueSuccess;
    }

    /* We have been reselected, return to Kd to continue in the debugger */
    ASSERT(CurrentPrcb->IpiFrozen == (IPI_FROZEN_STATE_OWNER | IPI_FROZEN_FLAG_ACTIVE));

    return ContinueProcessorReselected;
}
