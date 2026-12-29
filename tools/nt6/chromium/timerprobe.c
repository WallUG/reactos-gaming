#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

struct data { HANDLE t, q; volatile LONG num_calls; int max_calls; };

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

static volatile LONG Concurrent, MaxConcurrent;

static void CALLBACK cb1(PVOID p, BOOLEAN timedOut) { InterlockedIncrement((LONG *)p); }

static void CALLBACK cb2(PVOID p, BOOLEAN timedOut)
{
    struct data *d = p;
    LONG now = InterlockedIncrement(&Concurrent), calls;
    if (now > MaxConcurrent) MaxConcurrent = now;
    if (d->t && (calls = InterlockedIncrement(&d->num_calls)) == d->max_calls)
    {
        BOOL ret = DeleteTimerQueueTimer(d->q, d->t, NULL);
        out("TIMERPROBE cb2 borrar ret=%d err=%lu\n", ret, GetLastError());
    }
    InterlockedDecrement(&Concurrent);
}

static void CALLBACK cb3(PVOID p, BOOLEAN timedOut)
{
    struct data *d = p;
    if (d->t && InterlockedIncrement(&d->num_calls) == d->max_calls)
        ChangeTimerQueueTimer(d->q, d->t, 10000, 0);
}

static void CALLBACK cb4(PVOID p, BOOLEAN timedOut)
{
    struct data *d = p;
    if (d->t)
    {
        ChangeTimerQueueTimer(d->q, d->t, 50, 50);
        InterlockedIncrement(&d->num_calls);
    }
}

int main(void)
{
    struct data d2, d3, d4;
    HANDLE q, t1, t2, t3, t4;
    LONG n1;
    int round;

    for (round = 0; round < 5; round++)
    {
        q = CreateTimerQueue();
        n1 = 0;
        CreateTimerQueueTimer(&t1, q, cb1, &n1, 10000, 0, 0);
        ChangeTimerQueueTimer(q, t1, 0, 0);
        d2.t = NULL; d2.num_calls = 0; d2.max_calls = 3; d2.q = q;
        CreateTimerQueueTimer(&t2, q, cb2, &d2, 10, 10, 0); d2.t = t2;
        d3.t = NULL; d3.num_calls = 0; d3.max_calls = 4; d3.q = q;
        CreateTimerQueueTimer(&t3, q, cb3, &d3, 10, 10, 0); d3.t = t3;
        d4.t = NULL; d4.num_calls = 0; d4.q = q;
        CreateTimerQueueTimer(&t4, q, cb4, &d4, 10, 0, 0); d4.t = t4;
        Sleep(500);
        DeleteTimerQueueEx(q, INVALID_HANDLE_VALUE);
        out("TIMERPROBE ronda=%d n1=%ld d2=%ld d3=%ld d4=%ld max_concurrente_cb2=%ld\n",
            round, n1, d2.num_calls, d3.num_calls, d4.num_calls, MaxConcurrent);
        MaxConcurrent = 0;
    }
    return 0;
}
