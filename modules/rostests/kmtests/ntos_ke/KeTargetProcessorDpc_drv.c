/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the targeted DPC contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>
#include <ndk/ketypes.h>

#define NDEBUG
#include <debug.h>

/* A group that does not exist in a kernel that only knows one group. */
#define KMT_INVALID_GROUP 1

/* The number of milliseconds that the test waits for a DPC to run. */
#define KMT_DPC_TIMEOUT_MS 5000

/* The value that is put in the number of the DPC to tell that a call did not
 * touch it at all. */
#define KMT_DPC_NUMBER_SENTINEL 0x1234

/* What the DPC callback tells about the processor it ran on. */
typedef struct _KMT_DPC_STATE
{
    /* The number of the processor that ran the DPC. */
    ULONG Processor;

    /* The number of times that the DPC ran. */
    volatile LONG Calls;

    /* The event that tells the waiting thread that the DPC ran. */
    KEVENT Done;
} KMT_DPC_STATE, *PKMT_DPC_STATE;

/**
 * The routine of the DPC that the test queues.
 *
 * \param Dpc The DPC that is running.
 * \param DeferredContext The state of the test.
 * \param SystemArgument1 Not used.
 * \param SystemArgument2 Not used.
 */
static
VOID
NTAPI
KmtDpcHandler(
    _In_ PRKDPC Dpc,
    _In_ PVOID DeferredContext,
    _In_ PVOID SystemArgument1,
    _In_ PVOID SystemArgument2)
{
    PKMT_DPC_STATE State = (PKMT_DPC_STATE)DeferredContext;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    /* The processor that runs the DPC is the one that was asked for. */
    State->Processor = KeGetCurrentProcessorNumberEx(NULL);
    InterlockedIncrement(&State->Calls);
    KeSetEvent(&State->Done, 0, FALSE);
}

/**
 * Queues the DPC of the test and waits for it to run.
 *
 * \param Dpc The DPC to queue.
 * \param State The state that the callback fills in.
 *
 * \return NTSTATUS The status of the wait, or the status of the queueing.
 */
static
NTSTATUS
KmtRunDpc(
    _In_ PKDPC Dpc,
    _Inout_ PKMT_DPC_STATE State)
{
    LARGE_INTEGER Timeout;
    NTSTATUS Status;

    KeInitializeEvent(&State->Done, NotificationEvent, FALSE);
    State->Calls = 0;
    State->Processor = (ULONG)-1;

    if (!KeInsertQueueDpc(Dpc, NULL, NULL))
    {
        return STATUS_UNSUCCESSFUL;
    }

    /* Five seconds are more than enough for a DPC to run. */
    Timeout.QuadPart = -((LONGLONG)KMT_DPC_TIMEOUT_MS * 10000);

    Status = KeWaitForSingleObject(&State->Done,
                                   Executive,
                                   KernelMode,
                                   FALSE,
                                   &Timeout);

    return Status;
}

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    KMT_DPC_STATE State;
    KDPC Dpc;
    PROCESSOR_NUMBER ProcNumber;
    KAFFINITY ActiveMask;
    ULONG CurrentProcessor;
    ULONG OtherProcessor;
    ULONG InactiveProcessor;
    ULONG Index;
    NTSTATUS Status;
    NTSTATUS SehStatus;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeTargetProcessorDpc";

    ActiveMask = KeQueryActiveProcessors();
    ok(ActiveMask != 0,
       "The kernel reports no active processors\n");

    CurrentProcessor = KeGetCurrentPrcb()->Number;

    /* The processor that is not the one that runs the test, if there is one:
     * a DPC that is directed to another processor has to travel to it. */
    OtherProcessor = (ULONG)-1;

    /* A processor that is not active: it cannot run a DPC. */
    InactiveProcessor = (ULONG)-1;

    for (Index = 0; Index < MAXIMUM_PROCESSORS; Index++)
    {
        if (ActiveMask & ((KAFFINITY)1 << Index))
        {
            if ((Index != CurrentProcessor) && (OtherProcessor == (ULONG)-1))
            {
                OtherProcessor = Index;
            }
        }
        else if (InactiveProcessor == (ULONG)-1)
        {
            InactiveProcessor = Index;
        }
    }

    ok((ActiveMask & ((KAFFINITY)1 << CurrentProcessor)) != 0,
       "The processor %lu that runs the test is not in the active mask\n",
       CurrentProcessor);

    KeInitializeDpc(&Dpc, KmtDpcHandler, &State);

    /* A valid processor number is accepted, and the DPC is directed to it
     * exactly the way the legacy function does it. */
    RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
    ProcNumber.Group = 0;
    ProcNumber.Number = (UCHAR)CurrentProcessor;
    ProcNumber.Reserved = 0;

    Status = KeSetTargetProcessorDpcEx(&Dpc, &ProcNumber);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_int((INT)Dpc.Number, (INT)(CurrentProcessor + MAXIMUM_PROCESSORS));

    /* And the DPC really runs on the processor that was asked for. */
    Status = KmtRunDpc(&Dpc, &State);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_long(State.Calls, 1);
    ok_eq_ulong(State.Processor, CurrentProcessor);

    /* The same happens with a processor that is not the one that runs the
     * test: the DPC has to travel to it. */
    if (!skip(OtherProcessor != (ULONG)-1,
              "There is no other active processor to send the DPC to\n"))
    {
        ProcNumber.Number = (UCHAR)OtherProcessor;

        Status = KeSetTargetProcessorDpcEx(&Dpc, &ProcNumber);
        ok_eq_hex(Status, STATUS_SUCCESS);
        ok_eq_int((INT)Dpc.Number, (INT)(OtherProcessor + MAXIMUM_PROCESSORS));

        Status = KmtRunDpc(&Dpc, &State);
        ok_eq_hex(Status, STATUS_SUCCESS);
        ok_eq_long(State.Calls, 1);
        ok_eq_ulong(State.Processor, OtherProcessor);
    }

    /* The legacy function still directs the DPC to the processor that it is
     * given, and it does not complain about anything. */
    KeSetTargetProcessorDpc(&Dpc, (CCHAR)CurrentProcessor);
    ok_eq_int((INT)Dpc.Number, (INT)(CurrentProcessor + MAXIMUM_PROCESSORS));

    Status = KmtRunDpc(&Dpc, &State);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_long(State.Calls, 1);
    ok_eq_ulong(State.Processor, CurrentProcessor);

    /* The legacy function also reaches the other processor. */
    if (!skip(OtherProcessor != (ULONG)-1,
              "There is no other active processor to send the DPC to\n"))
    {
        KeSetTargetProcessorDpc(&Dpc, (CCHAR)OtherProcessor);
        ok_eq_int((INT)Dpc.Number, (INT)(OtherProcessor + MAXIMUM_PROCESSORS));

        Status = KmtRunDpc(&Dpc, &State);
        ok_eq_hex(Status, STATUS_SUCCESS);
        ok_eq_long(State.Calls, 1);
        ok_eq_ulong(State.Processor, OtherProcessor);
    }

    /* A group that does not exist is rejected without an exception and
     * without an assertion, and the DPC is left exactly as it was. */
    Dpc.Number = KMT_DPC_NUMBER_SENTINEL;
    ProcNumber.Group = KMT_INVALID_GROUP;
    ProcNumber.Number = (UCHAR)CurrentProcessor;

    Status = STATUS_SUCCESS;
    SehStatus = STATUS_SUCCESS;
    _SEH2_TRY
    {
        Status = KeSetTargetProcessorDpcEx(&Dpc, &ProcNumber);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        SehStatus = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    ok_eq_hex(SehStatus, STATUS_SUCCESS);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
    ok_eq_int((INT)Dpc.Number, (INT)KMT_DPC_NUMBER_SENTINEL);

    /* A processor number that is out of range is rejected too. */
    ProcNumber.Group = 0;
    ProcNumber.Number = (UCHAR)MAXIMUM_PROCESSORS;

    Status = KeSetTargetProcessorDpcEx(&Dpc, &ProcNumber);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
    ok_eq_int((INT)Dpc.Number, (INT)KMT_DPC_NUMBER_SENTINEL);

    /* And so is the biggest number that the structure can hold. */
    ProcNumber.Number = 0xFF;

    Status = KeSetTargetProcessorDpcEx(&Dpc, &ProcNumber);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
    ok_eq_int((INT)Dpc.Number, (INT)KMT_DPC_NUMBER_SENTINEL);

    /* A processor that is not active cannot run a DPC, so it is rejected. */
    if (!skip(InactiveProcessor != (ULONG)-1,
              "Every processor of the kernel is active\n"))
    {
        ProcNumber.Number = (UCHAR)InactiveProcessor;

        Status = KeSetTargetProcessorDpcEx(&Dpc, &ProcNumber);
        ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
        ok_eq_int((INT)Dpc.Number, (INT)KMT_DPC_NUMBER_SENTINEL);
    }

    /* A processor number that is not there is rejected. */
    Status = KeSetTargetProcessorDpcEx(&Dpc, NULL);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
    ok_eq_int((INT)Dpc.Number, (INT)KMT_DPC_NUMBER_SENTINEL);

    /* And so is a DPC that is not there. */
    ProcNumber.Group = 0;
    ProcNumber.Number = (UCHAR)CurrentProcessor;

    Status = KeSetTargetProcessorDpcEx(NULL, &ProcNumber);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);

    /* The DPC is left without a target, so that it cannot be mistaken for a
     * DPC that is directed to a processor. */
    Dpc.Number = 0;

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
