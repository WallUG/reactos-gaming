/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     AVX registers that survive the scheduler and the exceptions
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -mavx2 -Wall -o avx64.exe avx.c (and i686 for x86)
 *
 * Run QEMU with -cpu host: its default processor has no AVX.
 */

#include <windows.h>
#include <stdio.h>
#include <cpuid.h>

static unsigned Tests, Failures;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

#ifndef PF_XSAVE_ENABLED
#define PF_XSAVE_ENABLED 17
#endif
#define FEATURE_AVX  39
#define FEATURE_AVX2 40

typedef struct { DWORD Value[8][8]; } YMM;

static void Fill(YMM *Registers, DWORD Seed)
{
    int i, j;

    for (i = 0; i < 8; i++) for (j = 0; j < 8; j++) Registers->Value[i][j] = Seed + i * 0x100 + j;
}

/* Loads the eight registers, waits, and stores them: no call and no system call between */
static void __attribute__((noinline)) Spin(const YMM *In, YMM *Out, DWORD Count)
{
    __asm__ __volatile__(
        "vmovdqu (%1), %%ymm0\n vmovdqu 32(%1), %%ymm1\n vmovdqu 64(%1), %%ymm2\n vmovdqu 96(%1), %%ymm3\n"
        "vmovdqu 128(%1), %%ymm4\n vmovdqu 160(%1), %%ymm5\n vmovdqu 192(%1), %%ymm6\n vmovdqu 224(%1), %%ymm7\n"
        "1: pause\n dec %0\n jnz 1b\n"
        "vmovdqu %%ymm0, (%2)\n vmovdqu %%ymm1, 32(%2)\n vmovdqu %%ymm2, 64(%2)\n vmovdqu %%ymm3, 96(%2)\n"
        "vmovdqu %%ymm4, 128(%2)\n vmovdqu %%ymm5, 160(%2)\n vmovdqu %%ymm6, 192(%2)\n vmovdqu %%ymm7, 224(%2)\n"
        "vzeroupper\n"
        : "+r"(Count) : "r"(In), "r"(Out)
        : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
}

/* The same with an exception between */
static void __attribute__((noinline)) Break(const YMM *In, YMM *Out)
{
    __asm__ __volatile__(
        "vmovdqu (%0), %%ymm0\n vmovdqu 32(%0), %%ymm1\n vmovdqu 64(%0), %%ymm2\n vmovdqu 96(%0), %%ymm3\n"
        "vmovdqu 128(%0), %%ymm4\n vmovdqu 160(%0), %%ymm5\n vmovdqu 192(%0), %%ymm6\n vmovdqu 224(%0), %%ymm7\n"
        "ud2\n"
        "vmovdqu %%ymm0, (%1)\n vmovdqu %%ymm1, 32(%1)\n vmovdqu %%ymm2, 64(%1)\n vmovdqu %%ymm3, 96(%1)\n"
        "vmovdqu %%ymm4, 128(%1)\n vmovdqu %%ymm5, 160(%1)\n vmovdqu %%ymm6, 192(%1)\n vmovdqu %%ymm7, 224(%1)\n"
        "vzeroupper\n"
        : : "r"(In), "r"(Out)
        : "memory", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
}

static BOOL SeenState;

static LONG WINAPI Handler(EXCEPTION_POINTERS *Pointers)
{
    if (Pointers->ExceptionRecord->ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION) return EXCEPTION_CONTINUE_SEARCH;
    if (Pointers->ContextRecord->ContextFlags & 0x40) SeenState = TRUE;
    __asm__ __volatile__("vzeroall" : : : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
#ifdef _WIN64
    Pointers->ContextRecord->Rip += 2;
#else
    Pointers->ContextRecord->Eip += 2;
#endif
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* The part of a context that has the SSE and x87 registers */
#ifdef _WIN64
#define LEGACY(Context) ((BYTE *)&(Context)->FltSave)
#define CONTEXT_LEGACY CONTEXT_FLOATING_POINT
#else
#define LEGACY(Context) ((Context)->ExtendedRegisters)
#define CONTEXT_LEGACY (CONTEXT_FLOATING_POINT | CONTEXT_EXTENDED_REGISTERS)
#endif
#define STATE_FLAG 0x40
#define SSE_OFFSET 160
#define MXCSR_OFFSET 24

static WORD ReadControl(void) { WORD Value; __asm__ __volatile__("fnstcw %0" : "=m"(Value)); return Value; }
static DWORD ReadMxcsr(void) { DWORD Value; __asm__ __volatile__("stmxcsr %0" : "=m"(Value)); return Value; }

static WORD SeenControl;
static DWORD SeenMxcsr;

/* Notes what the context says, and changes it: rounding up, 53 bits in the x87 */
static LONG WINAPI FloatHandler(EXCEPTION_POINTERS *Pointers)
{
    CONTEXT *Context = Pointers->ContextRecord;

    if (Pointers->ExceptionRecord->ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION) return EXCEPTION_CONTINUE_SEARCH;
    SeenControl = *(WORD *)LEGACY(Context);
    SeenMxcsr = *(DWORD *)(LEGACY(Context) + MXCSR_OFFSET);
    *(WORD *)LEGACY(Context) = 0xA7F;
    *(DWORD *)(LEGACY(Context) + MXCSR_OFFSET) = 0x5F80;
#ifdef _WIN64
    Context->MxCsr = 0x5F80;
    Context->Rip += 2;
#else
    Context->FloatSave.ControlWord = 0xA7F;
    Context->Eip += 2;
#endif
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void TestFloat(void)
{
    void *Handler = AddVectoredExceptionHandler(1, FloatHandler);
    WORD Control = 0x67F, OldControl = ReadControl();
    DWORD Mxcsr = 0x3F80, OldMxcsr = ReadMxcsr();

    __asm__ __volatile__("fldcw %0\n ldmxcsr %1\n ud2" : : "m"(Control), "m"(Mxcsr));
    Control = ReadControl();
    Mxcsr = ReadMxcsr();
    __asm__ __volatile__("fldcw %0\n ldmxcsr %1" : : "m"(OldControl), "m"(OldMxcsr));
    RemoveVectoredExceptionHandler(Handler);
    ok(SeenControl == 0x67F, "palabra de control x87 en la excepcion: %#x\n", SeenControl);
    ok((SeenMxcsr & ~0x3F) == 0x3F80, "MXCSR en la excepcion: %#lx\n", SeenMxcsr);
    ok(Control == 0xA7F, "palabra de control x87 que puso el manejador: %#x\n", Control);
    ok((Mxcsr & ~0x3F) == 0x5F80, "MXCSR que puso el manejador: %#lx\n", Mxcsr);

}

static LONG WINAPI RaiseHandler(EXCEPTION_POINTERS *Pointers)
{
    if (Pointers->ExceptionRecord->ExceptionCode != 0xE0001234) return EXCEPTION_CONTINUE_SEARCH;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void TestRaise(void)
{
    void *Handler = AddVectoredExceptionHandler(1, RaiseHandler);
    WORD Control = 0x67F, OldControl = ReadControl();
    DWORD Mxcsr = 0x3F80, OldMxcsr = ReadMxcsr();

    __asm__ __volatile__("fldcw %0\n ldmxcsr %1" : : "m"(Control), "m"(Mxcsr));
    RaiseException(0xE0001234, 0, 0, NULL);
    Control = ReadControl();
    Mxcsr = ReadMxcsr();
    __asm__ __volatile__("fldcw %0\n ldmxcsr %1" : : "m"(OldControl), "m"(OldMxcsr));
    RemoveVectoredExceptionHandler(Handler);
    ok(Control == 0x67F, "RaiseException cambia la palabra de control x87: %#x\n", Control);
    ok((Mxcsr & ~0x3F) == 0x3F80, "RaiseException cambia MXCSR: %#lx\n", Mxcsr);
}

typedef struct { YMM In, Out; volatile LONG Ready; } PARKED;

/* Eight registers and a loop that only a new context ends (EBX or RBX to 0) */
static DWORD WINAPI Parked(void *Parameter)
{
    PARKED *Data = Parameter;
    LONG_PTR Go = 1;

    __asm__ __volatile__(
        "vmovdqu (%1), %%ymm0\n vmovdqu 32(%1), %%ymm1\n vmovdqu 64(%1), %%ymm2\n vmovdqu 96(%1), %%ymm3\n"
        "vmovdqu 128(%1), %%ymm4\n vmovdqu 160(%1), %%ymm5\n vmovdqu 192(%1), %%ymm6\n vmovdqu 224(%1), %%ymm7\n"
        "movl $1, 512(%1)\n"
        "1: pause\n test %0, %0\n jnz 1b\n"
        "vmovdqu %%ymm0, 256(%1)\n vmovdqu %%ymm1, 288(%1)\n vmovdqu %%ymm2, 320(%1)\n vmovdqu %%ymm3, 352(%1)\n"
        "vmovdqu %%ymm4, 384(%1)\n vmovdqu %%ymm5, 416(%1)\n vmovdqu %%ymm6, 448(%1)\n vmovdqu %%ymm7, 480(%1)\n"
        "vzeroupper\n"
        : "+b"(Go) : "S"(Data)
        : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
    return 0;
}

static void TestThread(void)
{
    BOOL (WINAPI *Initialize)(void *, DWORD, CONTEXT **, DWORD *) = (void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "InitializeContext");
    void *(WINAPI *Locate)(CONTEXT *, DWORD, DWORD *) = (void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "LocateXStateFeature");
    BOOL (WINAPI *SetMask)(CONTEXT *, DWORD64) = (void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetXStateFeaturesMask");
    DWORD Length = 0, Size = 0, i, j, Wrong = 0, High = 0;
    static PARKED Data;
    CONTEXT *Context;
    DWORD *Sse, *Avx;
    HANDLE Thread;
    void *Buffer;

    ok(Initialize && Locate && SetMask, "faltan InitializeContext, LocateXStateFeature o SetXStateFeaturesMask\n");
    if (!Initialize || !Locate || !SetMask) return;
    ok(!Initialize(NULL, CONTEXT_ALL | STATE_FLAG, NULL, &Length) && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "InitializeContext: %lu\n", GetLastError());
    ok(Length > sizeof(CONTEXT), "un contexto con los YMM mide %lu\n", Length);
    Buffer = calloc(1, Length);
    ok(Initialize(Buffer, CONTEXT_ALL | STATE_FLAG, &Context, &Length), "InitializeContext: %lu\n", GetLastError());

    Fill(&Data.In, 0x7000000);
    Thread = CreateThread(NULL, 0, Parked, &Data, 0, NULL);
    while (!Data.Ready) Sleep(1);
    SuspendThread(Thread);

    ok(SetMask(Context, 4), "SetXStateFeaturesMask\n");
    ok(GetThreadContext(Thread, Context), "GetThreadContext con los YMM: %lu\n", GetLastError());
    Sse = Locate(Context, 1, &Size);
    ok(Sse == (DWORD *)(LEGACY(Context) + SSE_OFFSET), "registros SSE en %p, el contexto en %p\n", Sse, Context);
    Avx = Locate(Context, 2, &Size);
    ok(Avx && Size >= 128, "registros AVX en %p, %lu bytes\n", Avx, Size);
    if (Avx)
    {
        for (i = 0; i < 8; i++) for (j = 0; j < 4; j++)
        {
            if (Sse[i * 4 + j] != Data.In.Value[i][j]) Wrong++;
            if (Avx[i * 4 + j] != Data.In.Value[i][j + 4]) High++;
            Sse[i * 4 + j] ^= 0xFFFF0000;
            Avx[i * 4 + j] ^= 0xFF00FF00;
        }
        ok(!Wrong, "%lu valores de los XMM de otro hilo son otros\n", Wrong);
        ok(!High, "%lu valores de la mitad alta de los YMM de otro hilo son otros\n", High);
    }

    /* The reserved bits of MXCSR must not get to the processor */
    *(DWORD *)(LEGACY(Context) + MXCSR_OFFSET) = 0xFFFFFFFF;
#ifdef _WIN64
    Context->MxCsr = 0xFFFFFFFF;
    Context->Rbx = 0;
#else
    Context->Ebx = 0;
#endif
    ok(SetThreadContext(Thread, Context), "SetThreadContext con los YMM: %lu\n", GetLastError());
    ResumeThread(Thread);
    ok(!WaitForSingleObject(Thread, 10000), "el hilo no sigue con el contexto nuevo\n");
    Wrong = High = 0;
    for (i = 0; i < 8; i++) for (j = 0; j < 4; j++)
    {
        if (Data.Out.Value[i][j] != (Data.In.Value[i][j] ^ 0xFFFF0000)) Wrong++;
        if (Data.Out.Value[i][j + 4] != (Data.In.Value[i][j + 4] ^ 0xFF00FF00)) High++;
    }
    ok(!Wrong, "SetThreadContext: %lu valores de los XMM son otros\n", Wrong);
    ok(!High, "SetThreadContext: %lu valores de la mitad alta de los YMM son otros\n", High);
    CloseHandle(Thread);
    free(Buffer);
}

static volatile LONG Bad, Rounds;

static DWORD WINAPI Worker(void *Parameter)
{
    DWORD Start = GetTickCount(), n = 0;
    YMM In, Out;

    while (GetTickCount() - Start < 4000)
    {
        Fill(&In, ((DWORD)(ULONG_PTR)Parameter << 24) + (n++ << 12));
        Spin(&In, &Out, 200000);
        if (memcmp(&In, &Out, sizeof(In))) InterlockedIncrement(&Bad);
        InterlockedIncrement(&Rounds);
    }
    return 0;
}

int main(void)
{
    unsigned a, b = 0, c = 0, d, a7 = 0, b7 = 0, Low = 0, High;
    ULONG64 (WINAPI *GetFeatures)(void);
    HANDLE Threads[8];
    int i, n = 0, m = 0;
    YMM In, Out;

    TestFloat();
    TestRaise();
    __get_cpuid(1, &a, &b, &c, &d);
    __get_cpuid_count(7, 0, &a7, &b7, &d, &d);
    printf("  procesador: AVX %d, AVX2 %d, OSXSAVE %d\n", !!(c & bit_AVX), !!(b7 & bit_AVX2), !!(c & bit_OSXSAVE));
    if (!(c & bit_AVX)) { printf("avx: el procesador no lo tiene; %u pruebas, %u fallos\n", Tests, Failures); return Failures != 0; }
    ok(c & bit_OSXSAVE, "el sistema no enciende XSAVE: ningun programa usa AVX\n");
    if (c & bit_OSXSAVE)
    {
        __asm__ __volatile__("xgetbv" : "=a"(Low), "=d"(High) : "c"(0));
        ok((Low & 6) == 6, "XCR0 %#x: sin los registros YMM\n", Low);
    }
    ok(IsProcessorFeaturePresent(PF_XSAVE_ENABLED), "PF_XSAVE_ENABLED\n");
    ok(IsProcessorFeaturePresent(FEATURE_AVX), "PF_AVX_INSTRUCTIONS_AVAILABLE\n");
    ok(!!IsProcessorFeaturePresent(FEATURE_AVX2) == !!(b7 & bit_AVX2), "PF_AVX2_INSTRUCTIONS_AVAILABLE\n");
    GetFeatures = (void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetEnabledXStateFeatures");
    ok(GetFeatures != NULL, "no hay GetEnabledXStateFeatures\n");
    if (GetFeatures) ok((GetFeatures() & 7) == 7, "GetEnabledXStateFeatures: %#x\n", (unsigned)GetFeatures());
    if ((Low & 6) != 6) goto End;

    for (i = 0; i < 8; i++) Threads[i] = CreateThread(NULL, 0, Worker, (void *)(ULONG_PTR)(i + 1), 0, NULL);
    WaitForMultipleObjects(8, Threads, TRUE, INFINITE);
    ok(!Bad, "%ld de %ld vueltas con otros valores en los YMM\n", Bad, Rounds);
    printf("  %ld vueltas en 8 hilos\n", Rounds);

    AddVectoredExceptionHandler(1, Handler);
    for (i = 0; i < 1000; i++)
    {
        int j, k;

        Fill(&In, i << 12);
        memset(&Out, 0, sizeof(Out));
        Break(&In, &Out);
        for (j = 0; j < 8; j++)
            for (k = 0; k < 8; k++)
                if (In.Value[j][k] != Out.Value[j][k]) { if (k < 4) n++; else m++; }
    }
    ok(!n, "tras una excepcion, %d valores de los XMM cambian\n", n);
    ok(!m, "tras una excepcion, %d valores de la mitad alta de los YMM cambian\n", m);
    ok(SeenState, "el contexto de la excepcion no tiene CONTEXT_XSTATE\n");
    TestThread();
End:
    printf("avx: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
