#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

static DWORD Index[3];
static PVOID Seen[3];
static LONG Calls[3];
static PVOID MainFiber;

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

static void record(int i, PVOID data)
{
    Seen[i] = data;
    InterlockedIncrement(&Calls[i]);
}

static void WINAPI Callback0(PVOID data) { record(0, data); }
static void WINAPI Callback1(PVOID data) { record(1, data); }
static void WINAPI Callback2(PVOID data) { record(2, data); }

static void WINAPI FiberProc(PVOID param)
{
    int i;

    for (i = 0; i < 3; i++)
        FlsSetValue(Index[i], (PVOID)(ULONG_PTR)(0x1000 * (i + 1)));
    SwitchToFiber(MainFiber);
}

int main(void)
{
    PFLS_CALLBACK_FUNCTION callbacks[3] = { Callback0, Callback1, Callback2 };
    PVOID fiber;
    int i, ok = 1;

    for (i = 0; i < 3; i++)
        Index[i] = FlsAlloc(callbacks[i]);
    out("FLSPROBE indices %lu %lu %lu\n", Index[0], Index[1], Index[2]);

    MainFiber = ConvertThreadToFiberEx(NULL, 0);
    fiber = CreateFiberEx(0, 1024 * 1024, 0, FiberProc, NULL);
    SwitchToFiber(fiber);
    DeleteFiber(fiber);
    ConvertFiberToThread();

    for (i = 0; i < 3; i++)
    {
        out("FLSPROBE callback%d llamadas=%ld dato=%p esperado=%p\n", i, Calls[i], Seen[i], (PVOID)(ULONG_PTR)(0x1000 * (i + 1)));
        if (Calls[i] != 1 || Seen[i] != (PVOID)(ULONG_PTR)(0x1000 * (i + 1)))
            ok = 0;
    }
    out("FLSPROBE resultado=%s\n", ok ? "OK" : "MAL");
    return 0;
}
