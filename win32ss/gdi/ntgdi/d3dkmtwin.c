/*
 * PROJECT:     ReactOS Gaming Win32k
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     What the WDDM 3.2 bridge needs from the objects of win32k
 * COPYRIGHT:   Copyright 2026 LiberNT and ReactOS contributors
 *
 * drivers/wddm is built with the declarations of WDDM 3.2, so it does not see
 * the structures of win32k: this is the part of the bridge that does. The
 * entry points come from gdi/ntgdi/d3dkmt.c and gdibatch.c of LiberNT, without
 * those of its compositor.
 */

/* INCLUDES ******************************************************************/

#include <win32k.h>

#define NDEBUG
#include <debug.h>

/* The interface with the graphics kernel; see drivers/wddm/wddm_bridge.h */
NTSTATUS NTAPI DxgEngQueryDcDevice(_In_ HDC hDc, _Out_writes_(16) PWCHAR DeviceName);
BOOLEAN NTAPI DxgEngQueryWindowDevice(_In_ HWND hWindow, _Out_writes_(16) PWCHAR DeviceName, _Out_ PBOOLEAN HaveDevice);
BOOLEAN NTAPI DxgkEngAddRedirBitmapD3DDirtyRgn(_In_ ULONG_PTR SurfaceHandle, _In_reads_(DirtyRectCount) const RECT *DirtyRects, _In_ UINT DirtyRectCount, _In_reads_(ContextCount) const HANDLE *Contexts, _In_ UINT ContextCount);
NTSTATUS NTAPI DxgkEngQueryWindowPresentState(_In_ ULONG_PTR WindowHandle);
VOID NTAPI DxgkEngRefreshComposition(VOID);
NTSTATUS NTAPI DxgkEngAdmitRedirectedBltPresent(_In_ const VOID *Present);
NTSTATUS NTAPI DxgkEngIssueWindowBltTarget(_In_ ULONG_PTR WindowHandle, _Out_ PVOID Target);
NTSTATUS NTAPI DxgkEngCancelWindowBltTarget(_In_ ULONG_PTR WindowHandle, _In_ ULONGLONG UpdateId);
NTSTATUS NTAPI DxgkEngQueryRedirectedBltClient(_In_ const VOID *Present, _Out_ RECT *ClientRect);
NTSTATUS NTAPI DxgkEngCancelRedirectedBltPresent(_In_ const VOID *Present);
NTSTATUS NTAPI DxgkEngCompleteRedirectedBltPresent(_In_ const VOID *Present, _In_reads_(DirtyRectCount) const RECT *DirtyRects, _In_ UINT DirtyRectCount, _In_reads_(ContextCount) const HANDLE *Contexts, _In_ UINT ContextCount);

static const GUID DisplayAdapterInterface =
    { 0x1ca05180, 0xa699, 0x450a, { 0x9a, 0x0c, 0xde, 0x4f, 0xbe, 0x3d, 0xdd, 0x89 } };

/* FUNCTIONS *****************************************************************/

static
NTSTATUS
NTAPI
EngpAdapterInterfaceNotification(
    _In_ PVOID NotificationStructure,
    _Inout_opt_ PVOID Context)
{
    UNREFERENCED_PARAMETER(NotificationStructure);
    UNREFERENCED_PARAMETER(Context);

    /* gdi32 #1004: DXGI finds out here that its list of adapters is old */
    InterlockedIncrement((PLONG)&GdiHandleTable->ulAdapterUniq);
    return STATUS_SUCCESS;
}

VOID
NTAPI
EngpRegisterAdapterNotification(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PVOID NotificationEntry;
    NTSTATUS Status;

    /* win32k is not unloaded, so there is nobody to remove it */
    Status = IoRegisterPlugPlayNotification(EventCategoryDeviceInterfaceChange,
                                            0,
                                            (PVOID)&DisplayAdapterInterface,
                                            DriverObject,
                                            EngpAdapterInterfaceNotification,
                                            NULL,
                                            &NotificationEntry);
    if (!NT_SUCCESS(Status))
        DPRINT1("Adapter interface notification not registered: 0x%08lx\n", Status);
}

/* The name of the device object of the display that a DC draws to */
NTSTATUS
NTAPI
DxgEngQueryDcDevice(
    _In_ HDC hDc,
    _Out_writes_(16) PWCHAR DeviceName)
{
    NTSTATUS Status = STATUS_SUCCESS;
    PDC pdc;

    C_ASSERT(sizeof(pdc->ppdev->pGraphicsDevice->szNtDeviceName) == 16 * sizeof(WCHAR));

    pdc = DC_LockDc(hDc);
    if (!pdc) return STATUS_INVALID_PARAMETER;

    if (pdc->dctype != DCTYPE_DIRECT || !pdc->ppdev || !(pdc->ppdev->flFlags & PDEV_DISPLAY))
        Status = STATUS_INVALID_HANDLE;
    else if (!pdc->ppdev->pGraphicsDevice)
        Status = STATUS_INVALID_PARAMETER;
    else if (pdc->ppdev->pGraphicsDevice->szNtDeviceName[0] == UNICODE_NULL)
        Status = STATUS_INVALID_HANDLE;
    else
    {
        RtlCopyMemory(DeviceName, pdc->ppdev->pGraphicsDevice->szNtDeviceName, 16 * sizeof(WCHAR));
        DeviceName[15] = UNICODE_NULL;
    }

    DC_UnlockDc(pdc);
    return Status;
}

/* FALSE if this is not a window; otherwise the display where its center is */
BOOLEAN
NTAPI
DxgEngQueryWindowDevice(
    _In_ HWND hWindow,
    _Out_writes_(16) PWCHAR DeviceName,
    _Out_ PBOOLEAN HaveDevice)
{
    BOOL Entered = UserIsEntered();
    PMONITOR Monitor;
    PPDEVOBJ ppdev;
    POINT Center;
    PWND Window;

    *HaveDevice = FALSE;

    if (!Entered) UserEnterShared();

    Window = ValidateHwndNoErr(hWindow);
    if (Window)
    {
        Center.x = (LONG)(((LONGLONG)Window->rcWindow.left + Window->rcWindow.right) / 2);
        Center.y = (LONG)(((LONGLONG)Window->rcWindow.top + Window->rcWindow.bottom) / 2);

        Monitor = UserMonitorFromPoint(Center, MONITOR_DEFAULTTONULL);
        ppdev = Monitor ? (PPDEVOBJ)Monitor->hDev : NULL;
        if (ppdev && ppdev->pGraphicsDevice &&
            ppdev->pGraphicsDevice->szNtDeviceName[0] != UNICODE_NULL)
        {
            RtlCopyMemory(DeviceName, ppdev->pGraphicsDevice->szNtDeviceName, 16 * sizeof(WCHAR));
            DeviceName[15] = UNICODE_NULL;
            *HaveDevice = TRUE;
        }
    }

    if (!Entered) UserLeave();
    return Window != NULL;
}

/* The hardware cursor belongs to the display driver of the other stack */
NTSTATUS
FASTCALL
DxgWin32kSetPointerShape(
    _In_ ULONG Flags,
    _In_ UINT Width,
    _In_ UINT Height,
    _In_ UINT Pitch,
    _In_ const VOID *pPixels,
    _In_ UINT XHot,
    _In_ UINT YHot)
{
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
FASTCALL
DxgWin32kSetPointerPosition(
    _In_ INT X,
    _In_ INT Y,
    _In_ BOOLEAN Visible)
{
    return STATUS_NOT_SUPPORTED;
}

/* No window owns a part of the primary surface: there is nothing to clear */
VOID
FASTCALL
DxgWin32kOnWindowHidden(
    _In_ HWND hWnd)
{
}

/* CALLBACKS OF DXGKRNL ******************************************************/

NTSTATUS
NTAPI
DxgkEngQueryWindowPresentState(
    _In_ ULONG_PTR WindowHandle)
{
    NTSTATUS Status = STATUS_SUCCESS;
    BOOL Entered;
    PWND Window;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return STATUS_INVALID_DEVICE_STATE;

    Entered = UserIsEntered();
    if (!Entered) UserEnterShared();

    Window = ValidateHwndNoErr((HWND)WindowHandle);
    if (!Window)
    {
        Status = STATUS_INVALID_HANDLE;
    }
    else if (!IntIsWindowVisible(Window) ||
             (Window->style & WS_MINIMIZE) ||
             RECTL_bIsEmptyRect(&Window->rcClient))
    {
        Status = STATUS_GRAPHICS_PRESENT_OCCLUDED;
    }

    if (!Entered) UserLeave();
    return Status;
}

/*
 * The rest is the redirection of a window to a surface of the compositor. This
 * win32k draws the windows on the screen, so no window has such a surface.
 */

BOOLEAN
NTAPI
DxgkEngAddRedirBitmapD3DDirtyRgn(
    _In_ ULONG_PTR SurfaceHandle,
    _In_reads_(DirtyRectCount) const RECT *DirtyRects,
    _In_ UINT DirtyRectCount,
    _In_reads_(ContextCount) const HANDLE *Contexts,
    _In_ UINT ContextCount)
{
    return FALSE;
}

VOID
NTAPI
DxgkEngRefreshComposition(VOID)
{
}

NTSTATUS
NTAPI
DxgkEngIssueWindowBltTarget(
    _In_ ULONG_PTR WindowHandle,
    _Out_ PVOID Target)
{
    return STATUS_DEVICE_NOT_READY;
}

NTSTATUS
NTAPI
DxgkEngCancelWindowBltTarget(
    _In_ ULONG_PTR WindowHandle,
    _In_ ULONGLONG UpdateId)
{
    return STATUS_NOT_FOUND;
}

NTSTATUS
NTAPI
DxgkEngAdmitRedirectedBltPresent(
    _In_ const VOID *Present)
{
    return STATUS_DEVICE_NOT_READY;
}

NTSTATUS
NTAPI
DxgkEngQueryRedirectedBltClient(
    _In_ const VOID *Present,
    _Out_ RECT *ClientRect)
{
    return STATUS_DEVICE_NOT_READY;
}

NTSTATUS
NTAPI
DxgkEngCancelRedirectedBltPresent(
    _In_ const VOID *Present)
{
    return STATUS_NOT_FOUND;
}

NTSTATUS
NTAPI
DxgkEngCompleteRedirectedBltPresent(
    _In_ const VOID *Present,
    _In_reads_(DirtyRectCount) const RECT *DirtyRects,
    _In_ UINT DirtyRectCount,
    _In_reads_(ContextCount) const HANDLE *Contexts,
    _In_ UINT ContextCount)
{
    return STATUS_DEVICE_NOT_READY;
}

/* EOF */
