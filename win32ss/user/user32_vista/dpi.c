/*
 * PROJECT:     ReactOS Kernel - Vista+ APIs
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     DPI functions for user32 and user32_vista.
 * COPYRIGHT:   Copyright 2024 Carl Bialorucki <cbialo2@outlook.com>
 */

#define WIN32_NO_STATUS
#define _INC_WINDOWS
#define COM_NO_WINDOWS_H
#include <windef.h>
#include <wingdi.h>
#include <winuser.h>

HDC APIENTRY
NtUserGetDC(HWND hWnd);

#define NDEBUG
#include <debug.h>

/*
 * @stub
 */
UINT
WINAPI
GetDpiForSystem(VOID)
{
    HDC hDC;
    UINT Dpi;
    hDC = NtUserGetDC(NULL);
    Dpi = GetDeviceCaps(hDC, LOGPIXELSY);
    ReleaseDC(NULL, hDC);
    return Dpi;
}

static BOOL g_bProcessDPIAware = FALSE;

/*
 * @implemented
 */
UINT
WINAPI
GetDpiForWindow(
    _In_ HWND hWnd)
{
    HDC hDC;
    UINT Dpi;

    hDC = GetDC(hWnd);
    if (hDC)
    {
        Dpi = GetDeviceCaps(hDC, LOGPIXELSY);
        ReleaseDC(hWnd, hDC);
    }
    else
    {
        Dpi = GetDpiForSystem();
    }
    return Dpi;
}

/*
 * @implemented
 */
BOOL
WINAPI
IsProcessDPIAware(VOID)
{
    return g_bProcessDPIAware;
}

/*
 * @implemented
 */
BOOL
WINAPI
SetProcessDPIAware(VOID)
{
    g_bProcessDPIAware = TRUE;
    return TRUE;
}

/*
 * @stub
 */
BOOL
WINAPI
SetProcessDpiAwarenessContext(
    _In_ DPI_AWARENESS_CONTEXT context)
{
    UNREFERENCED_PARAMETER(context);
    g_bProcessDPIAware = TRUE;
    return TRUE;
}

/*
 * @stub
 */
BOOL
WINAPI
GetProcessDpiAwarenessInternal(
    _In_  HANDLE process,
    _Out_ DPI_AWARENESS *awareness)
{
    UNREFERENCED_PARAMETER(process);
    if (awareness)
        *awareness = g_bProcessDPIAware ? DPI_AWARENESS_UNAWARE : DPI_AWARENESS_UNAWARE;
    return g_bProcessDPIAware;
}

/*
 * @implemented
 */
BOOL
WINAPI
GetDpiForMonitorInternal(
    _In_  HMONITOR monitor,
    _In_  UINT type,
    _Out_ UINT *x,
    _Out_ UINT *y)
{
    HDC hDC;
    UINT dpi;

    UNREFERENCED_PARAMETER(monitor);
    UNREFERENCED_PARAMETER(type);

    if (!x || !y)
        return FALSE;

    hDC = GetDC(NULL);
    if (hDC)
    {
        dpi = GetDeviceCaps(hDC, LOGPIXELSX);
        *x = dpi;
        *y = GetDeviceCaps(hDC, LOGPIXELSY);
        ReleaseDC(NULL, hDC);
        return TRUE;
    }

    *x = GetDpiForSystem();
    *y = GetDpiForSystem();
    return TRUE;
}

/*
 * @implemented
 */
BOOL
WINAPI
LogicalToPhysicalPoint(
    _In_ HWND hwnd,
    _Inout_ POINT *point)
{
    HDC hDC;
    UINT dpiX, dpiY;

    if (!point)
        return FALSE;

    hDC = GetDC(hwnd);
    if (hDC)
    {
        dpiX = GetDeviceCaps(hDC, LOGPIXELSX);
        dpiY = GetDeviceCaps(hDC, LOGPIXELSY);
        ReleaseDC(hwnd, hDC);
    }
    else
    {
        dpiX = GetDpiForSystem();
        dpiY = GetDpiForSystem();
    }

    point->x = (LONG)((LONGLONG)point->x * dpiX / 96);
    point->y = (LONG)((LONGLONG)point->y * dpiY / 96);

    return TRUE;
}

