/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The emulation of the D3DKMT API of user mode
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include <gdi32_vista.h>
#include <d3dkmddi.h>
#include <winuser.h>
#include "d3dkmtprivate.h"

/*
 * The emulation of the D3DKMT API.
 *
 * These are the answers of the last resort: the export of gdi32 asks the
 * kernel first (which asks dxgkrnl) and only calls here when there is no
 * provider for the call. The emulation stands for the display of GDI, so it
 * can answer the calls of the display-only subset (opening and closing an
 * adapter, creating a device) and nothing else.
 *
 * The handles of the emulation have a tag of their own, so that a handle of
 * dxgkrnl is never mistaken for one of here.
 */

#define D3DKMT_EMU_ADAPTER_TAG  0x0ada0000u
#define D3DKMT_EMU_DEVICE_TAG   0x0de00000u
#define D3DKMT_EMU_INDEX_MASK   0x0000ffffu

#define D3DKMT_EMU_MAX_ADAPTERS 16
#define D3DKMT_EMU_MAX_DEVICES  64

typedef struct _D3DKMT_EMU_ADAPTER
{
    LONG InUse;
    LUID AdapterLuid;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId;
} D3DKMT_EMU_ADAPTER;

typedef struct _D3DKMT_EMU_DEVICE
{
    LONG InUse;
    D3DKMT_HANDLE hAdapter;
} D3DKMT_EMU_DEVICE;

static D3DKMT_EMU_ADAPTER D3DKMTEmuAdapters[D3DKMT_EMU_MAX_ADAPTERS];
static D3DKMT_EMU_DEVICE D3DKMTEmuDevices[D3DKMT_EMU_MAX_DEVICES];

static
D3DKMT_EMU_ADAPTER*
D3DKMTEmuGetAdapter(
    _In_ D3DKMT_HANDLE hAdapter)
{
    ULONG Index;

    if ((hAdapter & ~D3DKMT_EMU_INDEX_MASK) != D3DKMT_EMU_ADAPTER_TAG)
        return NULL;

    Index = hAdapter & D3DKMT_EMU_INDEX_MASK;
    if (Index == 0 || Index > D3DKMT_EMU_MAX_ADAPTERS)
        return NULL;

    if (!D3DKMTEmuAdapters[Index - 1].InUse)
        return NULL;

    return &D3DKMTEmuAdapters[Index - 1];
}

static
D3DKMT_EMU_DEVICE*
D3DKMTEmuGetDevice(
    _In_ D3DKMT_HANDLE hDevice)
{
    ULONG Index;

    if ((hDevice & ~D3DKMT_EMU_INDEX_MASK) != D3DKMT_EMU_DEVICE_TAG)
        return NULL;

    Index = hDevice & D3DKMT_EMU_INDEX_MASK;
    if (Index == 0 || Index > D3DKMT_EMU_MAX_DEVICES)
        return NULL;

    if (!D3DKMTEmuDevices[Index - 1].InUse)
        return NULL;

    return &D3DKMTEmuDevices[Index - 1];
}

static
D3DKMT_HANDLE
D3DKMTEmuOpenAdapter(
    _In_ const LUID* AdapterLuid,
    _In_ D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId)
{
    ULONG Index;

    for (Index = 0; Index < D3DKMT_EMU_MAX_ADAPTERS; Index++)
    {
        if (InterlockedCompareExchange(&D3DKMTEmuAdapters[Index].InUse, 1, 0) == 0)
        {
            D3DKMTEmuAdapters[Index].AdapterLuid = *AdapterLuid;
            D3DKMTEmuAdapters[Index].VidPnSourceId = VidPnSourceId;
            return D3DKMT_EMU_ADAPTER_TAG | (Index + 1);
        }
    }

    return 0;
}

/* fake LUID */
static
VOID
D3DKMTEmuMakeLuid(
    _In_ D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId,
    _Out_ LUID* AdapterLuid)
{
    AdapterLuid->HighPart = 0x524f5300; /* 'ROS\0' */
    AdapterLuid->LowPart = VidPnSourceId + 1;
}

/*
 * D3DKMTEmuFindDisplayByName: the index of the display of GDI with this
 * name, which doubles as the VidPN source ID.
 */
static
BOOL
D3DKMTEmuFindDisplayByName(
    _In_ PCWSTR DeviceName,
    _Out_ D3DDDI_VIDEO_PRESENT_SOURCE_ID *VidPnSourceId)
{
    DISPLAY_DEVICEW DisplayDevice;
    DWORD Index;

    if (!DeviceName || !DeviceName[0])
        return FALSE;

    for (Index = 0; ; Index++)
    {
        ZeroMemory(&DisplayDevice, sizeof(DisplayDevice));
        DisplayDevice.cb = sizeof(DisplayDevice);

        if (!EnumDisplayDevicesW(NULL, Index, &DisplayDevice, 0))
            break;

        if (wcsncmp(DisplayDevice.DeviceName,
                    DeviceName,
                    ARRAYSIZE(DisplayDevice.DeviceName)) == 0)
        {
            *VidPnSourceId = (D3DDDI_VIDEO_PRESENT_SOURCE_ID)Index;
            return TRUE;
        }
    }

    return FALSE;
}

BOOLEAN
D3DKMTEmuIsAdapterHandle(
    _In_ D3DKMT_HANDLE hAdapter)
{
    return D3DKMTEmuGetAdapter(hAdapter) != NULL;
}

BOOLEAN
D3DKMTEmuIsDeviceHandle(
    _In_ D3DKMT_HANDLE hDevice)
{
    return D3DKMTEmuGetDevice(hDevice) != NULL;
}

/*
 * D3DKMTEmuOpenAdapterFromGdiDisplayName: the adapter of the display of GDI
 * with this name.
 */
NTSTATUS WINAPI
D3DKMTEmuOpenAdapterFromGdiDisplayName(
    _Inout_ D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME* Description)
{
    D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId = 0;
    D3DKMT_HANDLE hAdapter;
    LUID AdapterLuid;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    if (!D3DKMTEmuFindDisplayByName(Description->DeviceName, &VidPnSourceId))
        return STATUS_INVALID_PARAMETER;

    D3DKMTEmuMakeLuid(VidPnSourceId, &AdapterLuid);

    hAdapter = D3DKMTEmuOpenAdapter(&AdapterLuid, VidPnSourceId);
    if (!hAdapter)
        return STATUS_INSUFFICIENT_RESOURCES;

    Description->hAdapter = hAdapter;
    Description->AdapterLuid = AdapterLuid;
    Description->VidPnSourceId = VidPnSourceId;

    return STATUS_SUCCESS;
}

/*
 * D3DKMTEmuOpenAdapterFromLuid: the adapter of this LUID. Not just a syscall
 * even in wine.
 */
NTSTATUS WINAPI
D3DKMTEmuOpenAdapterFromLuid(
    _Inout_ D3DKMT_OPENADAPTERFROMLUID* Description)
{
    D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId;
    D3DKMT_HANDLE hAdapter;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    /* Recover the source ID for LUIDs we minted ourselves; anything else is a
       caller-allocated LUID, for which the primary output is the best match. */
    if (Description->AdapterLuid.HighPart == 0x524f5300 &&
        Description->AdapterLuid.LowPart > 0)
    {
        VidPnSourceId = Description->AdapterLuid.LowPart - 1;
    }
    else
    {
        VidPnSourceId = 0;
    }

    hAdapter = D3DKMTEmuOpenAdapter(&Description->AdapterLuid, VidPnSourceId);
    if (!hAdapter)
        return STATUS_INSUFFICIENT_RESOURCES;

    Description->hAdapter = hAdapter;

    return STATUS_SUCCESS;
}

/*
 * D3DKMTEmuOpenAdapterFromHdc: the adapter of the display this DC belongs
 * to. Only the DC of the desktop can be mapped to an adapter.
 */
NTSTATUS WINAPI
D3DKMTEmuOpenAdapterFromHdc(
    _Inout_ D3DKMT_OPENADAPTERFROMHDC *Description)
{
    D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId = 0;
    D3DKMT_HANDLE hAdapter;
    LUID AdapterLuid;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    if (!Description->hDc)
        return STATUS_INVALID_PARAMETER;

    /* Only the DC of a display is of an adapter. */
    if (!WindowFromDC(Description->hDc))
        return STATUS_INVALID_PARAMETER;

    D3DKMTEmuMakeLuid(VidPnSourceId, &AdapterLuid);

    hAdapter = D3DKMTEmuOpenAdapter(&AdapterLuid, VidPnSourceId);
    if (!hAdapter)
        return STATUS_INSUFFICIENT_RESOURCES;

    Description->hAdapter = hAdapter;
    Description->AdapterLuid = AdapterLuid;

    return STATUS_SUCCESS;
}

/*
 * D3DKMTEmuOpenAdapterFromDeviceName: the adapter of the display of GDI with
 * this device name.
 */
NTSTATUS WINAPI
D3DKMTEmuOpenAdapterFromDeviceName(
    _Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME* Description)
{
    D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId = 0;
    D3DKMT_HANDLE hAdapter;
    LUID AdapterLuid;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    if (!Description->pDeviceName)
        return STATUS_INVALID_PARAMETER;

    if (!D3DKMTEmuFindDisplayByName(Description->pDeviceName, &VidPnSourceId))
        return STATUS_INVALID_PARAMETER;

    D3DKMTEmuMakeLuid(VidPnSourceId, &AdapterLuid);

    hAdapter = D3DKMTEmuOpenAdapter(&AdapterLuid, VidPnSourceId);
    if (!hAdapter)
        return STATUS_INSUFFICIENT_RESOURCES;

    Description->hAdapter = hAdapter;
    Description->AdapterLuid = AdapterLuid;

    return STATUS_SUCCESS;
}

/*
 * D3DKMTEmuCloseAdapter: the adapter goes back to the table.
 */
NTSTATUS WINAPI
D3DKMTEmuCloseAdapter(
    _In_ const D3DKMT_CLOSEADAPTER* Description)
{
    D3DKMT_EMU_ADAPTER* Adapter;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    Adapter = D3DKMTEmuGetAdapter(Description->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    InterlockedExchange(&Adapter->InUse, 0);

    return STATUS_SUCCESS;
}

/*
 * D3DKMTEmuCreateDevice: a device of the adapter. There is nothing to draw
 * with, but the caller needs a device to talk to the adapter with.
 */
NTSTATUS WINAPI
D3DKMTEmuCreateDevice(
    _Inout_ D3DKMT_CREATEDEVICE* Description)
{
    ULONG Index;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    if (!D3DKMTEmuGetAdapter(Description->hAdapter))
        return STATUS_INVALID_HANDLE;

    for (Index = 0; Index < D3DKMT_EMU_MAX_DEVICES; Index++)
    {
        if (InterlockedCompareExchange(&D3DKMTEmuDevices[Index].InUse, 1, 0) == 0)
        {
            D3DKMTEmuDevices[Index].hAdapter = Description->hAdapter;

            Description->hDevice = D3DKMT_EMU_DEVICE_TAG | (Index + 1);
            Description->pCommandBuffer = NULL;
            Description->CommandBufferSize = 0;
            Description->pAllocationList = NULL;
            Description->AllocationListSize = 0;
            Description->pPatchLocationList = NULL;
            Description->PatchLocationListSize = 0;

            return STATUS_SUCCESS;
        }
    }

    return STATUS_INSUFFICIENT_RESOURCES;
}

/*
 * D3DKMTEmuDestroyDevice: the device goes back to the table.
 */
NTSTATUS WINAPI
D3DKMTEmuDestroyDevice(
    _In_ const D3DKMT_DESTROYDEVICE* Description)
{
    D3DKMT_EMU_DEVICE* Device;

    if (!Description)
        return STATUS_INVALID_PARAMETER;

    Device = D3DKMTEmuGetDevice(Description->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    InterlockedExchange(&Device->InUse, 0);

    return STATUS_SUCCESS;
}

/*
 * D3DKMTEmuSetVidPnSourceOwner: la propiedad de las fuentes.
 *
 * Tomar la propiedad ya no contesta "no soportado" (D62): el adaptador
 * emulado no tiene un VidPn que commitear, pero tampoco tiene nada que se
 * lo impida (ni una fuente que otro proceso pueda tener en exclusiva). La
 * propiedad emulada no se recuerda: no hay estado que guardar.
 *
 * Soltar la propiedad siempre ha funcionado.
 */
NTSTATUS WINAPI
D3DKMTEmuSetVidPnSourceOwner(
    _In_ const D3DKMT_SETVIDPNSOURCEOWNER* Description)
{
    if (!Description)
        return STATUS_INVALID_PARAMETER;

    if (!D3DKMTEmuGetDevice(Description->hDevice))
        return STATUS_INVALID_HANDLE;

    return STATUS_SUCCESS;
}

/*
 * D3DKMTEmuQueryVideoMemoryInfo: the emulated adapter has no video memory
 * of its own to tell about.
 */
NTSTATUS WINAPI
D3DKMTEmuQueryVideoMemoryInfo(
    _Inout_ D3DKMT_QUERYVIDEOMEMORYINFO* Description)
{
    if (!Description)
        return STATUS_INVALID_PARAMETER;

    if (!Description->hAdapter)
        return STATUS_INVALID_PARAMETER;

    return STATUS_NOT_SUPPORTED;
}

/*
 * D3DKMTEmuCheckVidPnExclusiveOwnership: la comprobacion de la oclusion
 * **entre procesos**.
 *
 * No se puede hacer desde user mode: no hay syscall con parametros para
 * ella en este arbol (D63). Lo que si se puede consultar es si el proceso
 * que llama tiene la propiedad exclusiva, y eso lo dice el kernel
 * (`D3DKMTCheckExclusiveOwnership`, que va al syscall
 * `NtGdiDdDDICheckExclusiveOwnership`).
 *
 * El adaptador emulado no tiene VidPn, asi que no hay nada que ocluya la
 * pantalla.
 */
NTSTATUS WINAPI
D3DKMTEmuCheckVidPnExclusiveOwnership(
    _In_ const D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP* Description)
{
    if (!Description)
        return STATUS_INVALID_PARAMETER;

    return STATUS_NOT_SUPPORTED;
}
