/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     IPI code for x64
 * COPYRIGHT:   Copyright 2023 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* What one processor can ask of another with the IPI vector */
#define KI_IPI_DPC          0x00000001
#define KI_IPI_TB_FLUSH     0x00000002
#define KI_IPI_GENERIC_CALL 0x00000004
#define KI_IPI_FREEZE       0x00000008

typedef struct DECLSPEC_CACHEALIGN _KI_IPI_BLOCK
{
    /* Written by the other processors */
    volatile LONG Requests;
    volatile LONG64 TbSenders;

    /* The TB flush that this processor asks of the others */
    volatile LONG64 TbTargets;
    PVOID TbAddress;
} KI_IPI_BLOCK, *PKI_IPI_BLOCK;

typedef struct DECLSPEC_CACHEALIGN _KI_GENERIC_CALL
{
    PKIPI_BROADCAST_WORKER Function;
    ULONG_PTR Argument;
    volatile LONG Arriving;
    volatile LONG Running;
    volatile LONG Release;
} KI_GENERIC_CALL;

static KI_IPI_BLOCK KiIpiBlock[MAXIMUM_PROCESSORS];
static KI_GENERIC_CALL KiGenericCall;
static PKPRCB volatile KiGenericCallOwner;

/* FUNCTIONS *****************************************************************/

/* The request reaches the processor even if it is halted at DISPATCH_LEVEL,
   where the vectors of the software interrupts would not wake it up */
static
VOID
KiIpiRequest(
    _In_ KAFFINITY TargetSet,
    _In_ LONG Request)
{
    KAFFINITY Remaining = TargetSet;
    ULONG Processor;

    while (BitScanForwardAffinity(&Processor, Remaining))
    {
        Remaining &= Remaining - 1;
        InterlockedOr(&KiIpiBlock[Processor].Requests, Request);
    }

    HalRequestIpi(TargetSet);
}

VOID
FASTCALL
KiIpiSend(
    _In_ KAFFINITY TargetSet,
    _In_ ULONG IpiRequest)
{
    /* Check if we can send the IPI directly */
    if (IpiRequest == IPI_APC)
    {
        HalSendSoftwareInterrupt(TargetSet, APC_LEVEL);
    }
    else if (IpiRequest == IPI_DPC)
    {
        KiIpiRequest(TargetSet, KI_IPI_DPC);
    }
    else if (IpiRequest == IPI_FREEZE)
    {
        /* KxFreezeExecution sends an NMI to who does not answer this */
        KiIpiRequest(TargetSet, KI_IPI_FREEZE);
    }
    else
    {
        ASSERT(FALSE);
    }
}

static
VOID
KiIpiFlushTbForOthers(
    _In_ PKI_IPI_BLOCK Block,
    _In_ KAFFINITY SetMember)
{
    LONG64 Senders = InterlockedExchange64(&Block->TbSenders, 0);
    ULONG Sender;
    PVOID Address;

    while (BitScanForwardAffinity(&Sender, Senders))
    {
        Senders &= Senders - 1;

        Address = KiIpiBlock[Sender].TbAddress;
        if (Address)
            __invlpg(Address);
        else
            KeFlushCurrentTb();

        InterlockedAnd64(&KiIpiBlock[Sender].TbTargets, ~(LONG64)SetMember);
    }
}

static
VOID
KiIpiJoinGenericCall(VOID)
{
    KIRQL OldIrql;

    KeRaiseIrql(IPI_LEVEL, &OldIrql);

    InterlockedDecrement(&KiGenericCall.Arriving);
    while (!KiGenericCall.Release)
    {
        YieldProcessor();
    }

    KiGenericCall.Function(KiGenericCall.Argument);
    InterlockedDecrement(&KiGenericCall.Running);

    KeLowerIrql(OldIrql);
}

/*
 * Does what the other processors ask of this one. The interrupt calls it, and
 * so does whoever waits for another processor: that one may be waiting for us,
 * and we may have the interrupts disabled.
 */
VOID
NTAPI
KiIpiProcessRequests(VOID)
{
    PKPRCB Prcb = KeGetCurrentPrcb();
    PKI_IPI_BLOCK Block = &KiIpiBlock[Prcb->Number];
    LONG Requests;

    if (!Block->Requests)
        return;
    Requests = InterlockedExchange(&Block->Requests, 0);

    if (Requests & KI_IPI_TB_FLUSH)
        KiIpiFlushTbForOthers(Block, Prcb->SetMember);

    if (Requests & KI_IPI_GENERIC_CALL)
        KiIpiJoinGenericCall();

    /* Who queued a DPC has set DpcInterruptRequested. Setting it here could be
       after the queue is empty again, and the next DPC would not interrupt. */
    if (Requests & KI_IPI_DPC)
        HalRequestSoftwareInterrupt(DISPATCH_LEVEL);

    if (Requests & KI_IPI_FREEZE)
        KiFreezeIfRequested();
}

/*
 * Flushes one address, or the entire TB if it is NULL, in this processor and in
 * the ones of the set, and waits for them.
 */
VOID
NTAPI
KiFlushTb(
    _In_opt_ PVOID Address,
    _In_ KAFFINITY TargetSet)
{
    PKPRCB Prcb;
    PKI_IPI_BLOCK Block;
    KAFFINITY Remaining;
    ULONG Processor;
    KIRQL OldIrql;

    OldIrql = KeGetCurrentIrql();
    if (OldIrql < SYNCH_LEVEL)
        KeRaiseIrql(SYNCH_LEVEL, &OldIrql);

    Prcb = KeGetCurrentPrcb();
    Block = &KiIpiBlock[Prcb->Number];

    /* The frozen processors flush everything when they go on */
    TargetSet &= ~Prcb->SetMember;
    if (KiFreezeOwner == Prcb)
        TargetSet = 0;

    if (TargetSet)
    {
        ASSERT(Block->TbTargets == 0);
        Block->TbAddress = Address;
        InterlockedExchange64(&Block->TbTargets, TargetSet);

        Remaining = TargetSet;
        while (BitScanForwardAffinity(&Processor, Remaining))
        {
            Remaining &= Remaining - 1;
            InterlockedOr64(&KiIpiBlock[Processor].TbSenders, Prcb->SetMember);
        }

        KiIpiRequest(TargetSet, KI_IPI_TB_FLUSH);
    }

    if (Address)
        __invlpg(Address);
    else
        KeFlushCurrentTb();

    while (Block->TbTargets)
    {
        KiIpiProcessRequests();
        YieldProcessor();
    }

    InterlockedExchangeAdd(&KiTbFlushTimeStamp, 1);

    if (OldIrql < SYNCH_LEVEL)
        KeLowerIrql(OldIrql);
}

ULONG_PTR
NTAPI
KeIpiGenericCall(
    _In_ PKIPI_BROADCAST_WORKER Function,
    _In_ ULONG_PTR Argument)
{
    PKPRCB Prcb;
    KAFFINITY TargetSet, Remaining;
    ULONG_PTR Status;
    KIRQL OldIrql, SynchIrql;
    LONG Count = 0;

    OldIrql = KeGetCurrentIrql();
    if (OldIrql < SYNCH_LEVEL)
        KeRaiseIrql(SYNCH_LEVEL, &OldIrql);

    Prcb = KeGetCurrentPrcb();

    /* One call at a time */
    while (InterlockedCompareExchangePointer((PVOID*)&KiGenericCallOwner, Prcb, NULL) != NULL)
    {
        KiIpiProcessRequests();
        YieldProcessor();
    }

    TargetSet = KeActiveProcessors & ~Prcb->SetMember;
    for (Remaining = TargetSet; Remaining; Remaining &= Remaining - 1)
        Count++;

    KiGenericCall.Function = Function;
    KiGenericCall.Argument = Argument;
    KiGenericCall.Release = FALSE;
    KiGenericCall.Running = Count;
    InterlockedExchange(&KiGenericCall.Arriving, Count);

    if (TargetSet)
    {
        /* Wait until all of them have stopped doing anything else */
        KiIpiRequest(TargetSet, KI_IPI_GENERIC_CALL);
        while (KiGenericCall.Arriving)
        {
            KiIpiProcessRequests();
            YieldProcessor();
        }
    }

    KeRaiseIrql(max(OldIrql, IPI_LEVEL), &SynchIrql);
    InterlockedExchange(&KiGenericCall.Release, TRUE);

    Status = Function(Argument);

    while (KiGenericCall.Running)
    {
        KiIpiProcessRequests();
        YieldProcessor();
    }
    KeLowerIrql(SynchIrql);

    InterlockedExchangePointer((PVOID*)&KiGenericCallOwner, NULL);

    if (OldIrql < SYNCH_LEVEL)
        KeLowerIrql(OldIrql);

    return Status;
}
