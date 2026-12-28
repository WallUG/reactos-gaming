/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Memory counters of a process: private commit and private working set
 */
#include <windows.h>
#include <winternl.h>
#include <psapi.h>
#include <stdio.h>

#define MB (1024 * 1024)

static int tests, failures;
#define ok(cond, ...) do { ++tests; if (!(cond)) { ++failures; printf("FALLO linea %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

/* The start of SYSTEM_PROCESS_INFORMATION, as Windows Vista returns it */
typedef struct
{
    ULONG Next, Threads;
    LARGE_INTEGER PrivateWorkingSet;
    ULONG HardFaults, ThreadsHighWatermark;
    ULONGLONG CycleTime;
    LARGE_INTEGER CreateTime, UserTime, KernelTime;
    UNICODE_STRING Name;
    LONG BasePriority;
    HANDLE ProcessId, ParentId;
    ULONG HandleCount, SessionId;
    ULONG_PTR PageDirectoryBase;
    SIZE_T PeakVirtualSize, VirtualSize;
    ULONG PageFaults;
    SIZE_T PeakWorkingSet, WorkingSet, Quotas[4], PagefileUsage, PeakPagefileUsage, PrivatePageCount;
} PROCESS_INFO;

typedef struct { SIZE_T commit, pagefile, ws, spiPrivate, spiPagefile, spiWs, spiPrivateWs; } COUNTERS;

static COUNTERS query(void)
{
    NTSTATUS (WINAPI *QuerySystem)(int, void *, ULONG, ULONG *) = (void *)GetProcAddress(GetModuleHandleA("ntdll"), "NtQuerySystemInformation");
    static BYTE buffer[512 * 1024];
    PROCESS_MEMORY_COUNTERS_EX pmc = { sizeof(pmc) };
    PROCESS_INFO *info = (PROCESS_INFO *)buffer;
    COUNTERS c = { 0 };

    ok(GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof(pmc)), "GetProcessMemoryInfo %lu", GetLastError());
    c.commit = pmc.PrivateUsage;
    c.pagefile = pmc.PagefileUsage;
    c.ws = pmc.WorkingSetSize;
    ok(!QuerySystem(5, buffer, sizeof(buffer), NULL), "NtQuerySystemInformation");
    while (info->ProcessId != (HANDLE)(ULONG_PTR)GetCurrentProcessId() && info->Next)
        info = (PROCESS_INFO *)((BYTE *)info + info->Next);
    c.spiPrivate = info->PrivatePageCount;
    c.spiPagefile = info->PagefileUsage;
    c.spiWs = info->WorkingSet;
    c.spiPrivateWs = (SIZE_T)info->PrivateWorkingSet.QuadPart;
    return c;
}

#define close(a, b) ((SSIZE_T)((a) - (b)) < 2 * MB && (SSIZE_T)((a) - (b)) > -2 * MB)

/* VirtualFree does not release a part of a block; the native function does */
static LONG release(void *address, SIZE_T size)
{
    LONG (WINAPI *Free)(HANDLE, void **, SIZE_T *, ULONG) = (void *)GetProcAddress(GetModuleHandleA("ntdll"), "NtFreeVirtualMemory");
    return Free(GetCurrentProcess(), &address, &size, MEM_RELEASE);
}

int main(void)
{
    COUNTERS a, b, c, d;
    BYTE *p;
    SIZE_T i;

    a = query();
    a = query();
    ok(a.commit > 40 * 1024 && a.commit < 64 * MB, "comprometida %Iu", a.commit);
    ok(a.pagefile == a.commit, "PagefileUsage %Iu y PrivateUsage %Iu", a.pagefile, a.commit);
    ok(close(a.spiPrivate, a.commit), "PrivatePageCount %Iu y PrivateUsage %Iu", a.spiPrivate, a.commit);
    ok(a.spiPagefile == a.spiPrivate, "PagefileUsage del sistema %Iu y %Iu", a.spiPagefile, a.spiPrivate);
    ok(close(a.spiWs, a.ws), "conjunto de trabajo %Iu y %Iu", a.spiWs, a.ws);
    ok(a.spiPrivateWs > 50 * 1024 && a.spiPrivateWs <= a.spiWs, "privado %Iu de %Iu", a.spiPrivateWs, a.spiWs);

    p = VirtualAlloc(NULL, 64 * MB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ok(p != NULL, "VirtualAlloc %lu", GetLastError());
    b = query();
    ok(close(b.commit, a.commit + 64 * MB), "comprometer 64 MB: de %Iu a %Iu", a.commit, b.commit);
    ok(close(b.spiPrivate, a.spiPrivate + 64 * MB), "PrivatePageCount: de %Iu a %Iu", a.spiPrivate, b.spiPrivate);
    ok(close(b.spiPrivateWs, a.spiPrivateWs), "sin tocar: privado de %Iu a %Iu", a.spiPrivateWs, b.spiPrivateWs);

    for (i = 0; i < 32 * MB; i += 4096) p[i] = 1;
    c = query();
    ok(close(c.spiPrivateWs, b.spiPrivateWs + 32 * MB), "tocar 32 MB: privado de %Iu a %Iu", b.spiPrivateWs, c.spiPrivateWs);
    ok(close(c.commit, b.commit), "tocar 32 MB: comprometida de %Iu a %Iu", b.commit, c.commit);

    /* Decommit a part, commit it again twice, and release a piece of the middle */
    VirtualFree(p + 16 * MB, 32 * MB, MEM_DECOMMIT);
    d = query();
    ok(close(d.commit, c.commit - 32 * MB), "descomprometer 32 MB: de %Iu a %Iu", c.commit, d.commit);
    ok(close(d.spiPrivateWs, c.spiPrivateWs - 16 * MB), "descomprometer 32 MB: privado de %Iu a %Iu", c.spiPrivateWs, d.spiPrivateWs);
    VirtualAlloc(p, 48 * MB, MEM_COMMIT, PAGE_READWRITE);
    VirtualAlloc(p, 64 * MB, MEM_COMMIT, PAGE_READWRITE);
    d = query();
    ok(close(d.commit, c.commit), "comprometer otra vez: %Iu, antes %Iu", d.commit, c.commit);
    ok(p[17 * MB] == 0 && p[0] == 1, "contenido %d %d", p[17 * MB], p[0]);
    ok(!release(p + 8 * MB, 40 * MB), "soltar el medio");
    d = query();
    ok(close(d.commit, c.commit - 40 * MB), "soltar 40 MB: de %Iu a %Iu", c.commit, d.commit);
    ok(!release(p + 48 * MB, 0), "soltar el final");

    VirtualFree(p, 0, MEM_RELEASE);
    d = query();
    ok(close(d.spiPrivateWs, a.spiPrivateWs), "liberar: privado %Iu, al empezar %Iu", d.spiPrivateWs, a.spiPrivateWs);
    ok(close(d.commit, a.commit), "liberar: comprometida %Iu, al empezar %Iu", d.commit, a.commit);

    /* Reserve, commit a piece and release: nothing may be left */
    p = VirtualAlloc(NULL, 64 * MB, MEM_RESERVE, PAGE_NOACCESS);
    VirtualAlloc(p + 4 * MB, 8 * MB, MEM_COMMIT, PAGE_READWRITE);
    b = query();
    ok(close(b.commit, d.commit + 8 * MB), "comprometer 8 de 64 MB: de %Iu a %Iu", d.commit, b.commit);
    VirtualFree(p, 0, MEM_RELEASE);
    b = query();
    ok(close(b.commit, d.commit), "soltar: de %Iu a %Iu", d.commit, b.commit);

#ifdef _WIN64
    /* A range so big that its upper page tables do not exist, in three pieces */
    p = VirtualAlloc(NULL, (SIZE_T)2048 * 1024 * MB, MEM_RESERVE, PAGE_NOACCESS);
    if (p)
    {
        ok(!release(p + (SIZE_T)300 * 1024 * MB, (SIZE_T)1100 * 1024 * MB), "soltar 1100 GB");
        ok(!release(p, 0), "soltar el principio");
        ok(!release(p + (SIZE_T)1400 * 1024 * MB, 0), "soltar el final");
        a = query();
        ok(close(a.commit, b.commit), "2 TB reservados: de %Iu a %Iu", b.commit, a.commit);
    }
    else printf("       sin 2 TB libres (%lu)\n", GetLastError());
#endif

    printf("memcount%d: %d pruebas, %d fallos\n", (int)sizeof(void *) * 8, tests, failures);
    return failures;
}
