/*
 * PROJECT:     ReactOS Gaming Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Firmware frame buffer queries of the WDDM 3.2 graphics kernel
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * The entry points are the ones of ntos/inbv of LiberNT. FreeLoader describes
 * the frame buffer of the UEFI firmware in the hardware tree of the loader
 * block, which is where the boot video driver finds it. A boot from the BIOS
 * leaves a VGA mode and there is nothing to describe.
 */

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#include <wddm/nt10inbv.h>
#include <drivers/bootvid/framebuf.h>

#define NDEBUG
#include <debug.h>

/* GLOBALS *******************************************************************/

static LOADER_PARAMETER_FRAMEBUFFER InbvGopFrameBuffer;
static BOOLEAN InbvGopFrameBufferValid = FALSE;

/* PRIVATE FUNCTIONS *********************************************************/

/* The loader block goes away once the system has started, so this keeps a copy */
CODE_SEG("INIT")
VOID
NTAPI
InbvCaptureGopFrameBuffer(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock)
{
    PCONFIGURATION_COMPONENT_DATA Entry;
    PCM_PARTIAL_RESOURCE_LIST List;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor, Memory = NULL;
    PCM_FRAMEBUF_DEVICE_DATA Data = NULL;
    ULONG Length, Index;
    ULONGLONG Size;

    if (!LoaderBlock->ConfigurationRoot)
        return;
    Entry = KeFindConfigurationEntry(LoaderBlock->ConfigurationRoot, ControllerClass, DisplayController, NULL);
    if (!Entry || !Entry->ConfigurationData)
        return;

    /* Frame buffer data came with version 1.2 of the resource list */
    List = Entry->ConfigurationData;
    Length = Entry->ComponentEntry.ConfigurationDataLength;
    if (Length < FIELD_OFFSET(CM_PARTIAL_RESOURCE_LIST, PartialDescriptors) ||
        List->Version < 1 || (List->Version == 1 && List->Revision < 2) ||
        List->Count > (Length - FIELD_OFFSET(CM_PARTIAL_RESOURCE_LIST, PartialDescriptors)) / sizeof(*Descriptor))
    {
        return;
    }
    for (Index = 0; Index < List->Count; Index++)
    {
        Descriptor = &List->PartialDescriptors[Index];
        if (Descriptor->Type == CmResourceTypeMemory && !Memory)
            Memory = Descriptor;
        if (Descriptor->Type != CmResourceTypeDeviceSpecific)
            continue;
        /* It is the last one, and its data follows it */
        if (Descriptor->u.DeviceSpecificData.DataSize >= sizeof(*Data) &&
            Length - (ULONG)((PUCHAR)(Descriptor + 1) - (PUCHAR)List) >= sizeof(*Data))
        {
            Data = (PCM_FRAMEBUF_DEVICE_DATA)(Descriptor + 1);
        }
        break;
    }
    if (!Memory || !Data || Memory->u.Memory.Start.QuadPart == 0 || Data->BitsPerPixel != 32 ||
        Data->ScreenWidth == 0 || Data->ScreenHeight == 0 || Data->PixelsPerScanLine < Data->ScreenWidth)
    {
        return;
    }
    Size = (ULONGLONG)Data->PixelsPerScanLine * sizeof(ULONG) * Data->ScreenHeight;
    if (Size + Data->FrameBufferOffset > Memory->u.Memory.Length)
        return;

    InbvGopFrameBuffer.FrameBufferBase.QuadPart = Memory->u.Memory.Start.QuadPart + Data->FrameBufferOffset;
    InbvGopFrameBuffer.FrameBufferSize = (ULONG)Size;
    InbvGopFrameBuffer.HorizontalResolution = Data->ScreenWidth;
    InbvGopFrameBuffer.VerticalResolution = Data->ScreenHeight;
    InbvGopFrameBuffer.PixelsPerScanLine = Data->PixelsPerScanLine;
    InbvGopFrameBuffer.PixelFormat = Data->BitsPerPixel;
    InbvGopFrameBuffer.RedMask = Data->PixelMasks.RedMask;
    InbvGopFrameBuffer.GreenMask = Data->PixelMasks.GreenMask;
    InbvGopFrameBuffer.BlueMask = Data->PixelMasks.BlueMask;
    InbvGopFrameBufferValid = TRUE;
}

/* PUBLIC FUNCTIONS **********************************************************/

BOOLEAN
NTAPI
InbvHasValidGopFrameBuffer(VOID)
{
    return InbvGopFrameBufferValid;
}

BOOLEAN
NTAPI
InbvGetGopFrameBufferInfo(
    _Out_ PLOADER_PARAMETER_FRAMEBUFFER FrameBufferInfo)
{
    if (!InbvGopFrameBufferValid)
        return FALSE;
    *FrameBufferInfo = InbvGopFrameBuffer;
    return TRUE;
}

/* FreeLoader does not say which device the frame buffer belongs to; the graphics
 * kernel compares its address with the memory of each adapter instead */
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

/* The boot video drivers only draw to the screen */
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
