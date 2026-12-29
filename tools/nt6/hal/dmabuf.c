/*
 * PROJECT:     ReactOS Gaming tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Lecturas y escrituras de disco con bufers por encima de 4 GB
 *
 * Con mas de 4 GB de memoria y un controlador que solo direcciona 32 bits, el HAL
 * pasa los datos por bufers intermedios. Una transferencia de una pagina no puede
 * confundirlos; una de muchas, si. Se compara lo mismo leido de las dos formas.
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -municode -o dmabuf64.exe dmabuf.c
 * dmabuf64.exe [fichero que leer]    (QEMU: -machine pc -m 5632)
 */

#include <windows.h>
#include <stdio.h>

#define BLOCK (256 * 1024)
#define TOTAL (8 * 1024 * 1024)

static int tests, failures;

static void check(int good, const char *what, DWORD size, DWORD bad)
{
    tests++;
    if (good) return;
    failures++;
    printf("FALLO %s de %lu bytes: %lu paginas distintas (error %lu)\n", what, size, bad, GetLastError());
}

/* Transfiere TOTAL bytes en trozos de size */
static BOOL transfer(HANDLE file, BYTE *buffer, DWORD size, BOOL write, DWORD *length)
{
    DWORD offset, done;

    SetFilePointer(file, 0, NULL, FILE_BEGIN);
    for (offset = 0; offset < TOTAL; offset += done)
    {
        if (!(write ? WriteFile(file, buffer + offset, size, &done, NULL)
                    : ReadFile(file, buffer + offset, size, &done, NULL)))
            return FALSE;
        if (done < size) { offset += done; break; }
    }
    *length = offset;
    return TRUE;
}

static DWORD different(const BYTE *a, const BYTE *b, DWORD length)
{
    DWORD offset, count = 0;

    for (offset = 0; offset < length; offset += 4096)
        count += memcmp(a + offset, b + offset, min(4096, length - offset)) != 0;
    return count;
}

int wmain(int argc, WCHAR **argv)
{
    static const DWORD sizes[] = { 8192, 65536, BLOCK };
    const WCHAR *name = argc > 1 ? argv[1] : L"X:\\reactos\\system32\\shell32.dll";
    BYTE *good = VirtualAlloc(NULL, TOTAL + 65536, MEM_COMMIT, PAGE_READWRITE);
    BYTE *data = VirtualAlloc(NULL, TOTAL + 65536, MEM_COMMIT, PAGE_READWRITE);
    MEMORYSTATUSEX memory = { sizeof(memory) };
    DWORD i, shift, length, other;
    HANDLE file;

    GlobalMemoryStatusEx(&memory);
    printf("%lu MB de memoria\n", (DWORD)(memory.ullTotalPhys >> 20));

    file = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, NULL);
    check(file != INVALID_HANDLE_VALUE && transfer(file, good, 4096, FALSE, &length), "abrir y leer", 4096, 0);
    printf("%ls: %lu KB\n", name, length >> 10);
    for (i = 0; i < ARRAYSIZE(sizes); i++)
        for (shift = 0; shift <= 2048; shift += 2048)
        {
            FillMemory(data, TOTAL, 0xCC);
            check(transfer(file, data + shift, sizes[i], FALSE, &other) && other == length &&
                  !different(good, data + shift, length), shift ? "leer a media pagina" : "leer", sizes[i],
                  different(good, data + shift, length));
        }
    CloseHandle(file);

    /* Escribir en trozos grandes y leer de una en una paginas, y al contrario */
    for (i = 0; i < TOTAL / 4; i++) ((DWORD *)good)[i] = i * 2654435761u;
    file = CreateFileW(L"C:\\dmabuf.tmp", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                       FILE_FLAG_NO_BUFFERING | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    for (i = 0; i < ARRAYSIZE(sizes); i++)
    {
        ZeroMemory(data, TOTAL);
        check(transfer(file, good, sizes[i], TRUE, &length) && transfer(file, data, 4096, FALSE, &other) &&
              !different(good, data, TOTAL), "escribir", sizes[i], different(good, data, TOTAL));
        ZeroMemory(data, TOTAL);
        check(transfer(file, data, sizes[i], FALSE, &other) && !different(good, data, TOTAL),
              "leer lo escrito", sizes[i], different(good, data, TOTAL));
    }
    CloseHandle(file);
    printf("%d pruebas, %d fallos\n", tests, failures);
    return failures != 0;
}
