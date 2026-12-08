/*
 * PROJECT:         ReactX Diagnosis Application
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/applications/dxdiag/d3dtest9.c
 * PURPOSE:         ReactX Direct3D 9 tests
 * PROGRAMMERS:     Gregor Gullwi <gbrunmar (dot) ros (at) gmail (dot) com>
 */

#include "precomp.h"
#include <d3d9.h>

BOOL D3D9Test(GUID *lpDevice, HWND hWnd)
{
    static const D3DCOLOR Colors[] =
    {
        D3DCOLOR_XRGB(255, 0, 0),
        D3DCOLOR_XRGB(0, 255, 0),
        D3DCOLOR_XRGB(0, 0, 255)
    };
    IDirect3D9 *d3d = NULL;
    IDirect3DDevice9 *device = NULL;
    D3DPRESENT_PARAMETERS pp;
    HRESULT hr = D3D_OK;
    ULONG Index;

    UNREFERENCED_PARAMETER(lpDevice);

    d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d)
        return FALSE;

    ZeroMemory(&pp, sizeof(pp));
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth = 800;
    pp.BackBufferHeight = 600;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.EnableAutoDepthStencil = FALSE;

    hr = IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL,
                                 hWnd, D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                 &pp, &device);
    if (FAILED(hr))
    {
        IDirect3D9_Release(d3d);
        return FALSE;
    }

    for (Index = 0; Index < ARRAYSIZE(Colors) && SUCCEEDED(hr); Index++)
    {
        hr = IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET,
                                    Colors[Index], 0.0f, 0);
        if (SUCCEEDED(hr))
            hr = IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL);
        if (SUCCEEDED(hr))
        {
            UpdateWindow(hWnd);
            Sleep(300);
        }
    }

    IDirect3DDevice9_Release(device);
    IDirect3D9_Release(d3d);
    return SUCCEEDED(hr);
}
