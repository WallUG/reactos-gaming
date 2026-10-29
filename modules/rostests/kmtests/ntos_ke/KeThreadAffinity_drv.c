/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the thread affinity contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>
#include <ndk/ketypes.h>

#define NDEBUG
#include <debug.h>

/* Value that is put in the previous affinity to tell that the call did not
 * touch it at all. */
#define KMT_AFFINITY_SENTINEL 0xDEADBEEF

/* A group that does not exist in a kernel that only knows one group. */
#define KMT_INVALID_GROUP 1

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    GROUP_AFFINITY GroupAffinity;
    GROUP_AFFINITY PreviousAffinity;
    GROUP_AFFINITY SecondAffinity;
    KAFFINITY ActiveMask;
    KAFFINITY PreviousMask;
    KAFFINITY CurrentMask;
    ULONG CurrentProcessor;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeThreadAffinity";

    ActiveMask = KeQueryActiveProcessors();
    ok(ActiveMask != 0,
       "The kernel reports no active processors\n");

    /* The affinity of the thread is not read from the thread structure: the
       layout that the driver sees is not the layout that the kernel uses, so
       every offset from the affinity fields on is different. The state is
       observed through the value that the calls return and through the
       previous affinity that the caller owns. */

    /* Setting the system affinity to the mask of the active processors gives
       the previous affinity of the thread back to the caller. */
    PreviousMask = KeSetSystemAffinityThreadEx(ActiveMask);
    ok(PreviousMask != 0,
       "The thread had no affinity before the call\n");
    ok((PreviousMask & ActiveMask) != 0,
       "The previous affinity (%lu) is not part of the active processors (%lu)\n",
       PreviousMask,
       ActiveMask);

    /* Setting the very same mask again returns the mask that the first call
       set, and that proves that the first call really changed the effective
       affinity of the thread. */
    CurrentMask = KeSetSystemAffinityThreadEx(ActiveMask);
    ok_eq_ulong(CurrentMask, ActiveMask);

    /* The thread is still alive and it still runs on a valid processor. */
    CurrentProcessor = KeGetCurrentPrcb()->Number;
    ok(CurrentProcessor < (ULONG)KeNumberProcessors,
       "The processor %lu that runs the test does not exist\n",
       CurrentProcessor);
    ok((ActiveMask & ((KAFFINITY)1 << CurrentProcessor)) != 0,
       "The processor %lu that runs the test is not in the active mask\n",
       CurrentProcessor);

    /* Reverting with the mask that was saved gives the thread back the
       affinity it had before the system affinity was set. */
    KeRevertToUserAffinityThreadEx(PreviousMask);

    /* The group variant fills the previous affinity that the caller passes
       in: the mask of the affinity that the thread had and the group zero,
       because this kernel only knows one group. */
    RtlZeroMemory(&GroupAffinity, sizeof(GroupAffinity));
    GroupAffinity.Mask = ActiveMask;
    GroupAffinity.Group = 0;

    RtlZeroMemory(&PreviousAffinity, sizeof(PreviousAffinity));
    PreviousAffinity.Mask = KMT_AFFINITY_SENTINEL;
    PreviousAffinity.Group = 0xFFFF;

    KeSetSystemGroupAffinityThread(&GroupAffinity, &PreviousAffinity);

    ok(PreviousAffinity.Mask != KMT_AFFINITY_SENTINEL,
       "The previous affinity was not filled by the kernel\n");
    ok(PreviousAffinity.Mask != 0,
       "The previous affinity was filled with an empty mask\n");
    ok((PreviousAffinity.Mask & ActiveMask) != 0,
       "The previous affinity (%lu) is not part of the active processors (%lu)\n",
       PreviousAffinity.Mask,
       ActiveMask);
    ok_eq_ulong(PreviousAffinity.Mask, PreviousMask);
    ok_eq_int((INT)PreviousAffinity.Group, 0);
    ok_eq_int((INT)PreviousAffinity.Reserved[0], 0);
    ok_eq_int((INT)PreviousAffinity.Reserved[1], 0);
    ok_eq_int((INT)PreviousAffinity.Reserved[2], 0);

    /* Setting the group affinity again returns the mask that the first call
       set, and that proves that the first call really changed the effective
       affinity of the thread. */
    RtlZeroMemory(&SecondAffinity, sizeof(SecondAffinity));
    KeSetSystemGroupAffinityThread(&GroupAffinity, &SecondAffinity);
    ok_eq_ulong(SecondAffinity.Mask, ActiveMask);
    ok_eq_int((INT)SecondAffinity.Group, 0);

    /* The revert accepts the previous affinity that the caller owns. */
    KeRevertToUserGroupAffinityThread(&PreviousAffinity);

    /* After the revert the thread has the affinity it had before, and that is
       what the next call reports as the previous affinity. */
    CurrentMask = KeSetSystemAffinityThreadEx(ActiveMask);
    ok_eq_ulong(CurrentMask, PreviousMask);
    KeRevertToUserAffinityThreadEx(PreviousMask);

    /* A group other than zero does not exist in this kernel, so the call is
       rejected and it does not change anything at all: the previous affinity
       is left exactly as the caller left it. The rejection does not depend on
       an assertion, it is a plain check. */
    GroupAffinity.Group = KMT_INVALID_GROUP;
    PreviousAffinity.Mask = KMT_AFFINITY_SENTINEL;
    PreviousAffinity.Group = 0xFFFF;

    KeSetSystemGroupAffinityThread(&GroupAffinity, &PreviousAffinity);

    ok_eq_hex(PreviousAffinity.Mask, KMT_AFFINITY_SENTINEL);
    ok_eq_int((INT)PreviousAffinity.Group, 0xFFFF);

    /* The same happens with the revert: a group that does not exist is
       rejected and the thread keeps its affinity. */
    KeRevertToUserGroupAffinityThread(&PreviousAffinity);

    /* The thread survived the whole cycle and it still runs on a valid
       processor. */
    CurrentProcessor = KeGetCurrentPrcb()->Number;
    ok(CurrentProcessor < (ULONG)KeNumberProcessors,
       "The processor %lu that runs the test does not exist\n",
       CurrentProcessor);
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
