/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/ke/freeze.c
 * PURPOSE:         Routines for freezing and unfreezing processors for
 *                  kernel debugger synchronization.
 * PROGRAMMERS:     Alex Ionescu (alex.ionescu@reactos.org)
 */

/* INCLUDES *******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* GLOBALS ********************************************************************/

/* Freeze data */
KIRQL KiOldIrql;
ULONG KiFreezeFlag;

/* FUNCTIONS ******************************************************************/

BOOLEAN
NTAPI
KeFreezeExecution(IN PKTRAP_FRAME TrapFrame,
                  IN PKEXCEPTION_FRAME ExceptionFrame)
{
    BOOLEAN Enable;
    KIRQL OldIrql;

#ifndef CONFIG_SMP
    UNREFERENCED_PARAMETER(TrapFrame);
    UNREFERENCED_PARAMETER(ExceptionFrame);
#endif

    /* Disable interrupts and get previous state */
    Enable = KeDisableInterrupts();

#ifndef CONFIG_SMP
    KiFreezeFlag = 4;

    /* Raise IRQL if we have to */
    OldIrql = KeGetCurrentIrql();
    if (OldIrql < DISPATCH_LEVEL)
        OldIrql = KeRaiseIrqlToDpcLevel();
#else
    /* Raise IRQL to HIGH_LEVEL */
    KeRaiseIrql(HIGH_LEVEL, &OldIrql);

    /* Architecture specific freeze code (sets KiFreezeFlag once owner) */
    KxFreezeExecution();
#endif

    /* Save the old IRQL to be restored on outer unfreeze */
#if (defined(_M_IX86) || defined(_M_AMD64)) && defined(CONFIG_SMP)
    if (!KiIsFreezeRecursive())
        KiOldIrql = OldIrql;
#else
    KiOldIrql = OldIrql;
#endif

    /* Return whether interrupts were enabled */
    return Enable;
}

VOID
NTAPI
KeThawExecution(IN BOOLEAN Enable)
{
    KIRQL OldIrql;
#if (defined(_M_IX86) || defined(_M_AMD64)) && defined(CONFIG_SMP)
    BOOLEAN Recursive = KiIsFreezeRecursive();
#else
    BOOLEAN Recursive = FALSE;
#endif

    OldIrql = KiOldIrql;
    if (!Recursive)
    {
        /* Clear the freeze flag while we still own the freeze */
        KiFreezeFlag = 0;

        /* Cleanup CPU caches */
        KeFlushCurrentTb();
    }

#ifdef CONFIG_SMP
    /* Architecture specific thaw code */
    KxThawExecution();
#endif

    if (!Recursive)
    {
        /* Restore the old IRQL */
#ifndef CONFIG_SMP
        if (OldIrql < DISPATCH_LEVEL)
#endif
        KeLowerIrql(OldIrql);
    }

    /* Re-enable interrupts */
    KeRestoreInterrupts(Enable);
}
