/*
 * PROJECT:     ReactOS Gaming
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     What the Direct3D runtimes ask of the compositor
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * The runtimes of LiberNT hand the texture of each frame to its DWM with
 * private routines of win32k (dwmframe.h). This tree has no such compositor:
 * the frame is drawn in its window with GDI, which also reaches the DWM of
 * win32ss/dwm if it is on. The routines are not in win32k here, and its
 * NtUserCallOneParam answers zero to a routine that it does not know, which is
 * the status of success: they must not get there.
 */

#pragma once

#ifndef STATUS_NOT_SUPPORTED
#define STATUS_NOT_SUPPORTED ((LONG)0xC00000BBL)
#endif

/* If the compositor takes textures of an adapter */
#define DxCompositorTakesTextures() 0

static __inline LONG
DxCompositorCall(
    DWORD_PTR Exchange,
    DWORD Routine)
{
    (void)Exchange;
    (void)Routine;
    return STATUS_NOT_SUPPORTED;
}
