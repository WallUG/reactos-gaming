#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdarg.h>

typedef VOID (WINAPI *PFN_SRW)(PSRWLOCK);
typedef BOOLEAN (WINAPI *PFN_TRY_SRW)(PSRWLOCK);
typedef BOOL (WINAPI *PFN_SLEEP_SRW)(PCONDITION_VARIABLE, PSRWLOCK, DWORD, ULONG);
typedef VOID (WINAPI *PFN_WAKE_CV)(PCONDITION_VARIABLE);
typedef BOOL (WINAPI *PFN_WAIT_ADDR)(volatile VOID *, PVOID, SIZE_T, DWORD);
typedef VOID (WINAPI *PFN_WAKE_ADDR)(PVOID);

static void out(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
    fflush(stdout);
}

/* ---- Test 1: CondVar SRW SMP producer/consumer (catches lost wakeup) ---- */
static SRWLOCK g_srw = SRWLOCK_INIT;
static CONDITION_VARIABLE g_cv_empty = CONDITION_VARIABLE_INIT;
static CONDITION_VARIABLE g_cv_full = CONDITION_VARIABLE_INIT;
static LONG g_queue = 0;
static LONG g_produced = 0;
static LONG g_consumed = 0;
static const LONG g_target = 10000;

static DWORD WINAPI CvProducer(void *param)
{
    int mode = (int)(ULONG_PTR)param;
    for (;;)
    {
        AcquireSRWLockExclusive(&g_srw);
        while (g_queue >= 4 && g_produced < g_target)
            SleepConditionVariableSRW(&g_cv_full, &g_srw, INFINITE, 0);
        if (g_produced >= g_target)
        {
            ReleaseSRWLockExclusive(&g_srw);
            WakeAllConditionVariable(&g_cv_empty);
            return 0;
        }
        g_queue++;
        g_produced++;
        ReleaseSRWLockExclusive(&g_srw);
        if (mode)
            WakeAllConditionVariable(&g_cv_empty);
        else
            WakeConditionVariable(&g_cv_empty);
    }
}

static DWORD WINAPI CvConsumer(void *param)
{
    int mode = (int)(ULONG_PTR)param;
    for (;;)
    {
        AcquireSRWLockExclusive(&g_srw);
        while (g_queue == 0 && g_consumed < g_target)
            SleepConditionVariableSRW(&g_cv_empty, &g_srw, INFINITE, 0);
        if (g_queue == 0 && g_consumed >= g_target)
        {
            ReleaseSRWLockExclusive(&g_srw);
            WakeAllConditionVariable(&g_cv_full);
            return 0;
        }
        g_queue--;
        g_consumed++;
        ReleaseSRWLockExclusive(&g_srw);
        if (mode)
            WakeAllConditionVariable(&g_cv_full);
        else
            WakeConditionVariable(&g_cv_full);
    }
}

/* ---- Test 2: CondVar timeout vs concurrent Wake race ---- */
static SRWLOCK g_tsrw = SRWLOCK_INIT;
static CONDITION_VARIABLE g_tcv = CONDITION_VARIABLE_INIT;
static volatile LONG g_tstop = 0;
static volatile LONG g_twakes = 0;
static volatile LONG g_ttimeouts = 0;

static DWORD WINAPI TimeoutSleeper(void *param)
{
    (void)param;
    while (!InterlockedCompareExchange(&g_tstop, 0, 0))
    {
        AcquireSRWLockExclusive(&g_tsrw);
        if (SleepConditionVariableSRW(&g_tcv, &g_tsrw, 1, 0))
            InterlockedIncrement(&g_twakes);
        else
            InterlockedIncrement(&g_ttimeouts);
        ReleaseSRWLockExclusive(&g_tsrw);
    }
    return 0;
}

static DWORD WINAPI TimeoutWaker(void *param)
{
    int i;
    (void)param;
    for (i = 0; i < 4000; i++)
    {
        if (i & 1)
            WakeAllConditionVariable(&g_tcv);
        else
            WakeConditionVariable(&g_tcv);
        if ((i & 15) == 0)
            Sleep(1);
    }
    return 0;
}

/* ---- Test 3: Cross-DLL kernel32 vs kernelbase SRWLock & WaitOnAddress ---- */
static SRWLOCK g_cross_srw = SRWLOCK_INIT;
static volatile LONG g_cross_val = 0;
static PFN_SRW pK32Acq, pK32Rel, pKbAcq, pKbRel;
static PFN_TRY_SRW pKbTryShared;
static PFN_WAIT_ADDR pKbWaitAddr;
static PFN_WAKE_ADDR pNtWakeAddr;

static DWORD WINAPI CrossSrwWaiter(void *param)
{
    (void)param;
    /* Acquire via kernel32 -> ntdll while main releases via kernelbase -> ntdll_vista */
    pK32Acq(&g_cross_srw);
    pK32Rel(&g_cross_srw);
    return 0;
}

static DWORD WINAPI CrossWaitAddrWaiter(void *param)
{
    LONG expected = 0;
    (void)param;
    while (g_cross_val == 0)
        pKbWaitAddr(&g_cross_val, &expected, sizeof(LONG), INFINITE);
    return 0;
}

/* ---- Test 4: 300 concurrent RegisterWaitForSingleObject (multiplexing) ---- */
static volatile LONG g_rw_fired = 0;

static VOID CALLBACK RegWaitCb(PVOID param, BOOLEAN timedOut)
{
    HANDLE hDone = (HANDLE)param;
    if (!timedOut)
    {
        if (InterlockedIncrement(&g_rw_fired) == 300)
            SetEvent(hDone);
    }
}

static DWORD CountProcessThreads(DWORD pid)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te;
    DWORD count = 0;
    if (snap == INVALID_HANDLE_VALUE)
        return 0;
    te.dwSize = sizeof(te);
    if (Thread32First(snap, &te))
    {
        do
        {
            if (te.th32OwnerProcessID == pid)
                count++;
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
    return count;
}

int main(void)
{
    HANDLE th[8];
    DWORD wr, start;
    int i;
    int fail = 0;

    /* Test 1: SMP CondVar WakeConditionVariable */
    g_queue = g_produced = g_consumed = 0;
    start = GetTickCount();
    for (i = 0; i < 4; i++)
        th[i] = CreateThread(NULL, 0, CvProducer, (void *)0, 0, NULL);
    for (i = 0; i < 4; i++)
        th[4 + i] = CreateThread(NULL, 0, CvConsumer, (void *)0, 0, NULL);
    wr = WaitForMultipleObjects(8, th, TRUE, 15000);
    out("CVPROBE test1_wake wr=%lu prod=%ld cons=%ld ms=%lu\n",
        wr, g_produced, g_consumed, GetTickCount() - start);
    if (wr != WAIT_OBJECT_0 || g_produced != g_target || g_consumed != g_target)
    {
        out("CVPROBE FAIL test1_wake (DEADLOCK/LOST_WAKEUP)\n");
        fail++;
        for (i = 0; i < 8; i++) TerminateThread(th[i], 1);
    }
    for (i = 0; i < 8; i++) CloseHandle(th[i]);

    /* Test 1b: SMP CondVar WakeAllConditionVariable */
    g_queue = g_produced = g_consumed = 0;
    start = GetTickCount();
    for (i = 0; i < 4; i++)
        th[i] = CreateThread(NULL, 0, CvProducer, (void *)1, 0, NULL);
    for (i = 0; i < 4; i++)
        th[4 + i] = CreateThread(NULL, 0, CvConsumer, (void *)1, 0, NULL);
    wr = WaitForMultipleObjects(8, th, TRUE, 15000);
    out("CVPROBE test1b_wakeall wr=%lu prod=%ld cons=%ld ms=%lu\n",
        wr, g_produced, g_consumed, GetTickCount() - start);
    if (wr != WAIT_OBJECT_0 || g_produced != g_target || g_consumed != g_target)
    {
        out("CVPROBE FAIL test1b_wakeall (DEADLOCK/LOST_WAKEUP)\n");
        fail++;
        for (i = 0; i < 8; i++) TerminateThread(th[i], 1);
    }
    for (i = 0; i < 8; i++) CloseHandle(th[i]);

    /* Test 2: CondVar timeout vs concurrent wake */
    g_tstop = g_twakes = g_ttimeouts = 0;
    start = GetTickCount();
    for (i = 0; i < 4; i++)
        th[i] = CreateThread(NULL, 0, TimeoutSleeper, NULL, 0, NULL);
    for (i = 0; i < 2; i++)
        th[4 + i] = CreateThread(NULL, 0, TimeoutWaker, NULL, 0, NULL);
    wr = WaitForMultipleObjects(2, &th[4], TRUE, 15000);
    InterlockedExchange(&g_tstop, 1);
    WakeAllConditionVariable(&g_tcv);
    if (wr == WAIT_OBJECT_0)
        wr = WaitForMultipleObjects(4, th, TRUE, 10000);
    out("CVPROBE test2_timeout wr=%lu wakes=%ld timeouts=%ld ms=%lu\n",
        wr, g_twakes, g_ttimeouts, GetTickCount() - start);
    if (wr != WAIT_OBJECT_0)
    {
        out("CVPROBE FAIL test2_timeout (DEADLOCK)\n");
        fail++;
        for (i = 0; i < 6; i++) TerminateThread(th[i], 1);
    }
    for (i = 0; i < 6; i++) CloseHandle(th[i]);

    /* Test 3: Cross-DLL kernel32 vs kernelbase_ros SRWLock & WaitOnAddress */
    {
        HMODULE hk32 = GetModuleHandleA("kernel32.dll");
        HMODULE hkb = LoadLibraryA("kernelbase_ros.dll");
        HMODULE hnt = GetModuleHandleA("ntdll.dll");
        if (!hkb)
            hkb = LoadLibraryA("kernelbase.dll");

        pK32Acq = (PFN_SRW)GetProcAddress(hk32, "AcquireSRWLockExclusive");
        pK32Rel = (PFN_SRW)GetProcAddress(hk32, "ReleaseSRWLockExclusive");
        pKbAcq = hkb ? (PFN_SRW)GetProcAddress(hkb, "AcquireSRWLockExclusive") : NULL;
        pKbRel = hkb ? (PFN_SRW)GetProcAddress(hkb, "ReleaseSRWLockExclusive") : NULL;
        pKbTryShared = hkb ? (PFN_TRY_SRW)GetProcAddress(hkb, "TryAcquireSRWLockShared") : NULL;
        pKbWaitAddr = hkb ? (PFN_WAIT_ADDR)GetProcAddress(hkb, "WaitOnAddress") : NULL;
        pNtWakeAddr = hnt ? (PFN_WAKE_ADDR)GetProcAddress(hnt, "RtlWakeAddressSingle") : NULL;

        out("CVPROBE test3_ptrs k32=%p/%p kb=%p/%p trysh=%p wa=%p ntwa=%p\n",
            pK32Acq, pK32Rel, pKbAcq, pKbRel, pKbTryShared, pKbWaitAddr, pNtWakeAddr);

        if (!pKbTryShared)
        {
            out("CVPROBE FAIL test3_tryshared (kernelbase!TryAcquireSRWLockShared NULL)\n");
            fail++;
        }

        if (pK32Acq && pK32Rel && pKbAcq && pKbRel)
        {
            pKbAcq(&g_cross_srw);
            th[0] = CreateThread(NULL, 0, CrossSrwWaiter, NULL, 0, NULL);
            Sleep(200);
            pKbRel(&g_cross_srw);
            wr = WaitForSingleObject(th[0], 3000);
            out("CVPROBE test3_cross_srw wr=%lu\n", wr);
            if (wr != WAIT_OBJECT_0)
            {
                out("CVPROBE FAIL test3_cross_srw (SPLIT_BRAIN_DEADLOCK)\n");
                fail++;
                TerminateThread(th[0], 1);
            }
            CloseHandle(th[0]);
        }

        if (pKbWaitAddr && pNtWakeAddr)
        {
            g_cross_val = 0;
            th[0] = CreateThread(NULL, 0, CrossWaitAddrWaiter, NULL, 0, NULL);
            Sleep(200);
            InterlockedExchange(&g_cross_val, 1);
            pNtWakeAddr((PVOID)&g_cross_val);
            wr = WaitForSingleObject(th[0], 3000);
            out("CVPROBE test3_cross_waitaddr wr=%lu\n", wr);
            if (wr != WAIT_OBJECT_0)
            {
                out("CVPROBE FAIL test3_cross_waitaddr (SPLIT_BRAIN_DEADLOCK)\n");
                fail++;
                TerminateThread(th[0], 1);
            }
            CloseHandle(th[0]);
        }
    }

    /* Test 4: 300 concurrent RegisterWaitForSingleObject (> MAX_WORKERTHREADS=256) */
    {
        static HANDLE ev[300];
        static HANDLE rw[300];
        HANDLE hDone = CreateEventA(NULL, TRUE, FALSE, NULL);
        DWORD threads_peak = 0;
        int ok_reg = 0;
        g_rw_fired = 0;
        start = GetTickCount();
        for (i = 0; i < 300; i++)
        {
            ev[i] = CreateEventA(NULL, TRUE, FALSE, NULL);
            rw[i] = NULL;
            if (ev[i] && RegisterWaitForSingleObject(&rw[i], ev[i], RegWaitCb, hDone,
                                                     INFINITE,
                                                     WT_EXECUTEINWAITTHREAD | WT_EXECUTEONLYONCE))
            {
                ok_reg++;
            }
        }
        Sleep(100);
        threads_peak = CountProcessThreads(GetCurrentProcessId());
        for (i = 0; i < 300; i++)
        {
            if (ev[i]) SetEvent(ev[i]);
        }
        wr = WaitForSingleObject(hDone, 10000);
        for (i = 0; i < 300; i++)
        {
            if (rw[i]) UnregisterWaitEx(rw[i], INVALID_HANDLE_VALUE);
            if (ev[i]) CloseHandle(ev[i]);
        }
        CloseHandle(hDone);
        out("CVPROBE test4_regwait300 wr=%lu reg=%d fired=%ld threads=%lu ms=%lu\n",
            wr, ok_reg, g_rw_fired, threads_peak, GetTickCount() - start);
        if (wr != WAIT_OBJECT_0 || ok_reg != 300 || g_rw_fired != 300 || threads_peak > 32)
        {
            out("CVPROBE FAIL test4_regwait300 (STARVATION_OR_THREAD_EXPLOSION)\n");
            fail++;
        }
    }

    out("CVPROBE DONE fail=%d\n", fail);
    return fail;
}
