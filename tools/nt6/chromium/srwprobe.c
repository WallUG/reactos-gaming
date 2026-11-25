#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

static SRWLOCK Lock = SRWLOCK_INIT;
static volatile LONG Counter;
static LONG Plain;

static void out(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
}

static DWORD WINAPI Waiter(void *param)
{
    if (param)
    {
        AcquireSRWLockShared(&Lock);
        InterlockedIncrement(&Counter);
        ReleaseSRWLockShared(&Lock);
    }
    else
    {
        AcquireSRWLockExclusive(&Lock);
        InterlockedIncrement(&Counter);
        ReleaseSRWLockExclusive(&Lock);
    }
    return 0;
}

static DWORD WINAPI Stress(void *param)
{
    ULONG_PTR id = (ULONG_PTR)param;
    LONG i, seen;

    for (i = 0; i < 100000; i++)
    {
        if ((i + id) % 4 == 0)
        {
            AcquireSRWLockShared(&Lock);
            seen = Plain;
            if (seen < 0)
                InterlockedIncrement(&Counter);
            ReleaseSRWLockShared(&Lock);
        }
        else
        {
            AcquireSRWLockExclusive(&Lock);
            Plain = Plain + 1;
            ReleaseSRWLockExclusive(&Lock);
        }
    }
    return 0;
}

static double cpu_ms(HANDLE *threads, int n)
{
    FILETIME c, e, k, u;
    ULONGLONG total = 0;
    int i;

    for (i = 0; i < n; i++)
    {
        GetThreadTimes(threads[i], &c, &e, &k, &u);
        total += ((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) +
                 ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime);
    }
    return total / 10000.0;
}

int main(void)
{
    HANDLE threads[8];
    DWORD start;
    int i;

    AcquireSRWLockExclusive(&Lock);
    for (i = 0; i < 8; i++)
        threads[i] = CreateThread(NULL, 0, Waiter, (void *)(ULONG_PTR)(i & 1), 0, NULL);
    Sleep(2000);
    ReleaseSRWLockExclusive(&Lock);
    WaitForMultipleObjects(8, threads, TRUE, 10000);
    out("SRWPROBE espera contador=%ld cpu_esperando_ms=%.0f\n", Counter, cpu_ms(threads, 8));
    for (i = 0; i < 8; i++)
        CloseHandle(threads[i]);

    Counter = 0;
    start = GetTickCount();
    for (i = 0; i < 8; i++)
        threads[i] = CreateThread(NULL, 0, Stress, (void *)(ULONG_PTR)i, 0, NULL);
    out("SRWPROBE estres espera=%lu\n", WaitForMultipleObjects(8, threads, TRUE, 300000));
    out("SRWPROBE estres plain=%ld esperado=%ld negativos=%ld ms=%lu cpu_ms=%.0f\n",
        Plain, 8L * 75000, Counter, GetTickCount() - start, cpu_ms(threads, 8));
    out("SRWPROBE fin\n");
    return 0;
}
