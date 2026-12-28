/*
 * PROJECT:     ReactOS Gaming Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Requests that keep the system out of a sleep state
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *
 * From ntos/po/sleep.c of LiberNT. This kernel does not enter any sleep state
 * yet: the requests are only kept for when it does.
 */

#include <ntifs.h>
#include <nt10ddk.h>
#define NDEBUG
#include <debug.h>

typedef struct _POP_SLEEP_DISABLE
{
    LIST_ENTRY Link;
    PO_SLEEP_DISABLE_REASON Reason;
    ULONG SleepMask;
} POP_SLEEP_DISABLE, *PPOP_SLEEP_DISABLE;

#define POP_SLEEP_TAG 'lSoP'

static LIST_ENTRY PopSleepDisableList = {&PopSleepDisableList, &PopSleepDisableList};
static KSPIN_LOCK PopSleepDisableLock;

NTSTATUS
NTAPI
PoDisableSleepStates(
    _In_ PO_SLEEP_DISABLE_REASON Reason,
    _In_ ULONG SleepMask,
    _Outptr_ PVOID *Token)
{
    PPOP_SLEEP_DISABLE Disable;

    PAGED_CODE();

    if ((ULONG)Reason >= PoSleepDisableReasonMax ||
        SleepMask == 0 ||
        (SleepMask & ~(PO_REASON_STATE_ALL | PO_REASON_STATE_S0IDLE)) != 0)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Disable = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Disable), POP_SLEEP_TAG);
    if (Disable == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;

    Disable->Reason = Reason;
    Disable->SleepMask = SleepMask;
    ExInterlockedInsertTailList(&PopSleepDisableList, &Disable->Link, &PopSleepDisableLock);

    *Token = Disable;
    return STATUS_SUCCESS;
}

VOID
NTAPI
PoReenableSleepStates(
    _In_ PVOID Token)
{
    PPOP_SLEEP_DISABLE Disable = Token;
    KIRQL OldIrql;

    PAGED_CODE();

    KeAcquireSpinLock(&PopSleepDisableLock, &OldIrql);
    RemoveEntryList(&Disable->Link);
    KeReleaseSpinLock(&PopSleepDisableLock, OldIrql);

    ExFreePoolWithTag(Disable, POP_SLEEP_TAG);
}
