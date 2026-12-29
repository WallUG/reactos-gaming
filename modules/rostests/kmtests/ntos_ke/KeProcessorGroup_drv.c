/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor group enumeration contract of the kernel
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
    ULONG MaximumCount;
    ULONG CurrentProcessor;
    ULONG ReportedProcessor;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeProcessorGroup";

    /* This kernel only knows about one processor group, and it is active. */
    ok_eq_int((INT)KeQueryActiveGroupCount(), 1);
    ok_eq_int((INT)KeQueryMaximumGroupCount(), 1);

    ActiveMask = KeQueryActiveProcessors();
    ActiveCount = KmtCountActiveProcessors(ActiveMask);

    /* The active count of the only group is the count of the active processors. */
    ok(ActiveCount > 0,
       "The kernel reports %lu active processors\n",
       ActiveCount);
    ok_eq_ulong(KeQueryActiveProcessorCountEx(0), ActiveCount);
    ok_eq_ulong(KeQueryActiveProcessorCountEx(0), (ULONG)KeNumberProcessors);

    /* There is no second group, so it has no active processors. */
    ok_eq_ulong(KeQueryActiveProcessorCountEx(1), 0);

    /* Asking for all the groups at once gives the same count, because there
       is only one group. */
    ok_eq_ulong(KeQueryActiveProcessorCountEx(ALL_PROCESSOR_GROUPS), ActiveCount);

    /* The maximum of the only group is the maximum of the kernel, and the
       plain query without groups has to agree with it. */
    MaximumCount = KeQueryMaximumProcessorCount();
    ok_eq_ulong(KeQueryMaximumProcessorCountEx(0), MaximumCount);
    ok_eq_ulong(MaximumCount, (ULONG)MAXIMUM_PROCESSORS);
    ok(MaximumCount >= ActiveCount,
       "The maximum number of processors (%lu) is lower than the active one (%lu)\n",
       MaximumCount,
       ActiveCount);
    ok(MaximumCount >= (ULONG)KeNumberProcessors,
       "The maximum number of processors (%lu) is lower than the number of processors (%lu)\n",
       MaximumCount,
       (ULONG)KeNumberProcessors);

    /* There is no second group, so it has no maximum either. */
    ok_eq_ulong(KeQueryMaximumProcessorCountEx(1), 0);

    /* Asking for all the groups at once gives the same maximum, because
       there is only one group. */
    ok_eq_ulong(KeQueryMaximumProcessorCountEx(ALL_PROCESSOR_GROUPS), MaximumCount);

    /* The affinity of the only group is the mask of the active processors. */
    ok_eq_ulong(KeQueryGroupAffinity(0), ActiveMask);

    /* There is no second group, so it has no affinity. */
    ok_eq_ulong(KeQueryGroupAffinity(1), 0);

    /* The affinity of all the groups at once is not a valid query. */
    ok_eq_ulong(KeQueryGroupAffinity(ALL_PROCESSOR_GROUPS), 0);

    /* The current processor has to be reported with its group and its number. */
    CurrentProcessor = KeGetCurrentPrcb()->Number;
    RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
    ReportedProcessor = KeGetCurrentProcessorNumberEx(&ProcNumber);
    ok_eq_ulong(ReportedProcessor, CurrentProcessor);
    ok_eq_int((INT)ProcNumber.Group, 0);
    ok_eq_int((INT)ProcNumber.Number, (INT)CurrentProcessor);
    ok_eq_int((INT)ProcNumber.Reserved, 0);

    /* The processor number is optional, so a NULL pointer is not an error. */
    ReportedProcessor = KeGetCurrentProcessorNumberEx(NULL);
    ok_eq_ulong(ReportedProcessor, CurrentProcessor);

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
