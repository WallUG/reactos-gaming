/*
 * PROJECT:     ReactOS Gaming display driver model
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Which DMA buffer of a context can be written now
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * The GPU reads a DMA buffer until it passes the fence of its submission, so
 * the next submission needs another one, or has to wait. A context starts with
 * one buffer and gets more only if the GPU is behind.
 *
 * This is only the bookkeeping: the caller holds a lock, allocates the buffers
 * and waits. tools/nt6/wddm/dmaring.c checks it on the host.
 */
#pragma once

#define DXGK_DMA_RING_SLOTS 8

/* The state of a slot */
#define DXGK_DMA_SLOT_ABSENT   0 /* It has no buffer yet */
#define DXGK_DMA_SLOT_IDLE     1 /* Nobody writes to it, but the GPU may read it */
#define DXGK_DMA_SLOT_RESERVED 2 /* A thread is building a submission in it */

typedef struct _DXGK_DMA_RING
{
    ULONG Fence[DXGK_DMA_RING_SLOTS]; /* Of the last submission, 0 if there is none */
    UCHAR State[DXGK_DMA_RING_SLOTS];
    BOOLEAN NoGrow;
    /* The GPU did not reach StuckFence in time. Do not wait until it does. */
    BOOLEAN Stuck;
    ULONG StuckFence;
} DXGK_DMA_RING, *PDXGK_DMA_RING;

typedef enum _DXGK_DMA_RING_RESULT
{
    DxgkDmaRingReady, /* The slot is reserved */
    DxgkDmaRingGrow,  /* The slot is reserved, and needs a buffer */
    DxgkDmaRingWait,  /* Try again after the fence */
    DxgkDmaRingBusy   /* Other threads have all the slots, try again later */
} DXGK_DMA_RING_RESULT;

/* The context has the buffer of the first slot */
FORCEINLINE
VOID
DxgkDmaRingInitialize(
    _Out_ PDXGK_DMA_RING Ring)
{
    ULONG i;

    for (i = 0; i < DXGK_DMA_RING_SLOTS; i++)
    {
        Ring->Fence[i] = 0;
        Ring->State[i] = DXGK_DMA_SLOT_ABSENT;
    }
    Ring->State[0] = DXGK_DMA_SLOT_IDLE;
    Ring->NoGrow = FALSE;
    Ring->Stuck = FALSE;
    Ring->StuckFence = 0;
}

FORCEINLINE
DXGK_DMA_RING_RESULT
DxgkDmaRingAcquire(
    _Inout_ PDXGK_DMA_RING Ring,
    _In_ ULONG Completed,
    _Out_ PULONG Slot,
    _Out_ PULONG Fence)
{
    ULONG i, Oldest = DXGK_DMA_RING_SLOTS, Absent = DXGK_DMA_RING_SLOTS;

    *Slot = 0;
    *Fence = 0;

    if (Ring->Stuck && (LONG)(Completed - Ring->StuckFence) >= 0)
        Ring->Stuck = FALSE;

    for (i = 0; i < DXGK_DMA_RING_SLOTS; i++)
    {
        if (Ring->State[i] == DXGK_DMA_SLOT_ABSENT)
        {
            if (Absent == DXGK_DMA_RING_SLOTS)
                Absent = i;
            continue;
        }

        if (Ring->State[i] != DXGK_DMA_SLOT_IDLE)
            continue;

        if (!Ring->Fence[i] || (LONG)(Completed - Ring->Fence[i]) >= 0)
        {
            Ring->State[i] = DXGK_DMA_SLOT_RESERVED;
            *Slot = i;
            return DxgkDmaRingReady;
        }

        if (Oldest == DXGK_DMA_RING_SLOTS || (LONG)(Ring->Fence[i] - Ring->Fence[Oldest]) < 0)
            Oldest = i;
    }

    if (Absent != DXGK_DMA_RING_SLOTS && !Ring->NoGrow)
    {
        Ring->State[Absent] = DXGK_DMA_SLOT_RESERVED;
        *Slot = Absent;
        return DxgkDmaRingGrow;
    }

    if (Oldest == DXGK_DMA_RING_SLOTS)
        return DxgkDmaRingBusy;

    if (Ring->Stuck)
    {
        Ring->State[Oldest] = DXGK_DMA_SLOT_RESERVED;
        *Slot = Oldest;
        return DxgkDmaRingReady;
    }

    *Fence = Ring->Fence[Oldest];
    return DxgkDmaRingWait;
}

/* There is no buffer for the slot, go on with the ones that there are */
FORCEINLINE
VOID
DxgkDmaRingGrowFailed(
    _Inout_ PDXGK_DMA_RING Ring,
    _In_ ULONG Slot)
{
    Ring->State[Slot] = DXGK_DMA_SLOT_ABSENT;
    Ring->NoGrow = TRUE;
}

FORCEINLINE
VOID
DxgkDmaRingTimedOut(
    _Inout_ PDXGK_DMA_RING Ring,
    _In_ ULONG Fence)
{
    Ring->Stuck = TRUE;
    Ring->StuckFence = Fence;
}

/* Fence: of the submission, or 0 if the buffer was not sent to the GPU */
FORCEINLINE
VOID
DxgkDmaRingRelease(
    _Inout_ PDXGK_DMA_RING Ring,
    _In_ ULONG Slot,
    _In_ ULONG Fence)
{
    if (Fence)
        Ring->Fence[Slot] = Fence;
    Ring->State[Slot] = DXGK_DMA_SLOT_IDLE;
}
