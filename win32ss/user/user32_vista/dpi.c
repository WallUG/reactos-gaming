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

    hDC = NtUserGetDC(hWnd);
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

static DPI_AWARENESS_CONTEXT g_dpiAwarenessContext = DPI_AWARENESS_CONTEXT_UNAWARE;

/*
 * @implemented
 */
BOOL
WINAPI
SetProcessDpiAwarenessContext(
    _In_ DPI_AWARENESS_CONTEXT context)
{
    g_dpiAwarenessContext = context;
    g_bProcessDPIAware = (context != DPI_AWARENESS_CONTEXT_UNAWARE);
    return TRUE;
}

/*
 * @implemented
 */
BOOL
WINAPI
GetProcessDpiAwarenessInternal(
    _In_  HANDLE process,
    _Out_ DPI_AWARENESS *awareness)
{
    UNREFERENCED_PARAMETER(process);
    if (!awareness)
        return FALSE;

    if (g_dpiAwarenessContext == DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE ||
        g_dpiAwarenessContext == DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
    {
        *awareness = DPI_AWARENESS_PER_MONITOR_AWARE;
    }
    else if (g_dpiAwarenessContext == DPI_AWARENESS_CONTEXT_SYSTEM_AWARE)
    {
        *awareness = DPI_AWARENESS_SYSTEM_AWARE;
    }
    else
    {
        *awareness = DPI_AWARENESS_UNAWARE;
    }
    return TRUE;
}

/*
 * @implemented
 */
BOOL
WINAPI
SetProcessDpiAwarenessInternal(
    _In_ DPI_AWARENESS awareness)
{
    if (awareness == DPI_AWARENESS_PER_MONITOR_AWARE)
    {
        g_dpiAwarenessContext = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE;
    }
    else if (awareness == DPI_AWARENESS_SYSTEM_AWARE)
    {
        g_dpiAwarenessContext = DPI_AWARENESS_CONTEXT_SYSTEM_AWARE;
    }
    else
    {
        g_dpiAwarenessContext = DPI_AWARENESS_CONTEXT_UNAWARE;
    }
    g_bProcessDPIAware = (awareness != DPI_AWARENESS_UNAWARE);
    return TRUE;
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

    hDC = NtUserGetDC(NULL);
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

    hDC = NtUserGetDC(hwnd);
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

/*
 * @implemented
 */
BOOL
WINAPI
PhysicalToLogicalPoint(
    _In_ HWND hwnd,
    _Inout_ POINT *point)
{
    HDC hDC;
    UINT dpiX, dpiY;

    if (!point)
        return FALSE;

    hDC = NtUserGetDC(hwnd);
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

    if (dpiX == 0)
        dpiX = 96;
    if (dpiY == 0)
        dpiY = 96;

    point->x = (LONG)((LONGLONG)point->x * 96 / dpiX);
    point->y = (LONG)((LONGLONG)point->y * 96 / dpiY);

    return TRUE;
}

/*
 * @implemented
 */
BOOL
WINAPI
GetPhysicalCursorPos(
    _Out_ LPPOINT lpPoint)
{
    return GetCursorPos(lpPoint);
}

/*
 * @implemented
 */
BOOL
WINAPI
SetPhysicalCursorPos(
    _In_ INT X,
    _In_ INT Y)
{
    return SetCursorPos(X, Y);
}

/*
 * @implemented
 */
HWND
WINAPI
WindowFromPhysicalPoint(
    _In_ POINT Point)
{
    return WindowFromPoint(Point);
}


#ifndef SM_CXPADDEDBORDER
#define SM_CXPADDEDBORDER 92
#endif

/*
 * @implemented
 */
INT
WINAPI
GetSystemMetricsForDpi(
    _In_ INT nIndex,
    _In_ UINT dpi)
{
    INT Value = GetSystemMetrics(nIndex);
    UINT SystemDpi = GetDpiForSystem();

    if (!dpi || dpi == SystemDpi)
        return Value;

    switch (nIndex)
    {
        case SM_CXVSCROLL:
        case SM_CYHSCROLL:
        case SM_CYCAPTION:
        case SM_CYVTHUMB:
        case SM_CXHTHUMB:
        case SM_CXICON:
        case SM_CYICON:
        case SM_CXCURSOR:
        case SM_CYCURSOR:
        case SM_CYMENU:
        case SM_CYVSCROLL:
        case SM_CXHSCROLL:
        case SM_CXSIZE:
        case SM_CYSIZE:
        case SM_CXFRAME:
        case SM_CYFRAME:
        case SM_CXICONSPACING:
        case SM_CYICONSPACING:
        case SM_CXSMICON:
        case SM_CYSMICON:
        case SM_CYSMCAPTION:
        case SM_CXSMSIZE:
        case SM_CYSMSIZE:
        case SM_CXMENUSIZE:
        case SM_CYMENUSIZE:
        case SM_CXMENUCHECK:
        case SM_CYMENUCHECK:
        case SM_CXPADDEDBORDER:
            return (INT)(((LONGLONG)Value * dpi + SystemDpi / 2) / SystemDpi);

        default:
            return Value;
    }
}
