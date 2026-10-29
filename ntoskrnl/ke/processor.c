/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Portable processor related routines
 * COPYRIGHT:   Copyright 2025 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* GLOBALS *******************************************************************/

KAFFINITY KeActiveProcessors = 0;

/* Number of processors */
CCHAR KeNumberProcessors = 0;

/* Theoretical maximum number of processors that can be handled.
 * Set once at run-time. Returned by KeQueryMaximumProcessorCount() and
 * KeQueryMaximumProcessorCountEx(). It is defined in every build, not only
 * in the multiprocessor one, because the queries that report it are part of
 * the kernel interface of every configuration. */
ULONG KeMaximumProcessors = MAXIMUM_PROCESSORS;

#ifdef CONFIG_SMP

/* Maximum number of logical processors that can be started
 * (including dynamically) at run-time. If 0: do not perform checks. */
ULONG KeNumprocSpecified = 0;

/* Maximum number of logical processors that can be started
 * at boot-time. If 0: do not perform checks. */
ULONG KeBootprocSpecified = 0;

#endif // CONFIG_SMP

/* FUNCTIONS *****************************************************************/

KAFFINITY
NTAPI
KeQueryActiveProcessors(VOID)
{
    return KeActiveProcessors;
}

/**
 * Counts the processors that are currently active.
 *
 * \return The number of bits set in the affinity mask of the active processors.
 */
static
ULONG
KiCountActiveProcessors(VOID)
{
    KAFFINITY Affinity = KeActiveProcessors;
    ULONG Count = 0;

    while (Affinity != 0)
    {
        Affinity &= Affinity - 1;
        Count++;
    }

    return Count;
}

/**
 * Retrieves the number of the processor with the given index.
 *
 * \param ProcIndex Index of the processor.
 * \param ProcNumber Pointer to a PROCESSOR_NUMBER structure that receives the processor number.
 *
 * \return NTSTATUS STATUS_SUCCESS or STATUS_INVALID_PARAMETER.
 */
NTSTATUS
NTAPI
KeGetProcessorNumberFromIndex(
    _In_ ULONG ProcIndex,
    _Out_ PPROCESSOR_NUMBER ProcNumber)
{
    if (ProcIndex >= KiCountActiveProcessors())
    {
        return STATUS_INVALID_PARAMETER;
    }

    ProcNumber->Group = 0;
    ProcNumber->Number = (UCHAR)ProcIndex;
    ProcNumber->Reserved = 0;

    return STATUS_SUCCESS;
}

/**
 * Retrieves the index of the processor with the given number.
 *
 * \param ProcNumber Pointer to a PROCESSOR_NUMBER structure with the processor number.
 *
 * \return The index of the processor, or MAXIMUM_PROCESSORS if the number is not valid.
 */
ULONG
NTAPI
KeGetProcessorIndexFromNumber(
    _In_ PPROCESSOR_NUMBER ProcNumber)
{
    if ((ProcNumber->Group != 0) ||
        (ProcNumber->Number >= KiCountActiveProcessors()))
    {
        return MAXIMUM_PROCESSORS;
    }

    return ProcNumber->Number;
}

/**
 * Retrieves the number of processor groups that are currently active.
 *
 * \return The number of active groups. This kernel only knows about one group.
 */
USHORT
NTAPI
KeQueryActiveGroupCount(VOID)
{
    return 1;
}

/**
 * Retrieves the maximum number of processor groups supported by the system.
 *
 * \return The maximum number of groups. This kernel only knows about one group.
 */
USHORT
NTAPI
KeQueryMaximumGroupCount(VOID)
{
    return 1;
}

/**
 * Retrieves the number of active processors in a group.
 *
 * \param GroupNumber The group to query, or ALL_PROCESSOR_GROUPS for all of them.
 *
 * \return The number of active processors in the group, or 0 if the group does not exist.
 */
ULONG
NTAPI
KeQueryActiveProcessorCountEx(
    _In_ USHORT GroupNumber)
{
    if ((GroupNumber != 0) && (GroupNumber != ALL_PROCESSOR_GROUPS))
    {
        return 0;
    }

    return KiCountActiveProcessors();
}

/**
 * Retrieves the maximum number of processors supported by a group.
 *
 * \param GroupNumber The group to query, or ALL_PROCESSOR_GROUPS for all of them.
 *
 * \return The maximum number of processors in the group, or 0 if the group does not exist.
 */
ULONG
NTAPI
KeQueryMaximumProcessorCountEx(
    _In_ USHORT GroupNumber)
{
    if ((GroupNumber != 0) && (GroupNumber != ALL_PROCESSOR_GROUPS))
    {
        return 0;
    }

    return KeMaximumProcessors;
}

/**
 * Retrieves the affinity mask of the active processors of a group.
 *
 * \param GroupNumber The group to query.
 *
 * \return The affinity mask of the group, or 0 if the group does not exist.
 *         ALL_PROCESSOR_GROUPS is not a valid group here.
 */
KAFFINITY
NTAPI
KeQueryGroupAffinity(
    _In_ USHORT GroupNumber)
{
    if (GroupNumber != 0)
    {
        return 0;
    }

    return KeActiveProcessors;
}

/**
 * Retrieves the number of the current processor.
 *
 * \param ProcNumber Optional pointer to a PROCESSOR_NUMBER structure that
 *                   receives the processor number.
 *
 * \return The number of the current processor within its group.
 */
ULONG
NTAPI
KeGetCurrentProcessorNumberEx(
    _Out_opt_ PPROCESSOR_NUMBER ProcNumber)
{
    ULONG ProcessorNumber = KeGetCurrentPrcb()->Number;

    if (ProcNumber != NULL)
    {
        ProcNumber->Group = 0;
        ProcNumber->Number = (UCHAR)ProcessorNumber;
        ProcNumber->Reserved = 0;
    }

    return ProcessorNumber;
}

/**
 * Retrieves the maximum number of processors supported by the system.
 *
 * \return The maximum number of processors.
 */
ULONG
NTAPI
KeQueryMaximumProcessorCount(VOID)
{
    return KeMaximumProcessors;
}

/**
 * Retrieves the number of the highest processor node.
 *
 * \return The number of the highest node. This kernel only knows about one node.
 */
USHORT
NTAPI
KeQueryHighestNodeNumber(VOID)
{
    return 0;
}

/**
 * Retrieves the number of the node the current processor belongs to.
 *
 * \return The number of the current node. This kernel only knows about one node.
 */
USHORT
NTAPI
KeGetCurrentNodeNumber(VOID)
{
    return 0;
}

/**
 * Retrieves the maximum number of processors supported by a node.
 *
 * \param NodeNumber The node to query.
 *
 * \return The maximum number of processors in the node, or 0 if the node does not exist.
 */
USHORT
NTAPI
KeQueryNodeMaximumProcessorCount(
    _In_ USHORT NodeNumber)
{
    if (NodeNumber != 0)
    {
        return 0;
    }

    return (USHORT)KeMaximumProcessors;
}

/**
 * Retrieves the affinity mask of the active processors of a node.
 *
 * A node that does not exist is rejected without doing anything at all: the
 * affinity and the count are left exactly as the caller left them.
 *
 * \param NodeNumber The node to query.
 * \param Affinity Optional pointer to a GROUP_AFFINITY structure that receives
 *                 the affinity of the active processors of the node.
 * \param Count Optional pointer to the number of active processors of the node.
 */
VOID
NTAPI
KeQueryNodeActiveAffinity(
    _In_ USHORT NodeNumber,
    _Out_opt_ PGROUP_AFFINITY Affinity,
    _Out_opt_ PUSHORT Count)
{
    if (NodeNumber != 0)
    {
        return;
    }

    if (Affinity != NULL)
    {
        Affinity->Mask = KeActiveProcessors;
        Affinity->Group = 0;
        Affinity->Reserved[0] = 0;
        Affinity->Reserved[1] = 0;
        Affinity->Reserved[2] = 0;
    }

    if (Count != NULL)
    {
        *Count = (USHORT)KiCountActiveProcessors();
    }
}

/**
 * Retrieves the number of the current processor.
 *
 * \param ProcessorNumber Pointer to a PROCESSOR_NUMBER structure that receives the processor number.
 *
 * \return NTSTATUS The status of the operation.
 */
NTSTATUS
NTAPI
NtGetCurrentProcessorNumberEx(
    _Out_ PPROCESSOR_NUMBER ProcessorNumber)
{
    _SEH2_TRY
    {
        ProbeForWrite(ProcessorNumber, sizeof(PROCESSOR_NUMBER), __alignof(PROCESSOR_NUMBER));
        ProcessorNumber->Group = 0; // TODO: Support processor groups
        ProcessorNumber->Number = (UCHAR)KeGetCurrentProcessorNumber();
        ProcessorNumber->Reserved = 0;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        return _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    return STATUS_SUCCESS;
}
