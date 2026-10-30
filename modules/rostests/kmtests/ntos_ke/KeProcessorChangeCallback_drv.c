/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor change callback contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

#define NDEBUG
#include <debug.h>

/* The context of the notification has the layout of the SDK level of the API
 * (NTDDI_WS08, which is the same as NTDDI_WIN7), so the processor number is
 * the last member of the structure. The kernel fills that layout even though
 * it is compiled with the SDK level of 5.2. */
C_ASSERT(sizeof(KE_PROCESSOR_CHANGE_NOTIFY_CONTEXT) == 16);
C_ASSERT(FIELD_OFFSET(KE_PROCESSOR_CHANGE_NOTIFY_CONTEXT, ProcNumber) == 12);

/* The number of states that the test can have registered at the same time. */
#define KMT_MAX_STATES 8

/* What the test callback knows about what the kernel told it. */
typedef struct _KMT_PROCESSOR_CHANGE_STATE
{
    /* The number of calls of every kind. */
    ULONG Calls;
    ULONG StartCalls;
    ULONG CompleteCalls;
    ULONG FailureCalls;

    /* The number of calls that there were when the first notification of a
     * processor that is already there arrived. */
    ULONG CallsAtFirstComplete;

    /* The processors that were notified in each round. */
    KAFFINITY StartMask;
    KAFFINITY CompleteMask;
    KAFFINITY FailureMask;

    /* The IRQL at which the callback ran. */
    KIRQL Irql;

    /* The problems that were found. */
    BOOLEAN WrongState;
    BOOLEAN WrongGroup;
    BOOLEAN WrongNumber;
    BOOLEAN WrongNtNumber;
    BOOLEAN WrongStatus;

    /* Whether the callback has to report an error, and in which processor. */
    BOOLEAN Fail;
    ULONG FailProcessor;
} KMT_PROCESSOR_CHANGE_STATE, *PKMT_PROCESSOR_CHANGE_STATE;

/* The states that the test has registered. The callback finds the one that
 * belongs to the context that it receives by comparing the pointers, so an
 * unknown context is never dereferenced. */
static PKMT_PROCESSOR_CHANGE_STATE KmtStates[KMT_MAX_STATES];
static ULONG KmtStateCount;

/* The number of times that the kernel handed a context that is not ours. */
static ULONG KmtUnknownContexts;

/**
 * Counts the bits that are set in an affinity mask.
 *
 * \param Affinity The mask to count.
 *
 * \return The number of processors of the mask.
 */
static
ULONG
KmtCountBits(
    _In_ KAFFINITY Affinity)
{
    ULONG Count = 0;

    while (Affinity != 0)
    {
        Affinity &= Affinity - 1;
        Count++;
    }

    return Count;
}

/**
 * Remembers a state, so that the callback can find it.
 *
 * \param State The state to remember.
 */
static
VOID
KmtAddState(
    _In_ PKMT_PROCESSOR_CHANGE_STATE State)
{
    if (KmtStateCount < KMT_MAX_STATES)
    {
        KmtStates[KmtStateCount++] = State;
    }
}

/**
 * The callback that the test registers.
 *
 * \param CallbackContext The context that the test registered.
 * \param ChangeContext The description of the notification.
 * \param OperationStatus The status of the operation.
 */
static
VOID
NTAPI
KmtProcessorChangeCallback(
    _In_ PVOID CallbackContext,
    _In_ PKE_PROCESSOR_CHANGE_NOTIFY_CONTEXT ChangeContext,
    _Inout_ PNTSTATUS OperationStatus)
{
    PKMT_PROCESSOR_CHANGE_STATE State = NULL;
    ULONG Index;

    for (Index = 0; Index < KmtStateCount; Index++)
    {
        if ((PVOID)KmtStates[Index] == CallbackContext)
        {
            State = KmtStates[Index];
            break;
        }
    }

    if (State == NULL)
    {
        /* The kernel handed a context that is not ours. */
        KmtUnknownContexts++;
        return;
    }

    if (ChangeContext == NULL)
    {
        State->WrongState = TRUE;
        return;
    }

    State->Calls++;
    State->Irql = KeGetCurrentIrql();

    switch (ChangeContext->State)
    {
        case KeProcessorAddStartNotify:
            State->StartCalls++;
            break;

        case KeProcessorAddCompleteNotify:
            if (State->CompleteCalls == 0)
            {
                State->CallsAtFirstComplete = State->Calls;
            }
            State->CompleteCalls++;
            break;

        case KeProcessorAddFailureNotify:
            State->FailureCalls++;
            break;

        default:
            State->WrongState = TRUE;
            break;
    }

    /* There is only one group of processors in this kernel. */
    if (ChangeContext->ProcNumber.Group != 0)
    {
        State->WrongGroup = TRUE;
    }

    /* The number of the processor has to be one that the kernel knows. */
    if (ChangeContext->ProcNumber.Number >= MAXIMUM_PROCESSORS)
    {
        State->WrongNumber = TRUE;
    }
    else
    {
        KAFFINITY Bit = (KAFFINITY)1 << ChangeContext->ProcNumber.Number;

        switch (ChangeContext->State)
        {
            case KeProcessorAddStartNotify:
                State->StartMask |= Bit;
                break;

            case KeProcessorAddCompleteNotify:
                State->CompleteMask |= Bit;
                break;

            case KeProcessorAddFailureNotify:
                State->FailureMask |= Bit;
                break;

            default:
                break;
        }
    }

    /* The system number of the processor and its processor number have to
     * agree: this kernel only has one group, so they are the same. */
    if (ChangeContext->NtNumber != (ULONG)ChangeContext->ProcNumber.Number)
    {
        State->WrongNtNumber = TRUE;
    }

    /* The status is the success one, except in the notifications of a
     * failure, where it is the error that the callback reported. */
    if (ChangeContext->State == KeProcessorAddFailureNotify)
    {
        if (NT_SUCCESS(ChangeContext->Status))
        {
            State->WrongStatus = TRUE;
        }
    }
    else if (!NT_SUCCESS(ChangeContext->Status))
    {
        State->WrongStatus = TRUE;
    }

    /* The callback can report an error while a processor is being added, to
     * tell the kernel that it cannot handle it. */
    if (State->Fail &&
        (ChangeContext->State == KeProcessorAddStartNotify) &&
        ((ULONG)ChangeContext->ProcNumber.Number == State->FailProcessor))
    {
        *OperationStatus = STATUS_INSUFFICIENT_RESOURCES;
    }
}

/**
 * Checks that a callback was notified of every active processor, in the two
 * rounds that the kernel does.
 *
 * \param State The state of the callback.
 * \param ActiveMask The mask of the active processors.
 * \param ActiveCount The number of active processors.
 */
static
VOID
KmtCheckExistingProcessors(
    _In_ PKMT_PROCESSOR_CHANGE_STATE State,
    _In_ KAFFINITY ActiveMask,
    _In_ ULONG ActiveCount)
{
    /* One notification of "being added" and one of "already there" for every
     * active processor. */
    ok_eq_ulong(State->StartCalls, ActiveCount);
    ok_eq_ulong(State->CompleteCalls, ActiveCount);
    ok_eq_ulong(State->FailureCalls, 0);
    ok_eq_ulong(State->Calls, 2 * ActiveCount);

    /* And the processors that were notified are exactly the active ones. */
    ok_eq_ulongptr(State->StartMask, ActiveMask);
    ok_eq_ulongptr(State->CompleteMask, ActiveMask);

    /* All the notifications of "being added" come before the first one of
     * "already there". */
    ok_eq_ulong(State->CallsAtFirstComplete, ActiveCount + 1);

    /* The context of every notification is coherent. */
    ok(!State->WrongState,
       "The kernel notified a state that is not one of the processor change ones\n");
    ok(!State->WrongGroup,
       "The kernel notified a processor of a group that does not exist\n");
    ok(!State->WrongNumber,
       "The kernel notified a processor number that is out of range\n");
    ok(!State->WrongNtNumber,
       "The system number and the processor number of a notification do not agree\n");
    ok(!State->WrongStatus,
       "The kernel notified a status that is not the success one\n");

    /* The callback runs at the IRQL of the caller. */
    ok_eq_int((INT)State->Irql, (INT)KeGetCurrentIrql());
}

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    KMT_PROCESSOR_CHANGE_STATE QuietState;
    KMT_PROCESSOR_CHANGE_STATE ExistingState;
    KMT_PROCESSOR_CHANGE_STATE AfterState;
    KMT_PROCESSOR_CHANGE_STATE FailureState;
    KAFFINITY ActiveMask;
    ULONG ActiveCount;
    ULONG LastProcessor;
    ULONG Index;
    PVOID Handle;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeProcessorChangeCallback";

    ActiveMask = KeQueryActiveProcessors();
    ActiveCount = KmtCountBits(ActiveMask);

    ok(ActiveCount > 0,
       "The kernel reports no active processors\n");

    /* The number of the last active processor. */
    LastProcessor = 0;
    for (Index = 0; Index < MAXIMUM_PROCESSORS; Index++)
    {
        if (ActiveMask & ((KAFFINITY)1 << Index))
        {
            LastProcessor = Index;
        }
    }

    /* A callback without a function cannot be registered. */
    Handle = KeRegisterProcessorChangeCallback(NULL, &QuietState, 0);
    ok_eq_pointer(Handle, NULL);

    /* A callback that is registered without the flag of the existing
     * processors is not called: this kernel has no hot-add. */
    RtlZeroMemory(&QuietState, sizeof(QuietState));
    KmtAddState(&QuietState);

    Handle = KeRegisterProcessorChangeCallback(KmtProcessorChangeCallback,
                                                &QuietState,
                                                0);
    ok(Handle != NULL,
       "The callback could not be registered\n");
    ok_eq_ulong(QuietState.Calls, 0);

    /* A handle that is not ours does not do anything, and it does not fail
     * either: the function cannot report the error. */
    KeDeregisterProcessorChangeCallback(NULL);
    KeDeregisterProcessorChangeCallback((PVOID)&QuietState);
    KeDeregisterProcessorChangeCallback((PVOID)0x12345678);

    /* And the callback that was registered is still there. */
    ok_eq_ulong(QuietState.Calls, 0);

    KeDeregisterProcessorChangeCallback(Handle);

    /* Deregistering the same handle twice is harmless. */
    KeDeregisterProcessorChangeCallback(Handle);

    /* With the flag, the callback is notified of the processors that already
     * exist, in the two rounds that the kernel does. */
    RtlZeroMemory(&ExistingState, sizeof(ExistingState));
    KmtAddState(&ExistingState);

    Handle = KeRegisterProcessorChangeCallback(KmtProcessorChangeCallback,
                                                &ExistingState,
                                                KE_PROCESSOR_CHANGE_ADD_EXISTING);
    ok(Handle != NULL,
       "The callback could not be registered\n");

    KmtCheckExistingProcessors(&ExistingState, ActiveMask, ActiveCount);
    ok_eq_ulong(KmtUnknownContexts, 0);

    /* Once the callback is deregistered, it is not called anymore. */
    KeDeregisterProcessorChangeCallback(Handle);

    RtlZeroMemory(&AfterState, sizeof(AfterState));
    KmtAddState(&AfterState);

    Handle = KeRegisterProcessorChangeCallback(KmtProcessorChangeCallback,
                                                &AfterState,
                                                KE_PROCESSOR_CHANGE_ADD_EXISTING);
    ok(Handle != NULL,
       "The callback could not be registered\n");

    KmtCheckExistingProcessors(&AfterState, ActiveMask, ActiveCount);

    /* The callback that was deregistered was not called by this registration. */
    ok_eq_ulong(ExistingState.Calls, 2 * ActiveCount);

    KeDeregisterProcessorChangeCallback(Handle);

    /* A callback that reports an error while a processor is being added stops
     * the notification: the processors that were already notified are told
     * that the addition failed, and the one that failed is not notified
     * again. */
    RtlZeroMemory(&FailureState, sizeof(FailureState));
    KmtAddState(&FailureState);
    FailureState.Fail = TRUE;
    FailureState.FailProcessor = LastProcessor;

    Handle = KeRegisterProcessorChangeCallback(KmtProcessorChangeCallback,
                                                &FailureState,
                                                KE_PROCESSOR_CHANGE_ADD_EXISTING);
    ok(Handle != NULL,
       "The callback could not be registered\n");

    ok_eq_ulong(FailureState.StartCalls, ActiveCount);
    ok_eq_ulong(FailureState.CompleteCalls, 0);
    ok_eq_ulong(FailureState.FailureCalls, ActiveCount - 1);
    ok_eq_ulongptr(FailureState.FailureMask,
                   ActiveMask & ~((KAFFINITY)1 << LastProcessor));

    KeDeregisterProcessorChangeCallback(Handle);

    ok_eq_ulong(KmtUnknownContexts, 0);

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
