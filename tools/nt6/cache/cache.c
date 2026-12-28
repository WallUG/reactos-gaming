/*
 * PROJECT:     ReactOS NT 6.0 tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     How the memory manager caches each kind of memory. Shared
 *              memory has to be as fast as private memory, and write combined
 *              memory has to take writes much faster than uncached memory.
 */

#include <windows.h>
#include <stdio.h>
#include <string.h>

#define SIZE (1024 * 1024)

static unsigned Tests, Failures;
static volatile ULONG_PTR Sink;

static void check(int ok, const char *what)
{
    Tests++;
    if (!ok) Failures++;
    printf("%s %s\n", ok ? "ok   " : "FALLO", what);
    fflush(stdout);
}

static double now(void)
{
    LARGE_INTEGER count, frequency;

    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&frequency);
    return (double)count.QuadPart / (double)frequency.QuadPart;
}

/* MB per second. The best of a few rounds: other threads only make it worse */
static double speed(void *memory, BOOL write)
{
    volatile ULONG_PTR *p = memory;
    double best = 0, start, took;
    unsigned round, pass, i, passes = 1;
    ULONG_PTR sum = 0;

    for (round = 0; round < 8; round++)
    {
        for (;;)
        {
            start = now();
            for (pass = 0; pass < passes; pass++)
            {
                if (write)
                    for (i = 0; i < SIZE / sizeof(*p); i++) p[i] = i;
                else
                    for (i = 0; i < SIZE / sizeof(*p); i++) sum += p[i];
            }
            took = now() - start;
            if (took >= 0.005 || passes >= 4096) break;
            passes *= 2;
        }
        if (passes / took > best) best = passes / took;
    }
    Sink = sum;
    return best;
}

static void measure(const char *what, void *memory, double *read, double *write)
{
    DWORD error = GetLastError();

    *read = *write = 0;
    if (!memory)
    {
        printf("       %-28s no hay (error %lu)\n", what, error);
        return;
    }
    memset(memory, 1, SIZE);
    *write = speed(memory, TRUE);
    *read = speed(memory, FALSE);
    printf("       %-28s lee %8.0f MB/s, escribe %8.0f MB/s\n", what, *read, *write);
    fflush(stdout);
}

int main(void)
{
    double read, write, r, w, uncached;
    HANDLE section;
    char *memory;
    DWORD old;
    unsigned i, dirty = 0, round;

    memory = VirtualAlloc(NULL, SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    measure("privada", memory, &read, &write);

    section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, SIZE, NULL);
    memory = MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, SIZE);
    measure("compartida", memory, &r, &w);
    check(r > read / 2 && w > write / 2, "la memoria compartida va como la privada");

    VirtualProtect(memory, SIZE, PAGE_READONLY, &old);
    VirtualProtect(memory, SIZE, PAGE_READWRITE, &old);
    measure("compartida, tras protegerla", memory, &r, &w);
    check(r > read / 2 && w > write / 2, "y tambien despues de VirtualProtect");
    UnmapViewOfFile(memory);

    memory = MapViewOfFile(section, FILE_MAP_COPY, 0, 0, SIZE);
    measure("copia al escribir", memory, &r, &w);
    check(r > read / 2 && w > write / 2, "la copia de una pagina compartida tambien");
    UnmapViewOfFile(memory);
    CloseHandle(section);

    memory = VirtualAlloc(NULL, SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE | PAGE_NOCACHE);
    measure("PAGE_NOCACHE", memory, &r, &uncached);
    memory = VirtualAlloc(NULL, SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE | PAGE_WRITECOMBINE);
    measure("PAGE_WRITECOMBINE", memory, &r, &w);
    /* A virtual machine may ignore both, and then there is nothing to see */
    if (memory && r < read / 4)
        check(w > uncached * 2, "la combinada escribe mas deprisa que la que no usa cache");

    /* Memory that comes back from the system always comes zeroed */
    for (round = 0; round < 64; round++)
    {
        memory = VirtualAlloc(NULL, SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        for (i = 0; i < SIZE; i += 64) dirty += memory[i] != 0;
        memset(memory, 0xA5, SIZE);
        VirtualFree(memory, 0, MEM_RELEASE);
    }
    check(!dirty, "la memoria nueva llega a cero");

    printf("cache: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
