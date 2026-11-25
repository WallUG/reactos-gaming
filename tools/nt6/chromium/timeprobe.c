#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

typedef VOID (WINAPI *PQIT)(PULONGLONG);
typedef BOOL (WINAPI *PQUIT)(PULONGLONG);
typedef BOOL (WINAPI *PCOH)(HANDLE, HANDLE);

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

int main(void)
{
    HMODULE k = LoadLibraryA("api-ms-win-core-realtime-l1-1-1.dll");
    HMODULE h = LoadLibraryA("api-ms-win-core-handle-l1-1-0.dll");
    PQIT qit = (PQIT)GetProcAddress(k, "QueryInterruptTime");
    PQIT qitp = (PQIT)GetProcAddress(k, "QueryInterruptTimePrecise");
    PQUIT quit = (PQUIT)GetProcAddress(k, "QueryUnbiasedInterruptTime");
    PQIT quitp = (PQIT)GetProcAddress(k, "QueryUnbiasedInterruptTimePrecise");
    PCOH coh = (PCOH)GetProcAddress(h, "CompareObjectHandles");
    ULONGLONG a = 0, b = 0, c = 0, d = 0, prev = 0, tick;
    HANDLE e1, e2, dup;
    int i, monotonic = 1;

    out("TIMEPROBE apisets realtime=%p handle=%p funcs=%d%d%d%d%d\n", k, h, !!qit, !!qitp, !!quit, !!quitp, !!coh);
    if (!qit || !qitp || !quit || !quitp || !coh)
        return 1;

    tick = GetTickCount64();
    qit(&a);
    qitp(&b);
    out("TIMEPROBE interrupt_ms=%llu precise_ms=%llu tick_ms=%llu unbiased=%d\n", a / 10000, b / 10000, tick, quit(&c));
    quitp(&d);
    out("TIMEPROBE unbiased_ms=%llu unbiased_precise_ms=%llu diferencia_precise_normal_ms=%lld\n",
        c / 10000, d / 10000, (long long)(b - a) / 10000);
    for (i = 0; i < 100000; i++)
    {
        qitp(&b);
        if (b < prev)
            monotonic = 0;
        prev = b;
    }
    Sleep(1000);
    qit(&c);
    qitp(&d);
    out("TIMEPROBE monotona=%d tras_1s interrupt_delta_ms=%llu precise_delta_ms=%llu\n", monotonic, (c - a) / 10000, (d - prev) / 10000);

    e1 = CreateEventA(NULL, FALSE, FALSE, NULL);
    e2 = CreateEventA(NULL, FALSE, FALSE, NULL);
    DuplicateHandle(GetCurrentProcess(), e1, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS);
    out("TIMEPROBE coh_mismo=%d\n", coh(e1, dup));
    {
        BOOL r;
        SetLastError(0);
        r = coh(e1, e2);
        out("TIMEPROBE coh_distinto=%d err=%lu\n", r, GetLastError());
        SetLastError(0);
        r = coh(e1, (HANDLE)0x1234);
        out("TIMEPROBE coh_invalido=%d err=%lu\n", r, GetLastError());
    }
    out("TIMEPROBE fin\n");
    return 0;
}
