/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NTFS volume test: reads what Linux wrote, then writes
 *
 * usage: ntfs [letter]      default: the first NTFS volume
 *
 * tools/nt6/ntfs/disk.sh makes the disk and checks it afterwards from Linux.
 */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>

static int tests, failures;
static WCHAR root[4] = L"D:\\";

#define ok(cond, ...) do { tests++; if (!(cond)) { failures++; \
    printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); printf(" (error %lu)\n", GetLastError()); } fflush(stdout); } while (0)

static WCHAR *P(const WCHAR *name)
{
    static WCHAR buf[8][512];
    static int n;
    WCHAR *p = buf[n++ & 7];
    swprintf(p, 512, L"%ls%ls", root, name);
    return p;
}

static BYTE pattern(ULONGLONG off, ULONG seed)
{
    ULONG x = (ULONG)(off >> 2) * 2654435761u + seed;
    return (BYTE)(x >> (8 * (off & 3)));
}

static void fill(BYTE *b, ULONG len, ULONGLONG off, ULONG seed)
{
    ULONG i;
    for (i = 0; i < len; i++) b[i] = pattern(off + i, seed);
}

static BOOL same(const BYTE *b, ULONG len, ULONGLONG off, ULONG seed)
{
    ULONG i;
    for (i = 0; i < len; i++) if (b[i] != pattern(off + i, seed)) return FALSE;
    return TRUE;
}

static BOOL write_file(const WCHAR *path, ULONG size, ULONG seed, ULONG chunk, DWORD flags)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, flags, NULL);
    BYTE *b;
    ULONG off = 0, n, done;
    BOOL r = TRUE;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    b = VirtualAlloc(NULL, chunk, MEM_COMMIT, PAGE_READWRITE);
    while (off < size && r)
    {
        n = min(chunk, size - off);
        fill(b, n, off, seed);
        r = WriteFile(h, b, n, &done, NULL) && done == n;
        off += n;
    }
    VirtualFree(b, 0, MEM_RELEASE);
    CloseHandle(h);
    return r;
}

static BOOL check_file(const WCHAR *path, ULONG size, ULONG seed, ULONG chunk, DWORD flags)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, flags, NULL);
    BYTE *b;
    ULONG off = 0, done;
    BOOL r = TRUE;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    b = VirtualAlloc(NULL, chunk, MEM_COMMIT, PAGE_READWRITE);
    if (GetFileSize(h, NULL) != size) { printf("  tamano %lu, no %lu\n", GetFileSize(h, NULL), size); r = FALSE; }
    while (r && ReadFile(h, b, chunk, &done, NULL) && done)
    {
        if (!same(b, done, off, seed)) { printf("  distinto cerca de %lu\n", off); r = FALSE; }
        off += done;
    }
    if (r && off != size) { printf("  leidos %lu de %lu\n", off, size); r = FALSE; }
    VirtualFree(b, 0, MEM_RELEASE);
    CloseHandle(h);
    return r;
}

static int count(const WCHAR *mask)
{
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(mask, &fd);
    int n = 0;
    if (h == INVALID_HANDLE_VALUE) return -1;
    do if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) n++; while (FindNextFileW(h, &fd));
    ok(GetLastError() == ERROR_NO_MORE_FILES, "FindNextFile %ls", mask);
    FindClose(h);
    return n;
}

static BOOL find_volume(int argc, char **argv)
{
    WCHAR fs[32], label[64], l;
    DWORD serial, maxlen, flags;
    ULARGE_INTEGER avail, total, freeb;
    for (l = argc > 1 ? (WCHAR)argv[1][0] : L'C'; l <= L'Z'; l++)
    {
        root[0] = l;
        if (GetDriveTypeW(root) == DRIVE_FIXED &&
            GetVolumeInformationW(root, label, 64, &serial, &maxlen, &flags, fs, 32) && !lstrcmpiW(fs, L"NTFS"))
        {
            printf("%c: %ls \"%ls\" serie %08lx nombre %lu flags %08lx\n", l, fs, label, serial, maxlen, flags);
            ok(!(flags & FILE_READ_ONLY_VOLUME), "volumen de solo lectura");
            ok(maxlen == 255, "nombre maximo %lu", maxlen);
            ok(GetDiskFreeSpaceExW(root, &avail, &total, &freeb) && freeb.QuadPart && freeb.QuadPart < total.QuadPart,
               "GetDiskFreeSpaceEx");
            printf("  libres %lu de %lu MB\n", (ULONG)(freeb.QuadPart >> 20), (ULONG)(total.QuadPart >> 20));
            return TRUE;
        }
        if (argc > 1) break;
    }
    return FALSE;
}

/* The files of disk.sh */
static void test_linux_files(void)
{
    char text[64] = "";
    DWORD n = 0;
    HANDLE h;
    ok(check_file(P(L"linux\\grande.bin"), 5000001, 7, 65536, 0), "grande.bin");
    ok(check_file(P(L"linux\\grande.bin"), 5000001, 7, 4096 * 5, FILE_FLAG_NO_BUFFERING), "grande.bin sin cache");
    h = CreateFileW(P(L"linux\\peque\x00f1o.txt"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ok(h != INVALID_HANDLE_VALUE, "pequeno.txt con enye");
    if (h != INVALID_HANDLE_VALUE)
    {
        ReadFile(h, text, sizeof(text) - 1, &n, NULL);
        ok(!strcmp(text, "hola desde linux\n"), "contenido residente \"%s\"", text);
        CloseHandle(h);
    }
    ok(count(P(L"linux\\muchos\\*")) == 700, "muchos: %d", count(P(L"linux\\muchos\\*")));
    ok(GetFileAttributesW(P(L"LINUX\\MUCHOS\\F0699.TXT")) != INVALID_FILE_ATTRIBUTES, "mayusculas");
    ok(GetFileAttributesW(P(L"linux\\muchos\\f0700.txt")) == INVALID_FILE_ATTRIBUTES &&
       GetLastError() == ERROR_FILE_NOT_FOUND, "fichero que no existe");
    ok(GetFileAttributesW(P(L"nada\\f")) == INVALID_FILE_ATTRIBUTES &&
       GetLastError() == ERROR_PATH_NOT_FOUND, "ruta que no existe");
}

static void test_basic(void)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    LARGE_INTEGER pos;
    BYTE b[600];
    DWORD n;
    HANDLE h, h2;
    FILETIME ft = { 0x12345600, 0x01d00000 }, got;

    ok(CreateDirectoryW(P(L"prueba"), NULL), "CreateDirectory");
    ok(!CreateDirectoryW(P(L"prueba"), NULL) && GetLastError() == ERROR_ALREADY_EXISTS, "directorio repetido");
    ok(write_file(P(L"prueba\\residente.bin"), 200, 1, 200, 0), "escribir residente");
    ok(check_file(P(L"prueba\\residente.bin"), 200, 1, 4096, 0), "leer residente");
    ok(write_file(P(L"prueba\\cache.bin"), 3000000, 2, 10007, 0), "escribir con cache");
    ok(check_file(P(L"prueba\\cache.bin"), 3000000, 2, 65536, 0), "leer con cache");
    ok(write_file(P(L"prueba\\directo.bin"), 4 << 20, 3, 1 << 20, FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH),
       "escribir sin cache");
    ok(check_file(P(L"prueba\\directo.bin"), 4 << 20, 3, 1 << 20, FILE_FLAG_NO_BUFFERING), "leer sin cache");
    ok(check_file(P(L"prueba\\directo.bin"), 4 << 20, 3, 12345, 0), "leer con cache lo escrito sin ella");

    /* Residente que crece, se trunca y vuelve a crecer */
    h = CreateFileW(P(L"prueba\\crece.bin"), GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(h != INVALID_HANDLE_VALUE, "CREATE_NEW");
    fill(b, 600, 0, 4);
    ok(WriteFile(h, b, 600, &n, NULL) && n == 600, "600 bytes");
    pos.QuadPart = 100000;
    ok(SetFilePointerEx(h, pos, NULL, FILE_BEGIN) && WriteFile(h, b, 600, &n, NULL), "escribir tras un hueco");
    pos.QuadPart = 50000;
    memset(b, 0xaa, sizeof(b));
    ok(SetFilePointerEx(h, pos, NULL, FILE_BEGIN) && ReadFile(h, b, 600, &n, NULL) && n == 600 && !b[0] && !b[599],
       "el hueco se lee a cero");
    pos.QuadPart = 300;
    ok(SetFilePointerEx(h, pos, NULL, FILE_BEGIN) && SetEndOfFile(h), "truncar");
    ok(GetFileSize(h, NULL) == 300, "tamano truncado %lu", GetFileSize(h, NULL));
    pos.QuadPart = 0;
    ok(SetFilePointerEx(h, pos, NULL, FILE_BEGIN) && ReadFile(h, b, 600, &n, NULL) && n == 300 && same(b, 300, 0, 4),
       "contenido truncado (%lu)", n);
    ok(SetFileTime(h, &ft, NULL, &ft), "SetFileTime");
    CloseHandle(h);
    ok(GetFileAttributesExW(P(L"prueba\\crece.bin"), GetFileExInfoStandard, &d) && d.nFileSizeLow == 300 &&
       d.ftLastWriteTime.dwHighDateTime == ft.dwHighDateTime, "GetFileAttributesEx");
    ok(SetFileAttributesW(P(L"prueba\\crece.bin"), FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN), "SetFileAttributes");
    ok(GetFileAttributesW(P(L"prueba\\crece.bin")) == (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN), "atributos %lx",
       GetFileAttributesW(P(L"prueba\\crece.bin")));
    ok(!DeleteFileW(P(L"prueba\\crece.bin")) && GetLastError() == ERROR_ACCESS_DENIED, "borrar solo lectura");
    ok(SetFileAttributesW(P(L"prueba\\crece.bin"), FILE_ATTRIBUTE_NORMAL) && DeleteFileW(P(L"prueba\\crece.bin")), "borrar");
    ok(GetFileAttributesW(P(L"prueba\\crece.bin")) == INVALID_FILE_ATTRIBUTES, "sigue tras borrarlo");

    /* Compartir y borrar al cerrar */
    h = CreateFileW(P(L"prueba\\compartir"), GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    h2 = CreateFileW(P(L"prueba\\compartir"), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    ok(h2 == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION, "comparticion");
    CloseHandle(h);
    h = CreateFileW(P(L"prueba\\alcerrar"), GENERIC_WRITE | DELETE, FILE_SHARE_DELETE, NULL, CREATE_ALWAYS,
                    FILE_FLAG_DELETE_ON_CLOSE, NULL);
    ok(h != INVALID_HANDLE_VALUE, "DELETE_ON_CLOSE");
    CloseHandle(h);
    ok(GetFileAttributesW(P(L"prueba\\alcerrar")) == INVALID_FILE_ATTRIBUTES, "sigue tras cerrarlo");
    h = CreateFileW(P(L"prueba\\residente.bin"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ok(GetFileTime(h, NULL, NULL, &got) && got.dwHighDateTime, "GetFileTime");
    CloseHandle(h);
}

static void test_names(void)
{
    BY_HANDLE_FILE_INFORMATION info = { 0 };
    WCHAR name[300];
    HANDLE h;
    ok(MoveFileW(P(L"prueba\\residente.bin"), P(L"prueba\\Otro Nombre Largo.bin")), "MoveFile");
    ok(check_file(P(L"prueba\\otro nombre largo.bin"), 200, 1, 4096, 0), "leer tras renombrar");
    ok(CreateDirectoryW(P(L"prueba\\sub"), NULL) &&
       MoveFileW(P(L"prueba\\Otro Nombre Largo.bin"), P(L"prueba\\sub\\movido.bin")), "mover de directorio");
    ok(write_file(P(L"prueba\\nuevo.bin"), 5000, 9, 5000, 0) &&
       MoveFileExW(P(L"prueba\\nuevo.bin"), P(L"prueba\\sub\\movido.bin"), MOVEFILE_REPLACE_EXISTING), "reemplazar");
    ok(check_file(P(L"prueba\\sub\\movido.bin"), 5000, 9, 4096, 0), "contenido reemplazado");
    ok(CreateHardLinkW(P(L"prueba\\enlace.bin"), P(L"prueba\\sub\\movido.bin"), NULL), "CreateHardLink");
    h = CreateFileW(P(L"prueba\\enlace.bin"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ok(GetFileInformationByHandle(h, &info) && info.nNumberOfLinks == 2, "enlaces %lu", info.nNumberOfLinks);
    CloseHandle(h);
    ok(write_file(P(L"prueba\\enlace.bin:flujo"), 9000, 11, 9000, 0), "escribir flujo");
    ok(check_file(P(L"prueba\\sub\\movido.bin:flujo"), 9000, 11, 4096, 0), "leer flujo por el otro nombre");
    ok(check_file(P(L"prueba\\enlace.bin"), 5000, 9, 4096, 0), "el flujo no toca los datos");
    ok(!RemoveDirectoryW(P(L"prueba\\sub")) && GetLastError() == ERROR_DIR_NOT_EMPTY, "directorio no vacio");
    ok(MoveFileW(P(L"prueba\\sub"), P(L"prueba\\subdos")), "renombrar directorio");
    ok(check_file(P(L"prueba\\subdos\\movido.bin"), 5000, 9, 4096, 0), "leer tras renombrar el directorio");
    wcscpy(name, L"prueba\\");
    { int i; for (i = 7; i < 7 + 220; i++) name[i] = L'n'; name[i] = 0; }
    ok(write_file(P(name), 10, 5, 10, 0) && check_file(P(name), 10, 5, 10, 0), "nombre de 220 letras");
}

static void test_map(void)
{
    ULONG size = 1 << 20, i;
    BYTE *v;
    HANDLE h = CreateFileW(P(L"prueba\\mapa.bin"), GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL), m;
    m = CreateFileMappingW(h, NULL, PAGE_READWRITE, 0, size, NULL);
    ok(m != NULL, "CreateFileMapping");
    v = m ? MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0) : NULL;
    ok(v != NULL, "MapViewOfFile");
    if (v)
    {
        for (i = 0; i < size; i++) v[i] = pattern(i, 21);
        ok(FlushViewOfFile(v, 0), "FlushViewOfFile");
        UnmapViewOfFile(v);
    }
    CloseHandle(m);
    CloseHandle(h);
    ok(check_file(P(L"prueba\\mapa.bin"), size, 21, 65536, 0), "leer lo escrito por el mapa");
    ok(check_file(P(L"prueba\\mapa.bin"), size, 21, 65536, FILE_FLAG_NO_BUFFERING), "leerlo sin cache");
}

static void test_exec(void)
{
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    WCHAR self[MAX_PATH], cmd[600];
    DWORD code = 0;
    GetModuleFileNameW(NULL, self, MAX_PATH);
    ok(CopyFileW(self, P(L"prueba\\copia.exe"), FALSE), "CopyFile del programa");
    swprintf(cmd, 600, L"%ls hijo", P(L"prueba\\copia.exe"));
    ok(CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "ejecutar desde NTFS");
    if (failures && GetLastError()) SetLastError(0);
    ok(WaitForSingleObject(pi.hProcess, 20000) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code) && code == 42,
       "codigo del hijo %lu", code);
}

static DWORD WINAPI worker(void *arg)
{
    int id = (int)(ULONG_PTR)arg, i, bad = 0;
    WCHAR name[64];
    for (i = 0; i < 40; i++)
    {
        swprintf(name, 64, L"%lsprueba\\hilos\\h%d_%02d.bin", root, id, i);
        if (!write_file(name, 1000 + i * 3001, id * 100 + i, 4000, 0)) bad++;
        else if (!check_file(name, 1000 + i * 3001, id * 100 + i, 9999, 0)) bad++;
        if (i % 3 == 0 && !DeleteFileW(name)) bad++;
    }
    return bad;
}

static void test_many(void)
{
    HANDLE t[4], h;
    WCHAR name[64];
    DWORD bad, start = GetTickCount();
    int i, n = 1500, errors = 0;
    CreateDirectoryW(P(L"prueba\\muchos"), NULL);
    for (i = 0; i < n; i++)
    {
        swprintf(name, 64, L"prueba\\muchos\\fichero numero %05d.dat", (i * 7919) % n);
        h = CreateFileW(P(name), GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) errors++;
        CloseHandle(h);
    }
    ok(!errors, "%d de %d no se crearon", errors, n);
    ok(count(P(L"prueba\\muchos\\*")) == n, "enumerados %d", count(P(L"prueba\\muchos\\*")));
    printf("  %d ficheros en %lu ms\n", n, GetTickCount() - start);
    for (i = 0, errors = 0; i < n; i += 2)
    {
        swprintf(name, 64, L"prueba\\muchos\\fichero numero %05d.dat", i);
        if (!DeleteFileW(P(name))) errors++;
    }
    ok(!errors, "%d no se borraron", errors);
    ok(count(P(L"prueba\\muchos\\*")) == n / 2, "quedan %d", count(P(L"prueba\\muchos\\*")));

    CreateDirectoryW(P(L"prueba\\hilos"), NULL);
    for (i = 0; i < 4; i++) t[i] = CreateThread(NULL, 0, worker, (void *)(ULONG_PTR)(i + 1), 0, NULL);
    for (i = 0; i < 4; i++)
    {
        ok(WaitForSingleObject(t[i], 120000) == WAIT_OBJECT_0 && GetExitCodeThread(t[i], &bad) && !bad, "hilo %d: %lu", i, bad);
        CloseHandle(t[i]);
    }
    ok(count(P(L"prueba\\hilos\\*")) == 4 * 26, "de los hilos quedan %d", count(P(L"prueba\\hilos\\*")));
}

static void test_speed(void)
{
    ULONG size = 48 << 20, t = GetTickCount();
    ok(write_file(P(L"prueba\\velocidad.bin"), size, 31, 1 << 20, 0), "escribir 48 MB");
    t = GetTickCount() - t;
    printf("  escritura con cache %lu MB/s\n", (size >> 20) * 1000 / (t + 1));
    t = GetTickCount();
    ok(check_file(P(L"prueba\\velocidad.bin"), size, 31, 1 << 20, FILE_FLAG_NO_BUFFERING), "releer 48 MB");
    printf("  lectura del disco %lu MB/s\n", (size >> 20) * 1000 / (GetTickCount() - t + 1));
}

/* Leave the volume clean for the check from Linux */
static void test_dismount(void)
{
    WCHAR dev[] = L"\\\\.\\D:";
    DWORD n;
    HANDLE h;
    dev[4] = root[0];
    h = CreateFileW(dev, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    ok(h != INVALID_HANDLE_VALUE, "abrir el volumen");
    ok(FlushFileBuffers(h), "FlushFileBuffers del volumen");
    ok(DeviceIoControl(h, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL), "FSCTL_LOCK_VOLUME");
    ok(DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &n, NULL), "FSCTL_DISMOUNT_VOLUME");
    ok(DeviceIoControl(h, FSCTL_UNLOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL), "FSCTL_UNLOCK_VOLUME");
    CloseHandle(h);
    ok(check_file(P(L"prueba\\cache.bin"), 3000000, 2, 65536, 0), "leer tras volver a montar");
    h = CreateFileW(dev, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DeviceIoControl(h, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &n, NULL);
    DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &n, NULL);
    CloseHandle(h);
}

/* What an earlier run left */
static void remove_tree(const WCHAR *dir)
{
    WCHAR name[600];
    WIN32_FIND_DATAW d;
    HANDLE h;

    swprintf(name, 600, L"%ls\\*", dir);
    h = FindFirstFileW(name, &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
        swprintf(name, 600, L"%ls\\%ls", dir, d.cFileName);
        SetFileAttributesW(name, FILE_ATTRIBUTE_NORMAL);
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(name);
        else ok(DeleteFileW(name), "borrar %ls (error %lu)", name, GetLastError());
    } while (FindNextFileW(h, &d));
    FindClose(h);
    ok(RemoveDirectoryW(dir), "borrar el directorio %ls (error %lu)", dir, GetLastError());
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "hijo")) return 42;
    if (!find_volume(argc, argv)) { printf("FALLO: no hay ningun volumen NTFS\n1 pruebas, 1 fallos\n"); return 1; }
    if (GetFileAttributesW(P(L"prueba")) != INVALID_FILE_ATTRIBUTES)
    {
        printf("limpiar\n"); remove_tree(P(L"prueba"));
    }
    printf("ficheros de linux\n"); test_linux_files();
    printf("basico\n"); test_basic();
    printf("nombres\n"); test_names();
    printf("mapas\n"); test_map();
    printf("ejecutar\n"); test_exec();
    printf("muchos\n"); test_many();
    printf("velocidad\n"); test_speed();
    printf("desmontar\n"); test_dismount();
    printf("%d pruebas, %d fallos\n", tests, failures);
    return failures != 0;
}
