/*
 * PROJECT:     ReactOS system libraries
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     A thread sleeps until another one wakes it, with no object of its own
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 */

#pragma once

/*
 * The keyed event of the system makes the two threads meet: the one that wakes
 * waits for the other to sleep. State avoids that, and both calls, when the
 * thread is woken before it sleeps.
 *
 * The block is in the stack of the thread that sleeps. The other one must have
 * taken it out of its list before, and can't touch it after RtlpUnpark.
 */
typedef struct _RTLP_PARK
{
    volatile LONG State;
} RTLP_PARK, *PRTLP_PARK;

#define RTLP_PARK_AWAKE     0
#define RTLP_PARK_ASLEEP    1
#define RTLP_PARK_WOKEN     2

/*
 * A process that ends has one thread left. Those that waited are gone with
 * their stacks, and those that owned a lock are not going to release it.
 */
#define RtlpWaitCouldDeadlock() RtlDllShutdownInProgress()

FORCEINLINE
VOID
RtlpInitializePark(
    _Out_ PRTLP_PARK Park)
{
    Park->State = RTLP_PARK_AWAKE;
}

FORCEINLINE
NTSTATUS
RtlpPark(
    _Inout_ PRTLP_PARK Park,
    _In_opt_ PLARGE_INTEGER Timeout)
{
    if (InterlockedCompareExchange(&Park->State, RTLP_PARK_ASLEEP, RTLP_PARK_AWAKE) == RTLP_PARK_WOKEN)
        return STATUS_SUCCESS;

    return NtWaitForKeyedEvent(NULL, Park, FALSE, Timeout);
}

/*
 * The time of RtlpPark ran out, but the block is no longer in the list:
 * another thread is about to wake us, and it waits until we are there.
 */
FORCEINLINE
VOID
RtlpFinishPark(
    _Inout_ PRTLP_PARK Park)
{
    NtWaitForKeyedEvent(NULL, Park, FALSE, NULL);
}

FORCEINLINE
VOID
RtlpUnpark(
    _Inout_ PRTLP_PARK Park)
{
    if (InterlockedExchange(&Park->State, RTLP_PARK_WOKEN) == RTLP_PARK_ASLEEP)
        NtReleaseKeyedEvent(NULL, Park, FALSE, NULL);
}
