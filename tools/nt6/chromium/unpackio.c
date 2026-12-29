#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define STEP(name, expr) do { BOOL _r = (expr); printf("UNPACKIO %-44s %s err=%lu\n", name, _r ? "OK" : "FALLA", _r ? 0UL : GetLastError()); } while (0)

int main(void)
{
    WCHAR dir[MAX_PATH] = L"C:\\nt6app\\unpackdir";
    WCHAR path[MAX_PATH];
    HANDLE f, map;
    BYTE *view;
    LARGE_INTEGER size;
    FILE_DISPOSITION_INFO disp;
    FILE_END_OF_FILE_INFO eof;
    SIZE_T i;
    DWORD attrs;

    printf("UNPACKIO-START\n");
    CreateDirectoryW(dir, NULL);
    swprintf(path, MAX_PATH, L"%ls\\updater.exe", dir);

    f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_DELETE, NULL,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    STEP("CreateFile(RW|DELETE, SHARE_DELETE)", f != INVALID_HANDLE_VALUE);
    if (f == INVALID_HANDLE_VALUE)
        return 1;

    disp.DeleteFile = TRUE;
    STEP("SetFileInformationByHandle(Disposition=TRUE)",
         SetFileInformationByHandle(f, FileDispositionInfo, &disp, sizeof(disp)));

    size.QuadPart = 8 * 1048576 + 12345;
    STEP("SetFilePointerEx+SetEndOfFile", SetFilePointerEx(f, size, NULL, FILE_BEGIN) && SetEndOfFile(f));
    eof.EndOfFile = size;
    STEP("SetFileInformationByHandle(EndOfFile)",
         SetFileInformationByHandle(f, FileEndOfFileInfo, &eof, sizeof(eof)));

    map = CreateFileMappingW(f, NULL, PAGE_READWRITE, 0, 0, NULL);
    STEP("CreateFileMapping(PAGE_READWRITE)", map != NULL);
    view = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0) : NULL;
    STEP("MapViewOfFile(FILE_MAP_WRITE)", view != NULL);
    if (view)
    {
        for (i = 0; i < (SIZE_T)size.QuadPart; i++)
            view[i] = (BYTE)(i * 7);
        STEP("FlushViewOfFile", FlushViewOfFile(view, 0));
        STEP("UnmapViewOfFile", UnmapViewOfFile(view));
    }
    if (map)
        CloseHandle(map);

    disp.DeleteFile = FALSE;
    STEP("SetFileInformationByHandle(Disposition=FALSE)",
         SetFileInformationByHandle(f, FileDispositionInfo, &disp, sizeof(disp)));
    STEP("CloseHandle", CloseHandle(f));

    attrs = GetFileAttributesW(path);
    STEP("el fichero sigue existiendo tras cerrar", attrs != INVALID_FILE_ATTRIBUTES);
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE)
    {
        BYTE buf[4096];
        DWORD rd;
        LARGE_INTEGER sz;
        BOOL ok = TRUE;
        SIZE_T off = 0;
        GetFileSizeEx(f, &sz);
        printf("UNPACKIO tamano final %lu (esperado %lu)\n", (ULONG)sz.QuadPart, (ULONG)size.QuadPart);
        while (ReadFile(f, buf, sizeof(buf), &rd, NULL) && rd)
        {
            for (i = 0; i < rd; i++)
                if (buf[i] != (BYTE)((off + i) * 7)) { ok = FALSE; break; }
            off += rd;
            if (!ok) break;
        }
        STEP("contenido escrito por el mapeo correcto", ok && off == (SIZE_T)size.QuadPart);
        CloseHandle(f);
    }

    f = CreateFileW(path, GENERIC_READ | DELETE, FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_FLAG_DELETE_ON_CLOSE, NULL);
    STEP("CreateFile(FILE_FLAG_DELETE_ON_CLOSE)", f != INVALID_HANDLE_VALUE);
    CloseHandle(f);
    STEP("borrado al cerrar", GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
    printf("UNPACKIO-END\n");
    return 0;
}
