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
    MILCORE_COMPOSITOR_CONFIG Config;
    volatile LONG Running;
    volatile LONG FailNext;
} MILCORE_COMPOSITOR, *PMILCORE_COMPOSITOR;

static MILCORE_COMPOSITOR g_Compositor;

/*
 * MilCoreCompositorRectIsInside: el rectangulo esta dentro de la superficie y
 * no esta vacio.
 */
static
BOOL
MilCoreCompositorRectIsInside(
    _In_ const DXGKRNL_REDIRECTION_RECT *Rect,
    _In_ LONG Width,
    _In_ LONG Height)
{
    if (Rect->Left < 0 || Rect->Top < 0)
        return FALSE;

    if (Rect->Right > Width || Rect->Bottom > Height)
        return FALSE;

    if (Rect->Right <= Rect->Left || Rect->Bottom <= Rect->Top)
        return FALSE;

    return TRUE;
}

/*
 * MilCoreCompositorCompose: compone el frame.
 *
 * El rectangulo de origen se copia al rectangulo de destino **dentro de la
 * misma superficie** (por eso es memmove y no memcpy: pueden solaparse). No
 * hay un frame de salida aparte: la superficie que el miniport recibe es la
 * que el cliente presento, y tiene que ser la que queda compuesta.
 */
static
BOOL
MilCoreCompositorCompose(
    _In_ PDXGKRNL_REDIRECTION_HEADER Header)
{
    BYTE *Base;
    DXGKRNL_REDIRECTION_RECT SourceRect;
    DXGKRNL_REDIRECTION_RECT TargetRect;
    LONG Width;
    LONG Height;
    LONG BytesPerPixel;
    LONG Pitch;
    LONG CopyWidth;
    LONG CopyHeight;
    LONG y;

    /*
     * El descriptor se lee **una vez**, a locales. Los pixeles no viven con
     * el descriptor (DXGKRNL_REDIRECTION_PIXEL_OFFSET), asi que la copia no
     * lo puede tocar; pero si lo tocara, los rectangulos del bucle serian los
     * de un descriptor corrupto, y la copia se iria a una direccion cualquiera.
     */
    if (Header->Magic != DXGKRNL_REDIRECTION_MAGIC ||
        Header->Size != sizeof(DXGKRNL_REDIRECTION_HEADER))
    {
        return FALSE;
    }

    Width = (LONG)g_Compositor.Config.Width;
    Height = (LONG)g_Compositor.Config.Height;
    BytesPerPixel = (LONG)Header->BytesPerPixel;

    if (BytesPerPixel != (LONG)g_Compositor.Config.BytesPerPixel)
        return FALSE;

    /* La geometria del descriptor tiene que ser la de la superficie. */
    if ((LONG)Header->Width != Width || (LONG)Header->Height != Height)
        return FALSE;

    SourceRect = Header->SourceRect;
    TargetRect = Header->TargetRect;

    if (!MilCoreCompositorRectIsInside(&SourceRect, Width, Height) ||
        !MilCoreCompositorRectIsInside(&TargetRect, Width, Height))
    {
        return FALSE;
    }

    Pitch = Width * BytesPerPixel;
    Base = (BYTE *)g_Compositor.Surface + DXGKRNL_REDIRECTION_PIXEL_OFFSET;

    /* Lo que no cabe en el rectangulo de destino no se copia. */
    CopyWidth = SourceRect.Right - SourceRect.Left;
    if (TargetRect.Right - TargetRect.Left < CopyWidth)
        CopyWidth = TargetRect.Right - TargetRect.Left;

    CopyHeight = SourceRect.Bottom - SourceRect.Top;
    if (TargetRect.Bottom - TargetRect.Top < CopyHeight)
        CopyHeight = TargetRect.Bottom - TargetRect.Top;

    MilCoreCompositorTrace("compositor: copiando %ldx%ld desde (%ld,%ld) a (%ld,%ld) de la vista %p\n",
                           CopyWidth, CopyHeight,
                           SourceRect.Left, SourceRect.Top,
                           TargetRect.Left, TargetRect.Top,
                           (void *)Base);

    for (y = 0; y < CopyHeight; y++)
    {
        BYTE *Source = Base + (SourceRect.Top + y) * Pitch +
                       SourceRect.Left * BytesPerPixel;
        BYTE *Target = Base + (TargetRect.Top + y) * Pitch +
                       TargetRect.Left * BytesPerPixel;

        memmove(Target, Source, (SIZE_T)CopyWidth * (SIZE_T)BytesPerPixel);
    }

    return TRUE;
}

/*
 * MilCoreCompositorComposeFrame: el kernel ha dicho que hay frame.
 *
 * El compositor lee el descriptor de la superficie, compone y avisa de que
 * el frame esta compuesto. Si el frame no es valido, tambien avisa: el
 * kernel no puede quedarse esperando para siempre.
 */
static
VOID
MilCoreCompositorComposeFrame(
    VOID)
{
    PDXGKRNL_REDIRECTION_HEADER Control =
        (PDXGKRNL_REDIRECTION_HEADER)g_Compositor.Surface;
    PDXGKRNL_REDIRECTION_HEADER Header = Control;
    HANDLE WindowSection = NULL;

    MilCoreCompositorTrace("compositor: frame recibido (vista %p)\n",
                           (void *)g_Compositor.Surface);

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

    if (Header)
    {
        MilCoreCompositorTrace("compositor: magic %lx, size %lu, seq %lu, origen (%ld,%ld)-(%ld,%ld), "
                               "destino (%ld,%ld)-(%ld,%ld)\n",
                               Header->Magic, Header->Size, Header->Sequence,
                               Header->SourceRect.Left, Header->SourceRect.Top,
                               Header->SourceRect.Right, Header->SourceRect.Bottom,
                               Header->TargetRect.Left, Header->TargetRect.Top,
                               Header->TargetRect.Right, Header->TargetRect.Bottom);
    }

    if (Header && InterlockedExchange(&g_Compositor.FailNext, 0))
    {
        MilCoreCompositorTrace("compositor: frame rechazado por fallo inducido\n");
    }
    else if (Header && MilCoreCompositorCompose(Header))
    {
        /* La evidencia para el cliente: el frame que se ha compuesto. */
        Header->ComposedSequence = Header->Sequence;
        Header->ComposedCount++;
        if (Control != Header)
        {
            Control->ComposedSequence = Header->ComposedSequence;
            Control->ComposedCount = Header->ComposedCount;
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
        DWORD Wait = WaitForMultipleObjects(4, Handles, FALSE, INFINITE);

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

    if (!g_Compositor.Device)
        return FALSE;

    SetState.Size = sizeof(SetState);
    SetState.Enabled = Enabled ? 1 : 0;
    if (!DeviceIoControl(g_Compositor.Device,
                         IOCTL_DXGKRNL_COMPOSITOR_SET_STATE,
                         &SetState, sizeof(SetState),
                         NULL, 0, &Returned, NULL))
    {
        MilCoreCompositorFail("cambiar el estado experimental");
        return FALSE;
    }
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
