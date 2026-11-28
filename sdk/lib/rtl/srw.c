/*
 * PROJECT:     ReactOS system libraries
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Slim Reader/Writer (SRW) locks
 */

/* INCLUDES *****************************************************************/

#include <rtl_vista.h>

#define NDEBUG
#include <debug.h>

NTSTATUS NTAPI RtlWaitOnAddress(PVOID Address, PVOID CompareAddress, SIZE_T AddressSize, PLARGE_INTEGER Timeout);
VOID NTAPI RtlWakeAddressAll(PVOID Address);

/* FUNCTIONS *****************************************************************/

typedef union _RTLP_SRWLOCK_STATE
{
    struct
    {
        SHORT ExclusiveWaiters;
        USHORT Owners;
    };
    LONG Value;
} RTLP_SRWLOCK_STATE;

C_ASSERT(sizeof(RTLP_SRWLOCK_STATE) == sizeof(LONG));

#define RTLP_SRWLOCK_EXCLUSIVE_OWNED 1
#define RTLP_SRWLOCK_EXCLUSIVE_WAITER 2
#define RTLP_SRWLOCK_SHARED_WAITER 0x8000
#define RTLP_SRWLOCK_OWNER_MASK 0x7FFF

static volatile LONG *
RtlpSrwLockValue(IN PRTL_SRWLOCK SRWLock)
{
    return (volatile LONG *)&SRWLock->Ptr;
}

static RTLP_SRWLOCK_STATE
RtlpSrwLockRead(IN PRTL_SRWLOCK SRWLock)
{
    RTLP_SRWLOCK_STATE State;

    State.Value = *RtlpSrwLockValue(SRWLock);
    return State;
}

static BOOLEAN
RtlpSrwLockUpdate(IN PRTL_SRWLOCK SRWLock,
                  IN RTLP_SRWLOCK_STATE Old,
                  IN RTLP_SRWLOCK_STATE New)
{
    return InterlockedCompareExchange(RtlpSrwLockValue(SRWLock), New.Value, Old.Value) == Old.Value;
}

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
    RTLP_SRWLOCK_STATE Old, New;
    BOOLEAN Wait;

    do
    {
        Old = RtlpSrwLockRead(SRWLock);
        New = Old;
        New.ExclusiveWaiters += RTLP_SRWLOCK_EXCLUSIVE_WAITER;
    } while (!RtlpSrwLockUpdate(SRWLock, Old, New));

    for (;;)
    {
        do
        {
            Old = RtlpSrwLockRead(SRWLock);
            New = Old;
            if (!(Old.Owners & RTLP_SRWLOCK_OWNER_MASK) &&
                !(Old.ExclusiveWaiters & RTLP_SRWLOCK_EXCLUSIVE_OWNED))
            {
                New.ExclusiveWaiters -= RTLP_SRWLOCK_EXCLUSIVE_WAITER;
                New.ExclusiveWaiters |= RTLP_SRWLOCK_EXCLUSIVE_OWNED;
                Wait = FALSE;
            }
            else
            {
                Wait = TRUE;
            }
        } while (!RtlpSrwLockUpdate(SRWLock, Old, New));

        if (!Wait)
            return;

        RtlWaitOnAddress((PVOID)RtlpSrwLockValue(SRWLock), &New.Value, sizeof(New.Value), NULL);
    }
}

VOID
NTAPI
RtlAcquireSRWLockShared(IN OUT PRTL_SRWLOCK SRWLock)
{
    RTLP_SRWLOCK_STATE Old, New;
    BOOLEAN Wait;

    for (;;)
    {
        do
        {
            Old = RtlpSrwLockRead(SRWLock);
            New = Old;
            if (!Old.ExclusiveWaiters)
            {
                New.Owners = (Old.Owners & RTLP_SRWLOCK_SHARED_WAITER) |
                             ((Old.Owners & RTLP_SRWLOCK_OWNER_MASK) + 1);
                Wait = FALSE;
            }
            else
            {
                New.Owners |= RTLP_SRWLOCK_SHARED_WAITER;
                Wait = TRUE;
            }
        } while (!RtlpSrwLockUpdate(SRWLock, Old, New));

        if (!Wait)
            return;

        RtlWaitOnAddress((PVOID)RtlpSrwLockValue(SRWLock), &New.Value, sizeof(New.Value), NULL);
    }
}

VOID
NTAPI
RtlReleaseSRWLockExclusive(IN OUT PRTL_SRWLOCK SRWLock)
{
    RTLP_SRWLOCK_STATE Old, New;
    BOOLEAN HasWaiters;

    do
    {
        Old = RtlpSrwLockRead(SRWLock);
        New = Old;
        if ((Old.Owners & RTLP_SRWLOCK_OWNER_MASK) ||
            !(Old.ExclusiveWaiters & RTLP_SRWLOCK_EXCLUSIVE_OWNED))
            RtlRaiseStatus(STATUS_RESOURCE_NOT_OWNED);

        New.ExclusiveWaiters &= ~RTLP_SRWLOCK_EXCLUSIVE_OWNED;
        HasWaiters = (New.ExclusiveWaiters != 0) ||
                     ((Old.Owners & RTLP_SRWLOCK_SHARED_WAITER) != 0);
        New.Owners &= ~RTLP_SRWLOCK_SHARED_WAITER;
    } while (!RtlpSrwLockUpdate(SRWLock, Old, New));

    if (HasWaiters)
        RtlWakeAddressAll((PVOID)RtlpSrwLockValue(SRWLock));
}

VOID
NTAPI
RtlReleaseSRWLockShared(IN OUT PRTL_SRWLOCK SRWLock)
{
    RTLP_SRWLOCK_STATE Old, New;
    USHORT OwnerCount;

    do
    {
        Old = RtlpSrwLockRead(SRWLock);
        New = Old;
        OwnerCount = Old.Owners & RTLP_SRWLOCK_OWNER_MASK;
        if ((Old.ExclusiveWaiters & RTLP_SRWLOCK_EXCLUSIVE_OWNED) || !OwnerCount)
            RtlRaiseStatus(STATUS_RESOURCE_NOT_OWNED);

        New.Owners = (Old.Owners & RTLP_SRWLOCK_SHARED_WAITER) | (OwnerCount - 1);
    } while (!RtlpSrwLockUpdate(SRWLock, Old, New));

    if (!(New.Owners & RTLP_SRWLOCK_OWNER_MASK) && New.ExclusiveWaiters)
        RtlWakeAddressAll((PVOID)RtlpSrwLockValue(SRWLock));
}

BOOLEAN
NTAPI
RtlTryAcquireSRWLockExclusive(PRTL_SRWLOCK SRWLock)
{
    RTLP_SRWLOCK_STATE Old, New;
    BOOLEAN Acquired;

    do
    {
        Old = RtlpSrwLockRead(SRWLock);
        New = Old;
        if (!(Old.Owners & RTLP_SRWLOCK_OWNER_MASK) &&
            !(Old.ExclusiveWaiters & RTLP_SRWLOCK_EXCLUSIVE_OWNED))
        {
            New.ExclusiveWaiters |= RTLP_SRWLOCK_EXCLUSIVE_OWNED;
            Acquired = TRUE;
        }
        else
        {
            Acquired = FALSE;
        }
    } while (!RtlpSrwLockUpdate(SRWLock, Old, New));

    return Acquired;
}

BOOLEAN
NTAPI
RtlTryAcquireSRWLockShared(PRTL_SRWLOCK SRWLock)
{
    RTLP_SRWLOCK_STATE Old, New;
    BOOLEAN Acquired;

    do
    {
        Old = RtlpSrwLockRead(SRWLock);
        New = Old;
        if (!Old.ExclusiveWaiters)
        {
            New.Owners = (Old.Owners & RTLP_SRWLOCK_SHARED_WAITER) |
                         ((Old.Owners & RTLP_SRWLOCK_OWNER_MASK) + 1);
            Acquired = TRUE;
        }
        else
        {
            Acquired = FALSE;
        }
    } while (!RtlpSrwLockUpdate(SRWLock, Old, New));

    return Acquired;
}

/* EOF */
