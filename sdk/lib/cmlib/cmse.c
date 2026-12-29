/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            lib/cmlib/cmse.c
 * PURPOSE:         Configuration Manager Library - Security Subsystem Interface
 * PROGRAMMERS:     Hermes Belusca-Maito (hermes.belusca@sfr.fr)
 */

/* INCLUDES ******************************************************************/

#include "cmlib.h"
#define NDEBUG
#include <debug.h>

/* FUNCTIONS *****************************************************************/

VOID
NTAPI
CmpRemoveSecurityCellList(IN PHHIVE Hive,
                          IN HCELL_INDEX SecurityCell)
{
    PCM_KEY_SECURITY SecurityData, FlinkCell, BlinkCell;

    PAGED_CODE();

    // ASSERT( (((PCMHIVE)Hive)->HiveSecurityLockOwner == KeGetCurrentThread()) || (CmpTestRegistryLockExclusive() == TRUE) );

    SecurityData = (PCM_KEY_SECURITY)HvGetCell(Hive, SecurityCell);
    if (!SecurityData) return;

    FlinkCell = (PCM_KEY_SECURITY)HvGetCell(Hive, SecurityData->Flink);
    if (!FlinkCell)
    {
        HvReleaseCell(Hive, SecurityCell);
        return;
    }

    BlinkCell = (PCM_KEY_SECURITY)HvGetCell(Hive, SecurityData->Blink);
    if (!BlinkCell)
    {
        HvReleaseCell(Hive, SecurityData->Flink);
        HvReleaseCell(Hive, SecurityCell);
        return;
    }

    /* Sanity checks */
    ASSERT(FlinkCell->Blink == SecurityCell);
    ASSERT(BlinkCell->Flink == SecurityCell);

    /* Unlink the security block and free it */
    FlinkCell->Blink = SecurityData->Blink;
    BlinkCell->Flink = SecurityData->Flink;
    CmpRemoveFromSecurityCache(Hive, SecurityCell);

    /* Release the cells */
    HvReleaseCell(Hive, SecurityData->Blink);
    HvReleaseCell(Hive, SecurityData->Flink);
    HvReleaseCell(Hive, SecurityCell);
}

/* One key less uses this cell. The security of the hive is locked. */
VOID
NTAPI
CmpDereferenceSecurityCell(IN PHHIVE Hive,
                           IN HCELL_INDEX SecurityCell)
{
    PCM_KEY_SECURITY SecurityData;

    PAGED_CODE();

    if (!HvIsCellAllocated(Hive, SecurityCell)) return;

    SecurityData = (PCM_KEY_SECURITY)HvGetCell(Hive, SecurityCell);
    if (!SecurityData) return;

    /* The other keys that use a damaged cell keep it */
    if (SecurityData->Signature != CM_KEY_SECURITY_SIGNATURE)
    {
        DPRINT1("Security cell 0x%08x is not valid\n", SecurityCell);
        HvReleaseCell(Hive, SecurityCell);
        return;
    }

    HvMarkCellDirty(Hive, SecurityCell, FALSE);

    if (SecurityData->ReferenceCount > 1)
    {
        SecurityData->ReferenceCount--;
        HvReleaseCell(Hive, SecurityCell);
        return;
    }

    HvMarkCellDirty(Hive, SecurityData->Flink, FALSE);
    HvMarkCellDirty(Hive, SecurityData->Blink, FALSE);
    CmpRemoveSecurityCellList(Hive, SecurityCell);
    HvReleaseCell(Hive, SecurityCell);
    HvFreeCell(Hive, SecurityCell);
}

VOID
NTAPI
CmpFreeSecurityDescriptor(IN PHHIVE Hive,
                          IN HCELL_INDEX Cell)
{
    PCM_KEY_NODE CellData;

    PAGED_CODE();

    CellData = (PCM_KEY_NODE)HvGetCell(Hive, Cell);
    if (!CellData) return;

    ASSERT(CellData->Signature == CM_KEY_NODE_SIGNATURE);

    /* The keys that setup makes, and those that say nothing, have no security block */
    if (CellData->Security != HCELL_NIL)
    {
        CmpLockHiveSecurity(Hive);
        CmpDereferenceSecurityCell(Hive, CellData->Security);
        CellData->Security = HCELL_NIL;
        CmpUnlockHiveSecurity(Hive);
    }

    HvReleaseCell(Hive, Cell);
}
