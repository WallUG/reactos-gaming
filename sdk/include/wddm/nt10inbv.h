/*
 * PROJECT:     ReactOS Gaming DDK
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Boot video entry points that the WDDM 3.2 graphics kernel uses
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#pragma once

#include "libernt/loader_framebuffer.h"

/* The size of the virtual frame buffer */
#define VID_MEMORY_DISPLAY_WIDTH 1024
#define VID_MEMORY_DISPLAY_HEIGHT 768
#define VID_MEMORY_DISPLAY_SIZE \
    (VID_MEMORY_DISPLAY_WIDTH * VID_MEMORY_DISPLAY_HEIGHT * sizeof(ULONG))

typedef struct _INBV_VIRTUAL_FRAME_BUFFER
{
    PVOID Buffer;
    SIZE_T Size;
} INBV_VIRTUAL_FRAME_BUFFER, *PINBV_VIRTUAL_FRAME_BUFFER;

typedef VOID
(NTAPI *PVID_DISPLAY_WRITE_ROUTINE)(
    _In_ PVOID Pixels,
    _In_ ULONG Stride,
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Width,
    _In_ ULONG Height);

NTSTATUS
NTAPI
InbvQueryBootScreen(
    _Out_writes_bytes_opt_(*Height * Stride) PVOID Bits,
    _In_ LONG Stride,
    _Inout_ PULONG Width,
    _Inout_ PULONG Height);

NTSTATUS
NTAPI
InbvCopyBootScreen(
    _Out_writes_bytes_(Height * Stride) PVOID Bits,
    _In_ LONG Stride,
    _In_ ULONG Width,
    _In_ ULONG Height);
