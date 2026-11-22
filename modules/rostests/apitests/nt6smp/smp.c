/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Check that the processors really run in parallel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#define COBJMACROS
#include <stdio.h>
#include <apitest.h>
#include <windows.h>
#include <ndk/extypes.h>

#define MAX_TEST_CPUS 8

typedef DWORD (WINAPI *PFN_GetCurrentProcessorNumber)(void);

typedef struct
{
    HANDLE Thread;
    HANDLE GoEvent;
    volatile LONG *ReadyCount;
    DWORD Processor;
    DWORD Affinity;
    volatile LONG Started;
    volatile LONG Finished;
    LARGE_INTEGER Ticks;
} CPU_WORKER;

static DWORD
GetProcessorCount(void)
{
    SYSTEM_INFO Info;

    ZeroMemory(&Info, sizeof(Info));
    GetSystemInfo(&Info);
    return Info.dwNumberOfProcessors;
}

static DWORD
QueryCurrentCpu(void)
{
    static PFN_GetCurrentProcessorNumber pGetCurrentProcessorNumber;
    static BOOL Checked;

    if (!Checked)
    {
        HMODULE Kernel32 = GetModuleHandleW(L"kernel32.dll");
        if (Kernel32 != NULL)
        {
            pGetCurrentProcessorNumber = (PFN_GetCurrentProcessorNumber)
                GetProcAddress(Kernel32, "GetCurrentProcessorNumber");
        }
        Checked = TRUE;
    }

    if (pGetCurrentProcessorNumber != NULL)
        return pGetCurrentProcessorNumber();

    return 0;
}

static DWORD WINAPI
CpuWorkerThread(LPVOID Parameter)
{
    CPU_WORKER *Worker = (CPU_WORKER *)Parameter;
    LARGE_INTEGER Start, End;
    ULONG Index;
    volatile ULONG Accumulator = 0;

    if (!SetThreadAffinityMask(GetCurrentThread(), Worker->Affinity))
    {
        Worker->Processor = (DWORD)-1;
        InterlockedIncrement(Worker->ReadyCount);
        InterlockedIncrement(&Worker->Started);
        InterlockedIncrement(&Worker->Finished);
        return 0;
    }
    SwitchToThread();
    Worker->Processor = QueryCurrentCpu();

    InterlockedIncrement(Worker->ReadyCount);
    if (Worker->GoEvent != NULL)
        WaitForSingleObject(Worker->GoEvent, 30000);

    InterlockedIncrement(&Worker->Started);

    QueryPerformanceCounter(&Start);
    for (Index = 0; Index < 40000000UL; Index++)
    {
        Accumulator += Index ^ (Accumulator >> 3);
    }
    QueryPerformanceCounter(&End);

    Worker->Ticks.QuadPart = End.QuadPart - Start.QuadPart;
    InterlockedIncrement(&Worker->Finished);

    return 0;
}

static void
RunWorkers(CPU_WORKER *Workers, ULONG Count)
{
    ULONG Index;
    HANDLE GoEvent;
    volatile LONG ReadyCount = 0;
    ULONG WaitMs;

    GoEvent = CreateEventW(NULL, TRUE, FALSE, NULL);

    for (Index = 0; Index < Count; Index++)
    {
        Workers[Index].Started = 0;
        Workers[Index].Finished = 0;
        Workers[Index].Ticks.QuadPart = 0;
        Workers[Index].Processor = (DWORD)-1;
        Workers[Index].Affinity = 1UL << Index;
        Workers[Index].GoEvent = GoEvent;
        Workers[Index].ReadyCount = &ReadyCount;
        Workers[Index].Thread = CreateThread(NULL, 0, CpuWorkerThread, &Workers[Index],
                                             0, NULL);
    }

    for (WaitMs = 0; WaitMs < 30000 && (ULONG)ReadyCount < Count; WaitMs += 10)
        Sleep(10);

    if (GoEvent != NULL)
        SetEvent(GoEvent);

    for (Index = 0; Index < Count; Index++)
    {
        if (Workers[Index].Thread == NULL)
            continue;
        WaitForSingleObject(Workers[Index].Thread, 120000);
        CloseHandle(Workers[Index].Thread);
        Workers[Index].Thread = NULL;
    }

    if (GoEvent != NULL)
        CloseHandle(GoEvent);
}

START_TEST(Nt6SmpParallelism)
{
    CPU_WORKER Workers[MAX_TEST_CPUS];
    ULONG CpuCount, Count, Index, Distinct;
    LARGE_INTEGER Ticks[MAX_TEST_CPUS];
    LARGE_INTEGER SingleTicks, SumTicks, MaxTicks;
    DWORD Seen[MAX_TEST_CPUS];

    CpuCount = GetProcessorCount();
    trace("Nt6SmpParallelism: %lu processors detected\n", CpuCount);
    ok(CpuCount >= 1, "the system reports %lu processors\n", CpuCount);
    if (CpuCount < 1)
        return;

    Count = CpuCount < MAX_TEST_CPUS ? CpuCount : MAX_TEST_CPUS;
    ZeroMemory(Workers, sizeof(Workers));
    ZeroMemory(Seen, sizeof(Seen));

    RunWorkers(&Workers[0], 1);
    SingleTicks = Workers[0].Ticks;
    ok(Workers[0].Finished == 1, "the single worker did not finish\n");
    ok(Workers[0].Ticks.QuadPart > 0, "the single worker measured no time\n");
    if (SingleTicks.QuadPart <= 0)
        return;

    RunWorkers(Workers, Count);

    Distinct = 0;
    for (Index = 0; Index < Count; Index++)
    {
        ok(Workers[Index].Finished == 1, "worker %lu did not finish\n", Index);
        if (Workers[Index].Finished != 1)
            continue;

        Ticks[Index] = Workers[Index].Ticks;
        trace("worker %lu: cpu=%lu ticks=%I64d\n",
              Index, Workers[Index].Processor, (LONGLONG)Ticks[Index].QuadPart);

        if (Workers[Index].Processor < MAX_TEST_CPUS && !Seen[Workers[Index].Processor])
        {
            Seen[Workers[Index].Processor] = 1;
            Distinct++;
        }
    }

    if (Count > 1)
    {
        ok(Distinct == Count,
           "only %lu of %lu workers ran on a different processor\n",
           Distinct, Count);

        SumTicks.QuadPart = Ticks[0].QuadPart;
        MaxTicks.QuadPart = Ticks[0].QuadPart;
        for (Index = 1; Index < Count; Index++)
        {
            SumTicks.QuadPart += Ticks[Index].QuadPart;
            if (Ticks[Index].QuadPart > MaxTicks.QuadPart)
                MaxTicks.QuadPart = Ticks[Index].QuadPart;
        }

        ok(SumTicks.QuadPart >= SingleTicks.QuadPart,
           "the sum of the parallel workers (%I64d) is smaller than the single one (%I64d)\n",
           (LONGLONG)SumTicks.QuadPart, (LONGLONG)SingleTicks.QuadPart);

        ok(MaxTicks.QuadPart <= SingleTicks.QuadPart * 3 / 2,
           "the slowest of %lu parallel workers took %I64d ticks against %I64d of a single one\n",
           Count, (LONGLONG)MaxTicks.QuadPart, (LONGLONG)SingleTicks.QuadPart);
    }
}

static DWORD WINAPI
KdContentionWorker(LPVOID Parameter)
{
    CPU_WORKER *Worker = (CPU_WORKER *)Parameter;
    ULONG Iter;
    CHAR Msg[64];

    if (!SetThreadAffinityMask(GetCurrentThread(), Worker->Affinity))
    {
        Worker->Processor = (DWORD)-1;
        InterlockedIncrement(Worker->ReadyCount);
        InterlockedIncrement(&Worker->Finished);
        return 0;
    }
    SwitchToThread();
    Worker->Processor = QueryCurrentCpu();

    InterlockedIncrement(Worker->ReadyCount);
    if (Worker->GoEvent != NULL)
        WaitForSingleObject(Worker->GoEvent, 30000);

    InterlockedIncrement(&Worker->Started);

    for (Iter = 0; Iter < 40; Iter++)
    {
        sprintf(Msg, "KDCONT cpu=%lu iter=%lu\n", Worker->Processor, Iter);
        OutputDebugStringA(Msg);
    }

    InterlockedIncrement(&Worker->Finished);
    return 0;
}

START_TEST(Nt6SmpKdContention)
{
    CPU_WORKER Workers[MAX_TEST_CPUS];
    ULONG CpuCount, Count, Index, WaitMs;
    HANDLE GoEvent;
    volatile LONG ReadyCount = 0;

    CpuCount = GetProcessorCount();
    ok(CpuCount >= 1, "the system reports %lu processors\n", CpuCount);
    if (CpuCount < 1)
        return;

    Count = CpuCount < MAX_TEST_CPUS ? CpuCount : MAX_TEST_CPUS;
    ZeroMemory(Workers, sizeof(Workers));

    GoEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    for (Index = 0; Index < Count; Index++)
    {
        Workers[Index].Processor = (DWORD)-1;
        Workers[Index].Affinity = 1UL << Index;
        Workers[Index].GoEvent = GoEvent;
        Workers[Index].ReadyCount = &ReadyCount;
        Workers[Index].Thread = CreateThread(NULL, 0, KdContentionWorker, &Workers[Index],
                                             0, NULL);
        ok(Workers[Index].Thread != NULL, "failed to create worker %lu\n", Index);
    }

    for (WaitMs = 0; WaitMs < 30000 && (ULONG)ReadyCount < Count; WaitMs += 10)
        Sleep(10);

    if (GoEvent != NULL)
        SetEvent(GoEvent);

    for (Index = 0; Index < Count; Index++)
    {
        DWORD WaitResult;
        if (Workers[Index].Thread == NULL)
            continue;
        WaitResult = WaitForSingleObject(Workers[Index].Thread, 120000);
        ok(WaitResult == WAIT_OBJECT_0, "worker %lu wait returned %lu\n", Index, WaitResult);
        ok(Workers[Index].Finished == 1, "worker %lu did not finish\n", Index);
        CloseHandle(Workers[Index].Thread);
    }

    if (GoEvent != NULL)
        CloseHandle(GoEvent);
}
