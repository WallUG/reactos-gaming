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
volatile CCHAR KeNumberProcessors = 0;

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

/* The entry of the registry of the processor change callbacks. The handle that
 * the registration returns is the pointer to this entry: the caller cannot
 * interpret it, it only passes it back to deregister it. */
typedef struct _KI_PROCESSOR_CHANGE_CALLBACK
{
    LIST_ENTRY Entry;
    PPROCESSOR_CALLBACK_FUNCTION CallbackFunction;
    PVOID CallbackContext;
} KI_PROCESSOR_CHANGE_CALLBACK, *PKI_PROCESSOR_CHANGE_CALLBACK;

/* The context that the kernel hands to the callback.
 *
 * The structure that the kernel sees (KE_PROCESSOR_CHANGE_NOTIFY_CONTEXT) has
 * no ProcessorNumber member, because the kernel is compiled with the SDK
 * level of 5.2, but the structure that the caller sees has it: the member and
 * the prototype of the API are behind the same version guard, so every caller
 * that is able to call the API expects the layout of Windows 7. The kernel
 * fills that layout (D40). */
typedef struct _KI_PROCESSOR_CHANGE_NOTIFY_CONTEXT
{
    KE_PROCESSOR_CHANGE_NOTIFY_STATE State;
    ULONG NtNumber;
    NTSTATUS Status;
    PROCESSOR_NUMBER ProcNumber;
} KI_PROCESSOR_CHANGE_NOTIFY_CONTEXT, *PKI_PROCESSOR_CHANGE_NOTIFY_CONTEXT;

/* The registry of the processor change callbacks. The list starts empty (the
 * head points to itself) and a spin lock of zero is an unlocked one, so the
 * registry is usable as soon as the kernel starts. */
static LIST_ENTRY KiProcessorChangeCallbackList =
    { &KiProcessorChangeCallbackList, &KiProcessorChangeCallbackList };
static KSPIN_LOCK KiProcessorChangeCallbackLock;

/**
 * Notifies a callback about one processor.
 *
 * The callback runs at the IRQL of the caller, because the type of the
 * callback is _IRQL_requires_same_.
 *
 * \param Callback The entry of the registry to notify.
 * \param State The state of the notification.
 * \param ProcessorNumber The number of the processor.
 * \param Status The status of the operation.
 *
 * \return The status that the callback reported, if any.
 */
static
NTSTATUS
KiNotifyProcessorChange(
    _In_ PKI_PROCESSOR_CHANGE_CALLBACK Callback,
    _In_ KE_PROCESSOR_CHANGE_NOTIFY_STATE State,
    _In_ ULONG ProcessorNumber,
    _In_ NTSTATUS Status)
{
    KI_PROCESSOR_CHANGE_NOTIFY_CONTEXT Context;
    NTSTATUS OperationStatus = STATUS_SUCCESS;

    Context.State = State;
    Context.NtNumber = ProcessorNumber;
    Context.Status = Status;
    Context.ProcNumber.Group = 0;
    Context.ProcNumber.Number = (UCHAR)ProcessorNumber;
    Context.ProcNumber.Reserved = 0;

    Callback->CallbackFunction(Callback->CallbackContext,
                                (PKE_PROCESSOR_CHANGE_NOTIFY_CONTEXT)&Context,
                                &OperationStatus);

    return OperationStatus;
}

/**
 * Tells a callback that the processors that it was already notified about did
 * not make it into the system.
 *
 * \param Callback The entry of the registry to notify.
 * \param ProcessorCount The number of processors that were notified before the
 *                       failure.
 * \param Status The status that the callback reported.
 */
static
VOID
KiNotifyProcessorChangeFailure(
    _In_ PKI_PROCESSOR_CHANGE_CALLBACK Callback,
    _In_ ULONG ProcessorCount,
    _In_ NTSTATUS Status)
{
    KAFFINITY Affinity = KeActiveProcessors;
    ULONG ProcessorNumber = 0;
    ULONG NotifiedCount = 0;

    while ((Affinity != 0) && (NotifiedCount < ProcessorCount))
    {
        if (Affinity & 1)
        {
            KiNotifyProcessorChange(Callback,
                                    KeProcessorAddFailureNotify,
                                    ProcessorNumber,
                                    Status);
            NotifiedCount++;
        }

        Affinity >>= 1;
        ProcessorNumber++;
    }
}

/**
 * Notifies a callback about the processors that already exist.
 *
 * The notification happens in two rounds, as Windows does: first every active
 * processor is announced as "being added", so that the callback can prepare
 * its per-processor resources, and then every active processor is announced
 * as "already there".
 *
 * \param Callback The entry of the registry to notify.
 */
static
VOID
KiNotifyExistingProcessors(
    _In_ PKI_PROCESSOR_CHANGE_CALLBACK Callback)
{
    KAFFINITY Affinity;
    ULONG ProcessorNumber;
    ULONG NotifiedCount;
    NTSTATUS OperationStatus;

    /* First round: every active processor is announced as being added. */
    Affinity = KeActiveProcessors;
    ProcessorNumber = 0;
    NotifiedCount = 0;
    OperationStatus = STATUS_SUCCESS;

    while (Affinity != 0)
    {
        if (Affinity & 1)
        {
            OperationStatus = KiNotifyProcessorChange(Callback,
                                                      KeProcessorAddStartNotify,
                                                      ProcessorNumber,
                                                      STATUS_SUCCESS);
            if (!NT_SUCCESS(OperationStatus))
            {
                /* The callback could not prepare the resources of this
                 * processor: the processors that were already notified are
                 * told that the addition failed, and the ones that come after
                 * are not notified at all. */
                KiNotifyProcessorChangeFailure(Callback, NotifiedCount, OperationStatus);
                return;
            }

            NotifiedCount++;
        }

        Affinity >>= 1;
        ProcessorNumber++;
    }

    /* Second round: every active processor is announced as already there. */
    Affinity = KeActiveProcessors;
    ProcessorNumber = 0;

    while (Affinity != 0)
    {
        if (Affinity & 1)
        {
            KiNotifyProcessorChange(Callback,
                                    KeProcessorAddCompleteNotify,
                                    ProcessorNumber,
                                    STATUS_SUCCESS);
        }

        Affinity >>= 1;
        ProcessorNumber++;
    }
}

/**
 * Registers a callback function to be notified when the processors of the
 * system change.
 *
 * The handle that the registration returns is the entry of the registry
 * itself: the caller cannot interpret it, it only passes it back to
 * deregister it (D43).
 *
 * \param CallbackFunction The callback to notify.
 * \param CallbackContext The context to hand to the callback.
 * \param Flags The flags of the registration. The only flag that this kernel
 *              knows is KE_PROCESSOR_CHANGE_ADD_EXISTING, which asks for the
 *              processors that already exist to be notified right away.
 *
 * \return The handle of the registration, or NULL if the registration failed.
 */
PVOID
NTAPI
KeRegisterProcessorChangeCallback(
    _In_ PPROCESSOR_CALLBACK_FUNCTION CallbackFunction,
    _In_opt_ PVOID CallbackContext,
    _In_ ULONG Flags)
{
    PKI_PROCESSOR_CHANGE_CALLBACK Callback;
    KIRQL OldIrql;

    /* A callback without a function is not a callback. */
    if (CallbackFunction == NULL)
    {
        return NULL;
    }

    Callback = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Callback), TAG_KPCC);
    if (Callback == NULL)
    {
        return NULL;
    }

    Callback->CallbackFunction = CallbackFunction;
    Callback->CallbackContext = CallbackContext;

    /* The registry is protected with a spin lock: the call can come from any
     * processor and the callback can be running at the same time. */
    KeAcquireSpinLock(&KiProcessorChangeCallbackLock, &OldIrql);
    InsertTailList(&KiProcessorChangeCallbackList, &Callback->Entry);
    KeReleaseSpinLock(&KiProcessorChangeCallbackLock, OldIrql);

    /* The processors that already exist are notified here, synchronously and
     * before the call returns, as Windows does. */
    if (Flags & KE_PROCESSOR_CHANGE_ADD_EXISTING)
    {
        KiNotifyExistingProcessors(Callback);
    }

    return Callback;
}

/**
 * Removes a callback function from the registry of the processor change
 * callbacks.
 *
 * A handle that is not ours is ignored: the function cannot report the error
 * and an exception would bugcheck the guest (D42).
 *
 * \param CallbackHandle The handle of the registration to remove.
 */
VOID
NTAPI
KeDeregisterProcessorChangeCallback(
    _In_ PVOID CallbackHandle)
{
    PKI_PROCESSOR_CHANGE_CALLBACK Callback;
    PLIST_ENTRY Entry;
    KIRQL OldIrql;

    if (CallbackHandle == NULL)
    {
        return;
    }

    KeAcquireSpinLock(&KiProcessorChangeCallbackLock, &OldIrql);

    for (Entry = KiProcessorChangeCallbackList.Flink;
         Entry != &KiProcessorChangeCallbackList;
         Entry = Entry->Flink)
    {
        Callback = CONTAINING_RECORD(Entry, KI_PROCESSOR_CHANGE_CALLBACK, Entry);

        /* The handle is the entry itself, so the comparison never touches the
         * memory of a handle that is not ours. */
        if ((PVOID)Callback == CallbackHandle)
        {
            RemoveEntryList(&Callback->Entry);
            KeReleaseSpinLock(&KiProcessorChangeCallbackLock, OldIrql);
            ExFreePoolWithTag(Callback, TAG_KPCC);
            return;
        }
    }

    KeReleaseSpinLock(&KiProcessorChangeCallbackLock, OldIrql);
}

/* The size of the fixed part of a SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX
 * entry: the type of the relationship and the size of the entry. The variable
 * part of the entry, if it has one, follows it. */
#define KI_LPR_HEADER_SIZE \
    FIELD_OFFSET(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Processor)

/* The size of each kind of entry: the header plus the payload it carries.
 * The sizes are always measured with sizeof, never calculated by hand. */
#define KI_LPR_PROCESSOR_SIZE (KI_LPR_HEADER_SIZE + sizeof(PROCESSOR_RELATIONSHIP))
#define KI_LPR_NUMA_SIZE      (KI_LPR_HEADER_SIZE + sizeof(NUMA_NODE_RELATIONSHIP))
#define KI_LPR_GROUP_SIZE     (KI_LPR_HEADER_SIZE + sizeof(GROUP_RELATIONSHIP))

/**
 * Fills a processor relationship entry, the one of a core or the one of a
 * package.
 *
 * \param Information The entry to fill.
 * \param Relationship The type of the relationship.
 * \param Mask The mask of the processors of the core or of the package.
 */
static
VOID
KiFillProcessorRelationship(
    _Out_ PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Information,
    _In_ LOGICAL_PROCESSOR_RELATIONSHIP Relationship,
    _In_ KAFFINITY Mask)
{
    PPROCESSOR_RELATIONSHIP Processor = &Information->Processor;

    Information->Relationship = Relationship;
    Information->Size = KI_LPR_PROCESSOR_SIZE;

    Processor->Flags = 0;
    Processor->EfficiencyClass = 0;
    RtlZeroMemory(Processor->Reserved, sizeof(Processor->Reserved));
    Processor->GroupCount = 1;
    Processor->GroupMask[0].Mask = Mask;
    Processor->GroupMask[0].Group = 0;
    RtlZeroMemory(Processor->GroupMask[0].Reserved, sizeof(Processor->GroupMask[0].Reserved));
}

/**
 * Fills the relationship entry of the only group of the system.
 *
 * \param Information The entry to fill.
 */
static
VOID
KiFillGroupRelationship(
    _Out_ PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Information)
{
    PGROUP_RELATIONSHIP Group = &Information->Group;

    Information->Relationship = RelationGroup;
    Information->Size = KI_LPR_GROUP_SIZE;

    Group->MaximumGroupCount = 1;
    Group->ActiveGroupCount = 1;
    RtlZeroMemory(Group->Reserved, sizeof(Group->Reserved));
    /* The counts of a group are UCHAR, so the truncation is explicit. */
    Group->GroupInfo[0].MaximumProcessorCount = (UCHAR)KeMaximumProcessors;
    Group->GroupInfo[0].ActiveProcessorCount = (UCHAR)KiCountActiveProcessors();
    RtlZeroMemory(Group->GroupInfo[0].Reserved, sizeof(Group->GroupInfo[0].Reserved));
    Group->GroupInfo[0].ActiveProcessorMask = KeActiveProcessors;
}

/**
 * Fills the relationship entry of the only node of the system.
 *
 * \param Information The entry to fill.
 */
static
VOID
KiFillNumaNodeRelationship(
    _Out_ PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Information)
{
    PNUMA_NODE_RELATIONSHIP Node = &Information->NumaNode;

    Information->Relationship = RelationNumaNode;
    Information->Size = KI_LPR_NUMA_SIZE;

    Node->NodeNumber = 0;
    RtlZeroMemory(Node->Reserved, sizeof(Node->Reserved));
    Node->GroupMask.Mask = KeActiveProcessors;
    Node->GroupMask.Group = 0;
    RtlZeroMemory(Node->GroupMask.Reserved, sizeof(Node->GroupMask.Reserved));
}

/**
 * Retrieves the relationships of a logical processor.
 *
 * The buffer is a packed sequence of SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX
 * entries, and every entry carries its own size, because the end of the entry
 * is variable. This kernel has no CPU topology: every processor is its own
 * core, and there is one package, one group and one node.
 *
 * \param ProcessorNumber Optional pointer to the processor to query. If it is
 *                        NULL, the current processor is the one queried.
 * \param RelationshipType The type of the relationship to retrieve.
 * \param Information Optional pointer to the buffer that receives the entries.
 *                    If it is NULL, only the size is reported.
 * \param Length Pointer to the size of the buffer, in bytes. It receives the
 *               size that is needed, or the size that was used.
 *
 * \return NTSTATUS STATUS_SUCCESS, STATUS_INFO_LENGTH_MISMATCH if the size was
 *         only probed, STATUS_BUFFER_TOO_SMALL if the buffer is too small,
 *         STATUS_NOT_SUPPORTED for a relationship this kernel does not know
 *         and STATUS_INVALID_PARAMETER for an invalid parameter.
 */
NTSTATUS
NTAPI
KeQueryLogicalProcessorRelationship(
    _In_opt_ PPROCESSOR_NUMBER ProcessorNumber,
    _In_ LOGICAL_PROCESSOR_RELATIONSHIP RelationshipType,
    _Out_writes_bytes_opt_(*Length) PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Information,
    _Inout_ PULONG Length)
{
    PROCESSOR_NUMBER CurrentProcessor;
    ULONG ActiveCount;
    ULONG ProcessorIndex;
    ULONG RequiredSize;
    PUCHAR Cursor;

    if (Length == NULL)
    {
        return STATUS_INVALID_PARAMETER;
    }

    switch (RelationshipType)
    {
        case RelationProcessorCore:
        case RelationNumaNode:
        case RelationProcessorPackage:
        case RelationGroup:
        case RelationAll:
            break;

        case RelationCache:
            /* This kernel does not expose the cache topology. */
            return STATUS_NOT_SUPPORTED;

        default:
            return STATUS_INVALID_PARAMETER;
    }

    ActiveCount = KiCountActiveProcessors();

    if (ProcessorNumber != NULL)
    {
        if (ProcessorNumber->Group != 0)
        {
            return STATUS_INVALID_PARAMETER;
        }

        if (ProcessorNumber->Number >= ActiveCount)
        {
            return STATUS_INVALID_PARAMETER;
        }

        ProcessorIndex = ProcessorNumber->Number;
    }
    else
    {
        KeGetCurrentProcessorNumberEx(&CurrentProcessor);
        ProcessorIndex = CurrentProcessor.Number;
    }

    switch (RelationshipType)
    {
        case RelationProcessorCore:
        case RelationProcessorPackage:
            RequiredSize = KI_LPR_PROCESSOR_SIZE;
            break;

        case RelationNumaNode:
            RequiredSize = KI_LPR_NUMA_SIZE;
            break;

        case RelationGroup:
            RequiredSize = KI_LPR_GROUP_SIZE;
            break;

        default: /* RelationAll */
            if (ProcessorNumber != NULL)
            {
                RequiredSize = KI_LPR_PROCESSOR_SIZE;
            }
            else
            {
                RequiredSize = ActiveCount * KI_LPR_PROCESSOR_SIZE;
            }
            RequiredSize += KI_LPR_GROUP_SIZE + KI_LPR_NUMA_SIZE + KI_LPR_PROCESSOR_SIZE;
            break;
    }

    if (Information == NULL)
    {
        /* Probing call: only the needed size is reported. */
        *Length = RequiredSize;
        return STATUS_INFO_LENGTH_MISMATCH;
    }

    if (*Length < RequiredSize)
    {
        /* The buffer does not fit, so it is left exactly as the caller left it. */
        *Length = RequiredSize;
        return STATUS_BUFFER_TOO_SMALL;
    }

    Cursor = (PUCHAR)Information;

    switch (RelationshipType)
    {
        case RelationProcessorCore:
            KiFillProcessorRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor,
                                        RelationProcessorCore,
                                        (KAFFINITY)1 << ProcessorIndex);
            break;

        case RelationProcessorPackage:
            KiFillProcessorRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor,
                                        RelationProcessorPackage,
                                        KeActiveProcessors);
            break;

        case RelationNumaNode:
            KiFillNumaNodeRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor);
            break;

        case RelationGroup:
            KiFillGroupRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor);
            break;

        default: /* RelationAll */
            if (ProcessorNumber != NULL)
            {
                KiFillProcessorRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor,
                                            RelationProcessorCore,
                                            (KAFFINITY)1 << ProcessorIndex);
                Cursor += KI_LPR_PROCESSOR_SIZE;
            }
            else
            {
                for (ProcessorIndex = 0; ProcessorIndex < ActiveCount; ProcessorIndex++)
                {
                    KiFillProcessorRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor,
                                                RelationProcessorCore,
                                                (KAFFINITY)1 << ProcessorIndex);
                    Cursor += KI_LPR_PROCESSOR_SIZE;
                }
            }

            KiFillGroupRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor);
            Cursor += KI_LPR_GROUP_SIZE;

            KiFillNumaNodeRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor);
            Cursor += KI_LPR_NUMA_SIZE;

            KiFillProcessorRelationship((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor,
                                        RelationProcessorPackage,
                                        KeActiveProcessors);
            break;
    }

    *Length = RequiredSize;

    return STATUS_SUCCESS;
}

/* The alignment that the FXSAVE and FXRSTOR instructions need for the area
 * where the state of the processor is saved. The pool only guarantees an
 * alignment of 8 bytes. */
#define KI_XSTATE_AREA_ALIGNMENT 16

/* The magic value that the kernel writes at the beginning of the reservation
 * of an area of state. The restore checks it before it touches the area, so
 * that a context that the kernel did not save is left alone. */
#define KI_XSTATE_AREA_MAGIC 0x584C5354UL

#if defined(_X86_) || defined(_AMD64_)

/**
 * Saves the legacy state of the processor, that is, the state of the x87
 * registers and of the SSE registers, into the given area.
 *
 * The area has to be aligned to 16 bytes and big enough to hold the state.
 *
 * \param Area The area that receives the state of the processor.
 */
static __inline__ VOID
KiSaveLegacyProcessorState(
    _Out_ PXSAVE_AREA Area)
{
#if defined(_X86_)
    Ke386SaveFpuState((PFX_SAVE_AREA)Area);
#else
    _fxsave64(Area);
#endif
}

/**
 * Restores the legacy state of the processor from the given area.
 *
 * \param Area The area that holds the state of the processor.
 */
static __inline__ VOID
KiRestoreLegacyProcessorState(
    _In_ PXSAVE_AREA Area)
{
#if defined(_X86_)
    Ke386RestoreFpuState((PFX_SAVE_AREA)Area);
#else
    _fxrstor64(Area);
#endif
}

#endif /* defined(_X86_) || defined(_AMD64_) */

/**
 * Saves the extended state of the processor, that is, the state of the
 * registers that a context switch does not save, so that a driver can use it
 * outside of a context switch routine.
 *
 * This kernel does not implement XSAVE, so only the legacy state (the x87
 * registers and the SSE registers) can be saved. A mask that asks for any
 * other feature is rejected with STATUS_NOT_SUPPORTED (D48).
 *
 * The context that is filled in belongs to the caller: it must not be copied,
 * and the state has to be restored with the same context, on the same thread
 * that saved it.
 *
 * \param Mask The mask of the features that have to be saved.
 * \param XStateSave Pointer to the XSTATE_SAVE structure that receives the
 *                   state of the processor.
 *
 * \return NTSTATUS STATUS_SUCCESS, STATUS_INVALID_PARAMETER if there is no
 *         place to save the state, STATUS_NOT_SUPPORTED if the mask asks for
 *         a feature that this kernel cannot save and
 *         STATUS_INSUFFICIENT_RESOURCES if the memory for the state could
 *         not be reserved.
 */
NTSTATUS
NTAPI
KeSaveExtendedProcessorState(
    _In_ ULONG64 Mask,
    _Out_ PXSTATE_SAVE XStateSave)
{
#if defined(_X86_) || defined(_AMD64_)
    PXSAVE_AREA Area;
    PVOID Buffer;
    KIRQL OldIrql;

    /* A save without a place to save it to is not a save. */
    if (XStateSave == NULL)
    {
        return STATUS_INVALID_PARAMETER;
    }

    /* The context is left in a state that the restore recognizes as "there
     * is nothing to restore", so that a restore of a context whose save
     * failed does not touch anything. */
    RtlZeroMemory(&XStateSave->XStateContext, sizeof(XStateSave->XStateContext));

    /* There is no state to save. */
    if (Mask == 0)
    {
        return STATUS_SUCCESS;
    }

    /* This kernel does not implement XSAVE, so the features that are not
     * legacy cannot be saved. */
    if (Mask & ~((ULONG64)XSTATE_MASK_LEGACY))
    {
        return STATUS_NOT_SUPPORTED;
    }

    /* Without an FPU there is no state to save. */
    if (!KeI386NpxPresent)
    {
        return STATUS_NOT_SUPPORTED;
    }

    /* The reservation holds the magic value, the area of the state and the
     * room that the alignment of the area needs. The base of the reservation
     * is the pointer that has to be released later, so it is kept in the
     * context. */
    Buffer = ExAllocatePoolWithTag(NonPagedPool,
                                   sizeof(ULONG) + KI_XSTATE_AREA_ALIGNMENT - 1 + sizeof(XSAVE_AREA),
                                   TAG_XSTATE_SAVE);
    if (Buffer == NULL)
    {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    /* The magic value is the first thing in the reservation: the restore
     * checks it before it touches the area. */
    *((PULONG)Buffer) = KI_XSTATE_AREA_MAGIC;

    /* The area of the state has to be aligned to 16 bytes and the pool only
     * guarantees an alignment of 8, so the area starts after the magic value
     * and its pointer is aligned by hand. */
    Area = ALIGN_UP_POINTER_BY((PVOID)((PUCHAR)Buffer + sizeof(ULONG)),
                               KI_XSTATE_AREA_ALIGNMENT);

    /* The area is cleared, so that the parts of it that the save does not
     * write (the header of the area) do not show the content of the pool. */
    RtlZeroMemory(Area, sizeof(XSAVE_AREA));

    /* The copy of the state is not atomic: an interrupt in the middle of it
     * would leave a state that is a mixture of two. The interrupts are
     * disabled while the copy is made. */
    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KiSaveLegacyProcessorState(Area);
    KeLowerIrql(OldIrql);

    /* Tell the caller which state was saved, how big it is and where it is. */
    XStateSave->XStateContext.Mask = Mask;
    XStateSave->XStateContext.Length = sizeof(XSAVE_AREA);
    XStateSave->XStateContext.Area = Area;
    XStateSave->XStateContext.Buffer = Buffer;

    return STATUS_SUCCESS;
#else
    /* The architectures that this kernel does not implement yet have no
     * extended state at all. */
    UNREFERENCED_PARAMETER(Mask);
    UNREFERENCED_PARAMETER(XStateSave);

    return STATUS_NOT_SUPPORTED;
#endif
}

/**
 * Restores the extended state of the processor that was saved with
 * KeSaveExtendedProcessorState and releases the memory that the save reserved.
 *
 * A context that this kernel did not save, that is, one that is not legacy or
 * one whose area is not the one that was reserved with it, is left alone
 * (D49).
 *
 * \param XStateSave Pointer to the XSTATE_SAVE structure that holds the state
 *                   of the processor.
 */
VOID
NTAPI
KeRestoreExtendedProcessorState(
    _In_ PXSTATE_SAVE XStateSave)
{
#if defined(_X86_) || defined(_AMD64_)
    PXSTATE_CONTEXT Context;
    KIRQL OldIrql;

    /* There is nothing to restore. */
    if (XStateSave == NULL)
    {
        return;
    }

    Context = &XStateSave->XStateContext;

    /* Only the legacy state can be restored by this kernel. A context that is
     * not legacy was not saved by this kernel, so it is left alone. */
    if (Context->Mask & ~((ULONG64)XSTATE_MASK_LEGACY))
    {
        return;
    }

    /* Nothing was saved. */
    if (Context->Mask == 0)
    {
        return;
    }

    /* The context does not have a usable area. */
    if ((Context->Area == NULL) || (Context->Buffer == NULL))
    {
        return;
    }

    /* The area has to be as big as the one that the kernel reserved. */
    if (Context->Length < sizeof(XSAVE_AREA))
    {
        return;
    }

    /* The area has to be the one that was reserved with the context: the
     * reservation starts with the magic value and the area is the one that
     * follows it, aligned. */
    if (Context->Area != ALIGN_UP_POINTER_BY((PVOID)((PUCHAR)Context->Buffer + sizeof(ULONG)),
                                             KI_XSTATE_AREA_ALIGNMENT))
    {
        return;
    }

    /* The magic value has to be there: it is the proof that the area is one
     * that the kernel reserved. */
    if (*((PULONG)Context->Buffer) != KI_XSTATE_AREA_MAGIC)
    {
        return;
    }

    /* Restore the state of the processor and release the area. The restore
     * is not atomic either, so the interrupts are disabled while it is
     * made. */
    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KiRestoreLegacyProcessorState(Context->Area);
    KeLowerIrql(OldIrql);

    ExFreePoolWithTag(Context->Buffer, TAG_XSTATE_SAVE);

    /* The context is cleared, so that a second restore does not release the
     * area twice. */
    Context->Mask = 0;
    Context->Length = 0;
    Context->Area = NULL;
    Context->Buffer = NULL;
#else
    /* The architectures that this kernel does not implement yet have no
     * extended state at all. */
    UNREFERENCED_PARAMETER(XStateSave);
#endif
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
