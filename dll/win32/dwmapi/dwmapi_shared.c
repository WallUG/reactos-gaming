/*
 * PROJECT:     ReactOS DWM shared surfaces
 * LICENSE:     LGPL-2.1-or-later
 * PURPOSE:     Real per-window shared sections for DwmpDxGet/UpdateWindowSharedSurface
 */

#include <stdarg.h>

#include "dwmapi_shared.h"
#include <dwmapi.h>
#include <reactos/rddm/dxgcompositor.h>

#define DWM_REDIRECTION_FLAG_SUPPORT_PRESENT_TO_GDI_SURFACE 0x10
#define DWM_SHARED_MAX_SURFACES 128
#define DWM_SHARED_SURFACE_WIDTH 1024
#define DWM_SHARED_SURFACE_HEIGHT 768
#define DWM_SHARED_FORMAT_B8G8R8A8_UNORM 87

typedef struct _DWM_SHARED_SURFACE
{
    HWND Window;
    HANDLE Section;
    PDXGKRNL_REDIRECTION_HEADER Header;
    UINT64 UpdateId;
    ULONG Format;
    ULONG Width;
    ULONG Height;
} DWM_SHARED_SURFACE, *PDWM_SHARED_SURFACE;

static CRITICAL_SECTION g_SurfaceLock;
static volatile LONG g_SurfaceLockState;
static BOOL g_CompositionRequested;
static DWM_SHARED_SURFACE g_Surfaces[DWM_SHARED_MAX_SURFACES];

static
VOID
DwmSharedCloseEntry(
    _Inout_ PDWM_SHARED_SURFACE Entry)
{
    if (Entry->Header)
        UnmapViewOfFile(Entry->Header);
    if (Entry->Section)
        CloseHandle(Entry->Section);
    ZeroMemory(Entry, sizeof(*Entry));
}

static
VOID
DwmSharedEnsureLock(VOID)
{
    if (InterlockedCompareExchange(&g_SurfaceLockState, 1, 0) == 0)
    {
        InitializeCriticalSection(&g_SurfaceLock);
        InterlockedExchange(&g_SurfaceLockState, 2);
    }
    while (InterlockedCompareExchange(&g_SurfaceLockState, 0, 0) != 2)
        SwitchToThread();
}

static
VOID
DwmSharedPruneClosedWindows(VOID)
{
    ULONG Index;

    for (Index = 0; Index < DWM_SHARED_MAX_SURFACES; Index++)
    {
        if (g_Surfaces[Index].Window && !IsWindow(g_Surfaces[Index].Window))
            DwmSharedCloseEntry(&g_Surfaces[Index]);
    }
}

BOOL
DwmSharedCompositionIsEnabled(VOID)
{
    HANDLE Compositor;

    if (!g_CompositionRequested)
        return FALSE;

    Compositor = OpenFileMappingW(FILE_MAP_READ, FALSE, L"DxgKrnlCompositorSurface");
    if (!Compositor)
        return FALSE;
    CloseHandle(Compositor);
    return TRUE;
}

HRESULT
DwmSharedCompositionSet(
    _In_ UINT Action)
{
    ULONG Index;

    if (Action != DWM_EC_DISABLECOMPOSITION && Action != DWM_EC_ENABLECOMPOSITION)
        return E_INVALIDARG;

    DwmSharedEnsureLock();
    EnterCriticalSection(&g_SurfaceLock);
    g_CompositionRequested = (Action == DWM_EC_ENABLECOMPOSITION);
    if (!g_CompositionRequested)
    {
        for (Index = 0; Index < DWM_SHARED_MAX_SURFACES; Index++)
            DwmSharedCloseEntry(&g_Surfaces[Index]);
    }
    LeaveCriticalSection(&g_SurfaceLock);

    if (g_CompositionRequested && !DwmSharedCompositionIsEnabled())
    {
        g_CompositionRequested = FALSE;
        return DWM_E_COMPOSITIONDISABLED;
    }
    return S_OK;
}

static
HRESULT
DwmSharedGetClientSize(
    _In_ HWND Window,
    _Out_ PULONG Width,
    _Out_ PULONG Height)
{
    RECT Rect;

    if (!GetClientRect(Window, &Rect))
        return E_HANDLE;
    if (Rect.right <= Rect.left || Rect.bottom <= Rect.top ||
        Rect.right - Rect.left > DWM_SHARED_SURFACE_WIDTH ||
        Rect.bottom - Rect.top > DWM_SHARED_SURFACE_HEIGHT)
    {
        return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    }

    *Width = Rect.right - Rect.left;
    *Height = Rect.bottom - Rect.top;
    return S_OK;
}

HRESULT WINAPI
DwmpDxGetWindowSharedSurface(
    _In_ HWND hwnd,
    _In_ LUID luidAdapter,
    _In_opt_ HMONITOR hmonitorAssociation,
    _In_ DWORD dwFlags,
    _Inout_ ULONG *pfmtWindow,
    _Out_ HANDLE *phDxSurface,
    _Out_ UINT64 *puiUpdateId)
{
    PDWM_SHARED_SURFACE Entry = NULL;
    PDXGKRNL_REDIRECTION_HEADER Header;
    HRESULT Status;
    ULONG Index, FreeIndex = DWM_SHARED_MAX_SURFACES;
    ULONG Width, Height;
    ULONG Format;
    HANDLE Duplicate = NULL;
    WCHAR SectionName[96];

    UNREFERENCED_PARAMETER(luidAdapter);
    UNREFERENCED_PARAMETER(hmonitorAssociation);

    if (!pfmtWindow || !phDxSurface || !puiUpdateId)
        return E_INVALIDARG;
    *phDxSurface = NULL;
    *puiUpdateId = 0;

    if (!DwmSharedCompositionIsEnabled())
        return DWM_E_COMPOSITIONDISABLED;
    if (!IsWindow(hwnd) || (dwFlags & ~DWM_REDIRECTION_FLAG_SUPPORT_PRESENT_TO_GDI_SURFACE))
        return E_INVALIDARG;

    Format = *pfmtWindow ? *pfmtWindow : DWM_SHARED_FORMAT_B8G8R8A8_UNORM;
    if (Format != DWM_SHARED_FORMAT_B8G8R8A8_UNORM)
        return E_INVALIDARG;
    Status = DwmSharedGetClientSize(hwnd, &Width, &Height);
    if (FAILED(Status))
        return Status;

    DwmSharedEnsureLock();
    EnterCriticalSection(&g_SurfaceLock);
    DwmSharedPruneClosedWindows();

    for (Index = 0; Index < DWM_SHARED_MAX_SURFACES; Index++)
    {
        if (g_Surfaces[Index].Window == hwnd)
        {
            Entry = &g_Surfaces[Index];
            break;
        }
        if (!g_Surfaces[Index].Window && FreeIndex == DWM_SHARED_MAX_SURFACES)
            FreeIndex = Index;
    }

    if (!Entry && FreeIndex != DWM_SHARED_MAX_SURFACES)
    {
        HANDLE Section;
        SIZE_T Bytes = DXGKRNL_REDIRECTION_PIXEL_OFFSET +
                       DWM_SHARED_SURFACE_WIDTH * DWM_SHARED_SURFACE_HEIGHT * 4;

        wsprintfW(SectionName, L"DxgKrnlWindowSurface_%08lx_%08x",
                  GetCurrentProcessId(), (ULONG)(ULONG_PTR)hwnd);
        Section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                     0, (DWORD)Bytes, SectionName);
        if (!Section)
        {
            LeaveCriticalSection(&g_SurfaceLock);
            return HRESULT_FROM_WIN32(GetLastError());
        }

        Header = MapViewOfFile(Section, FILE_MAP_ALL_ACCESS, 0, 0, 0);
        if (!Header)
        {
            CloseHandle(Section);
            LeaveCriticalSection(&g_SurfaceLock);
            return HRESULT_FROM_WIN32(GetLastError());
        }

        Entry = &g_Surfaces[FreeIndex];
        ZeroMemory(Entry, sizeof(*Entry));
        Entry->Window = hwnd;
        Entry->Section = Section;
        Entry->Header = Header;
        Entry->Format = Format;
        Entry->Width = Width;
        Entry->Height = Height;

        ZeroMemory(Header, Bytes);
        Header->Magic = DXGKRNL_REDIRECTION_MAGIC;
        Header->Size = sizeof(*Header);
        Header->Width = DWM_SHARED_SURFACE_WIDTH;
        Header->Height = DWM_SHARED_SURFACE_HEIGHT;
        Header->BytesPerPixel = 4;
        Header->Pitch = DWM_SHARED_SURFACE_WIDTH * 4;
        Header->WindowProcessId = GetCurrentProcessId();
        Header->WindowHandle = (ULONG)(ULONG_PTR)hwnd;
        Header->TargetRect.Right = Width;
        Header->TargetRect.Bottom = Height;
        Header->SourceRect = Header->TargetRect;
    }

    if (!Entry)
    {
        LeaveCriticalSection(&g_SurfaceLock);
        return HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_MEMORY);
    }

    Entry->Width = Width;
    Entry->Height = Height;
    Entry->Header->TargetRect.Right = Width;
    Entry->Header->TargetRect.Bottom = Height;
    Entry->Header->SourceRect = Entry->Header->TargetRect;
    Entry->UpdateId++;
    Entry->Header->Sequence = (ULONG)Entry->UpdateId;
    if (!DuplicateHandle(GetCurrentProcess(), Entry->Section,
                         GetCurrentProcess(), &Duplicate,
                         0, FALSE, DUPLICATE_SAME_ACCESS))
    {
        LeaveCriticalSection(&g_SurfaceLock);
        return HRESULT_FROM_WIN32(GetLastError());
    }

    *pfmtWindow = Entry->Format;
    *phDxSurface = Duplicate;
    *puiUpdateId = Entry->UpdateId;
    LeaveCriticalSection(&g_SurfaceLock);

    return (dwFlags & DWM_REDIRECTION_FLAG_SUPPORT_PRESENT_TO_GDI_SURFACE) ?
           DWM_S_GDI_REDIRECTION_SURFACE : S_OK;
}

static
HRESULT
DwmSharedNotifyUpdate(
    _In_ PDWM_SHARED_SURFACE Entry,
    _In_ UINT64 UpdateId)
{
    HANDLE Section;
    HANDLE Device;
    PDXGKRNL_REDIRECTION_HEADER Control;
    DXGKRNL_COMPOSITOR_UPDATE Update;
    DWORD Returned = 0;
    DWORD Error = ERROR_SUCCESS;
    BOOL Success;

    Section = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, L"DxgKrnlCompositorSurface");
    if (!Section)
        return HRESULT_FROM_WIN32(GetLastError());
    Control = MapViewOfFile(Section, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!Control)
    {
        CloseHandle(Section);
        return HRESULT_FROM_WIN32(GetLastError());
    }

    Control->Magic = DXGKRNL_REDIRECTION_MAGIC;
    Control->Size = sizeof(*Control);
    Control->Sequence = (ULONG)UpdateId;
    Control->WindowProcessId = Entry->Header->WindowProcessId;
    Control->WindowHandle = Entry->Header->WindowHandle;
    Control->ComposedSequence = 0;

    Device = CreateFileW(L"\\\\.\\DxgKrnl", GENERIC_READ | GENERIC_WRITE,
                         0, NULL, OPEN_EXISTING, 0, NULL);
    if (Device == INVALID_HANDLE_VALUE)
    {
        UnmapViewOfFile(Control);
        CloseHandle(Section);
        return HRESULT_FROM_WIN32(GetLastError());
    }

    Update.Size = sizeof(Update);
    Update.WindowHandle = (ULONG)(ULONG_PTR)Entry->Window;
    Update.UpdateIdLow = (ULONG)UpdateId;
    Update.UpdateIdHigh = (ULONG)(UpdateId >> 32);
    Success = DeviceIoControl(Device, IOCTL_DXGKRNL_COMPOSITOR_UPDATE,
                              &Update, sizeof(Update), NULL, 0, &Returned, NULL);
    if (!Success)
        Error = GetLastError();
    CloseHandle(Device);

    if (!Success)
    {
        UnmapViewOfFile(Control);
        CloseHandle(Section);
        return HRESULT_FROM_WIN32(Error);
    }
    if (Control->ComposedSequence != (ULONG)UpdateId)
    {
        UnmapViewOfFile(Control);
        CloseHandle(Section);
        return E_FAIL;
    }

    UnmapViewOfFile(Control);
    CloseHandle(Section);
    return S_OK;
}

HRESULT WINAPI
DwmpDxUpdateWindowSharedSurface(
    _In_ HWND hwnd,
    _In_ UINT64 uiUpdateId,
    _In_ DWORD dwFlags,
    _In_opt_ HMONITOR hmonitorAssociation,
    _In_ RECT *prc)
{
    PDWM_SHARED_SURFACE Entry = NULL;
    ULONG Index;

    UNREFERENCED_PARAMETER(hmonitorAssociation);

    if (dwFlags)
        return E_INVALIDARG;
    if (!DwmSharedCompositionIsEnabled())
        return DWM_E_COMPOSITIONDISABLED;
    if (!IsWindow(hwnd) || !uiUpdateId)
        return E_INVALIDARG;

    DwmSharedEnsureLock();
    EnterCriticalSection(&g_SurfaceLock);
    for (Index = 0; Index < DWM_SHARED_MAX_SURFACES; Index++)
    {
        if (g_Surfaces[Index].Window == hwnd)
        {
            Entry = &g_Surfaces[Index];
            break;
        }
    }

    if (!Entry || Entry->UpdateId != uiUpdateId)
    {
        LeaveCriticalSection(&g_SurfaceLock);
        return E_INVALIDARG;
    }

    Entry->Header->Sequence = (ULONG)uiUpdateId;
    if (prc)
    {
        Entry->Header->SourceRect.Left = prc->left;
        Entry->Header->SourceRect.Top = prc->top;
        Entry->Header->SourceRect.Right = prc->right;
        Entry->Header->SourceRect.Bottom = prc->bottom;
        Entry->Header->TargetRect = Entry->Header->SourceRect;
    }
    else
    {
        Entry->Header->SourceRect.Left = 0;
        Entry->Header->SourceRect.Top = 0;
        Entry->Header->SourceRect.Right = 0;
        Entry->Header->SourceRect.Bottom = 0;
        Entry->Header->TargetRect = Entry->Header->SourceRect;
    }

    {
        HRESULT Status = DwmSharedNotifyUpdate(Entry, uiUpdateId);
        LeaveCriticalSection(&g_SurfaceLock);
        return Status;
    }
}
