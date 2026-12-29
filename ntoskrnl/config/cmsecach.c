/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/config/cmsecach.c
 * PURPOSE:         Configuration Manager - Security Cache
 * PROGRAMMERS:     Alex Ionescu (alex.ionescu@reactos.org)
 *                  Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *
 * The cache comes from LiberNT (ntos/config/cmsecurecache.c, GPL-3.0-or-later).
 */

/* INCLUDES ******************************************************************/

#include "ntoskrnl.h"
#define NDEBUG
#include "debug.h"

/* GLOBALS *******************************************************************/

#define CMP_SECURITY_CACHE_GROW 37

/* FUNCTIONS *****************************************************************/

/*
 * Keys that say the same thing about access share one cell, so a descriptor
 * is looked for by what it says rather than by where it is.
 */
static
ULONG
CmpSecurityHash(
    _In_reads_bytes_(Length) PVOID Descriptor,
    _In_ ULONG Length)
{
    PUCHAR Bytes = Descriptor;
    ULONG ConvKey = Length;
    ULONG i;

    for (i = 0; i < Length; i++)
    {
        ConvKey = (ConvKey * 37) + Bytes[i];
    }

    return ConvKey;
}

/* The array is kept in cell order so that one cell is found by halving */
static
BOOLEAN
CmpFindSecurityCacheIndex(
    _In_ PCMHIVE Hive,
    _In_ HCELL_INDEX Cell,
    _Out_ PULONG Index)
{
    ULONG Low = 0;
    ULONG High;
    ULONG Middle;
    LONG Hint;

    *Index = 0;

    if (Hive->SecurityCount == 0) return FALSE;

    High = Hive->SecurityCount - 1;

    /* Read it once: with the lock shared, others are changing it */
    Hint = *(volatile LONG *)&Hive->SecurityHitHint;
    if (Hint >= 0 &&
        (ULONG)Hint < Hive->SecurityCount &&
        Hive->SecurityCache[Hint].Cell == Cell)
    {
        *Index = (ULONG)Hint;
        return TRUE;
    }

    while (Low <= High)
    {
        Middle = Low + (High - Low) / 2;

        if (Hive->SecurityCache[Middle].Cell == Cell)
        {
            *Index = Middle;
            Hive->SecurityHitHint = (LONG)Middle;
            return TRUE;
        }

        if (Hive->SecurityCache[Middle].Cell < Cell)
        {
            Low = Middle + 1;
            continue;
        }

        if (Middle == 0) break;
        High = Middle - 1;
    }

    *Index = Low;
    return FALSE;
}

static
BOOLEAN
CmpGrowSecurityCache(
    _In_ PCMHIVE Hive)
{
    PCM_KEY_SECURITY_CACHE_ENTRY Table;
    ULONG Size;

    if (Hive->SecurityCount < Hive->SecurityCacheSize) return TRUE;

    Size = Hive->SecurityCacheSize + CMP_SECURITY_CACHE_GROW;

    Table = ExAllocatePoolWithTag(PagedPool,
                                  Size * sizeof(CM_KEY_SECURITY_CACHE_ENTRY),
                                  TAG_CMSD);
    if (Table == NULL) return FALSE;

    if (Hive->SecurityCache != NULL)
    {
        RtlCopyMemory(Table,
                      Hive->SecurityCache,
                      Hive->SecurityCount *
                          sizeof(CM_KEY_SECURITY_CACHE_ENTRY));
        ExFreePoolWithTag(Hive->SecurityCache, TAG_CMSD);
    }

    Hive->SecurityCache = Table;
    Hive->SecurityCacheSize = Size;
    return TRUE;
}

static
BOOLEAN
CmpInsertSecurityCacheEntry(
    _In_ PCMHIVE Hive,
    _In_ ULONG Index,
    _In_ HCELL_INDEX Cell,
    _In_ PCM_KEY_SECURITY_CACHE Cached)
{
    ULONG Move;

    if (!CmpGrowSecurityCache(Hive)) return FALSE;

    Move = Hive->SecurityCount - Index;

    if (Move != 0)
    {
        RtlMoveMemory(&Hive->SecurityCache[Index + 1],
                      &Hive->SecurityCache[Index],
                      Move * sizeof(CM_KEY_SECURITY_CACHE_ENTRY));
    }

    Hive->SecurityCache[Index].Cell = Cell;
    Hive->SecurityCache[Index].CachedSecurity = Cached;
    Hive->SecurityCount++;
    Hive->SecurityHitHint = (LONG)Index;

    InsertTailList(&Hive->SecurityHash[Cached->ConvKey %
                                       CMP_SECURITY_HASH_LISTS],
                   &Cached->List);
    return TRUE;
}

static
VOID
CmpRemoveSecurityCacheIndex(
    _In_ PCMHIVE Hive,
    _In_ ULONG Index)
{
    PCM_KEY_SECURITY_CACHE Cached;
    ULONG Move;

    Cached = Hive->SecurityCache[Index].CachedSecurity;

    if (Cached != NULL)
    {
        RemoveEntryList(&Cached->List);
        ExFreePoolWithTag(Cached, TAG_CMSD);
    }

    Move = Hive->SecurityCount - Index - 1;

    if (Move != 0)
    {
        RtlMoveMemory(&Hive->SecurityCache[Index],
                      &Hive->SecurityCache[Index + 1],
                      Move * sizeof(CM_KEY_SECURITY_CACHE_ENTRY));
    }

    Hive->SecurityCount--;
    Hive->SecurityHitHint = -1;
}

/* A hive file can say anything, so what its cell calls a descriptor has to be a whole one */
static
BOOLEAN
CmpIsSecurityCellValid(
    _In_ PHHIVE Hive,
    _In_ PCM_KEY_SECURITY Security)
{
    ULONG Size = HvGetCellSize(Hive, Security);

    return Size >= sizeof(CM_KEY_SECURITY) &&
           Security->Signature == CM_KEY_SECURITY_SIGNATURE &&
           Security->DescriptorLength <= Size - FIELD_OFFSET(CM_KEY_SECURITY, Descriptor) &&
           RtlValidRelativeSecurityDescriptor(&Security->Descriptor, Security->DescriptorLength, 0);
}

/* Takes a copy of what the cell says, which the hive then owns */
static
PCM_KEY_SECURITY_CACHE
CmpBuildSecurityCacheEntry(
    _In_ PHHIVE Hive,
    _In_ HCELL_INDEX Cell)
{
    PCM_KEY_SECURITY_CACHE Cached;
    PCM_KEY_SECURITY Security;
    SIZE_T Size;
    ULONG Length;

    if (!HvIsCellAllocated(Hive, Cell)) return NULL;

    Security = (PCM_KEY_SECURITY)HvGetCell(Hive, Cell);
    if (Security == NULL) return NULL;

    if (!CmpIsSecurityCellValid(Hive, Security))
    {
        HvReleaseCell(Hive, Cell);
        return NULL;
    }

    Length = Security->DescriptorLength;
    Size = FIELD_OFFSET(CM_KEY_SECURITY_CACHE, Descriptor) + Length;

    Cached = ExAllocatePoolWithTag(PagedPool, Size, TAG_CMSD);
    if (Cached == NULL)
    {
        HvReleaseCell(Hive, Cell);
        return NULL;
    }

    Cached->Cell = Cell;
    Cached->DescriptorLength = Length;
    RtlCopyMemory(&Cached->Descriptor, &Security->Descriptor, Length);
    Cached->ConvKey = CmpSecurityHash(&Cached->Descriptor, Length);

    HvReleaseCell(Hive, Cell);
    return Cached;
}

VOID
NTAPI
CmpInitSecurityCache(IN PCMHIVE Hive)
{
    ULONG i;

    /* Reset data */
    Hive->SecurityCount = 0;
    Hive->SecurityCacheSize = 0;
    Hive->SecurityHitHint = -1;
    Hive->SecurityCache = NULL;

    /* Loop every security hash */
    for (i = 0; i < CMP_SECURITY_HASH_LISTS; i++)
    {
        /* Initialize it */
        InitializeListHead(&Hive->SecurityHash[i]);
    }
}

VOID
NTAPI
CmpDestroySecurityCache(IN PCMHIVE Hive)
{
    /* Every entry is also in one of the hash lists */
    while (Hive->SecurityCount)
        CmpRemoveSecurityCacheIndex(Hive, Hive->SecurityCount - 1);

    if (Hive->SecurityCache) ExFreePoolWithTag(Hive->SecurityCache, TAG_CMSD);

    /* Reset data */
    Hive->SecurityCount = 0;
    Hive->SecurityCacheSize = 0;
    Hive->SecurityHitHint = -1;
    Hive->SecurityCache = NULL;
}

/* Only looks, so the lock can be shared */
PCM_KEY_SECURITY_CACHE
NTAPI
CmpLookupSecurityCache(
    _In_ PCMHIVE Hive,
    _In_ HCELL_INDEX Cell)
{
    ULONG Index;

    if (!CmpFindSecurityCacheIndex(Hive, Cell, &Index)) return NULL;
    return Hive->SecurityCache[Index].CachedSecurity;
}

/*
 * What a key says about access, as a copy the hive owns. Every caller reads
 * it from here, so nobody depends on a cell staying mapped.
 */
PCM_KEY_SECURITY_CACHE
NTAPI
CmpGetSecurityCacheEntry(
    _In_ PCMHIVE Hive,
    _In_ HCELL_INDEX Cell)
{
    PCM_KEY_SECURITY_CACHE Cached;
    ULONG Index;

    if (Cell == HCELL_NIL) return NULL;

    if (CmpFindSecurityCacheIndex(Hive, Cell, &Index))
    {
        return Hive->SecurityCache[Index].CachedSecurity;
    }

    Cached = CmpBuildSecurityCacheEntry(&Hive->Hive, Cell);
    if (Cached == NULL) return NULL;

    if (!CmpInsertSecurityCacheEntry(Hive, Index, Cell, Cached))
    {
        ExFreePoolWithTag(Cached, TAG_CMSD);
        return NULL;
    }

    return Cached;
}

VOID
NTAPI
CmpRemoveFromSecurityCache(
    _In_ PHHIVE Hive,
    _In_ HCELL_INDEX SecurityCell)
{
    PCMHIVE CmHive = CONTAINING_RECORD(Hive, CMHIVE, Hive);
    ULONG Index;

    if (CmpFindSecurityCacheIndex(CmHive, SecurityCell, &Index))
        CmpRemoveSecurityCacheIndex(CmHive, Index);
}

/*
 * Looks through what the hive already says about access for a descriptor that
 * says exactly the same thing, so one cell can serve many keys.
 */
HCELL_INDEX
NTAPI
CmpFindSecurityCellByDescriptor(
    _In_ PCMHIVE Hive,
    _In_ HSTORAGE_TYPE StorageType,
    _In_reads_bytes_(Length) PVOID Descriptor,
    _In_ ULONG Length)
{
    PCM_KEY_SECURITY_CACHE Cached;
    PLIST_ENTRY Entry;
    PLIST_ENTRY Head;
    ULONG ConvKey;

    ConvKey = CmpSecurityHash(Descriptor, Length);
    Head = &Hive->SecurityHash[ConvKey % CMP_SECURITY_HASH_LISTS];

    for (Entry = Head->Flink; Entry != Head; Entry = Entry->Flink)
    {
        Cached = CONTAINING_RECORD(Entry, CM_KEY_SECURITY_CACHE, List);

        if (Cached->ConvKey != ConvKey) continue;
        if (HvGetCellType(Cached->Cell) != (ULONG)StorageType) continue;
        if (Cached->DescriptorLength != Length) continue;
        if (RtlCompareMemory(&Cached->Descriptor,
                             Descriptor,
                             Length) != Length)
        {
            continue;
        }

        return Cached->Cell;
    }

    return HCELL_NIL;
}

/* EOF */
