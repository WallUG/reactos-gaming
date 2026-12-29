/*
 * PROJECT:     ReactOS Gaming (NT6) tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     InterlockedPopEntrySList against threads that free what they pop
 *
 * A pop reads the first entry before it knows whether it is still the first one.
 * If another processor pops it and frees its memory in between, the read faults,
 * and the kernel has to restart the operation instead of raising the exception.
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o slist64.exe slist.c (and i686 for x86)
 */

#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <stdio.h>

#define THREADS 4
#define ENTRIES 64

static SLIST_HEADER *Head;
static volatile LONG Stop, Popped, Faults, Lost;
static unsigned int Tests, Failures;

static void check(int ok, const char *what, LONG value)
{
    Tests++;
    if (!ok)
        Failures++;
    printf("%s %s (%ld)\n", ok ? "ok   " : "FALLO", what, value);
}

static LONG CALLBACK on_exception(EXCEPTION_POINTERS *info)
{
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
    {
        InterlockedIncrement(&Faults);
        ExitThread(1);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* Every entry is alone in its page, and the page goes away while it is not in the list */
static DWORD WINAPI worker(void *arg)
{
    DWORD old;

    (void)arg;
    while (!Stop)
    {
        SLIST_ENTRY *entry = InterlockedPopEntrySList(Head);

        if (!entry)
            continue;
        InterlockedIncrement(&Popped);
        if (!VirtualProtect(entry, 4096, PAGE_NOACCESS, &old) || !VirtualProtect(entry, 4096, PAGE_READWRITE, &old))
            InterlockedIncrement(&Lost);
        InterlockedPushEntrySList(Head, entry);
    }
    return 0;
}

int main(void)
{
    HANDLE threads[THREADS];
    SLIST_ENTRY *entry;
    SYSTEM_INFO si;
    unsigned int i;
    ULONGLONG before, after;
    BYTE *pages;
    LONG n;

    setvbuf(stdout, NULL, _IONBF, 0);
    GetSystemInfo(&si);
    printf("%lu procesadores\n", si.dwNumberOfProcessors);
    Head = _aligned_malloc(sizeof(*Head), 16);
    InitializeSListHead(Head);
    pages = VirtualAlloc(NULL, ENTRIES * 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    check(InterlockedPopEntrySList(Head) == NULL, "la lista empieza vacia", 0);
    for (i = 0; i < ENTRIES; i++)
        InterlockedPushEntrySList(Head, (SLIST_ENTRY *)(pages + i * 4096));
    check(QueryDepthSList(Head) == ENTRIES, "profundidad", QueryDepthSList(Head));

    /* The sequence survives a flush: without it a pop that read the header
       before could take the rebuilt list for the old one */
    before = Head->Alignment;
    entry = InterlockedFlushSList(Head);
    after = Head->Alignment;
    check(entry == (SLIST_ENTRY *)(pages + (ENTRIES - 1) * 4096), "InterlockedFlushSList da la primera", 0);
#ifdef _WIN64
    check((after >> 16) >= (before >> 16) && (after & 0xffff) == 0, "conserva la secuencia", (LONG)(after >> 16));
#else
    check((after >> 48) >= (before >> 48) && ((after >> 32) & 0xffff) == 0, "conserva la secuencia", (LONG)(after >> 48));
#endif
    for (n = 0; entry; n++)
        entry = entry->Next;
    check(n == ENTRIES, "y trae todas", n);

    /* Few entries, so that the threads meet at the first one */
    InterlockedPushEntrySList(Head, (SLIST_ENTRY *)pages);
    InterlockedPushEntrySList(Head, (SLIST_ENTRY *)(pages + 4096));
    AddVectoredExceptionHandler(1, on_exception);
    for (i = 0; i < THREADS; i++)
        threads[i] = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    Sleep(10000);
    Stop = 1;
    check(WaitForMultipleObjects(THREADS, threads, TRUE, 20000) == WAIT_OBJECT_0, "los hilos terminan", 0);
    check(Faults == 0, "fallos que llegaron al programa", Faults);
    check(Lost == 0, "protecciones fallidas", Lost);
    check(Popped > 10000, "entradas sacadas", Popped);
    for (n = 0; InterlockedPopEntrySList(Head); n++);
    check(n == 2, "no se pierde ninguna", n);
    printf("slist: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
