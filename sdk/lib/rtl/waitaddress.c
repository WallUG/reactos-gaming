/*
 * PROJECT:     ReactOS system libraries
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Waits for a change at an address
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *              Copyright 2026 ReactOS Gaming contributors
 */

/* Based on the LiberNT sources, with the waits on the keyed event of the system */

/* INCLUDES *****************************************************************/

#include <rtl_vista.h>
#include "park.h"

#define NDEBUG
#include <debug.h>

/* DEFINITIONS **************************************************************/

#define RTLP_WAIT_BUCKET_COUNT 256

C_ASSERT((RTLP_WAIT_BUCKET_COUNT & (RTLP_WAIT_BUCKET_COUNT - 1)) == 0);

typedef struct _RTLP_ADDRESS_WAITER
{
    LIST_ENTRY Link;
    PVOID Address;
    struct _RTLP_ADDRESS_WAITER *NextWake;
    RTLP_PARK Park;
} RTLP_ADDRESS_WAITER, *PRTLP_ADDRESS_WAITER;

typedef struct _RTLP_ADDRESS_BUCKET
{
    LIST_ENTRY Waiters;
    RTL_SRWLOCK Lock;
} RTLP_ADDRESS_BUCKET, *PRTLP_ADDRESS_BUCKET;

static RTLP_ADDRESS_BUCKET RtlpAddressBuckets[RTLP_WAIT_BUCKET_COUNT];

VOID NTAPI RtlAcquireSRWLockExclusive(IN OUT PRTL_SRWLOCK SRWLock);
VOID NTAPI RtlReleaseSRWLockExclusive(IN OUT PRTL_SRWLOCK SRWLock);

/* INTERNAL FUNCTIONS *******************************************************/

static
PRTLP_ADDRESS_BUCKET
RtlpLockAddressBucket(
    _In_ PVOID Address)
{
    PRTLP_ADDRESS_BUCKET Bucket;

    Bucket = &RtlpAddressBuckets[((ULONG_PTR)Address >> 4) & (RTLP_WAIT_BUCKET_COUNT - 1)];
    RtlAcquireSRWLockExclusive(&Bucket->Lock);

    if (Bucket->Waiters.Flink == NULL)
        InitializeListHead(&Bucket->Waiters);

    return Bucket;
}

static
BOOLEAN
RtlpIsValueAtAddress(
    _In_ PVOID Address,
    _In_ PVOID CompareAddress,
    _In_ SIZE_T Size)
{
    switch (Size)
    {
        case sizeof(UCHAR):
            return *(volatile UCHAR *)Address == *(PUCHAR)CompareAddress;
        case sizeof(USHORT):
            return *(volatile USHORT *)Address == *(PUSHORT)CompareAddress;
        case sizeof(ULONG):
            return *(volatile ULONG *)Address == *(PULONG)CompareAddress;
        default:
            return *(volatile ULONGLONG *)Address == *(PULONGLONG)CompareAddress;
    }
}

static
VOID
RtlpWakeAddress(
    _In_ PVOID Address,
    _In_ BOOLEAN WakeAll)
{
    PRTLP_ADDRESS_WAITER Wake = NULL, *WakeTail = &Wake, Waiter;
    PRTLP_ADDRESS_BUCKET Bucket;
    PLIST_ENTRY Entry, Next;

    /* The process ends: the waiters are gone with their stacks */
    if (RtlpWaitCouldDeadlock())
        return;

    Bucket = RtlpLockAddressBucket(Address);
    for (Entry = Bucket->Waiters.Flink; Entry != &Bucket->Waiters; Entry = Next)
    {
        Next = Entry->Flink;
        Waiter = CONTAINING_RECORD(Entry, RTLP_ADDRESS_WAITER, Link);
        if (Waiter->Address != Address)
            continue;

        RemoveEntryList(Entry);
        Waiter->Address = NULL;
        *WakeTail = Waiter;
        WakeTail = &Waiter->NextWake;
        if (!WakeAll)
            break;
    }
    RtlReleaseSRWLockExclusive(&Bucket->Lock);

    while (Wake != NULL)
    {
        /* Once awake, the thread leaves the function that has its block */
        Waiter = Wake;
        Wake = Waiter->NextWake;
        RtlpUnpark(&Waiter->Park);
    }
}

/* FUNCTIONS ****************************************************************/

/**
 * @brief Sleeps while the value at an address is the given one.
 *
 * @param Address The address to wait on.
 * @param CompareAddress The value that the thread has seen there.
 * @param AddressSize The size of the value: 1, 2, 4 or 8 bytes.
 * @param Timeout The time to wait, or NULL.
 * @return STATUS_SUCCESS if the value was another one, or once RtlWakeAddressSingle
 * or RtlWakeAddressAll wake the thread. STATUS_TIMEOUT if the time ran out.
 */
NTSTATUS
NTAPI
RtlWaitOnAddress(PVOID Address, PVOID CompareAddress, SIZE_T AddressSize, PLARGE_INTEGER Timeout)
{
    PRTLP_ADDRESS_BUCKET Bucket;
    RTLP_ADDRESS_WAITER Waiter;
    NTSTATUS Status;

    if (!Address || !CompareAddress ||
        (AddressSize != sizeof(UCHAR) && AddressSize != sizeof(USHORT) &&
         AddressSize != sizeof(ULONG) && AddressSize != sizeof(ULONGLONG)))
    {
        return STATUS_INVALID_PARAMETER;
    }

    Waiter.Address = Address;
    Waiter.NextWake = NULL;
    RtlpInitializePark(&Waiter.Park);

    Bucket = RtlpLockAddressBucket(Address);
    if (!RtlpIsValueAtAddress(Address, CompareAddress, AddressSize))
    {
        RtlReleaseSRWLockExclusive(&Bucket->Lock);
        return STATUS_SUCCESS;
    }
    InsertTailList(&Bucket->Waiters, &Waiter.Link);
    RtlReleaseSRWLockExclusive(&Bucket->Lock);

    Status = RtlpPark(&Waiter.Park, Timeout);
    if (Status == STATUS_SUCCESS)
        return STATUS_SUCCESS;

    RtlAcquireSRWLockExclusive(&Bucket->Lock);
    if (Waiter.Address != NULL)
    {
        RemoveEntryList(&Waiter.Link);
        RtlReleaseSRWLockExclusive(&Bucket->Lock);
        return Status;
    }
    RtlReleaseSRWLockExclusive(&Bucket->Lock);

    /* They were waking us at the same time */
    RtlpFinishPark(&Waiter.Park);
    return STATUS_SUCCESS;
}

/**
 * @brief Wakes one thread that waits on an address.
 */
VOID NTAPI RtlWakeAddressSingle(PVOID Address)
{
    RtlpWakeAddress(Address, FALSE);
}

/**
 * @brief Wakes all the threads that wait on an address.
 */
VOID NTAPI RtlWakeAddressAll(PVOID Address)
{
    RtlpWakeAddress(Address, TRUE);
}

/* EOF */
