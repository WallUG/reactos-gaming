/*
 * PROJECT:     ReactOS Gaming (NT6) tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Latency and throughput of the scheduler with several processors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o smp64.exe smp.c (and i686 for x86)
 */

#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <stdio.h>
#include <string.h>

static unsigned int Tests, Failures, Processors;
static LARGE_INTEGER Frequency;

static double now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1e6 / (double)Frequency.QuadPart;
}

static void check(int ok, const char *what, double value, const char *unit, double limit)
{
    Tests++;
    if (!ok)
        Failures++;
    printf("%s %-46s %10.1f %s (limite %.0f)\n", ok ? "ok   " : "FALLO", what, value, unit, limit);
}

static HANDLE Ping, Pong;
static volatile LONG Stop;
static DWORD_PTR WorkerMask;

static DWORD WINAPI ponger(void *arg)
{
    (void)arg;
    if (WorkerMask) SetThreadAffinityMask(GetCurrentThread(), WorkerMask);
    for (;;)
    {
        WaitForSingleObject(Ping, INFINITE);
        if (Stop) return 0;
        SetEvent(Pong);
    }
}

/* Round trip of two threads that wake each other up */
static void ping_pong(const char *what, DWORD_PTR mine, DWORD_PTR other, double limit)
{
    HANDLE thread;
    double start, worst = 0;
    int n = 0;

    Stop = 0;
    WorkerMask = other;
    Ping = CreateEventW(NULL, FALSE, FALSE, NULL);
    Pong = CreateEventW(NULL, FALSE, FALSE, NULL);
    SetThreadAffinityMask(GetCurrentThread(), mine ? mine : ((DWORD_PTR)1 << Processors) - 1);
    thread = CreateThread(NULL, 0, ponger, NULL, 0, NULL);
    start = now();
    while (now() - start < 1500000)
    {
        double t = now();
        SetEvent(Ping);
        WaitForSingleObject(Pong, INFINITE);
        t = now() - t;
        if (t > worst) worst = t;
        n++;
    }
    start = now() - start;
    Stop = 1;
    SetEvent(Ping);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    CloseHandle(Ping);
    CloseHandle(Pong);
    SetThreadAffinityMask(GetCurrentThread(), ((DWORD_PTR)1 << Processors) - 1);
    check(start / n < limit, what, start / n, "us", limit);
    printf("       la peor: %.1f us\n", worst);
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_USER) return w + 1;
    return DefWindowProcW(window, message, w, l);
}

static HWND Window;

static DWORD WINAPI window_thread(void *arg)
{
    WNDCLASSW c = { 0 };
    MSG m;

    c.lpfnWndProc = window_proc;
    c.lpszClassName = L"smp";
    RegisterClassW(&c);
    Window = CreateWindowW(L"smp", L"smp", 0, 0, 0, 1, 1, HWND_MESSAGE, NULL, NULL, NULL);
    SetEvent(arg);
    while (GetMessageW(&m, NULL, 0, 0) > 0) DispatchMessageW(&m);
    return 0;
}

static void messages(void)
{
    HANDLE ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE thread;
    DWORD id;
    double start;
    int n = 0;

    thread = CreateThread(NULL, 0, window_thread, ready, 0, &id);
    WaitForSingleObject(ready, INFINITE);
    start = now();
    while (now() - start < 1500000) { SendMessageW(Window, WM_USER, n, 0); n++; }
    start = now() - start;
    check(start / n < 200, "SendMessage a otro hilo", start / n, "us", 200);
    PostThreadMessageW(id, WM_QUIT, 0, 0);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    CloseHandle(ready);
}

static DWORD WINAPI nothing(void *arg) { (void)arg; return 0; }

static void threads(void)
{
    double start = now();
    int i;

    for (i = 0; i < 500; i++)
    {
        HANDLE t = CreateThread(NULL, 0, nothing, NULL, 0, NULL);
        WaitForSingleObject(t, INFINITE);
        CloseHandle(t);
    }
    start = (now() - start) / i;
    check(start < 1000, "crear un hilo y esperarlo", start, "us", 1000);
}

static void processes(void)
{
    WCHAR self[MAX_PATH], command[MAX_PATH + 16];
    double start;
    int i;

    GetModuleFileNameW(NULL, self, MAX_PATH);
    wsprintfW(command, L"\"%s\" hijo", self);
    start = now();
    for (i = 0; i < 20; i++)
    {
        STARTUPINFOW si = { sizeof(si) };
        PROCESS_INFORMATION pi;

        if (!CreateProcessW(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) break;
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    start = (now() - start) / (i ? i : 1);
    check(i == 20 && start < 100000, "crear un proceso y esperarlo", start, "us", 100000);
}

static DWORD WINAPI memory_worker(void *arg)
{
    volatile LONG *count = arg;
    int i;

    while (!Stop)
    {
        char *p = VirtualAlloc(NULL, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

        if (!p) break;
        for (i = 0; i < 0x40000; i += 4096) p[i] = 1;
        VirtualFree(p, 0, MEM_RELEASE);
        InterlockedIncrement(count);
    }
    return 0;
}

static DWORD WINAPI compute_worker(void *arg)
{
    volatile LONG *count = arg;
    double x = 1.5;
    int i;

    while (!Stop)
    {
        for (i = 0; i < 20000; i++) x = x * 1.0000001 + 0.5 / x;
        InterlockedIncrement(count);
    }
    return x > 1e300;
}

/* Work of n threads in one second */
static double together(LPTHREAD_START_ROUTINE worker, unsigned int n)
{
    HANDLE thread[64];
    volatile LONG count = 0;
    double start;
    unsigned int i;

    Stop = 0;
    start = now();
    for (i = 0; i < n; i++) thread[i] = CreateThread(NULL, 0, worker, (void *)&count, 0, NULL);
    Sleep(1000);
    Stop = 1;
    WaitForMultipleObjects(n, thread, TRUE, INFINITE);
    start = now() - start;
    for (i = 0; i < n; i++) CloseHandle(thread[i]);
    return count * 1e6 / start;
}

int main(int argc, char **argv)
{
    SYSTEM_INFO si;
    double one, all, start;
    int i;

    if (argc > 1 && !strcmp(argv[1], "hijo")) return 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    QueryPerformanceFrequency(&Frequency);
    GetSystemInfo(&si);
    Processors = si.dwNumberOfProcessors;
    printf("%u procesadores\n", Processors);

    /* One part alone and for longer, to look at it with a profiler */
    if (argc > 1 && !strcmp(argv[1], "memoria"))
    {
        for (i = 0; i < 40; i++) printf("%.0f\n", together(memory_worker, 1));
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "procesos"))
    {
        for (i = 0; i < 20; i++) processes();
        return 0;
    }

    ping_pong("ida y vuelta en la misma CPU", 1, 1, 60);
    if (Processors > 1)
    {
        ping_pong("ida y vuelta entre dos CPU", 1, 2, 120);
        ping_pong("ida y vuelta entre dos CPU, al reves", 2, 1, 120);
    }
    ping_pong("ida y vuelta sin afinidad", 0, 0, 120);
    messages();
    threads();
    processes();

    start = now();
    for (i = 0; i < 50; i++) Sleep(1);
    start = (now() - start) / i;
    check(start < 20000, "Sleep(1)", start, "us", 20000);

    one = together(compute_worker, 1);
    all = together(compute_worker, Processors);
    check(all > one * Processors * 0.7, "calculo repartido, veces", all / one, "x", Processors * 0.7);
    one = together(memory_worker, 1);
    all = together(memory_worker, Processors);
    printf("       pedir, tocar y soltar 256 KB: %.0f por segundo con un hilo, %.0f con %u\n", one, all, Processors);
    check(one > 2000 && all > 2000, "memoria nueva por segundo", all, "", 2000);
    printf("smp: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
