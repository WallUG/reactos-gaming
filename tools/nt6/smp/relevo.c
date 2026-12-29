/*
 * Relevo de hilos entre procesadores: muchos hilos que se despiertan unos a
 * otros justo antes de esperar, de modo que a menudo se prepara un hilo que
 * todavia no ha salido de su procesador. Si dos procesadores esperan cada uno
 * por el hilo que el otro esta dejando, la maquina se queda parada y esta
 * prueba no llega a escribir su resultado.
 *
 * Uso: relevo [segundos]
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define MAX_THREADS 64

static HANDLE Turn[MAX_THREADS];
static volatile LONG Stop;
static LONG Count, Passes[MAX_THREADS], Late;
static DWORD Cpus;
static int Mode, Tests, Failures;

static void Check(BOOL Ok, const char *What, double Value)
{
    Tests++;
    if (!Ok) Failures++;
    printf("%s %-58s %.0f\n", Ok ? "ok   " : "FALLO", What, Value);
}

static DWORD WINAPI Runner(void *Context)
{
    LONG Me = (LONG)(LONG_PTR)Context, Next = (Me + 1) % Count, Pass = 0;
    ULONG Seed = Me * 7919 + 1;

    while (!Stop)
    {
        Seed = Seed * 1103515245 + 12345;

        /* Cambiar de procesador obliga a mover el hilo */
        if (Mode == 1 && !(Pass & 15))
            SetThreadAffinityMask(GetCurrentThread(), (DWORD_PTR)1 << ((Seed >> 16) % Cpus));

        if (Mode == 2)
        {
            /* Despertar y esperar en una sola llamada */
            if (SignalObjectAndWait(Turn[Next], Turn[Me], 1000, FALSE) != WAIT_OBJECT_0 && !Stop)
                InterlockedIncrement(&Late);
        }
        else
        {
            ReleaseSemaphore(Turn[Next], 1, NULL);
            if (WaitForSingleObject(Turn[Me], 1000) != WAIT_OBJECT_0 && !Stop)
                InterlockedIncrement(&Late);
        }
        Passes[Me] = ++Pass;
    }

    ReleaseSemaphore(Turn[Next], 1, NULL);
    return 0;
}

static void Run(int NewMode, LONG Threads, DWORD Milliseconds, const char *Name)
{
    HANDLE Thread[MAX_THREADS];
    double Total = 0;
    char Text[128];
    LONG i, Least = MAXLONG;

    Mode = NewMode; Count = Threads; Stop = 0; Late = 0;
    memset(Passes, 0, sizeof(Passes));
    for (i = 0; i < Threads; i++) Turn[i] = CreateSemaphoreA(NULL, 0, MAXLONG, NULL);
    for (i = 0; i < Threads; i++) Thread[i] = CreateThread(NULL, 0, Runner, (void *)(LONG_PTR)i, 0, NULL);
    Sleep(Milliseconds);
    Stop = 1;
    for (i = 0; i < Threads; i++)
    {
        if (WaitForSingleObject(Thread[i], 5000) != WAIT_OBJECT_0) Least = -1;
        CloseHandle(Thread[i]);
        Total += Passes[i];
        if (Passes[i] < Least) Least = Passes[i];
    }
    for (i = 0; i < Threads; i++) CloseHandle(Turn[i]);

    sprintf(Text, "%s, %ld hilos: terminan, relevos/s", Name, Threads);
    Check(Least >= 0, Text, Total * 1000 / Milliseconds);
    sprintf(Text, "%s, %ld hilos: avisos perdidos", Name, Threads);
    Check(Late == 0, Text, Late);
}

int main(int argc, char **argv)
{
    DWORD Time = (argc > 1 ? atoi(argv[1]) : 3) * 1000;
    SYSTEM_INFO Info;
    LONG Threads;

    setvbuf(stdout, NULL, _IONBF, 0);
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    GetSystemInfo(&Info);
    Cpus = Info.dwNumberOfProcessors;
    printf("  %lu procesadores\n", Cpus);

    for (Threads = 2; Threads <= 32; Threads *= 2)
    {
        Run(0, Threads, Time, "avisar y esperar");
        Run(1, Threads, Time, "lo mismo cambiando de procesador");
        Run(2, Threads, Time, "SignalObjectAndWait");
    }

    printf("relevo: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
