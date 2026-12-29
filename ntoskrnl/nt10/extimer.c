/*
 * PROJECT:     ReactOS Gaming Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Timers a driver keeps to itself (NT 6.3)
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *
 * The EX_TIMER half of ntos/ex/extimer.c of LiberNT. The clock of this kernel
 * has no one-shot deadlines, so a high-resolution timer asks for the finest
 * clock interrupt for as long as it exists.
 */

#include <ntifs.h>
#include <nt10ddk.h>
#define NDEBUG
#include <debug.h>

/* PRIVATE DATA ***************************************************************/

#define EXP_TIMER_TAG 'emiT'
#define EXP_TIMER_RESOLUTION 10000

/*
 * A timer a driver allocates for itself. It is not an object anybody can name,
 * so the kernel keeps whatever it needs of its own here.
 */
typedef struct _EX_TIMER
{
    KTIMER KeTimer;
    KDPC Dpc;
    PEXT_CALLBACK Callback;
    PVOID CallbackContext;
    PEXT_DELETE_CALLBACK DeleteCallback;
    PVOID DeleteContext;
    ULONG Attributes;
    KSPIN_LOCK Lock;
    BOOLEAN Disabled;
    BOOLEAN DeleteAfterExpiry;
    BOOLEAN DeleteQueued;
    BOOLEAN ExpiredWhileDisabled;
    BOOLEAN EverSet;
    BOOLEAN MayHaveExpired;
    WORK_QUEUE_ITEM DeleteWorkItem;
    BOOLEAN HighResolutionSet;
    LONGLONG Period;
    ULONGLONG ScheduledTime;
    BOOLEAN ResolutionRaised;
} EX_TIMER;

/* PRIVATE FUNCTIONS **********************************************************/

/*
 * A high-resolution timer is due again a whole period, in hundreds of
 * nanoseconds, after the moment it was last due; periods that went by while the
 * system was busy are skipped rather than delivered late. Called with the
 * timer's lock held.
 */
static
VOID
ExpRearmHighResolutionTimer(
    _Inout_ PEX_TIMER Timer)
{
    LARGE_INTEGER Due;
    ULONGLONG Now;

    ASSERT(Timer->Period > 0);

    Now = KeQueryInterruptTime();
    Timer->ScheduledTime += (ULONGLONG)Timer->Period;
    if (Timer->ScheduledTime <= Now)
    {
        Timer->ScheduledTime += ((Now - Timer->ScheduledTime) / (ULONGLONG)Timer->Period + 1) *
                                (ULONGLONG)Timer->Period;
    }

    Due.QuadPart = -(LONGLONG)(Timer->ScheduledTime - Now);
    KeSetTimerEx(&Timer->KeTimer, Due, 0, &Timer->Dpc);
}

/*
 * A setting that replaced a pending one left nothing behind; any other may
 * have gone off, so its callback can still be queued or running. Called with
 * the timer's lock held.
 */
static
VOID
ExpNoteTimerSetting(
    _Inout_ PEX_TIMER Timer,
    _In_ BOOLEAN ReplacedPending,
    _In_ LONGLONG Period)
{
    if (Period != 0 || (Timer->EverSet && !ReplacedPending))
        Timer->MayHaveExpired = TRUE;
    Timer->EverSet = TRUE;
}

/* The object goes first, then the driver hears about it (WDK, ExTimerDeleteCallback) */
static
VOID
ExpFinishTimerDelete(
    _In_ PEX_TIMER Timer)
{
    PEXT_DELETE_CALLBACK DeleteCallback = Timer->DeleteCallback;
    PVOID DeleteContext = Timer->DeleteContext;

    ASSERT(Timer->Disabled);
    ASSERT(!Timer->KeTimer.Header.Inserted);

    if (Timer->ResolutionRaised)
        ExSetTimerResolution(0, FALSE);

    ExFreePoolWithTag(Timer, EXP_TIMER_TAG);

    if (DeleteCallback != NULL)
        DeleteCallback(DeleteContext);
}

static
VOID
NTAPI
ExpDeleteTimerWorker(
    _In_ PVOID Context)
{
    PEX_TIMER Timer = Context;

    ASSERT(Timer->Disabled && Timer->DeleteQueued);
    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    /* Taking the timer table's lock puts an expiry the clock is still handing out ahead of the flush */
    KeCancelTimer(&Timer->KeTimer);

    /* An expiry already under way, or the callback that asked for the deletion, finishes first */
    KeFlushQueuedDpcs();
    ExpFinishTimerDelete(Timer);
}

static
VOID
ExpQueueTimerDelete(
    _In_ PEX_TIMER Timer)
{
    ExInitializeWorkItem(&Timer->DeleteWorkItem, ExpDeleteTimerWorker, Timer);
    ExQueueWorkItem(&Timer->DeleteWorkItem, DelayedWorkQueue);
}

static
VOID
NTAPI
ExpExTimerDpcRoutine(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2)
{
    PEX_TIMER Timer = DeferredContext;
    BOOLEAN Call = TRUE;
    BOOLEAN Delete = FALSE;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    ASSERT(KeGetCurrentIrql() == DISPATCH_LEVEL);

    KeAcquireSpinLockAtDpcLevel(&Timer->Lock);

    /* A timer that was being deleted goes off at most once more (WDK, Deleting a System-Allocated Timer Object) */
    if (Timer->Disabled)
    {
        /* A one-shot timer still on the table was set again after the expiry this routine is for */
        if ((Timer->KeTimer.Period != 0) || !Timer->KeTimer.Header.Inserted)
        {
            Call = !Timer->ExpiredWhileDisabled;
            Timer->ExpiredWhileDisabled = TRUE;
        }
    }
    else if ((Timer->Attributes & EX_TIMER_HIGH_RESOLUTION) &&
             Timer->HighResolutionSet && !Timer->KeTimer.Header.Inserted)
    {
        /* A timer set again since it went off keeps the setting it was given */
        if (Timer->Period != 0)
        {
            ExpRearmHighResolutionTimer(Timer);
        }
        else
        {
            Timer->HighResolutionSet = FALSE;
        }
    }

    KeReleaseSpinLockFromDpcLevel(&Timer->Lock);

    if (Call && Timer->Callback != NULL)
    {
        Timer->Callback((PEX_TIMER)Timer, Timer->CallbackContext);
    }

    KeAcquireSpinLockAtDpcLevel(&Timer->Lock);
    if (Timer->ExpiredWhileDisabled && Timer->DeleteAfterExpiry && !Timer->DeleteQueued)
    {
        KeCancelTimer(&Timer->KeTimer);
        Timer->DeleteQueued = TRUE;
        Delete = TRUE;
    }
    KeReleaseSpinLockFromDpcLevel(&Timer->Lock);

    if (Delete)
        ExpQueueTimerDelete(Timer);
}

PEX_TIMER
NTAPI
ExAllocateTimer(
    _In_opt_ PEXT_CALLBACK Callback,
    _In_opt_ PVOID CallbackContext,
    _In_ ULONG Attributes)
{
    PEX_TIMER Timer;

    Timer = ExAllocatePoolWithTag(NonPagedPool,
                                  sizeof(EX_TIMER),
                                  EXP_TIMER_TAG);
    if (Timer == NULL)
    {
        return NULL;
    }

    RtlZeroMemory(Timer, sizeof(EX_TIMER));

    Timer->Callback = Callback;
    Timer->CallbackContext = CallbackContext;
    Timer->Attributes = Attributes;
    KeInitializeSpinLock(&Timer->Lock);

    KeInitializeTimerEx(&Timer->KeTimer,
                        (Attributes & EX_TIMER_NOTIFICATION) ?
                        NotificationTimer : SynchronizationTimer);
    KeInitializeDpc(&Timer->Dpc, ExpExTimerDpcRoutine, Timer);

    /* The clock can only be reprogrammed at PASSIVE_LEVEL */
    if ((Attributes & EX_TIMER_HIGH_RESOLUTION) && (KeGetCurrentIrql() == PASSIVE_LEVEL))
    {
        ExSetTimerResolution(EXP_TIMER_RESOLUTION, TRUE);
        Timer->ResolutionRaised = TRUE;
    }

    return Timer;
}

BOOLEAN
NTAPI
ExSetTimer(
    _In_ PEX_TIMER Timer,
    _In_ LONGLONG DueTime,
    _In_ LONGLONG Period,
    _In_opt_ PEXT_SET_PARAMETERS Parameters)
{
    LARGE_INTEGER Due;
    LONG Interval;
    BOOLEAN WasSet;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(Parameters);

    Due.QuadPart = DueTime;

    KeAcquireSpinLock(&Timer->Lock, &OldIrql);

    /* A timer being deleted takes no more settings (WDK, Deleting a System-Allocated Timer Object) */
    if (Timer->Disabled)
    {
        KeReleaseSpinLock(&Timer->Lock, OldIrql);
        return FALSE;
    }

    /* The period of a high-resolution timer is kept to the hundred nanoseconds it is given in (WDK, High-resolution timers) */
    if (Timer->Attributes & EX_TIMER_HIGH_RESOLUTION)
    {
        WasSet = KeSetTimerEx(&Timer->KeTimer, Due, 0, &Timer->Dpc);
        ExpNoteTimerSetting(Timer, WasSet, Period);
        Timer->Period = Period;
        Timer->ScheduledTime = Timer->KeTimer.DueTime.QuadPart;
        Timer->HighResolutionSet = TRUE;

        KeReleaseSpinLock(&Timer->Lock, OldIrql);
        return WasSet;
    }

    /*
     * The period is given in the same units as the due time, but the kernel's
     * own timers count their period in milliseconds.
     */
    Interval = (LONG)(Period / 10000);

    WasSet = KeSetTimerEx(&Timer->KeTimer, Due, Interval, &Timer->Dpc);
    ExpNoteTimerSetting(Timer, WasSet, Period);

    KeReleaseSpinLock(&Timer->Lock, OldIrql);
    return WasSet;
}

BOOLEAN
NTAPI
ExCancelTimer(
    _Inout_ PEX_TIMER Timer,
    _In_opt_ PEXT_CANCEL_PARAMETERS Parameters)
{
    BOOLEAN WasSet;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(Parameters);

    KeAcquireSpinLock(&Timer->Lock, &OldIrql);

    if (Timer->Disabled)
    {
        KeReleaseSpinLock(&Timer->Lock, OldIrql);
        return FALSE;
    }

    WasSet = KeCancelTimer(&Timer->KeTimer);
    if (Timer->Attributes & EX_TIMER_HIGH_RESOLUTION)
    {
        Timer->HighResolutionSet = FALSE;
    }

    KeReleaseSpinLock(&Timer->Lock, OldIrql);
    return WasSet;
}

/* A timer still set goes off first unless cancelled; without Wait a worker frees it once no routine can run */
BOOLEAN
NTAPI
ExDeleteTimer(
    _In_ PEX_TIMER Timer,
    _In_ BOOLEAN Cancel,
    _In_ BOOLEAN Wait,
    _In_opt_ PEXT_DELETE_PARAMETERS Parameters)
{
    BOOLEAN WasSet = FALSE;
    BOOLEAN CallbackPossible;
    KIRQL OldIrql;

    ASSERT(KeGetCurrentIrql() <= (Wait ? APC_LEVEL : DISPATCH_LEVEL));
    ASSERT(Cancel || !Wait);

    /* FIXME: Windows stops the machine when Wait comes without Cancel; the stop code is not documented, so the timer is cancelled instead */
    if (Wait)
        Cancel = TRUE;

    KeAcquireSpinLock(&Timer->Lock, &OldIrql);

    if (Timer->Disabled)
    {
        KeReleaseSpinLock(&Timer->Lock, OldIrql);
        return FALSE;
    }

    Timer->Disabled = TRUE;
    if (Parameters != NULL)
    {
        Timer->DeleteCallback = Parameters->DeleteCallback;
        Timer->DeleteContext = Parameters->DeleteContext;
    }

    if (Cancel)
        WasSet = KeCancelTimer(&Timer->KeTimer);

    /* A periodic timer is off the table for a moment each time the clock puts it back */
    if (Timer->KeTimer.Header.Inserted || (Timer->KeTimer.Period != 0))
    {
        Timer->DeleteAfterExpiry = TRUE;
        KeReleaseSpinLock(&Timer->Lock, OldIrql);
        return FALSE;
    }

    Timer->HighResolutionSet = FALSE;
    Timer->DeleteQueued = !Wait;
    CallbackPossible = Timer->EverSet && (!WasSet || Timer->MayHaveExpired);

    KeReleaseSpinLock(&Timer->Lock, OldIrql);

    if (!Wait)
    {
        ExpQueueTimerDelete(Timer);
        return WasSet;
    }

    /* A timer taken off the table before any of its settings went off never queued its DPC */
    if (CallbackPossible)
        KeFlushQueuedDpcs();
    ExpFinishTimerDelete(Timer);
    return WasSet;
}

/* EOF */
