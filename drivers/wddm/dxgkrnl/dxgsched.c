/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The GPU scheduler of dxgkrnl (R3)
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include "dxgkrnl.h"
#define NDEBUG
#include <debug.h>

/*
 * El planificador de la GPU (R3).
 *
 * La GPU es un recurso que solo un contexto puede tener a la vez. Cada
 * contexto tiene una cola de envios y una prioridad de scheduling (la de las
 * clases del SDK, D3DKMT_SCHEDULINGPRIORITYCLASS: seis valores, y el numero
 * mas alto es el mas importante).
 *
 * La regla del arbitraje:
 *
 * - un envio a un contexto con MAS prioridad que el que tiene la GPU lo
 *   expulsa (preempcion) y se sirve en el acto;
 * - un envio a un contexto con la misma o menos prioridad espera en la cola
 *   de su contexto;
 * - DxgIntWaitForIdle() drena las colas: sirve el trabajo pendiente por orden
 *   de prioridad y, a igualdad, por antiguedad del envio mas viejo y luego
 *   por handle.
 *
 * No hay GPU en este camino, asi que "servir" un envio es contabilidad del
 * planificador (el contador de envios y el de ejecuciones): ejecutar los
 * comandos es trabajo del path de hardware.
 */

KSPIN_LOCK g_DxgkrnlSchedLock;

/*
 * La tabla de contextos (ver dxgkrnl.h).
 */
DXGKRNL_CONTEXT_ENTRY DxgContexts[DXGKRNL_MAX_CONTEXTS];

/*
 * Los contadores globales: el orden de los envios y el orden de las
 * ejecuciones. Son globales (no por adaptador) para que el log diga el orden
 * real de todo el planificador.
 */
static ULONG g_DxgkrnlPacketSequence;
static ULONG g_DxgkrnlExecutionCounter;

/*
 * La prioridad tiene que ser una de las clases del SDK.
 */
#define DXGKRNL_MIN_CONTEXT_PRIORITY D3DKMT_SCHEDULINGPRIORITYCLASS_IDLE
#define DXGKRNL_MAX_CONTEXT_PRIORITY D3DKMT_SCHEDULINGPRIORITYCLASS_REALTIME

/*
 * DxgIntContextFind: la entrada de la tabla de un handle, o NULL cuando el
 * handle no es uno nuestro.
 */
static
PDXGKRNL_CONTEXT_ENTRY
DxgIntContextFind(
    _In_ D3DKMT_HANDLE hContext)
{
    PDXGKRNL_CONTEXT_ENTRY Context;
    ULONG Index;

    if ((hContext & 0xffff0000) != DXGKRNL_CONTEXT_HANDLE_TAG)
        return NULL;

    Index = (hContext & 0x0000ffff) - 1;
    if (Index >= DXGKRNL_MAX_CONTEXTS)
        return NULL;

    Context = &DxgContexts[Index];
    if (!Context->InUse)
        return NULL;

    return Context;
}

/*
 * DxgIntCreateContext: el contexto de un device.
 *
 * El contexto es un objeto del kernel con un handle tokenizado, como el del
 * adaptador, el del device, el del objeto de sincronizacion y el de la
 * allocation: el llamante no puede usar ni cerrar nada que no sea un contexto
 * de este driver.
 */
NTSTATUS
DxgIntCreateContext(
    _Inout_ D3DKMT_CREATECONTEXT *pCreateContext)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_CONTEXT_ENTRY Context;
    ULONG Index;
    KIRQL OldIrql;

    if (!pCreateContext)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pCreateContext->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    for (Index = 0; Index < DXGKRNL_MAX_CONTEXTS; Index++)
    {
        Context = &DxgContexts[Index];

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);

        if (Context->InUse)
        {
            KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);
            continue;
        }

        Context->InUse = TRUE;
        Context->hContext = DXGKRNL_CONTEXT_HANDLE_TAG | (Index + 1);
        Context->hAdapter = Device->hAdapter;
        Context->hDevice = pCreateContext->hDevice;
        Context->OwnerProcessId = PsGetCurrentProcessId();
        Context->Priority = D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL;
        Context->PendingPackets = 0;
        Context->OldestPendingSequence = 0;
        Context->SubmittedPackets = 0;
        Context->ExecutedPackets = 0;
        Context->MiniportContext = NULL;
        Context->MiniportDeviceHandle = NULL;
        Context->NodeOrdinal = pCreateContext->NodeOrdinal;
        Context->EngineAffinity = pCreateContext->EngineAffinity;
        Context->DmaBufferSize = 0;
        Context->DmaBufferSegmentSet = 0;
        Context->DmaBufferPrivateDataSize = 0;
        Context->AllocationListSize = 0;
        Context->PatchLocationListSize = 0;
        Context->UserCommandBuffer = NULL;
        Context->UserAllocationList = NULL;
        Context->UserPatchLocationList = NULL;
        Context->DmaBufferKernel = NULL;
        Context->DmaPrivateKernel = NULL;
        Context->DmaBufferMdl = NULL;
        Context->DmaBufferApertureOffset = 0;
        RtlZeroMemory(Context->DmaBuffers, sizeof(Context->DmaBuffers));
        DxgkDmaRingInitialize(&Context->DmaRing);
        Context->LastSubmittedFence = 0;
        Context->WaitForCompletion = FALSE;

        KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);

        pCreateContext->hContext = Context->hContext;
        pCreateContext->pCommandBuffer = NULL;
        pCreateContext->CommandBufferSize = 0;
        pCreateContext->pAllocationList = NULL;
        pCreateContext->AllocationListSize = 0;
        pCreateContext->pPatchLocationList = NULL;
        pCreateContext->PatchLocationListSize = 0;
        pCreateContext->CommandBuffer = 0;

        if (DxgkMiniportIsWddm())
        {
            NTSTATUS Status = DxgWddmCreateContext(Device, Context, pCreateContext);
            if (!NT_SUCCESS(Status))
            {
                KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
                KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);
                Context->InUse = FALSE;
                KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);
                return Status;
            }
        }

        return STATUS_SUCCESS;
    }

    return STATUS_INSUFFICIENT_RESOURCES;
}

static
NTSTATUS
DxgIntWaitContextIdle(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context)
{
    NTSTATUS Status;

    if (!Context->LastSubmittedFence)
        return STATUS_SUCCESS;

    Status = DxgkIntWaitForFence(Context->NodeOrdinal,
                                 Context->LastSubmittedFence, 2000);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: DestroyContext h=0x%lx fence=%lu no completo: 0x%lx\n",
                (ULONG)Context->hContext, Context->LastSubmittedFence,
                (ULONG)Status);
    }
    return Status;
}

/*
 * DxgIntDestroyContext: el contexto se va solo cuando su trabajo termino.
 */
NTSTATUS
DxgIntDestroyContext(
    _In_ const D3DKMT_DESTROYCONTEXT *pDestroyContext)
{
    PDXGKRNL_CONTEXT_ENTRY Context;
    PDXGKRNL_ADAPTER_ENTRY Adapter;
    KIRQL OldIrql;

    if (!pDestroyContext)
        return STATUS_INVALID_PARAMETER;

    Context = DxgIntContextFind(pDestroyContext->hContext);
    if (!Context)
        return STATUS_INVALID_HANDLE;

    if (Context->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    {
        NTSTATUS WaitStatus = DxgIntWaitContextIdle(Context);
        if (!NT_SUCCESS(WaitStatus))
            return WaitStatus;
    }

    DxgkIntWvReleaseApplicationContext(pDestroyContext->hContext);
    Adapter = DxgIntFindAdapter(Context->hAdapter);

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);

    if (!Context->InUse || Context->hContext != pDestroyContext->hContext)
    {
        KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);
        return STATUS_INVALID_HANDLE;
    }

    if (Adapter && Adapter->GpuOwnerContext == pDestroyContext->hContext)
        Adapter->GpuOwnerContext = 0;

    Context->PendingPackets = 0;
    Context->OldestPendingSequence = 0;
    Context->InUse = FALSE;

    KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);

    DxgWddmDestroyContext(Context);

    return STATUS_SUCCESS;
}

/*
 * DxgIntSetContextSchedulingPriority: la prioridad del contexto. Solo se
 * aceptan las clases del SDK.
 */
NTSTATUS
DxgIntSetContextSchedulingPriority(
    _In_ const D3DKMT_SETCONTEXTSCHEDULINGPRIORITY *pSetPriority)
{
    PDXGKRNL_CONTEXT_ENTRY Context;
    KIRQL OldIrql;

    if (!pSetPriority)
        return STATUS_INVALID_PARAMETER;

    if (pSetPriority->Priority < DXGKRNL_MIN_CONTEXT_PRIORITY ||
        pSetPriority->Priority > DXGKRNL_MAX_CONTEXT_PRIORITY)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Context = DxgIntContextFind(pSetPriority->hContext);
    if (!Context)
        return STATUS_INVALID_HANDLE;

    if (Context->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);

    if (!Context->InUse || Context->hContext != pSetPriority->hContext)
    {
        KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);
        return STATUS_INVALID_HANDLE;
    }

    Context->Priority = pSetPriority->Priority;

    KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);

    return STATUS_SUCCESS;
}

/*
 * DxgIntGetContextSchedulingPriority: la prioridad del contexto.
 */
NTSTATUS
DxgIntGetContextSchedulingPriority(
    _Inout_ D3DKMT_GETCONTEXTSCHEDULINGPRIORITY *pGetPriority)
{
    PDXGKRNL_CONTEXT_ENTRY Context;
    KIRQL OldIrql;

    if (!pGetPriority)
        return STATUS_INVALID_PARAMETER;

    Context = DxgIntContextFind(pGetPriority->hContext);
    if (!Context)
        return STATUS_INVALID_HANDLE;

    if (Context->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);

    if (!Context->InUse || Context->hContext != pGetPriority->hContext)
    {
        KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);
        return STATUS_INVALID_HANDLE;
    }

    pGetPriority->Priority = Context->Priority;

    KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);

    return STATUS_SUCCESS;
}

/*
 * DxgIntRender: el envio de un contexto al planificador.
 *
 * El numero de envios que quedan en la cola del contexto es la salida
 * QueuedBufferCount de la peticion (cuantos buffers de DMA hay en el contexto
 * despues del envio).
 */
NTSTATUS
DxgIntRender(
    _Inout_ D3DKMT_RENDER *pRender)
{
    PDXGKRNL_CONTEXT_ENTRY Context;
    PDXGKRNL_ADAPTER_ENTRY Adapter;
    ULONG Queued = 0;
    KIRQL OldIrql;

    if (!pRender)
        return STATUS_INVALID_PARAMETER;

    Context = DxgIntContextFind(pRender->hContext);
    if (!Context)
        return STATUS_INVALID_HANDLE;

    if (Context->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    if (DxgkMiniportIsWddm() && Context->MiniportContext)
        return DxgWddmRender(Context, pRender);

    /* Sin motor de comandos no hay rango de comandos que enviar. */
    if (pRender->CommandOffset != 0 || pRender->CommandLength != 0)
        return STATUS_INVALID_PARAMETER;

    Adapter = DxgIntFindAdapter(Context->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);

    if (!Context->InUse || Context->hContext != pRender->hContext)
    {
        KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);
        return STATUS_INVALID_HANDLE;
    }

    Context->SubmittedPackets++;
    g_DxgkrnlPacketSequence++;

    if (Adapter->GpuOwnerContext == 0 ||
        Adapter->GpuOwnerContext == pRender->hContext)
    {
        /* La GPU estaba libre (o ya era de este contexto): el envio se
         * sirve en el acto. */
        Adapter->GpuOwnerContext = pRender->hContext;
        Context->ExecutedPackets++;
        g_DxgkrnlExecutionCounter++;
        Queued = Context->PendingPackets;

        DPRINT1("DxgSched: context %lx served its submission (priority %d)\n",
                pRender->hContext, Context->Priority);
    }
    else
    {
        PDXGKRNL_CONTEXT_ENTRY Owner =
            DxgIntContextFind(Adapter->GpuOwnerContext);

        if (Owner && Context->Priority > Owner->Priority)
        {
            /*
             * Preempcion: el contexto con mas prioridad expulsa al que tiene
             * la GPU y su envio se sirve en el acto. Los envios que tenia
             * pendientes el contexto expulsado siguen en su cola.
             */
            DPRINT1("DxgSched: context %lx preempts %lx (priority %d > %d)\n",
                    pRender->hContext, Adapter->GpuOwnerContext,
                    Context->Priority, Owner->Priority);

            Adapter->GpuOwnerContext = pRender->hContext;
            Context->ExecutedPackets++;
            g_DxgkrnlExecutionCounter++;
            Queued = Context->PendingPackets;
        }
        else
        {
            /* El envio espera: la GPU la tiene un contexto con mas
             * prioridad. */
            if (Context->PendingPackets == 0)
                Context->OldestPendingSequence = g_DxgkrnlPacketSequence;

            Context->PendingPackets++;
            Queued = Context->PendingPackets;

            DPRINT1("DxgSched: context %lx waits in the queue (priority %d, %lu pending)\n",
                    pRender->hContext, Context->Priority, Queued);
        }
    }

    KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);

    pRender->QueuedBufferCount = Queued;

    /*
     * Este camino no tiene motor de comandos, asi que no hay buffer de
     * comandos siguiente ni listas de allocations: se devuelven vacias en vez
     * de dejar punteros sin dueño.
     */
    pRender->pNewCommandBuffer = NULL;
    pRender->NewCommandBufferSize = 0;
    pRender->pNewAllocationList = NULL;
    pRender->NewAllocationListSize = 0;
    pRender->pNewPatchLocationList = NULL;
    pRender->NewPatchLocationListSize = 0;

    return STATUS_SUCCESS;
}

/*
 * DxgIntWaitForIdle: el drain. Sirve el trabajo pendiente de todos los
 * contextos del adaptador, por orden de prioridad y, a igualdad, por
 * antiguedad del envio mas viejo y luego por handle.
 */
NTSTATUS
DxgIntWaitForIdle(
    _In_ const D3DKMT_WAITFORIDLE *pWaitForIdle)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    PDXGKRNL_ADAPTER_ENTRY Adapter;
    PDXGKRNL_CONTEXT_ENTRY Context;
    PDXGKRNL_CONTEXT_ENTRY Best;
    ULONG Index;
    KIRQL OldIrql;

    if (!pWaitForIdle)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pWaitForIdle->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Adapter = DxgIntFindAdapter(Device->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);

    for (;;)
    {
        Best = NULL;

        for (Index = 0; Index < DXGKRNL_MAX_CONTEXTS; Index++)
        {
            Context = &DxgContexts[Index];

            if (!Context->InUse || Context->PendingPackets == 0)
                continue;

            if (Context->hAdapter != Device->hAdapter)
                continue;

            if (!Best ||
                Context->Priority > Best->Priority ||
                (Context->Priority == Best->Priority &&
                 (Context->OldestPendingSequence < Best->OldestPendingSequence ||
                  (Context->OldestPendingSequence == Best->OldestPendingSequence &&
                   Context->hContext < Best->hContext))))
            {
                Best = Context;
            }
        }

        if (!Best)
            break;

        /*
         * El contexto elegido sirve su lote entero: el trabajo que tenia en
         * cola se sirve de una vez, en el orden en que se envio.
         */
        DPRINT1("DxgSched: drain serves %lu packets of context %lx (priority %d, %lu executed)\n",
                Best->PendingPackets, Best->hContext, Best->Priority,
                g_DxgkrnlExecutionCounter + Best->PendingPackets);

        Best->ExecutedPackets += Best->PendingPackets;
        Best->PendingPackets = 0;
        Best->OldestPendingSequence = 0;
        Adapter->GpuOwnerContext = Best->hContext;
        g_DxgkrnlExecutionCounter++;
    }

    KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);

    if (DxgkMiniportIsWddm())
    {
        for (Index = 0; Index < DXGKRNL_MAX_CONTEXTS; Index++)
        {
            Context = &DxgContexts[Index];
            if (Context->InUse && Context->hDevice == pWaitForIdle->hDevice &&
                Context->LastSubmittedFence != 0)
            {
                DxgkIntWaitForFence(Context->NodeOrdinal, Context->LastSubmittedFence, 2000);
            }
        }
    }

    return STATUS_SUCCESS;
}

/*
 * DxgIntDestroyDeviceContexts: los contextos de un device se van con el, y
 * con ellos los envios que tenian pendientes.
 */
NTSTATUS
DxgIntDestroyDeviceContexts(
    _In_ D3DKMT_HANDLE hDevice)
{
    PDXGKRNL_CONTEXT_ENTRY Context;
    PDXGKRNL_ADAPTER_ENTRY Adapter;
    ULONG Index;
    KIRQL OldIrql;

    for (Index = 0; Index < DXGKRNL_MAX_CONTEXTS; Index++)
    {
        Context = &DxgContexts[Index];

        if (Context->InUse && Context->hDevice == hDevice)
        {
            NTSTATUS WaitStatus = DxgIntWaitContextIdle(Context);
            if (!NT_SUCCESS(WaitStatus))
                return WaitStatus;
        }

        DxgkIntWvReleaseApplicationContext(Context->hContext);
        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSchedLock);

        if (!Context->InUse || Context->hDevice != hDevice)
        {
            KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);
            continue;
        }

        Adapter = DxgIntFindAdapter(Context->hAdapter);
        if (Adapter && Adapter->GpuOwnerContext == Context->hContext)
            Adapter->GpuOwnerContext = 0;

        Context->PendingPackets = 0;
        Context->OldestPendingSequence = 0;
        Context->InUse = FALSE;

        KeReleaseSpinLock(&g_DxgkrnlSchedLock, OldIrql);

        DxgWddmDestroyContext(Context);
    }

    return STATUS_SUCCESS;
}
