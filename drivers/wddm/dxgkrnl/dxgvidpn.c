/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The VidPn manager of dxgkrnl (Fase 5.1, R0)
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include "dxgkrnl.h"
#include <reactos/rddm/rddm_private.h>
#define NDEBUG
#include <debug.h>

/*
 * El gestor de VidPn: lo que en Windows vive dentro de dxgkrnl y que aqui
 * hace de puente entre el programa de usuario y el miniport.
 *
 * El kernel es el dueno de la topologia: sabe que fuentes tiene el adaptador,
 * quien es el propietario de cada una y que targets hay. Cuando la propiedad
 * de las fuentes cambia, el kernel decide la configuracion del VidPn (que
 * sources van a que targets, con que modo) y se la entrega al miniport en el
 * commit. El miniport la acepta solo si corresponde con su display.
 *
 * Display-only no hay compositor: la presentacion la hace el propio kernel
 * con el contenido de la fuente, que es lo que un DWM haria con la suya.
 */

/*
 * El estado del VidPn de un adaptador lo comparten varios procesos, asi que
 * las operaciones que lo tocan se serializan con el recurso del adaptador.
 * El recurso admite la toma recursiva del mismo hilo, asi que una operacion
 * que llama a otra no se bloquea a si misma.
 *
 * La toma del recurso de ReactOS avisa (y entra en el depurador) si se hace
 * por debajo de APC_LEVEL, asi que DxgIntLockAcquire sube a APC_LEVEL y
 * bloquea las APCs de kernel. Los DDIs del miniport se ejecutan, por tanto,
 * a APC_LEVEL: tienen que ser aptos para ese IRQL (el miniport de ReactOS
 * solo copia memoria y pide memoria del pool no paginado, que se puede pedir
 * a APC_LEVEL).
 */
/*
 * La toma del recurso del adaptador: el estado del VidPn lo comparten varios
 * procesos, asi que las operaciones que lo tocan se serializan aqui.
 */
VOID
DxgIntVidPnLockAcquire(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _Inout_ PDXGKRNL_LOCKSTATE LockState)
{
    DxgIntLockAcquire(&Adapter->Lock, LockState);
}

VOID
DxgIntVidPnLockRelease(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ PDXGKRNL_LOCKSTATE LockState)
{
    DxgIntLockRelease(&Adapter->Lock, LockState);
}

/*
 * La llamada de progreso de la presentacion: el miniport la invoca cuando ha
 * terminado de copiar los pixeles.
 */
static VOID
APIENTRY
DxgIntPresentProgress(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARGCB_PRESENT_DISPLAYONLY_PROGRESS *pArgs)
{
    if (!pArgs)
        return;

    DPRINT1("DxgKrnl: la presentacion del source %u termino con %u\n",
            pArgs->VidPnSourceId, (UINT)pArgs->ProgressId);
}

/*
 * DxgIntVidPnFindSource: la fuente del adaptador con ese identificador.
 */
PDXGKRNL_VIDPN_SOURCE
DxgIntVidPnFindSource(
    _In_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId)
{
    ULONG Index;

    if (!Adapter)
        return NULL;

    for (Index = 0; Index < DXGK_MAX_VIDPN_SOURCES; Index++)
    {
        if (Adapter->VidPn.Sources[Index].InUse &&
            Adapter->VidPn.Sources[Index].OwnerProcessId &&
            Adapter->VidPn.Sources[Index].OwnerType != D3DKMT_VIDPNSOURCEOWNER_UNOWNED &&
            Adapter->VidPn.PublishedConfig.Sources[Index].VidPnSourceId == SourceId)
        {
            return &Adapter->VidPn.Sources[Index];
        }
    }

    return NULL;
}

/*
 * DxgIntVidPnFreeBuffers: suelta los buffers de las fuentes. El llamante
 * tiene que tener el recurso del adaptador.
 */
static
VOID
DxgIntVidPnFreeBuffers(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter)
{
    ULONG Index;

    for (Index = 0; Index < DXGK_MAX_VIDPN_SOURCES; Index++)
    {
        PDXGKRNL_VIDPN_SOURCE Source = &Adapter->VidPn.Sources[Index];

        if (Source->SourceBuffer)
        {
            ExFreePoolWithTag(Source->SourceBuffer, 'sVdX');
            Source->SourceBuffer = NULL;
        }
        Source->SourceBufferSize = 0;
        Source->SourceBufferWidth = 0;
        Source->SourceBufferHeight = 0;
        Source->SourceBufferBitsPerPixel = 0;
    }
}

/*
 * DxgIntVidPnFreeSourceBuffers: suelta los buffers de las fuentes sin tocar
 * el resto del estado (se usa al descargar el driver).
 */
VOID
DxgIntVidPnFreeSourceBuffers(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter)
{
    DXGKRNL_LOCKSTATE LockState;

    if (!Adapter)
        return;

    DxgIntVidPnLockAcquire(Adapter, &LockState);
    DxgIntVidPnFreeBuffers(Adapter);
    DxgIntVidPnLockRelease(Adapter, &LockState);
}

/*
 * DxgIntVidPnReset: deja el estado del VidPn como estaba antes de que el
 * adaptador se usara, liberando los buffers de las fuentes.
 */
VOID
DxgIntVidPnReset(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter)
{
    DXGKRNL_LOCKSTATE LockState;

    if (!Adapter)
        return;

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    DxgIntVidPnFreeBuffers(Adapter);
    RtlZeroMemory(&Adapter->VidPn, sizeof(Adapter->VidPn));

    DxgIntVidPnLockRelease(Adapter, &LockState);
}

/*
 * DxgIntVidPnInitialize: pregunta al miniport cual es la configuracion de su
 * display (los targets y el modo de cada uno) y la deja preparada para que el
 * kernel pueda decidir el VidPn.
 */
NTSTATUS
DxgIntVidPnInitialize(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter)
{
    DXGKRNL_LOCKSTATE LockState;
    DXGKRNL_LOCKSTATE MiniportLockState;
    PDXGKRNL_FDO_EXTENSION Ext;
    DXGKARG_QUERYDISPLAYCONFIG QueryConfig;
    NTSTATUS Status;
    ULONG Index;

    if (!Adapter)
        return STATUS_INVALID_PARAMETER;

    if (DxgkMiniportIsWddm())
    {
        ULONG Width = 1024, Height = 768;

        DxgkIntWvGetActiveMode(&Width, &Height);
        DxgIntVidPnLockAcquire(Adapter, &LockState);

        RtlZeroMemory(&Adapter->VidPn.PublishedConfig, sizeof(Adapter->VidPn.PublishedConfig));
        Adapter->VidPn.PublishedConfig.SourceCount = 1;
        Adapter->VidPn.PublishedConfig.TargetCount = 1;
        Adapter->VidPn.PublishedConfig.Sources[0].VidPnSourceId = 0;
        Adapter->VidPn.PublishedConfig.Sources[0].Width = Width;
        Adapter->VidPn.PublishedConfig.Sources[0].Height = Height;
        Adapter->VidPn.PublishedConfig.Sources[0].BitsPerPixel = 32;
        Adapter->VidPn.PublishedConfig.Targets[0].VidPnTargetId = g_DxgkConnectedTarget ? g_DxgkConnectedTarget : 1;
        Adapter->VidPn.PublishedConfig.Targets[0].Width = Width;
        Adapter->VidPn.PublishedConfig.Targets[0].Height = Height;
        Adapter->VidPn.PublishedConfig.Targets[0].BitsPerPixel = 32;
        Adapter->VidPn.CommittedConfig = Adapter->VidPn.PublishedConfig;
        Adapter->VidPn.HasCommittedConfig = TRUE;
        Adapter->VidPn.CommitCount = 1;
        Adapter->VidPn.Sources[0].InUse = TRUE;

        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_SUCCESS;
    }

    if (!DxgkMiniportIsRddm() ||
        !g_MiniportInitData.DxgkDdiQueryDisplayConfig ||
        !g_DxgkrnlAdapterFdo)
    {
        return STATUS_DEVICE_NOT_CONNECTED;
    }

    /* El contexto del miniport no cambia: se comprueba antes de tomar el
     * recurso (tomarlo y salir sin soltarlo deja el adaptador bloqueado). */
    Ext = (PDXGKRNL_FDO_EXTENSION)g_DxgkrnlAdapterFdo->DeviceExtension;
    if (!Ext || !Ext->MiniportDeviceContext)
        return STATUS_DEVICE_NOT_CONNECTED;

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    RtlZeroMemory(&QueryConfig, sizeof(QueryConfig));

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &MiniportLockState);
    Status = g_MiniportInitData.DxgkDdiQueryDisplayConfig(Ext->MiniportDeviceContext,
                                                         &QueryConfig);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &MiniportLockState);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: el miniport no publico su display (0x%lx)\n", Status);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return Status;
    }

    if (QueryConfig.VidPnConfig.TargetCount == 0 ||
        QueryConfig.VidPnConfig.SourceCount == 0)
    {
        DPRINT1("DxgKrnl: el miniport publico un display sin sources ni targets\n");
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_UNSUCCESSFUL;
    }

    /*
     * Los recuentos vienen del miniport: si no caben en las tablas del
     * kernel, el resto del codigo se saldria de ellas.
     */
    if (QueryConfig.VidPnConfig.SourceCount > DXGK_MAX_VIDPN_SOURCES ||
        QueryConfig.VidPnConfig.TargetCount > DXGK_MAX_VIDPN_TARGETS ||
        QueryConfig.VidPnConfig.PathCount > DXGK_MAX_VIDPN_PATHS)
    {
        DPRINT1("DxgKrnl: el miniport publico %u sources, %u targets y %u paths\n",
                QueryConfig.VidPnConfig.SourceCount,
                QueryConfig.VidPnConfig.TargetCount,
                QueryConfig.VidPnConfig.PathCount);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_UNSUCCESSFUL;
    }

    /* El estado anterior (con sus buffers) se va con el nuevo. */
    DxgIntVidPnReset(Adapter);

    RtlCopyMemory(&Adapter->VidPn.PublishedConfig,
                  &QueryConfig.VidPnConfig,
                  sizeof(Adapter->VidPn.PublishedConfig));

    for (Index = 0; Index < DXGK_MAX_VIDPN_SOURCES; Index++)
    {
        if (Index < Adapter->VidPn.PublishedConfig.SourceCount)
            Adapter->VidPn.Sources[Index].InUse = TRUE;
    }

    DPRINT1("DxgKrnl: display del miniport: %u source(s), %u target(s), %ux%u\n",
            Adapter->VidPn.PublishedConfig.SourceCount,
            Adapter->VidPn.PublishedConfig.TargetCount,
            Adapter->VidPn.PublishedConfig.Targets[0].Width,
            Adapter->VidPn.PublishedConfig.Targets[0].Height);

    DxgIntVidPnLockRelease(Adapter, &LockState);

    return STATUS_SUCCESS;
}

/*
 * DxgIntVidPnCommit: decide la configuracion del VidPn y se la entrega al
 * miniport. La configuracion lleva solo las fuentes que tienen propietario,
 * cada una con un path al target del display.
 */
NTSTATUS
DxgIntVidPnCommit(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter)
{
    DXGKRNL_LOCKSTATE LockState;
    DXGKRNL_LOCKSTATE MiniportLockState;
    PDXGKRNL_FDO_EXTENSION Ext;
    DXGK_VIDPN_CONFIG Config;
    DXGKARG_COMMITVIDPN CommitArgs;
    NTSTATUS Status;
    ULONG Index;
    ULONG Other;

    if (!Adapter)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsRddm() ||
        !g_MiniportInitData.DxgkDdiCommitVidPn ||
        !g_DxgkrnlAdapterFdo)
    {
        return STATUS_DEVICE_NOT_CONNECTED;
    }

    /* El contexto del miniport no cambia: se comprueba antes de tomar el
     * recurso (tomarlo y salir sin soltarlo deja el adaptador bloqueado). */
    Ext = (PDXGKRNL_FDO_EXTENSION)g_DxgkrnlAdapterFdo->DeviceExtension;
    if (!Ext || !Ext->MiniportDeviceContext)
        return STATUS_DEVICE_NOT_CONNECTED;

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    RtlZeroMemory(&Config, sizeof(Config));

    /* Los targets son los que publica el miniport. */
    Config.TargetCount = Adapter->VidPn.PublishedConfig.TargetCount;
    if (Config.TargetCount > DXGK_MAX_VIDPN_TARGETS)
        Config.TargetCount = DXGK_MAX_VIDPN_TARGETS;

    for (Index = 0; Index < Config.TargetCount; Index++)
    {
        Config.Targets[Index] = Adapter->VidPn.PublishedConfig.Targets[Index];
    }

    /* Las fuentes son las que tienen propietario. */
    for (Index = 0; Index < DXGK_MAX_VIDPN_SOURCES; Index++)
    {
        PDXGKRNL_VIDPN_SOURCE Source = &Adapter->VidPn.Sources[Index];

        if (!Source->InUse || !Source->OwnerProcessId ||
            Source->OwnerType == D3DKMT_VIDPNSOURCEOWNER_UNOWNED)
        {
            continue;
        }

        if (Config.SourceCount >= DXGK_MAX_VIDPN_SOURCES)
            break;

        Config.Sources[Config.SourceCount] =
            Adapter->VidPn.PublishedConfig.Sources[Index];
        Config.SourceCount++;
    }

    /* Cada source va a cada target: display-only no tiene escalado. */
    for (Index = 0; Index < Config.SourceCount; Index++)
    {
        if (Config.PathCount >= DXGK_MAX_VIDPN_PATHS)
            break;

        for (Other = 0; Other < Config.TargetCount; Other++)
        {
            if (Config.PathCount >= DXGK_MAX_VIDPN_PATHS)
                break;

            Config.Paths[Config.PathCount].VidPnSourceId =
                Config.Sources[Index].VidPnSourceId;
            Config.Paths[Config.PathCount].VidPnTargetId =
                Config.Targets[Other].VidPnTargetId;
            Config.PathCount++;
        }
    }

    RtlZeroMemory(&CommitArgs, sizeof(CommitArgs));
    /* El handle del VidPn nunca es NULL (ese valor esta reservado) y no se
     * repite: lleva su propio contador, que no se reinicia con el estado. */
    Adapter->FunctionalVidPn++;
    CommitArgs.hFunctionalVidPn = (D3DKMDT_HVIDPN)(ULONG_PTR)Adapter->FunctionalVidPn;
    CommitArgs.AffectedVidPnSourceId = Config.SourceCount ? Config.Sources[0].VidPnSourceId : 0;
    CommitArgs.Flags.Value = 0;
    CommitArgs.hPrimaryAllocation = NULL;
    CommitArgs.MonitorConnectivityChecks = D3DKMDT_MCC_IGNORE;
    CommitArgs.VidPnConfig = Config;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &MiniportLockState);
    Status = g_MiniportInitData.DxgkDdiCommitVidPn(Ext->MiniportDeviceContext,
                                                    &CommitArgs);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &MiniportLockState);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: el miniport rechazo el commit (0x%lx)\n", Status);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return Status;
    }

    RtlCopyMemory(&Adapter->VidPn.CommittedConfig,
                  &Config,
                  sizeof(Adapter->VidPn.CommittedConfig));
    Adapter->VidPn.HasCommittedConfig = TRUE;
    Adapter->VidPn.CommitCount++;

    DPRINT1("DxgKrnl: commit %u: %u source(s), %u target(s), %u path(s)\n",
            Adapter->VidPn.CommitCount,
            Config.SourceCount, Config.TargetCount, Config.PathCount);

    DxgIntVidPnLockRelease(Adapter, &LockState);

    return STATUS_SUCCESS;
}

/*
 * DxgIntVidPnAllocateSource: el buffer con el contenido de la fuente. Se pide
 * la primera vez que la fuente se presenta y se rellena con un patron que
 * depende de la posicion, para que la copia se pueda comprobar.
 */
static NTSTATUS
DxgIntVidPnAllocateSource(
    _Inout_ PDXGKRNL_VIDPN_SOURCE Source,
    _In_ const DXGK_VIDPN_SOURCE *Description)
{
    ULONG Size;
    ULONG X, Y;
    PULONG Pixels;

    if (!Description->Width || !Description->Height ||
        Description->BitsPerPixel != 32)
    {
        return STATUS_UNSUCCESSFUL;
    }

    /*
     * El buffer vale para la geometria con la que se pidio: si el modo ha
     * cambiado, el buffer viejo es mas pequeno (o de otra forma) y hay que
     * pedirlo de nuevo.
     */
    if (Source->SourceBuffer &&
        Source->SourceBufferWidth == Description->Width &&
        Source->SourceBufferHeight == Description->Height &&
        Source->SourceBufferBitsPerPixel == Description->BitsPerPixel)
    {
        return STATUS_SUCCESS;
    }

    if (Source->SourceBuffer)
    {
        ExFreePoolWithTag(Source->SourceBuffer, 'sVdX');
        Source->SourceBuffer = NULL;
        Source->SourceBufferSize = 0;
    }

    /* El modo lo publica el miniport: un tamaño absurdo no se sanea, se rechaza. */
    if (Description->Width > DXGK_VIDPN_MAX_WIDTH ||
        Description->Height > DXGK_VIDPN_MAX_HEIGHT)
    {
        return STATUS_UNSUCCESSFUL;
    }

    Size = Description->Width * Description->Height * (Description->BitsPerPixel / 8);

    Source->SourceBuffer = ExAllocatePoolWithTag(NonPagedPool, Size, 'sVdX');
    if (!Source->SourceBuffer)
        return STATUS_INSUFFICIENT_RESOURCES;

    Source->SourceBufferSize = Size;
    Source->SourceBufferWidth = Description->Width;
    Source->SourceBufferHeight = Description->Height;
    Source->SourceBufferBitsPerPixel = Description->BitsPerPixel;

    Pixels = (PULONG)Source->SourceBuffer;
    for (Y = 0; Y < Description->Height; Y++)
    {
        for (X = 0; X < Description->Width; X++)
        {
            Pixels[Y * Description->Width + X] =
                0xff000000 | ((X & 0xff) << 16) | ((Y & 0xff) << 8) | (X & 0xff);
        }
    }

    return STATUS_SUCCESS;
}

/*
 * DxgIntVidPnPresent: presenta el contenido de la fuente al miniport. El
 * miniport copia los pixeles a su display y avisa con la llamada de progreso.
 */
NTSTATUS
DxgIntVidPnPresent(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId)
{
    DXGKRNL_LOCKSTATE LockState;
    DXGKRNL_LOCKSTATE MiniportLockState;
    PDXGKRNL_FDO_EXTENSION Ext;
    PDXGKRNL_VIDPN_SOURCE Source;
    const DXGK_VIDPN_SOURCE *Description = NULL;
    DXGKARG_PRESENT_DISPLAYONLY PresentArgs;
    RECT DirtyRect;
    NTSTATUS Status;
    ULONG Index;

    if (!Adapter)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsRddm() ||
        !g_MiniportInitData.DxgkDdiPresentDisplayOnly ||
        !g_DxgkrnlAdapterFdo)
    {
        return STATUS_DEVICE_NOT_CONNECTED;
    }

    /* El contexto del miniport no cambia: se comprueba antes de tomar el
     * recurso (tomarlo y salir sin soltarlo deja el adaptador bloqueado). */
    Ext = (PDXGKRNL_FDO_EXTENSION)g_DxgkrnlAdapterFdo->DeviceExtension;
    if (!Ext || !Ext->MiniportDeviceContext)
        return STATUS_DEVICE_NOT_CONNECTED;

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    if (!Adapter->VidPn.HasCommittedConfig)
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_DEVICE_NOT_READY;
    }

    Source = DxgIntVidPnFindSource(Adapter, SourceId);
    if (!Source)
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_PARAMETER;
    }

    /*
     * Solo quien tiene la propiedad de la fuente puede presentarla: si otro
     * proceso la tiene en exclusiva, presentarla seria saltarse la
     * propiedad (que es justo lo que el camino de ownership comprueba).
     */
    if (Source->OwnerProcessId != PsGetCurrentProcessId())
    {
        DPRINT1("DxgKrnl: presentacion del source %u sin ser su propietario\n", SourceId);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_ACCESS_DENIED;
    }

    for (Index = 0; Index < Adapter->VidPn.CommittedConfig.SourceCount; Index++)
    {
        if (Adapter->VidPn.CommittedConfig.Sources[Index].VidPnSourceId == SourceId)
        {
            Description = &Adapter->VidPn.CommittedConfig.Sources[Index];
            break;
        }
    }

    if (!Description)
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_PARAMETER;
    }

    Status = DxgIntVidPnAllocateSource(Source, Description);
    if (!NT_SUCCESS(Status))
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return Status;
    }

    RtlZeroMemory(&PresentArgs, sizeof(PresentArgs));
    PresentArgs.VidPnSourceId = SourceId;
    PresentArgs.pSource = Source->SourceBuffer;
    PresentArgs.BytesPerPixel = Description->BitsPerPixel / 8;
    PresentArgs.Pitch = (LONG)(Description->Width * (Description->BitsPerPixel / 8));
    PresentArgs.Flags.Value = 0;
    PresentArgs.NumMoves = 0;
    PresentArgs.NumDirtyRects = 1;
    PresentArgs.pDirtyRect = &DirtyRect;
    PresentArgs.pfnPresentDisplayOnlyProgress = DxgIntPresentProgress;

    DirtyRect.left = 0;
    DirtyRect.top = 0;
    DirtyRect.right = (LONG)Description->Width;
    DirtyRect.bottom = (LONG)Description->Height;

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &MiniportLockState);
    Status = g_MiniportInitData.DxgkDdiPresentDisplayOnly(Ext->MiniportDeviceContext,
                                                          &PresentArgs);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &MiniportLockState);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: el miniport rechazo la presentacion (0x%lx)\n", Status);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return Status;
    }

    DPRINT1("DxgKrnl: presentacion del source %u entregada al miniport\n", SourceId);

    DxgIntVidPnLockRelease(Adapter, &LockState);

    return STATUS_SUCCESS;
}

/*
 * DxgIntVidPnSetSourceOwner: la propiedad de las fuentes cambia. Con la
 * propiedad lista, el kernel commitea el VidPn y presenta la fuente.
 */
NTSTATUS
DxgIntVidPnSetSourceOwner(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ D3DKMT_HANDLE hDevice,
    _In_ const D3DKMT_VIDPNSOURCEOWNER_TYPE *Types,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID *SourceIds,
    _In_ ULONG SourceCount)
{
    DXGKRNL_LOCKSTATE LockState;
    HANDLE CompositorProcessId;
    NTSTATUS Status;
    ULONG Index;
    BOOLEAN ScreenLost = FALSE;
    BOOLEAN ScreenGained = FALSE;

    if (!Adapter)
        return STATUS_INVALID_PARAMETER;

    if (SourceCount > DXGK_MAX_VIDPN_SOURCES)
        return STATUS_INVALID_PARAMETER;

    if (SourceCount && (!Types || !SourceIds))
        return STATUS_INVALID_PARAMETER;

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    /*
     * El compositor (el DWM) es el dueno de la pantalla del escritorio: el
     * proceso que lo es, para saber si una fuente se puede ceder (R5).
     */
    CompositorProcessId = DxgIntCompositorGetProcessId();

    /* Los identificadores tienen que ser de este adaptador. */
    for (Index = 0; Index < SourceCount; Index++)
    {
        BOOLEAN Found = FALSE;
        ULONG Other;

        if (Types[Index] != D3DKMT_VIDPNSOURCEOWNER_SHARED &&
            Types[Index] != D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE)
        {
            DPRINT1("DxgKrnl: tipo de propietario %u desconocido\n", Types[Index]);
            DxgIntVidPnLockRelease(Adapter, &LockState);
            return STATUS_INVALID_PARAMETER;
        }

        for (Other = 0; Other < Adapter->VidPn.PublishedConfig.SourceCount; Other++)
        {
            if (Adapter->VidPn.PublishedConfig.Sources[Other].VidPnSourceId ==
                SourceIds[Index])
            {
                Found = TRUE;
                break;
            }
        }

        if (!Found)
        {
            DPRINT1("DxgKrnl: el source %u no existe en el adaptador\n", SourceIds[Index]);
            DxgIntVidPnLockRelease(Adapter, &LockState);
            return STATUS_INVALID_PARAMETER;
        }
    }

    /* Sin sources se suelta la propiedad de todas las del device. */
    for (Index = 0; Index < DXGK_MAX_VIDPN_SOURCES; Index++)
    {
        PDXGKRNL_VIDPN_SOURCE Source = &Adapter->VidPn.Sources[Index];

        if (!Source->InUse)
            continue;

        if (SourceCount)
        {
            ULONG Other;

            for (Other = 0; Other < SourceCount; Other++)
            {
                if (Adapter->VidPn.PublishedConfig.Sources[Index].VidPnSourceId !=
                    SourceIds[Other])
                {
                    continue;
                }

                /*
                 * Una fuente en exclusiva de otro proceso no se puede tomar:
                 * ese es el sentido de "exclusiva".
                 *
                 * La excepcion es el compositor (el DWM): el kernel hace el
                 * handover de la pantalla (D59), le cede la fuente y le avisa
                 * de que la ha perdido (el aviso es informativo, D60).
                 */
                if (Source->OwnerType == D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE &&
                    Source->OwnerProcessId &&
                    Source->OwnerProcessId != PsGetCurrentProcessId())
                {
                    if (DxgIntCompositorIsOwner(Source->OwnerProcessId))
                    {
                        DPRINT1("DxgKrnl: el compositor cede el source %u al proceso %p\n",
                                SourceIds[Other], PsGetCurrentProcessId());
                        ScreenLost = TRUE;
                    }
                    else
                    {
                        DPRINT1("DxgKrnl: el source %u es exclusivo de otro proceso\n",
                                SourceIds[Other]);
                        DxgIntVidPnLockRelease(Adapter, &LockState);
                        return STATUS_ACCESS_DENIED;
                    }
                }

                Source->OwnerProcessId = PsGetCurrentProcessId();
                Source->hDevice = hDevice;
                Source->OwnerType = Types[Other];
                break;
            }
        }
        else if (Source->hDevice == hDevice)
        {
            Source->OwnerProcessId = NULL;
            Source->hDevice = 0;
            Source->OwnerType = D3DKMT_VIDPNSOURCEOWNER_UNOWNED;

            /*
             * La pantalla vuelve al escritorio (R5): la fuente la recupera el
             * compositor, que es su dueno, y se le avisa de ello.
             */
            if (CompositorProcessId)
            {
                Source->OwnerProcessId = CompositorProcessId;
                Source->OwnerType = D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE;
                ScreenGained = TRUE;
            }
        }
    }

    Status = DxgIntVidPnCommit(Adapter);
    if (!NT_SUCCESS(Status))
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return Status;
    }

    /* Los avisos del handover de la pantalla (R5). */
    if (ScreenLost)
        DxgIntCompositorNotifyScreenLost();

    if (ScreenGained)
        DxgIntCompositorNotifyScreenGained();

    /* Con el VidPn commiteado, la fuente se presenta. */
    if (SourceCount)
    {
        Status = DxgIntVidPnPresent(Adapter, SourceIds[0]);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: la presentacion inicial fallo (0x%lx)\n", Status);
            DxgIntVidPnLockRelease(Adapter, &LockState);
            return Status;
        }
    }

    DxgIntVidPnLockRelease(Adapter, &LockState);

    return STATUS_SUCCESS;
}

/*
 * DxgIntVidPnReleaseProcessSourceOwners: un proceso suelta las fuentes que
 * tenia y el kernel vuelve a commitear el VidPn.
 */
NTSTATUS
DxgIntVidPnReleaseProcessSourceOwners(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ HANDLE Process)
{
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG Index;
    BOOLEAN Released = FALSE;

    if (!Adapter)
        return STATUS_INVALID_PARAMETER;

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    for (Index = 0; Index < DXGK_MAX_VIDPN_SOURCES; Index++)
    {
        PDXGKRNL_VIDPN_SOURCE Source = &Adapter->VidPn.Sources[Index];

        if (!Source->InUse || !Source->OwnerProcessId)
            continue;

        if (Source->OwnerProcessId != Process)
            continue;

        Source->OwnerProcessId = NULL;
        Source->hDevice = 0;
        Source->OwnerType = D3DKMT_VIDPNSOURCEOWNER_UNOWNED;
        /* El buffer de la fuente es de quien la posee: al soltar la
         * propiedad se suelta (si no, se queda retenido hasta que se cierra
         * el adaptador). */
        if (Source->SourceBuffer)
        {
            ExFreePoolWithTag(Source->SourceBuffer, 'sVdX');
            Source->SourceBuffer = NULL;
        }
        Source->SourceBufferSize = 0;
        Source->SourceBufferWidth = 0;
        Source->SourceBufferHeight = 0;
        Source->SourceBufferBitsPerPixel = 0;
        Released = TRUE;
    }

    if (!Released)
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_SUCCESS;
    }

    Status = DxgIntVidPnCommit(Adapter);

    DxgIntVidPnLockRelease(Adapter, &LockState);

    if (!NT_SUCCESS(Status))
        return Status;

    return STATUS_SUCCESS;
}
