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
