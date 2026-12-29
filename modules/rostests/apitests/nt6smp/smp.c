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
#include <setupapi.h>
#include <cfgmgr32.h>
#include <regstr.h>
#include <winioctl.h>
#include <ndk/extypes.h>
#include "../../drivers/ndis6pnp/ndis6pnp_ioctl.h"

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


typedef DWORD (WINAPI *PFN_GetAdaptersInfo)(PVOID pAdapterInfo, PULONG pOutBufLen);

typedef struct
{
    HANDLE Thread;
    HANDLE GoEvent;
    volatile LONG *ReadyCount;
    PFN_GetAdaptersInfo pGetAdaptersInfo;
    DWORD Affinity;
    ULONG Iterations;
    ULONG SuccessCount;
    ULONG ErrorCount;
    volatile LONG Finished;
} IPHLP_WORKER;

static DWORD WINAPI
IphlpapiWorker(LPVOID Parameter)
{
    IPHLP_WORKER *Worker = (IPHLP_WORKER *)Parameter;
    ULONG Iter;
    BYTE StackBuf[4096];

    if (Worker->Affinity != 0)
    {
        SetThreadAffinityMask(GetCurrentThread(), Worker->Affinity);
        SwitchToThread();
    }

    InterlockedIncrement(Worker->ReadyCount);
    if (Worker->GoEvent != NULL)
        WaitForSingleObject(Worker->GoEvent, 30000);

    for (Iter = 0; Iter < Worker->Iterations; Iter++)
    {
        ULONG Size = sizeof(StackBuf);
        DWORD Ret = Worker->pGetAdaptersInfo(StackBuf, &Size);
        if (Ret == ERROR_BUFFER_OVERFLOW && Size > 0)
        {
            PVOID HeapBuf = HeapAlloc(GetProcessHeap(), 0, Size);
            if (HeapBuf != NULL)
            {
                Ret = Worker->pGetAdaptersInfo(HeapBuf, &Size);
                HeapFree(GetProcessHeap(), 0, HeapBuf);
            }
        }

        if (Ret == ERROR_SUCCESS || Ret == ERROR_NO_DATA)
            Worker->SuccessCount++;
        else
            Worker->ErrorCount++;
    }

    InterlockedIncrement(&Worker->Finished);
    return 0;
}

START_TEST(Nt6SmpIphlpapi)
{
    HMODULE IphlpMod;
    PFN_GetAdaptersInfo pGetAdaptersInfo;
    IPHLP_WORKER Workers[MAX_TEST_CPUS];
    ULONG CpuCount, Count, Index, WaitMs, Phase;

    CpuCount = GetProcessorCount();
    ok(CpuCount >= 1, "the system reports %lu processors\n", CpuCount);
    if (CpuCount < 1)
        return;

    IphlpMod = LoadLibraryW(L"iphlpapi.dll");
    ok(IphlpMod != NULL, "LoadLibraryW(iphlpapi.dll) failed: %lu\n", GetLastError());
    if (IphlpMod == NULL)
        return;

    pGetAdaptersInfo = (PFN_GetAdaptersInfo)GetProcAddress(IphlpMod, "GetAdaptersInfo");
    ok(pGetAdaptersInfo != NULL, "GetProcAddress(GetAdaptersInfo) failed\n");
    if (pGetAdaptersInfo == NULL)
    {
        FreeLibrary(IphlpMod);
        return;
    }

    Count = CpuCount < MAX_TEST_CPUS ? CpuCount : MAX_TEST_CPUS;

    for (Phase = 0; Phase < 2; Phase++)
    {
        HANDLE GoEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
        volatile LONG ReadyCount = 0;

        ZeroMemory(Workers, sizeof(Workers));
        for (Index = 0; Index < Count; Index++)
        {
            Workers[Index].GoEvent = GoEvent;
            Workers[Index].ReadyCount = &ReadyCount;
            Workers[Index].pGetAdaptersInfo = pGetAdaptersInfo;
            Workers[Index].Affinity = (Phase == 0) ? (1UL << Index) : 0;
            Workers[Index].Iterations = 200;
            Workers[Index].Thread = CreateThread(NULL, 0, IphlpapiWorker, &Workers[Index], 0, NULL);
            ok(Workers[Index].Thread != NULL, "phase %lu failed to create worker %lu\n", Phase, Index);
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
            ok(WaitResult == WAIT_OBJECT_0, "phase %lu worker %lu wait returned %lu\n", Phase, Index, WaitResult);
            ok(Workers[Index].Finished == 1, "phase %lu worker %lu did not finish\n", Phase, Index);
            ok(Workers[Index].ErrorCount == 0, "phase %lu worker %lu had %lu errors (ok=%lu)\n",
               Phase, Index, Workers[Index].ErrorCount, Workers[Index].SuccessCount);
            CloseHandle(Workers[Index].Thread);
        }

        if (GoEvent != NULL)
            CloseHandle(GoEvent);
    }

    FreeLibrary(IphlpMod);
}


typedef struct
{
    volatile ULONG *Base;
    volatile LONG Ready;
    volatile LONG Go;
    volatile LONG Done;
    volatile ULONG Observed;
    DWORD Affinity;
} TLB_READER_CTX;

static DWORD WINAPI
TlbReaderThread(LPVOID Parameter)
{
    TLB_READER_CTX *Ctx = (TLB_READER_CTX *)Parameter;

    SetThreadAffinityMask(GetCurrentThread(), Ctx->Affinity);
    SwitchToThread();

    /* Prime this CPU's TLB with the initial mapping */
    Ctx->Observed = Ctx->Base[0];
    InterlockedExchange(&Ctx->Ready, 1);

    /* Spin in user mode (no syscall, no CR3 switch) until writer remaps VA */
    while (InterlockedCompareExchange(&Ctx->Go, 0, 0) == 0)
    {
        YieldProcessor();
    }

    Ctx->Observed = Ctx->Base[0];
    InterlockedExchange(&Ctx->Done, 1);
    return 0;
}

START_TEST(Nt6SmpTlbCoherency)
{
    ULONG CpuCount = GetProcessorCount();
    HANDLE hMap1, hMap2;
    PVOID View1, View2;
    ULONG Round, StaleCount = 0;

    ok(CpuCount >= 1, "the system reports %lu processors\n", CpuCount);
    if (CpuCount < 2)
    {
        skip("Nt6SmpTlbCoherency requires >= 2 processors\n");
        return;
    }

    SetThreadAffinityMask(GetCurrentThread(), 1UL);
    SwitchToThread();

    hMap1 = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, NULL);
    hMap2 = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, NULL);
    ok(hMap1 != NULL && hMap2 != NULL, "CreateFileMappingW failed\n");
    if (!hMap1 || !hMap2)
        return;

    View1 = MapViewOfFile(hMap1, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
    View2 = MapViewOfFile(hMap2, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
    ok(View1 != NULL && View2 != NULL, "initial MapViewOfFile failed\n");
    if (!View1 || !View2)
        return;

    *(volatile ULONG *)View1 = 0x11111111UL;
    *(volatile ULONG *)View2 = 0x22222222UL;
    UnmapViewOfFile(View2);
    UnmapViewOfFile(View1);

    for (Round = 0; Round < 20; Round++)
    {
        PVOID FixedAddr;
        TLB_READER_CTX Ctx;
        HANDLE hThread;
        ULONG Spin;

        FixedAddr = MapViewOfFile(hMap1, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
        if (!FixedAddr)
        {
            ok(0, "round %lu MapViewOfFile(hMap1) failed: %lu\n", Round, GetLastError());
            break;
        }

        ZeroMemory(&Ctx, sizeof(Ctx));
        Ctx.Base = (volatile ULONG *)FixedAddr;
        Ctx.Affinity = 1UL << 1;

        hThread = CreateThread(NULL, 0, TlbReaderThread, &Ctx, 0, NULL);
        ok(hThread != NULL, "round %lu CreateThread failed\n", Round);
        if (!hThread)
        {
            UnmapViewOfFile(FixedAddr);
            break;
        }

        for (Spin = 0; Spin < 5000 && InterlockedCompareExchange(&Ctx.Ready, 0, 0) == 0; Spin++)
            Sleep(1);

        /* Unmap hMap1 and remap hMap2 at the EXACT same virtual address on CPU 0 */
        UnmapViewOfFile(FixedAddr);
        View2 = MapViewOfFileEx(hMap2, FILE_MAP_ALL_ACCESS, 0, 0, 4096, FixedAddr);
        if (View2 != FixedAddr)
        {
            /* Keep VA valid so reader thread exits cleanly */
            View2 = MapViewOfFileEx(hMap1, FILE_MAP_ALL_ACCESS, 0, 0, 4096, FixedAddr);
            InterlockedExchange(&Ctx.Go, 1);
            WaitForSingleObject(hThread, 10000);
            CloseHandle(hThread);
            if (View2) UnmapViewOfFile(View2);
            continue;
        }

        InterlockedExchange(&Ctx.Go, 1);
        WaitForSingleObject(hThread, 10000);
        CloseHandle(hThread);

        if (Ctx.Observed != 0x22222222UL)
        {
            StaleCount++;
            trace("round %lu: CPU1 read stale VA=%p val=0x%08lx (expected 0x22222222)\n",
                  Round, FixedAddr, Ctx.Observed);
        }

        UnmapViewOfFile(View2);
    }

    ok(StaleCount == 0, "CPU1 observed stale TLB entries in %lu of 20 rounds\n", StaleCount);

    CloseHandle(hMap2);
    CloseHandle(hMap1);
}


START_TEST(Nt6DevMgmtUninstall)
{
    static const GUID TestClassGuid =
        { 0x4d36e972, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    static const WCHAR DriverSubKey[] = L"{4d36e972-e325-11ce-bfc1-08002be10318}\\9999";
    static const WCHAR DriverFullPath[] = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}\\9999";
    HDEVINFO hDevInfo;
    SP_DEVINFO_DATA DevData;
    SP_REMOVEDEVICE_PARAMS RemoveParams;
    WCHAR InstanceId[MAX_DEVICE_ID_LEN];
    WCHAR EnumFullPath[MAX_PATH * 2];
    HKEY hKey = NULL;
    BOOL Ret;
    LONG rc;

    hDevInfo = SetupDiCreateDeviceInfoList(&TestClassGuid, NULL);
    ok(hDevInfo != INVALID_HANDLE_VALUE, "SetupDiCreateDeviceInfoList failed: %lu\n", GetLastError());
    if (hDevInfo == INVALID_HANDLE_VALUE)
        return;

    ZeroMemory(&DevData, sizeof(DevData));
    DevData.cbSize = sizeof(DevData);
    Ret = SetupDiCreateDeviceInfoW(hDevInfo,
                                   L"ROOT\\NT6TEST_UNINST\\0000",
                                   &TestClassGuid,
                                   L"NT6 Uninstall Test Device",
                                   NULL,
                                   0,
                                   &DevData);
    ok(Ret, "SetupDiCreateDeviceInfoW failed: %lu\n", GetLastError());
    if (!Ret)
    {
        SetupDiDestroyDeviceInfoList(hDevInfo);
        return;
    }

    Ret = SetupDiRegisterDeviceInfo(hDevInfo, &DevData, 0, NULL, NULL, NULL);
    ok(Ret, "SetupDiRegisterDeviceInfo failed: %lu\n", GetLastError());

    InstanceId[0] = UNICODE_NULL;
    Ret = SetupDiGetDeviceInstanceIdW(hDevInfo, &DevData, InstanceId, ARRAYSIZE(InstanceId), NULL);
    ok(Ret, "SetupDiGetDeviceInstanceIdW failed: %lu\n", GetLastError());

    rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, DriverFullPath, 0, NULL,
                         REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &hKey, NULL);
    ok(rc == ERROR_SUCCESS, "RegCreateKeyExW(DriverFullPath) failed: %ld\n", rc);
    if (hKey)
    {
        RegCloseKey(hKey);
        hKey = NULL;
    }

    _snwprintf(EnumFullPath, ARRAYSIZE(EnumFullPath),
               L"SYSTEM\\CurrentControlSet\\Enum\\%s", InstanceId);
    EnumFullPath[ARRAYSIZE(EnumFullPath) - 1] = UNICODE_NULL;

    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, EnumFullPath, 0, KEY_SET_VALUE, &hKey);
    ok(rc == ERROR_SUCCESS, "RegOpenKeyExW(%S) failed: %ld\n", EnumFullPath, rc);
    if (hKey)
    {
        rc = RegSetValueExW(hKey, L"Driver", 0, REG_SZ,
                            (const BYTE *)DriverSubKey, sizeof(DriverSubKey));
        ok(rc == ERROR_SUCCESS, "RegSetValueExW(Driver) failed: %ld\n", rc);
        RegCloseKey(hKey);
        hKey = NULL;
    }

    ZeroMemory(&RemoveParams, sizeof(RemoveParams));
    RemoveParams.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
    RemoveParams.ClassInstallHeader.InstallFunction = DIF_REMOVE;
    RemoveParams.Scope = DI_REMOVEDEVICE_GLOBAL;
    RemoveParams.HwProfile = 0;

    Ret = SetupDiSetClassInstallParamsW(hDevInfo,
                                        &DevData,
                                        &RemoveParams.ClassInstallHeader,
                                        sizeof(RemoveParams));
    ok(Ret, "SetupDiSetClassInstallParamsW(DIF_REMOVE) failed: %lu\n", GetLastError());

    Ret = SetupDiCallClassInstaller(DIF_REMOVE, hDevInfo, &DevData);
    ok(Ret, "SetupDiCallClassInstaller(DIF_REMOVE) failed: %lu\n", GetLastError());

    SetLastError(0xdeadbeef);
    Ret = SetupDiGetDeviceInstanceIdW(hDevInfo, &DevData, InstanceId, ARRAYSIZE(InstanceId), NULL);
    ok(!Ret, "SetupDiGetDeviceInstanceIdW should fail after removal\n");
    ok(GetLastError() == ERROR_NO_SUCH_DEVINST,
       "expected ERROR_NO_SUCH_DEVINST, got %lu\n", GetLastError());

    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, EnumFullPath, 0, KEY_READ, &hKey);
    ok(rc == ERROR_FILE_NOT_FOUND, "Enum key still exists after uninstall (rc=%ld)\n", rc);
    if (hKey)
    {
        RegCloseKey(hKey);
        hKey = NULL;
    }

    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, DriverFullPath, 0, KEY_READ, &hKey);
    ok(rc == ERROR_FILE_NOT_FOUND, "Driver class key still exists after uninstall (rc=%ld)\n", rc);
    if (hKey)
    {
        RegCloseKey(hKey);
        hKey = NULL;
    }

    ZeroMemory(&DevData, sizeof(DevData));
    DevData.cbSize = sizeof(DevData);
    Ret = SetupDiCreateDeviceInfoW(hDevInfo,
                                   L"ROOT\\NT6TEST_UNINST\\0001",
                                   &TestClassGuid,
                                   NULL,
                                   NULL,
                                   0,
                                   &DevData);
    ok(Ret, "SetupDiCreateDeviceInfoW(0001) failed: %lu\n", GetLastError());
    if (Ret)
    {
        Ret = SetupDiRemoveDevice(hDevInfo, &DevData);
        ok(Ret, "SetupDiRemoveDevice(default params) failed: %lu\n", GetLastError());
    }

    SetupDiDestroyDeviceInfoList(hDevInfo);
}


START_TEST(Nt6PnpDeleteAndRetry)
{
    static const GUID TestClassGuid =
        { 0x4d36e972, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    static const WCHAR DriverSubKey[] = L"{4d36e972-e325-11ce-bfc1-08002be10318}\\9998";
    static const WCHAR DriverFullPath[] = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}\\9998";
    static const WCHAR DriverChildPath[] = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}\\9998\\SubTest";
    static const WCHAR ProfileDriverPath[] = L"SYSTEM\\CurrentControlSet\\Hardware Profiles\\0001\\System\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}\\9998";
    static const WCHAR RetryEnumPath[] = L"SYSTEM\\CurrentControlSet\\Enum\\ROOT\\NT6TEST_P09RETRY\\0000";
    HDEVINFO hDevInfo;
    SP_DEVINFO_DATA DevData;
    WCHAR EnumFullPath[MAX_PATH * 2];
    HKEY hKey = NULL;
    DEVINST RootDevInst = 0;
    DEVINST RetryDevInst = 0;
    ULONG Status = 0, Problem = 0;
    DWORD ConfigFlags = 0, DataSize = 0;
    CONFIGRET cr;
    BOOL Ret;
    LONG rc;

    hDevInfo = SetupDiCreateDeviceInfoList(&TestClassGuid, NULL);
    ok(hDevInfo != INVALID_HANDLE_VALUE, "SetupDiCreateDeviceInfoList failed: %lu\n", GetLastError());
    if (hDevInfo == INVALID_HANDLE_VALUE)
        return;

    ZeroMemory(&DevData, sizeof(DevData));
    DevData.cbSize = sizeof(DevData);
    Ret = SetupDiCreateDeviceInfoW(hDevInfo,
                                   L"ROOT\\NT6TEST_P09DEL\\0000",
                                   &TestClassGuid,
                                   L"NT6 P0.9 Delete Test Device",
                                   NULL,
                                   0,
                                   &DevData);
    ok(Ret, "SetupDiCreateDeviceInfoW failed: %lu\n", GetLastError());
    if (Ret)
    {
        Ret = SetupDiRegisterDeviceInfo(hDevInfo, &DevData, 0, NULL, NULL, NULL);
        ok(Ret, "SetupDiRegisterDeviceInfo failed: %lu\n", GetLastError());

        rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, DriverChildPath, 0, NULL,
                             REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &hKey, NULL);
        ok(rc == ERROR_SUCCESS, "RegCreateKeyExW(DriverChildPath) failed: %ld\n", rc);
        if (hKey)
        {
            RegCloseKey(hKey);
            hKey = NULL;
        }

        rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, ProfileDriverPath, 0, NULL,
                             REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &hKey, NULL);
        ok(rc == ERROR_SUCCESS, "RegCreateKeyExW(ProfileDriverPath) failed: %ld\n", rc);
        if (hKey)
        {
            RegCloseKey(hKey);
            hKey = NULL;
        }

        _snwprintf(EnumFullPath, ARRAYSIZE(EnumFullPath),
                   L"SYSTEM\\CurrentControlSet\\Enum\\ROOT\\NT6TEST_P09DEL\\0000");
        EnumFullPath[ARRAYSIZE(EnumFullPath) - 1] = UNICODE_NULL;

        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, EnumFullPath, 0, KEY_SET_VALUE, &hKey);
        ok(rc == ERROR_SUCCESS, "RegOpenKeyExW(EnumFullPath) failed: %ld\n", rc);
        if (hKey)
        {
            rc = RegSetValueExW(hKey, L"Driver", 0, REG_SZ,
                                (const BYTE *)DriverSubKey, sizeof(DriverSubKey));
            ok(rc == ERROR_SUCCESS, "RegSetValueExW(Driver) failed: %ld\n", rc);
            RegCloseKey(hKey);
            hKey = NULL;
        }

        cr = CM_Delete_DevNode_Key(DevData.DevInst, 0, CM_REGISTRY_SOFTWARE);
        ok(cr == CR_SUCCESS, "CM_Delete_DevNode_Key(SOFTWARE) returned 0x%lx\n", cr);

        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, DriverFullPath, 0, KEY_READ, &hKey);
        ok(rc == ERROR_FILE_NOT_FOUND, "DriverFullPath still exists (rc=%ld)\n", rc);
        if (hKey)
        {
            RegCloseKey(hKey);
            hKey = NULL;
        }

        cr = CM_Delete_DevNode_Key(DevData.DevInst, 0, CM_REGISTRY_SOFTWARE);
        ok(cr == CR_NO_SUCH_REGISTRY_KEY,
           "second CM_Delete_DevNode_Key(SOFTWARE) returned 0x%lx\n", cr);

        cr = CM_Delete_DevNode_Key(DevData.DevInst, 0xFFFFFFFF, CM_REGISTRY_SOFTWARE | CM_REGISTRY_CONFIG);
        ok(cr == CR_SUCCESS, "CM_Delete_DevNode_Key(SOFTWARE|CONFIG all) returned 0x%lx\n", cr);

        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, ProfileDriverPath, 0, KEY_READ, &hKey);
        ok(rc == ERROR_FILE_NOT_FOUND, "ProfileDriverPath still exists (rc=%ld)\n", rc);
        if (hKey)
        {
            RegCloseKey(hKey);
            hKey = NULL;
        }

        cr = CM_Delete_DevNode_Key(DevData.DevInst, 0, CM_REGISTRY_HARDWARE);
        ok(cr == CR_SUCCESS, "CM_Delete_DevNode_Key(HARDWARE) returned 0x%lx\n", cr);

        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, EnumFullPath, 0, KEY_READ, &hKey);
        ok(rc == ERROR_FILE_NOT_FOUND, "EnumFullPath still exists (rc=%ld)\n", rc);
        if (hKey)
        {
            RegCloseKey(hKey);
            hKey = NULL;
        }
    }

    SetupDiDestroyDeviceInfoList(hDevInfo);

    cr = CM_Locate_DevNodeW(&RootDevInst, NULL, CM_LOCATE_DEVNODE_NORMAL);
    ok(cr == CR_SUCCESS, "CM_Locate_DevNodeW(root) returned 0x%lx\n", cr);
    if (cr != CR_SUCCESS)
        return;

    cr = CM_Reenumerate_DevNode(RootDevInst, 0x80000000);
    ok(cr == CR_INVALID_FLAG, "CM_Reenumerate_DevNode(invalid flag) returned 0x%lx\n", cr);

    cr = CM_Create_DevNodeW(&RetryDevInst,
                            L"ROOT\\NT6TEST_P09RETRY\\0000",
                            RootDevInst,
                            CM_CREATE_DEVNODE_NORMAL);
    ok(cr == CR_SUCCESS, "CM_Create_DevNodeW(NT6TEST_P09RETRY) returned 0x%lx\n", cr);
    if (cr == CR_SUCCESS)
    {
        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, RetryEnumPath, 0, KEY_SET_VALUE, &hKey);
        ok(rc == ERROR_SUCCESS, "RegOpenKeyExW(RetryEnumPath) failed: %ld\n", rc);
        if (hKey)
        {
            ConfigFlags = CONFIGFLAG_FAILEDINSTALL;
            rc = RegSetValueExW(hKey, L"ConfigFlags", 0, REG_DWORD,
                                (const BYTE *)&ConfigFlags, sizeof(ConfigFlags));
            ok(rc == ERROR_SUCCESS, "RegSetValueExW(ConfigFlags) failed: %ld\n", rc);
            RegCloseKey(hKey);
            hKey = NULL;
        }

        cr = CM_Get_DevNode_Status(&Status, &Problem, RetryDevInst, 0);
        ok(cr == CR_SUCCESS, "CM_Get_DevNode_Status(before) returned 0x%lx\n", cr);
        ok((Status & DN_HAS_PROBLEM) && Problem == CM_PROB_FAILED_INSTALL,
           "expected CM_PROB_FAILED_INSTALL before retry, got status=0x%lx problem=%lu\n",
           Status, Problem);

        cr = CM_Reenumerate_DevNode(RetryDevInst,
                                    CM_REENUMERATE_SYNCHRONOUS | CM_REENUMERATE_RETRY_INSTALLATION);
        ok(cr == CR_SUCCESS, "CM_Reenumerate_DevNode(RETRY_INSTALLATION) returned 0x%lx\n", cr);

        ConfigFlags = 0xdeadbeef;
        DataSize = sizeof(ConfigFlags);
        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, RetryEnumPath, 0, KEY_QUERY_VALUE, &hKey);
        ok(rc == ERROR_SUCCESS, "RegOpenKeyExW(RetryEnumPath query) failed: %ld\n", rc);
        if (hKey)
        {
            rc = RegQueryValueExW(hKey, L"ConfigFlags", NULL, NULL,
                                  (LPBYTE)&ConfigFlags, &DataSize);
            ok(rc == ERROR_SUCCESS, "RegQueryValueExW(ConfigFlags) failed: %ld\n", rc);
            ok((ConfigFlags & CONFIGFLAG_FAILEDINSTALL) == 0,
               "CONFIGFLAG_FAILEDINSTALL was not cleared (0x%lx)\n", ConfigFlags);
            RegCloseKey(hKey);
            hKey = NULL;
        }

        Status = 0;
        Problem = 0;
        cr = CM_Get_DevNode_Status(&Status, &Problem, RetryDevInst, 0);
        ok(cr == CR_SUCCESS, "CM_Get_DevNode_Status(after) returned 0x%lx\n", cr);
        ok(Problem != CM_PROB_FAILED_INSTALL,
           "expected problem cleared after retry, got status=0x%lx problem=%lu\n",
           Status, Problem);

        CM_Uninstall_DevNode(RetryDevInst, 0);
    }
}


START_TEST(Nt6RealtekNetInf)
{
    static const GUID NetClassGuid =
        { 0x4d36e972, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    static const WCHAR HwIds[] =
        L"PCI\\VEN_10EC&DEV_8136&SUBSYS_230F1565&REV_07\0"
        L"PCI\\VEN_10EC&DEV_8136&SUBSYS_230F1565\0"
        L"PCI\\VEN_10EC&DEV_8136\0";
    HDEVINFO hDevInfo;
    SP_DEVINFO_DATA DevData;
    SP_DEVINSTALL_PARAMS_W InstallParams;
    SP_DRVINFO_DATA_W DrvInfo;
    WCHAR InfPath[MAX_PATH];
    WCHAR WinDir[MAX_PATH];
    WCHAR ValueBuf[MAX_PATH];
    DWORD ValueType = 0, ValueSize = 0, ValueDword = 0;
    HKEY hKey = NULL;
    BOOL Ret;
    LONG rc;

    if (GetWindowsDirectoryW(WinDir, ARRAYSIZE(WinDir)) == 0)
    {
        ok(0, "GetWindowsDirectoryW failed: %lu\n", GetLastError());
        return;
    }

    _snwprintf(InfPath, ARRAYSIZE(InfPath), L"%ls\\inf\\netrtlh86.inf", WinDir);
    InfPath[ARRAYSIZE(InfPath) - 1] = UNICODE_NULL;

    if (GetFileAttributesW(InfPath) == INVALID_FILE_ATTRIBUTES)
    {
        skip("netrtlh86.inf not present at %S\n", InfPath);
        return;
    }

    hDevInfo = SetupDiCreateDeviceInfoList(&NetClassGuid, NULL);
    ok(hDevInfo != INVALID_HANDLE_VALUE, "SetupDiCreateDeviceInfoList failed: %lu\n", GetLastError());
    if (hDevInfo == INVALID_HANDLE_VALUE)
        return;

    ZeroMemory(&DevData, sizeof(DevData));
    DevData.cbSize = sizeof(DevData);
    Ret = SetupDiCreateDeviceInfoW(hDevInfo,
                                   L"ROOT\\NT6TEST_RTLNET\\0000",
                                   &NetClassGuid,
                                   L"Realtek Test NIC",
                                   NULL,
                                   0,
                                   &DevData);
    ok(Ret, "SetupDiCreateDeviceInfoW failed: %lu\n", GetLastError());
    if (!Ret)
    {
        SetupDiDestroyDeviceInfoList(hDevInfo);
        return;
    }

    Ret = SetupDiRegisterDeviceInfo(hDevInfo, &DevData, 0, NULL, NULL, NULL);
    ok(Ret, "SetupDiRegisterDeviceInfo failed: %lu\n", GetLastError());

    Ret = SetupDiSetDeviceRegistryPropertyW(hDevInfo,
                                            &DevData,
                                            SPDRP_HARDWAREID,
                                            (const BYTE *)HwIds,
                                            sizeof(HwIds));
    ok(Ret, "SetupDiSetDeviceRegistryPropertyW(HARDWAREID) failed: %lu\n", GetLastError());

    ZeroMemory(&InstallParams, sizeof(InstallParams));
    InstallParams.cbSize = sizeof(InstallParams);
    Ret = SetupDiGetDeviceInstallParamsW(hDevInfo, &DevData, &InstallParams);
    ok(Ret, "SetupDiGetDeviceInstallParamsW failed: %lu\n", GetLastError());
    InstallParams.Flags |= DI_ENUMSINGLEINF | DI_NOFILECOPY | DI_DONOTCALLCONFIGMG;
    InstallParams.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
    lstrcpynW(InstallParams.DriverPath, InfPath, ARRAYSIZE(InstallParams.DriverPath));
    Ret = SetupDiSetDeviceInstallParamsW(hDevInfo, &DevData, &InstallParams);
    ok(Ret, "SetupDiSetDeviceInstallParamsW failed: %lu\n", GetLastError());

    Ret = SetupDiBuildDriverInfoList(hDevInfo, &DevData, SPDIT_COMPATDRIVER);
    ok(Ret, "SetupDiBuildDriverInfoList(netrtlh86.inf) failed: %lu\n", GetLastError());

    ZeroMemory(&DrvInfo, sizeof(DrvInfo));
    DrvInfo.cbSize = sizeof(DrvInfo);
    Ret = SetupDiEnumDriverInfoW(hDevInfo, &DevData, SPDIT_COMPATDRIVER, 0, &DrvInfo);
    ok(Ret, "SetupDiEnumDriverInfoW(0) failed: %lu\n", GetLastError());

    if (Ret)
    {
        Ret = SetupDiSetSelectedDriverW(hDevInfo, &DevData, &DrvInfo);
        ok(Ret, "SetupDiSetSelectedDriverW failed: %lu\n", GetLastError());

        Ret = SetupDiCallClassInstaller(DIF_REGISTER_COINSTALLERS, hDevInfo, &DevData);
        ok(Ret, "DIF_REGISTER_COINSTALLERS failed: %lu\n", GetLastError());

        Ret = SetupDiInstallDevice(hDevInfo, &DevData);
        ok(Ret, "SetupDiInstallDevice(netrtlh86.inf) failed: %lu\n", GetLastError());

        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                           L"SYSTEM\\CurrentControlSet\\Services\\RTL8169",
                           0, KEY_QUERY_VALUE, &hKey);
        ok(rc == ERROR_SUCCESS, "Services\\RTL8169 not created (rc=%ld)\n", rc);
        if (hKey)
        {
            ValueSize = sizeof(ValueBuf);
            ZeroMemory(ValueBuf, sizeof(ValueBuf));
            rc = RegQueryValueExW(hKey, L"ImagePath", NULL, &ValueType,
                                  (LPBYTE)ValueBuf, &ValueSize);
            ok(rc == ERROR_SUCCESS, "RTL8169\\ImagePath missing (rc=%ld)\n", rc);
            ok(_wcsicmp(ValueBuf, L"system32\\drivers\\rtlh86.sys") == 0 ||
               wcsstr(ValueBuf, L"rtlh86.sys") != NULL,
               "unexpected ImagePath: %S\n", ValueBuf);

            ValueSize = sizeof(ValueDword);
            ValueDword = 0;
            rc = RegQueryValueExW(hKey, L"Type", NULL, NULL,
                                  (LPBYTE)&ValueDword, &ValueSize);
            ok(rc == ERROR_SUCCESS && ValueDword == 1, "unexpected Type=%lu rc=%ld\n", ValueDword, rc);

            ValueSize = sizeof(ValueDword);
            ValueDword = 0;
            rc = RegQueryValueExW(hKey, L"Start", NULL, NULL,
                                  (LPBYTE)&ValueDword, &ValueSize);
            ok(rc == ERROR_SUCCESS && ValueDword == 3, "unexpected Start=%lu rc=%ld\n", ValueDword, rc);

            RegCloseKey(hKey);
            hKey = NULL;
        }

        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                           L"SYSTEM\\CurrentControlSet\\Enum\\ROOT\\NT6TEST_RTLNET\\0000",
                           0, KEY_QUERY_VALUE, &hKey);
        ok(rc == ERROR_SUCCESS, "Enum test key missing (rc=%ld)\n", rc);
        if (hKey)
        {
            ValueSize = sizeof(ValueBuf);
            ZeroMemory(ValueBuf, sizeof(ValueBuf));
            rc = RegQueryValueExW(hKey, L"Service", NULL, &ValueType,
                                  (LPBYTE)ValueBuf, &ValueSize);
            ok(rc == ERROR_SUCCESS && _wcsicmp(ValueBuf, L"RTL8169") == 0,
               "Enum\\Service expected RTL8169, got '%S' (rc=%ld)\n", ValueBuf, rc);
            RegCloseKey(hKey);
            hKey = NULL;
        }
    }

    SetupDiRemoveDevice(hDevInfo, &DevData);
    SetupDiDestroyDeviceInfoList(hDevInfo);
}


START_TEST(Nt6RealtekHdaInf)
{
    static const GUID MediaClassGuid =
        { 0x4d36e96c, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    static const WCHAR HwIds[] =
        L"HDAUDIO\\FUNC_01&VEN_10EC&DEV_0887&SUBSYS_15658237&REV_1003\0"
        L"HDAUDIO\\FUNC_01&VEN_10EC&DEV_0887&SUBSYS_15658237\0";
    static const WCHAR CompatIds[] =
        L"HDAUDIO\\FUNC_01&VEN_10EC&DEV_0887\0"
        L"HDAUDIO\\FUNC_01&VEN_10EC\0"
        L"HDAUDIO\\FUNC_01\0";
    HDEVINFO hDevInfo;
    SP_DEVINFO_DATA DevData;
    SP_DEVINSTALL_PARAMS_W InstallParams;
    SP_DRVINFO_DATA_W DrvInfo;
    WCHAR InfPath[MAX_PATH];
    WCHAR WinDir[MAX_PATH];
    WCHAR ValueBuf[MAX_PATH];
    DWORD ValueType = 0, ValueSize = 0;
    HKEY hKey = NULL;
    BOOL Ret;
    LONG rc;

    if (GetWindowsDirectoryW(WinDir, ARRAYSIZE(WinDir)) == 0)
    {
        ok(0, "GetWindowsDirectoryW failed: %lu\n", GetLastError());
        return;
    }

    _snwprintf(InfPath, ARRAYSIZE(InfPath), L"%ls\\inf\\rtkhda.inf", WinDir);
    InfPath[ARRAYSIZE(InfPath) - 1] = UNICODE_NULL;

    if (GetFileAttributesW(InfPath) == INVALID_FILE_ATTRIBUTES)
    {
        skip("rtkhda.inf not present at %S\n", InfPath);
        return;
    }

    hDevInfo = SetupDiCreateDeviceInfoList(&MediaClassGuid, NULL);
    ok(hDevInfo != INVALID_HANDLE_VALUE, "SetupDiCreateDeviceInfoList failed: %lu\n", GetLastError());
    if (hDevInfo == INVALID_HANDLE_VALUE)
        return;

    ZeroMemory(&DevData, sizeof(DevData));
    DevData.cbSize = sizeof(DevData);
    Ret = SetupDiCreateDeviceInfoW(hDevInfo,
                                   L"ROOT\\NT6TEST_RTKHDA\\0000",
                                   &MediaClassGuid,
                                   L"Realtek Test HDA Codec",
                                   NULL,
                                   0,
                                   &DevData);
    ok(Ret, "SetupDiCreateDeviceInfoW failed: %lu\n", GetLastError());
    if (!Ret)
    {
        SetupDiDestroyDeviceInfoList(hDevInfo);
        return;
    }

    Ret = SetupDiRegisterDeviceInfo(hDevInfo, &DevData, 0, NULL, NULL, NULL);
    ok(Ret, "SetupDiRegisterDeviceInfo failed: %lu\n", GetLastError());

    Ret = SetupDiSetDeviceRegistryPropertyW(hDevInfo,
                                            &DevData,
                                            SPDRP_HARDWAREID,
                                            (const BYTE *)HwIds,
                                            sizeof(HwIds));
    ok(Ret, "SetupDiSetDeviceRegistryPropertyW(HARDWAREID) failed: %lu\n", GetLastError());

    Ret = SetupDiSetDeviceRegistryPropertyW(hDevInfo,
                                            &DevData,
                                            SPDRP_COMPATIBLEIDS,
                                            (const BYTE *)CompatIds,
                                            sizeof(CompatIds));
    ok(Ret, "SetupDiSetDeviceRegistryPropertyW(COMPATIBLEIDS) failed: %lu\n", GetLastError());

    ZeroMemory(&InstallParams, sizeof(InstallParams));
    InstallParams.cbSize = sizeof(InstallParams);
    Ret = SetupDiGetDeviceInstallParamsW(hDevInfo, &DevData, &InstallParams);
    ok(Ret, "SetupDiGetDeviceInstallParamsW failed: %lu\n", GetLastError());
    InstallParams.Flags |= DI_ENUMSINGLEINF | DI_NOFILECOPY | DI_DONOTCALLCONFIGMG;
    InstallParams.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
    lstrcpynW(InstallParams.DriverPath, InfPath, ARRAYSIZE(InstallParams.DriverPath));
    Ret = SetupDiSetDeviceInstallParamsW(hDevInfo, &DevData, &InstallParams);
    ok(Ret, "SetupDiSetDeviceInstallParamsW failed: %lu\n", GetLastError());

    Ret = SetupDiBuildDriverInfoList(hDevInfo, &DevData, SPDIT_COMPATDRIVER);
    ok(Ret, "SetupDiBuildDriverInfoList(rtkhda.inf) failed: %lu\n", GetLastError());

    ZeroMemory(&DrvInfo, sizeof(DrvInfo));
    DrvInfo.cbSize = sizeof(DrvInfo);
    Ret = SetupDiEnumDriverInfoW(hDevInfo, &DevData, SPDIT_COMPATDRIVER, 0, &DrvInfo);
    ok(Ret, "SetupDiEnumDriverInfoW(0) failed: %lu\n", GetLastError());

    if (Ret)
    {
        Ret = SetupDiSetSelectedDriverW(hDevInfo, &DevData, &DrvInfo);
        ok(Ret, "SetupDiSetSelectedDriverW failed: %lu\n", GetLastError());

        Ret = SetupDiInstallDevice(hDevInfo, &DevData);
        ok(Ret, "SetupDiInstallDevice(rtkhda.inf) failed: %lu\n", GetLastError());

        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                           L"SYSTEM\\CurrentControlSet\\Services\\RTKVHDA",
                           0, KEY_QUERY_VALUE, &hKey);
        ok(rc == ERROR_SUCCESS, "Services\\RTKVHDA not created (rc=%ld)\n", rc);
        if (hKey)
        {
            ValueSize = sizeof(ValueBuf);
            ZeroMemory(ValueBuf, sizeof(ValueBuf));
            rc = RegQueryValueExW(hKey, L"ImagePath", NULL, &ValueType,
                                  (LPBYTE)ValueBuf, &ValueSize);
            ok(rc == ERROR_SUCCESS, "RTKVHDA\\ImagePath missing (rc=%ld)\n", rc);
            ok(wcsstr(ValueBuf, L"RTKVHDA.sys") != NULL,
               "unexpected RTKVHDA ImagePath: %S\n", ValueBuf);
            RegCloseKey(hKey);
            hKey = NULL;
        }

        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                           L"SYSTEM\\CurrentControlSet\\Enum\\ROOT\\NT6TEST_RTKHDA\\0000",
                           0, KEY_QUERY_VALUE, &hKey);
        ok(rc == ERROR_SUCCESS, "Enum test HDA key missing (rc=%ld)\n", rc);
        if (hKey)
        {
            ValueSize = sizeof(ValueBuf);
            ZeroMemory(ValueBuf, sizeof(ValueBuf));
            rc = RegQueryValueExW(hKey, L"Service", NULL, &ValueType,
                                  (LPBYTE)ValueBuf, &ValueSize);
            ok(rc == ERROR_SUCCESS && _wcsicmp(ValueBuf, L"RTKVHDA") == 0,
               "Enum\\Service expected RTKVHDA, got '%S' (rc=%ld)\n", ValueBuf, rc);
            RegCloseKey(hKey);
            hKey = NULL;
        }
    }

    SetupDiRemoveDevice(hDevInfo, &DevData);
    SetupDiDestroyDeviceInfoList(hDevInfo);
}


START_TEST(Nt6Ndis6Pnp)
{
    static const GUID NetClassGuid =
        { 0x4d36e972, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    static const WCHAR DriverSubKey[] = L"{4d36e972-e325-11ce-bfc1-08002be10318}\\9996";
    static const WCHAR ClassKeyPath[] = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}\\9996";
    static const WCHAR LinkageKeyPath[] = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}\\9996\\Linkage";
    static const WCHAR ServiceKeyPath[] = L"SYSTEM\\CurrentControlSet\\Services\\Nt6Ndis6Pnp";
    static const WCHAR EnumKeyPath[] = L"SYSTEM\\CurrentControlSet\\Enum\\ROOT\\NT6TEST_NDIS6\\0000";
    static const WCHAR ExportName[] = L"\\Device\\Nt6Ndis6Pnp0";
    static const WCHAR RootDevName[] = L"Nt6Ndis6Pnp0";
    static const WCHAR ServiceName[] = L"Nt6Ndis6Pnp";
    static const WCHAR GroupName[] = L"NDIS";
    static const WCHAR ImagePathVal[] = L"System32\\drivers\\ndis6pnp.sys";
    WCHAR WinDir[MAX_PATH];
    WCHAR SrcPath[MAX_PATH];
    WCHAR DstPath[MAX_PATH];
    HDEVINFO hDevInfo = INVALID_HANDLE_VALUE;
    SP_DEVINFO_DATA DevData;
    SP_REMOVEDEVICE_PARAMS RemoveParams;
    DEVINST RootDevInst = 0;
    HKEY hKey = NULL;
    HANDLE hCtl = INVALID_HANDLE_VALUE;
    NDIS6PNP_STATS Stats;
    NDIS6PNP_DIRECT_RESULT DirectRes;
    DWORD BytesReturned = 0;
    DWORD Val;
    BOOL Ret;
    LONG rc;
    CONFIGRET cr;
    ULONG WaitMs;

    if (GetWindowsDirectoryW(WinDir, ARRAYSIZE(WinDir)) == 0)
    {
        ok(0, "GetWindowsDirectoryW failed: %lu\n", GetLastError());
        return;
    }

    _snwprintf(SrcPath, ARRAYSIZE(SrcPath), L"%ls\\bin\\ndis6pnp.sys", WinDir);
    SrcPath[ARRAYSIZE(SrcPath) - 1] = UNICODE_NULL;
    _snwprintf(DstPath, ARRAYSIZE(DstPath), L"%ls\\system32\\drivers\\ndis6pnp.sys", WinDir);
    DstPath[ARRAYSIZE(DstPath) - 1] = UNICODE_NULL;

    if (GetFileAttributesW(SrcPath) == INVALID_FILE_ATTRIBUTES)
    {
        skip("ndis6pnp.sys not present at %S\n", SrcPath);
        return;
    }

    Ret = CopyFileW(SrcPath, DstPath, FALSE);
    ok(Ret, "CopyFileW(%S -> %S) failed: %lu\n", SrcPath, DstPath, GetLastError());
    if (!Ret)
        return;

    rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, ServiceKeyPath, 0, NULL,
                         REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &hKey, NULL);
    ok(rc == ERROR_SUCCESS, "RegCreateKeyExW(Service) failed: %ld\n", rc);
    if (rc != ERROR_SUCCESS)
        goto Cleanup;

    Val = 1;
    RegSetValueExW(hKey, L"Type", 0, REG_DWORD, (const BYTE *)&Val, sizeof(Val));
    Val = 3;
    RegSetValueExW(hKey, L"Start", 0, REG_DWORD, (const BYTE *)&Val, sizeof(Val));
    Val = 1;
    RegSetValueExW(hKey, L"ErrorControl", 0, REG_DWORD, (const BYTE *)&Val, sizeof(Val));
    RegSetValueExW(hKey, L"Group", 0, REG_SZ, (const BYTE *)GroupName, sizeof(GroupName));
    RegSetValueExW(hKey, L"ImagePath", 0, REG_EXPAND_SZ, (const BYTE *)ImagePathVal, sizeof(ImagePathVal));
    RegCloseKey(hKey);
    hKey = NULL;

    rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, LinkageKeyPath, 0, NULL,
                         REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &hKey, NULL);
    ok(rc == ERROR_SUCCESS, "RegCreateKeyExW(Linkage) failed: %ld\n", rc);
    if (rc != ERROR_SUCCESS)
        goto Cleanup;

    RegSetValueExW(hKey, L"Export", 0, REG_SZ, (const BYTE *)ExportName, sizeof(ExportName));
    RegSetValueExW(hKey, L"RootDevice", 0, REG_SZ, (const BYTE *)RootDevName, sizeof(RootDevName));
    RegCloseKey(hKey);
    hKey = NULL;

    hDevInfo = SetupDiCreateDeviceInfoList(&NetClassGuid, NULL);
    ok(hDevInfo != INVALID_HANDLE_VALUE, "SetupDiCreateDeviceInfoList failed: %lu\n", GetLastError());
    if (hDevInfo == INVALID_HANDLE_VALUE)
        goto Cleanup;

    ZeroMemory(&DevData, sizeof(DevData));
    DevData.cbSize = sizeof(DevData);
    Ret = SetupDiCreateDeviceInfoW(hDevInfo,
                                   L"ROOT\\NT6TEST_NDIS6\\0000",
                                   &NetClassGuid,
                                   L"NT6 NDIS 6 PnP Test Miniport",
                                   NULL,
                                   0,
                                   &DevData);
    ok(Ret, "SetupDiCreateDeviceInfoW failed: %lu\n", GetLastError());
    if (!Ret)
        goto Cleanup;

    Ret = SetupDiRegisterDeviceInfo(hDevInfo, &DevData, 0, NULL, NULL, NULL);
    ok(Ret, "SetupDiRegisterDeviceInfo failed: %lu\n", GetLastError());
    if (!Ret)
        goto Cleanup;

    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, EnumKeyPath, 0, KEY_SET_VALUE, &hKey);
    ok(rc == ERROR_SUCCESS, "RegOpenKeyExW(Enum) failed: %ld\n", rc);
    if (rc != ERROR_SUCCESS)
        goto Cleanup;

    RegSetValueExW(hKey, L"Service", 0, REG_SZ, (const BYTE *)ServiceName, sizeof(ServiceName));
    RegSetValueExW(hKey, L"Driver", 0, REG_SZ, (const BYTE *)DriverSubKey, sizeof(DriverSubKey));
    Val = 0;
    RegSetValueExW(hKey, L"ConfigFlags", 0, REG_DWORD, (const BYTE *)&Val, sizeof(Val));
    RegCloseKey(hKey);
    hKey = NULL;

    cr = CM_Locate_DevNodeW(&RootDevInst, NULL, CM_LOCATE_DEVNODE_NORMAL);
    ok(cr == CR_SUCCESS, "CM_Locate_DevNodeW(root) returned 0x%lx\n", cr);

    cr = CM_Reenumerate_DevNode(DevData.DevInst,
                                CM_REENUMERATE_SYNCHRONOUS | CM_REENUMERATE_RETRY_INSTALLATION);
    ok(cr == CR_SUCCESS, "CM_Reenumerate_DevNode(dev) returned 0x%lx\n", cr);

    if (RootDevInst)
        CM_Reenumerate_DevNode(RootDevInst, CM_REENUMERATE_SYNCHRONOUS);

    for (WaitMs = 0; WaitMs < 10000; WaitMs += 100)
    {
        hCtl = CreateFileW(NDIS6PNP_WIN32_NAME,
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL,
                           OPEN_EXISTING,
                           0,
                           NULL);
        if (hCtl != INVALID_HANDLE_VALUE)
        {
            ZeroMemory(&Stats, sizeof(Stats));
            if (DeviceIoControl(hCtl, IOCTL_NDIS6PNP_GET_STATS, NULL, 0,
                                &Stats, sizeof(Stats), &BytesReturned, NULL) &&
                Stats.AdapterActive == 1)
            {
                break;
            }
            CloseHandle(hCtl);
            hCtl = INVALID_HANDLE_VALUE;
        }
        Sleep(100);
    }

    ok(hCtl != INVALID_HANDLE_VALUE, "Could not open %S or adapter did not start (err=%lu)\n",
       NDIS6PNP_WIN32_NAME, GetLastError());
    if (hCtl == INVALID_HANDLE_VALUE)
        goto Cleanup;

    ok(Stats.AddDeviceCount == 1, "AddDeviceCount=%ld (expected 1)\n", Stats.AddDeviceCount);
    ok(Stats.InitializeCount == 1, "InitializeCount=%ld (expected 1)\n", Stats.InitializeCount);
    ok(Stats.RestartCount == 1, "RestartCount=%ld (expected 1)\n", Stats.RestartCount);
    ok(Stats.TimerAllocated == 1, "TimerAllocated=%ld (expected 1)\n", Stats.TimerAllocated);
    ok(Stats.HaltCount == 0, "HaltCount=%ld (expected 0)\n", Stats.HaltCount);

    ZeroMemory(&DirectRes, sizeof(DirectRes));
    Ret = DeviceIoControl(hCtl, IOCTL_NDIS6PNP_TEST_DIRECT_IRPS, NULL, 0,
                          &DirectRes, sizeof(DirectRes), &BytesReturned, NULL);
    ok(Ret, "IOCTL_NDIS6PNP_TEST_DIRECT_IRPS failed: %lu\n", GetLastError());
    if (Ret)
    {
        ok(DirectRes.QueryCapabilitiesStatus == 0,
           "IRP_MN_QUERY_CAPABILITIES status=0x%08lx\n", DirectRes.QueryCapabilitiesStatus);
        ok(DirectRes.SurpriseRemovalOk == 1,
           "IRP_MN_QUERY_CAPABILITIES did not propagate SurpriseRemovalOK\n");
        ok(DirectRes.QueryDeviceRelationsStatus == 0,
           "IRP_MN_QUERY_DEVICE_RELATIONS status=0x%08lx\n", DirectRes.QueryDeviceRelationsStatus);
        ok(DirectRes.QueryRemoveStatus == 0,
           "IRP_MN_QUERY_REMOVE_DEVICE status=0x%08lx\n", DirectRes.QueryRemoveStatus);
        ok(DirectRes.PauseDelta == 1,
           "IRP_MN_QUERY_REMOVE_DEVICE PauseDelta=%ld (expected 1)\n", DirectRes.PauseDelta);
        ok(DirectRes.PauseReasonAfterQueryRemove == 0x80,
           "PauseReason=0x%lx (expected 0x80)\n", DirectRes.PauseReasonAfterQueryRemove);
        ok(DirectRes.QueryRemovedEventDelta == 1,
           "IRP_MN_QUERY_REMOVE_DEVICE QueryRemovedEventDelta=%ld (expected 1)\n",
           DirectRes.QueryRemovedEventDelta);
        ok(DirectRes.CancelRemoveStatus == 0,
           "IRP_MN_CANCEL_REMOVE_DEVICE status=0x%08lx\n", DirectRes.CancelRemoveStatus);
        ok(DirectRes.RestartDelta == 1,
           "IRP_MN_CANCEL_REMOVE_DEVICE RestartDelta=%ld (expected 1)\n", DirectRes.RestartDelta);
    }

    ZeroMemory(&RemoveParams, sizeof(RemoveParams));
    RemoveParams.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
    RemoveParams.ClassInstallHeader.InstallFunction = DIF_REMOVE;
    RemoveParams.Scope = DI_REMOVEDEVICE_GLOBAL;
    RemoveParams.HwProfile = 0;

    Ret = SetupDiSetClassInstallParamsW(hDevInfo,
                                        &DevData,
                                        &RemoveParams.ClassInstallHeader,
                                        sizeof(RemoveParams));
    ok(Ret, "SetupDiSetClassInstallParamsW(DIF_REMOVE) failed: %lu\n", GetLastError());

    Ret = SetupDiCallClassInstaller(DIF_REMOVE, hDevInfo, &DevData);
    ok(Ret, "SetupDiCallClassInstaller(DIF_REMOVE) failed: %lu\n", GetLastError());

    ZeroMemory(&Stats, sizeof(Stats));
    Ret = DeviceIoControl(hCtl, IOCTL_NDIS6PNP_GET_STATS, NULL, 0,
                          &Stats, sizeof(Stats), &BytesReturned, NULL);
    ok(Ret, "IOCTL_NDIS6PNP_GET_STATS(after remove) failed: %lu\n", GetLastError());
    if (Ret)
    {
        ok(Stats.PnPEventQueryRemovedCount >= 2,
           "PnPEventQueryRemovedCount=%ld (expected >= 2)\n", Stats.PnPEventQueryRemovedCount);
        ok(Stats.PnPEventRemovedCount == 1,
           "PnPEventRemovedCount=%ld (expected 1)\n", Stats.PnPEventRemovedCount);
        ok(Stats.HaltCount == 1,
           "HaltCount=%ld (expected 1)\n", Stats.HaltCount);
        ok(Stats.LastHaltAction == 0,
           "LastHaltAction=%ld (expected NdisHaltDeviceDisabled=0)\n", Stats.LastHaltAction);
        ok(Stats.TimerFreed == 1,
           "TimerFreed=%ld (expected 1)\n", Stats.TimerFreed);
        ok(Stats.AdapterActive == 0,
           "AdapterActive=%ld (expected 0)\n", Stats.AdapterActive);
        ok(Stats.RemoveDeviceCount == 1,
           "RemoveDeviceCount=%ld (expected 1)\n", Stats.RemoveDeviceCount);
    }

Cleanup:
    if (hCtl != INVALID_HANDLE_VALUE)
        CloseHandle(hCtl);
    if (hDevInfo != INVALID_HANDLE_VALUE)
    {
        SetupDiRemoveDevice(hDevInfo, &DevData);
        SetupDiDestroyDeviceInfoList(hDevInfo);
    }
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, LinkageKeyPath);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, ClassKeyPath);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, ServiceKeyPath);
    DeleteFileW(DstPath);
}
