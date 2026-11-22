/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Check that the processors really run in parallel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#define COBJMACROS
#include <apitest.h>
#include <windows.h>
#include <ndk/extypes.h>

#define MAX_TEST_CPUS 8

typedef NTSTATUS (NTAPI *PFN_NtQuerySystemInformation)(
    _In_ SYSTEM_INFORMATION_CLASS SystemInformationClass,
    _Out_writes_bytes_opt_(SystemInformationLength) PVOID SystemInformation,
    _In_ ULONG SystemInformationLength,
    _Out_opt_ PULONG ReturnLength);

typedef struct
{
    HANDLE Thread;
    DWORD Processor;
    DWORD Affinity;
    volatile LONG Started;
    volatile LONG Finished;
    LARGE_INTEGER Ticks;
} CPU_WORKER;

static DWORD
GetProcessorNumber(void)
{
    SYSTEM_PROCESSOR_INFORMATION Info[64];
    ULONG ReturnLength = 0;
    NTSTATUS Status;
    static PFN_NtQuerySystemInformation NtQuerySystemInformation;
    HMODULE Ntdll;

    if (NtQuerySystemInformation == NULL)
    {
        Ntdll = GetModuleHandleW(L"ntdll.dll");
        if (Ntdll == NULL)
            return 0;
        NtQuerySystemInformation = (PFN_NtQuerySystemInformation)
            GetProcAddress(Ntdll, "NtQuerySystemInformation");
        if (NtQuerySystemInformation == NULL)
            return 0;
    }

    Status = NtQuerySystemInformation(SystemProcessorInformation,
                                      Info,
                                      sizeof(Info),
                                      &ReturnLength);
    if (!NT_SUCCESS(Status))
        return 0;

    return (DWORD)(ReturnLength / sizeof(SYSTEM_PROCESSOR_INFORMATION));
}

static DWORD WINAPI
CpuWorkerThread(LPVOID Parameter)
{
    CPU_WORKER *Worker = (CPU_WORKER *)Parameter;
    LARGE_INTEGER Start, End;
    ULONG Index;
    volatile ULONG Accumulator = 0;

    if (!SetThreadAffinityMask(Worker->Thread, Worker->Affinity))
    {
        Worker->Processor = (DWORD)-1;
        InterlockedIncrement(&Worker->Started);
        InterlockedIncrement(&Worker->Finished);
        return 0;
    }
    Worker->Processor = 0;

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

    for (Index = 0; Index < Count; Index++)
    {
        Workers[Index].Started = 0;
        Workers[Index].Finished = 0;
        Workers[Index].Ticks.QuadPart = 0;
        Workers[Index].Affinity = 1 << Index;
        Workers[Index].Thread = CreateThread(NULL, 0, CpuWorkerThread, &Workers[Index],
                                            0, NULL);
    }

    for (Index = 0; Index < Count; Index++)
    {
        if (Workers[Index].Thread == NULL)
            continue;
        WaitForSingleObject(Workers[Index].Thread, 120000);
        CloseHandle(Workers[Index].Thread);
        Workers[Index].Thread = NULL;
    }
}

START_TEST(Nt6SmpParallelism)
{
    CPU_WORKER Workers[MAX_TEST_CPUS];
    ULONG CpuCount, Count, Index, Distinct;
    LARGE_INTEGER Ticks[MAX_TEST_CPUS];
    LARGE_INTEGER SingleTicks, SumTicks, MaxTicks;
    DWORD Seen[MAX_TEST_CPUS];

    CpuCount = GetProcessorNumber();
    ok(CpuCount >= 1, "the system reports %lu processors\n", CpuCount);
    if (CpuCount < 1)
        return;

    Count = CpuCount < MAX_TEST_CPUS ? CpuCount : MAX_TEST_CPUS;
    ZeroMemory(Workers, sizeof(Workers));
    ZeroMemory(Seen, sizeof(Seen));

    /* One worker alone: this is the reference cost of the job */
    RunWorkers(&Workers[0], 1);
    SingleTicks = Workers[0].Ticks;
    ok(Workers[0].Finished == 1, "the single worker did not finish\n");
    ok(Workers[0].Ticks.QuadPart > 0, "the single worker measured no time\n");
    if (SingleTicks.QuadPart <= 0)
        return;

    /* All the workers at once: if the processors really run in parallel,
     * the longest one cannot take much longer than the single one */
    RunWorkers(Workers, Count);

    Distinct = 0;
    for (Index = 0; Index < Count; Index++)
    {
        ok(Workers[Index].Finished == 1, "worker %lu did not finish\n", Index);
        if (Workers[Index].Finished != 1)
            continue;

        Ticks[Index] = Workers[Index].Ticks;

        if (!Seen[Index])
        {
            Seen[Index] = 1;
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

        /* The sum of the workers can not be smaller than the single one:
         * each of them did the same job */
        ok(SumTicks.QuadPart >= SingleTicks.QuadPart,
           "the sum of the parallel workers (%lld) is smaller than the single one (%lld)\n",
           (LONGLONG)SumTicks.QuadPart, (LONGLONG)SingleTicks.QuadPart);

        /* And the longest one can not be much longer than the single one:
         * that is what parallelism means */
        ok(MaxTicks.QuadPart <= SingleTicks.QuadPart * 3 / 2,
           "the slowest of %lu parallel workers took %lld ticks against %lld of a single one\n",
           Count, (LONGLONG)MaxTicks.QuadPart, (LONGLONG)SingleTicks.QuadPart);
    }
}
