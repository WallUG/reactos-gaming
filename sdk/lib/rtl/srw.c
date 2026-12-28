/*
 * PROJECT:     ReactOS system libraries
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Slim reader/writer (SRW) locks
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *              Copyright 2026 ReactOS Gaming contributors
 */

/*
 * The lock word holds the owners, and whether somebody waits. The waiters are
 * in a queue of their own, outside the lock, each with a block in its stack:
 * a release wakes one writer, or the readers that are first, and nobody else.
 * Based on the LiberNT sources. The waits use the keyed event of the system,
 * as NT 6.0 has no waits for an alert by thread id.
 */

/* INCLUDES *****************************************************************/

#include <rtl_vista.h>
#include "park.h"

#define NDEBUG
#include <debug.h>

/* DEFINITIONS **************************************************************/

#define RTL_SRWLOCK_OWNED       ((LONG_PTR)0x1)
#define RTL_SRWLOCK_CONTENDED   ((LONG_PTR)0x2)
#define RTL_SRWLOCK_SHARED      ((LONG_PTR)0x4)
#define RTL_SRWLOCK_BITS        4
#define RTL_SRWLOCK_SHARED_ONE  ((LONG_PTR)1 << RTL_SRWLOCK_BITS)

#define RTLP_SRWLOCK_SPIN_COUNT     1024
#define RTLP_SRWLOCK_BUCKET_SPINS   64
#define RTLP_SRWLOCK_BUCKET_YIELDS  16
#define RTLP_SRWLOCK_BUCKET_COUNT   64

typedef struct _RTLP_SRWLOCK_WAITER
{
    LIST_ENTRY Link;
    PRTL_SRWLOCK Lock;
    struct _RTLP_SRWLOCK_WAITER *NextWake;
    RTLP_PARK Park;
    BOOLEAN Exclusive;
} RTLP_SRWLOCK_WAITER, *PRTLP_SRWLOCK_WAITER;

typedef struct DECLSPEC_ALIGN(64) _RTLP_SRWLOCK_BUCKET
{
    volatile LONG Lock;
    LIST_ENTRY Waiters;
} RTLP_SRWLOCK_BUCKET, *PRTLP_SRWLOCK_BUCKET;

static RTLP_SRWLOCK_BUCKET RtlpSrwLockBuckets[RTLP_SRWLOCK_BUCKET_COUNT];

C_ASSERT((RTLP_SRWLOCK_BUCKET_COUNT & (RTLP_SRWLOCK_BUCKET_COUNT - 1)) == 0);

/* INTERNAL FUNCTIONS *******************************************************/

FORCEINLINE
LONG_PTR
RtlpSrwRead(
    _In_ PRTL_SRWLOCK SRWLock)
{
    return (LONG_PTR)ReadPointerNoFence((PVOID const volatile *)&SRWLock->Ptr);
}

FORCEINLINE
LONG_PTR
RtlpSrwCompareExchange(
    _Inout_ PRTL_SRWLOCK SRWLock,
    _In_ LONG_PTR NewValue,
    _In_ LONG_PTR OldValue)
{
    return (LONG_PTR)InterlockedCompareExchangePointer(&SRWLock->Ptr, (PVOID)NewValue, (PVOID)OldValue);
}

static
VOID
RtlpSrwSetContended(
    _Inout_ PRTL_SRWLOCK SRWLock)
{
    LONG_PTR Value;

    do
    {
        Value = RtlpSrwRead(SRWLock);
    } while (RtlpSrwCompareExchange(SRWLock, Value | RTL_SRWLOCK_CONTENDED, Value) != Value);
}

/* Waits a little for the owner, and returns FALSE once it is time to sleep */
static
BOOLEAN
RtlpSrwSpin(
    _Inout_ PULONG Spun)
{
    ULONG Pause, Index;

    if (*Spun >= RTLP_SRWLOCK_SPIN_COUNT || NtCurrentPeb()->NumberOfProcessors <= 1)
        return FALSE;

    Pause = max(*Spun, 16);
    for (Index = 0; Index < Pause; Index++)
        YieldProcessor();
    *Spun += Pause;
    return TRUE;
}

/* New readers do not pass the writers that wait */
FORCEINLINE
BOOLEAN
RtlpSrwMustWait(
    _In_ LONG_PTR Value,
    _In_ BOOLEAN Exclusive)
{
    if (!(Value & RTL_SRWLOCK_OWNED))
        return FALSE;
    if (Exclusive)
        return TRUE;
    return !(Value & RTL_SRWLOCK_SHARED) || (Value & RTL_SRWLOCK_CONTENDED);
}

static
PRTLP_SRWLOCK_BUCKET
RtlpSrwLockBucket(
    _In_ PRTL_SRWLOCK SRWLock)
{
    ULONG_PTR Value = (ULONG_PTR)SRWLock;
    PRTLP_SRWLOCK_BUCKET Bucket;
    LARGE_INTEGER Delay;
    ULONG Spins = 0;

    Bucket = &RtlpSrwLockBuckets[((Value >> 3) ^ (Value >> 9)) & (RTLP_SRWLOCK_BUCKET_COUNT - 1)];

    while (InterlockedExchange(&Bucket->Lock, 1) != 0)
    {
        while (ReadNoFence(&Bucket->Lock) != 0)
        {
            Spins++;
            if (Spins % RTLP_SRWLOCK_BUCKET_SPINS)
            {
                YieldProcessor();
            }
            else if (Spins < RTLP_SRWLOCK_BUCKET_SPINS * RTLP_SRWLOCK_BUCKET_YIELDS)
            {
                NtYieldExecution();
            }
            else
            {
                /* The owner may have a lower priority than us, and no other processor to run on */
                Delay.QuadPart = -10000;
                NtDelayExecution(FALSE, &Delay);
            }
        }
    }

    if (Bucket->Waiters.Flink == NULL)
        InitializeListHead(&Bucket->Waiters);

    return Bucket;
}

static
VOID
RtlpSrwUnlockBucket(
    _Inout_ PRTLP_SRWLOCK_BUCKET Bucket)
{
    ASSERT(Bucket->Lock == 1);
    InterlockedExchange(&Bucket->Lock, 0);
}

/* Sleeps until a release wakes us, if the lock still can't be ours */
static
VOID
RtlpSrwWait(
    _Inout_ PRTL_SRWLOCK SRWLock,
    _In_ BOOLEAN Exclusive)
{
    PRTLP_SRWLOCK_BUCKET Bucket;
    RTLP_SRWLOCK_WAITER Waiter;
    LONG_PTR Value;

    /* The process ends and the other threads are gone, the owner among them: nobody can release it */
    if (RtlpWaitCouldDeadlock())
    {
        DPRINT1("SRW lock %p was owned by a thread that has ended\n", SRWLock);
        NtTerminateProcess(NtCurrentProcess(), STATUS_THREAD_IS_TERMINATING);
        return;
    }

    Waiter.Lock = SRWLock;
    Waiter.NextWake = NULL;
    Waiter.Exclusive = Exclusive;
    RtlpInitializePark(&Waiter.Park);

    Bucket = RtlpSrwLockBucket(SRWLock);
    for (;;)
    {
        Value = RtlpSrwRead(SRWLock);
        if (!RtlpSrwMustWait(Value, Exclusive))
        {
            RtlpSrwUnlockBucket(Bucket);
            return;
        }
        if ((Value & RTL_SRWLOCK_CONTENDED) ||
            RtlpSrwCompareExchange(SRWLock, Value | RTL_SRWLOCK_CONTENDED, Value) == Value)
        {
            break;
        }
    }
    InsertTailList(&Bucket->Waiters, &Waiter.Link);
    RtlpSrwUnlockBucket(Bucket);

    RtlpPark(&Waiter.Park, NULL);
}

/*
 * Wakes the first waiter, and the readers that follow it if it is one.
 * Owned is the word that is still to be cleared, or 0 if the caller did.
 */
static
VOID
RtlpSrwReleaseContended(
    _Inout_ PRTL_SRWLOCK SRWLock,
    _In_ LONG_PTR Owned)
{
    PRTLP_SRWLOCK_WAITER Wake = NULL, *WakeTail = &Wake, Waiter;
    PRTLP_SRWLOCK_BUCKET Bucket;
    PLIST_ENTRY Entry, Next;
    BOOLEAN WakeShared = FALSE;
    BOOLEAN Remaining = FALSE;

    /* The process ends: the waiters are gone with their stacks */
    if (RtlpWaitCouldDeadlock())
    {
        if (Owned != 0)
            InterlockedExchangePointer(&SRWLock->Ptr, NULL);
        return;
    }

    Bucket = RtlpSrwLockBucket(SRWLock);
    if (Owned != 0 && RtlpSrwRead(SRWLock) != (Owned | RTL_SRWLOCK_CONTENDED))
    {
        /* Another reader has left meanwhile, and does this */
        RtlpSrwUnlockBucket(Bucket);
        return;
    }

    for (Entry = Bucket->Waiters.Flink; Entry != &Bucket->Waiters; Entry = Next)
    {
        Next = Entry->Flink;
        Waiter = CONTAINING_RECORD(Entry, RTLP_SRWLOCK_WAITER, Link);
        if (Waiter->Lock != SRWLock)
            continue;

        if (Wake != NULL && (!WakeShared || Waiter->Exclusive))
        {
            Remaining = TRUE;
            break;
        }
        if (Wake == NULL)
            WakeShared = !Waiter->Exclusive;

        RemoveEntryList(Entry);
        *WakeTail = Waiter;
        WakeTail = &Waiter->NextWake;
    }

    if (Owned != 0)
        InterlockedExchangePointer(&SRWLock->Ptr, (PVOID)(Remaining ? RTL_SRWLOCK_CONTENDED : 0));
    else if (Remaining)
        RtlpSrwSetContended(SRWLock); /* It has waiters, so nobody can have freed it */
    RtlpSrwUnlockBucket(Bucket);

    while (Wake != NULL)
    {
        /* Once awake, the thread leaves the function that has its block */
        Waiter = Wake;
        Wake = Waiter->NextWake;
        RtlpUnpark(&Waiter->Park);
    }
}

/* FUNCTIONS *****************************************************************/

VOID
NTAPI
RtlInitializeSRWLock(OUT PRTL_SRWLOCK SRWLock)
{
    SRWLock->Ptr = NULL;
}

VOID
NTAPI
RtlAcquireSRWLockExclusive(IN OUT PRTL_SRWLOCK SRWLock)
{
    LONG_PTR Value;
    ULONG Spun = 0;

    if (RtlpSrwCompareExchange(SRWLock, RTL_SRWLOCK_OWNED, 0) == 0)
        return;

    for (;;)
    {
        Value = RtlpSrwRead(SRWLock);
        if (!RtlpSrwMustWait(Value, TRUE))
        {
            if (RtlpSrwCompareExchange(SRWLock, Value | RTL_SRWLOCK_OWNED, Value) == Value)
                return;
        }
        else if (!RtlpSrwSpin(&Spun))
        {
            RtlpSrwWait(SRWLock, TRUE);
            Spun = 0;
        }
    }
}

VOID
NTAPI
RtlAcquireSRWLockShared(IN OUT PRTL_SRWLOCK SRWLock)
{
    LONG_PTR Value, NewValue;
    ULONG Spun = 0;

    for (;;)
    {
        Value = RtlpSrwRead(SRWLock);
        if (!RtlpSrwMustWait(Value, FALSE))
        {
            NewValue = (Value + RTL_SRWLOCK_SHARED_ONE) | RTL_SRWLOCK_SHARED | RTL_SRWLOCK_OWNED;
            if (RtlpSrwCompareExchange(SRWLock, NewValue, Value) == Value)
                return;
        }
        else if (!RtlpSrwSpin(&Spun))
        {
            RtlpSrwWait(SRWLock, FALSE);
            Spun = 0;
        }
    }
}

VOID
NTAPI
RtlReleaseSRWLockExclusive(IN OUT PRTL_SRWLOCK SRWLock)
{
    LONG_PTR Value = (LONG_PTR)InterlockedExchangePointer(&SRWLock->Ptr, NULL);

    /* From here on another thread may own the lock, and free it if we have no waiters */
    if (Value == RTL_SRWLOCK_OWNED)
        return;

    if (Value == (RTL_SRWLOCK_OWNED | RTL_SRWLOCK_CONTENDED))
    {
        RtlpSrwReleaseContended(SRWLock, 0);
        return;
    }

    /* It was not ours: put back what we took */
    if (Value != 0)
        RtlpSrwCompareExchange(SRWLock, Value, 0);
    RtlRaiseStatus(STATUS_RESOURCE_NOT_OWNED);
}

VOID
NTAPI
RtlReleaseSRWLockShared(IN OUT PRTL_SRWLOCK SRWLock)
{
    LONG_PTR Value, NewValue;

    for (;;)
    {
        Value = RtlpSrwRead(SRWLock);
        if ((Value & (RTL_SRWLOCK_OWNED | RTL_SRWLOCK_SHARED)) != (RTL_SRWLOCK_OWNED | RTL_SRWLOCK_SHARED) ||
            (Value >> RTL_SRWLOCK_BITS) == 0)
        {
            RtlRaiseStatus(STATUS_RESOURCE_NOT_OWNED);
        }

        if ((Value >> RTL_SRWLOCK_BITS) == 1 && !(Value & RTL_SRWLOCK_CONTENDED))
            NewValue = 0;
        else
            NewValue = Value - RTL_SRWLOCK_SHARED_ONE;

        if (RtlpSrwCompareExchange(SRWLock, NewValue, Value) == Value)
            break;
    }

    if (NewValue == (RTL_SRWLOCK_OWNED | RTL_SRWLOCK_SHARED | RTL_SRWLOCK_CONTENDED))
        RtlpSrwReleaseContended(SRWLock, RTL_SRWLOCK_OWNED | RTL_SRWLOCK_SHARED);
}

BOOLEAN
NTAPI
RtlTryAcquireSRWLockExclusive(PRTL_SRWLOCK SRWLock)
{
    LONG_PTR Value;

    for (;;)
    {
        Value = RtlpSrwRead(SRWLock);
        if (RtlpSrwMustWait(Value, TRUE))
            return FALSE;
        if (RtlpSrwCompareExchange(SRWLock, Value | RTL_SRWLOCK_OWNED, Value) == Value)
            return TRUE;
    }
}

BOOLEAN
NTAPI
RtlTryAcquireSRWLockShared(PRTL_SRWLOCK SRWLock)
{
    LONG_PTR Value, NewValue;

    for (;;)
    {
        Value = RtlpSrwRead(SRWLock);
        if (RtlpSrwMustWait(Value, FALSE))
            return FALSE;
        NewValue = (Value + RTL_SRWLOCK_SHARED_ONE) | RTL_SRWLOCK_SHARED | RTL_SRWLOCK_OWNED;
        if (RtlpSrwCompareExchange(SRWLock, NewValue, Value) == Value)
            return TRUE;
    }
}

/* EOF */
