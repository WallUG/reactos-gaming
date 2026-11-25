#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

static DWORD crc_table[256];

static void crc_init(void)
{
    DWORD i, j, c;
    for (i = 0; i < 256; i++)
    {
        for (c = i, j = 0; j < 8; j++)
            c = (c & 1) ? 0xEDB88320 ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
}

static DWORD crc32_update(DWORD crc, const BYTE *p, SIZE_T n)
{
    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

int main(int argc, char **argv)
{
    HMODULE mod;
    HRSRC res;
    HGLOBAL glob;
    const BYTE *data;
    DWORD size, written, rd, crc;
    HANDLE f, map;
    BYTE *buf, *view;
    SIZE_T off;

    crc_init();
    printf("BIGIO-START\n");
    mod = LoadLibraryExW(L"C:\\nt6app\\ChromeStandaloneSetup.exe", NULL, LOAD_LIBRARY_AS_DATAFILE);
    res = mod ? FindResourceW(mod, L"UPDATER.PACKED.7Z", L"B7") : NULL;
    glob = res ? LoadResource(mod, res) : NULL;
    data = glob ? LockResource(glob) : NULL;
    size = res ? SizeofResource(mod, res) : 0;
    printf("BIGIO recurso mod=%p res=%p data=%p size=%lu err=%lu\n", mod, res, data, size, GetLastError());
    if (!data)
        return 1;
    printf("BIGIO crc recurso %08lx\n", crc32_update(0, data, size));

    f = CreateFileW(L"C:\\nt6app\\bigio.7z", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    written = 0;
    off = WriteFile(f, data, size, &written, NULL);
    printf("BIGIO WriteFile unico de %lu bytes: ret=%lu escritos=%lu err=%lu\n", size, (ULONG)off, written, off ? 0UL : GetLastError());
    FlushFileBuffers(f);

    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    buf = HeapAlloc(GetProcessHeap(), 0, 1048576);
    crc = 0;
    for (off = 0; ; off += rd)
    {
        if (!ReadFile(f, buf, 1048576, &rd, NULL) || !rd)
            break;
        crc = crc32_update(crc, buf, rd);
    }
    printf("BIGIO crc ReadFile %08lx (%lu bytes)\n", crc, (ULONG)off);

    map = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL);
    view = map ? MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : NULL;
    printf("BIGIO mapeo map=%p view=%p err=%lu\n", map, view, GetLastError());
    if (view)
        printf("BIGIO crc MapViewOfFile %08lx\n", crc32_update(0, view, size));
    printf("BIGIO-END\n");
    return 0;
}
