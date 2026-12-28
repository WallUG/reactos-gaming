/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Many threads that create, grow and delete files on a FAT volume
 *              while it is being flushed. fat.py looks at the disk afterwards.
 *
 * fat64.exe <directory> [seconds] [threads] [create]
 *
 * With "create" nothing is deleted and the volume is not flushed: the lazy
 * writer saves the FAT while the files grow, as when a system is installed.
 * Use a slow disk for it (throttling.iops-write in QEMU).
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define FILES 40

static char Root[MAX_PATH];
static volatile LONG Stop, Failures, Written, Deleted;
static DWORD Volume;
static BOOL CreateOnly;

static void fail(const char *what, const char *name)
{
    if (InterlockedIncrement(&Failures) < 20) printf("FALLO %s %s: %lu\n", what, name, GetLastError());
}

/* What the file has to have: its name's number at every 512 bytes */
static BOOL check(const char *name, DWORD id)
{
    HANDLE file = CreateFileA(name, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, NULL);
    DWORD *buffer = VirtualAlloc(NULL, 65536, MEM_COMMIT, PAGE_READWRITE), got, i, block = 0;
    BOOL good = file != INVALID_HANDLE_VALUE;

    while (good && ReadFile(file, buffer, 65536, &got, NULL) && got)
        for (i = 0; i < got / 512; i++, block++)
            if (buffer[i * 128] != id || buffer[i * 128 + 1] != block) { good = FALSE; break; }
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    VirtualFree(buffer, 0, MEM_RELEASE);
    return good;
}

static DWORD WINAPI worker(void *parameter)
{
    DWORD number = (DWORD)(ULONG_PTR)parameter, seed = number * 7919 + 1, round = 0, i, got, *buffer;
    char name[MAX_PATH];

    buffer = VirtualAlloc(NULL, 65536, MEM_COMMIT, PAGE_READWRITE);
    while (!Stop)
    {
        DWORD slot = CreateOnly ? round : round % FILES, id = number * 100000 + slot, blocks, block;
        HANDLE file;

        round++;
        wsprintfA(name, "%s\\t%lu\\f%lu.bin", Root, number, slot);
        if (GetFileAttributesA(name) != INVALID_FILE_ATTRIBUTES)
        {
            if (!check(name, id)) fail("contenido", name);
            if (!DeleteFileA(name)) fail("borrar", name);
            InterlockedIncrement(&Deleted);
            seed = seed * 1103515245 + 12345;
            if ((seed >> 16) & 1) continue;
        }
        file = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        if (file == INVALID_HANDLE_VALUE) { fail("crear", name); continue; }
        seed = seed * 1103515245 + 12345;
        blocks = ((seed >> 16) % (CreateOnly ? 200 : 900)) + 1;
        for (block = 0; block < blocks; )
        {
            /* In pieces, to make the cluster chain grow many times */
            DWORD count = min(blocks - block, 37);
            for (i = 0; i < count; i++) { buffer[i * 128] = id; buffer[i * 128 + 1] = block + i; }
            if (!WriteFile(file, buffer, count * 512, &got, NULL) || got != count * 512) { fail("escribir", name); break; }
            block += count;
        }
        CloseHandle(file);
        InterlockedIncrement(&Written);
    }
    VirtualFree(buffer, 0, MEM_RELEASE);
    return 0;
}

static DWORD WINAPI flusher(void *parameter)
{
    char name[] = "\\\\.\\C:";
    HANDLE volume;
    DWORD number = 0;

    name[4] = Root[0];
    volume = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (volume == INVALID_HANDLE_VALUE) { printf("sin volumen (%lu)\n", GetLastError()); return 1; }
    while (!Stop && !CreateOnly)
    {
        if (!FlushFileBuffers(volume)) fail("volcar", name);
        number++;
        Sleep(20);
    }
    Volume = number;
    CloseHandle(volume);
    return 0;
}

int main(int argc, char **argv)
{
    HANDLE threads[33];
    DWORD count, seconds, i, slot, good = 0;
    char name[MAX_PATH];

    if (argc < 2) return printf("fat <directorio> [segundos] [hilos]\n"), 1;
    lstrcpyA(Root, argv[1]);
    seconds = argc > 2 ? atoi(argv[2]) : 20;
    count = argc > 3 ? min(atoi(argv[3]), 32) : 8;
    CreateOnly = argc > 4;

    CreateDirectoryA(Root, NULL);
    for (i = 0; i < count; i++)
    {
        wsprintfA(name, "%s\\t%lu", Root, i);
        CreateDirectoryA(name, NULL);
        threads[i] = CreateThread(NULL, 0, worker, (void *)(ULONG_PTR)i, 0, NULL);
    }
    threads[count] = CreateThread(NULL, 0, flusher, NULL, 0, NULL);
    Sleep(seconds * 1000);
    Stop = 1;
    WaitForMultipleObjects(count + 1, threads, TRUE, INFINITE);

    for (i = 0; i < count; i++) for (slot = 0; slot < (CreateOnly ? 100000 : FILES); slot++)
    {
        wsprintfA(name, "%s\\t%lu\\f%lu.bin", Root, i, slot);
        if (GetFileAttributesA(name) == INVALID_FILE_ATTRIBUTES)
        {
            if (CreateOnly) break;
            continue;
        }
        if (check(name, i * 100000 + slot)) good++; else fail("contenido final", name);
    }
    printf("fat: %ld escritos, %ld borrados, %lu volcados, %lu correctos al final, %ld fallos\n",
           Written, Deleted, Volume, good, Failures);
    return Failures != 0;
}
