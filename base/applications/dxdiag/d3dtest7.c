/*
 * PROJECT:         ReactX Diagnosis Application
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/applications/dxdiag/d3dtest7.c
 * PURPOSE:         ReactX Direct3D 7 tests
 * PROGRAMMERS:     Gregor Gullwi <gbrunmar (dot) ros (at) gmail (dot) com>
 */

#include "precomp.h"
#include <d3d.h>

BOOL D3D7Test(GUID *lpDevice, HWND hWnd)
{
    static const D3DCOLOR Colors[] =
    {
        0x00ff0000,
        0x0000ff00,
        0x000000ff
    };
    IDirectDraw7 *ddraw = NULL;
    IDirect3D7 *d3d = NULL;
    IDirect3DDevice7 *device = NULL;
    IDirectDrawSurface7 *primary = NULL;
    IDirectDrawSurface7 *target = NULL;
    IDirectDrawClipper *clipper = NULL;
    DDSURFACEDESC2 desc;
    HRESULT hr;
    ULONG Index;

    UNREFERENCED_PARAMETER(lpDevice);

    hr = DirectDrawCreateEx(NULL, (VOID **)&ddraw, &IID_IDirectDraw7, NULL);
    if (FAILED(hr))
        return FALSE;

    hr = IDirectDraw7_SetCooperativeLevel(ddraw, hWnd, DDSCL_NORMAL);
    if (FAILED(hr))
        goto Done;

    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DDSD_CAPS;
    desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    hr = IDirectDraw7_CreateSurface(ddraw, &desc, &primary, NULL);
    if (FAILED(hr))
        goto Done;

    hr = IDirectDraw7_CreateClipper(ddraw, 0, &clipper, NULL);
    if (FAILED(hr))
        goto Done;
    hr = IDirectDrawClipper_SetHWnd(clipper, 0, hWnd);
    if (FAILED(hr))
        goto Done;
    hr = IDirectDrawSurface7_SetClipper(primary, clipper);
    if (FAILED(hr))
        goto Done;

    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE;
    desc.dwWidth = 800;
    desc.dwHeight = 600;
    desc.ddpfPixelFormat.dwSize = sizeof(desc.ddpfPixelFormat);
    desc.ddpfPixelFormat.dwFlags = DDPF_RGB;
    desc.ddpfPixelFormat.dwRGBBitCount = 32;
    desc.ddpfPixelFormat.dwRBitMask = 0x00ff0000;
    desc.ddpfPixelFormat.dwGBitMask = 0x0000ff00;
    desc.ddpfPixelFormat.dwBBitMask = 0x000000ff;
    hr = IDirectDraw7_CreateSurface(ddraw, &desc, &target, NULL);
    if (FAILED(hr))
        goto Done;

    hr = IDirectDraw7_QueryInterface(ddraw, &IID_IDirect3D7, (VOID **)&d3d);
    if (FAILED(hr))
        goto Done;
    hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DTnLHalDevice, target, &device);
    if (FAILED(hr))
        goto Done;

    for (Index = 0; Index < ARRAYSIZE(Colors) && SUCCEEDED(hr); Index++)
    {
        hr = IDirect3DDevice7_Clear(device, 0, NULL, D3DCLEAR_TARGET,
                                    Colors[Index], 0.0, 0);
        if (SUCCEEDED(hr))
            hr = IDirectDrawSurface7_Blt(primary, NULL, target, NULL,
                                         DDBLT_WAIT, NULL);
        if (SUCCEEDED(hr))
        {
            UpdateWindow(hWnd);
            Sleep(300);
        }
    }

Done:
    if (device)
        IDirect3DDevice7_Release(device);
    if (d3d)
        IDirect3D7_Release(d3d);
    if (target)
        IDirectDrawSurface7_Release(target);
    if (clipper)
        IDirectDrawClipper_Release(clipper);
    if (primary)
        IDirectDrawSurface7_Release(primary);
    if (ddraw)
        IDirectDraw7_Release(ddraw);
    return SUCCEEDED(hr);
}
