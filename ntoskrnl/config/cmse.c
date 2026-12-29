/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/config/cmse.c
 * PURPOSE:         Configuration Manager - Security Subsystem Interface
 * PROGRAMMERS:     Alex Ionescu (alex.ionescu@reactos.org)
 *                  Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *
 * The code that stores the descriptors in the hive comes from LiberNT
 * (ntos/config/cmkeysecurity.c, GPL-3.0-or-later).
 */

/* INCLUDES ******************************************************************/

#include "ntoskrnl.h"
#define NDEBUG
#include "debug.h"

/* GLOBALS *******************************************************************/

/* What a hive allows when nothing in it says otherwise */
static PSECURITY_DESCRIPTOR CmpDefaultSecurityDescriptor;

/* FUNCTIONS *****************************************************************/

PSECURITY_DESCRIPTOR
NTAPI
CmpHiveRootSecurityDescriptor(VOID)
{
    NTSTATUS Status;
    PSECURITY_DESCRIPTOR SecurityDescriptor;
    PACL Acl, AclCopy;
    PSID Sid[4];
    SID_IDENTIFIER_AUTHORITY WorldAuthority = {SECURITY_WORLD_SID_AUTHORITY};
    SID_IDENTIFIER_AUTHORITY NtAuthority = {SECURITY_NT_AUTHORITY};
    ULONG AceLength, AclLength, SidLength;
    PACE_HEADER AceHeader;
    ULONG i;
    PAGED_CODE();

    /* Phase 1: Allocate SIDs */
    SidLength = RtlLengthRequiredSid(1);
    Sid[0] = ExAllocatePoolWithTag(PagedPool, SidLength, TAG_CMSD);
    Sid[1] = ExAllocatePoolWithTag(PagedPool, SidLength, TAG_CMSD);
    Sid[2] = ExAllocatePoolWithTag(PagedPool, SidLength, TAG_CMSD);
    SidLength = RtlLengthRequiredSid(2);
    Sid[3] = ExAllocatePoolWithTag(PagedPool, SidLength, TAG_CMSD);

    /* Make sure all SIDs were allocated */
    if (!Sid[0] || !Sid[1] || !Sid[2] || !Sid[3])
    {
        /* Bugcheck */
        KeBugCheckEx(REGISTRY_ERROR, 11, 1, 0, 0);
    }

    /* Phase 2: Initialize all SIDs */
    Status = RtlInitializeSid(Sid[0], &WorldAuthority, 1);
    Status |= RtlInitializeSid(Sid[1], &NtAuthority, 1);
    Status |= RtlInitializeSid(Sid[2], &NtAuthority, 1);
    Status |= RtlInitializeSid(Sid[3], &NtAuthority, 2);
    if (!NT_SUCCESS(Status)) KeBugCheckEx(REGISTRY_ERROR, 11, 2, 0, 0);

    /* Phase 2: Setup SID Sub Authorities */
    *RtlSubAuthoritySid(Sid[0], 0) = SECURITY_WORLD_RID;
    *RtlSubAuthoritySid(Sid[1], 0) = SECURITY_RESTRICTED_CODE_RID;
    *RtlSubAuthoritySid(Sid[2], 0) = SECURITY_LOCAL_SYSTEM_RID;
    *RtlSubAuthoritySid(Sid[3], 0) = SECURITY_BUILTIN_DOMAIN_RID;
    *RtlSubAuthoritySid(Sid[3], 1) = DOMAIN_ALIAS_RID_ADMINS;

    /* Make sure all SIDs are valid */
    ASSERT(RtlValidSid(Sid[0]));
    ASSERT(RtlValidSid(Sid[1]));
    ASSERT(RtlValidSid(Sid[2]));
    ASSERT(RtlValidSid(Sid[3]));

    /* Phase 3: Calculate ACL Length */
    AclLength = sizeof(ACL);
    for (i = 0; i < 4; i++)
    {
        /* This is what MSDN says to do */
        AceLength = FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart);
        AceLength += SeLengthSid(Sid[i]);
        AclLength += AceLength;
    }

    /* Phase 3: Allocate the ACL */
    Acl = ExAllocatePoolWithTag(PagedPool, AclLength, TAG_CMSD);
    if (!Acl) KeBugCheckEx(REGISTRY_ERROR, 11, 3, 0, 0);

    /* Phase 4: Create the ACL */
    Status = RtlCreateAcl(Acl, AclLength, ACL_REVISION);
    if (!NT_SUCCESS(Status)) KeBugCheckEx(REGISTRY_ERROR, 11, 4, Status, 0);

    /* Phase 5: Build the ACL */
    Status = RtlAddAccessAllowedAce(Acl, ACL_REVISION, KEY_ALL_ACCESS, Sid[2]);
    Status |= RtlAddAccessAllowedAce(Acl, ACL_REVISION, KEY_ALL_ACCESS, Sid[3]);
    Status |= RtlAddAccessAllowedAce(Acl, ACL_REVISION, KEY_READ, Sid[0]);
    Status |= RtlAddAccessAllowedAce(Acl, ACL_REVISION, KEY_READ, Sid[1]);
    if (!NT_SUCCESS(Status)) KeBugCheckEx(REGISTRY_ERROR, 11, 5, Status, 0);

    /* Phase 5: Make the ACEs inheritable */
    Status = RtlGetAce(Acl, 0, (PVOID*)&AceHeader);
    ASSERT(NT_SUCCESS(Status));
    AceHeader->AceFlags |= CONTAINER_INHERIT_ACE;
    Status = RtlGetAce(Acl, 1, (PVOID*)&AceHeader);
    ASSERT(NT_SUCCESS(Status));
    AceHeader->AceFlags |= CONTAINER_INHERIT_ACE;
    Status = RtlGetAce(Acl, 2, (PVOID*)&AceHeader);
    ASSERT(NT_SUCCESS(Status));
    AceHeader->AceFlags |= CONTAINER_INHERIT_ACE;
    Status = RtlGetAce(Acl, 3, (PVOID*)&AceHeader);
    ASSERT(NT_SUCCESS(Status));
    AceHeader->AceFlags |= CONTAINER_INHERIT_ACE;

    /* Phase 6: Allocate the security descriptor and make space for the ACL */
    SecurityDescriptor = ExAllocatePoolWithTag(PagedPool,
                                               sizeof(SECURITY_DESCRIPTOR) +
                                               AclLength,
                                               TAG_CMSD);
    if (!SecurityDescriptor) KeBugCheckEx(REGISTRY_ERROR, 11, 6, 0, 0);

    /* Phase 6: Make a copy of the ACL */
    AclCopy = (PACL)((PISECURITY_DESCRIPTOR)SecurityDescriptor + 1);
    RtlCopyMemory(AclCopy, Acl, AclLength);

    /* Phase 7: Create the security descriptor */
    Status = RtlCreateSecurityDescriptor(SecurityDescriptor,
                                         SECURITY_DESCRIPTOR_REVISION);
    if (!NT_SUCCESS(Status)) KeBugCheckEx(REGISTRY_ERROR, 11, 7, Status, 0);

    /* Phase 8: Set the ACL as a DACL */
    Status = RtlSetDaclSecurityDescriptor(SecurityDescriptor,
                                          TRUE,
                                          AclCopy,
                                          FALSE);
    if (!NT_SUCCESS(Status)) KeBugCheckEx(REGISTRY_ERROR, 11, 8, Status, 0);

    /* Free the SIDs and original ACL */
    for (i = 0; i < 4; i++) ExFreePoolWithTag(Sid[i], TAG_CMSD);
    ExFreePoolWithTag(Acl, TAG_CMSD);

    /* Return the security descriptor */
    return SecurityDescriptor;
}

/*
 * The hives that setup makes have no security cells, and most keys are created
 * without asking for a descriptor. A key without its own cell obeys the closest
 * key above it that has one, and in the end this descriptor.
 */
static
PSECURITY_DESCRIPTOR
CmpGetDefaultSecurityDescriptor(VOID)
{
    PSECURITY_DESCRIPTOR Absolute, Relative;
    ULONG Length = 0;
    NTSTATUS Status;

    if (CmpDefaultSecurityDescriptor) return CmpDefaultSecurityDescriptor;

    Absolute = CmpHiveRootSecurityDescriptor();
    RtlSetOwnerSecurityDescriptor(Absolute, SeAliasAdminsSid, FALSE);
    RtlSetGroupSecurityDescriptor(Absolute, SeLocalSystemSid, FALSE);

    RtlAbsoluteToSelfRelativeSD(Absolute, NULL, &Length);
    Relative = ExAllocatePoolWithTag(PagedPool, Length, TAG_CMSD);
    if (!Relative)
    {
        ExFreePoolWithTag(Absolute, TAG_CMSD);
        return NULL;
    }

    Status = RtlAbsoluteToSelfRelativeSD(Absolute, Relative, &Length);
    ASSERT(NT_SUCCESS(Status));
    ExFreePoolWithTag(Absolute, TAG_CMSD);

    /* Another thread may have been faster */
    if (InterlockedCompareExchangePointer(&CmpDefaultSecurityDescriptor, Relative, NULL))
        ExFreePoolWithTag(Relative, TAG_CMSD);

    return CmpDefaultSecurityDescriptor;
}

VOID
NTAPI
CmpLockHiveSecurity(
    _In_ PHHIVE Hive)
{
    PCMHIVE CmHive = CONTAINING_RECORD(Hive, CMHIVE, Hive);

    KeEnterCriticalRegion();
    ExAcquirePushLockExclusive(&CmHive->SecurityLock);
    CmHive->HiveSecurityLockOwner = KeGetCurrentThread();
}

VOID
NTAPI
CmpUnlockHiveSecurity(
    _In_ PHHIVE Hive)
{
    PCMHIVE CmHive = CONTAINING_RECORD(Hive, CMHIVE, Hive);

    ASSERT(CmHive->HiveSecurityLockOwner == KeGetCurrentThread());
    CmHive->HiveSecurityLockOwner = NULL;
    ExReleasePushLockExclusive(&CmHive->SecurityLock);
    KeLeaveCriticalRegion();
}

/*
 * What a key says about access. It is valid while the security of its hive is
 * locked. Stored tells whether the key, or one above it, has its own cell. With
 * the lock shared, NULL also means that the cell is not in the cache yet.
 */
static
PSECURITY_DESCRIPTOR
CmpGetKeySecurityDescriptor(
    _In_ PCM_KEY_CONTROL_BLOCK Kcb,
    _In_ BOOLEAN Exclusive,
    _Out_opt_ PBOOLEAN Stored)
{
    PCM_KEY_SECURITY_CACHE Cached;
    PHHIVE Hive = Kcb->KeyHive;
    PCMHIVE CmHive = CONTAINING_RECORD(Hive, CMHIVE, Hive);
    HCELL_INDEX Security;
    PCM_KEY_NODE Node;

    if (Stored) *Stored = FALSE;

    /* The keys above the root belong to another hive, with its own lock */
    for (; Kcb && (Kcb->KeyHive == Hive); Kcb = Kcb->ParentKcb)
    {
        /* A deleted key gave its cells back */
        if (Kcb->Delete || (Kcb->KeyCell == HCELL_NIL)) continue;

        Node = (PCM_KEY_NODE)HvGetCell(Hive, Kcb->KeyCell);
        if (!Node) continue;
        Security = Node->Security;
        HvReleaseCell(Hive, Kcb->KeyCell);

        /* The node that links to another hive says nothing */
        if ((Security == HCELL_NIL) || (Kcb->Flags & KEY_HIVE_EXIT)) continue;

        Cached = Exclusive ? CmpGetSecurityCacheEntry(CmHive, Security) :
                             CmpLookupSecurityCache(CmHive, Security);
        if (!Cached)
        {
            /* A hive file can say anything. Skip the cells that are not valid. */
            if (Exclusive) continue;
            return NULL;
        }

        if (Stored) *Stored = TRUE;
        return (PSECURITY_DESCRIPTOR)&Cached->Descriptor;
    }

    return CmpGetDefaultSecurityDescriptor();
}

/* The same for those who only read it. If there is one, CmpReleaseKeySecurity goes after. */
static
PSECURITY_DESCRIPTOR
CmpAcquireKeySecurity(
    _In_ PCM_KEY_CONTROL_BLOCK Kcb,
    _Out_opt_ PBOOLEAN Stored)
{
    PCMHIVE CmHive = CONTAINING_RECORD(Kcb->KeyHive, CMHIVE, Hive);
    PSECURITY_DESCRIPTOR Descriptor;

    KeEnterCriticalRegion();
    ExAcquirePushLockShared(&CmHive->SecurityLock);
    Descriptor = CmpGetKeySecurityDescriptor(Kcb, FALSE, Stored);
    if (Descriptor) return Descriptor;
    ExReleasePushLock(&CmHive->SecurityLock);

    /* The first one that reads a cell has to put it in the cache */
    ExAcquirePushLockExclusive(&CmHive->SecurityLock);
    Descriptor = CmpGetKeySecurityDescriptor(Kcb, TRUE, Stored);
    if (Descriptor) return Descriptor;
    ExReleasePushLock(&CmHive->SecurityLock);
    KeLeaveCriticalRegion();
    return NULL;
}

static
VOID
CmpReleaseKeySecurity(
    _In_ PCM_KEY_CONTROL_BLOCK Kcb)
{
    ExReleasePushLock(&CONTAINING_RECORD(Kcb->KeyHive, CMHIVE, Hive)->SecurityLock);
    KeLeaveCriticalRegion();
}

/*
 * Keys that say the same about who may touch them share one cell, so the list
 * of security cells is searched before a new one is made.
 */
static
HCELL_INDEX
CmpFindOrCreateSecurityCell(
    _In_ PHHIVE Hive,
    _In_ HSTORAGE_TYPE StorageType,
    _In_ HCELL_INDEX Anchor,
    _In_reads_bytes_(Length) PVOID Descriptor,
    _In_ ULONG Length)
{
    PCMHIVE CmHive = CONTAINING_RECORD(Hive, CMHIVE, Hive);
    PCM_KEY_SECURITY Security, Neighbour;
    HCELL_INDEX Cell;

    Cell = CmpFindSecurityCellByDescriptor(CmHive, StorageType, Descriptor, Length);
    if (Cell != HCELL_NIL)
    {
        Security = (PCM_KEY_SECURITY)HvGetCell(Hive, Cell);
        if (!Security || !HvMarkCellDirty(Hive, Cell, FALSE)) return HCELL_NIL;

        Security->ReferenceCount++;
        HvReleaseCell(Hive, Cell);
        return Cell;
    }

    /* The volatile cells do not survive, so the others cannot point to them */
    if ((Anchor != HCELL_NIL) && (HvGetCellType(Anchor) != (ULONG)StorageType))
        Anchor = HCELL_NIL;

    if ((Anchor != HCELL_NIL) && !HvMarkCellDirty(Hive, Anchor, FALSE))
        return HCELL_NIL;

    Cell = HvAllocateCell(Hive,
                          FIELD_OFFSET(CM_KEY_SECURITY, Descriptor) + Length,
                          StorageType,
                          HCELL_NIL);
    if (Cell == HCELL_NIL) return HCELL_NIL;

    Security = (PCM_KEY_SECURITY)HvGetCell(Hive, Cell);
    ASSERT(Security);
    Security->Signature = CM_KEY_SECURITY_SIGNATURE;
    Security->Reserved = 0;
    Security->Flink = Security->Blink = Cell;
    Security->ReferenceCount = 1;
    Security->DescriptorLength = Length;
    RtlCopyMemory(&Security->Descriptor, Descriptor, Length);

    if (Anchor != HCELL_NIL)
    {
        Neighbour = (PCM_KEY_SECURITY)HvGetCell(Hive, Anchor);
        ASSERT(Neighbour);
        Security->Flink = Neighbour->Flink;
        Security->Blink = Anchor;
        Neighbour->Flink = Cell;
        HvReleaseCell(Hive, Anchor);

        Neighbour = (PCM_KEY_SECURITY)HvGetCell(Hive, Security->Flink);
        ASSERT(Neighbour);
        HvMarkCellDirty(Hive, Security->Flink, FALSE);
        Neighbour->Blink = Cell;
        HvReleaseCell(Hive, Security->Flink);
    }

    HvReleaseCell(Hive, Cell);

    /* The next key that says the same finds it here */
    CmpGetSecurityCacheEntry(CmHive, Cell);
    return Cell;
}

/* The list of security cells of a hive starts in its root key, which gets its cell now if it has none */
static
HCELL_INDEX
CmpHiveSecurityAnchor(
    _In_ PHHIVE Hive)
{
    HCELL_INDEX RootCell = Hive->BaseBlock->RootCell;
    PSECURITY_DESCRIPTOR Descriptor;
    PCM_KEY_NODE Root;
    HCELL_INDEX Anchor;

    if (RootCell == HCELL_NIL) return HCELL_NIL;

    Root = (PCM_KEY_NODE)HvGetCell(Hive, RootCell);
    if (!Root) return HCELL_NIL;

    if (Root->Security == HCELL_NIL)
    {
        Descriptor = CmpGetDefaultSecurityDescriptor();
        if (Descriptor && HvMarkCellDirty(Hive, RootCell, FALSE))
        {
            Root->Security = CmpFindOrCreateSecurityCell(Hive,
                                                         HvGetCellType(RootCell),
                                                         HCELL_NIL,
                                                         Descriptor,
                                                         RtlLengthSecurityDescriptor(Descriptor));
        }
    }

    Anchor = Root->Security;
    HvReleaseCell(Hive, RootCell);
    return Anchor;
}

static
NTSTATUS
CmpAttachSecurityCell(
    _In_ PHHIVE Hive,
    _In_ HCELL_INDEX KeyCell,
    _In_ PSECURITY_DESCRIPTOR Descriptor)
{
    HCELL_INDEX OldCell, NewCell;
    PCM_KEY_NODE Node;

    if (!HvMarkCellDirty(Hive, KeyCell, FALSE)) return STATUS_NO_LOG_SPACE;

    NewCell = CmpFindOrCreateSecurityCell(Hive,
                                          HvGetCellType(KeyCell),
                                          CmpHiveSecurityAnchor(Hive),
                                          Descriptor,
                                          RtlLengthSecurityDescriptor(Descriptor));
    if (NewCell == HCELL_NIL) return STATUS_INSUFFICIENT_RESOURCES;

    /* Allocating a cell can move the others, so the key is only looked at now */
    Node = (PCM_KEY_NODE)HvGetCell(Hive, KeyCell);
    ASSERT(Node);
    OldCell = Node->Security;
    Node->Security = NewCell;
    HvReleaseCell(Hive, KeyCell);

    /* It counts one key less, or this very key twice if nothing changed */
    if (OldCell != HCELL_NIL) CmpDereferenceSecurityCell(Hive, OldCell);
    return STATUS_SUCCESS;
}

/* Copies the descriptor of a key to a key of another hive, which nobody else uses yet */
NTSTATUS
NTAPI
CmpCopyKeySecurity(
    _In_ PHHIVE SourceHive,
    _In_ HCELL_INDEX SourceCell,
    _In_ PHHIVE DestinationHive,
    _In_ HCELL_INDEX DestinationCell)
{
    PCM_KEY_SECURITY_CACHE Cached;
    PSECURITY_DESCRIPTOR Descriptor;
    HCELL_INDEX Security;
    PCM_KEY_NODE Node;
    NTSTATUS Status;

    Node = (PCM_KEY_NODE)HvGetCell(SourceHive, SourceCell);
    if (!Node) return STATUS_INSUFFICIENT_RESOURCES;
    Security = Node->Security;
    HvReleaseCell(SourceHive, SourceCell);
    if (Security == HCELL_NIL) return STATUS_SUCCESS;

    /* The two hives may be the same one */
    CmpLockHiveSecurity(SourceHive);
    Cached = CmpGetSecurityCacheEntry(CONTAINING_RECORD(SourceHive, CMHIVE, Hive), Security);
    Descriptor = Cached ? ExAllocatePoolWithTag(PagedPool, Cached->DescriptorLength, TAG_CMSD) : NULL;
    if (Descriptor) RtlCopyMemory(Descriptor, &Cached->Descriptor, Cached->DescriptorLength);
    CmpUnlockHiveSecurity(SourceHive);
    if (!Cached) return STATUS_REGISTRY_CORRUPT;
    if (!Descriptor) return STATUS_INSUFFICIENT_RESOURCES;

    CmpLockHiveSecurity(DestinationHive);
    Status = CmpAttachSecurityCell(DestinationHive, DestinationCell, Descriptor);
    CmpUnlockHiveSecurity(DestinationHive);

    ExFreePoolWithTag(Descriptor, TAG_CMSD);
    return Status;
}

static
NTSTATUS
CmpQuerySecurityDescriptor(IN PCM_KEY_CONTROL_BLOCK Kcb,
                           IN SECURITY_INFORMATION SecurityInformation,
                           OUT PSECURITY_DESCRIPTOR SecurityDescriptor,
                           IN OUT PULONG BufferLength)
{
    PSECURITY_DESCRIPTOR Current;
    NTSTATUS Status;

    Current = CmpAcquireKeySecurity(Kcb, NULL);
    if (!Current) return STATUS_INSUFFICIENT_RESOURCES;

    Status = SeQuerySecurityDescriptorInfo(&SecurityInformation,
                                           SecurityDescriptor,
                                           BufferLength,
                                           &Current);
    CmpReleaseKeySecurity(Kcb);
    return Status;
}

static
NTSTATUS
CmpSetSecurityDescriptor(IN PCM_KEY_CONTROL_BLOCK Kcb,
                         IN PSECURITY_INFORMATION SecurityInformation,
                         IN PSECURITY_DESCRIPTOR SecurityDescriptor,
                         IN POOL_TYPE PoolType,
                         IN PGENERIC_MAPPING GenericMapping)
{
    PSECURITY_DESCRIPTOR Current, Original, Working = NULL;
    LARGE_INTEGER TimeStamp;
    PCM_KEY_NODE Node;
    NTSTATUS Status;
    ULONG Length;

    if (Kcb->ExtFlags & CM_KCB_READ_ONLY_KEY) return STATUS_ACCESS_DENIED;

    CmpLockHiveFlusherShared((PCMHIVE)Kcb->KeyHive);
    CmpLockHiveSecurity(Kcb->KeyHive);

    Status = STATUS_INSUFFICIENT_RESOURCES;
    Current = CmpGetKeySecurityDescriptor(Kcb, TRUE, NULL);
    if (!Current) goto Exit;

    /* Change a copy: the current one may be shared with other keys */
    Length = RtlLengthSecurityDescriptor(Current);
    Original = Working = ExAllocatePoolWithTag(PoolType, Length, TAG_CMSD);
    if (!Working) goto Exit;
    RtlCopyMemory(Working, Current, Length);

    Status = SeSetSecurityDescriptorInfo(NULL,
                                         SecurityInformation,
                                         SecurityDescriptor,
                                         &Working,
                                         PoolType,
                                         GenericMapping);
    if (NT_SUCCESS(Status))
    {
        Status = CmpAttachSecurityCell(Kcb->KeyHive, Kcb->KeyCell, Working);
        if (NT_SUCCESS(Status))
        {
            KeQuerySystemTime(&TimeStamp);
            Node = (PCM_KEY_NODE)HvGetCell(Kcb->KeyHive, Kcb->KeyCell);
            if (Node)
            {
                Node->LastWriteTime = TimeStamp;
                HvReleaseCell(Kcb->KeyHive, Kcb->KeyCell);
            }
            Kcb->KcbLastWriteTime = TimeStamp;
        }

        /* The new one came from the pool, and the old one was not freed */
        if (Working != Original) ExFreePool(Working);
    }
    ExFreePoolWithTag(Original, TAG_CMSD);

Exit:
    CmpUnlockHiveSecurity(Kcb->KeyHive);
    CmpUnlockHiveFlusher((PCMHIVE)Kcb->KeyHive);
    return Status;
}

NTSTATUS
CmpAssignSecurityDescriptor(IN PCM_KEY_CONTROL_BLOCK Kcb,
                            IN PSECURITY_DESCRIPTOR SecurityDescriptor)
{
    NTSTATUS Status;

    if (!SecurityDescriptor) return STATUS_SUCCESS;

    CmpLockHiveSecurity(Kcb->KeyHive);
    Status = CmpAttachSecurityCell(Kcb->KeyHive, Kcb->KeyCell, SecurityDescriptor);
    CmpUnlockHiveSecurity(Kcb->KeyHive);
    return Status;
}

/*
 * The descriptor of a key that is going to be created, from what the caller asks
 * for and what the parent says. If neither says anything there is none: the key
 * will have no cell and obey its parent.
 */
NTSTATUS
NTAPI
CmpGetNewKeySecurity(
    _In_ PCM_KEY_CONTROL_BLOCK ParentKcb,
    _In_ PACCESS_STATE AccessState,
    _Out_ PSECURITY_DESCRIPTOR *Assigned)
{
    PSECURITY_DESCRIPTOR Parent;
    NTSTATUS Status = STATUS_SUCCESS;
    BOOLEAN Stored;

    *Assigned = NULL;

    Parent = CmpAcquireKeySecurity(ParentKcb, &Stored);
    if (!Parent) return STATUS_INSUFFICIENT_RESOURCES;

    if (AccessState->SecurityDescriptor || Stored)
    {
        Status = SeAssignSecurity(Parent,
                                  AccessState->SecurityDescriptor,
                                  Assigned,
                                  TRUE,
                                  &AccessState->SubjectSecurityContext,
                                  &CmpKeyObjectType->TypeInfo.GenericMapping,
                                  PagedPool);
    }

    CmpReleaseKeySecurity(ParentKcb);
    return Status;
}

/* Whether the caller may create a key under this one */
NTSTATUS
NTAPI
CmpCheckCreateAccess(
    _In_ PCM_KEY_CONTROL_BLOCK ParentKcb,
    _In_ PACCESS_STATE AccessState,
    _In_ KPROCESSOR_MODE AccessMode,
    _In_ BOOLEAN CreateLink)
{
    PSECURITY_DESCRIPTOR Descriptor;
    NTSTATUS Status = STATUS_SUCCESS;
    ACCESS_MASK Granted;

    if (AccessMode == KernelMode) return STATUS_SUCCESS;

    Descriptor = CmpAcquireKeySecurity(ParentKcb, NULL);
    if (!Descriptor) return STATUS_INSUFFICIENT_RESOURCES;

    SeLockSubjectContext(&AccessState->SubjectSecurityContext);
    SeAccessCheck(Descriptor,
                  &AccessState->SubjectSecurityContext,
                  TRUE,
                  KEY_CREATE_SUB_KEY | (CreateLink ? KEY_CREATE_LINK : 0),
                  0,
                  NULL,
                  &CmpKeyObjectType->TypeInfo.GenericMapping,
                  AccessMode,
                  &Granted,
                  &Status);
    SeUnlockSubjectContext(&AccessState->SubjectSecurityContext);

    CmpReleaseKeySecurity(ParentKcb);
    return Status;
}

/* Whether the caller may open this key with the access it asks for */
NTSTATUS
NTAPI
CmpCheckOpenAccess(
    _In_ PCM_KEY_CONTROL_BLOCK Kcb,
    _Inout_ PACCESS_STATE AccessState,
    _In_ KPROCESSOR_MODE AccessMode)
{
    PSECURITY_DESCRIPTOR Descriptor;
    PPRIVILEGE_SET Privileges = NULL;
    NTSTATUS Status = STATUS_SUCCESS;
    ACCESS_MASK Granted = 0;
    BOOLEAN Allowed;

    Descriptor = CmpAcquireKeySecurity(Kcb, NULL);
    if (!Descriptor) return STATUS_INSUFFICIENT_RESOURCES;

    SeLockSubjectContext(&AccessState->SubjectSecurityContext);
    Allowed = SeAccessCheck(Descriptor,
                            &AccessState->SubjectSecurityContext,
                            TRUE,
                            AccessState->RemainingDesiredAccess,
                            AccessState->PreviouslyGrantedAccess,
                            &Privileges,
                            &CmpKeyObjectType->TypeInfo.GenericMapping,
                            AccessMode,
                            &Granted,
                            &Status);
    SeUnlockSubjectContext(&AccessState->SubjectSecurityContext);
    CmpReleaseKeySecurity(Kcb);

    if (Privileges)
    {
        SeAppendPrivileges(AccessState, Privileges);
        SeFreePrivileges(Privileges);
    }

    if (!Allowed) return Status;

    AccessState->RemainingDesiredAccess &= ~(Granted | MAXIMUM_ALLOWED);
    AccessState->PreviouslyGrantedAccess |= Granted;
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
CmpSecurityMethod(IN PVOID ObjectBody,
                  IN SECURITY_OPERATION_CODE OperationCode,
                  IN PSECURITY_INFORMATION SecurityInformation,
                  IN OUT PSECURITY_DESCRIPTOR SecurityDescriptor,
                  IN OUT PULONG BufferLength,
                  IN OUT PSECURITY_DESCRIPTOR *OldSecurityDescriptor,
                  IN POOL_TYPE PoolType,
                  IN PGENERIC_MAPPING GenericMapping,
                  IN KPROCESSOR_MODE AccessMode)
{
    PCM_KEY_CONTROL_BLOCK Kcb;
    NTSTATUS Status = STATUS_SUCCESS;

    DBG_UNREFERENCED_PARAMETER(OldSecurityDescriptor);
    DBG_UNREFERENCED_PARAMETER(GenericMapping);

    Kcb = ((PCM_KEY_BODY)ObjectBody)->KeyControlBlock;

    /* Acquire the hive lock */
    CmpLockRegistry();

    /* Acquire the KCB lock */
    if (OperationCode == QuerySecurityDescriptor)
    {
        /* Avoid recursive locking if somebody already holds it */
        if (!((PCM_KEY_BODY)ObjectBody)->KcbLocked)
        {
            CmpAcquireKcbLockShared(Kcb);
        }
    }
    else
    {
        ASSERT(!((PCM_KEY_BODY)ObjectBody)->KcbLocked);
        CmpAcquireKcbLockExclusive(Kcb);
    }

    /* Don't touch deleted keys */
    if (Kcb->Delete)
    {
        /* Release the KCB lock */
        CmpReleaseKcbLock(Kcb);

        /* Release the hive lock */
        CmpUnlockRegistry();
        return STATUS_KEY_DELETED;
    }

    switch (OperationCode)
    {
        case SetSecurityDescriptor:
            DPRINT("Set security descriptor\n");
            ASSERT((PoolType == PagedPool) || (PoolType == NonPagedPool));
            Status = CmpSetSecurityDescriptor(Kcb,
                                              SecurityInformation,
                                              SecurityDescriptor,
                                              PoolType,
                                              GenericMapping);
            if (NT_SUCCESS(Status)) CmpReportNotify(Kcb, REG_NOTIFY_CHANGE_SECURITY);
            break;

        case QuerySecurityDescriptor:
            DPRINT("Query security descriptor\n");
            Status = CmpQuerySecurityDescriptor(Kcb,
                                                *SecurityInformation,
                                                SecurityDescriptor,
                                                BufferLength);
            break;

        case DeleteSecurityDescriptor:
            /* The cell belongs to the key, not to this object */
            DPRINT("Delete security descriptor\n");
            break;

        case AssignSecurityDescriptor:
            DPRINT("Assign security descriptor\n");
            CmpLockHiveFlusherShared((PCMHIVE)Kcb->KeyHive);
            Status = CmpAssignSecurityDescriptor(Kcb,
                                                 SecurityDescriptor);
            CmpUnlockHiveFlusher((PCMHIVE)Kcb->KeyHive);
            break;

        default:
            KeBugCheckEx(SECURITY_SYSTEM, 0, STATUS_INVALID_PARAMETER, 0, 0);
    }

    /*
     * Release the KCB lock, but only if we locked it ourselves and
     * nobody else was locking it by themselves.
     */
    if (!((PCM_KEY_BODY)ObjectBody)->KcbLocked)
    {
        CmpReleaseKcbLock(Kcb);
    }

    /* Release the hive lock */
    CmpUnlockRegistry();

    return Status;
}
