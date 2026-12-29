/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test the synchronization objects of dxgkrnl (R2)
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
typedef NTSTATUS (WINAPI *PD3DKMTCreateSynchronizationObject)(D3DKMT_CREATESYNCHRONIZATIONOBJECT *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroySynchronizationObject)(const D3DKMT_DESTROYSYNCHRONIZATIONOBJECT *);
typedef NTSTATUS (WINAPI *PD3DKMTSignalSynchronizationObject)(const D3DKMT_SIGNALSYNCHRONIZATIONOBJECT *);
typedef NTSTATUS (WINAPI *PD3DKMTWaitForSynchronizationObject)(D3DKMT_WAITFORSYNCHRONIZATIONOBJECT *);
typedef NTSTATUS (WINAPI *PDDKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);

/* The timeout of the wait is in units of 100ns. */
#define DXGKRNL_TIMEOUT_MS(Ms) ((UINT64)(Ms) * 10000)

/*
 * What the thread that waits needs: the object to wait on and the status
 * that the wait answered.
 */
typedef struct _WAIT_THREAD_DATA
{
    UINT hAdapter;
    UINT hSyncObject;
    NTSTATUS Status;
    /* The thread says that it is about to wait, so that the object is
     * destroyed when the wait is pending (and not before). */
    HANDLE Started;
} WAIT_THREAD_DATA;

static
DWORD
WINAPI
WaitThread(
    LPVOID Parameter)
{
    WAIT_THREAD_DATA *Data = (WAIT_THREAD_DATA *)Parameter;
    PD3DKMTWaitForSynchronizationObject pWaitForSynchronizationObject;
    HMODULE hGdi32;
    D3DKMT_WAITFORSYNCHRONIZATIONOBJECT Wait;

    hGdi32 = GetModuleHandleW(L"gdi32.dll");
    if (!hGdi32)
        return 1;

    pWaitForSynchronizationObject =
        (PD3DKMTWaitForSynchronizationObject)GetProcAddress(hGdi32, "D3DKMTWaitForSynchronizationObject");
    if (!pWaitForSynchronizationObject)
        return 1;

    ZeroMemory(&Wait, sizeof(Wait));
    Wait.hAdapter = Data->hAdapter;
    Wait.hContext = 0;
    Wait.ObjectCount = 1;
    Wait.ObjectHandleArray[0] = Data->hSyncObject;
    Wait.WaitFlags = D3DKMT_WAIT_ALL | D3DKMT_WAIT_TIMEOUT;
    /* The wait has to be long enough for the object to be destroyed while it
     * is pending, and short enough for the test not to hang if the
     * cancellation does not work. */
    Wait.Timeout = DXGKRNL_TIMEOUT_MS(10000);

    SetEvent(Data->Started);

    Data->Status = pWaitForSynchronizationObject(&Wait);

    return 0;
}

START_TEST(DxgkrnlSync)
{
    HMODULE hGdi32;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTCreateSynchronizationObject pCreateSynchronizationObject;
    PD3DKMTDestroySynchronizationObject pDestroySynchronizationObject;
    PD3DKMTSignalSynchronizationObject pSignalSynchronizationObject;
    PD3DKMTWaitForSynchronizationObject pWaitForSynchronizationObject;
    PDDKMTCloseAdapter pCloseAdapter;
    D3DKMT_OPENADAPTERFROMHDC FromHdc;
    D3DKMT_CREATEDEVICE CreateDevice;
    D3DKMT_DESTROYDEVICE DestroyDevice;
    D3DKMT_CLOSEADAPTER CloseAdapter;
    D3DKMT_CREATESYNCHRONIZATIONOBJECT CreateSync;
    D3DKMT_DESTROYSYNCHRONIZATIONOBJECT DestroySync;
    D3DKMT_SIGNALSYNCHRONIZATIONOBJECT SignalSync;
    D3DKMT_WAITFORSYNCHRONIZATIONOBJECT WaitSync;
    WAIT_THREAD_DATA ThreadData;
    HANDLE hThread = NULL;
    HANDLE hStarted = NULL;
    HDC hDc;
    NTSTATUS Status;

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
    pCreateSynchronizationObject =
        (PD3DKMTCreateSynchronizationObject)GetProcAddress(hGdi32, "D3DKMTCreateSynchronizationObject");
    pDestroySynchronizationObject =
        (PD3DKMTDestroySynchronizationObject)GetProcAddress(hGdi32, "D3DKMTDestroySynchronizationObject");
    pSignalSynchronizationObject =
        (PD3DKMTSignalSynchronizationObject)GetProcAddress(hGdi32, "D3DKMTSignalSynchronizationObject");
    pWaitForSynchronizationObject =
        (PD3DKMTWaitForSynchronizationObject)GetProcAddress(hGdi32, "D3DKMTWaitForSynchronizationObject");
    pCloseAdapter =
        (PDDKMTCloseAdapter)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");

    ok(pOpenAdapterFromHdc && pCreateDevice && pDestroyDevice &&
       pCreateSynchronizationObject && pDestroySynchronizationObject &&
       pSignalSynchronizationObject && pWaitForSynchronizationObject && pCloseAdapter,
       "gdi32.dll does not export the D3DKMT calls of the synchronization objects\n");
    if (!pOpenAdapterFromHdc || !pCreateDevice || !pDestroyDevice ||
        !pCreateSynchronizationObject || !pDestroySynchronizationObject ||
        !pSignalSynchronizationObject || !pWaitForSynchronizationObject || !pCloseAdapter)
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

    /* The device: the objects of synchronization hang from it. */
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
     * The object: a semaphore with a count of one and no signal yet.
     */
    ZeroMemory(&CreateSync, sizeof(CreateSync));
    CreateSync.hDevice = CreateDevice.hDevice;
    CreateSync.Info.Type = D3DDDI_SEMAPHORE;
    CreateSync.Info.Semaphore.MaxCount = 1;
    CreateSync.Info.Semaphore.InitialCount = 0;

    Status = pCreateSynchronizationObject(&CreateSync);
    if (Status == STATUS_NOT_SUPPORTED || Status == STATUS_PROCEDURE_NOT_FOUND)
    {
        /* Without dxgkrnl there are no synchronization objects: the
         * emulation of user mode does not have them either. */
        skip("The synchronization objects of dxgkrnl are not available on this system\n");
        goto CleanupDevice;
    }
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateSynchronizationObject returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
        goto CleanupDevice;

    ok(CreateSync.hSyncObject != 0,
       "D3DKMTCreateSynchronizationObject returned an empty object handle\n");

    /*
     * A wait that has nothing to wait for gives up when the deadline
     * expires.
     */
    ZeroMemory(&WaitSync, sizeof(WaitSync));
    WaitSync.hAdapter = FromHdc.hAdapter;
    WaitSync.ObjectCount = 1;
    WaitSync.ObjectHandleArray[0] = CreateSync.hSyncObject;
    WaitSync.WaitFlags = D3DKMT_WAIT_ALL | D3DKMT_WAIT_TIMEOUT;
    WaitSync.Timeout = DXGKRNL_TIMEOUT_MS(500);

    Status = pWaitForSynchronizationObject(&WaitSync);
    ok(Status == STATUS_TIMEOUT,
       "D3DKMTWaitForSynchronizationObject without a signal returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_TIMEOUT);

    /* The signal releases the wait. */
    ZeroMemory(&SignalSync, sizeof(SignalSync));
    SignalSync.hContext = 0;
    SignalSync.ObjectCount = 1;
    SignalSync.ObjectHandleArray[0] = CreateSync.hSyncObject;

    Status = pSignalSynchronizationObject(&SignalSync);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSignalSynchronizationObject returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&WaitSync, sizeof(WaitSync));
    WaitSync.hAdapter = FromHdc.hAdapter;
    WaitSync.ObjectCount = 1;
    WaitSync.ObjectHandleArray[0] = CreateSync.hSyncObject;
    WaitSync.WaitFlags = D3DKMT_WAIT_ALL | D3DKMT_WAIT_TIMEOUT;
    WaitSync.Timeout = DXGKRNL_TIMEOUT_MS(500);

    Status = pWaitForSynchronizationObject(&WaitSync);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTWaitForSynchronizationObject after the signal returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(WaitSync.SignalCount == 1,
       "The wait consumed %lu signals, expected 1\n",
       WaitSync.SignalCount);

    /* A handle that is not an object of synchronization is rejected. */
    ZeroMemory(&WaitSync, sizeof(WaitSync));
    WaitSync.hAdapter = FromHdc.hAdapter;
    WaitSync.ObjectCount = 1;
    WaitSync.ObjectHandleArray[0] = 0xdeadbeef;
    WaitSync.WaitFlags = D3DKMT_WAIT_ALL | D3DKMT_WAIT_TIMEOUT;
    WaitSync.Timeout = DXGKRNL_TIMEOUT_MS(500);

    Status = pWaitForSynchronizationObject(&WaitSync);
    ok(Status == STATUS_INVALID_HANDLE,
       "D3DKMTWaitForSynchronizationObject with an invalid object returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);

    /* The first object goes back. */
    ZeroMemory(&DestroySync, sizeof(DestroySync));
    DestroySync.hSyncObject = CreateSync.hSyncObject;

    Status = pDestroySynchronizationObject(&DestroySync);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroySynchronizationObject returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /*
     * The cancellation: a thread waits on an object and the device of the
     * object is destroyed. The wait is canceled and the thread gets
     * STATUS_CANCELLED.
     */
    ZeroMemory(&CreateSync, sizeof(CreateSync));
    CreateSync.hDevice = CreateDevice.hDevice;
    CreateSync.Info.Type = D3DDDI_SYNCHRONIZATION_MUTEX;
    CreateSync.Info.SynchronizationMutex.InitialState = FALSE;

    Status = pCreateSynchronizationObject(&CreateSync);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateSynchronizationObject (the second one) returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
        goto CleanupDevice;

    ZeroMemory(&ThreadData, sizeof(ThreadData));
    ThreadData.hAdapter = FromHdc.hAdapter;
    ThreadData.hSyncObject = CreateSync.hSyncObject;
    ThreadData.Status = STATUS_UNSUCCESSFUL;

    hStarted = CreateEvent(NULL, TRUE, FALSE, NULL);
    ok(hStarted != NULL, "CreateEvent failed with error %lu\n", GetLastError());
    if (!hStarted)
        goto CleanupDevice;

    ThreadData.Started = hStarted;

    hThread = CreateThread(NULL, 0, WaitThread, &ThreadData, 0, NULL);
    ok(hThread != NULL, "CreateThread failed with error %lu\n", GetLastError());
    if (!hThread)
        goto CleanupDevice;

    /* The thread is about to wait. */
    WaitForSingleObject(hStarted, INFINITE);

    /*
     * The thread says that it is about to wait before it enters the wait, so
     * the wait has to have time to be registered in the object: otherwise the
     * device could be destroyed before the wait starts and the wait would
     * fail with an invalid handle instead of being canceled.
     */
    Sleep(500);

    /* The device goes away with its objects: the wait is canceled. */
    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;

    Status = pDestroyDevice(&DestroyDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);

    WaitForSingleObject(hThread, INFINITE);

    if (ThreadData.Status == STATUS_INVALID_HANDLE)
    {
        /* The wait did not start before the device was destroyed. */
        ok(FALSE,
           "The wait did not start before the device was destroyed\n");
    }
    else
    {
        ok(ThreadData.Status == STATUS_CANCELLED,
           "The wait of the destroyed object returned 0x%lx, expected 0x%lx\n",
           (ULONG)ThreadData.Status, (ULONG)STATUS_CANCELLED);
    }

    CloseHandle(hThread);
    hThread = NULL;

    /* The device is already gone: only the adapter is left. */
    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;

    Status = pCloseAdapter(&CloseAdapter);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
       (ULONG)Status);

    if (hStarted)
        CloseHandle(hStarted);

    ReleaseDC(NULL, hDc);
    return;

CleanupDevice:

    if (hThread)
    {
        WaitForSingleObject(hThread, INFINITE);
        CloseHandle(hThread);
    }

    if (hStarted)
        CloseHandle(hStarted);

    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;
    pDestroyDevice(&DestroyDevice);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;
    pCloseAdapter(&CloseAdapter);

    ReleaseDC(NULL, hDc);
}
