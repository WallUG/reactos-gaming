/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     El handover con el compositor en el path de presentacion (R4b)
 * COPYRIGHT:   Copyright 2026 ReactOS contributors
 */

#include "dxgkrnl.h"
#include <reactos/rddm/dxgcompositor.h>
#define NDEBUG
#include <debug.h>

/*
 * El compositor (R4b).
 *
 * El compositor (el DWM) es **otro proceso**: el frame que presenta un
 * cliente tiene que llegar a el y la presentacion tiene que volver. El
 * kernel es el que hace de intermediario, y para eso el compositor se
 * registra una vez (con un IOCTL) y le da al kernel los dos eventos del
 * handover:
 *
 *   - "hay frame": lo senala el kernel cuando el cliente presenta.
 *   - "frame compuesto": lo senala el compositor cuando ya ha compuesto.
 *
 * El kernel **referencia** los eventos (no copia ni los pixeles ni el
 * descriptor), asi que puede senalarlos y esperarlos desde el contexto del
 * proceso que presenta. Los eventos son de user mode, pero son KEVENT, que
 * es lo que quiere KeSetEvent y KeWaitForSingleObject.
 *
 * El estado del compositor esta bajo un recurso: el registro y el desregistro
 * vienen del proceso del compositor y el handover del proceso que presenta,
 * asi que las dos cosas pueden pasar a la vez. El handover **espera** con el
 * recurso tomado: asi el desregistro no puede soltar los eventos mientras el
 * handover los esta usando.
 */

/* El timeout del handover esta en dxgkrnl.h (lo usa tambien el path). */

typedef struct _DXGKRNL_COMPOSITOR
{
    ERESOURCE Lock;
    PKEVENT FrameReady;
    PKEVENT FrameComposed;
    BOOLEAN Registered;
    /* Los frames que han pasado por el handover (solo para depurar). */
    ULONG Sequence;
} DXGKRNL_COMPOSITOR, *PDXGKRNL_COMPOSITOR;

static DXGKRNL_COMPOSITOR g_Compositor;

/* El registro tiene que medir lo mismo en user mode y en kernel mode. */
C_ASSERT(sizeof(DXGKRNL_COMPOSITOR_REGISTRATION) == 12);

/*
 * DxgIntCompositorInitialize: el estado del compositor. Lo llama el
 * DriverEntry, antes de que nadie pueda presentar.
 */
VOID
DxgIntCompositorInitialize(
    VOID)
{
    ExInitializeResourceLite(&g_Compositor.Lock);
    g_Compositor.FrameReady = NULL;
    g_Compositor.FrameComposed = NULL;
    g_Compositor.Registered = FALSE;
    g_Compositor.Sequence = 0;
}

/*
 * DxgIntCompositorRegister: el compositor se registra y da los dos eventos.
 *
 * Los eventos se referencian: el kernel los usa, no los copia. Si ya habia
 * un compositor, el nuevo lo sustituye (los eventos viejos se sueltan).
 */
NTSTATUS
DxgIntCompositorRegister(
    _In_ PDXGKRNL_COMPOSITOR_REGISTRATION pRegistration)
{
    DXGKRNL_LOCKSTATE LockState;
    PVOID Ready = NULL;
    PVOID Composed = NULL;
    PKEVENT OldReady;
    PKEVENT OldComposed;
    NTSTATUS Status;

    if (!pRegistration ||
        pRegistration->Size != sizeof(DXGKRNL_COMPOSITOR_REGISTRATION) ||
        !pRegistration->FrameReadyEvent ||
        !pRegistration->FrameComposedEvent)
    {
        return STATUS_INVALID_PARAMETER;
    }

    /*
     * Los handles son de user mode: se resuelven en la tabla de handles del
     * proceso que llama (el del compositor), con UserMode.
     */
    Status = ObReferenceObjectByHandle((HANDLE)pRegistration->FrameReadyEvent,
                                       EVENT_ALL_ACCESS,
                                       NULL,
                                       UserMode,
                                       &Ready,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: el evento de frame no se pudo referenciar (0x%lx)\n", Status);
        return Status;
    }

    Status = ObReferenceObjectByHandle((HANDLE)pRegistration->FrameComposedEvent,
                                       EVENT_ALL_ACCESS,
                                       NULL,
                                       UserMode,
                                       &Composed,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: el evento de frame compuesto no se pudo referenciar (0x%lx)\n",
                Status);
        ObDereferenceObject(Ready);
        return Status;
    }

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);

    OldReady = g_Compositor.FrameReady;
    OldComposed = g_Compositor.FrameComposed;

    g_Compositor.FrameReady = (PKEVENT)Ready;
    g_Compositor.FrameComposed = (PKEVENT)Composed;
    g_Compositor.Registered = TRUE;

    DxgIntLockRelease(&g_Compositor.Lock, &LockState);

    /* Los eventos del compositor anterior se sueltan fuera del recurso. */
    if (OldReady)
    {
        ObDereferenceObject(OldReady);
        ObDereferenceObject(OldComposed);
    }

    DPRINT1("DxgKrnl: compositor registrado (listo %p, compuesto %p)\n",
            Ready, Composed);

    return STATUS_SUCCESS;
}

/*
 * DxgIntCompositorUnregister: el compositor se va. Los eventos se sueltan
 * cuando no hay ningun handover usandolos (el recurso lo garantiza).
 */
NTSTATUS
DxgIntCompositorUnregister(
    VOID)
{
    DXGKRNL_LOCKSTATE LockState;
    PKEVENT Ready;
    PKEVENT Composed;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);

    if (!g_Compositor.Registered)
    {
        DxgIntLockRelease(&g_Compositor.Lock, &LockState);
        return STATUS_NOT_FOUND;
    }

    Ready = g_Compositor.FrameReady;
    Composed = g_Compositor.FrameComposed;

    g_Compositor.FrameReady = NULL;
    g_Compositor.FrameComposed = NULL;
    g_Compositor.Registered = FALSE;

    DxgIntLockRelease(&g_Compositor.Lock, &LockState);

    if (Ready)
    {
        ObDereferenceObject(Ready);
        ObDereferenceObject(Composed);
    }

    DPRINT1("DxgKrnl: compositor desregistrado\n");

    return STATUS_SUCCESS;
}

/*
 * DxgIntCompositorIsRegistered: hay un compositor al que handing over.
 */
BOOLEAN
DxgIntCompositorIsRegistered(
    VOID)
{
    return g_Compositor.Registered;
}

/*
 * DxgIntCompositorHandover: el frame va al compositor y la presentacion
 * vuelve.
 *
 * El kernel senala "hay frame", espera a que el compositor componga y sigue
 * con el camino de presentacion. No copia ningun pixel: la superficie que
 * entrega al miniport es la misma que el compositor ha compuesto, porque los
 * dos ven las mismas paginas de la seccion compartida.
 *
 * Si no hay compositor, se dice STATUS_NOT_FOUND y el que llama sigue con su
 * camino (presentar sin compositor es lo de siempre).
 */
NTSTATUS
DxgIntCompositorHandover(
    _In_ ULONG TimeoutMs)
{
    DXGKRNL_LOCKSTATE LockState;
    LARGE_INTEGER Timeout;
    NTSTATUS Status;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);

    if (!g_Compositor.Registered)
    {
        DxgIntLockRelease(&g_Compositor.Lock, &LockState);
        return STATUS_NOT_FOUND;
    }

    /* "Hay frame": el compositor puede despertarse. */
    KeSetEvent(g_Compositor.FrameReady, IO_NO_INCREMENT, FALSE);

    /* "Frame compuesto": el kernel espera a que el compositor componga. */
    Timeout.QuadPart = -((LONGLONG)TimeoutMs) * 10000;
    Status = KeWaitForSingleObject(g_Compositor.FrameComposed,
                                   Executive,
                                   KernelMode,
                                   FALSE,
                                   &Timeout);

    if (NT_SUCCESS(Status))
    {
        g_Compositor.Sequence++;
    }
    else
    {
        DPRINT1("DxgKrnl: el compositor no compuso el frame (0x%lx)\n", Status);
    }

    DxgIntLockRelease(&g_Compositor.Lock, &LockState);

    return Status;
}
