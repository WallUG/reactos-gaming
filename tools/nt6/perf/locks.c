/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Locks and the heap from several threads: that they are right, and how fast
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O2 -Wall -o locks64.exe locks.c (and i686 for x86)
 *
 * locks.exe [seconds per measure]
 */

#define __USE_MINGW_ANSI_STDIO 1
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define MAX_THREADS 8

static unsigned Tests, Failures;
static DWORD Milliseconds = 2000, Processors = 1;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

static double Now(void)
{
    LARGE_INTEGER Count, Frequency;

    QueryPerformanceCounter(&Count);
    QueryPerformanceFrequency(&Frequency);
    return (double)Count.QuadPart / Frequency.QuadPart;
}

/* THE SECTION ****************************************************************/

static CRITICAL_SECTION Section;
static volatile LONG Stop;
static struct { ULONGLONG a, b, c; } Guarded;
static DWORD Outside;

typedef struct { HANDLE Thread; ULONGLONG Rounds, Longest; DWORD Seed, Bad; } WORKER;

static WORKER Workers[MAX_THREADS];

static DWORD WINAPI SectionThread(void *Parameter)
{
    WORKER *Worker = Parameter;
    volatile DWORD Work;
    DWORD i;

    while (!Stop)
    {
        EnterCriticalSection(&Section);
        if (Guarded.a != Guarded.b || Guarded.b != Guarded.c) Worker->Bad++;
        Guarded.a++; Guarded.b++; Guarded.c++;
        LeaveCriticalSection(&Section);
        Worker->Rounds++;
        for (i = 0; i < Outside; i++) Work = i;
    }
    (void)Work;
    return 0;
}

static double Run(LPTHREAD_START_ROUTINE Routine, int Count, ULONGLONG *Least)
{
    ULONGLONG Total = 0;
    DWORD Bad = 0;
    double Start;
    int i;

    Stop = FALSE;
    memset(Workers, 0, sizeof(Workers));
    Start = Now();
    for (i = 0; i < Count; i++)
    {
        Workers[i].Seed = i + 1;
        Workers[i].Thread = CreateThread(NULL, 0, Routine, &Workers[i], 0, NULL);
    }
    /* Con menos procesadores que hilos, que les toque turno a todos */
    Sleep(max(Milliseconds, Count * 400 / Processors));
    Stop = TRUE;
    *Least = ~0ull;
    for (i = 0; i < Count; i++)
    {
        ok(WaitForSingleObject(Workers[i].Thread, 20000) == WAIT_OBJECT_0, "un hilo no termina\n");
        CloseHandle(Workers[i].Thread);
        Total += Workers[i].Rounds;
        if (Workers[i].Rounds < *Least) *Least = Workers[i].Rounds;
        Bad += Workers[i].Bad;
    }
    ok(!Bad, "%lu datos mal con %d hilos\n", Bad, Count);
    return Total / (Now() - Start);
}

static DWORD WINAPI TryThread(void *Parameter) { return TryEnterCriticalSection(Parameter); }

static DWORD WINAPI WaitThread(void *Parameter)
{
    EnterCriticalSection(Parameter);
    LeaveCriticalSection(Parameter);
    return 7;
}

static void TestSection(void)
{
    static const DWORD Works[] = { 0, 300 };
    ULONGLONG Least, Total;
    HANDLE Thread, Many[MAX_THREADS];
    SYSTEM_INFO Info;
    DWORD Code, i, j;
    double Speed;

    GetSystemInfo(&Info);
    Processors = Info.dwNumberOfProcessors;
    printf("  %lu procesadores\n", Processors);

    InitializeCriticalSection(&Section);
    ok(Section.LockCount == -1 && !Section.RecursionCount && !Section.OwningThread, "una seccion nueva no esta libre\n");
    EnterCriticalSection(&Section);
    ok(Section.LockCount == -2, "LockCount ocupada: %ld\n", Section.LockCount);
    EnterCriticalSection(&Section);
    ok(Section.RecursionCount == 2, "entrada anidada: %ld\n", Section.RecursionCount);
    ok(TryEnterCriticalSection(&Section), "TryEnterCriticalSection del propio dueno\n");
    LeaveCriticalSection(&Section);
    LeaveCriticalSection(&Section);
    Thread = CreateThread(NULL, 0, TryThread, &Section, 0, NULL);
    WaitForSingleObject(Thread, INFINITE);
    GetExitCodeThread(Thread, &Code);
    CloseHandle(Thread);
    ok(!Code, "TryEnterCriticalSection entra en una ocupada\n");

    for (i = 0; i < MAX_THREADS; i++) Many[i] = CreateThread(NULL, 0, WaitThread, &Section, 0, NULL);
    Sleep(200);
    ok(Section.LockCount == -2 - 4 * MAX_THREADS, "LockCount con %d hilos en espera: %ld\n", MAX_THREADS, Section.LockCount);
    ok(WaitForSingleObject(Many[0], 0) == WAIT_TIMEOUT, "un hilo entra en una seccion ocupada\n");
    LeaveCriticalSection(&Section);
    ok(WaitForMultipleObjects(MAX_THREADS, Many, TRUE, 10000) == WAIT_OBJECT_0, "los que esperaban no despiertan\n");
    for (i = 0; i < MAX_THREADS; i++) CloseHandle(Many[i]);
    ok(Section.LockCount == -1 && !Section.OwningThread, "la seccion no queda libre: %ld\n", Section.LockCount);
    DeleteCriticalSection(&Section);

    ok(InitializeCriticalSectionAndSpinCount(&Section, 4000), "InitializeCriticalSectionAndSpinCount\n");
    Code = SetCriticalSectionSpinCount(&Section, 1000);
    ok(Info.dwNumberOfProcessors == 1 || Code == 4000, "SetCriticalSectionSpinCount devuelve %lu\n", Code);
    Code = SetCriticalSectionSpinCount(&Section, 4000);
    ok(Info.dwNumberOfProcessors == 1 || Code == 1000, "SetCriticalSectionSpinCount devuelve %lu\n", Code);
    DeleteCriticalSection(&Section);

    InitializeCriticalSection(&Section);
    for (i = 0; i < 2; i++) for (j = 1; j <= 8; j *= 2)
    {
        Outside = Works[i];
        memset(&Guarded, 0, sizeof(Guarded));
        Speed = Run(SectionThread, j, &Least);
        for (Total = 0, Code = 0; Code < j; Code++) Total += Workers[Code].Rounds;
        ok(Guarded.a == Total, "la seccion no excluye: %llu de %llu\n", Guarded.a, Total);
        ok(Least, "un hilo no ha entrado nunca\n");
        printf("  seccion critica, %lu hilos, trabajo fuera %3lu: %9.0f entradas/s; el que menos, %llu\n", j, Outside, Speed, Least);
    }
    DeleteCriticalSection(&Section);
}

/* SLIM LOCKS *****************************************************************/

static SRWLOCK Slim;
static DWORD Writers;

static DWORD WINAPI SlimThread(void *Parameter)
{
    WORKER *Worker = Parameter;
    volatile DWORD Work;
    DWORD i, Round = Worker->Seed;

    while (!Stop)
    {
        if (++Round % 16 < Writers)
        {
            AcquireSRWLockExclusive(&Slim);
            if (Guarded.a != Guarded.b || Guarded.b != Guarded.c) Worker->Bad++;
            Guarded.a++; Guarded.b++; Guarded.c++;
            ReleaseSRWLockExclusive(&Slim);
            Worker->Longest++;
        }
        else
        {
            AcquireSRWLockShared(&Slim);
            if (Guarded.a != Guarded.b || Guarded.b != Guarded.c) Worker->Bad++;
            ReleaseSRWLockShared(&Slim);
        }
        Worker->Rounds++;
        for (i = 0; i < 100; i++) Work = i;
    }
    (void)Work;
    return 0;
}

static CONDITION_VARIABLE Filled, Emptied;
static LONG Queue[8];
static DWORD Count, First;
static LONGLONG Put, Got;
static BOOL UseSection;

static void Lock(void) { if (UseSection) EnterCriticalSection(&Section); else AcquireSRWLockExclusive(&Slim); }
static void Unlock(void) { if (UseSection) LeaveCriticalSection(&Section); else ReleaseSRWLockExclusive(&Slim); }
static BOOL Sleeps(CONDITION_VARIABLE *Variable, DWORD Time)
{
    return UseSection ? SleepConditionVariableCS(Variable, &Section, Time) : SleepConditionVariableSRW(Variable, &Slim, Time, 0);
}

/* Half of the threads put numbers in a queue and the other half take them */
static DWORD WINAPI QueueThread(void *Parameter)
{
    WORKER *Worker = Parameter;
    LONG Value;

    while (!Stop)
    {
        Lock();
        if (Worker->Seed % 2)
        {
            while (Count == 8 && !Stop) Sleeps(&Emptied, 100);
            if (Count < 8)
            {
                Value = Worker->Rounds & 0xFFFF;
                Queue[(First + Count++) % 8] = Value;
                Put += Value;
                Worker->Rounds++;
            }
            Unlock();
            WakeConditionVariable(&Filled);
        }
        else
        {
            while (!Count && !Stop) Sleeps(&Filled, 100);
            if (Count)
            {
                Got += Queue[First];
                First = (First + 1) % 8;
                Count--;
                Worker->Rounds++;
            }
            Unlock();
            WakeConditionVariable(&Emptied);
        }
    }
    return 0;
}

static volatile LONG Woken;

static DWORD WINAPI SleepThread(void *Parameter)
{
    DWORD Time = (DWORD)(ULONG_PTR)Parameter;
    BOOL Result;

    AcquireSRWLockShared(&Slim);
    Result = SleepConditionVariableSRW(&Filled, &Slim, Time, CONDITION_VARIABLE_LOCKMODE_SHARED);
    if (Result) InterlockedIncrement(&Woken);
    else if (GetLastError() != ERROR_TIMEOUT) InterlockedExchange(&Woken, -1000);
    ReleaseSRWLockShared(&Slim);
    return 0;
}

static DWORD WINAPI OwnerThread(void *Parameter)
{
    if (Parameter) AcquireSRWLockExclusive(&Slim); else AcquireSRWLockShared(&Slim);
    InterlockedIncrement(&Woken);
    Sleep(50);
    if (Parameter) ReleaseSRWLockExclusive(&Slim); else ReleaseSRWLockShared(&Slim);
    return 0;
}

static void TestSlim(void)
{
    static const DWORD Shares[] = { 16, 2, 0 };
    BOOLEAN (WINAPI *TryExclusive)(PSRWLOCK) = (void *)GetProcAddress(GetModuleHandleA("ntdll"), "RtlTryAcquireSRWLockExclusive");
    BOOLEAN (WINAPI *TryShared)(PSRWLOCK) = (void *)GetProcAddress(GetModuleHandleA("ntdll"), "RtlTryAcquireSRWLockShared");
    ULONGLONG Least, Writes;
    HANDLE Many[MAX_THREADS];
    DWORD i, j, k, Time;
    double Speed;

    InitializeSRWLock(&Slim);
    InitializeConditionVariable(&Filled);
    InitializeConditionVariable(&Emptied);

    AcquireSRWLockShared(&Slim);
    ok(TryShared(&Slim), "dos lectores no entran\n");
    ok(!TryExclusive(&Slim), "un escritor entra con lectores\n");
    ReleaseSRWLockShared(&Slim);
    ReleaseSRWLockShared(&Slim);
    ok(TryExclusive(&Slim), "el cerrojo no queda libre\n");
    ok(!TryShared(&Slim) && !TryExclusive(&Slim), "alguien entra con un escritor\n");
    Woken = 0;
    for (i = 0; i < MAX_THREADS; i++) Many[i] = CreateThread(NULL, 0, OwnerThread, (void *)(ULONG_PTR)(i % 4 == 1), 0, NULL);
    Sleep(200);
    ok(!Woken, "%ld hilos entran con un escritor\n", Woken);
    ReleaseSRWLockExclusive(&Slim);
    ok(WaitForMultipleObjects(MAX_THREADS, Many, TRUE, 10000) == WAIT_OBJECT_0, "los que esperaban no despiertan\n");
    for (i = 0; i < MAX_THREADS; i++) CloseHandle(Many[i]);
    ok(!Slim.Ptr, "el cerrojo libre no es 0: %p\n", Slim.Ptr);

    for (i = 0; i < 3; i++) for (j = 1; j <= 8; j *= 2)
    {
        Writers = Shares[i];
        memset(&Guarded, 0, sizeof(Guarded));
        Speed = Run(SlimThread, j, &Least);
        for (Writes = 0, k = 0; k < j; k++) Writes += Workers[k].Longest;
        ok(Guarded.a == Writes, "los escritores no se excluyen: %llu de %llu\n", Guarded.a, Writes);
        ok(Least, "un hilo no ha entrado nunca\n");
        printf("  SRW, %lu hilos, %2lu%% de escrituras: %9.0f entradas/s; el que menos, %llu\n", j, Writers * 100 / 16, Speed, Least);
    }

    InitializeCriticalSection(&Section);
    for (i = 0; i < 2; i++) for (j = 2; j <= 8; j *= 2)
    {
        UseSection = i;
        Count = First = 0;
        Put = Got = 0;
        Speed = Run(QueueThread, j, &Least);
        for (; Count; Count--) { Got += Queue[First]; First = (First + 1) % 8; }
        ok(Put == Got, "la cola pierde numeros: entra %lld, sale %lld\n", Put, Got);
        printf("  cola con variable de condicion y %s, %lu hilos: %9.0f pasos/s\n", i ? "seccion" : "SRW", j, Speed);
    }
    DeleteCriticalSection(&Section);

    /* Times: nobody wakes them, and then somebody wakes them while they expire */
    AcquireSRWLockExclusive(&Slim);
    Time = GetTickCount();
    ok(!SleepConditionVariableSRW(&Filled, &Slim, 100, 0) && GetLastError() == ERROR_TIMEOUT, "la espera no vence: %lu\n", GetLastError());
    Time = GetTickCount() - Time;
    ok(Time >= 80 && Time < 400, "la espera de 100 ms dura %lu\n", Time);
    ReleaseSRWLockExclusive(&Slim);
    for (k = 0; k < 20; k++)
    {
        Woken = 0;
        for (i = 0; i < MAX_THREADS; i++) Many[i] = CreateThread(NULL, 0, SleepThread, (void *)(ULONG_PTR)20, 0, NULL);
        Sleep(20);
        for (i = 0; i < 3; i++) WakeConditionVariable(&Filled);
        if (k % 2) WakeAllConditionVariable(&Filled);
        ok(WaitForMultipleObjects(MAX_THREADS, Many, TRUE, 10000) == WAIT_OBJECT_0, "un hilo no vuelve de la espera\n");
        ok(Woken >= 0 && Woken <= (k % 2 ? 8 : 3), "%ld hilos despertados\n", Woken);
        for (i = 0; i < MAX_THREADS; i++) CloseHandle(Many[i]);
    }
    ok(!Slim.Ptr && !Filled.Ptr, "quedan restos: %p %p\n", Slim.Ptr, Filled.Ptr);
}

/* THE HEAP *******************************************************************/

#define LIVE 128

static HANDLE Heap;
static DWORD MaximumSize;

static DWORD Random(DWORD *Seed) { *Seed = *Seed * 1664525 + 1013904223; return *Seed >> 8; }

/* Blocks go from one thread to another here */
static void *volatile Exchange[64];

static DWORD WINAPI HeapThread(void *Parameter)
{
    WORKER *Worker = Parameter;
    DWORD Seed = Worker->Seed, i, Size, Flags;
    struct { DWORD *Block, Size; } Live[LIVE] = { { 0 } };
    DWORD *Block;

    while (!Stop)
    {
        i = Random(&Seed) % LIVE;
        if (Live[i].Block)
        {
            Block = Live[i].Block;
            if (Block[0] != Live[i].Size || Block[1] != (DWORD)(ULONG_PTR)Block ||
                ((BYTE *)Block)[Live[i].Size - 1] != (BYTE)Live[i].Size)
            {
                Worker->Bad++;
            }
            if (Random(&Seed) % 8 == 0)
            {
                Block = InterlockedExchangePointer(&Exchange[Random(&Seed) % 64], Block);
                if (Block && (HeapSize(Heap, 0, Block) != Block[0])) Worker->Bad++;
            }
            if (Block && !HeapFree(Heap, 0, Block)) Worker->Bad++;
        }
        Size = 12 + Random(&Seed) % MaximumSize;
        Flags = (Random(&Seed) & 3) ? 0 : HEAP_ZERO_MEMORY;
        Block = HeapAlloc(Heap, Flags, Size);
        if (!Block) { Worker->Bad++; Live[i].Block = NULL; continue; }
        if (Flags && (Block[2] || ((BYTE *)Block)[Size - 1])) Worker->Bad++;
        if ((ULONG_PTR)Block % (2 * sizeof(void *))) Worker->Bad++;
        Block[0] = Size;
        Block[1] = (DWORD)(ULONG_PTR)Block;
        ((BYTE *)Block)[Size - 1] = (BYTE)Size;
        Live[i].Block = Block;
        Live[i].Size = Size;
        Worker->Rounds++;
    }
    for (i = 0; i < LIVE; i++) if (Live[i].Block && !HeapFree(Heap, 0, Live[i].Block)) Worker->Bad++;
    return 0;
}

static void TestHeap(void)
{
    static const DWORD Sizes[] = { 256, 4000 };
    PROCESS_HEAP_ENTRY Entry = { 0 };
    ULONG Compatibility = 9, i, j, Busy = 0;
    ULONGLONG Least;
    BYTE *Block, *Other;
    double Speed;

    Heap = HeapCreate(0, 0, 0);
    ok(HeapQueryInformation(Heap, HeapCompatibilityInformation, &Compatibility, sizeof(Compatibility), NULL), "HeapQueryInformation: %lu\n", GetLastError());

    for (i = 0; i < 64; i++) HeapFree(Heap, 0, HeapAlloc(Heap, 0, 40));
    Block = HeapAlloc(Heap, 0, 40);
    memset(Block, 0x55, 40);
    Block = HeapReAlloc(Heap, HEAP_ZERO_MEMORY, Block, 3000);
    for (i = j = 0; i < 40; i++) j += Block[i] != 0x55;
    for (; i < 3000; i++) j += Block[i] != 0;
    ok(!j, "HeapReAlloc: %lu bytes mal\n", j);
    ok(HeapSize(Heap, 0, Block) == 3000, "HeapSize: %lu\n", (DWORD)HeapSize(Heap, 0, Block));
    Block = HeapReAlloc(Heap, 0, Block, 24);
    ok(Block && HeapSize(Heap, 0, Block) == 24 && Block[23] == 0x55, "HeapReAlloc a menos\n");
    Other = HeapAlloc(Heap, 0, 24);
    ok(HeapValidate(Heap, 0, NULL) && HeapValidate(Heap, 0, Block), "HeapValidate\n");
    HeapFree(Heap, 0, Block);
    HeapFree(Heap, 0, Other);

    for (i = 0; i < 2; i++) for (j = 1; j <= 8; j *= 2)
    {
        MaximumSize = Sizes[i];
        Speed = Run(HeapThread, j, &Least);
        ok(Least, "un hilo no ha hecho nada\n");
        ok(HeapValidate(Heap, 0, NULL), "el monton queda mal\n");
        printf("  monton, %lu hilos, hasta %4lu bytes: %9.0f bloques/s\n", j, MaximumSize, Speed);
    }
    for (i = 0; i < 64; i++) if (Exchange[i]) ok(HeapFree(Heap, 0, Exchange[i]), "HeapFree de otro hilo\n");

    Block = HeapAlloc(Heap, 0, 77);
    for (i = 0; HeapWalk(Heap, &Entry); i++)
        if ((Entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) && Entry.lpData == Block && Entry.cbData == 77) Busy++;
    ok(GetLastError() == ERROR_NO_MORE_ITEMS, "HeapWalk: %lu\n", GetLastError());
    ok(Busy == 1, "HeapWalk da el bloque %lu veces en %lu entradas\n", Busy, i);
    ok(HeapDestroy(Heap), "HeapDestroy: %lu\n", GetLastError());
    printf("  HeapCompatibilityInformation: %lu\n", Compatibility);
}

int main(int argc, char **argv)
{
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1) Milliseconds = atoi(argv[1]) * 1000;
    TestSection();
    TestSlim();
    TestHeap();
    printf("cerrojos y monton: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
