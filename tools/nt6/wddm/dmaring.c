/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The DMA buffers of a context are not written again while the
 *              GPU reads them (drivers/wddm/dxgkrnl/dxgdmaring.h)
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * Runs on the host, with a GPU that finishes a submission every few steps:
 * gcc -O2 -Wall -I drivers/wddm/dxgkrnl -o dmaring dmaring.c && ./dmaring
 * With -DONE_BUFFER it does what dxgkrnl did before: one buffer for all.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG;
typedef uint8_t UCHAR, BOOLEAN;
typedef void VOID;
#define TRUE 1
#define FALSE 0
#define FORCEINLINE static inline
#define _In_
#define _Out_
#define _Inout_

#include "dxgdmaring.h"

static int tests, failures;

static void check(int ok, int line, const char *what)
{
    tests++;
    if (!ok && ++failures <= 20) printf("FALLO %d: %s\n", line, what);
}
#define CHECK(e, w) check(!!(e), __LINE__, w)

/* The GPU: each submission takes a number of steps, one after another */
#define QUEUE 4096
static struct { ULONG slot, fence; int cost; } queue[QUEUE];
static unsigned int head, tail;
static ULONG completed;
static int in_flight[DXGK_DMA_RING_SLOTS];

static void gpu_reset(ULONG first)
{
    head = tail = 0;
    completed = first;
    memset(in_flight, 0, sizeof(in_flight));
}

static void gpu_step(int steps)
{
    while (steps-- > 0 && head != tail)
    {
        if (--queue[head % QUEUE].cost > 0) continue;
        completed = queue[head % QUEUE].fence;
        in_flight[queue[head % QUEUE].slot]--;
        head++;
    }
}

static void gpu_submit(ULONG slot, ULONG fence, int cost)
{
    queue[tail % QUEUE].slot = slot;
    queue[tail % QUEUE].fence = fence;
    queue[tail % QUEUE].cost = cost;
    in_flight[slot]++;
    tail++;
}

static struct { int reused, waits, grown, submitted; } run;

/* A client that draws for a while. limit: buffers that can be allocated */
static void client(ULONG first_fence, int frames, int cpu, int gpu, unsigned int limit)
{
    DXGK_DMA_RING ring;
    ULONG fence = first_fence, slot, wait;
    int i;

    memset(&run, 0, sizeof(run));
    gpu_reset(first_fence);
    DxgkDmaRingInitialize(&ring);

    for (i = 0; i < frames; i++)
    {
        for (;;)
        {
            DXGK_DMA_RING_RESULT result;
#ifdef ONE_BUFFER
            slot = 0;
            result = DxgkDmaRingReady;
#else
            result = DxgkDmaRingAcquire(&ring, completed, &slot, &wait);
#endif
            if (result == DxgkDmaRingReady) break;
            if (result == DxgkDmaRingGrow)
            {
                CHECK(slot > 0 && slot < DXGK_DMA_RING_SLOTS, "ranura nueva");
                if (slot < limit) { run.grown++; break; }
                DxgkDmaRingGrowFailed(&ring, slot);
                continue;
            }
            CHECK(result == DxgkDmaRingWait, "un solo hilo nunca encuentra todo reservado");
            if (result != DxgkDmaRingWait) return;
            CHECK((LONG)(wait - completed) > 0, "se espera algo que no ha terminado");
            run.waits++;
            while ((LONG)(completed - wait) < 0) gpu_step(1);
        }
        if (in_flight[slot]) run.reused++;
        fence++;
        if (fence == 0) fence++;
        gpu_submit(slot, fence, gpu);
        run.submitted++;
        DxgkDmaRingRelease(&ring, slot, fence);
        gpu_step(cpu);
    }
}

static void several_threads(void)
{
    DXGK_DMA_RING ring;
    ULONG slot[DXGK_DMA_RING_SLOTS + 1], wait, i, j;

    DxgkDmaRingInitialize(&ring);
    for (i = 0; i < DXGK_DMA_RING_SLOTS; i++)
    {
        CHECK(DxgkDmaRingAcquire(&ring, 0, &slot[i], &wait) == (i ? DxgkDmaRingGrow : DxgkDmaRingReady),
              "cada hilo recibe una ranura");
        for (j = 0; j < i; j++) CHECK(slot[i] != slot[j], "ranura repetida");
    }
    CHECK(DxgkDmaRingAcquire(&ring, 0, &slot[i], &wait) == DxgkDmaRingBusy, "todas reservadas");
    DxgkDmaRingRelease(&ring, slot[3], 0);
    CHECK(DxgkDmaRingAcquire(&ring, 0, &slot[i], &wait) == DxgkDmaRingReady && slot[i] == slot[3],
          "la que se suelta sin envio vuelve a servir");

    for (i = 0; i < DXGK_DMA_RING_SLOTS; i++) DxgkDmaRingRelease(&ring, slot[i], 100 - i);
    CHECK(DxgkDmaRingAcquire(&ring, 0, &slot[0], &wait) == DxgkDmaRingWait &&
          wait == 100 - (DXGK_DMA_RING_SLOTS - 1), "se espera a la mas antigua");
}

/* A GPU that never tells what it finished: one wait, and then as before */
static void silent_gpu(void)
{
    DXGK_DMA_RING ring;
    ULONG slot, wait, fence = 0, last = ~0u;
    int i, waits = 0;

    DxgkDmaRingInitialize(&ring);
    for (i = 0; i < 100; i++)
    {
        DXGK_DMA_RING_RESULT result = DxgkDmaRingAcquire(&ring, 0, &slot, &wait);
        if (result == DxgkDmaRingWait)
        {
            waits++;
            DxgkDmaRingTimedOut(&ring, wait);
            result = DxgkDmaRingAcquire(&ring, 0, &slot, &wait);
        }
        CHECK(result == DxgkDmaRingReady || result == DxgkDmaRingGrow, "hay ranura sin avisos");
        CHECK(slot != last, "no se repite la ultima ranura");
        last = slot;
        DxgkDmaRingRelease(&ring, slot, ++fence);
    }
    CHECK(waits == 1, "se espera una sola vez");

    /* It tells again: the ring waits again */
    for (i = 0; i < DXGK_DMA_RING_SLOTS; i++)
    {
        CHECK(DxgkDmaRingAcquire(&ring, fence, &slot, &wait) == DxgkDmaRingReady, "todo terminado");
        DxgkDmaRingRelease(&ring, slot, fence + 1000 + i);
    }
    CHECK(DxgkDmaRingAcquire(&ring, fence, &slot, &wait) == DxgkDmaRingReady ||
          DxgkDmaRingAcquire(&ring, fence, &slot, &wait) == DxgkDmaRingWait, "sigue funcionando");
}

int main(void)
{
    static const struct { ULONG first; int cpu, gpu; unsigned int limit; const char *name; } cases[] =
    {
        { 0, 10, 1, DXGK_DMA_RING_SLOTS, "GPU rapida" },
        { 0, 3, 4, DXGK_DMA_RING_SLOTS, "GPU algo mas lenta" },
        { 0, 1, 50, DXGK_DMA_RING_SLOTS, "GPU muy lenta" },
        { 0, 1, 50, 1, "sin memoria para mas" },
        { 0, 1, 50, 3, "tres bufferes" },
        { 0xffffff00u, 3, 4, DXGK_DMA_RING_SLOTS, "la valla da la vuelta" },
    };
    unsigned int i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
        client(cases[i].first, 2000, cases[i].cpu, cases[i].gpu, cases[i].limit);
        printf("%-24s %d envios, %d esperas, %d bufferes, %d escritos con la GPU leyendo\n",
               cases[i].name, run.submitted, run.waits, run.grown + 1, run.reused);
        CHECK(run.submitted == 2000, "se envia todo");
        CHECK(run.reused == 0, "un bufer que la GPU esta leyendo no se toca");
        CHECK((unsigned int)run.grown + 1 <= cases[i].limit, "no se pasa del limite");
    }
    client(0, 2000, 10, 1, DXGK_DMA_RING_SLOTS);
#ifndef ONE_BUFFER
    CHECK(run.grown == 0 && run.waits == 0, "con la GPU al dia basta un bufer");
#endif
    several_threads();
    silent_gpu();

    printf("bufferes de DMA: %d pruebas, %d fallos\n", tests, failures);
    return failures != 0;
}
