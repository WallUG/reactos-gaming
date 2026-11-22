/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Processor freeze support for i386
 * COPYRIGHT:
 */

/* INCLUDES *******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

static LONG KxFreezeLowerCount[MAXIMUM_PROCESSORS];

VOID
NTAPI
KxFreezeExecution(
    VOID)
{
    if (KeGetCurrentIrql() > DISPATCH_LEVEL)
    {
        KeLowerIrql(DISPATCH_LEVEL);
        KxFreezeLowerCount[KeGetCurrentProcessorNumber()]++;
    }
}

VOID
NTAPI
KxThawExecution(
    VOID)
{
    ULONG Cpu = KeGetCurrentProcessorNumber();
    if (KxFreezeLowerCount[Cpu] > 0)
    {
        KIRQL OldIrql;
        KxFreezeLowerCount[Cpu]--;
        KeRaiseIrql(HIGH_LEVEL, &OldIrql);
    }
}

KCONTINUE_STATUS
NTAPI
KxSwitchKdProcessor(
    _In_ ULONG ProcessorIndex)
{
    UNREFERENCED_PARAMETER(ProcessorIndex);
    return ContinueError;
}
