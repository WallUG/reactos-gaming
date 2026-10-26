/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test that win32k gets the dxgkrnl interface and opens a real adapter
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <windows.h>
#include <ntstatus.h>

/*
 * The structures of the D3DKMT interface are not reachable from an api test
 * (the psdk header of d3dukmdt.h refuses to be included directly), so the
 * layout of the ones that cross the syscall boundary is declared here. It has
 * to match sdk/include/ddk/d3dkmthk.h exactly.
 */
typedef struct _D3DKMT_OPENADAPTERFROMHDC_TEST
{
    HDC hDc;
    UINT hAdapter;
    LUID AdapterLuid;
    UINT VidPnSourceId;
} D3DKMT_OPENADAPTERFROMHDC_TEST;

typedef struct _D3DKMT_OPENADAPTERFROMDEVICENAME_TEST
{
    PCWSTR pDeviceName;
    UINT hAdapter;
    LUID AdapterLuid;
} D3DKMT_OPENADAPTERFROMDEVICENAME_TEST;

typedef struct _D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME_TEST
{
    WCHAR DeviceName[32];
    UINT hAdapter;
    LUID AdapterLuid;
    UINT VidPnSourceId;
} D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME_TEST;

typedef struct _D3DKMT_CLOSEADAPTER_TEST
{
    UINT hAdapter;
} D3DKMT_CLOSEADAPTER_TEST;

typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC_TEST *);
typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromDeviceName)(D3DKMT_OPENADAPTERFROMDEVICENAME_TEST *);
typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromGdiDisplayName)(D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME_TEST *);
typedef NTSTATUS (WINAPI *PDDKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER_TEST *);

START_TEST(D3dkmtOpenAdapter)
{
    HMODULE hGdi32;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTOpenAdapterFromDeviceName pOpenAdapterFromDeviceName;
    PD3DKMTOpenAdapterFromGdiDisplayName pOpenAdapterFromGdiDisplayName;
    PDDKMTCloseAdapter pCloseAdapter;
    D3DKMT_OPENADAPTERFROMHDC_TEST FromHdc;
    D3DKMT_OPENADAPTERFROMDEVICENAME_TEST FromDeviceName;
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME_TEST FromDisplayName;
    D3DKMT_CLOSEADAPTER_TEST CloseAdapter;
    HDC hDc;
    NTSTATUS Status;

    hGdi32 = GetModuleHandleW(L"gdi32.dll");
    ok(hGdi32 != NULL, "GetModuleHandleW(gdi32.dll) failed\n");
    if (!hGdi32)
        return;

    pOpenAdapterFromHdc = (PD3DKMTOpenAdapterFromHdc)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromHdc");
    ok(pOpenAdapterFromHdc != NULL,
       "gdi32.dll does not export D3DKMTOpenAdapterFromHdc\n");
    if (!pOpenAdapterFromHdc)
        return;

    pOpenAdapterFromDeviceName =
        (PD3DKMTOpenAdapterFromDeviceName)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromDeviceName");
    pOpenAdapterFromGdiDisplayName =
        (PD3DKMTOpenAdapterFromGdiDisplayName)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromGdiDisplayName");
    pCloseAdapter = (PDDKMTCloseAdapter)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");

    hDc = GetDC(NULL);
    ok(hDc != NULL, "GetDC(NULL) failed with error %lu\n", GetLastError());
    if (!hDc)
        return;

    /* A request without a pointer is rejected before anything else. */
    Status = pOpenAdapterFromHdc(NULL);
    ok(Status == STATUS_INVALID_PARAMETER,
       "D3DKMTOpenAdapterFromHdc(NULL) returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);

    ZeroMemory(&FromHdc, sizeof(FromHdc));
    FromHdc.hDc = hDc;

    Status = pOpenAdapterFromHdc(&FromHdc);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTOpenAdapterFromHdc returned 0x%lx, expected 0\n",
       (ULONG)Status);

    if (Status == STATUS_SUCCESS)
    {
        ok(FromHdc.hAdapter != 0,
           "D3DKMTOpenAdapterFromHdc returned an empty adapter handle\n");
        ok((FromHdc.AdapterLuid.LowPart != 0) || (FromHdc.AdapterLuid.HighPart != 0),
           "D3DKMTOpenAdapterFromHdc returned an empty adapter LUID\n");
    }

    if (pCloseAdapter && FromHdc.hAdapter)
    {
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        Status = pCloseAdapter(&CloseAdapter);
        ok(Status == STATUS_SUCCESS,
           "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
           (ULONG)Status);
    }

    /* The same, opening the adapter by the name of the device. */
    if (pOpenAdapterFromDeviceName)
    {
        ZeroMemory(&FromDeviceName, sizeof(FromDeviceName));
        FromDeviceName.pDeviceName = L"\\\\.\\DISPLAY1";

        Status = pOpenAdapterFromDeviceName(&FromDeviceName);
        ok(Status == STATUS_SUCCESS,
           "D3DKMTOpenAdapterFromDeviceName returned 0x%lx, expected 0\n",
           (ULONG)Status);

        if (Status == STATUS_SUCCESS)
        {
            ok(FromDeviceName.hAdapter != 0,
               "D3DKMTOpenAdapterFromDeviceName returned an empty adapter handle\n");

            if (pCloseAdapter && FromDeviceName.hAdapter)
            {
                ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
                CloseAdapter.hAdapter = FromDeviceName.hAdapter;
                Status = pCloseAdapter(&CloseAdapter);
                ok(Status == STATUS_SUCCESS,
                   "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
                   (ULONG)Status);
            }
        }
    }

    /*
     * The opening by the name of a GDI display is answered by the emulation
     * of gdi32, which needs a display device that the machine running the
     * test may not have.
     */
    if (pOpenAdapterFromGdiDisplayName)
    {
        ZeroMemory(&FromDisplayName, sizeof(FromDisplayName));
        wcscpy(FromDisplayName.DeviceName, L"\\\\.\\DISPLAY1");

        Status = pOpenAdapterFromGdiDisplayName(&FromDisplayName);
        ok((Status == STATUS_SUCCESS) || (Status == STATUS_INVALID_PARAMETER),
           "D3DKMTOpenAdapterFromGdiDisplayName returned 0x%lx, expected 0 or 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);

        if (Status == STATUS_SUCCESS)
        {
            ok(FromDisplayName.hAdapter != 0,
               "D3DKMTOpenAdapterFromGdiDisplayName returned an empty adapter handle\n");

            if (pCloseAdapter && FromDisplayName.hAdapter)
            {
                ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
                CloseAdapter.hAdapter = FromDisplayName.hAdapter;
                Status = pCloseAdapter(&CloseAdapter);
                ok(Status == STATUS_SUCCESS,
                   "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
                   (ULONG)Status);
            }
        }
    }

    ReleaseDC(NULL, hDc);
}
