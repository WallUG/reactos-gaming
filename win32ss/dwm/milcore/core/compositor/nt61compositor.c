/*
 * NT6.1 vertical slice: USER32 topology adapter and dxgkrnl ABI shim.
 * The scene, snapshots, z-order and clipping live in win32ss/dwm/nt61.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <reactos/rddm/dxgcompositor.h>
#include "dwmcompositor.h"
#include "nt61engine_c.h"

#define DXGKRNL_DEVICE_PATH L"\\\\.\\DxgKrnl"
#define NT61_BACKGROUND 0x00203060
#define NT61_MAX_TOPOLOGY 16

typedef struct _NT61_COMPOSITOR
{
    HANDLE Device;
    HANDLE Section;
    PVOID Surface;
    HANDLE SceneSection;
    PVOID Scene;
    HANDLE FrameReady;
    HANDLE FrameComposed;
    HANDLE ScreenLost;
    HANDLE ScreenGained;
    HANDLE StopEvent;
    HANDLE Thread;
    MILCORE_COMPOSITOR_CONFIG Config;
    Nt61Engine* Engine;
    ULONG ComposedCount;
    ULONG SceneSequence;
    DWORD NextPeriodicTick;
    DWORD PendingRetryTick;
    DWORD PendingDeadlineTick;
    BOOL PendingFrame;
    volatile LONG TopologyDirty;
    volatile LONG StateTransition;
    volatile LONG Enabled;
    volatile LONG Running;
    volatile LONG FailNext;
} NT61_COMPOSITOR;

static NT61_COMPOSITOR g_Nt61;

static VOID
Nt61Trace(const char* Format, ...)
{
    CHAR Buffer[512];
    DWORD Written;
    HANDLE Console = GetStdHandle(STD_OUTPUT_HANDLE);
    va_list Args;

    va_start(Args, Format);
    _vsnprintf(Buffer, sizeof(Buffer) - 1, Format, Args);
    va_end(Args);
    Buffer[sizeof(Buffer) - 1] = 0;
    if (Console && Console != INVALID_HANDLE_VALUE)
        WriteFile(Console, Buffer, (DWORD)strlen(Buffer), &Written, NULL);
}

static VOID
Nt61Fail(const char* Step)
{
    Nt61Trace("nt61: no se pudo %s (error %lu)\n",
              Step, (unsigned long)GetLastError());
}

static BOOL
Nt61ValidateSurfaceLayout(
    PDXGKRNL_REDIRECTION_HEADER View,
    const DXGKRNL_REDIRECTION_HEADER* Descriptor,
    DWORD ProcessId,
    ULONG WindowHandle)
{
    MEMORY_BASIC_INFORMATION Memory;
    SIZE_T MappedBytes, RowBytes, LastBytes;
    SIZE_T PixelOffset;

    if (Descriptor->WindowProcessId != ProcessId ||
        Descriptor->WindowHandle != WindowHandle ||
        !Descriptor->Width || !Descriptor->Height || Descriptor->Pitch <= 0 ||
        Descriptor->Width > (SIZE_MAX / 4))
    {
        return FALSE;
    }
    if (VirtualQuery(View, &Memory, sizeof(Memory)) < sizeof(Memory) ||
        Memory.State != MEM_COMMIT || Memory.BaseAddress == NULL ||
        (const BYTE*)View < (const BYTE*)Memory.BaseAddress)
    {
        return FALSE;
    }

    PixelOffset = (SIZE_T)((const BYTE*)View - (const BYTE*)Memory.BaseAddress);
    if (PixelOffset >= Memory.RegionSize)
        return FALSE;
    MappedBytes = Memory.RegionSize - PixelOffset;
    RowBytes = (SIZE_T)Descriptor->Width * 4;
    if ((SIZE_T)Descriptor->Pitch < RowBytes ||
        (SIZE_T)(Descriptor->Height - 1) > (SIZE_MAX - RowBytes) / (SIZE_T)Descriptor->Pitch)
    {
        return FALSE;
    }
    LastBytes = (SIZE_T)(Descriptor->Height - 1) * (SIZE_T)Descriptor->Pitch + RowBytes;
    if (LastBytes > SIZE_MAX - DXGKRNL_REDIRECTION_PIXEL_OFFSET)
        return FALSE;
    return DXGKRNL_REDIRECTION_PIXEL_OFFSET + LastBytes <= MappedBytes;
}

static BOOL
Nt61OpenWindowSurface(
    DWORD ProcessId,
    ULONG WindowHandle,
    DWORD Access,
    HANDLE* Section,
    PDXGKRNL_REDIRECTION_HEADER* Header,
    PDXGKRNL_REDIRECTION_HEADER Snapshot)
{
    WCHAR Name[96];
    HANDLE Opened;
    PDXGKRNL_REDIRECTION_HEADER View;
    DXGKRNL_REDIRECTION_HEADER Descriptor;

    *Section = NULL;
    *Header = NULL;
    wsprintfW(Name, L"DxgKrnlWindowSurface_%08lx_%08x", ProcessId, WindowHandle);
    Opened = OpenFileMappingW(Access, FALSE, Name);
    if (!Opened)
        return FALSE;
    View = MapViewOfFile(Opened, Access == FILE_MAP_READ ?
                         FILE_MAP_READ : FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!View)
    {
        CloseHandle(Opened);
        return FALSE;
    }
    Descriptor = *View;
    if (Descriptor.Magic != DXGKRNL_REDIRECTION_MAGIC ||
        Descriptor.Size != sizeof(Descriptor) || Descriptor.BytesPerPixel != 4 ||
        !Nt61ValidateSurfaceLayout(View, &Descriptor, ProcessId, WindowHandle))
    {
        UnmapViewOfFile(View);
        CloseHandle(Opened);
        return FALSE;
    }
    *Section = Opened;
    *Header = View;
    if (Snapshot)
        *Snapshot = Descriptor;
    return TRUE;
}

static VOID
Nt61CloseWindowSurface(HANDLE Section, PDXGKRNL_REDIRECTION_HEADER Header)
{
    if (Header)
        UnmapViewOfFile(Header);
    if (Section)
        CloseHandle(Section);
}

static BOOL
Nt61RefreshTopology(VOID)
{
    Nt61TopologyEntry Entries[NT61_MAX_TOPOLOGY];
    ULONG Count = 0;
    HWND Window;

    ZeroMemory(Entries, sizeof(Entries));
    for (Window = GetTopWindow(NULL);
         Window && Count < NT61_MAX_TOPOLOGY;
         Window = GetWindow(Window, GW_HWNDNEXT))
    {
        DWORD ProcessId = 0;
        HANDLE Section;
        PDXGKRNL_REDIRECTION_HEADER Header;
        RECT Client;
        POINT TopLeft = { 0, 0 };
        POINT BottomRight;

        if (!IsWindowVisible(Window))
            continue;
        GetWindowThreadProcessId(Window, &ProcessId);
        if (!Nt61OpenWindowSurface(ProcessId,
                                   (ULONG)(ULONG_PTR)Window,
                                   FILE_MAP_READ,
                                   &Section,
                                   &Header,
                                   NULL))
        {
            continue;
        }

        if (GetClientRect(Window, &Client))
        {
            BottomRight.x = Client.right;
            BottomRight.y = Client.bottom;
            if (ClientToScreen(Window, &TopLeft) &&
                ClientToScreen(Window, &BottomRight))
            {
                Nt61TopologyEntry* Entry = &Entries[Count];

                Entry->id = (ULONG)(ULONG_PTR)Window;
                Entry->content_bounds.left = TopLeft.x;
                Entry->content_bounds.top = TopLeft.y;
                Entry->content_bounds.right = BottomRight.x;
                Entry->content_bounds.bottom = BottomRight.y;
                Entry->visible = 1;
                Entry->iconic = IsIconic(Window) ? 1 : 0;
                Count++;
            }
        }
        Nt61CloseWindowSurface(Section, Header);
    }

    return Nt61EngineUpdateTopology(g_Nt61.Engine, Entries, Count) ? TRUE : FALSE;
}

static BOOL
Nt61Compose(ULONG* Sequence)
{
    uint64_t NewSequence = 0;
    PDXGKRNL_REDIRECTION_HEADER SceneHeader =
        (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Scene;

    if (!Nt61EngineCompose(g_Nt61.Engine, NT61_BACKGROUND, &NewSequence))
        return FALSE;

    g_Nt61.ComposedCount++;
    SceneHeader->Sequence = (ULONG)NewSequence;
    SceneHeader->ComposedSequence = (ULONG)NewSequence;
    SceneHeader->ComposedCount = g_Nt61.ComposedCount;
    if (Sequence)
        *Sequence = (ULONG)NewSequence;
    return TRUE;
}

static VOID
Nt61PresentPeriodic(VOID)
{
    DXGKRNL_COMPOSITOR_PRESENT Present;
    DWORD Returned = 0;
    ULONG Sequence;

    /* USER32 solo en esta cadencia, nunca dentro del handover. */
    if (!Nt61RefreshTopology() || !Nt61Compose(&Sequence))
        return;

    Present.Size = sizeof(Present);
    Present.Width = g_Nt61.Config.Width;
    Present.Height = g_Nt61.Config.Height;
    Present.Sequence = Sequence;
    if (!DeviceIoControl(g_Nt61.Device,
                         IOCTL_DXGKRNL_COMPOSITOR_PRESENT,
                         &Present, sizeof(Present),
                         NULL, 0, &Returned, NULL))
    {
        static LONG ErrorCount;

        if (InterlockedIncrement(&ErrorCount) <= 8)
        {
            Nt61Trace("nt61: COMPOSITOR_PRESENT fallo (error %lu)\n",
                      (unsigned long)GetLastError());
        }
    }
}

static BOOL
Nt61ComposeSingleSection(
    const DXGKRNL_REDIRECTION_HEADER* Descriptor)
{
    PDXGKRNL_REDIRECTION_HEADER Control =
        (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Surface;
    PDXGKRNL_REDIRECTION_HEADER SceneHeader =
        (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Scene;
    const BYTE* Source = (const BYTE*)Control + DXGKRNL_REDIRECTION_PIXEL_OFFSET;
    BYTE* Destination = (BYTE*)g_Nt61.Scene + DXGKRNL_REDIRECTION_PIXEL_OFFSET;
    ULONG Row;

    if (Descriptor->Width != g_Nt61.Config.Width ||
        Descriptor->Height != g_Nt61.Config.Height ||
        Descriptor->Pitch != Descriptor->Width * 4 ||
        !Nt61ValidateSurfaceLayout(Control, Descriptor, 0, 0))
    {
        return FALSE;
    }
    for (Row = 0; Row < Descriptor->Height; ++Row)
    {
        memcpy(Destination + (SIZE_T)Row * Descriptor->Pitch,
               Source + (SIZE_T)Row * Descriptor->Pitch,
               (SIZE_T)Descriptor->Width * 4);
    }
    g_Nt61.ComposedCount++;
    SceneHeader->Sequence = Descriptor->Sequence;
    SceneHeader->ComposedSequence = Descriptor->Sequence;
    SceneHeader->ComposedCount = g_Nt61.ComposedCount;
    return TRUE;
}

static VOID
Nt61CancelPending(VOID)
{
    PDXGKRNL_REDIRECTION_HEADER Control =
        (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Surface;

    if (!g_Nt61.PendingFrame)
        return;
    Control->ComposedSequence = 0;
    g_Nt61.PendingFrame = FALSE;
    SetEvent(g_Nt61.FrameComposed);
}

static VOID
Nt61ComposeFrame(VOID)
{
    PDXGKRNL_REDIRECTION_HEADER Control =
        (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Surface;
    PDXGKRNL_REDIRECTION_HEADER Header = Control;
    PDXGKRNL_REDIRECTION_HEADER SceneHeader =
        (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Scene;
    DXGKRNL_REDIRECTION_HEADER Descriptor = *Control;
    HANDLE Section = NULL;
    ULONG Sequence = Descriptor.Sequence;
    BOOL Composed = FALSE;
    BOOL ContinuingPending = g_Nt61.PendingFrame;
    static LONG TraceCount;

    g_Nt61.PendingFrame = FALSE;
    if (InterlockedIncrement(&TraceCount) <= 8)
        Nt61Trace("nt61: frame recibido (vista %p)\n", g_Nt61.Surface);

    Control->ComposedSequence = 0;
    if (Descriptor.WindowProcessId && Descriptor.WindowHandle)
    {
        if (Nt61OpenWindowSurface(Descriptor.WindowProcessId,
                                  Descriptor.WindowHandle,
                                  FILE_MAP_ALL_ACCESS,
                                  &Section,
                                  &Header,
                                  &Descriptor))
        {
            if (Descriptor.Sequence)
                Sequence = Descriptor.Sequence;
        }
        else
        {
            Header = NULL;
        }
    }

    Control->Sequence = Sequence;
    if (Header && InterlockedExchange(&g_Nt61.FailNext, 0))
    {
        Nt61Trace("nt61: frame rechazado por fallo inducido\n");
    }
    else if (Header == Control)
    {
        /* ABI legacy de una sola seccion: no existe un HWND que registrar. */
        if (Nt61ComposeSingleSection(&Descriptor))
        {
            Control->ComposedSequence = Sequence;
            Control->ComposedCount = g_Nt61.ComposedCount;
            Composed = TRUE;
        }
    }
    else if (Header && !Nt61EngineHasWindow(g_Nt61.Engine, Descriptor.WindowHandle))
    {
        DWORD Now = GetTickCount();

        /* No NACK y ninguna llamada USER32 aqui. El worker refrescara la
         * topologia fuera del handover y reintentara este mismo descriptor. */
        if (!ContinuingPending)
            g_Nt61.PendingDeadlineTick = Now + 4000;
        g_Nt61.PendingFrame = TRUE;
        g_Nt61.PendingRetryTick = Now + 30;
        Nt61CloseWindowSurface(Section, Header);
        if ((LONG)(Now - g_Nt61.PendingDeadlineTick) >= 0)
            Nt61CancelPending();
        return;
    }
    else if (Header)
    {
        Nt61SurfaceView Source;

        Source.pixels = (const uint8_t*)Header + DXGKRNL_REDIRECTION_PIXEL_OFFSET;
        Source.width = Descriptor.Width;
        Source.height = Descriptor.Height;
        Source.pitch = Descriptor.Pitch;
        if (Nt61EnginePublish(g_Nt61.Engine, Descriptor.WindowHandle,
                              &Source, Sequence))
        {
            ULONG SceneSequence;

            if (Nt61Compose(&SceneSequence))
            {
                SceneHeader->Sequence = Sequence;
                SceneHeader->ComposedSequence = Sequence;
                Control->ComposedSequence = Sequence;
                Header->ComposedSequence = Sequence;
                Control->ComposedCount = g_Nt61.ComposedCount;
                Header->ComposedCount = g_Nt61.ComposedCount;
                Composed = TRUE;
            }
        }
    }

    if (!Composed && Header)
        Header->ComposedSequence = 0;
    Nt61CloseWindowSurface(Section, Header != Control ? Header : NULL);
    SetEvent(g_Nt61.FrameComposed);
}

static BOOL
Nt61DeadlineReached(DWORD Now, DWORD Deadline)
{
    return (LONG)(Now - Deadline) >= 0;
}

static VOID
Nt61ServiceWorker(VOID)
{
    DWORD Now;

    if (!InterlockedCompareExchange(&g_Nt61.Enabled, 0, 0))
    {
        Nt61CancelPending();
        return;
    }

    Now = GetTickCount();
    if (g_Nt61.PendingFrame && Nt61DeadlineReached(Now, g_Nt61.PendingRetryTick))
    {
        g_Nt61.PendingRetryTick = Now + 30;
        Nt61RefreshTopology();
        Nt61ComposeFrame();
        Now = GetTickCount();
    }

    /* El pending se mantiene incluso durante ON/OFF. Solo el refresco y la
     * presentacion periodica se pausan durante una transicion. */
    if (InterlockedCompareExchange(&g_Nt61.StateTransition, 0, 0))
        return;

    /* El deadline se comprueba despues de cualquier evento, no solo en
     * WAIT_TIMEOUT: trafico continuo no puede dejar la topologia obsoleta. */
    if (g_Nt61.TopologyDirty ||
        Nt61DeadlineReached(Now, g_Nt61.NextPeriodicTick))
    {
        g_Nt61.TopologyDirty = 0;
        Nt61PresentPeriodic();
        g_Nt61.NextPeriodicTick = GetTickCount() + 30;
    }
}

static DWORD WINAPI
Nt61Thread(LPVOID Parameter)
{
    HANDLE Handles[4];

    UNREFERENCED_PARAMETER(Parameter);
    Handles[0] = g_Nt61.StopEvent;
    Handles[1] = g_Nt61.FrameReady;
    Handles[2] = g_Nt61.ScreenLost;
    Handles[3] = g_Nt61.ScreenGained;

    for (;;)
    {
        DWORD Wait;

        Nt61ServiceWorker();
        Wait = WaitForMultipleObjects(4, Handles, FALSE, 30);
        if (Wait == WAIT_TIMEOUT)
            continue;
        if (Wait == WAIT_OBJECT_0)
        {
            Nt61CancelPending();
            break;
        }
        if (Wait == WAIT_OBJECT_0 + 1)
        {
            Nt61ComposeFrame();
            continue;
        }
        if (Wait == WAIT_OBJECT_0 + 2)
        {
            PDXGKRNL_REDIRECTION_HEADER Control =
                (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Surface;
            Control->ScreenLostCount++;
            ResetEvent(g_Nt61.ScreenLost);
            continue;
        }
        if (Wait == WAIT_OBJECT_0 + 3)
        {
            PDXGKRNL_REDIRECTION_HEADER Control =
                (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Surface;
            Control->ScreenGainedCount++;
            ResetEvent(g_Nt61.ScreenGained);
            continue;
        }
        break;
    }
    return 0;
}

static BOOL
Nt61Register(VOID)
{
    DXGKRNL_COMPOSITOR_REGISTRATION Registration;
    DWORD Returned = 0;

    g_Nt61.Device = CreateFileW(DXGKRNL_DEVICE_PATH,
                                GENERIC_READ | GENERIC_WRITE,
                                0, NULL, OPEN_EXISTING, 0, NULL);
    if (g_Nt61.Device == INVALID_HANDLE_VALUE)
    {
        g_Nt61.Device = NULL;
        Nt61Fail("abrir DxgKrnl");
        return FALSE;
    }

    ZeroMemory(&Registration, sizeof(Registration));
    Registration.Size = sizeof(Registration);
    Registration.FrameReadyEvent = g_Nt61.FrameReady;
    Registration.FrameComposedEvent = g_Nt61.FrameComposed;
    Registration.ScreenLostEvent = g_Nt61.ScreenLost;
    Registration.ScreenGainedEvent = g_Nt61.ScreenGained;
    if (!DeviceIoControl(g_Nt61.Device,
                         IOCTL_DXGKRNL_COMPOSITOR_REGISTER,
                         &Registration, sizeof(Registration),
                         NULL, 0, &Returned, NULL))
    {
        Nt61Fail("registrar el compositor NT6.1");
        return FALSE;
    }
    return TRUE;
}

BOOL WINAPI
MilCoreCompositor_SetEnabled(BOOL Enabled)
{
    DXGKRNL_COMPOSITOR_SET_STATE SetState;
    DWORD Returned = 0;
    LONG PreviousEnabled;

    if (!g_Nt61.Device)
        return FALSE;
    PreviousEnabled = InterlockedCompareExchange(&g_Nt61.Enabled, 0, 0);
    InterlockedExchange(&g_Nt61.StateTransition, 1);
    InterlockedExchange(&g_Nt61.Enabled, Enabled ? 1 : 0);

    SetState.Size = sizeof(SetState);
    SetState.Enabled = Enabled ? 1 : 0;
    if (!DeviceIoControl(g_Nt61.Device,
                         IOCTL_DXGKRNL_COMPOSITOR_SET_STATE,
                         &SetState, sizeof(SetState),
                         NULL, 0, &Returned, NULL))
    {
        Nt61Fail("cambiar el estado experimental");
        InterlockedExchange(&g_Nt61.Enabled, PreviousEnabled);
        InterlockedExchange(&g_Nt61.StateTransition, 0);
        return FALSE;
    }
    if (Enabled)
    {
        g_Nt61.NextPeriodicTick = 0;
        InterlockedExchange(&g_Nt61.TopologyDirty, 1);
    }
    InterlockedExchange(&g_Nt61.StateTransition, 0);
    Nt61Trace("nt61: %s\n", Enabled ? "ON" : "OFF");
    return TRUE;
}

VOID WINAPI
MilCoreCompositor_FailNext(VOID)
{
    InterlockedExchange(&g_Nt61.FailNext, 1);
    Nt61Trace("nt61: fallo inducido en el proximo frame\n");
}

BOOL WINAPI
MilCoreCompositor_Start(const MILCORE_COMPOSITOR_CONFIG* Config)
{
    SIZE_T SurfaceSize;
    PDXGKRNL_REDIRECTION_HEADER Control;
    PDXGKRNL_REDIRECTION_HEADER SceneHeader;

    if (!Config || !Config->SectionName || !Config->Width || !Config->Height ||
        Config->BytesPerPixel != 4 || g_Nt61.Running)
    {
        return FALSE;
    }
    ZeroMemory(&g_Nt61, sizeof(g_Nt61));
    g_Nt61.Config = *Config;
    SurfaceSize = DXGKRNL_REDIRECTION_PIXEL_OFFSET +
                  (SIZE_T)Config->Width * Config->Height * 4;

    g_Nt61.Section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL,
                                        PAGE_READWRITE, 0, (DWORD)SurfaceSize,
                                        Config->SectionName);
    g_Nt61.SceneSection = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL,
                                             PAGE_READWRITE, 0, (DWORD)SurfaceSize,
                                             L"DxgKrnlSceneSurface");
    if (!g_Nt61.Section || !g_Nt61.SceneSection)
    {
        Nt61Fail("crear las secciones NT6.1");
        MilCoreCompositor_Stop();
        return FALSE;
    }
    g_Nt61.Surface = MapViewOfFile(g_Nt61.Section, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    g_Nt61.Scene = MapViewOfFile(g_Nt61.SceneSection, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!g_Nt61.Surface || !g_Nt61.Scene)
    {
        Nt61Fail("mapear las secciones NT6.1");
        MilCoreCompositor_Stop();
        return FALSE;
    }

    Control = (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Surface;
    Control->Magic = DXGKRNL_REDIRECTION_MAGIC;
    Control->Size = sizeof(*Control);
    Control->Width = Config->Width;
    Control->Height = Config->Height;
    Control->BytesPerPixel = 4;
    Control->Pitch = Config->Width * 4;
    Control->TargetRect.Right = Config->Width;
    Control->TargetRect.Bottom = Config->Height;
    Control->SourceRect = Control->TargetRect;

    SceneHeader = (PDXGKRNL_REDIRECTION_HEADER)g_Nt61.Scene;
    *SceneHeader = *Control;
    g_Nt61.Engine = Nt61EngineCreate(Config->Width, Config->Height,
        (uint8_t*)g_Nt61.Scene + DXGKRNL_REDIRECTION_PIXEL_OFFSET,
        Config->Width * 4);
    if (!g_Nt61.Engine)
    {
        Nt61Fail("crear el motor NT6.1");
        MilCoreCompositor_Stop();
        return FALSE;
    }

    g_Nt61.FrameReady = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_Nt61.FrameComposed = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_Nt61.ScreenLost = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_Nt61.ScreenGained = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_Nt61.StopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_Nt61.FrameReady || !g_Nt61.FrameComposed ||
        !g_Nt61.ScreenLost || !g_Nt61.ScreenGained || !g_Nt61.StopEvent)
    {
        Nt61Fail("crear los eventos NT6.1");
        MilCoreCompositor_Stop();
        return FALSE;
    }
    if (!Nt61Register())
    {
        MilCoreCompositor_Stop();
        return FALSE;
    }
    g_Nt61.Thread = CreateThread(NULL, 0, Nt61Thread, NULL, 0, NULL);
    if (!g_Nt61.Thread)
    {
        Nt61Fail("crear el hilo NT6.1");
        MilCoreCompositor_Stop();
        return FALSE;
    }
    g_Nt61.Running = TRUE;
    Nt61Trace("nt61: motor listo, %lux%lux32, fondo opaco\n",
              (unsigned long)Config->Width, (unsigned long)Config->Height);
    return TRUE;
}

VOID WINAPI
MilCoreCompositor_Stop(VOID)
{
    InterlockedExchange(&g_Nt61.Enabled, 0);
    if (g_Nt61.StopEvent)
        SetEvent(g_Nt61.StopEvent);
    if (g_Nt61.Thread)
    {
        DWORD Wait = WaitForSingleObject(g_Nt61.Thread, 5000);

        if (Wait != WAIT_OBJECT_0)
        {
            /* Conservar todo para un reintento: el worker todavia puede
             * estar usando el motor, las vistas y los handles. */
            return;
        }
        CloseHandle(g_Nt61.Thread);
        g_Nt61.Thread = NULL;
    }
    if (g_Nt61.Device)
    {
        DWORD Returned = 0;

        DeviceIoControl(g_Nt61.Device, IOCTL_DXGKRNL_COMPOSITOR_UNREGISTER,
                        NULL, 0, NULL, 0, &Returned, NULL);
        CloseHandle(g_Nt61.Device);
        g_Nt61.Device = NULL;
    }
    if (g_Nt61.Engine)
    {
        Nt61EngineDestroy(g_Nt61.Engine);
        g_Nt61.Engine = NULL;
    }
    if (g_Nt61.Surface)
        UnmapViewOfFile(g_Nt61.Surface);
    if (g_Nt61.Scene)
        UnmapViewOfFile(g_Nt61.Scene);
    if (g_Nt61.Section)
        CloseHandle(g_Nt61.Section);
    if (g_Nt61.SceneSection)
        CloseHandle(g_Nt61.SceneSection);
    if (g_Nt61.FrameReady)
        CloseHandle(g_Nt61.FrameReady);
    if (g_Nt61.FrameComposed)
        CloseHandle(g_Nt61.FrameComposed);
    if (g_Nt61.ScreenLost)
        CloseHandle(g_Nt61.ScreenLost);
    if (g_Nt61.ScreenGained)
        CloseHandle(g_Nt61.ScreenGained);
    if (g_Nt61.StopEvent)
        CloseHandle(g_Nt61.StopEvent);

    ZeroMemory(&g_Nt61, sizeof(g_Nt61));
}
