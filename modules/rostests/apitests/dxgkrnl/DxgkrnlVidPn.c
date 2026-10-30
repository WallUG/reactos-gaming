/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test that the display-only VidPn path of dxgkrnl works
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <windows.h>
#include <ntstatus.h>

/*
 * The structures of the D3DKMT interface come from the SDK (the same ones
 * that gdi32.dll uses), so that the layout of what crosses the syscall
 * boundary is the real and not a copy of it.
 */
#include <ddk/d3dkmthk.h>

/*
 * The private data of the display-only miniport: it says how many commits and
 * presents it has done and what is in its framebuffer. It has to match
 * WDDM_DOD_PRIVATE_DATA in win32ss/drivers/displays/wddm_dod/wddm_dod.h.
 */
#define WDDM_DOD_PRIVATE_DATA_SIGNATURE 0x4d446457 /* 'WdDM' */

typedef struct _WDDM_DOD_PRIVATE_DATA_TEST
{
    ULONG Signature;
    ULONG Size;
    ULONG CommitVidPnCount;
    ULONG PresentCount;
    ULONG PresentBytes;
    ULONG PresentFailures;
    ULONG FrameBufferChecksum;
    ULONG FrameBufferWidth;
    ULONG FrameBufferHeight;
    ULONG FrameBufferBpp;
    ULONG SourceOwnerCount;
    ULONG LastSourceId;
    /* La presentacion con modelo de buffers (R4a). */
    ULONG PresentSurfaceCount;
    ULONG_PTR LastSurface;
    ULONG LastSurfaceWidth;
    ULONG LastSurfaceHeight;
    ULONG LastSurfaceBytesPerPixel;
    LONG LastSurfacePitch;
    RECT LastSourceRect;
    RECT LastTargetRect;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID LastPresentSourceId;
} WDDM_DOD_PRIVATE_DATA_TEST;

typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateDevice)(D3DKMT_CREATEDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyDevice)(const D3DKMT_DESTROYDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTSetVidPnSourceOwner)(const D3DKMT_SETVIDPNSOURCEOWNER *);
typedef NTSTATUS (WINAPI *PD3DKMTQueryAdapterInfo)(const D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS (WINAPI *PDDKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);
typedef NTSTATUS (WINAPI *PD3DKMTPresent)(D3DKMT_PRESENT *);

static
NTSTATUS
QueryMiniportData(
    PD3DKMTQueryAdapterInfo pQueryAdapterInfo,
    UINT hAdapter,
    WDDM_DOD_PRIVATE_DATA_TEST *Data)
{
    D3DKMT_QUERYADAPTERINFO Query;

    ZeroMemory(&Query, sizeof(Query));
    Query.hAdapter = hAdapter;
    Query.Type = KMTQAITYPE_UMDRIVERPRIVATE;
    Query.pPrivateDriverData = Data;
    Query.PrivateDriverDataSize = sizeof(*Data);

    return pQueryAdapterInfo(&Query);
}

START_TEST(DxgkrnlVidPn)
{
    HMODULE hGdi32;
    D3DKMT_PRESENT Present;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTSetVidPnSourceOwner pSetVidPnSourceOwner;
    PD3DKMTQueryAdapterInfo pQueryAdapterInfo;
    PDDKMTCloseAdapter pCloseAdapter;
    PD3DKMTPresent pPresent;
    D3DKMT_OPENADAPTERFROMHDC FromHdc;
    D3DKMT_CREATEDEVICE CreateDevice;
    D3DKMT_DESTROYDEVICE DestroyDevice;
    D3DKMT_SETVIDPNSOURCEOWNER SetVidPnSourceOwner;
    D3DKMT_CLOSEADAPTER CloseAdapter;
    WDDM_DOD_PRIVATE_DATA_TEST Before;
    WDDM_DOD_PRIVATE_DATA_TEST After;
    D3DKMT_VIDPNSOURCEOWNER_TYPE OwnerTypes[1];
    D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceIds[1];
    HDC hDc;
    NTSTATUS Status;

    hGdi32 = GetModuleHandleW(L"gdi32.dll");
    ok(hGdi32 != NULL, "GetModuleHandleW(gdi32.dll) failed\n");
    if (!hGdi32)
        return;

    pOpenAdapterFromHdc =
        (PD3DKMTOpenAdapterFromHdc)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromHdc");
    pCreateDevice =
        (PD3DKMTCreateDevice)GetProcAddress(hGdi32, "D3DKMTCreateDevice");
    pDestroyDevice =
        (PD3DKMTDestroyDevice)GetProcAddress(hGdi32, "D3DKMTDestroyDevice");
    pSetVidPnSourceOwner =
        (PD3DKMTSetVidPnSourceOwner)GetProcAddress(hGdi32, "D3DKMTSetVidPnSourceOwner");
    pQueryAdapterInfo =
        (PD3DKMTQueryAdapterInfo)GetProcAddress(hGdi32, "D3DKMTQueryAdapterInfo");
    pPresent =
        (PD3DKMTPresent)GetProcAddress(hGdi32, "D3DKMTPresent");
    pCloseAdapter =
        (PDDKMTCloseAdapter)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");

    ok(pOpenAdapterFromHdc && pCreateDevice && pDestroyDevice &&
       pSetVidPnSourceOwner && pQueryAdapterInfo && pCloseAdapter && pPresent,
       "gdi32.dll does not export the D3DKMT calls of the VidPn path\n");
    if (!pOpenAdapterFromHdc || !pCreateDevice || !pDestroyDevice ||
        !pSetVidPnSourceOwner || !pQueryAdapterInfo || !pCloseAdapter)
    {
        return;
    }

    hDc = GetDC(NULL);
    ok(hDc != NULL, "GetDC(NULL) failed with error %lu\n", GetLastError());
    if (!hDc)
        return;

    /* The adapter: with the miniport cargado this goes through dxgkrnl. */
    ZeroMemory(&FromHdc, sizeof(FromHdc));
    FromHdc.hDc = hDc;

    Status = pOpenAdapterFromHdc(&FromHdc);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTOpenAdapterFromHdc returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ReleaseDC(NULL, hDc);
        return;
    }

    ok(FromHdc.hAdapter != 0,
       "D3DKMTOpenAdapterFromHdc returned an empty adapter handle\n");

    /* The state of the miniport before doing anything. */
    ZeroMemory(&Before, sizeof(Before));
    Status = QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &Before);
    if (Status == STATUS_NOT_SUPPORTED ||
        Status == STATUS_PROCEDURE_NOT_FOUND ||
        Status == STATUS_DEVICE_NOT_CONNECTED)
    {
        /* Sin dxgkrnl no hay path de VidPn: la emulacion de user mode no
         * tiene display que describir. */
        skip("The VidPn path of dxgkrnl is not available on this system\n");
        ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        ok(pDestroyDevice(&DestroyDevice) == STATUS_SUCCESS,
           "D3DKMTDestroyDevice returned 0x%lx, expected 0\n",
           (ULONG)STATUS_SUCCESS);
        ok(pCloseAdapter(&CloseAdapter) == STATUS_SUCCESS,
           "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
           (ULONG)STATUS_SUCCESS);
        ReleaseDC(NULL, hDc);
        return;
    }
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAdapterInfo returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Before.Signature == WDDM_DOD_PRIVATE_DATA_SIGNATURE,
       "The miniport returned a private data with the signature 0x%lx\n",
       Before.Signature);
    if (Before.Signature != WDDM_DOD_PRIVATE_DATA_SIGNATURE)
    {
        /* Sin los datos del miniport no hay nada que comparar: seguir solo
         * produciria fallos en cascada. */
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }

    /* A device of the adapter: el VidPn cuelga de el. */
    ZeroMemory(&CreateDevice, sizeof(CreateDevice));
    CreateDevice.hAdapter = FromHdc.hAdapter;

    Status = pCreateDevice(&CreateDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }

    ok(CreateDevice.hDevice != 0,
       "D3DKMTCreateDevice returned an empty device handle\n");

    /*
     * Tomar la propiedad de la fuente: el kernel commitea el VidPn y
     * presenta la fuente, y el miniport tiene que verlo.
     */
    OwnerTypes[0] = D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE;
    SourceIds[0] = 0;

    ZeroMemory(&SetVidPnSourceOwner, sizeof(SetVidPnSourceOwner));
    SetVidPnSourceOwner.hDevice = CreateDevice.hDevice;
    SetVidPnSourceOwner.pType = OwnerTypes;
    SetVidPnSourceOwner.pVidPnSourceId = SourceIds;
    SetVidPnSourceOwner.VidPnSourceCount = 1;

    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetVidPnSourceOwner returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
        DestroyDevice.hDevice = CreateDevice.hDevice;
        pDestroyDevice(&DestroyDevice);
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }

    ZeroMemory(&After, sizeof(After));
    Status = QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &After);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAdapterInfo returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ok(After.CommitVidPnCount == Before.CommitVidPnCount + 1,
       "The miniport committed %lu VidPns, expected %lu\n",
       After.CommitVidPnCount, Before.CommitVidPnCount + 1);

    ok(After.PresentCount == Before.PresentCount + 1,
       "The miniport did %lu presents, expected %lu\n",
       After.PresentCount, Before.PresentCount + 1);

    ok(After.PresentBytes > 0,
       "The miniport did not copy any pixel to the framebuffer\n");

    ok(After.FrameBufferChecksum != 0,
       "The framebuffer of the miniport is empty after the present\n");

    ok(After.FrameBufferWidth == 640 && After.FrameBufferHeight == 480 &&
       After.FrameBufferBpp == 32,
       "The miniport published a display of %lux%lu at %lu bpp, expected 640x480 at 32\n",
       After.FrameBufferWidth, After.FrameBufferHeight, After.FrameBufferBpp);

    ok(After.SourceOwnerCount == 1 && After.LastSourceId == 0,
       "The miniport saw %lu source(s) with the last one being %lu, expected 1 and 0\n",
       After.SourceOwnerCount, After.LastSourceId);

    /*
     * El present del usuario: es el mismo camino que usara el compositor
     * (win32k -> dxgkrnl -> miniport), y lo puede hacer el proceso que tiene
     * la propiedad de la fuente.
     */
    ZeroMemory(&Present, sizeof(Present));
    Present.hDevice = CreateDevice.hDevice;
    Present.VidPnSourceId = 0;
    Status = pPresent(&Present);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTPresent returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&After, sizeof(After));
    Status = QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &After);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAdapterInfo returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ok(After.PresentCount == Before.PresentCount + 2,
       "The miniport did %lu presents, expected %lu\n",
       After.PresentCount, Before.PresentCount + 2);

    /* Una fuente que no existe en el adaptador se rechaza. */
    SourceIds[0] = 99;
    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_INVALID_PARAMETER,
       "D3DKMTSetVidPnSourceOwner with an unknown source returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);

    /* Un device que no es del kernel se rechaza. */
    SourceIds[0] = 0;
    SetVidPnSourceOwner.hDevice = 0xdeadbeef;
    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_INVALID_HANDLE,
       "D3DKMTSetVidPnSourceOwner with an invalid device returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);

    /* Soltar la propiedad: el kernel vuelve a commitear el VidPn. */
    SetVidPnSourceOwner.hDevice = CreateDevice.hDevice;
    SetVidPnSourceOwner.VidPnSourceCount = 0;

    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetVidPnSourceOwner without sources returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&After, sizeof(After));
    Status = QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &After);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAdapterInfo returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ok(After.CommitVidPnCount == Before.CommitVidPnCount + 2,
       "The miniport committed %lu VidPns, expected %lu\n",
       After.CommitVidPnCount, Before.CommitVidPnCount + 2);

    /* The device and the adapter go back. */
    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;

    Status = pDestroyDevice(&DestroyDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;

    Status = pCloseAdapter(&CloseAdapter);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ReleaseDC(NULL, hDc);
}
