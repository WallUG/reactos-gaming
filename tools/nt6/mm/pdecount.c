/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     VirtualProtect on a view that nobody touched must not leave an
 *              empty page table behind
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * The memory manager counts the used entries of each page table and frees the
 * table with the last one. A table without entries is never freed, and in a
 * checked i386 kernel the next section mapped in its 4 MB stops the system in
 * MiIsPageTablePresent (ntoskrnl/mm/i386/page.c). User mode only sees the
 * numbers, so look for "Assertion failed" in the kernel log too.
 *
 * The 64-bit version also protects committed memory without any table yet.
 *
 * i686-w64-mingw32-gcc   -O2 -Wall -o pdecount32.exe pdecount.c
 * x86_64-w64-mingw32-gcc -O2 -Wall -o pdecount64.exe pdecount.c
 */
#include <windows.h>
#include <stdio.h>

#define LARGE (4 * 1024 * 1024)

static int tests, failures;

static void check(int ok, int line, const char *what)
{
    tests++;
    if (!ok)
    {
        failures++;
        printf("FALLO %d: %s (error %lu)\n", line, what, GetLastError());
    }
}
#define CHECK(e, w) check(!!(e), __LINE__, w)

/* A range that starts on a page table of its own, with nothing in it */
static char *free_range(void)
{
    char *p = VirtualAlloc(NULL, 3 * LARGE, MEM_RESERVE, PAGE_NOACCESS), *base;

    if (!p) return NULL;
    base = (char *)(((ULONG_PTR)p + LARGE - 1) & ~(ULONG_PTR)(LARGE - 1));
    VirtualFree(p, 0, MEM_RELEASE);
    return base;
}

/* The file is deleted when it is closed, so it stays open until the end */
static HANDLE file_section(void)
{
    char dir[MAX_PATH], name[MAX_PATH], data[4096];
    HANDLE file, section;
    DWORD done;
    int i;

    GetTempPathA(sizeof(dir), dir);
    GetTempFileNameA(dir, "pde", 0, name);
    file = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                       FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    for (i = 0; i < 16; i++)
    {
        memset(data, 'a' + i, sizeof(data));
        WriteFile(file, data, sizeof(data), &done, NULL);
    }
    FlushFileBuffers(file);
    section = CreateFileMappingA(file, NULL, PAGE_READWRITE, 0, 0, NULL);
    return section;
}

/* protect: the protection asked for; keep: leave the first view mapped */
static void one_case(HANDLE file, DWORD protect, BOOL touch, BOOL keep, const char *what)
{
    HANDLE section = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0x10000, NULL);
    char *base = free_range(), *view, *data;
    MEMORY_BASIC_INFORMATION info;
    DWORD old = 0;
    int i;

    printf("%s\n", what);
    view = MapViewOfFileEx(section, FILE_MAP_WRITE, 0, 0, 0, base);
    CHECK(view == base, "vista con respaldo en el fichero de paginacion");
    if (!view) return;
    if (touch) view[0] = 1;
    CHECK(VirtualProtect(view, 0x10000, protect, &old), "VirtualProtect");
    CHECK(old == PAGE_READWRITE, "proteccion anterior");
    CHECK(VirtualQuery(view, &info, sizeof(info)) && info.Protect == protect, "proteccion nueva");
    CHECK(VirtualProtect(view, 0x10000, PAGE_READWRITE, &old), "VirtualProtect de vuelta");
    CHECK(old == protect, "proteccion anterior de vuelta");
    if (!keep) CHECK(UnmapViewOfFile(view), "UnmapViewOfFile");

    /* The view of a file goes through MmIsPagePresent and friends */
    data = MapViewOfFileEx(file, FILE_MAP_WRITE, 0, 0, 0, base + 0x100000);
    CHECK(data == base + 0x100000, "vista de un fichero");
    if (data)
    {
        for (i = 0; i < 16; i++)
            CHECK(data[i * 4096] == 'a' + i, "contenido del fichero");
        CHECK(UnmapViewOfFile(data), "UnmapViewOfFile del fichero");
    }
    if (keep)
    {
        view[0x8000] = 7;
        CHECK(view[0x8000] == 7, "escribir en la vista");
        CHECK(UnmapViewOfFile(view), "UnmapViewOfFile");
    }
    CloseHandle(section);
}

/* A view with several page tables, where only the one in the middle exists */
static void several_tables(HANDLE file, DWORD protect, const char *what)
{
    HANDLE section = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 3 * LARGE, NULL);
    char *view = MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0), *middle, *data;
    MEMORY_BASIC_INFORMATION info;
    DWORD old = 0;
    int i;

    printf("%s\n", what);
    CHECK(view != NULL, "vista de 12 MB");
    if (!view) return;
    middle = (char *)(((ULONG_PTR)view + 3 * LARGE / 2) & ~(ULONG_PTR)4095);
    for (i = 0; i < 4; i++) middle[i * 4096] = 'k' + i;

    CHECK(VirtualProtect(view + 4096, 3 * LARGE - 8192, protect, &old), "VirtualProtect");
    CHECK(old == PAGE_READWRITE, "proteccion anterior");
    CHECK(VirtualQuery(view + 4096, &info, sizeof(info)) && info.Protect == protect &&
          info.RegionSize >= 3 * LARGE - 8192, "region con la proteccion nueva");
    CHECK(VirtualQuery(view, &info, sizeof(info)) && info.Protect == PAGE_READWRITE, "primera pagina");
    CHECK(VirtualQuery(view + 3 * LARGE - 4096, &info, sizeof(info)) &&
          info.Protect == PAGE_READWRITE, "ultima pagina");
    for (i = 0; i < 4; i++) CHECK(middle[i * 4096] == 'k' + i, "contenido");
    CHECK(VirtualProtect(view, 3 * LARGE, PAGE_READWRITE, &old), "VirtualProtect de vuelta");
    CHECK(VirtualQuery(view, &info, sizeof(info)) && info.Protect == PAGE_READWRITE &&
          info.RegionSize == 3 * LARGE, "toda la vista igual");
    for (i = 0; i < 3 * LARGE; i += LARGE / 4) view[i + 100] = 5;
    for (i = 0; i < 4; i++) CHECK(middle[i * 4096] == 'k' + i, "contenido al final");
    CHECK(UnmapViewOfFile(view), "UnmapViewOfFile");

    for (i = 0; i < 3 * LARGE; i += LARGE / 2)
    {
        data = MapViewOfFileEx(file, FILE_MAP_READ, 0, 0, 0, view + i);
        CHECK(data == view + i && data[4096] == 'b', "un fichero en su lugar");
        if (data) UnmapViewOfFile(data);
    }
    CloseHandle(section);
}

#ifdef _WIN64
/* 512 GB of its own: not even the upper tables exist for this memory */
static void far_away(void)
{
    char *base = (char *)(ULONG_PTR)0x20000000000ULL, *view = VirtualAlloc(base, 0x20000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    MEMORY_BASIC_INFORMATION info;
    DWORD old = 0;

    printf("memoria comprometida sin ninguna tabla\n");
    CHECK(view == base, "VirtualAlloc a 2 TB");
    if (!view) return;
    CHECK(VirtualProtect(view, 0x20000, PAGE_READONLY, &old), "VirtualProtect");
    CHECK(old == PAGE_READWRITE, "proteccion anterior");
    CHECK(VirtualQuery(view, &info, sizeof(info)) && info.Protect == PAGE_READONLY && info.RegionSize == 0x20000, "proteccion nueva");
    CHECK(!view[0] && !view[0x1F000], "paginas a cero");
    CHECK(VirtualProtect(view, 0x20000, PAGE_READWRITE, &old) && old == PAGE_READONLY, "VirtualProtect de vuelta");
    view[0x1F000] = 5;
    CHECK(VirtualFree(view, 0, MEM_RELEASE), "VirtualFree");
}
#endif

int main(void)
{
    HANDLE file = file_section();

    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(file != NULL, "fichero de prueba");
    if (file)
    {
        one_case(file, PAGE_READWRITE, FALSE, FALSE, "misma proteccion, sin tocar");
        one_case(file, PAGE_READWRITE, FALSE, TRUE, "misma proteccion, vista viva");
        one_case(file, PAGE_READONLY, FALSE, FALSE, "solo lectura, sin tocar");
        one_case(file, PAGE_READONLY, FALSE, TRUE, "solo lectura, vista viva");
        one_case(file, PAGE_READWRITE, TRUE, FALSE, "misma proteccion, tocada");
        one_case(file, PAGE_READONLY, TRUE, TRUE, "solo lectura, tocada");
        several_tables(file, PAGE_READWRITE, "varias tablas, misma proteccion");
        several_tables(file, PAGE_READONLY, "varias tablas, solo lectura");
        CloseHandle(file);
    }
#ifdef _WIN64
    far_away();
#endif
    printf("tablas de paginas vacias: %d pruebas, %d fallos\n", tests, failures);
    return failures != 0;
}
