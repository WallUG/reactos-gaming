/*
 * PROJECT:     ReactOS
 * LICENSE:     GPL-2.0-or-later
 * PURPOSE:     Shared interrupt routing tables for the x86 HALs
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <hal.h>
#define NDEBUG
#include <debug.h>

/*
 * 0xFF means "this source IRQ has no MADT interrupt override". The ACPI
 * component fills the table in and invalidates the identity entry of the
 * target global IRQ, so that an override like 11 -> 9 can not be shadowed
 * by the identity entry of IRQ 9.
 */
ULONG HalpPicVectorRedirect[16] =
{
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

UCHAR HalpPicPolarity[16] = {0};

UCHAR HalpPicTrigger[16] = {0};
