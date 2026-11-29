/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The synchronization objects of dxgkrnl (R2)
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include "dxgkrnl.h"
#define NDEBUG
#include <debug.h>

/*
 * The synchronization objects (R2).
 *
 * The display-only miniport of this tree does not have the WDDM 1.0
 * callbacks for the synchronization objects, so the objects are the kernel's:
 * a mutex (binary) or a semaphore (with its maximum count), as the SDK of
 * this tree describes them in D3DDDI_SYNCHRONIZATIONOBJECTINFO.
 *
 * A wait is a thread that sleeps on its own event until the object is
 * signaled, the deadline expires or the object is destroyed (then the wait
 * is canceled). The signal wakes the threads that are waiting: the first one
 * that takes the signal consumes it and the others keep waiting.
 *
 * The whole table lives under one spinlock: there are few objects and the
 * operations are short, and with a single lock the table and the state of
 * each object are coherent with each other.
 */
static KSPIN_LOCK g_DxgkrnlSyncLock;

/*
 * The table of objects (see dxgkrnl.h).
 */
DXGKRNL_SYNC_OBJECT DxgSyncObjects[DXGKRNL_MAX_SYNC_OBJECTS];

/*
 * DxgIntSyncFind: the entry of the table of a handle, with a reference taken,
 * or NULL when the handle is not one of ours. The reference is what keeps
 * the slot from being reused while somebody is using the object.
 */
static
PDXGKRNL_SYNC_OBJECT
DxgIntSyncFind(
    _In_ D3DKMT_HANDLE hSyncObject)
{
    KIRQL OldIrql;

    PDXGKRNL_SYNC_OBJECT Sync;
    ULONG Index;

    if ((hSyncObject & 0xffff0000) != DXGKRNL_SYNC_HANDLE_TAG)
        return NULL;

    Index = (hSyncObject & 0x0000ffff) - 1;
    if (Index >= DXGKRNL_MAX_SYNC_OBJECTS)
        return NULL;

    Sync = &DxgSyncObjects[Index];

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);

    if (!Sync->InUse || Sync->Destroyed)
    {
        KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
        return NULL;
    }

    Sync->References++;

    KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);

    return Sync;
}

/*
 * DxgIntSyncRelease: the last reference of an object goes away and the slot
 * returns to the table.
 */
static
VOID
DxgIntSyncRelease(
    _Inout_ PDXGKRNL_SYNC_OBJECT Sync)
{
    KIRQL OldIrql;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);

    ASSERT(Sync->References > 0);
    Sync->References--;

    if (Sync->References == 0)
    {
        /* The object is gone and nobody is waiting on it: the slot is free
         * for another object. */
        Sync->InUse = FALSE;
        Sync->Destroyed = TRUE;
    }

    KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
}

/*
 * DxgIntSyncCancelLocked: the object is destroyed. The waits that are pending
 * in it are canceled (the thread that waits gets STATUS_CANCELLED) and the
 * reference of the owner goes away. The lock has to be held.
 */
static
VOID
DxgIntSyncCancelLocked(
    _Inout_ PDXGKRNL_SYNC_OBJECT Sync,
    _Out_ PBOOLEAN pRelease)
{
    PLIST_ENTRY Entry;

    *pRelease = FALSE;

    if (Sync->Destroyed)
        return;

    Sync->Destroyed = TRUE;

    for (Entry = Sync->Waiters.Flink; Entry != &Sync->Waiters; Entry = Entry->Flink)
    {
        PDXGKRNL_SYNC_WAITER Waiter = CONTAINING_RECORD(Entry, DXGKRNL_SYNC_WAITER, ListEntry);

        Waiter->Cancelled = TRUE;
        KeSetEvent(&Waiter->Event, IO_NO_INCREMENT, FALSE);
    }

    *pRelease = TRUE;
}

/*
 * DxgIntSyncCancel: the same, for the callers that do not have the lock.
 */
static
VOID
DxgIntSyncCancel(
    _Inout_ PDXGKRNL_SYNC_OBJECT Sync)
{
    KIRQL OldIrql;

    BOOLEAN bRelease = FALSE;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);
    DxgIntSyncCancelLocked(Sync, &bRelease);
    KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);

    if (bRelease)
        DxgIntSyncRelease(Sync);
}

/*
 * DxgIntCreateSynchronizationObject: the object of a device. Its handle is a
 * token of the table of this driver, like the adapter's and the device's.
 */
NTSTATUS
DxgIntCreateSynchronizationObject(
    _Inout_ D3DKMT_CREATESYNCHRONIZATIONOBJECT *pCreateSynchronizationObject)
{
    KIRQL OldIrql;

    DXGKRNL_DEVICE_ENTRY *Device;
    DXGKRNL_SYNC_OBJECT *Sync;
    ULONG Index;
    ULONG MaxCount;
    ULONG InitialCount;

    if (!pCreateSynchronizationObject)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pCreateSynchronizationObject->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    /* The type: only the mutex and the semaphore of the WDDM 1.0. The fence
     * and the notification to the CPU are of the WDDM 2.0. */
    switch (pCreateSynchronizationObject->Info.Type)
    {
        case D3DDDI_SYNCHRONIZATION_MUTEX:
            MaxCount = 1;
            InitialCount = pCreateSynchronizationObject->Info.SynchronizationMutex.InitialState ? 1 : 0;
            break;

        case D3DDDI_SEMAPHORE:
            MaxCount = pCreateSynchronizationObject->Info.Semaphore.MaxCount;
            InitialCount = pCreateSynchronizationObject->Info.Semaphore.InitialCount;
            if (MaxCount == 0 || InitialCount > MaxCount)
                return STATUS_INVALID_PARAMETER;
            break;

        case D3DDDI_FENCE:
            MaxCount = MAXLONG;
            InitialCount = 0;
            break;

        case D3DDDI_CPU_NOTIFICATION:
            MaxCount = 1;
            InitialCount = 0;
            break;

        default:
            return STATUS_NOT_SUPPORTED;
    }

    for (Index = 0; Index < DXGKRNL_MAX_SYNC_OBJECTS; Index++)
    {
        Sync = &DxgSyncObjects[Index];

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);

        if (Sync->InUse)
        {
            KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
            continue;
        }

        /* The slot is taken and its state is the one of the new object. */
        Sync->InUse = TRUE;
        Sync->Destroyed = FALSE;
        Sync->hDevice = pCreateSynchronizationObject->hDevice;
        Sync->OwnerProcessId = PsGetCurrentProcessId();
        Sync->Type = pCreateSynchronizationObject->Info.Type;
        Sync->MaxCount = MaxCount;
        Sync->SignalCount = (LONG)InitialCount;
        Sync->FenceValue = 0;
        Sync->References = 1;
        InitializeListHead(&Sync->Waiters);

        KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);

        pCreateSynchronizationObject->hSyncObject = DXGKRNL_SYNC_HANDLE_TAG | (Index + 1);

        return STATUS_SUCCESS;
    }

    DPRINT1("DxgKrnl: no hay objetos de sincronizacion libres\n");

    return STATUS_INSUFFICIENT_RESOURCES;
}

/*
 * DxgIntDestroySynchronizationObject: the object goes away. The waits that
 * are pending in it are canceled.
 */
NTSTATUS
DxgIntDestroySynchronizationObject(
    _In_ const D3DKMT_DESTROYSYNCHRONIZATIONOBJECT *pDestroySynchronizationObject)
{
    PDXGKRNL_SYNC_OBJECT Sync;

    if (!pDestroySynchronizationObject)
        return STATUS_INVALID_PARAMETER;

    Sync = DxgIntSyncFind(pDestroySynchronizationObject->hSyncObject);
    if (!Sync)
    {
        /*
         * A handle that is not one of ours is an invalid handle: the user
         * mode emulation of gdi32 does not implement the synchronization
         * objects, so there is nobody else to take the call over.
         */
        return STATUS_INVALID_HANDLE;
    }

    if (Sync->OwnerProcessId != PsGetCurrentProcessId())
    {
        DxgIntSyncRelease(Sync);
        return STATUS_INVALID_HANDLE;
    }

    DxgIntSyncCancel(Sync);

    /* The reference that the lookup took goes away with the call. */
    DxgIntSyncRelease(Sync);

    return STATUS_SUCCESS;
}

/*
 * DxgIntSignalSynchronizationObject: the object is signaled. The threads
 * that are waiting on it wake up and the first one that takes the signal
 * consumes it.
 */
NTSTATUS
DxgIntSignalSynchronizationObject(
    _In_ const D3DKMT_SIGNALSYNCHRONIZATIONOBJECT *pSignalSynchronizationObject)
{
    KIRQL OldIrql;

    PDXGKRNL_SYNC_OBJECT Sync;
    PLIST_ENTRY Entry;
    ULONG Index;

    if (!pSignalSynchronizationObject)
        return STATUS_INVALID_PARAMETER;

    if (pSignalSynchronizationObject->ObjectCount == 0 ||
        pSignalSynchronizationObject->ObjectCount > D3DDDI_MAX_OBJECT_SIGNALED)
    {
        return STATUS_INVALID_PARAMETER;
    }

    for (Index = 0; Index < pSignalSynchronizationObject->ObjectCount; Index++)
    {
        Sync = DxgIntSyncFind(pSignalSynchronizationObject->ObjectHandleArray[Index]);
        if (!Sync)
            return STATUS_INVALID_HANDLE;

        if (Sync->OwnerProcessId != PsGetCurrentProcessId())
        {
            DxgIntSyncRelease(Sync);
            return STATUS_INVALID_HANDLE;
        }

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);

        if (Sync->Destroyed)
        {
            KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
            DxgIntSyncRelease(Sync);
            return STATUS_INVALID_HANDLE;
        }

        if (Sync->SignalCount >= (LONG)Sync->MaxCount)
        {
            /* A mutex that is already signaled cannot be signaled again, and
             * a semaphore does not go over its maximum count. */
            KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
            DxgIntSyncRelease(Sync);
            return STATUS_INVALID_DEVICE_STATE;
        }

        Sync->SignalCount++;

        /* The threads that are waiting wake up: the one that takes the
         * signal consumes it and the others keep waiting. */
        for (Entry = Sync->Waiters.Flink; Entry != &Sync->Waiters; Entry = Entry->Flink)
        {
            PDXGKRNL_SYNC_WAITER Waiter = CONTAINING_RECORD(Entry, DXGKRNL_SYNC_WAITER, ListEntry);

            KeSetEvent(&Waiter->Event, IO_NO_INCREMENT, FALSE);
        }

        KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);

        DxgIntSyncRelease(Sync);
    }

    return STATUS_SUCCESS;
}

/*
 * DxgIntSyncWaitOne: the wait of one object. It returns STATUS_SUCCESS when
 * the object is signaled, STATUS_TIMEOUT when the deadline expires and
 * STATUS_CANCELLED when the object is destroyed while the thread waits.
 */
static
NTSTATUS
DxgIntSyncWaitOne(
    _Inout_ PDXGKRNL_SYNC_OBJECT Sync,
    _In_opt_ PLARGE_INTEGER Deadline)
{
    KIRQL OldIrql;

    DXGKRNL_SYNC_WAITER Waiter;
    NTSTATUS Status;

    KeInitializeEvent(&Waiter.Event, NotificationEvent, FALSE);
    Waiter.Cancelled = FALSE;

    for (;;)
    {
        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);

        if (Sync->Destroyed)
        {
            KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
            return STATUS_CANCELLED;
        }

        if (Sync->SignalCount > 0)
        {
            Sync->SignalCount--;
            KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
            return STATUS_SUCCESS;
        }

        /* The thread points itself to the list of the ones that wait on the
         * object. */
        InsertTailList(&Sync->Waiters, &Waiter.ListEntry);

        KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);

        /* The deadline is absolute, so a wakeup that is not a signal does not
         * give the wait more time than it had. */
        Status = KeWaitForSingleObject(&Waiter.Event,
                                        Executive,
                                        KernelMode,
                                        FALSE,
                                        Deadline);

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);

        RemoveEntryList(&Waiter.ListEntry);

        if (Waiter.Cancelled || Sync->Destroyed)
        {
            KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
            return STATUS_CANCELLED;
        }

        if (Status != STATUS_SUCCESS)
        {
            /* The deadline expired, or the wait was interrupted. */
            KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
            return Status;
        }

        if (Sync->SignalCount == 0)
        {
            /* Another thread took the signal: this one keeps waiting. */
            KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
            continue;
        }

        Sync->SignalCount--;

        KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);

        return STATUS_SUCCESS;
    }
}

/*
 * DxgIntSyncRestoreSignal: a wait of several objects is of all of them or of
 * none, so the signals that were already consumed go back to their objects
 * when the wait fails.
 */
static
VOID
DxgIntSyncRestoreSignal(
    _Inout_ PDXGKRNL_SYNC_OBJECT Sync)
{
    KIRQL OldIrql;

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);

    if (!Sync->Destroyed && Sync->SignalCount < (LONG)Sync->MaxCount)
        Sync->SignalCount++;

    KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);
}

/*
 * DxgIntWaitForSynchronizationObject: the wait of the objects of an adapter.
 */
NTSTATUS
DxgIntWaitForSynchronizationObject(
    _Inout_ D3DKMT_WAITFORSYNCHRONIZATIONOBJECT *pWaitSynchronizationObject)
{
    PDXGKRNL_SYNC_OBJECT Syncs[D3DDDI_MAX_OBJECT_WAITED_ON];
    DXGKRNL_DEVICE_ENTRY *Device;
    LARGE_INTEGER Deadline;
    LARGE_INTEGER Now;
    BOOLEAN bHasDeadline;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG ObjectCount;
    ULONG Index;
    ULONG Consumed = 0;

    if (!pWaitSynchronizationObject)
        return STATUS_INVALID_PARAMETER;

    ObjectCount = pWaitSynchronizationObject->ObjectCount;
    if (ObjectCount == 0 || ObjectCount > D3DDDI_MAX_OBJECT_WAITED_ON)
        return STATUS_INVALID_PARAMETER;

    for (Index = 0; Index < ObjectCount; Index++)
        Syncs[Index] = NULL;

    /*
     * Only the wait of all the objects is implemented: waiting for any of
     * them needs one event for all of them, which this implementation does
     * not have.
     */
    if (!(pWaitSynchronizationObject->WaitFlags & D3DKMT_WAIT_ALL))
        return STATUS_NOT_SUPPORTED;

    /* The adapter: the objects have to be of one of its devices. */
    if (!DxgIntFindAdapter(pWaitSynchronizationObject->hAdapter))
        return STATUS_INVALID_HANDLE;

    /*
     * The objects are looked up first, so that the wait does not start with
     * an object that does not exist.
     */
    for (Index = 0; Index < ObjectCount; Index++)
    {
        Syncs[Index] = DxgIntSyncFind(pWaitSynchronizationObject->ObjectHandleArray[Index]);
        if (!Syncs[Index])
        {
            Status = STATUS_INVALID_HANDLE;
            goto Cleanup;
        }

        Device = DxgIntFindDevice(Syncs[Index]->hDevice);
        if (!Device || Device->hAdapter != pWaitSynchronizationObject->hAdapter)
        {
            Status = STATUS_INVALID_HANDLE;
            goto Cleanup;
        }

        if (Syncs[Index]->OwnerProcessId != PsGetCurrentProcessId())
        {
            Status = STATUS_INVALID_HANDLE;
            goto Cleanup;
        }
    }

    /*
     * The deadline: in units of 100ns and absolute, so that a wakeup that is
     * not a signal does not give the wait more time than it had.
     *
     * The deadline is on the clock of the system and not on the clock of the
     * interrupts: that is the clock that the kernel compares the absolute
     * timeouts against (ntoskrnl/include/internal/ke_x.h, KxSetTimerForThreadWait),
     * so a deadline on the other clock would look expired right away.
     */
    if ((pWaitSynchronizationObject->WaitFlags & D3DKMT_WAIT_TIMEOUT) &&
        pWaitSynchronizationObject->Timeout != 0xffffffffffffffffULL)
    {
        KeQuerySystemTime(&Now);
        Deadline.QuadPart = Now.QuadPart + pWaitSynchronizationObject->Timeout;
        if (Deadline.QuadPart < Now.QuadPart)
        {
            /* The deadline overflowed: the wait is without a deadline. */
            bHasDeadline = FALSE;
        }
        else
        {
            bHasDeadline = TRUE;
        }
    }
    else
    {
        bHasDeadline = FALSE;
    }

    for (Index = 0; Index < ObjectCount; Index++)
    {
        Status = DxgIntSyncWaitOne(Syncs[Index], bHasDeadline ? &Deadline : NULL);
        if (Status != STATUS_SUCCESS)
        {
            /* The wait is of all the objects or of none: the signals that
             * were already consumed go back. */
            ULONG Restore;

            for (Restore = 0; Restore < Consumed; Restore++)
                DxgIntSyncRestoreSignal(Syncs[Restore]);

            Consumed = 0;
            goto Cleanup;
        }

        Consumed++;
    }

    pWaitSynchronizationObject->SignalCount = Consumed;

Cleanup:

    for (Index = 0; Index < ObjectCount; Index++)
    {
        if (Syncs[Index])
            DxgIntSyncRelease(Syncs[Index]);
    }

    if (Status != STATUS_SUCCESS)
        pWaitSynchronizationObject->SignalCount = 0;

    return Status;
}

/*
 * DxgIntDestroyDeviceSyncObjects: the objects of a device go with it, and
 * the waits that are pending in them are canceled.
 */
VOID
DxgIntDestroyDeviceSyncObjects(
    _In_ D3DKMT_HANDLE hDevice)
{
    KIRQL OldIrql;

    ULONG Index;

    for (Index = 0; Index < DXGKRNL_MAX_SYNC_OBJECTS; Index++)
    {
        DXGKRNL_SYNC_OBJECT *Sync = &DxgSyncObjects[Index];
        BOOLEAN bRelease = FALSE;

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        KeAcquireSpinLockAtDpcLevel(&g_DxgkrnlSyncLock);

        if (Sync->InUse && !Sync->Destroyed && Sync->hDevice == hDevice)
        {
            DxgIntSyncCancelLocked(Sync, &bRelease);
        }

        KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);

        if (bRelease)
            DxgIntSyncRelease(Sync);
    }
}

VOID
DxgIntSyncOnDmaCompleted(
    _In_ ULONG CompletedFence)
{
    KIRQL OldIrql;
    ULONG Index;
    ULONG Signaled = 0;
    ULONG Woken = 0;
    static volatile LONG FenceLogCount = 0;

    KeAcquireSpinLock(&g_DxgkrnlSyncLock, &OldIrql);
    for (Index = 0; Index < DXGKRNL_MAX_SYNC_OBJECTS; Index++)
    {
        DXGKRNL_SYNC_OBJECT *Sync = &DxgSyncObjects[Index];
        PLIST_ENTRY Entry;

        if (!Sync->InUse || Sync->Destroyed)
            continue;

        if (Sync->Type != D3DDDI_FENCE && Sync->Type != D3DDDI_CPU_NOTIFICATION)
            continue;

        if (Sync->Type == D3DDDI_FENCE && Sync->FenceValue > CompletedFence)
            continue;

        if (Sync->SignalCount < (LONG)Sync->MaxCount)
            Sync->SignalCount++;

        Signaled++;

        for (Entry = Sync->Waiters.Flink; Entry != &Sync->Waiters; Entry = Entry->Flink)
        {
            PDXGKRNL_SYNC_WAITER Waiter = CONTAINING_RECORD(Entry, DXGKRNL_SYNC_WAITER, ListEntry);
            KeSetEvent(&Waiter->Event, IO_NO_INCREMENT, FALSE);
            Woken++;
        }
    }
    KeReleaseSpinLock(&g_DxgkrnlSyncLock, OldIrql);

    /*
     * La cadena del fence en WDDM 1.x: el miniport avisa desde su ISR con
     * DxgkCbNotifyInterrupt (DXGK_INTERRUPT_DMA_COMPLETED) de la cerca que
     * ha terminado, y desde su DPC con DxgkCbNotifyDpc. Aqui es donde los
     * objetos de sincronizacion que esperan se despiertan, asi que se deja
     * traza para poder comprobarlo en la maquina real.
     */
    if (InterlockedIncrement(&FenceLogCount) <= 32 || Woken)
    {
        DPRINT1("DxgKrnl: fence %lu completada: %lu objetos senalizados, %lu esperas despertadas\n",
                CompletedFence, Signaled, Woken);
    }
}
