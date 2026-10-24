/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPL - See COPYING in the top level directory
 * PURPOSE:         Test for DPI awareness APIs (NT 6.0+)
 * PROGRAMMER:      ReactOS contributors
 */

#include "precomp.h"

/*
 * The SDK of this tree does not declare all these functions.
 */
UINT WINAPI GetDpiForSystem(VOID);
UINT WINAPI GetDpiForWindow(_In_ HWND hwnd);
BOOL WINAPI IsProcessDPIAware(VOID);
BOOL WINAPI SetProcessDPIAware(VOID);
BOOL WINAPI LogicalToPhysicalPoint(_In_ HWND hwnd, _Inout_ POINT *lpPoint);
BOOL WINAPI GetDpiForMonitorInternal(_In_ HMONITOR hmonitor,
                                     _In_ UINT dpiType,
                                     _Out_ UINT *dpiX,
                                     _Out_ UINT *dpiY);
BOOL WINAPI SetProcessDpiAwarenessContext(_In_ DPI_AWARENESS_CONTEXT context);
BOOL WINAPI GetProcessDpiAwarenessInternal(_In_ HANDLE process,
                                           _Out_ DPI_AWARENESS *awareness);
BOOL WINAPI SetProcessDpiAwarenessInternal(_In_ DPI_AWARENESS awareness);

#define MDT_EFFECTIVE_DPI 0
#define MDT_ANGULAR_DPI 1
#define MDT_RAW_DPI 2

void Test_DPIAware_Basic(void)
{
    BOOL bRet;
    HWND hWnd;
    POINT pt;
    UINT xDpi;

    /* IsProcessDPIAware should return a boolean value */
    bRet = IsProcessDPIAware();
    ok(bRet == TRUE || bRet == FALSE, "IsProcessDPIAware returned %d\n", bRet);

    /* SetProcessDPIAware should succeed */
    bRet = SetProcessDPIAware();
    ok(bRet == TRUE, "SetProcessDPIAware returned %d\n", bRet);

    /* After setting, IsProcessDPIAware should return TRUE */
    bRet = IsProcessDPIAware();
    ok(bRet == TRUE, "IsProcessDPIAware after SetProcessDPIAware returned %d\n", bRet);

    /* GetDpiForSystem should return a valid DPI (>= 96) */
    xDpi = GetDpiForSystem();
    ok(xDpi >= 96, "GetDpiForSystem returned %u\n", xDpi);

    /* GetDpiForWindow should return a valid DPI for any window */
    hWnd = GetDesktopWindow();
    xDpi = GetDpiForWindow(hWnd);
    ok(xDpi >= 96, "GetDpiForWindow returned %u\n", xDpi);

    /* LogicalToPhysicalPoint should convert coordinates */
    pt.x = 96;
    pt.y = 96;
    bRet = LogicalToPhysicalPoint(hWnd, &pt);
    ok(bRet == TRUE, "LogicalToPhysicalPoint returned %d\n", bRet);
    ok(pt.x >= 96 && pt.y >= 96,
       "LogicalToPhysicalPoint returned (%ld, %ld)\n", pt.x, pt.y);
}

void Test_DPIAware_InvalidParams(void)
{
    BOOL bRet;
    POINT pt;

    /* LogicalToPhysicalPoint with NULL hwnd should fail gracefully */
    pt.x = 0;
    pt.y = 0;
    bRet = LogicalToPhysicalPoint(NULL, &pt);
    ok(bRet == TRUE || bRet == FALSE, "LogicalToPhysicalPoint(NULL) returned %d\n", bRet);

    /* LogicalToPhysicalPoint with NULL point should fail gracefully */
    bRet = LogicalToPhysicalPoint(GetDesktopWindow(), NULL);
    ok(bRet == FALSE, "LogicalToPhysicalPoint(NULL point) returned %d\n", bRet);
}

void Test_DPIAware_Monitor(void)
{
    BOOL bRet;
    UINT xDpi, yDpi;
    HMONITOR hMonitor;

    hMonitor = MonitorFromWindow(GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
    ok(hMonitor != NULL, "MonitorFromWindow returned NULL\n");

    /* GetDpiForMonitorInternal should return valid DPI for the primary monitor */
    xDpi = 0xDEADBEEF;
    yDpi = 0xDEADBEEF;
    bRet = GetDpiForMonitorInternal(hMonitor, MDT_EFFECTIVE_DPI, &xDpi, &yDpi);
    ok(bRet == TRUE, "GetDpiForMonitorInternal returned %d\n", bRet);
    ok(xDpi >= 96 && yDpi >= 96,
       "GetDpiForMonitorInternal returned (%u, %u)\n", xDpi, yDpi);

    /* GetDpiForMonitorInternal with NULL monitor should fail gracefully */
    xDpi = 0xDEADBEEF;
    yDpi = 0xDEADBEEF;
    bRet = GetDpiForMonitorInternal(NULL, MDT_EFFECTIVE_DPI, &xDpi, &yDpi);
    ok(bRet == FALSE, "GetDpiForMonitorInternal(NULL) should fail, returned %d\n", bRet);
}

void Test_DPIAwarenessContext(void)
{
    BOOL bRet;
    DPI_AWARENESS awareness;
    DPI_AWARENESS_CONTEXT ctx;

    /* SetProcessDpiAwarenessContext with PER_MONITOR_AWARE */
    ctx = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE;
    bRet = SetProcessDpiAwarenessContext(ctx);
    ok(bRet == TRUE, "SetProcessDpiAwarenessContext(PER_MONITOR_AWARE) returned %d\n", bRet);

    /* GetProcessDpiAwarenessInternal should report PER_MONITOR_AWARE */
    bRet = GetProcessDpiAwarenessInternal((HANDLE)-1, &awareness);
    ok(bRet == TRUE, "GetProcessDpiAwarenessInternal returned %d\n", bRet);
    ok(awareness == DPI_AWARENESS_PER_MONITOR_AWARE,
       "GetProcessDpiAwarenessInternal returned %d, expected %d\n",
       awareness, DPI_AWARENESS_PER_MONITOR_AWARE);

    /* SetProcessDpiAwarenessInternal with SYSTEM_AWARE */
    bRet = SetProcessDpiAwarenessInternal(DPI_AWARENESS_SYSTEM_AWARE);
    ok(bRet == TRUE, "SetProcessDpiAwarenessInternal(SYSTEM_AWARE) returned %d\n", bRet);

    /* IsProcessDPIAware should return TRUE */
    bRet = IsProcessDPIAware();
    ok(bRet == TRUE, "IsProcessDPIAware after SetProcessDpiAwarenessInternal(SYSTEM_AWARE) returned %d\n", bRet);

    /* GetProcessDpiAwarenessInternal should report SYSTEM_AWARE */
    bRet = GetProcessDpiAwarenessInternal((HANDLE)-1, &awareness);
    ok(bRet == TRUE, "GetProcessDpiAwarenessInternal returned %d\n", bRet);
    ok(awareness == DPI_AWARENESS_SYSTEM_AWARE,
       "GetProcessDpiAwarenessInternal returned %d, expected %d\n",
       awareness, DPI_AWARENESS_SYSTEM_AWARE);

    /* Reset to UNAWARE */
    bRet = SetProcessDpiAwarenessInternal(DPI_AWARENESS_UNAWARE);
    ok(bRet == TRUE, "SetProcessDpiAwarenessInternal(UNAWARE) returned %d\n", bRet);

    bRet = IsProcessDPIAware();
    ok(bRet == FALSE, "IsProcessDPIAware after SetProcessDpiAwarenessInternal(UNAWARE) returned %d\n", bRet);

    /* GetProcessDpiAwarenessInternal with NULL awareness should fail */
    bRet = GetProcessDpiAwarenessInternal((HANDLE)-1, NULL);
    ok(bRet == FALSE, "GetProcessDpiAwarenessInternal(NULL awareness) returned %d\n", bRet);
}

START_TEST(DPIAware)
{
    Test_DPIAware_Basic();
    Test_DPIAware_InvalidParams();
    Test_DPIAware_Monitor();
    Test_DPIAwarenessContext();
}