/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor node contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>
#include <ndk/ketypes.h>

#define NDEBUG
#include <debug.h>

/* Value that is put in the affinity to tell that the call did not touch it at
 * all. */
#define KMT_NODE_SENTINEL 0xDEADBEEF

/* The same, for the count, which is a USHORT and does not fit the other one. */
#define KMT_COUNT_SENTINEL 0xBEEF

/* A node that does not exist in a kernel that only knows one node. */
#define KMT_INVALID_NODE 1

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    GROUP_AFFINITY NodeAffinity;
    KAFFINITY ActiveMask;
    ULONG ActiveCount;
    ULONG CurrentProcessor;
    USHORT NodeCount;
    USHORT MaximumCount;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeProcessorNode";

    ActiveMask = KeQueryActiveProcessors();
    ok(ActiveMask != 0,
       "The kernel reports no active processors\n");

    /* This kernel only knows about one node, so the highest one is the zero
       and the current processor is always in it. */
    ok_eq_int((INT)KeQueryHighestNodeNumber(), 0);
    ok_eq_int((INT)KeGetCurrentNodeNumber(), 0);

    /* The only node holds every active processor, so its affinity is the mask
       of the active processors and it is in the group zero. */
    RtlZeroMemory(&NodeAffinity, sizeof(NodeAffinity));
    NodeCount = KMT_COUNT_SENTINEL;

    KeQueryNodeActiveAffinity(0, &NodeAffinity, &NodeCount);

    ok_eq_ulong(NodeAffinity.Mask, ActiveMask);
    ok_eq_int((INT)NodeAffinity.Group, 0);
    ok_eq_int((INT)NodeAffinity.Reserved[0], 0);
    ok_eq_int((INT)NodeAffinity.Reserved[1], 0);
    ok_eq_int((INT)NodeAffinity.Reserved[2], 0);

    /* The count is the number of active processors, and it agrees with the
       count that the group family reports. */
    ActiveCount = KeQueryActiveProcessorCountEx(0);
    ok_eq_int((INT)NodeCount, (INT)ActiveCount);
    ok_eq_ulong(ActiveCount, (ULONG)KeNumberProcessors);

    /* The processor that runs the test is one of the active processors of the
       node. */
    CurrentProcessor = KeGetCurrentPrcb()->Number;
    ok(CurrentProcessor < (ULONG)KeNumberProcessors,
       "The processor %lu that runs the test does not exist\n",
       CurrentProcessor);
    ok((NodeAffinity.Mask & ((KAFFINITY)1 << CurrentProcessor)) != 0,
       "The processor %lu that runs the test is not in the affinity of the node\n",
       CurrentProcessor);

    /* Both output parameters are optional, so a NULL pointer is not an error
       and the other one is still filled. */
    RtlZeroMemory(&NodeAffinity, sizeof(NodeAffinity));
    NodeCount = KMT_COUNT_SENTINEL;

    KeQueryNodeActiveAffinity(0, NULL, &NodeCount);
    ok_eq_int((INT)NodeCount, (INT)ActiveCount);

    KeQueryNodeActiveAffinity(0, &NodeAffinity, NULL);
    ok_eq_ulong(NodeAffinity.Mask, ActiveMask);
    ok_eq_int((INT)NodeAffinity.Group, 0);

    KeQueryNodeActiveAffinity(0, NULL, NULL);

    /* The maximum of the only node is the maximum of the kernel, and it agrees
       with the maximum that the group family reports. The maximum is the
       capacity of the node, not the number of active processors. */
    MaximumCount = KeQueryNodeMaximumProcessorCount(0);
    ok_eq_int((INT)MaximumCount, (INT)KeQueryMaximumProcessorCountEx(0));
    ok_eq_int((INT)MaximumCount, (INT)MAXIMUM_PROCESSORS);
    ok(MaximumCount >= ActiveCount,
       "The maximum number of processors of the node (%u) is lower than the active one (%lu)\n",
       MaximumCount,
       ActiveCount);

    /* There is no second node, so it has no maximum either. */
    ok_eq_int((INT)KeQueryNodeMaximumProcessorCount(KMT_INVALID_NODE), 0);

    /* A node that does not exist is rejected and it does not change anything
       at all: the affinity and the count are left exactly as the caller left
       them. The rejection does not depend on an assertion, it is a plain
       check. */
    RtlZeroMemory(&NodeAffinity, sizeof(NodeAffinity));
    NodeAffinity.Mask = KMT_NODE_SENTINEL;
    NodeAffinity.Group = 0xFFFF;
    NodeCount = KMT_COUNT_SENTINEL;

    KeQueryNodeActiveAffinity(KMT_INVALID_NODE, &NodeAffinity, &NodeCount);

    ok_eq_hex(NodeAffinity.Mask, KMT_NODE_SENTINEL);
    ok_eq_int((INT)NodeAffinity.Group, 0xFFFF);
    ok_eq_hex((ULONG)NodeCount, KMT_COUNT_SENTINEL);

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
