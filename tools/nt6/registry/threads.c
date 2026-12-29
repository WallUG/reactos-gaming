/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Several threads that write to the registry at the same time
 *
 * Each thread has a key of its own, and the hive is what they share: it grows,
 * and its free cells are given to all of them. Another thread flushes it.
 *
 *   threads.exe [seconds] [threads]     creates, writes, reads and deletes
 *   threads.exe check                   after a restart: the keys that were left
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define ROOT "Software\\nt6threads"
static volatile LONG failures, operations;
static volatile BOOL stop;

static void fail(const char *what, int thread, int key, LONG error)
{
    if (InterlockedIncrement(&failures) <= 12)
        printf("FALLO hilo %d clave %d: %s (%ld)\n", thread, key, what, error);
}

/* The contents only depend on the thread, the key and the size */
static void fill(BYTE *data, DWORD size, int thread, int key)
{
    DWORD i;
    for (i = 0; i < size; i++) data[i] = (BYTE)(thread * 31 + key * 7 + i * 13 + (i >> 8));
}

static int check(HKEY parent, int thread, int key)
{
    static __thread BYTE want[20000], got[20000];
    char name[32];
    DWORD size = sizeof(got), type = 0, stored = 0, n = sizeof(stored);
    LONG error;
    HKEY h;

    sprintf(name, "k%d", key);
    if ((error = RegOpenKeyExA(parent, name, 0, KEY_READ, &h))) return fail("abrir", thread, key, error), 0;
    error = RegQueryValueExA(h, "size", NULL, NULL, (BYTE *)&stored, &n);
    if (error) fail("leer size", thread, key, error);
    if (!error && (error = RegQueryValueExA(h, "data", NULL, &type, got, &size))) fail("leer data", thread, key, error);
    if (!error)
    {
        fill(want, stored, thread, key);
        if (type != REG_BINARY || size != stored || memcmp(want, got, size)) fail("contenido", thread, key, error = 1);
    }
    RegCloseKey(h);
    return !error;
}

static DWORD WINAPI writer(void *arg)
{
    static __thread BYTE data[20000];
    int thread = (int)(INT_PTR)arg, key, round;
    unsigned seed = thread * 7919 + 1;
    char path[64], name[32];
    LONG error;
    HKEY parent, h;

    sprintf(path, ROOT "\\t%d", thread);
    if ((error = RegCreateKeyExA(HKEY_CURRENT_USER, path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &parent, NULL)))
        return fail("crear la raiz", thread, 0, error), 1;

    for (round = 0; !stop; round++)
    {
        for (key = 0; key < 40; key++)
        {
            DWORD size;
            seed = seed * 1103515245 + 12345;
            size = (seed >> 16) % ((seed & 0x700) ? 600 : sizeof(data));
            sprintf(name, "k%d", key);
            if ((error = RegCreateKeyExA(parent, name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &h, NULL))) { fail("crear", thread, key, error); continue; }
            fill(data, size, thread, key);
            if ((error = RegSetValueExA(h, "data", 0, REG_BINARY, data, size))) fail("escribir data", thread, key, error);
            if ((error = RegSetValueExA(h, "size", 0, REG_DWORD, (BYTE *)&size, sizeof(size)))) fail("escribir size", thread, key, error);
            RegCloseKey(h);
            InterlockedIncrement(&operations);
        }
        for (key = 0; key < 40; key++) check(parent, thread, key);
        if (stop) break;
        for (key = round & 1; key < 40; key += 2)
        {
            sprintf(name, "k%d", key);
            if ((error = RegDeleteKeyA(parent, name))) fail("borrar", thread, key, error);
        }
    }
    RegCloseKey(parent);
    return 0;
}

static DWORD WINAPI flusher(void *arg)
{
    LONG error, *flushes = arg;
    HKEY h;

    if (RegOpenKeyExA(HKEY_CURRENT_USER, ROOT, 0, KEY_READ, &h)) return 1;
    while (!stop)
    {
        if ((error = RegFlushKey(h))) fail("volcar", -1, 0, error);
        ++*flushes;
        Sleep(50);
    }
    RegCloseKey(h);
    return 0;
}

int main(int argc, char **argv)
{
    HANDLE threads[33];
    int seconds = argc > 1 ? atoi(argv[1]) : 20, count = argc > 2 ? atoi(argv[2]) : 8, i, key;
    LONG flushes = 0, left = 0;
    char path[64];
    DWORD keys;
    HKEY h;

    if (argc > 1 && !strcmp(argv[1], "check"))
    {
        for (i = 0; ; i++)
        {
            sprintf(path, ROOT "\\t%d", i);
            if (RegOpenKeyExA(HKEY_CURRENT_USER, path, 0, KEY_READ, &h)) break;
            RegQueryInfoKeyA(h, NULL, NULL, NULL, &keys, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
            if (keys != 40) fail("numero de claves", i, keys, 0);
            for (key = 0; key < 40; key++) left += check(h, i, key);
            RegCloseKey(h);
        }
        printf("registro: %d hilos, %ld claves correctas, %ld fallos\n", i, left, failures);
        return failures || !i;
    }

    if (count > 32) count = 32;
    RegCreateKeyExA(HKEY_CURRENT_USER, ROOT, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &h, NULL);
    RegCloseKey(h);
    for (i = 0; i < count; i++) threads[i] = CreateThread(NULL, 0, writer, (void *)(INT_PTR)i, 0, NULL);
    threads[count] = CreateThread(NULL, 0, flusher, &flushes, 0, NULL);
    Sleep(seconds * 1000);
    stop = TRUE;
    for (i = 0; i <= count; i++)
        if (WaitForSingleObject(threads[i], 120000)) fail("no termina", i, 0, GetLastError());
    printf("registro: %d hilos, %ld claves en %d s, %ld volcados, %ld fallos\n", count, operations, seconds, flushes, failures);
    return failures != 0;
}
