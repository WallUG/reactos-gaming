/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor relationship contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

#define NDEBUG
#include <debug.h>

/* The size of the fixed part of an entry: the relationship and the size of
 * the entry. The variable part of the entry, if it has one, follows it. */
#define KMT_LPR_HEADER_SIZE \
    FIELD_OFFSET(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Processor)

/* The size of every kind of entry. The sizes are always measured with
 * sizeof, never calculated by hand. */
#define KMT_LPR_PROCESSOR_SIZE (KMT_LPR_HEADER_SIZE + sizeof(PROCESSOR_RELATIONSHIP))
#define KMT_LPR_NUMA_SIZE      (KMT_LPR_HEADER_SIZE + sizeof(NUMA_NODE_RELATIONSHIP))
#define KMT_LPR_GROUP_SIZE     (KMT_LPR_HEADER_SIZE + sizeof(GROUP_RELATIONSHIP))

/* A group that does not exist in a kernel that only knows one group. */
#define KMT_INVALID_GROUP 1

/* A relationship type that this kernel does not know at all. */
#define KMT_INVALID_RELATIONSHIP ((LOGICAL_PROCESSOR_RELATIONSHIP)0x1234)

/* The pattern that fills the buffer, to tell that a call did not touch it. */
#define KMT_BUFFER_PATTERN 0xCC

/* The tag of the pool allocation of the test buffer. */
#define KMT_LPR_TAG 0x4B4C5250 /* 'KRLP' */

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
 * Walks the entries of a buffer of relationships and checks that every one of
 * them carries its own size and that the sizes add up to the size of the
 * buffer.
 *
 * \param Buffer The buffer to walk.
 * \param Length The size of the buffer.
 * \param Count Receives the number of entries that were found.
 */
static
VOID
KmtCheckEntrySizes(
    _In_ PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Buffer,
    _In_ ULONG Length,
    _Out_ PULONG Count)
{
    PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Entry;
    PUCHAR Cursor = (PUCHAR)Buffer;
    ULONG Remaining = Length;

    *Count = 0;

    while (Remaining > 0)
    {
        Entry = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor;

        ok(Entry->Size > 0,
           "An entry of the buffer has no size\n");
        ok(Entry->Size <= Remaining,
           "An entry of the buffer (%lu bytes) does not fit in the %lu bytes that are left\n",
           Entry->Size, Remaining);

        if ((Entry->Size == 0) || (Entry->Size > Remaining))
        {
            break;
        }

        Cursor += Entry->Size;
        Remaining -= Entry->Size;
        (*Count)++;
    }

    ok_eq_ulong(Remaining, 0);
}

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Buffer;
    PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Entry;
    PROCESSOR_NUMBER ProcNumber;
    KAFFINITY ActiveMask;
    KAFFINITY CoreMasks[MAXIMUM_PROCESSORS];
    ULONG ActiveCount;
    ULONG BufferSize;
    ULONG NeededSize;
    ULONG ExpectedSize;
    ULONG PartSize;
    ULONG EntryCount;
    ULONG ProcessorIndex;
    ULONG OtherIndex;
    ULONG Index;
    NTSTATUS Status;
    PUCHAR Cursor;
    PUCHAR Byte;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeLogicalProcessorRelationship";

    ActiveMask = KeQueryActiveProcessors();
    ActiveCount = KmtCountBits(ActiveMask);

    ok(ActiveCount > 0,
       "The kernel reports no active processors\n");
    ok(ActiveCount <= MAXIMUM_PROCESSORS,
       "The kernel reports %lu active processors, more than the %lu it can handle\n",
       ActiveCount, (ULONG)MAXIMUM_PROCESSORS);

    /* The biggest buffer that any of the calls can need is the one of all the
     * relationships of all the processors. */
    BufferSize = ActiveCount * KMT_LPR_PROCESSOR_SIZE +
                 KMT_LPR_GROUP_SIZE + KMT_LPR_NUMA_SIZE + KMT_LPR_PROCESSOR_SIZE;

    Buffer = ExAllocatePoolWithTag(NonPagedPool, BufferSize, KMT_LPR_TAG);
    ok(Buffer != NULL,
       "The buffer of %lu bytes could not be allocated\n",
       BufferSize);

    if (Buffer == NULL)
    {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    /* The size of the buffer of all the relationships is the sum of the sizes
     * of its parts. */
    ExpectedSize = ActiveCount * KMT_LPR_PROCESSOR_SIZE +
                   KMT_LPR_GROUP_SIZE + KMT_LPR_NUMA_SIZE + KMT_LPR_PROCESSOR_SIZE;

    /* The probing call does not write anything but the size that is needed,
     * and it fails with the status that Windows documents for it. */
    NeededSize = 0;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationAll, NULL, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
    ok_eq_ulong(NeededSize, ExpectedSize);

    /* Every simple relationship reports the size of its own entry. */
    NeededSize = 0;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationProcessorCore, NULL, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
    ok_eq_ulong(NeededSize, KMT_LPR_PROCESSOR_SIZE);

    NeededSize = 0;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationProcessorPackage, NULL, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
    ok_eq_ulong(NeededSize, KMT_LPR_PROCESSOR_SIZE);

    NeededSize = 0;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationNumaNode, NULL, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
    ok_eq_ulong(NeededSize, KMT_LPR_NUMA_SIZE);

    NeededSize = 0;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationGroup, NULL, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
    ok_eq_ulong(NeededSize, KMT_LPR_GROUP_SIZE);

    /* A buffer that is too small is not touched at all: the kernel only says
     * how many bytes are needed. */
    RtlFillMemory(Buffer, BufferSize, KMT_BUFFER_PATTERN);
    NeededSize = KMT_LPR_GROUP_SIZE - 1;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationGroup, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_BUFFER_TOO_SMALL);
    ok_eq_ulong(NeededSize, KMT_LPR_GROUP_SIZE);

    for (Index = 0, Byte = (PUCHAR)Buffer; Index < BufferSize; Index++, Byte++)
    {
        if (*Byte != KMT_BUFFER_PATTERN)
        {
            break;
        }
    }
    ok_eq_ulong(Index, BufferSize);

    /* The same happens with a buffer that is too small for all the
     * relationships. */
    RtlFillMemory(Buffer, BufferSize, KMT_BUFFER_PATTERN);
    NeededSize = ExpectedSize - 1;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationAll, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_BUFFER_TOO_SMALL);
    ok_eq_ulong(NeededSize, ExpectedSize);

    for (Index = 0, Byte = (PUCHAR)Buffer; Index < BufferSize; Index++, Byte++)
    {
        if (*Byte != KMT_BUFFER_PATTERN)
        {
            break;
        }
    }
    ok_eq_ulong(Index, BufferSize);

    /* The group of the system: one group, with all the active processors in
     * it, and with the counts of the group family. */
    RtlFillMemory(Buffer, BufferSize, KMT_BUFFER_PATTERN);
    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationGroup, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_SUCCESS);
    ok_eq_ulong(NeededSize, KMT_LPR_GROUP_SIZE);
    ok_eq_int((INT)Buffer->Relationship, (INT)RelationGroup);
    ok_eq_ulong(Buffer->Size, KMT_LPR_GROUP_SIZE);
    ok_eq_int((INT)Buffer->Group.MaximumGroupCount, 1);
    ok_eq_int((INT)Buffer->Group.ActiveGroupCount, 1);
    ok_eq_ulong(Buffer->Group.GroupInfo[0].ActiveProcessorMask, ActiveMask);

    /* The counts of a group are UCHAR, so the kernel has to truncate them on
     * purpose, and the values that it reports have to agree with the ones of
     * the group family. */
    ok(KeQueryMaximumProcessorCountEx(0) <= 0xFF,
       "The maximum number of processors of a group does not fit in a UCHAR\n");
    ok_eq_int((INT)Buffer->Group.GroupInfo[0].MaximumProcessorCount,
              (INT)(UCHAR)KeQueryMaximumProcessorCountEx(0));
    ok_eq_int((INT)Buffer->Group.GroupInfo[0].ActiveProcessorCount,
              (INT)(UCHAR)KeQueryActiveProcessorCountEx(0));
    ok_eq_int((INT)Buffer->Group.GroupInfo[0].ActiveProcessorCount, (INT)ActiveCount);

    /* Every processor is its own core: the mask of the core of a processor is
     * the bit of that processor, and two processors never share a core. */
    for (ProcessorIndex = 0; ProcessorIndex < ActiveCount; ProcessorIndex++)
    {
        RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
        ProcNumber.Number = (UCHAR)ProcessorIndex;

        RtlFillMemory(Buffer, BufferSize, KMT_BUFFER_PATTERN);
        NeededSize = BufferSize;
        Status = KeQueryLogicalProcessorRelationship(&ProcNumber, RelationProcessorCore, Buffer, &NeededSize);

        ok_eq_int((INT)Status, (INT)STATUS_SUCCESS);
        ok_eq_ulong(NeededSize, KMT_LPR_PROCESSOR_SIZE);
        ok_eq_int((INT)Buffer->Relationship, (INT)RelationProcessorCore);
        ok_eq_ulong(Buffer->Size, KMT_LPR_PROCESSOR_SIZE);
        ok_eq_int((INT)Buffer->Processor.Flags, 0);
        ok_eq_int((INT)Buffer->Processor.EfficiencyClass, 0);
        ok_eq_int((INT)Buffer->Processor.GroupCount, 1);
        ok_eq_ulong(Buffer->Processor.GroupMask[0].Mask, (KAFFINITY)1 << ProcessorIndex);
        ok_eq_int((INT)Buffer->Processor.GroupMask[0].Group, 0);

        /* The core has exactly one processor in it. */
        ok_eq_int((INT)KmtCountBits(Buffer->Processor.GroupMask[0].Mask), 1);

        /* And it is not the core of any other processor. */
        CoreMasks[ProcessorIndex] = Buffer->Processor.GroupMask[0].Mask;
        for (OtherIndex = 0; OtherIndex < ProcessorIndex; OtherIndex++)
        {
            ok(CoreMasks[ProcessorIndex] != CoreMasks[OtherIndex],
               "The processors %lu and %lu share the same core\n",
               OtherIndex, ProcessorIndex);
        }
    }

    /* The current processor is the one that is queried when the caller does
     * not say which processor it wants. */
    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationProcessorCore, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_SUCCESS);
    ok_eq_ulong(NeededSize, KMT_LPR_PROCESSOR_SIZE);
    ok_eq_ulong(Buffer->Processor.GroupMask[0].Mask,
                (KAFFINITY)1 << KeGetCurrentPrcb()->Number);

    /* The only node of the system is the node zero, and it holds every active
     * processor. */
    RtlFillMemory(Buffer, BufferSize, KMT_BUFFER_PATTERN);
    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationNumaNode, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_SUCCESS);
    ok_eq_ulong(NeededSize, KMT_LPR_NUMA_SIZE);
    ok_eq_int((INT)Buffer->Relationship, (INT)RelationNumaNode);
    ok_eq_ulong(Buffer->Size, KMT_LPR_NUMA_SIZE);
    ok_eq_int((INT)KeQueryHighestNodeNumber(), 0);
    ok_eq_ulong(Buffer->NumaNode.NodeNumber, (ULONG)KeQueryHighestNodeNumber());
    ok_eq_ulong(Buffer->NumaNode.GroupMask.Mask, ActiveMask);
    ok_eq_int((INT)Buffer->NumaNode.GroupMask.Group, 0);

    /* There is only one package, and it holds every active processor. */
    RtlFillMemory(Buffer, BufferSize, KMT_BUFFER_PATTERN);
    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationProcessorPackage, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_SUCCESS);
    ok_eq_ulong(NeededSize, KMT_LPR_PROCESSOR_SIZE);
    ok_eq_int((INT)Buffer->Relationship, (INT)RelationProcessorPackage);
    ok_eq_ulong(Buffer->Size, KMT_LPR_PROCESSOR_SIZE);
    ok_eq_int((INT)Buffer->Processor.Flags, 0);
    ok_eq_int((INT)Buffer->Processor.EfficiencyClass, 0);
    ok_eq_int((INT)Buffer->Processor.GroupCount, 1);
    ok_eq_ulong(Buffer->Processor.GroupMask[0].Mask, ActiveMask);
    ok_eq_int((INT)Buffer->Processor.GroupMask[0].Group, 0);

    /* All the relationships of all the processors: one entry per core, one
     * for the group, one for the node and one for the package. */
    RtlFillMemory(Buffer, BufferSize, KMT_BUFFER_PATTERN);
    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationAll, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_SUCCESS);
    ok_eq_ulong(NeededSize, ExpectedSize);
    ok(NeededSize > KMT_LPR_GROUP_SIZE,
       "The size of all the relationships (%lu) is not bigger than the size of one of them\n",
       NeededSize);

    KmtCheckEntrySizes(Buffer, NeededSize, &EntryCount);
    ok_eq_ulong(EntryCount, ActiveCount + 3);

    /* The first entries are the cores, one per active processor, and each one
     * has the mask of its own processor. */
    Cursor = (PUCHAR)Buffer;
    for (ProcessorIndex = 0; ProcessorIndex < ActiveCount; ProcessorIndex++)
    {
        Entry = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor;

        ok_eq_int((INT)Entry->Relationship, (INT)RelationProcessorCore);
        ok_eq_ulong(Entry->Size, KMT_LPR_PROCESSOR_SIZE);
        ok_eq_ulong(Entry->Processor.GroupMask[0].Mask, (KAFFINITY)1 << ProcessorIndex);

        Cursor += Entry->Size;
    }

    /* And then the group, the node and the package. */
    Entry = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor;
    ok_eq_int((INT)Entry->Relationship, (INT)RelationGroup);
    ok_eq_ulong(Entry->Size, KMT_LPR_GROUP_SIZE);
    Cursor += Entry->Size;

    Entry = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor;
    ok_eq_int((INT)Entry->Relationship, (INT)RelationNumaNode);
    ok_eq_ulong(Entry->Size, KMT_LPR_NUMA_SIZE);
    Cursor += Entry->Size;

    Entry = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Cursor;
    ok_eq_int((INT)Entry->Relationship, (INT)RelationProcessorPackage);
    ok_eq_ulong(Entry->Size, KMT_LPR_PROCESSOR_SIZE);
    ok_eq_ulong(Entry->Processor.GroupMask[0].Mask, ActiveMask);

    /* The size of all the relationships is the sum of the sizes of its
     * parts. */
    PartSize = 0;
    for (ProcessorIndex = 0; ProcessorIndex < ActiveCount; ProcessorIndex++)
    {
        RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
        ProcNumber.Number = (UCHAR)ProcessorIndex;

        NeededSize = 0;
        Status = KeQueryLogicalProcessorRelationship(&ProcNumber, RelationProcessorCore, NULL, &NeededSize);
        ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
        PartSize += NeededSize;
    }

    NeededSize = 0;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationGroup, NULL, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
    PartSize += NeededSize;

    NeededSize = 0;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationNumaNode, NULL, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
    PartSize += NeededSize;

    NeededSize = 0;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationProcessorPackage, NULL, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INFO_LENGTH_MISMATCH);
    PartSize += NeededSize;

    ok_eq_ulong(ExpectedSize, PartSize);

    /* The relationships of one processor are the ones of that processor. */
    RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
    ProcNumber.Number = 0;

    RtlFillMemory(Buffer, BufferSize, KMT_BUFFER_PATTERN);
    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(&ProcNumber, RelationAll, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_SUCCESS);
    ok_eq_ulong(NeededSize,
                KMT_LPR_PROCESSOR_SIZE + KMT_LPR_GROUP_SIZE +
                KMT_LPR_NUMA_SIZE + KMT_LPR_PROCESSOR_SIZE);

    KmtCheckEntrySizes(Buffer, NeededSize, &EntryCount);
    ok_eq_ulong(EntryCount, 4);

    Entry = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)Buffer;
    ok_eq_int((INT)Entry->Relationship, (INT)RelationProcessorCore);
    ok_eq_ulong(Entry->Processor.GroupMask[0].Mask, (KAFFINITY)1);

    /* The cache topology is not exposed by this kernel, so the relation is
     * rejected with a state of its own. */
    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationCache, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_NOT_SUPPORTED);

    /* The dies, the modules and the extended nodes do not exist either, and
     * neither does any relationship that this kernel does not know. */
    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationProcessorDie, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INVALID_PARAMETER);

    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationNumaNodeEx, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INVALID_PARAMETER);

    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationProcessorModule, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INVALID_PARAMETER);

    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(NULL, KMT_INVALID_RELATIONSHIP, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INVALID_PARAMETER);

    /* A processor of a group that does not exist is rejected, and so is a
     * processor that is not active. */
    RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
    ProcNumber.Group = KMT_INVALID_GROUP;
    ProcNumber.Number = 0;

    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(&ProcNumber, RelationProcessorCore, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INVALID_PARAMETER);

    RtlZeroMemory(&ProcNumber, sizeof(ProcNumber));
    ProcNumber.Number = (UCHAR)ActiveCount;

    NeededSize = BufferSize;
    Status = KeQueryLogicalProcessorRelationship(&ProcNumber, RelationProcessorCore, Buffer, &NeededSize);
    ok_eq_int((INT)Status, (INT)STATUS_INVALID_PARAMETER);

    /* The size of the buffer is mandatory: without it the kernel does not
     * even know how much the caller has. */
    Status = KeQueryLogicalProcessorRelationship(NULL, RelationGroup, Buffer, NULL);
    ok_eq_int((INT)Status, (INT)STATUS_INVALID_PARAMETER);

    ExFreePoolWithTag(Buffer, KMT_LPR_TAG);

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
