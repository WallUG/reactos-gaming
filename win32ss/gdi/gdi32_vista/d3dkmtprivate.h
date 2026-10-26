/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The emulation of the D3DKMT API of user mode
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#pragma once

#include <gdi32_vista.h>
#include <d3dkmddi.h>

/*
 * <d3dkmthk.h> hides D3DKMT_OPENADAPTERFROMLUID and D3DKMT_QUERYVIDEOMEMORYINFO
 * behind DXGKDDI_INTERFACE_VERSION gates of WIN8 and WDDM2_2, while the tree
 * targets Vista. for now but honestly this can change.
 */

#if (DXGKDDI_INTERFACE_VERSION < DXGKDDI_INTERFACE_VERSION_WIN8)
typedef struct _D3DKMT_OPENADAPTERFROMLUID
{
    LUID            AdapterLuid;
    D3DKMT_HANDLE   hAdapter;
} D3DKMT_OPENADAPTERFROMLUID;
#endif

#if (DXGKDDI_INTERFACE_VERSION < DXGKDDI_INTERFACE_VERSION_WDDM2_2)
typedef struct _D3DKMT_QUERYVIDEOMEMORYINFO
{
    HANDLE                      hProcess;
    D3DKMT_HANDLE               hAdapter;
    D3DKMT_MEMORY_SEGMENT_GROUP MemorySegmentGroup;
    UINT64                      Budget;
    UINT64                      CurrentUsage;
    UINT64                      CurrentReservation;
    UINT64                      AvailableForReservation;
    UINT                        PhysicalAdapterIndex;
} D3DKMT_QUERYVIDEOMEMORYINFO;
#endif

/*
 * The emulation of the D3DKMT API.
 *
 * These are the answers of the last resort: the export of gdi32 asks the
 * kernel first (which asks dxgkrnl) and only calls here when there is no
 * provider for the call. The emulation stands for the display of GDI, so it
 * can answer the calls of the display-only subset (opening and closing an
 * adapter, creating a device) and nothing else.
 */

BOOLEAN
D3DKMTEmuIsAdapterHandle(
    _In_ D3DKMT_HANDLE hAdapter);

BOOLEAN
D3DKMTEmuIsDeviceHandle(
    _In_ D3DKMT_HANDLE hDevice);

NTSTATUS WINAPI
D3DKMTEmuOpenAdapterFromGdiDisplayName(
    _Inout_ D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *Description);

NTSTATUS WINAPI
D3DKMTEmuOpenAdapterFromLuid(
    _Inout_ D3DKMT_OPENADAPTERFROMLUID *Description);

NTSTATUS WINAPI
D3DKMTEmuOpenAdapterFromHdc(
    _Inout_ D3DKMT_OPENADAPTERFROMHDC *Description);

NTSTATUS WINAPI
D3DKMTEmuOpenAdapterFromDeviceName(
    _Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME *Description);

NTSTATUS WINAPI
D3DKMTEmuCloseAdapter(
    _In_ const D3DKMT_CLOSEADAPTER *Description);

NTSTATUS WINAPI
D3DKMTEmuCreateDevice(
    _Inout_ D3DKMT_CREATEDEVICE *Description);

NTSTATUS WINAPI
D3DKMTEmuDestroyDevice(
    _In_ const D3DKMT_DESTROYDEVICE *Description);

NTSTATUS WINAPI
D3DKMTEmuSetVidPnSourceOwner(
    _In_ const D3DKMT_SETVIDPNSOURCEOWNER *Description);

NTSTATUS WINAPI
D3DKMTEmuQueryVideoMemoryInfo(
    _Inout_ D3DKMT_QUERYVIDEOMEMORYINFO *Description);

NTSTATUS WINAPI
D3DKMTEmuCheckVidPnExclusiveOwnership(
    _In_ const D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP *Description);
