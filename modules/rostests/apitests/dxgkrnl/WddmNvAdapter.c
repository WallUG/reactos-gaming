/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test the real adapter of the WDDM 1.1 miniport (E6.27)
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
 * The identity of the adapter (vendor, device, revision, BARs) that the
 * miniport publishes and that D3DKMTOpenAdapter gives to whoever opens it.
 * It has to match WDDM_DOD_ADAPTER_IDENTITY in
 * win32ss/drivers/displays/wddm_dod/wddm_dod.h.
 */
#define WDDM_DOD_ADAPTER_SIGNATURE 0x4d414457 /* 'WdAM' */
#define WDDM_DOD_ADAPTER_SOURCE_MODEL 0
#define WDDM_DOD_ADAPTER_SOURCE_PCI   1

typedef struct _WDDM_DOD_ADAPTER_BAR_TEST
{
    ULONG_PTR BaseAddress;
    ULONG Size;
} WDDM_DOD_ADAPTER_BAR_TEST;

typedef struct _WDDM_DOD_ADAPTER_IDENTITY_TEST
{
    ULONG Signature;
    ULONG Size;
    USHORT VendorId;
    USHORT DeviceId;
    UCHAR RevisionId;
    USHORT SubSystemId;
    USHORT SubVendorId;
    UCHAR BaseClass;
    UCHAR SubClass;
    ULONG DdiVersion;
    ULONG Source;
    WDDM_DOD_ADAPTER_BAR_TEST Bar0;
    WDDM_DOD_ADAPTER_BAR_TEST Bar1;
    WDDM_DOD_ADAPTER_BAR_TEST Bar2;
    WDDM_DOD_ADAPTER_BAR_TEST Bar3;
    ULONG OverlayFlipCount;
    ULONG_PTR LastFlippedOverlay;
    ULONG LastFlippedSource;
} WDDM_DOD_ADAPTER_IDENTITY_TEST;

/* The values of the GT 710: device 0x128B of NVIDIA (nv_dispi.inf). */
#define WDDM_DOD_NVIDIA_VENDOR_ID 0x10DE
#define WDDM_DOD_GT710_DEVICE_ID  0x128B
#define WDDM_DOD_DISPLAY_CLASS    0x03

typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateDevice)(D3DKMT_CREATEDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyDevice)(const D3DKMT_DESTROYDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTQueryAdapterInfo)(const D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateOverlay)(const D3DKMT_CREATEOVERLAY *);
typedef NTSTATUS (WINAPI *PD3DKMTFlipOverlay)(const D3DKMT_FLIPOVERLAY *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyOverlay)(const D3DKMT_DESTROYOVERLAY *);
typedef NTSTATUS (WINAPI *PDDKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);

static
NTSTATUS
QueryAdapterIdentity(
    PD3DKMTQueryAdapterInfo pQueryAdapterInfo,
    UINT hAdapter,
    WDDM_DOD_ADAPTER_IDENTITY_TEST *Identity)
{
    D3DKMT_QUERYADAPTERINFO Query;

    ZeroMemory(&Query, sizeof(Query));
    Query.hAdapter = hAdapter;
    Query.Type = KMTQAITYPE_ADAPTERIDENTITY;
    Query.pPrivateDriverData = Identity;
    Query.PrivateDriverDataSize = sizeof(*Identity);

    return pQueryAdapterInfo(&Query);
}

START_TEST(WddmNvAdapter)
{
    HMODULE hGdi32;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTQueryAdapterInfo pQueryAdapterInfo;
    PD3DKMTCreateOverlay pCreateOverlay;
    PD3DKMTFlipOverlay pFlipOverlay;
    PD3DKMTDestroyOverlay pDestroyOverlay;
    PDDKMTCloseAdapter pCloseAdapter;
    D3DKMT_OPENADAPTERFROMHDC FromHdc;
    D3DKMT_CREATEDEVICE CreateDevice;
    D3DKMT_DESTROYDEVICE DestroyDevice;
    D3DKMT_CREATEOVERLAY CreateOverlay;
    D3DKMT_FLIPOVERLAY FlipOverlay;
    D3DKMT_DESTROYOVERLAY DestroyOverlay;
    D3DKMT_CLOSEADAPTER CloseAdapter;
    WDDM_DOD_ADAPTER_IDENTITY_TEST Identity;
    WDDM_DOD_ADAPTER_IDENTITY_TEST AfterFlip;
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
    pQueryAdapterInfo =
        (PD3DKMTQueryAdapterInfo)GetProcAddress(hGdi32, "D3DKMTQueryAdapterInfo");
    pCloseAdapter =
        (PDDKMTCloseAdapter)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");
    pCreateOverlay =
        (PD3DKMTCreateOverlay)GetProcAddress(hGdi32, "D3DKMTCreateOverlay");
    pFlipOverlay =
        (PD3DKMTFlipOverlay)GetProcAddress(hGdi32, "D3DKMTFlipOverlay");
    pDestroyOverlay =
        (PD3DKMTDestroyOverlay)GetProcAddress(hGdi32, "D3DKMTDestroyOverlay");

    ok(pOpenAdapterFromHdc && pCreateDevice && pDestroyDevice &&
       pQueryAdapterInfo && pCloseAdapter,
       "gdi32.dll does not export the D3DKMT entry points\n");
    if (!pOpenAdapterFromHdc || !pCreateDevice || !pDestroyDevice ||
        !pQueryAdapterInfo || !pCloseAdapter)
        return;

    hDc = GetDC(NULL);
    ok(hDc != NULL, "GetDC(NULL) failed with error %lu\n", GetLastError());
    if (!hDc)
        return;

    /* The adapter of the GT 710 opens by the DC of the display. */
    ZeroMemory(&FromHdc, sizeof(FromHdc));
    FromHdc.hDc = hDc;
    Status = pOpenAdapterFromHdc(&FromHdc);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTOpenAdapterFromHdc returned 0x%lx, expected 0\n", (ULONG)Status);
    if (Status != STATUS_SUCCESS)
        return;

    ok(FromHdc.hAdapter != 0,
       "D3DKMTOpenAdapterFromHdc returned an empty adapter handle\n");

    /*
     * The identity of the adapter: this is what distinguishes the adapter of
     * the GT 710 from a generic one. Without it, opening the adapter says
     * nothing about the hardware behind it.
     */
    Status = QueryAdapterIdentity(pQueryAdapterInfo, FromHdc.hAdapter, &Identity);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAdapterInfo(ADAPTERIDENTITY) returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status == STATUS_SUCCESS)
    {
        ok(Identity.Signature == WDDM_DOD_ADAPTER_SIGNATURE,
           "Signature = 0x%lx, expected 0x%lx\n",
           Identity.Signature, (ULONG)WDDM_DOD_ADAPTER_SIGNATURE);
        ok(Identity.VendorId == WDDM_DOD_NVIDIA_VENDOR_ID,
           "VendorId = 0x%04x, expected 0x%04x\n",
           Identity.VendorId, (USHORT)WDDM_DOD_NVIDIA_VENDOR_ID);
        ok(Identity.DeviceId == WDDM_DOD_GT710_DEVICE_ID,
           "DeviceId = 0x%04x, expected 0x%04x (GT 710)\n",
           Identity.DeviceId, (USHORT)WDDM_DOD_GT710_DEVICE_ID);
        ok(Identity.BaseClass == WDDM_DOD_DISPLAY_CLASS,
           "BaseClass = 0x%02x, expected 0x%02x (display)\n",
           Identity.BaseClass, (UCHAR)WDDM_DOD_DISPLAY_CLASS);
        ok(Identity.DdiVersion == DXGKDDI_INTERFACE_VERSION_WDDM1_1,
           "DdiVersion = 0x%lx, expected 0x%lx (WDDM 1.1)\n",
           Identity.DdiVersion, (ULONG)DXGKDDI_INTERFACE_VERSION_WDDM1_1);
        ok(Identity.Source == WDDM_DOD_ADAPTER_SOURCE_MODEL ||
           Identity.Source == WDDM_DOD_ADAPTER_SOURCE_PCI,
           "Source = %lu, expected the model (0) or the PCI device (1)\n",
           Identity.Source);

        /*
         * The BARs: the three apertures the NVIDIA driver names (BAR0 the
         * registers, BAR1 the video aperture, BAR2 the other aperture). All
         * of them have to have a size: a BAR with size 0 does not exist.
         */
        ok(Identity.Bar0.Size != 0,
           "BAR0 has size 0: it has to have at least the register window\n");
        ok(Identity.Bar1.Size != 0,
           "BAR1 has size 0: it has to have at least the video aperture\n");
        ok(Identity.Bar2.Size != 0,
           "BAR2 has size 0: it has to have at least the second aperture\n");

        /*
         * With the GPU in front the BARs have a base (they are mapped by the
         * BIOS); with the model the base is 0, and the size is the declared
         * one. A base that is not mapped has to be at least aligned with the
         * size of the aperture.
         */
        if (Identity.Source == WDDM_DOD_ADAPTER_SOURCE_PCI)
        {
            ok(Identity.Bar0.BaseAddress != 0,
               "BAR0 has no base although it was read from the PCI device\n");
            ok((Identity.Bar0.BaseAddress & (Identity.Bar0.Size - 1)) == 0,
               "BAR0 base 0x%lx is not aligned with its size 0x%lx\n",
               (ULONG)Identity.Bar0.BaseAddress, Identity.Bar0.Size);
        }
    }

    /* The overlay chain: create, flip (which reaches the miniport) and
       destroy. The identity tells how many flips the miniport has counted. */
    if (pCreateDevice && pCreateOverlay && pFlipOverlay && pDestroyOverlay)
    {
        ZeroMemory(&CreateDevice, sizeof(CreateDevice));
        CreateDevice.hAdapter = FromHdc.hAdapter;
        Status = pCreateDevice(&CreateDevice);
        ok(Status == STATUS_SUCCESS,
           "D3DKMTCreateDevice returned 0x%lx, expected 0\n", (ULONG)Status);

        if (Status == STATUS_SUCCESS && CreateDevice.hDevice != 0)
        {
            ok(CreateDevice.hDevice != 0,
               "D3DKMTCreateDevice returned an empty device handle\n");

            ZeroMemory(&CreateOverlay, sizeof(CreateOverlay));
            CreateOverlay.hDevice = CreateDevice.hDevice;
            CreateOverlay.VidPnSourceId = 0;
            Status = pCreateOverlay(&CreateOverlay);
            ok(Status == STATUS_SUCCESS,
               "D3DKMTCreateOverlay returned 0x%lx, expected 0\n",
               (ULONG)Status);

            if (Status == STATUS_SUCCESS && CreateOverlay.hOverlay != 0)
            {
                ok(CreateOverlay.hOverlay != 0,
                   "D3DKMTCreateOverlay returned an empty overlay handle\n");

                /* Before flipping, the identity is the one already read. */
                ZeroMemory(&FlipOverlay, sizeof(FlipOverlay));
                FlipOverlay.hDevice = CreateDevice.hDevice;
                FlipOverlay.hOverlay = CreateOverlay.hOverlay;
                FlipOverlay.hSource = 0x1234;
                Status = pFlipOverlay(&FlipOverlay);
                ok(Status == STATUS_SUCCESS,
                   "D3DKMTFlipOverlay returned 0x%lx, expected 0\n",
                   (ULONG)Status);

                if (Status == STATUS_SUCCESS)
                {
                    Status = QueryAdapterIdentity(pQueryAdapterInfo,
                                                  FromHdc.hAdapter,
                                                  &AfterFlip);
                    ok(Status == STATUS_SUCCESS,
                       "D3DKMTQueryAdapterInfo(ADAPTERIDENTITY) after the flip"
                       " returned 0x%lx, expected 0\n",
                       (ULONG)Status);
                    if (Status == STATUS_SUCCESS)
                    {
                        /* The miniport is the one that counts the flips: if
                           the flip had not reached it, the count would not
                           have moved. */
                        ok(AfterFlip.OverlayFlipCount ==
                           Identity.OverlayFlipCount + 1,
                           "OverlayFlipCount = %lu, expected %lu\n",
                           AfterFlip.OverlayFlipCount,
                           Identity.OverlayFlipCount + 1);
                        ok(AfterFlip.LastFlippedOverlay ==
                           (ULONG_PTR)CreateOverlay.hOverlay,
                           "LastFlippedOverlay = 0x%lx, expected 0x%lx\n",
                           (ULONG)AfterFlip.LastFlippedOverlay,
                           (ULONG)CreateOverlay.hOverlay);
                        ok(AfterFlip.LastFlippedSource == 0x1234,
                           "LastFlippedSource = 0x%lx, expected 0x1234\n",
                           AfterFlip.LastFlippedSource);
                    }
                }

                ZeroMemory(&DestroyOverlay, sizeof(DestroyOverlay));
                DestroyOverlay.hDevice = CreateDevice.hDevice;
                DestroyOverlay.hOverlay = CreateOverlay.hOverlay;
                Status = pDestroyOverlay(&DestroyOverlay);
                ok(Status == STATUS_SUCCESS,
                   "D3DKMTDestroyOverlay returned 0x%lx, expected 0\n",
                   (ULONG)Status);

                /* With the overlay gone, flipping it has to fail. */
                ZeroMemory(&FlipOverlay, sizeof(FlipOverlay));
                FlipOverlay.hDevice = CreateDevice.hDevice;
                FlipOverlay.hOverlay = CreateOverlay.hOverlay;
                FlipOverlay.hSource = 0x1234;
                Status = pFlipOverlay(&FlipOverlay);
                ok(Status == STATUS_INVALID_HANDLE,
                   "D3DKMTFlipOverlay of a destroyed overlay returned 0x%lx,"
                   " expected 0x%lx\n",
                   (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);
            }
        }
    }

    if (CreateDevice.hDevice != 0)
    {
        ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
        DestroyDevice.hDevice = CreateDevice.hDevice;
        Status = pDestroyDevice(&DestroyDevice);
        ok(Status == STATUS_SUCCESS,
           "D3DKMTDestroyDevice returned 0x%lx, expected 0\n", (ULONG)Status);
    }

    /*
     * The overlay is left alive on purpose (it is not destroyed here) and the
     * adapter is closed with it: the slot has to come back with the adapter.
     * If it did not, the adapter would lose capacity and, worse, the stale
     * handle would work again for the next process that got the same device
     * token.
     */
    {
        D3DKMT_OPENADAPTERFROMHDC Again;

        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        Status = pCloseAdapter(&CloseAdapter);
        ok(Status == STATUS_SUCCESS,
           "D3DKMTCloseAdapter returned 0x%lx, expected 0\n", (ULONG)Status);

        /* The stale overlay of the closed adapter is not valid anymore. */
        if (CreateDevice.hDevice != 0 && CreateOverlay.hOverlay != 0)
        {
            ZeroMemory(&FlipOverlay, sizeof(FlipOverlay));
            FlipOverlay.hDevice = CreateDevice.hDevice;
            FlipOverlay.hOverlay = CreateOverlay.hOverlay;
            FlipOverlay.hSource = 0x1234;
            Status = pFlipOverlay(&FlipOverlay);
            ok(Status == STATUS_INVALID_HANDLE,
               "D3DKMTFlipOverlay of an overlay of a closed adapter returned"
               " 0x%lx, expected 0x%lx\n",
               (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);
        }

        ZeroMemory(&Again, sizeof(Again));
        Again.hDc = hDc;
        Status = pOpenAdapterFromHdc(&Again);
        ok(Status == STATUS_SUCCESS,
           "D3DKMTOpenAdapterFromHdc (second time) returned 0x%lx, expected 0\n",
           (ULONG)Status);

        if (Status == STATUS_SUCCESS && Again.hAdapter != 0)
        {
            ZeroMemory(&CreateDevice, sizeof(CreateDevice));
            CreateDevice.hAdapter = Again.hAdapter;
            if (pCreateDevice(&CreateDevice) == STATUS_SUCCESS &&
                CreateDevice.hDevice != 0)
            {
                ZeroMemory(&CreateOverlay, sizeof(CreateOverlay));
                CreateOverlay.hDevice = CreateDevice.hDevice;
                CreateOverlay.VidPnSourceId = 0;
                /*
                 * The slot of the overlay of the closed adapter is back: the
                 * same token has to be available again.
                 */
                Status = pCreateOverlay(&CreateOverlay);
                ok(Status == STATUS_SUCCESS &&
                   CreateOverlay.hOverlay != 0,
                   "D3DKMTCreateOverlay after closing the adapter returned"
                   " 0x%lx, handle 0x%lx\n",
                   (ULONG)Status, (ULONG)CreateOverlay.hOverlay);

                ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
                DestroyDevice.hDevice = CreateDevice.hDevice;
                pDestroyDevice(&DestroyDevice);
            }

            ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
            CloseAdapter.hAdapter = Again.hAdapter;
            Status = pCloseAdapter(&CloseAdapter);
            ok(Status == STATUS_SUCCESS,
               "D3DKMTCloseAdapter (second time) returned 0x%lx, expected 0\n",
               (ULONG)Status);
        }
    }
}
