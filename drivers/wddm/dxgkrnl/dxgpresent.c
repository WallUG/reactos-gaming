/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The present path of dxgkrnl with a buffer model (R4a)
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include "dxgkrnl.h"
#include <reactos/rddm/rddm_private.h>
#define NDEBUG
#include <debug.h>

/*
 * El path de presentacion con modelo de buffers (R4a).
 *
 * El camino legacy (DxgIntVidPnPresent, en dxgvidpn.c) copia los pixeles de
 * la fuente al framebuffer del miniport: es el camino de display-only sin
 * compositor. Este es el camino que usara un DWM: el kernel **no** copia nada,
 * le entrega al miniport la **superficie** (la memoria con el contenido ya
 * compuesto) **por referencia**, con su geometria y los rectangulos de la
 * presentacion.
 *
 * El miniport no escanea la superficie: es memoria del usuario y tocarla en
 * modo kernel seria un fallo. Lo que hace es registrarla, que es lo que
 * permite observar (desde user mode) que la llamada llego con la superficie y
 * los rectangulos correctos. El escaneo de verdad es trabajo del compositor
 * (E6.11).
 */

/*
 * DxgIntRectIsInside: el rectangulo esta dentro del rectangulo mayor, y no
 * esta vacio.
 */
static BOOLEAN
DxgIntRectIsInside(
    _In_ const RECT *Rect,
    _In_ LONG Width,
    _In_ LONG Height)
{
    if (!Rect)
        return FALSE;

    if (Rect->left < 0 || Rect->top < 0)
        return FALSE;

    if (Rect->right > Width || Rect->bottom > Height)
        return FALSE;

    if (Rect->right <= Rect->left || Rect->bottom <= Rect->top)
        return FALSE;

    return TRUE;
}

/*
 * DxgIntPresentSurface: la presentacion de una superficie.
 *
 * La superficie es la allocation que el compositor compone (hSource). El
 * kernel comprueba que es de este device y de este proceso, que su tamano
 * vale para el modo de la fuente y que los rectangulos estan dentro, y
 * entrega todo eso al miniport sin copiar los pixeles.
 */
NTSTATUS
DxgIntPresentSurface(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ D3DKMT_HANDLE hDevice,
    _In_ const D3DKMT_PRESENT *pPresent)
{
    DXGKRNL_LOCKSTATE LockState;
    DXGKRNL_LOCKSTATE MiniportLockState;
    PDXGKRNL_FDO_EXTENSION Ext;
    PDXGKRNL_ALLOCATION_ENTRY Allocation;
    PDXGKRNL_VIDPN_SOURCE Source;
    const DXGK_VIDPN_SOURCE *Description = NULL;
    const DXGK_VIDPN_TARGET *Target = NULL;
    DXGKARG_PRESENT_SURFACE PresentArgs;
    RECT SourceRect;
    RECT TargetRect;
    NTSTATUS Status;
    ULONG Index;
    ULONG BytesPerPixel;
    SIZE_T SurfaceSize;

    if (!Adapter || !pPresent)
        return STATUS_INVALID_PARAMETER;

    /*
     * El miniport que no tiene el DDI de las superficies no puede recibir
     * este camino: la respuesta honesta es que no lo soporta, no fingir que
     * la presentacion se ha hecho.
     */
    if (!DxgkMiniportIsRddm() || !g_MiniportInitData.DxgkDdiPresentSurface)
        return STATUS_NOT_SUPPORTED;

    if (!DxgkMiniportIsRddm() || !g_DxgkrnlAdapterFdo)
        return STATUS_DEVICE_NOT_CONNECTED;

    /* El contexto del miniport no cambia: se comprueba antes de tomar el
     * recurso (tomarlo y salir sin soltarlo deja el adaptador bloqueado). */
    Ext = (PDXGKRNL_FDO_EXTENSION)g_DxgkrnlAdapterFdo->DeviceExtension;
    if (!Ext || !Ext->MiniportDeviceContext)
        return STATUS_DEVICE_NOT_CONNECTED;

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    /* Sin VidPn commiteado no hay modo con el que validar la superficie. */
    if (!Adapter->VidPn.HasCommittedConfig)
    {
        DPRINT1("DxgKrnl: presentacion de una superficie sin VidPn commiteado\n");
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_DEVICE_NOT_READY;
    }

    /* La fuente que se presenta: la que el compositor posee. */
    Source = DxgIntVidPnFindSource(Adapter, pPresent->VidPnSourceId);
    if (!Source)
    {
        DPRINT1("DxgKrnl: presentacion del source %u, que no existe\n",
                pPresent->VidPnSourceId);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_PARAMETER;
    }

    /* Solo quien tiene la propiedad de la fuente puede presentarla. */
    if (Source->OwnerProcessId != PsGetCurrentProcessId() ||
        Source->hDevice != hDevice)
    {
        DPRINT1("DxgKrnl: presentacion del source %u sin ser su propietario\n",
                pPresent->VidPnSourceId);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_ACCESS_DENIED;
    }

    /* La superficie: la allocation que hay que presentar. */
    Allocation = DxgIntAllocationFind(pPresent->hSource);
    if (!Allocation ||
        Allocation->hDevice != hDevice ||
        Allocation->OwnerProcessId != PsGetCurrentProcessId())
    {
        DPRINT1("DxgKrnl: presentacion de la superficie %u, que no es de este device\n",
                pPresent->hSource);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_HANDLE;
    }

    if (!Allocation->pMemory)
    {
        DPRINT1("DxgKrnl: presentacion de la superficie %u, que no tiene memoria\n",
                pPresent->hSource);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_PARAMETER;
    }

    /* El modo de la fuente y el del target, del VidPn commiteado. */
    for (Index = 0; Index < Adapter->VidPn.CommittedConfig.SourceCount; Index++)
    {
        if (Adapter->VidPn.CommittedConfig.Sources[Index].VidPnSourceId ==
            pPresent->VidPnSourceId)
        {
            Description = &Adapter->VidPn.CommittedConfig.Sources[Index];
            break;
        }
    }

    for (Index = 0; Index < Adapter->VidPn.CommittedConfig.TargetCount; Index++)
    {
        Target = &Adapter->VidPn.CommittedConfig.Targets[Index];
        break;
    }

    if (!Description || !Target)
    {
        DPRINT1("DxgKrnl: presentacion de una superficie sin source ni target\n");
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_PARAMETER;
    }

    BytesPerPixel = Description->BitsPerPixel / 8;
    if (!BytesPerPixel)
    {
        DPRINT1("DxgKrnl: el source %u no tiene bytes por pixel\n",
                pPresent->VidPnSourceId);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_UNSUCCESSFUL;
    }

    /* La superficie tiene que caber en el modo de la fuente. */
    SurfaceSize = (SIZE_T)Description->Width * Description->Height * BytesPerPixel;
    if (Allocation->Size < SurfaceSize)
    {
        DPRINT1("DxgKrnl: la superficie %u es de %u bytes y el modo pide %u\n",
                pPresent->hSource, (ULONG)Allocation->Size, (ULONG)SurfaceSize);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_PARAMETER;
    }

    /* Los rectangulos: los que pidio el llamador o los completos. */
    if (pPresent->Flags.SrcRectValid)
    {
        SourceRect = pPresent->SrcRect;
    }
    else
    {
        RtlZeroMemory(&SourceRect, sizeof(SourceRect));
        SourceRect.right = (LONG)Description->Width;
        SourceRect.bottom = (LONG)Description->Height;
    }

    if (pPresent->Flags.DstRectValid)
    {
        TargetRect = pPresent->DstRect;
    }
    else
    {
        RtlZeroMemory(&TargetRect, sizeof(TargetRect));
        TargetRect.right = (LONG)Target->Width;
        TargetRect.bottom = (LONG)Target->Height;
    }

    if (!DxgIntRectIsInside(&SourceRect, (LONG)Description->Width, (LONG)Description->Height))
    {
        DPRINT1("DxgKrnl: el rectangulo de origen (%ld,%ld)-(%ld,%ld) se sale de %ux%u\n",
                SourceRect.left, SourceRect.top, SourceRect.right, SourceRect.bottom,
                Description->Width, Description->Height);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_PARAMETER;
    }

    if (!DxgIntRectIsInside(&TargetRect, (LONG)Target->Width, (LONG)Target->Height))
    {
        DPRINT1("DxgKrnl: el rectangulo de destino (%ld,%ld)-(%ld,%ld) se sale de %ux%u\n",
                TargetRect.left, TargetRect.top, TargetRect.right, TargetRect.bottom,
                Target->Width, Target->Height);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_PARAMETER;
    }

    RtlZeroMemory(&PresentArgs, sizeof(PresentArgs));
    PresentArgs.VidPnSourceId = pPresent->VidPnSourceId;
    PresentArgs.pSurface = Allocation->pMemory;
    PresentArgs.Width = Description->Width;
    PresentArgs.Height = Description->Height;
    PresentArgs.BytesPerPixel = BytesPerPixel;
    PresentArgs.Pitch = (LONG)(Description->Width * BytesPerPixel);
    PresentArgs.SourceRect = SourceRect;
    PresentArgs.TargetRect = TargetRect;

    /*
     * El handover con el compositor (R4b): si hay un compositor registrado, el
     * frame le llega y la presentacion vuelve ya compuesta. El kernel no
     * copia ningun pixel: la superficie que el miniport recibe es la misma
     * que el compositor ha compuesto. Sin compositor, el camino es el de
     * siempre (el de R4a).
     */
    if (DxgIntCompositorIsRegistered())
    {
        Status = DxgIntCompositorHandover(DXGKRNL_COMPOSITOR_TIMEOUT, NULL);
        if (Status == STATUS_NOT_FOUND)
        {
            /* El compositor se fue entre medias: se sigue sin el. */
            DPRINT1("DxgKrnl: el compositor se desregistro durante la presentacion\n");
        }
        else if (Status != STATUS_SUCCESS)
        {
            DPRINT1("DxgKrnl: el handover con el compositor fallo (0x%lx)\n", Status);
            DxgIntVidPnLockRelease(Adapter, &LockState);
            return Status;
        }
    }

    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &MiniportLockState);
    Status = g_MiniportInitData.DxgkDdiPresentSurface(Ext->MiniportDeviceContext,
                                                       &PresentArgs);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &MiniportLockState);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: el miniport rechazo la superficie (0x%lx)\n", Status);
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return Status;
    }

    DPRINT1("DxgKrnl: superficie %p (%ux%u) del source %u entregada al miniport\n",
            PresentArgs.pSurface, PresentArgs.Width, PresentArgs.Height,
            PresentArgs.VidPnSourceId);

    DxgIntVidPnLockRelease(Adapter, &LockState);

    return STATUS_SUCCESS;
}

/*
 * DxgIntVidPnInvalidate: el VidPn activo se invalida. El kernel vuelve a
 * commitearlo para que el miniport vea la configuracion que hay ahora.
 */
NTSTATUS
DxgIntVidPnInvalidate(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter)
{
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (!Adapter)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsRddm() ||
        !g_MiniportInitData.DxgkDdiCommitVidPn ||
        !g_DxgkrnlAdapterFdo)
    {
        return STATUS_DEVICE_NOT_CONNECTED;
    }

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    if (!Adapter->VidPn.HasCommittedConfig)
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_DEVICE_NOT_READY;
    }

    Status = DxgIntVidPnCommit(Adapter);

    DxgIntVidPnLockRelease(Adapter, &LockState);

    return Status;
}
