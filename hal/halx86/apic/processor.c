/*
 * PROJECT:     ReactOS Hardware Abstraction Layer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     HAL Processor Routines
 * COPYRIGHT:   Copyright 2010 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

/* INCLUDES ******************************************************************/

#include <hal.h>
#define NDEBUG
#include <debug.h>

KAFFINITY HalpActiveProcessors;
KAFFINITY HalpDefaultInterruptAffinity;

#ifndef _M_AMD64
extern const UCHAR HalpIRQLtoTPR[32];
#endif

/* PRIVATE FUNCTIONS *********************************************************/

VOID
NTAPI
HaliHaltSystem(VOID)
{
    /* Disable interrupts and halt the CPU */
    _disable();
    __halt();
}

/* FUNCTIONS *****************************************************************/

/*
 * @implemented
 */
BOOLEAN
NTAPI
HalAllProcessorsStarted(VOID)
{
    /* Do nothing */
    return TRUE;
}

/*
 * @implemented
 */
VOID
NTAPI
HalProcessorIdle(VOID)
{
#ifndef _M_AMD64
    {
        PKPCR Pcr = (PKPCR)__readfsdword(FIELD_OFFSET(KPCR, SelfPcr));
        ULONG Irql = (ULONG)__readfsbyte(FIELD_OFFSET(KPCR, Irql));
        if (Irql > 31) Irql = 31;
        if (Irql < *(volatile ULONG *)&Pcr->IRR)
        {
            *(volatile ULONG *)&Pcr->IRR = (KIRQL)Irql;
            *(volatile ULONG *)(0xFFFE0000 + 0x80) = HalpIRQLtoTPR[Irql];
        }
    }
#endif

    /* Enable interrupts and halt the processor */
    _enable();
    __halt();
}

/* EOF */
