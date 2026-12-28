/*
 * PROJECT:     ReactOS Gaming (NT6) tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Functions that kernel32 of NT 6.0 has and were stubs here
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o vista64.exe vista.c -lpsapi (and i686 for x86)
 */

#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <stdarg.h>

static unsigned int Tests, Failures;

static void check(int ok, const char *what, ...)
{
    va_list args;

    Tests++;
    if (!ok)
        Failures++;
    printf("%s ", ok ? "ok   " : "FALLO");
    va_start(args, what);
    vprintf(what, args);
    va_end(args);
    printf("\n");
    fflush(stdout);
}

static FARPROC find(const char *name)
{
    FARPROC proc = GetProcAddress(GetModuleHandleA("kernel32"), name);

    if (!proc)
        check(0, "%s no se exporta", name);
    return proc;
}
#define LOAD(ret, name, ...) ret (WINAPI *p##name)(__VA_ARGS__) = (void *)find(#name); if (!p##name) return

static void test_events(void)
{
    LOAD(HANDLE, CreateEventExW, LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
    LOAD(HANDLE, CreateEventExA, LPSECURITY_ATTRIBUTES, LPCSTR, DWORD, DWORD);
    LOAD(HANDLE, CreateMutexExW, LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
    LOAD(HANDLE, CreateMutexExA, LPSECURITY_ATTRIBUTES, LPCSTR, DWORD, DWORD);
    HANDLE a, b;

    a = pCreateEventExW(NULL, NULL, 2, EVENT_ALL_ACCESS);
    check(a && WaitForSingleObject(a, 0) == WAIT_OBJECT_0 && WaitForSingleObject(a, 0) == WAIT_TIMEOUT,
          "CreateEventExW automatico y activado");
    CloseHandle(a);
    a = pCreateEventExW(NULL, L"nt6-evento", 1, EVENT_ALL_ACCESS);
    check(a && GetLastError() == ERROR_SUCCESS, "CreateEventExW con nombre (error %lu)", GetLastError());
    b = pCreateEventExA(NULL, "nt6-evento", 1, SYNCHRONIZE);
    check(b && GetLastError() == ERROR_ALREADY_EXISTS, "CreateEventExA ya existe (error %lu)", GetLastError());
    SetEvent(a);
    check(WaitForSingleObject(b, 0) == WAIT_OBJECT_0 && WaitForSingleObject(b, 0) == WAIT_OBJECT_0, "es el mismo y es manual");
    SetLastError(0);
    check(!ResetEvent(b) && GetLastError() == ERROR_ACCESS_DENIED, "respeta el acceso pedido (error %lu)", GetLastError());
    CloseHandle(b);
    CloseHandle(a);
    SetLastError(0);
    check(!pCreateEventExW(NULL, NULL, 8, EVENT_ALL_ACCESS) && GetLastError() == ERROR_INVALID_PARAMETER, "opciones no validas");

    a = pCreateMutexExW(NULL, L"nt6-mutex", 1, MUTEX_ALL_ACCESS);
    check(a && ReleaseMutex(a) && !ReleaseMutex(a), "CreateMutexExW con dueno inicial");
    b = pCreateMutexExA(NULL, "nt6-mutex", 0, MUTEX_ALL_ACCESS);
    check(b && GetLastError() == ERROR_ALREADY_EXISTS, "CreateMutexExA ya existe");
    CloseHandle(a);
    CloseHandle(b);
}

static void test_error_mode(void)
{
    LOAD(BOOL, SetThreadErrorMode, DWORD, LPDWORD);
    LOAD(DWORD, GetThreadErrorMode, void);
    DWORD old = 0xdead;

    check(pSetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &old) && old == 0, "SetThreadErrorMode (antes %lx)", old);
    check(pGetThreadErrorMode() == (SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX), "GetThreadErrorMode %lx", pGetThreadErrorMode());
    check(pSetThreadErrorMode(0, &old) && old == (SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX), "lo repone (antes %lx)", old);
    SetLastError(0);
    check(!pSetThreadErrorMode(0x100, NULL) && GetLastError() == ERROR_INVALID_PARAMETER, "modo no valido");
}

static HANDLE PoolEvent, PoolSemaphore;
static LONG PoolLong = -1;
static VOID (WINAPI *pSetEventWhenCallbackReturns)(PTP_CALLBACK_INSTANCE, HANDLE);
static VOID (WINAPI *pReleaseSemaphoreWhenCallbackReturns)(PTP_CALLBACK_INSTANCE, HANDLE, DWORD);
static BOOL (WINAPI *pCallbackMayRunLong)(PTP_CALLBACK_INSTANCE);

static VOID CALLBACK pool_callback(PTP_CALLBACK_INSTANCE instance, PVOID context)
{
    PoolLong = pCallbackMayRunLong(instance);
    pReleaseSemaphoreWhenCallbackReturns(instance, PoolSemaphore, 3);
    pSetEventWhenCallbackReturns(instance, PoolEvent);
}

static void test_pool(void)
{
    LOAD(BOOL, TrySubmitThreadpoolCallback, PTP_SIMPLE_CALLBACK, PVOID, PTP_CALLBACK_ENVIRON);
    LONG count = -1;

    pSetEventWhenCallbackReturns = (void *)find("SetEventWhenCallbackReturns");
    pReleaseSemaphoreWhenCallbackReturns = (void *)find("ReleaseSemaphoreWhenCallbackReturns");
    pCallbackMayRunLong = (void *)find("CallbackMayRunLong");
    if (!pSetEventWhenCallbackReturns || !pReleaseSemaphoreWhenCallbackReturns || !pCallbackMayRunLong)
        return;

    PoolEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    PoolSemaphore = CreateSemaphoreA(NULL, 0, 10, NULL);
    check(pTrySubmitThreadpoolCallback(pool_callback, NULL, NULL), "TrySubmitThreadpoolCallback");
    check(WaitForSingleObject(PoolEvent, 5000) == WAIT_OBJECT_0, "SetEventWhenCallbackReturns");
    ReleaseSemaphore(PoolSemaphore, 1, &count);
    check(count == 3, "ReleaseSemaphoreWhenCallbackReturns (%ld)", count);
    check(PoolLong != -1, "CallbackMayRunLong (%ld)", PoolLong);
}

static HANDLE PipeServer;
static DWORD ReadError;

static DWORD WINAPI read_thread(void *arg)
{
    char buffer[16];
    DWORD bytes;

    SetLastError(0);
    if (!ReadFile(PipeServer, buffer, sizeof(buffer), &bytes, NULL))
        ReadError = GetLastError();
    return 0;
}

static void test_cancel(void)
{
    LOAD(BOOL, CancelSynchronousIo, HANDLE);
    LOAD(VOID, FlushProcessWriteBuffers, void);
    HANDLE client, thread;
    BOOL cancelled;
    int i;

    PipeServer = CreateNamedPipeA("\\\\.\\pipe\\nt6-vista", PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE, 1, 512, 512, 0, NULL);
    client = CreateFileA("\\\\.\\pipe\\nt6-vista", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    check(PipeServer != INVALID_HANDLE_VALUE && client != INVALID_HANDLE_VALUE, "tuberia");
    thread = CreateThread(NULL, 0, read_thread, NULL, 0, NULL);
    Sleep(300);
    cancelled = pCancelSynchronousIo(thread);
    check(cancelled, "CancelSynchronousIo (error %lu)", GetLastError());
    if (!cancelled)
        CloseHandle(client);
    check(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0 && ReadError == ERROR_OPERATION_ABORTED,
          "la lectura termina cancelada (error %lu)", ReadError);
    SetLastError(0);
    check(!pCancelSynchronousIo(GetCurrentThread()) && GetLastError() == ERROR_NOT_FOUND, "sin E/S pendiente (error %lu)", GetLastError());

    for (i = 0; i < 100; i++)
        pFlushProcessWriteBuffers();
    check(1, "FlushProcessWriteBuffers");
}

static void test_memory(void)
{
    LOAD(LPVOID, VirtualAllocExNuma, HANDLE, LPVOID, SIZE_T, DWORD, DWORD, DWORD);
    LOAD(LPVOID, MapViewOfFileExNuma, HANDLE, DWORD, DWORD, DWORD, SIZE_T, LPVOID, DWORD);
    LOAD(HANDLE, CreateFileMappingNumaW, HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR, DWORD);
    LOAD(BOOL, GetPhysicallyInstalledSystemMemory, PULONGLONG);
    MEMORYSTATUSEX status = { sizeof(status) };
    PROCESS_MEMORY_COUNTERS_EX counters = { sizeof(counters) };
    ULONGLONG installed = 0;
    HANDLE section;
    LONG *view;
    BOOL ok;

    view = pVirtualAllocExNuma(GetCurrentProcess(), NULL, 65536, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE, 0);
    check(view && !view[100], "VirtualAllocExNuma");
    VirtualFree(view, 0, MEM_RELEASE);
    SetLastError(0);
    check(!pVirtualAllocExNuma(GetCurrentProcess(), NULL, 65536, MEM_COMMIT, PAGE_READWRITE, 77) &&
          GetLastError() == ERROR_INVALID_PARAMETER, "nodo que no existe (error %lu)", GetLastError());
    section = pCreateFileMappingNumaW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 65536, NULL, NUMA_NO_PREFERRED_NODE);
    view = pMapViewOfFileExNuma(section, FILE_MAP_WRITE, 0, 0, 0, NULL, NUMA_NO_PREFERRED_NODE);
    check(section && view, "CreateFileMappingNumaW y MapViewOfFileExNuma");
    UnmapViewOfFile(view);
    CloseHandle(section);

    ok = GlobalMemoryStatusEx(&status);
    check(ok && status.ullAvailPhys && status.ullAvailPhys < status.ullTotalPhys && status.dwMemoryLoad <= 100 &&
          status.ullAvailVirtual && status.ullAvailVirtual < status.ullTotalVirtual && status.ullTotalPageFile,
          "GlobalMemoryStatusEx %lu%% de %lu MB, virtual %lu MB (error %lu)", status.dwMemoryLoad,
          (unsigned long)(status.ullTotalPhys >> 20), (unsigned long)(status.ullTotalVirtual >> 20), ok ? 0 : GetLastError());
    ok = GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&counters, sizeof(counters));
    check(ok && counters.WorkingSetSize && counters.PrivateUsage, "GetProcessMemoryInfo: privada %lu KB (error %lu)",
          (unsigned long)(counters.PrivateUsage >> 10), ok ? 0 : GetLastError());
    ok = pGetPhysicallyInstalledSystemMemory(&installed);
    check(ok && installed >= status.ullTotalPhys / 1024, "GetPhysicallyInstalledSystemMemory %lu MB (error %lu)",
          (unsigned long)(installed / 1024), ok ? 0 : GetLastError());
}

static LONG SuspendedValue;

static DWORD WINAPI count_thread(void *arg)
{
    for (;;)
        InterlockedIncrement(&SuspendedValue);
    return 0;
}

static void test_process(void)
{
    LOAD(BOOL, GetProcessDEPPolicy, HANDLE, LPDWORD, PBOOL);
    LOAD(DWORD, GetSystemDEPPolicy, void);
    LOAD(BOOL, SetStdHandleEx, DWORD, HANDLE, PHANDLE);
    LOAD(DWORD, Wow64SuspendThread, HANDLE);
    LOAD(BOOL, Wow64GetThreadContext, HANDLE, WOW64_CONTEXT *);
    DWORD flags = 0xdead, first;
    WOW64_CONTEXT context;
    BOOL permanent = 0xdead, ok;
    HANDLE thread, old = NULL, before = GetStdHandle(STD_ERROR_HANDLE);

    SetLastError(0);
    ok = pGetProcessDEPPolicy(GetCurrentProcess(), &flags, &permanent);
#ifdef _WIN64
    check(!ok && GetLastError() == ERROR_NOT_SUPPORTED, "GetProcessDEPPolicy solo para 32 bits (error %lu)", GetLastError());
#else
    check(ok && !(flags & ~3) && !(permanent & ~1), "GetProcessDEPPolicy %lx permanente %d (error %lu)", flags, permanent, GetLastError());
#endif
    check(pGetSystemDEPPolicy() <= 3, "GetSystemDEPPolicy %lu", pGetSystemDEPPolicy());
    check(pSetStdHandleEx(STD_ERROR_HANDLE, (HANDLE)0x1234, &old) && old == before &&
          GetStdHandle(STD_ERROR_HANDLE) == (HANDLE)0x1234, "SetStdHandleEx");
    SetStdHandle(STD_ERROR_HANDLE, before);

    thread = CreateThread(NULL, 0, count_thread, NULL, 0, NULL);
    Sleep(50);
    check(pWow64SuspendThread(thread) == 0, "Wow64SuspendThread");
    first = SuspendedValue;
    Sleep(50);
    check(first && first == (DWORD)SuspendedValue, "el hilo no avanza");
    memset(&context, 0, sizeof(context));
    context.ContextFlags = WOW64_CONTEXT_FULL;
    ok = pWow64GetThreadContext(thread, &context);
#ifdef _WIN64
    check(!ok, "Wow64GetThreadContext de un hilo de 64 bits falla (error %lu)", GetLastError());
#else
    check(ok && context.Eip && context.Esp, "Wow64GetThreadContext eip %lx (error %lu)", context.Eip, GetLastError());
#endif
    TerminateThread(thread, 0);
    CloseHandle(thread);
}

static void test_fail_fast(const char *self)
{
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    char line[MAX_PATH + 16];
    DWORD code = 0;

    sprintf(line, "\"%s\" fatal", self);
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
    {
        check(0, "CreateProcess %lu", GetLastError());
        return;
    }
    WaitForSingleObject(pi.hProcess, 20000);
    GetExitCodeProcess(pi.hProcess, &code);
    TerminateProcess(pi.hProcess, 0);
    check(code == 0xC0000602, "RaiseFailFastException termina el proceso (%lx)", code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static LONG CALLBACK swallow(EXCEPTION_POINTERS *pointers)
{
    ExitProcess(77);
}

static volatile LONG ApcRuns;
static VOID CALLBACK port_apc(ULONG_PTR arg) { (void)arg; ApcRuns++; }

static DWORD WINAPI port_waker(void *arg)
{
    HANDLE *h = arg;

    Sleep(300);
    QueueUserAPC(port_apc, h[0], 0);
    Sleep(300);
    PostQueuedCompletionStatus(h[1], 77, 7, (OVERLAPPED *)0x770);
    return 0;
}

static void test_ports(void)
{
    HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 0), h[2], thread;
    OVERLAPPED_ENTRY e[8];
    ULONG n = 99, i, good = 0;
    DWORD start;
    BOOL ok;

    ok = GetQueuedCompletionStatusEx(port, e, 8, &n, 50, FALSE);
    check(!ok && GetLastError() == WAIT_TIMEOUT, "GetQueuedCompletionStatusEx sin nada (%d, error %lu)", ok, GetLastError());
    for (i = 0; i < 5; i++) PostQueuedCompletionStatus(port, 100 + i, i, (OVERLAPPED *)(ULONG_PTR)(0x1000 + i * 16));
    ok = GetQueuedCompletionStatusEx(port, e, 3, &n, 1000, FALSE);
    check(ok && n == 3, "tres de cinco (%lu)", n);
    ok = GetQueuedCompletionStatusEx(port, e + 3, 5, &n, 1000, FALSE);
    check(ok && n == 2, "y las dos que quedan (%lu)", n);
    for (i = 0; i < 5; i++)
        good += e[i].lpCompletionKey == i && e[i].dwNumberOfBytesTransferred == 100 + i &&
                e[i].lpOverlapped == (OVERLAPPED *)(ULONG_PTR)(0x1000 + i * 16) && !e[i].Internal;
    check(good == 5, "contenido (%lu)", good);
    ok = GetQueuedCompletionStatusEx(port, e, 0, &n, 0, FALSE);
    check(!ok && GetLastError() == ERROR_INVALID_PARAMETER, "cero entradas (%d, error %lu)", ok, GetLastError());

    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h[0], 0, FALSE, DUPLICATE_SAME_ACCESS);
    h[1] = port;
    thread = CreateThread(NULL, 0, port_waker, h, 0, NULL);
    start = GetTickCount();
    ok = GetQueuedCompletionStatusEx(port, e, 8, &n, 5000, TRUE);
    check(!ok && GetLastError() == WAIT_IO_COMPLETION && ApcRuns == 1, "una APC corta la espera alertable (%d, error %lu, %lu ms)",
          ok, GetLastError(), GetTickCount() - start);
    ok = GetQueuedCompletionStatusEx(port, e, 8, &n, 5000, TRUE);
    check(ok && n == 1 && e[0].lpCompletionKey == 7 && e[0].dwNumberOfBytesTransferred == 77, "y despues llega lo del puerto (%lu)", n);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    CloseHandle(h[0]);
    CloseHandle(port);
}

int main(int argc, char **argv)
{
    if (argc > 1)
    {
        LOAD(void, RaiseFailFastException, PEXCEPTION_RECORD, PCONTEXT, DWORD) 1;
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        AddVectoredExceptionHandler(1, swallow);
        pRaiseFailFastException(NULL, NULL, 0);
        return 1;
    }

    test_events();
    test_error_mode();
    test_pool();
    test_cancel();
    test_ports();
    test_memory();
    test_process();
    test_fail_fast(argv[0]);
    printf("vista: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
