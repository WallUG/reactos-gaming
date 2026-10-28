/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test the GPU scheduler of dxgkrnl (R3)
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <windows.h>
#include <ntstatus.h>

/*
 * The structures of the D3DKMT interface come from the SDK (the same ones
 * that gdi32.dll uses), so that the layout of what crosses the syscall
 * boundary is the real and not a copy of it.
 */
#include <ddk/d3dkmthk.h>

typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateDevice)(D3DKMT_CREATEDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyDevice)(const D3DKMT_DESTROYDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateContext)(D3DKMT_CREATECONTEXT *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyContext)(const D3DKMT_DESTROYCONTEXT *);
typedef NTSTATUS (WINAPI *PD3DKMTRender)(D3DKMT_RENDER *);
typedef NTSTATUS (WINAPI *PD3DKMTSetContextSchedulingPriority)(const D3DKMT_SETCONTEXTSCHEDULINGPRIORITY *);
typedef NTSTATUS (WINAPI *PD3DKMTGetContextSchedulingPriority)(D3DKMT_GETCONTEXTSCHEDULINGPRIORITY *);
typedef NTSTATUS (WINAPI *PD3DKMTWaitForIdle)(const D3DKMT_WAITFORIDLE *);
typedef NTSTATUS (WINAPI *PDDKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);

START_TEST(DxgkrnlSched)
{
    HMODULE hGdi32;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTCreateContext pCreateContext;
    PD3DKMTDestroyContext pDestroyContext;
    PD3DKMTRender pRender;
    PD3DKMTSetContextSchedulingPriority pSetPriority;
    PD3DKMTGetContextSchedulingPriority pGetPriority;
    PD3DKMTWaitForIdle pWaitForIdle;
    PDDKMTCloseAdapter pCloseAdapter;
    D3DKMT_OPENADAPTERFROMHDC FromHdc;
    D3DKMT_CREATEDEVICE CreateDevice;
    D3DKMT_DESTROYDEVICE DestroyDevice;
    D3DKMT_CLOSEADAPTER CloseAdapter;
    D3DKMT_CREATECONTEXT CreateContext;
    D3DKMT_DESTROYCONTEXT DestroyContext;
    D3DKMT_RENDER Render;
    D3DKMT_SETCONTEXTSCHEDULINGPRIORITY SetPriority;
    D3DKMT_GETCONTEXTSCHEDULINGPRIORITY GetPriority;
    D3DKMT_WAITFORIDLE WaitIdle;
    HDC hDc;
    NTSTATUS Status;
    UINT Low = 0;
    UINT High = 0;

    hGdi32 = GetModuleHandleW(L"gdi32.dll");
    ok(hGdi32 != NULL, "GetModuleHandleW(gdi32.dll) failed\n");
    if (!hGdi32)
        return;

    pOpenAdapterFromHdc =
        (PD3DKMTOpenAdapterFromHdc)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromHdc");
    pCreateDevice =
        (PD3DKMTCreateDevice)GetProcAddress(hGdi32, "D3DKMTCreateDevice");
    pDestroyDevice =
        (PD3DKMTDestroyDevice)GetProcAddress(hGdi32, "D3DKMTDestroyDevice");
    pCreateContext =
        (PD3DKMTCreateContext)GetProcAddress(hGdi32, "D3DKMTCreateContext");
    pDestroyContext =
        (PD3DKMTDestroyContext)GetProcAddress(hGdi32, "D3DKMTDestroyContext");
    pRender =
        (PD3DKMTRender)GetProcAddress(hGdi32, "D3DKMTRender");
    pSetPriority =
        (PD3DKMTSetContextSchedulingPriority)GetProcAddress(hGdi32, "D3DKMTSetContextSchedulingPriority");
    pGetPriority =
        (PD3DKMTGetContextSchedulingPriority)GetProcAddress(hGdi32, "D3DKMTGetContextSchedulingPriority");
    pWaitForIdle =
        (PD3DKMTWaitForIdle)GetProcAddress(hGdi32, "D3DKMTWaitForIdle");
    pCloseAdapter =
        (PDDKMTCloseAdapter)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");

    ok(pOpenAdapterFromHdc && pCreateDevice && pDestroyDevice &&
       pCreateContext && pDestroyContext && pRender && pSetPriority &&
       pGetPriority && pWaitForIdle && pCloseAdapter,
       "gdi32.dll does not export the D3DKMT calls of the scheduler\n");
    if (!pOpenAdapterFromHdc || !pCreateDevice || !pDestroyDevice ||
        !pCreateContext || !pDestroyContext || !pRender || !pSetPriority ||
        !pGetPriority || !pWaitForIdle || !pCloseAdapter)
    {
        return;
    }

    hDc = GetDC(NULL);
    ok(hDc != NULL, "GetDC(NULL) failed with error %lu\n", GetLastError());
    if (!hDc)
        return;

    ZeroMemory(&FromHdc, sizeof(FromHdc));
    FromHdc.hDc = hDc;

    Status = pOpenAdapterFromHdc(&FromHdc);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTOpenAdapterFromHdc returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ReleaseDC(NULL, hDc);
        return;
    }

    /* The device: the contexts hang from it. */
    ZeroMemory(&CreateDevice, sizeof(CreateDevice));
    CreateDevice.hAdapter = FromHdc.hAdapter;

    Status = pCreateDevice(&CreateDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }

    /*
     * Two contexts of the same device: one with the normal priority and one
     * with the realtime one. They are the two that compete for the GPU.
     */
    ZeroMemory(&CreateContext, sizeof(CreateContext));
    CreateContext.hDevice = CreateDevice.hDevice;

    Status = pCreateContext(&CreateContext);
    if (Status == STATUS_NOT_SUPPORTED || Status == STATUS_PROCEDURE_NOT_FOUND)
    {
        /* Without dxgkrnl there are no contexts: the emulation of user mode
         * does not have them either. */
        skip("The contexts of dxgkrnl are not available on this system\n");
        goto CleanupDevice;
    }
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateContext returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
        goto CleanupDevice;

    ok(CreateContext.hContext != 0,
       "D3DKMTCreateContext returned an empty context handle\n");

    Low = CreateContext.hContext;

    ZeroMemory(&SetPriority, sizeof(SetPriority));
    SetPriority.hContext = CreateContext.hContext;
    SetPriority.Priority = D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL;

    Status = pSetPriority(&SetPriority);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetContextSchedulingPriority returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&GetPriority, sizeof(GetPriority));
    GetPriority.hContext = CreateContext.hContext;

    Status = pGetPriority(&GetPriority);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTGetContextSchedulingPriority returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(GetPriority.Priority == D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL,
       "The scheduling priority of the context is %d, expected %d\n",
       GetPriority.Priority, D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL);

    /* The second context: the one with the most priority. */
    ZeroMemory(&CreateContext, sizeof(CreateContext));
    CreateContext.hDevice = CreateDevice.hDevice;

    Status = pCreateContext(&CreateContext);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateContext returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
        goto CleanupContext;

    High = CreateContext.hContext;

    ZeroMemory(&SetPriority, sizeof(SetPriority));
    SetPriority.hContext = CreateContext.hContext;
    SetPriority.Priority = D3DKMT_SCHEDULINGPRIORITYCLASS_REALTIME;

    Status = pSetPriority(&SetPriority);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetContextSchedulingPriority returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /*
     * The competition. The context with the most priority takes the GPU and
     * the other one waits in its queue: that is what the number of queued
     * buffers of the render says.
     */
    ZeroMemory(&Render, sizeof(Render));
    Render.hContext = Low;
    Status = pRender(&Render);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTRender returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Render.QueuedBufferCount == 0,
       "The first submission of the context with the normal priority left %lu buffers queued, expected 0\n",
       Render.QueuedBufferCount);

    ZeroMemory(&Render, sizeof(Render));
    Render.hContext = High;
    Status = pRender(&Render);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTRender returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Render.QueuedBufferCount == 0,
       "The submission of the context with the realtime priority left %lu buffers queued, expected 0\n",
       Render.QueuedBufferCount);

    /* The normal priority context waits now: it has the GPU taken away. */
    ZeroMemory(&Render, sizeof(Render));
    Render.hContext = Low;
    Status = pRender(&Render);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTRender returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Render.QueuedBufferCount == 1,
       "The submission of the context with the normal priority left %lu buffers queued, expected 1\n",
       Render.QueuedBufferCount);

    ZeroMemory(&Render, sizeof(Render));
    Render.hContext = Low;
    Status = pRender(&Render);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTRender returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Render.QueuedBufferCount == 2,
       "The second submission of the context with the normal priority left %lu buffers queued, expected 2\n",
       Render.QueuedBufferCount);

    /*
     * The drain: the idle wait serves the pending work, so the queue of the
     * context with the normal priority is empty afterwards.
     */
    ZeroMemory(&WaitIdle, sizeof(WaitIdle));
    WaitIdle.hDevice = CreateDevice.hDevice;

    Status = pWaitForIdle(&WaitIdle);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTWaitForIdle returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&Render, sizeof(Render));
    Render.hContext = Low;
    Status = pRender(&Render);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTRender returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Render.QueuedBufferCount == 0,
       "The submission after the idle wait left %lu buffers queued, expected 0\n",
       Render.QueuedBufferCount);

    /* The same competition, the other way around: the realtime context wins. */
    ZeroMemory(&Render, sizeof(Render));
    Render.hContext = High;
    Status = pRender(&Render);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTRender returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Render.QueuedBufferCount == 0,
       "The submission of the context with the realtime priority left %lu buffers queued, expected 0\n",
       Render.QueuedBufferCount);

    ZeroMemory(&Render, sizeof(Render));
    Render.hContext = Low;
    Status = pRender(&Render);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTRender returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Render.QueuedBufferCount == 1,
       "The submission of the context with the normal priority left %lu buffers queued, expected 1\n",
       Render.QueuedBufferCount);

    /* A submission with a command range is not valid: there is no engine. */
    ZeroMemory(&Render, sizeof(Render));
    Render.hContext = High;
    Render.CommandLength = 16;
    Status = pRender(&Render);
    ok(Status == STATUS_INVALID_PARAMETER,
       "D3DKMTRender with a command range returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);

    /* A priority that is not one of the classes of the SDK. */
    ZeroMemory(&SetPriority, sizeof(SetPriority));
    SetPriority.hContext = High;
    SetPriority.Priority = D3DKMT_SCHEDULINGPRIORITYCLASS_REALTIME + 1;

    Status = pSetPriority(&SetPriority);
    ok(Status == STATUS_INVALID_PARAMETER,
       "D3DKMTSetContextSchedulingPriority with an invalid priority returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);

    /* A context that is not ours. */
    ZeroMemory(&GetPriority, sizeof(GetPriority));
    GetPriority.hContext = 0x12345678;

    Status = pGetPriority(&GetPriority);
    ok(Status == STATUS_INVALID_HANDLE,
       "D3DKMTGetContextSchedulingPriority with an invalid handle returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);

    /* The contexts go away with their handle. */
    ZeroMemory(&DestroyContext, sizeof(DestroyContext));
    DestroyContext.hContext = Low;
    Status = pDestroyContext(&DestroyContext);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyContext returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&GetPriority, sizeof(GetPriority));
    GetPriority.hContext = Low;
    Status = pGetPriority(&GetPriority);
    ok(Status == STATUS_INVALID_HANDLE,
       "D3DKMTGetContextSchedulingPriority with a destroyed context returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);

    ZeroMemory(&DestroyContext, sizeof(DestroyContext));
    DestroyContext.hContext = High;
    Status = pDestroyContext(&DestroyContext);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyContext returned 0x%lx, expected 0\n",
       (ULONG)Status);

    goto CleanupDevice;

CleanupContext:
    /* El segundo contexto no se pudo crear: el que sigue vivo es el
     * primero. */
    ZeroMemory(&DestroyContext, sizeof(DestroyContext));
    DestroyContext.hContext = Low;
    pDestroyContext(&DestroyContext);

CleanupDevice:
    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;
    pDestroyDevice(&DestroyDevice);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;
    pCloseAdapter(&CloseAdapter);

    ReleaseDC(NULL, hDc);
}
