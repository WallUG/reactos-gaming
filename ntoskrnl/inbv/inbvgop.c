/*
 * PROJECT:     ReactOS Gaming Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Firmware frame buffer queries of the WDDM 3.2 graphics kernel
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * The entry points are the ones of ntos/inbv of LiberNT. This system boots
 * from the BIOS and its boot video driver only drives a VGA, so there is no
 * firmware frame buffer to describe and every query says so. The loader block
 * will bring one when the system boots from UEFI.
 */

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#include <wddm/nt10inbv.h>

#define NDEBUG
#include <debug.h>

/* PUBLIC FUNCTIONS **********************************************************/

BOOLEAN
NTAPI
InbvHasValidGopFrameBuffer(VOID)
{
    return FALSE;
}

BOOLEAN
NTAPI
InbvGetGopFrameBufferInfo(
    _Out_ PLOADER_PARAMETER_FRAMEBUFFER FrameBufferInfo)
{
    UNREFERENCED_PARAMETER(FrameBufferInfo);
    return FALSE;
}

BOOLEAN
NTAPI
InbvGetGopPciLocation(
    _Out_ PULONG Segment,
    _Out_ PULONG BusNumber,
    _Out_ PULONG Address)
{
    UNREFERENCED_PARAMETER(Segment);
    UNREFERENCED_PARAMETER(BusNumber);
    UNREFERENCED_PARAMETER(Address);
    return FALSE;
}

/* The VGA boot driver cannot draw to a linear frame buffer */
NTSTATUS
NTAPI
InbvSetVirtualFrameBuffer(
    _In_opt_ PINBV_VIRTUAL_FRAME_BUFFER VirtualFrameBuffer)
{
    return VirtualFrameBuffer ? STATUS_NOT_SUPPORTED : STATUS_SUCCESS;
}

NTSTATUS
NTAPI
InbvSetDisplayWriteRoutine(
    _In_opt_ PVID_DISPLAY_WRITE_ROUTINE Routine,
    _In_ ULONG ShownWidth,
    _In_ ULONG ShownHeight)
{
    UNREFERENCED_PARAMETER(ShownWidth);
    UNREFERENCED_PARAMETER(ShownHeight);
    return Routine ? STATUS_NOT_SUPPORTED : STATUS_SUCCESS;
}

NTSTATUS
NTAPI
InbvQueryBootScreen(
    _Out_writes_bytes_opt_(*Height * Stride) PVOID Bits,
    _In_ LONG Stride,
    _Inout_ PULONG Width,
    _Inout_ PULONG Height)
{
    UNREFERENCED_PARAMETER(Bits);
    UNREFERENCED_PARAMETER(Stride);
    UNREFERENCED_PARAMETER(Width);
    UNREFERENCED_PARAMETER(Height);
    return STATUS_NOT_FOUND;
}

NTSTATUS
NTAPI
InbvCopyBootScreen(
    _Out_writes_bytes_(Height * Stride) PVOID Bits,
    _In_ LONG Stride,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    UNREFERENCED_PARAMETER(Bits);
    UNREFERENCED_PARAMETER(Stride);
    UNREFERENCED_PARAMETER(Width);
    UNREFERENCED_PARAMETER(Height);
    return STATUS_NOT_FOUND;
}

/* EOF */
