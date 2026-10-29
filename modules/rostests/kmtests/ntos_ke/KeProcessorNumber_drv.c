/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor numbering contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>
#include <ndk/ketypes.h>

#define NDEBUG
#include <debug.h>

static
ULONG
KmtCountActiveProcessors(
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

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    PROCESSOR_NUMBER ProcNumber;
    KAFFINITY ActiveMask;
    ULONG ActiveCount;
    ULONG CurrentProcessor;
    ULONG Index;
    NTSTATUS Status;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeProcessorNumber";

    ActiveMask = KeQueryActiveProcessors();
    ActiveCount = KmtCountActiveProcessors(ActiveMask);

    ok(ActiveCount > 0,
       "The kernel reports %lu active processors\n",
       ActiveCount);
    ok_eq_ulong(ActiveCount, (ULONG)KeNumberProcessors);

    /* Every active processor has to be reachable by its index, and the
       number it gets has to lead back to the same index. */
    for (Index = 0; Index < ActiveCount; Index++)
    {
        RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
        Status = KeGetProcessorNumberFromIndex(Index, &ProcNumber);
        ok_eq_hex(Status, STATUS_SUCCESS);
        ok_eq_int((INT)ProcNumber.Group, 0);
        ok_eq_int((INT)ProcNumber.Number, (INT)Index);
        ok_eq_int((INT)ProcNumber.Reserved, 0);
        ok_eq_ulong(KeGetProcessorIndexFromNumber(&ProcNumber), Index);
    }

    /* An index out of range is an error, and it must not invent a number. */
    RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
    Status = KeGetProcessorNumberFromIndex(ActiveCount, &ProcNumber);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);

    Status = KeGetProcessorNumberFromIndex(MAXIMUM_PROCESSORS, &ProcNumber);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);

    /* There are no processor groups in this kernel, so any other group is
       an invalid number. */
    ProcNumber.Group = 1;
    ProcNumber.Number = 0;
    ProcNumber.Reserved = 0;
    ok_eq_ulong(KeGetProcessorIndexFromNumber(&ProcNumber), MAXIMUM_PROCESSORS);

    /* A number that is not an active processor is invalid too. */
    ProcNumber.Group = 0;
    ProcNumber.Number = (UCHAR)ActiveCount;
    ProcNumber.Reserved = 0;
    ok_eq_ulong(KeGetProcessorIndexFromNumber(&ProcNumber), MAXIMUM_PROCESSORS);

    /* The processor that runs this test has to be one of the valid ones. */
    CurrentProcessor = KeGetCurrentPrcb()->Number;
    ProcNumber.Group = 0;
    ProcNumber.Number = (UCHAR)CurrentProcessor;
    ProcNumber.Reserved = 0;
    ok_eq_ulong(KeGetProcessorIndexFromNumber(&ProcNumber), CurrentProcessor);
    ok((ActiveMask & ((KAFFINITY)1 << CurrentProcessor)) != 0,
       "The processor %lu that runs the test is not in the active mask\n",
       CurrentProcessor);

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
