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
    /* La pantalla (R5): el compositor es su propietario y el kernel le avisa
     * de cuando la pierde (un cliente la toma) y de cuando la recupera (el
     * cliente la suelta). */
    PKEVENT ScreenLost;
    PKEVENT ScreenGained;
    BOOLEAN Registered;
    /* La composicion experimental queda apagada hasta que el dueño la active. */
    BOOLEAN Enabled;
    /* El proceso del compositor: lo sabe el kernel por el proceso del IOCTL
     * de registro. Es el que dice si una fuente la tiene el compositor (y
     * se puede ceder) o cualquier otro proceso (y no se puede). */
    HANDLE ProcessId;
    /* Los frames que han pasado por el handover (solo para depurar). */
    ULONG Sequence;
    /* Un ack cuyo handover expiro debe drenarse antes de publicar otro. */
    BOOLEAN CompletionPending;
    ULONG PendingSequence;
} DXGKRNL_COMPOSITOR, *PDXGKRNL_COMPOSITOR;

static DXGKRNL_COMPOSITOR g_Compositor;

/* El registro tiene que medir lo mismo en user mode y en kernel mode. */
#if defined(_AMD64_)
C_ASSERT(sizeof(DXGKRNL_COMPOSITOR_REGISTRATION) == 40);
#else
C_ASSERT(sizeof(DXGKRNL_COMPOSITOR_REGISTRATION) == 20);
#endif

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
    g_Compositor.ScreenLost = NULL;
    g_Compositor.ScreenGained = NULL;
    g_Compositor.Registered = FALSE;
    g_Compositor.Enabled = FALSE;
    g_Compositor.ProcessId = NULL;
    g_Compositor.Sequence = 0;
    g_Compositor.CompletionPending = FALSE;
    g_Compositor.PendingSequence = 0;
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
    PVOID ScreenLost = NULL;
    PVOID ScreenGained = NULL;
    PKEVENT OldReady;
    PKEVENT OldComposed;
    PKEVENT OldScreenLost;
    PKEVENT OldScreenGained;
    NTSTATUS Status;

    if (!pRegistration ||
        pRegistration->Size != sizeof(DXGKRNL_COMPOSITOR_REGISTRATION) ||
        !pRegistration->FrameReadyEvent ||
        !pRegistration->FrameComposedEvent ||
        !pRegistration->ScreenLostEvent ||
        !pRegistration->ScreenGainedEvent)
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

    /* Los dos eventos de la pantalla (R5). */
    Status = ObReferenceObjectByHandle((HANDLE)pRegistration->ScreenLostEvent,
                                       EVENT_ALL_ACCESS,
                                       NULL,
                                       UserMode,
                                       &ScreenLost,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: el evento de pantalla perdida no se pudo referenciar (0x%lx)\n",
                Status);
        ObDereferenceObject(Ready);
        ObDereferenceObject(Composed);
        return Status;
    }

    Status = ObReferenceObjectByHandle((HANDLE)pRegistration->ScreenGainedEvent,
                                       EVENT_ALL_ACCESS,
                                       NULL,
                                       UserMode,
                                       &ScreenGained,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: el evento de pantalla recuperada no se pudo referenciar (0x%lx)\n",
                Status);
        ObDereferenceObject(Ready);
        ObDereferenceObject(Composed);
        ObDereferenceObject(ScreenLost);
        return Status;
    }

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);

    OldReady = g_Compositor.FrameReady;
    OldComposed = g_Compositor.FrameComposed;
    OldScreenLost = g_Compositor.ScreenLost;
    OldScreenGained = g_Compositor.ScreenGained;

    g_Compositor.FrameReady = (PKEVENT)Ready;
    g_Compositor.FrameComposed = (PKEVENT)Composed;
    g_Compositor.ScreenLost = (PKEVENT)ScreenLost;
    g_Compositor.ScreenGained = (PKEVENT)ScreenGained;
    g_Compositor.Registered = TRUE;
    g_Compositor.CompletionPending = FALSE;
    g_Compositor.PendingSequence = 0;
    /* El proceso del compositor: el dueno de la pantalla del escritorio. */
    g_Compositor.ProcessId = PsGetCurrentProcessId();

    DxgIntLockRelease(&g_Compositor.Lock, &LockState);

    /* Los eventos del compositor anterior se sueltan fuera del recurso. */
    if (OldReady)
    {
        ObDereferenceObject(OldReady);
        ObDereferenceObject(OldComposed);
        ObDereferenceObject(OldScreenLost);
        ObDereferenceObject(OldScreenGained);
    }

    DPRINT1("DxgKrnl: compositor registrado (listo %p, compuesto %p, pantalla %p/%p, proceso %p)\n",
            Ready, Composed, ScreenLost, ScreenGained, g_Compositor.ProcessId);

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
    PKEVENT ScreenLost;
    PKEVENT ScreenGained;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);

    if (!g_Compositor.Registered)
    {
        DxgIntLockRelease(&g_Compositor.Lock, &LockState);
        return STATUS_NOT_FOUND;
    }

    Ready = g_Compositor.FrameReady;
    Composed = g_Compositor.FrameComposed;
    ScreenLost = g_Compositor.ScreenLost;
    ScreenGained = g_Compositor.ScreenGained;

    g_Compositor.FrameReady = NULL;
    g_Compositor.FrameComposed = NULL;
    g_Compositor.ScreenLost = NULL;
    g_Compositor.ScreenGained = NULL;
    g_Compositor.Registered = FALSE;
    g_Compositor.Enabled = FALSE;
    g_Compositor.ProcessId = NULL;

    DxgIntLockRelease(&g_Compositor.Lock, &LockState);

    if (Ready)
    {
        ObDereferenceObject(Ready);
        ObDereferenceObject(Composed);
        ObDereferenceObject(ScreenLost);
        ObDereferenceObject(ScreenGained);
    }

    DPRINT1("DxgKrnl: compositor desregistrado\n");

    return STATUS_SUCCESS;
}

/*
 * DxgIntCompositorGetProcessId: el proceso del compositor (0 si no hay
 * compositor). Lo sabe el kernel por el proceso del IOCTL de registro.
 */
HANDLE
DxgIntCompositorGetProcessId(
    VOID)
{
    DXGKRNL_LOCKSTATE LockState;
    HANDLE ProcessId;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);
    ProcessId = g_Compositor.ProcessId;
    DxgIntLockRelease(&g_Compositor.Lock, &LockState);

    return ProcessId;
}

/*
 * DxgIntCompositorIsOwner: ese proceso es el compositor, o sea el dueno de
 * la pantalla del escritorio. Es el caso en el que el handover de la
 * pantalla (R5) se puede hacer: el compositor cede la fuente.
 */
BOOLEAN
DxgIntCompositorIsOwner(
    _In_ HANDLE ProcessId)
{
    DXGKRNL_LOCKSTATE LockState;
    BOOLEAN IsOwner;

    if (!ProcessId)
        return FALSE;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);
    IsOwner = g_Compositor.Registered && g_Compositor.ProcessId == ProcessId;
    DxgIntLockRelease(&g_Compositor.Lock, &LockState);

    return IsOwner;
}

/*
 * DxgIntCompositorNotifyScreenLost: un cliente ha tomado la pantalla y el
 * compositor la ha perdido. El aviso es informativo (D60): el compositor
 * sigue componiendo los frames del cliente.
 */
VOID
DxgIntCompositorNotifyScreenLost(
    VOID)
{
    DXGKRNL_LOCKSTATE LockState;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);

    if (g_Compositor.Registered && g_Compositor.ScreenLost)
    {
        KeSetEvent(g_Compositor.ScreenLost, IO_NO_INCREMENT, FALSE);
        DPRINT1("DxgKrnl: el compositor pierde la pantalla\n");
    }

    DxgIntLockRelease(&g_Compositor.Lock, &LockState);
}

/*
 * DxgIntCompositorNotifyScreenGained: la pantalla vuelve al compositor (el
 * cliente la ha soltado).
 */
VOID
DxgIntCompositorNotifyScreenGained(
    VOID)
{
    DXGKRNL_LOCKSTATE LockState;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);

    if (g_Compositor.Registered && g_Compositor.ScreenGained)
    {
        KeSetEvent(g_Compositor.ScreenGained, IO_NO_INCREMENT, FALSE);
        DPRINT1("DxgKrnl: el compositor recupera la pantalla\n");
    }

    DxgIntLockRelease(&g_Compositor.Lock, &LockState);
}

/*
 * DxgIntCompositorIsRegistered: hay un compositor al que handing over.
 */
BOOLEAN
DxgIntCompositorIsRegistered(
    VOID)
{
    return g_Compositor.Registered && g_Compositor.Enabled;
}

NTSTATUS
DxgIntCompositorSetEnabled(
    _In_ BOOLEAN Enabled)
{
    DXGKRNL_LOCKSTATE LockState;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);
    if (!g_Compositor.Registered)
    {
        DxgIntLockRelease(&g_Compositor.Lock, &LockState);
        return STATUS_NOT_FOUND;
    }
    if (PsGetCurrentProcessId() != g_Compositor.ProcessId)
    {
        DxgIntLockRelease(&g_Compositor.Lock, &LockState);
        return STATUS_ACCESS_DENIED;
    }

    g_Compositor.Enabled = Enabled;
    DPRINT1("DxgKrnl: compositor %s\n", Enabled ? "habilitado" : "deshabilitado");
    DxgIntLockRelease(&g_Compositor.Lock, &LockState);
    return STATUS_SUCCESS;
}

VOID
DxgIntCompositorGetState(
    _Out_ PDXGKRNL_COMPOSITOR_STATE State)
{
    DXGKRNL_LOCKSTATE LockState;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);
    State->Registered = g_Compositor.Registered;
    State->Enabled = g_Compositor.Enabled;
    State->Sequence = g_Compositor.Sequence;
    DxgIntLockRelease(&g_Compositor.Lock, &LockState);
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
static
NTSTATUS
DxgIntCompositorWaitForSequence(
    _In_ PDXGKRNL_REDIRECTION_HEADER Control,
    _In_ ULONG Sequence,
    _In_ PLARGE_INTEGER Deadline)
{
    for (;;)
    {
        LARGE_INTEGER Now, Timeout;
        NTSTATUS Status;

        KeQuerySystemTime(&Now);
        if (Now.QuadPart >= Deadline->QuadPart)
            return STATUS_IO_TIMEOUT;
        Timeout.QuadPart = Now.QuadPart - Deadline->QuadPart;

        Status = KeWaitForSingleObject(g_Compositor.FrameComposed,
                                       Executive, KernelMode, FALSE, &Timeout);
        if (Status != STATUS_SUCCESS)
            return Status == STATUS_TIMEOUT ? STATUS_IO_TIMEOUT : Status;

        KeMemoryBarrier();
        if (Control->ComposedSequence == Sequence)
            return STATUS_SUCCESS;
        if (Control->Sequence == Sequence && !Control->ComposedSequence)
            return STATUS_DATA_ERROR; /* Rechazo explicito del compositor. */
        /* Un ack de una secuencia anterior no completa este frame. Seguir
         * esperando dentro del mismo deadline sin senalar otro FrameReady. */
    }
}

static
NTSTATUS
DxgIntCompositorHandoverLocked(
    _In_ ULONG TimeoutMs,
    _In_opt_ PDXGKRNL_REDIRECTION_HEADER Header)
{
    static const WCHAR SectionName[] = L"\\BaseNamedObjects\\DxgKrnlCompositorSurface";
    OBJECT_ATTRIBUTES Attributes;
    UNICODE_STRING Name;
    HANDLE Section = NULL;
    PDXGKRNL_REDIRECTION_HEADER Control = NULL;
    LARGE_INTEGER Offset, Deadline;
    SIZE_T ViewSize = DXGKRNL_REDIRECTION_PIXEL_OFFSET;
    ULONG Sequence;
    NTSTATUS Status;

    RtlInitUnicodeString(&Name, SectionName);
    InitializeObjectAttributes(&Attributes, &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    Status = ZwOpenSection(&Section, SECTION_ALL_ACCESS, &Attributes);
    if (NT_SUCCESS(Status))
    {
        Offset.QuadPart = 0;
        Status = ZwMapViewOfSection(Section, NtCurrentProcess(),
                                    (PVOID *)&Control, 0, ViewSize,
                                    &Offset, &ViewSize, ViewUnmap,
                                    0, PAGE_READWRITE);
    }
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    KeQuerySystemTime(&Deadline);
    Deadline.QuadPart += (LONGLONG)TimeoutMs * 10000;

    /* Tras un timeout no se publica otro frame hasta drenar el ack viejo.
     * La cabecera global recibe el ack incluso cuando la fuente es una
     * superficie por ventana, por lo que no conservamos una VA de usuario. */
    if (g_Compositor.CompletionPending)
    {
        Status = DxgIntCompositorWaitForSequence(Control,
                                                  g_Compositor.PendingSequence,
                                                  &Deadline);
        if (Status != STATUS_SUCCESS)
            goto Cleanup;
        g_Compositor.CompletionPending = FALSE;
    }

    Sequence = Header ? Header->Sequence :
               (ULONG)InterlockedIncrement((volatile LONG *)&g_Compositor.Sequence);
    if (!Sequence)
    {
        Status = STATUS_INVALID_PARAMETER;
        goto Cleanup;
    }

    Control->Magic = DXGKRNL_REDIRECTION_MAGIC;
    Control->Size = sizeof(*Control);
    Control->Sequence = Sequence;
    Control->ComposedSequence = 0;
    Control->WindowProcessId = Header ? Header->WindowProcessId : 0;
    Control->WindowHandle = Header ? Header->WindowHandle : 0;
    KeClearEvent(g_Compositor.FrameComposed);
    g_Compositor.PendingSequence = Sequence;
    g_Compositor.CompletionPending = TRUE;
    KeMemoryBarrier();

    KeSetEvent(g_Compositor.FrameReady, IO_NO_INCREMENT, FALSE);
    Status = DxgIntCompositorWaitForSequence(Control, Sequence, &Deadline);
    if (Status == STATUS_SUCCESS || Status == STATUS_DATA_ERROR)
        g_Compositor.CompletionPending = FALSE;
    else
        DPRINT1("DxgKrnl: el compositor no compuso seq=%lu (0x%lx)\n",
                Sequence, (ULONG)Status);

Cleanup:
    if (Control)
        ZwUnmapViewOfSection(NtCurrentProcess(), Control);
    if (Section)
        ZwClose(Section);
    return Status;
}

NTSTATUS
DxgIntCompositorHandover(
    _In_ ULONG TimeoutMs,
    _In_opt_ PDXGKRNL_REDIRECTION_HEADER Header)
{
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);
    if (!g_Compositor.Registered || !g_Compositor.Enabled)
    {
        DxgIntLockRelease(&g_Compositor.Lock, &LockState);
        return STATUS_NOT_FOUND;
    }
    Status = DxgIntCompositorHandoverLocked(TimeoutMs, Header);
    DxgIntLockRelease(&g_Compositor.Lock, &LockState);
    return Status;
}

/*
 * DxgIntCompositorUpdate: una actualizacion de dwmapi comparte el mismo lock
 * global que el handover. El descriptor no puede cambiar de HWND mientras el
 * compositor esta leyendolo, ni siquiera entre procesos distintos.
 */
NTSTATUS
DxgIntCompositorUpdate(
    _In_ const DXGKRNL_COMPOSITOR_UPDATE *Update)
{
    DXGKRNL_LOCKSTATE LockState;
    DXGKRNL_REDIRECTION_HEADER Header;
    NTSTATUS Status;

    if (!Update || Update->Size != sizeof(*Update) || !Update->UpdateIdLow)
        return STATUS_INVALID_PARAMETER;

    DxgIntLockAcquire(&g_Compositor.Lock, &LockState);
    if (!g_Compositor.Registered || !g_Compositor.Enabled)
    {
        DxgIntLockRelease(&g_Compositor.Lock, &LockState);
        return STATUS_NOT_FOUND;
    }

    /* Solo una instantanea local: la cabecera compartida no se toca hasta
     * que el handover haya drenado un ack pendiente de un timeout anterior. */
    RtlZeroMemory(&Header, sizeof(Header));
    Header.Magic = DXGKRNL_REDIRECTION_MAGIC;
    Header.Size = sizeof(Header);
    Header.Sequence = Update->UpdateIdLow;
    Header.WindowProcessId = (ULONG)(ULONG_PTR)PsGetCurrentProcessId();
    Header.WindowHandle = Update->WindowHandle;
    Status = DxgIntCompositorHandoverLocked(DXGKRNL_COMPOSITOR_TIMEOUT,
                                            &Header);

    DxgIntLockRelease(&g_Compositor.Lock, &LockState);
    return Status;
}

NTSTATUS
DxgkIntCompositorPresent(
    _In_ const DXGKRNL_COMPOSITOR_PRESENT *Present)
{
    static const WCHAR SectionName[] = L"\\BaseNamedObjects\\DxgKrnlSceneSurface";
    OBJECT_ATTRIBUTES Attributes;
    UNICODE_STRING Name;
    HANDLE Section = NULL;
    PDXGKRNL_REDIRECTION_HEADER Control = NULL;
    PVOID Pixels = NULL;
    LARGE_INTEGER Offset;
    SIZE_T ViewSize, PixelBytes;
    NTSTATUS Status;

    if (!Present || Present->Size != sizeof(*Present) ||
        !Present->Width || !Present->Height || !Present->Sequence)
    {
        return STATUS_INVALID_PARAMETER;
    }
    if (!g_Compositor.Registered || !g_Compositor.Enabled)
        return STATUS_NOT_FOUND;

    PixelBytes = (SIZE_T)Present->Width * Present->Height * sizeof(ULONG);
    ViewSize = DXGKRNL_REDIRECTION_PIXEL_OFFSET + PixelBytes;
    RtlInitUnicodeString(&Name, SectionName);
    InitializeObjectAttributes(&Attributes, &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    Status = ZwOpenSection(&Section, SECTION_ALL_ACCESS, &Attributes);
    if (!NT_SUCCESS(Status))
        return Status;

    Offset.QuadPart = 0;
    Status = ZwMapViewOfSection(Section, NtCurrentProcess(),
                                (PVOID *)&Control, 0, ViewSize,
                                &Offset, &ViewSize, ViewUnmap,
                                0, PAGE_READWRITE);
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    if (Control->Magic != DXGKRNL_REDIRECTION_MAGIC ||
        Control->Size != sizeof(*Control) ||
        Control->Width != Present->Width ||
        Control->Height != Present->Height ||
        Control->BytesPerPixel != sizeof(ULONG) ||
        Control->Pitch != Present->Width * sizeof(ULONG))
    {
        Status = STATUS_INVALID_PARAMETER;
        goto Cleanup;
    }

    Pixels = ExAllocatePoolWithTag(NonPagedPool, PixelBytes, 'dXcS');
    if (!Pixels)
    {
        Status = STATUS_NO_MEMORY;
        goto Cleanup;
    }

    _SEH2_TRY
    {
        RtlCopyMemory(Pixels,
                      (const UCHAR *)Control + DXGKRNL_REDIRECTION_PIXEL_OFFSET,
                      PixelBytes);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = STATUS_ACCESS_VIOLATION;
    }
    _SEH2_END;

    if (NT_SUCCESS(Status))
        Status = DxgkIntWvPresentComposedScene(Pixels,
                                                Present->Width,
                                                Present->Height);

Cleanup:
    if (Control)
        ZwUnmapViewOfSection(NtCurrentProcess(), Control);
    if (Section)
        ZwClose(Section);
    if (Pixels)
        ExFreePoolWithTag(Pixels, 'dXcS');
    return Status;
}
