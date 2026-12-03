/*
 * PROJECT:     ReactOS DWM/Milcore
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     El compositor de milcore: la superficie de redireccion y el
 *              handover con dxgkrnl (R4b)
 * COPYRIGHT:   Copyright 2026 ReactOS contributors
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

/*
 * El device de control de dxgkrnl: es donde el compositor se registra y
 * donde se da de baja. El kernel es el intermediario del handover.
 */
#define DXGKRNL_DEVICE_PATH L"\\\\.\\DxgKrnl"

/*
 * MilCoreCompositorTrace: un mensaje al que hay que ver aunque el proceso
 * muera despues (que es lo que pasa cuando el compositor se estrella), asi
 * que va directo a la consola con WriteFile y no por el buffer de la
 * libreria de C (que se perderia).
 */
static
VOID
MilCoreCompositorTrace(
    const char *Format,
    ...)
{
    char Buffer[512];
    va_list Arguments;
    HANDLE Console;
    DWORD Written;
    int Length;

    va_start(Arguments, Format);
    Length = vsprintf(Buffer, Format, Arguments);
    va_end(Arguments);

    if (Length < 0)
        return;

    Console = GetStdHandle(STD_OUTPUT_HANDLE);
    if (Console && Console != INVALID_HANDLE_VALUE)
    {
        WriteFile(Console, Buffer, (DWORD)strlen(Buffer), &Written, NULL);
    }
}

/*
 * MilCoreCompositorFail: el compositor no ha podido arrancar. Se dice por
 * donde ha fallado, que es lo que hace falta para diagnosticarlo (la consola
 * es lo que ve el que lanza el compositor).
 */
static
void
MilCoreCompositorFail(
    const char *Step)
{
    MilCoreCompositorTrace("MilCore: el compositor no pudo %s (error %lu)\n",
                           Step, (unsigned long)GetLastError());
}

/* El estado del compositor. */
typedef struct _MILCORE_COMPOSITOR
{
    HANDLE Device;
    HANDLE Section;
    HANDLE FrameReady;
    HANDLE FrameComposed;
    /* La pantalla (R5): el compositor es su dueno y el kernel le avisa de
     * cuando la pierde (un cliente la toma) y de cuando la recupera (el
     * cliente la suelta). */
    HANDLE ScreenLost;
    HANDLE ScreenGained;
    HANDLE StopEvent;
    HANDLE Thread;
    PVOID Surface;
    HANDLE SceneSection;
    PVOID Scene;
    MILCORE_COMPOSITOR_CONFIG Config;
    volatile LONG Enabled;
    volatile LONG SceneSequence;
    HWND WindowHandles[64];
    RECT WindowRects[64];
    ULONG WindowCount;
    volatile LONG Running;
    volatile LONG FailNext;
} MILCORE_COMPOSITOR, *PMILCORE_COMPOSITOR;

static MILCORE_COMPOSITOR g_Compositor;

/*
 * El fondo GDI se obtiene del DC real del escritorio. No es una imagen de
 * prueba: incluye las ventanas GDI existentes y sus cambios.
 */
static
BOOL
MilCoreCompositorCopyDesktop(
    _In_ PDXGKRNL_REDIRECTION_HEADER Control)
{
    HDC ScreenDC, MemoryDC;
    HBITMAP Bitmap, Previous;
    BYTE *Pixels = (BYTE *)g_Compositor.Scene + DXGKRNL_REDIRECTION_PIXEL_OFFSET;
    LONG Width = (LONG)Control->Width;
    LONG Height = (LONG)Control->Height;
    SIZE_T Bytes = (SIZE_T)Width * Height * 4;

    ScreenDC = GetDC(NULL);
    if (!ScreenDC)
        return FALSE;
    MemoryDC = CreateCompatibleDC(ScreenDC);
    Bitmap = CreateCompatibleBitmap(ScreenDC, Width, Height);
    if (!MemoryDC || !Bitmap)
    {
        if (Bitmap) DeleteObject(Bitmap);
        if (MemoryDC) DeleteDC(MemoryDC);
        ReleaseDC(NULL, ScreenDC);
        return FALSE;
    }

    Previous = SelectObject(MemoryDC, Bitmap);
    if (!BitBlt(MemoryDC, 0, 0, Width, Height, ScreenDC, 0, 0, SRCCOPY) ||
        !GetBitmapBits(Bitmap, (LONG)Bytes, Pixels))
    {
        SelectObject(MemoryDC, Previous);
        DeleteObject(Bitmap);
        DeleteDC(MemoryDC);
        ReleaseDC(NULL, ScreenDC);
        return FALSE;
    }

    SelectObject(MemoryDC, Previous);
    DeleteObject(Bitmap);
    DeleteDC(MemoryDC);
    ReleaseDC(NULL, ScreenDC);
    return TRUE;
}

static
VOID
MilCoreCompositorDrawRect(
    _In_ PDXGKRNL_REDIRECTION_HEADER Control,
    _In_ PDXGKRNL_REDIRECTION_HEADER Source,
    _In_ PDXGKRNL_REDIRECTION_HEADER SourceCopy,
    _In_ const RECT *Destination,
    _In_ const RECT *Origin)
{
    LONG CopyWidth = Destination->right - Destination->left;
    LONG CopyHeight = Destination->bottom - Destination->top;
    LONG SourceLeft = Destination->left - Origin->left;
    LONG SourceTop = Destination->top - Origin->top;
    LONG Y;
    BYTE *SourcePixels = (BYTE *)Source + DXGKRNL_REDIRECTION_PIXEL_OFFSET;
    BYTE *TargetPixels = (BYTE *)g_Compositor.Scene + DXGKRNL_REDIRECTION_PIXEL_OFFSET;

    if (CopyWidth <= 0 || CopyHeight <= 0)
        return;
    for (Y = 0; Y < CopyHeight; Y++)
    {
        SIZE_T SourceOffset = (SIZE_T)(SourceTop + Y) * SourceCopy->Pitch +
                              (SIZE_T)SourceLeft * SourceCopy->BytesPerPixel;
        SIZE_T TargetOffset = (SIZE_T)(Destination->top + Y) * Control->Pitch +
                              (SIZE_T)Destination->left * Control->BytesPerPixel;

        if (SourceOffset + (SIZE_T)CopyWidth * SourceCopy->BytesPerPixel >
            (SIZE_T)SourceCopy->Width * SourceCopy->Height * SourceCopy->BytesPerPixel)
        {
            continue;
        }
        if (TargetOffset + (SIZE_T)CopyWidth * Control->BytesPerPixel >
            (SIZE_T)Control->Width * Control->Height * Control->BytesPerPixel)
        {
            continue;
        }
        RtlCopyMemory(TargetPixels + TargetOffset,
                      SourcePixels + SourceOffset,
                      (SIZE_T)CopyWidth * SourceCopy->BytesPerPixel);
    }
}

static
VOID
MilCoreCompositorDrawWindow(
    _In_ PDXGKRNL_REDIRECTION_HEADER Control,
    _In_ HWND Window,
    _In_ PDXGKRNL_REDIRECTION_HEADER Source)
{
    DXGKRNL_REDIRECTION_HEADER SourceCopy;
    RECT Client, Origin;
    HRGN Visible, Occluder;
    PRGNDATA Data;
    DWORD Size;
    ULONG Index;
    HWND Other;

    /* Copiar el descriptor una vez y validar el layout antes de calcular
     * punteros. SourceRect es solo una pista de actualizacion parcial: la
     * escena persistente siempre copia el cliente completo. */
    SourceCopy = *Source;
    if (!SourceCopy.Width || !SourceCopy.Height ||
        SourceCopy.BytesPerPixel != 4 ||
        SourceCopy.Pitch < SourceCopy.Width * SourceCopy.BytesPerPixel)
    {
        return;
    }

    if (!GetClientRect(Window, &Client))
        return;
    {
        POINT TopLeft = { 0, 0 };
        POINT BottomRight = { Client.right, Client.bottom };

        if (!ClientToScreen(Window, &TopLeft) ||
            !ClientToScreen(Window, &BottomRight))
        {
            return;
        }
        Origin.left = TopLeft.x;
        Origin.top = TopLeft.y;
        Origin.right = BottomRight.x;
        Origin.bottom = BottomRight.y;
    }

    Client = Origin;
    Client.left = max(Client.left, 0);
    Client.top = max(Client.top, 0);
    Client.right = min(Client.right, (LONG)Control->Width);
    Client.bottom = min(Client.bottom, (LONG)Control->Height);
    if (Client.left >= Client.right || Client.top >= Client.bottom)
        return;

    Visible = CreateRectRgn(Client.left, Client.top, Client.right, Client.bottom);
    if (!Visible)
        return;

    for (Other = GetTopWindow(NULL);
         Other && Other != Window;
         Other = GetWindow(Other, GW_HWNDNEXT))
    {
        RECT Rect;

        if (!IsWindowVisible(Other) || IsIconic(Other))
            continue;
        if (!GetWindowRect(Other, &Rect))
            continue;
        Occluder = CreateRectRgn(Rect.left, Rect.top, Rect.right, Rect.bottom);
        if (Occluder)
        {
            CombineRgn(Visible, Visible, Occluder, RGN_DIFF);
            DeleteObject(Occluder);
        }
    }

    Size = GetRegionData(Visible, 0, NULL);
    if (Size)
    {
        Data = HeapAlloc(GetProcessHeap(), 0, Size);
        if (!Data)
        {
            DeleteObject(Visible);
            return;
        }
        if (GetRegionData(Visible, Size, Data))
        {
            for (Index = 0; Index < Data->rdh.nCount; Index++)
                MilCoreCompositorDrawRect(Control, Source, &SourceCopy,
                                          ((PRECT)&Data->rdh.rcBound) + Index,
                                          &Origin);
        }
        HeapFree(GetProcessHeap(), 0, Data);
    }
    DeleteObject(Visible);
}

static
VOID
MilCoreCompositorComposeOpenGL(
    _In_ PDXGKRNL_REDIRECTION_HEADER Control)
{
    HWND Window;
    ULONG NewCount = 0, Index;

    for (Window = GetTopWindow(NULL);
         Window;
         Window = GetWindow(Window, GW_HWNDNEXT))
    {
        DWORD ProcessId = 0;
        WCHAR SectionName[96];
        HANDLE Section;
        PDXGKRNL_REDIRECTION_HEADER Source;

        if (!IsWindowVisible(Window) || IsIconic(Window))
            continue;
        /* El valor de retorno es el thread ID. El nombre de la seccion usa
         * el process ID recibido en el parametro de salida. */
        GetWindowThreadProcessId(Window, &ProcessId);
        wsprintfW(SectionName, L"DxgKrnlWindowSurface_%08lx_%08x",
                  ProcessId, (ULONG)(ULONG_PTR)Window);
        Section = OpenFileMappingW(FILE_MAP_READ, FALSE, SectionName);
        if (!Section)
            continue;
        Source = MapViewOfFile(Section, FILE_MAP_READ, 0, 0, 0);
        if (Source)
        {
            if (Source->Magic == DXGKRNL_REDIRECTION_MAGIC &&
                Source->Size == sizeof(*Source) &&
                Source->BytesPerPixel == 4)
            {
                static LONG TraceCount;

                if (InterlockedIncrement(&TraceCount) <= 4)
                {
                    MilCoreCompositorTrace("compositor: superficie %ls encontrada (%lux%lu, pitch %lu)\n",
                                           SectionName, Source->Width,
                                           Source->Height, Source->Pitch);
                }
                MilCoreCompositorDrawWindow(Control, Window, Source);
                if (NewCount < RTL_NUMBER_OF(g_Compositor.WindowHandles))
                {
                    g_Compositor.WindowHandles[NewCount] = Window;
                    GetWindowRect(Window, &g_Compositor.WindowRects[NewCount]);
                    NewCount++;
                }
            }
            UnmapViewOfFile(Source);
        }
        CloseHandle(Section);
    }

    /* Cerrar una ventana debe invalidar su zona anterior: de lo contrario la
     * ultima imagen 3D quedaria congelada en el fondo GDI. */
    for (Index = 0; Index < g_Compositor.WindowCount; Index++)
    {
        if (!IsWindow(g_Compositor.WindowHandles[Index]))
        {
            InvalidateRect(GetDesktopWindow(), &g_Compositor.WindowRects[Index], TRUE);
        }
    }
    g_Compositor.WindowCount = NewCount;
}

/*
 * MilCoreCompositorCompose: crea una escena persistente, no una copia
 * aislada de una ventana. El fondo GDI se repinta y las ventanas OpenGL se
 * superponen en z-order con recorte de las zonas ocultas.
 */
static
BOOL
MilCoreCompositorCompose(
    _In_ PDXGKRNL_REDIRECTION_HEADER Control)
{
    if (Control->Magic != DXGKRNL_REDIRECTION_MAGIC ||
        Control->Size != sizeof(DXGKRNL_REDIRECTION_HEADER) ||
        Control->Width != g_Compositor.Config.Width ||
        Control->Height != g_Compositor.Config.Height ||
        Control->BytesPerPixel != g_Compositor.Config.BytesPerPixel)
    {
        return FALSE;
    }

    if (!MilCoreCompositorCopyDesktop(Control))
        return FALSE;

    MilCoreCompositorComposeOpenGL(Control);
    Control->ComposedSequence = Control->Sequence;
    Control->ComposedCount++;
    return TRUE;
}

/*
 * Un FrameReady es el unico que puede cambiar la cabecera global o producir
 * un acknowledgement. La escena periodica usa un canal completamente aparte.
 */
static
VOID
MilCoreCompositorComposeFrame(
    VOID)
{
    PDXGKRNL_REDIRECTION_HEADER Control =
        (PDXGKRNL_REDIRECTION_HEADER)g_Compositor.Surface;
    PDXGKRNL_REDIRECTION_HEADER SceneControl =
        (PDXGKRNL_REDIRECTION_HEADER)g_Compositor.Scene;
    PDXGKRNL_REDIRECTION_HEADER Header = Control;
    HANDLE WindowSection = NULL;
    static LONG TraceCount;

    if (InterlockedIncrement(&TraceCount) <= 8)
    {
        MilCoreCompositorTrace("compositor: frame recibido (vista %p)\n",
                               (void *)g_Compositor.Surface);
    }

    if (Control && Control->WindowProcessId && Control->WindowHandle)
    {
        WCHAR SectionName[96];

        wsprintfW(SectionName, L"DxgKrnlWindowSurface_%08lx_%08x",
                  Control->WindowProcessId, Control->WindowHandle);
        Header = NULL;
        WindowSection = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SectionName);
        if (WindowSection)
        {
            Header = MapViewOfFile(WindowSection, FILE_MAP_ALL_ACCESS, 0, 0, 0);
            if (!Header)
            {
                CloseHandle(WindowSection);
                WindowSection = NULL;
            }
        }
        if (!Header)
            MilCoreCompositorTrace("compositor: no se pudo abrir %ls\n", SectionName);
    }

    if (Header && Header != Control && Header->Sequence)
        Control->Sequence = Header->Sequence;
    if (SceneControl)
        SceneControl->Sequence = Control->Sequence;

    if (Header && InterlockedExchange(&g_Compositor.FailNext, 0))
    {
        MilCoreCompositorTrace("compositor: frame rechazado por fallo inducido\n");
    }
    else if (SceneControl && MilCoreCompositorCompose(SceneControl))
    {
        Control->ComposedSequence = SceneControl->ComposedSequence;
        Control->ComposedCount = SceneControl->ComposedCount;
        if (Header && Header != Control)
        {
            Header->ComposedSequence = SceneControl->ComposedSequence;
            Header->ComposedCount = SceneControl->ComposedCount;
        }
    }
    else
    {
        MilCoreCompositorTrace("compositor: el frame no era valido\n");
    }

    if (WindowSection)
    {
        if (Header)
            UnmapViewOfFile(Header);
        CloseHandle(WindowSection);
    }
    SetEvent(g_Compositor.FrameComposed);
}

static
VOID
MilCoreCompositorComposePeriodic(
    VOID)
{
    PDXGKRNL_REDIRECTION_HEADER SceneControl =
        (PDXGKRNL_REDIRECTION_HEADER)g_Compositor.Scene;
    DXGKRNL_COMPOSITOR_PRESENT Present;
    DWORD Returned = 0;

    if (!SceneControl)
        return;

    /* No leer ni escribir DxgKrnlCompositorSurface: el kernel puede estar
     * esperando un ack o drenando una secuencia que ya expiro. */
    SceneControl->Sequence =
        (ULONG)InterlockedIncrement(&g_Compositor.SceneSequence);
    if (!MilCoreCompositorCompose(SceneControl))
        return;

    Present.Size = sizeof(Present);
    Present.Width = g_Compositor.Config.Width;
    Present.Height = g_Compositor.Config.Height;
    Present.Sequence = SceneControl->Sequence;
    if (!DeviceIoControl(g_Compositor.Device,
                         IOCTL_DXGKRNL_COMPOSITOR_PRESENT,
                         &Present,
                         sizeof(Present),
                         NULL,
                         0,
                         &Returned,
                         NULL))
    {
        static LONG ErrorCount;

        if (InterlockedIncrement(&ErrorCount) <= 8)
        {
            MilCoreCompositorTrace("compositor: no se pudo presentar la escena (error %lu)\n",
                                   (unsigned long)GetLastError());
        }
    }
}

/*
 * MilCoreCompositorScreenEvent: el kernel ha avisado de un cambio en la
 * pantalla (R5).
 *
 * El compositor cuenta el cambio en la cabecera de la redireccion, que es la
 * seccion compartida con el cliente: es la unica forma que el cliente tiene
 * de saber que el handover de la pantalla ha pasado (el compositor es otro
 * proceso).
 *
 * El aviso es **informativo** (D60): el compositor sigue componiendo los
 * frames del cliente, porque en este arbol es quien compone la superficie de
 * redireccion (D57).
 */
static
VOID
MilCoreCompositorScreenEvent(
    _In_ BOOLEAN Lost)
{
    PDXGKRNL_REDIRECTION_HEADER Header =
        (PDXGKRNL_REDIRECTION_HEADER)g_Compositor.Surface;
    ULONG Count = 0;

    if (Header)
    {
        if (Lost)
            Header->ScreenLostCount++;
        else
            Header->ScreenGainedCount++;

        Count = Lost ? Header->ScreenLostCount : Header->ScreenGainedCount;
    }

    MilCoreCompositorTrace("compositor: %s la pantalla (contador %lu)\n",
                           Lost ? "ha perdido" : "ha recuperado",
                           (unsigned long)Count);
}

/*
 * MilCoreCompositorThread: el hilo del compositor. Espera a que el kernel
 * senale que hay frame y compone, y atiende los avisos de la pantalla.
 */
static
DWORD WINAPI
MilCoreCompositorThread(
    _In_opt_ LPVOID Parameter)
{
    HANDLE Handles[4];

    UNREFERENCED_PARAMETER(Parameter);

    Handles[0] = g_Compositor.StopEvent;
    Handles[1] = g_Compositor.FrameReady;
    Handles[2] = g_Compositor.ScreenLost;
    Handles[3] = g_Compositor.ScreenGained;

    for (;;)
    {
        DWORD Wait = WaitForMultipleObjects(4, Handles, FALSE, 30);

        if (Wait == WAIT_TIMEOUT)
        {
            /* Mientras esta OFF, el escritorio y las aplicaciones usan el
             * fallback directo. No copiar ni presentar una escena que el
             * kernel rechazaria con STATUS_NOT_FOUND. */
            if (InterlockedCompareExchange(&g_Compositor.Enabled, 0, 0))
                MilCoreCompositorComposePeriodic();
            continue;
        }

        if (Wait == WAIT_OBJECT_0)
        {
            /* El compositor se para. */
            break;
        }

        if (Wait == WAIT_OBJECT_0 + 1)
        {
            MilCoreCompositorComposeFrame();
            continue;
        }

        if (Wait == WAIT_OBJECT_0 + 2)
        {
            /* Un cliente ha tomado la pantalla. */
            MilCoreCompositorScreenEvent(TRUE);
            ResetEvent(g_Compositor.ScreenLost);
            continue;
        }

        if (Wait == WAIT_OBJECT_0 + 3)
        {
            /* La pantalla vuelve al escritorio. */
            MilCoreCompositorScreenEvent(FALSE);
            ResetEvent(g_Compositor.ScreenGained);
            continue;
        }

        /* Un error en la espera: el compositor no puede seguir. */
        break;
    }

    return 0;
}

/*
 * MilCoreCompositorRegister: el compositor se registra en el kernel y le da
 * los dos eventos del handover. El kernel los referencia (no copia nada).
 */
static
BOOL
MilCoreCompositorRegister(
    VOID)
{
    DXGKRNL_COMPOSITOR_REGISTRATION Registration;
    DWORD Returned = 0;

    g_Compositor.Device = CreateFileW(DXGKRNL_DEVICE_PATH,
                                      GENERIC_READ | GENERIC_WRITE,
                                      0,
                                      NULL,
                                      OPEN_EXISTING,
                                      0,
                                      NULL);
    if (g_Compositor.Device == INVALID_HANDLE_VALUE)
    {
        g_Compositor.Device = NULL;
        MilCoreCompositorFail("abrir el device de dxgkrnl");
        return FALSE;
    }

    ZeroMemory(&Registration, sizeof(Registration));
    Registration.Size = sizeof(Registration);
    Registration.FrameReadyEvent = g_Compositor.FrameReady;
    Registration.FrameComposedEvent = g_Compositor.FrameComposed;
    Registration.ScreenLostEvent = g_Compositor.ScreenLost;
    Registration.ScreenGainedEvent = g_Compositor.ScreenGained;

    if (!DeviceIoControl(g_Compositor.Device,
                         IOCTL_DXGKRNL_COMPOSITOR_REGISTER,
                         &Registration,
                         sizeof(Registration),
                         NULL,
                         0,
                         &Returned,
                         NULL))
    {
        MilCoreCompositorFail("registrarse en el kernel");
        CloseHandle(g_Compositor.Device);
        g_Compositor.Device = NULL;
        return FALSE;
    }

    return TRUE;
}

BOOL WINAPI
MilCoreCompositor_SetEnabled(
    _In_ BOOL Enabled)
{
    DXGKRNL_COMPOSITOR_SET_STATE SetState;
    DWORD Returned = 0;
    LONG PreviousEnabled;

    if (!g_Compositor.Device)
        return FALSE;

    SetState.Size = sizeof(SetState);
    SetState.Enabled = Enabled ? 1 : 0;
    PreviousEnabled = InterlockedCompareExchange(&g_Compositor.Enabled, 0, 0);
    if (!Enabled)
        InterlockedExchange(&g_Compositor.Enabled, 0);
    if (!DeviceIoControl(g_Compositor.Device,
                         IOCTL_DXGKRNL_COMPOSITOR_SET_STATE,
                         &SetState, sizeof(SetState),
                         NULL, 0, &Returned, NULL))
    {
        MilCoreCompositorFail("cambiar el estado experimental");
        if (!Enabled)
            InterlockedExchange(&g_Compositor.Enabled, PreviousEnabled);
        return FALSE;
    }
    InterlockedExchange(&g_Compositor.Enabled, Enabled ? 1 : 0);
    MilCoreCompositorTrace("compositor: %s\n", Enabled ? "ON" : "OFF");
    return TRUE;
}

VOID WINAPI
MilCoreCompositor_FailNext(
    VOID)
{
    InterlockedExchange(&g_Compositor.FailNext, 1);
    MilCoreCompositorTrace("compositor: fallo inducido en el proximo frame\n");
}

/*
 * MilCoreCompositor_Start: el compositor arranca.
 */
BOOL WINAPI
MilCoreCompositor_Start(
    _In_ const MILCORE_COMPOSITOR_CONFIG *Config)
{
    SIZE_T SurfaceSize;

    if (!Config || !Config->SectionName ||
        !Config->Width || !Config->Height || !Config->BytesPerPixel)
    {
        return FALSE;
    }

    if (g_Compositor.Running)
        return FALSE;

    ZeroMemory(&g_Compositor, sizeof(g_Compositor));
    g_Compositor.Config = *Config;

    /*
     * La seccion compartida: primero el descriptor del handover y despues
     * los pixeles (DXGKRNL_REDIRECTION_PIXEL_OFFSET). Los pixeles no pueden
     * empezar en el offset 0, porque ahi esta el descriptor y la copia del
     * rectangulo de destino lo pisaria.
     */
    SurfaceSize = DXGKRNL_REDIRECTION_PIXEL_OFFSET +
                  (SIZE_T)Config->Width * Config->Height * Config->BytesPerPixel;

    /* La superficie de redireccion: la seccion que comparten el compositor
     * y el cliente. */
    g_Compositor.Section = CreateFileMappingW(INVALID_HANDLE_VALUE,
                                              NULL,
                                              PAGE_READWRITE,
                                              0,
                                              (DWORD)SurfaceSize,
                                              Config->SectionName);
    if (!g_Compositor.Section)
    {
        MilCoreCompositorFail("crear la superficie de redireccion");
        return FALSE;
    }

    g_Compositor.Surface = MapViewOfFile(g_Compositor.Section,
                                          FILE_MAP_ALL_ACCESS,
                                          0,
                                          0,
                                          0);
    if (!g_Compositor.Surface)
    {
        MilCoreCompositorFail("mapear la superficie de redireccion");
        CloseHandle(g_Compositor.Section);
        g_Compositor.Section = NULL;
        return FALSE;
    }

    {
        PDXGKRNL_REDIRECTION_HEADER Control =
            (PDXGKRNL_REDIRECTION_HEADER)g_Compositor.Surface;

        Control->Magic = DXGKRNL_REDIRECTION_MAGIC;
        Control->Size = sizeof(*Control);
        Control->Width = Config->Width;
        Control->Height = Config->Height;
        Control->BytesPerPixel = Config->BytesPerPixel;
        Control->Pitch = Config->Width * Config->BytesPerPixel;
        Control->TargetRect.Right = Config->Width;
        Control->TargetRect.Bottom = Config->Height;
        Control->SourceRect = Control->TargetRect;
    }

    /* La escena es independiente del descriptor que los clientes actualizan:
     * secuencia, HWND y acks del handover no pueden mezclarse con sus pixels. */
    g_Compositor.SceneSection = CreateFileMappingW(INVALID_HANDLE_VALUE,
                                                   NULL,
                                                   PAGE_READWRITE,
                                                   0,
                                                   (DWORD)SurfaceSize,
                                                   L"DxgKrnlSceneSurface");
    if (!g_Compositor.SceneSection)
    {
        MilCoreCompositorFail("crear la escena persistente");
        MilCoreCompositor_Stop();
        return FALSE;
    }
    g_Compositor.Scene = MapViewOfFile(g_Compositor.SceneSection,
                                       FILE_MAP_ALL_ACCESS,
                                       0,
                                       0,
                                       0);
    if (!g_Compositor.Scene)
    {
        MilCoreCompositorFail("mapear la escena persistente");
        MilCoreCompositor_Stop();
        return FALSE;
    }
    {
        PDXGKRNL_REDIRECTION_HEADER SceneHeader =
            (PDXGKRNL_REDIRECTION_HEADER)g_Compositor.Scene;

        SceneHeader->Magic = DXGKRNL_REDIRECTION_MAGIC;
        SceneHeader->Size = sizeof(*SceneHeader);
        SceneHeader->Width = Config->Width;
        SceneHeader->Height = Config->Height;
        SceneHeader->BytesPerPixel = Config->BytesPerPixel;
        SceneHeader->Pitch = Config->Width * Config->BytesPerPixel;
        SceneHeader->TargetRect.Right = Config->Width;
        SceneHeader->TargetRect.Bottom = Config->Height;
        SceneHeader->SourceRect = SceneHeader->TargetRect;
    }

    MilCoreCompositorTrace("compositor: vista %p (seccion %p, %lux%lux%lu)\n",
                           g_Compositor.Surface, (void *)g_Compositor.Section,
                           (unsigned long)g_Compositor.Config.Width,
                           (unsigned long)g_Compositor.Config.Height,
                           (unsigned long)g_Compositor.Config.BytesPerPixel);

    /* Los dos eventos del handover (y el del parar). */
    g_Compositor.FrameReady = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_Compositor.FrameComposed = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_Compositor.StopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);

    /*
     * Los dos eventos de la pantalla (R5): son de reinicio manual, para que
     * dos avisos seguidos no se pierdan (el compositor los va vaciando).
     */
    g_Compositor.ScreenLost = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_Compositor.ScreenGained = CreateEventW(NULL, TRUE, FALSE, NULL);

    if (!g_Compositor.FrameReady || !g_Compositor.FrameComposed ||
        !g_Compositor.StopEvent || !g_Compositor.ScreenLost ||
        !g_Compositor.ScreenGained)
    {
        MilCoreCompositorFail("crear los eventos del handover");
        MilCoreCompositor_Stop();
        return FALSE;
    }

    /* El registro en el kernel. */
    if (!MilCoreCompositorRegister())
    {
        MilCoreCompositor_Stop();
        return FALSE;
    }

    /* El hilo del compositor. */
    g_Compositor.Thread = CreateThread(NULL, 0, MilCoreCompositorThread, NULL, 0, NULL);
    if (!g_Compositor.Thread)
    {
        MilCoreCompositorFail("crear el hilo del compositor");
        MilCoreCompositor_Stop();
        return FALSE;
    }

    g_Compositor.Running = TRUE;

    return TRUE;
}

/*
 * MilCoreCompositor_Stop: el compositor se para.
 */
VOID WINAPI
MilCoreCompositor_Stop(
    VOID)
{
    if (g_Compositor.StopEvent)
        SetEvent(g_Compositor.StopEvent);

    if (g_Compositor.Thread)
    {
        WaitForSingleObject(g_Compositor.Thread, 5000);
        CloseHandle(g_Compositor.Thread);
        g_Compositor.Thread = NULL;
    }

    /* La baja en el kernel: si no, el kernel seguiria esperando frames que
     * no van a llegar. */
    if (g_Compositor.Device)
    {
        DWORD Returned = 0;

        DeviceIoControl(g_Compositor.Device,
                        IOCTL_DXGKRNL_COMPOSITOR_UNREGISTER,
                        NULL,
                        0,
                        NULL,
                        0,
                        &Returned,
                        NULL);
        CloseHandle(g_Compositor.Device);
        g_Compositor.Device = NULL;
    }

    if (g_Compositor.Scene)
    {
        UnmapViewOfFile(g_Compositor.Scene);
        g_Compositor.Scene = NULL;
    }
    if (g_Compositor.SceneSection)
    {
        CloseHandle(g_Compositor.SceneSection);
        g_Compositor.SceneSection = NULL;
    }

    if (g_Compositor.Surface)
    {
        UnmapViewOfFile(g_Compositor.Surface);
        g_Compositor.Surface = NULL;
    }

    if (g_Compositor.Section)
    {
        CloseHandle(g_Compositor.Section);
        g_Compositor.Section = NULL;
    }

    if (g_Compositor.FrameReady)
    {
        CloseHandle(g_Compositor.FrameReady);
        g_Compositor.FrameReady = NULL;
    }

    if (g_Compositor.FrameComposed)
    {
        CloseHandle(g_Compositor.FrameComposed);
        g_Compositor.FrameComposed = NULL;
    }

    if (g_Compositor.ScreenLost)
    {
        CloseHandle(g_Compositor.ScreenLost);
        g_Compositor.ScreenLost = NULL;
    }

    if (g_Compositor.ScreenGained)
    {
        CloseHandle(g_Compositor.ScreenGained);
        g_Compositor.ScreenGained = NULL;
    }

    if (g_Compositor.StopEvent)
    {
        CloseHandle(g_Compositor.StopEvent);
        g_Compositor.StopEvent = NULL;
    }

    g_Compositor.Running = FALSE;
}
