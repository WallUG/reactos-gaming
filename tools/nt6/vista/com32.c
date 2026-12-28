/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     GetSystemWow64Directory, and COM classes registered for each bitness
 *
 * Without the registration of the DLLs of SysWOW64, a 32-bit program of a new
 * installation gets REGDB_E_CLASSNOTREG for all of them.
 */
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <stdio.h>

static int tests, failures;
#define ok(cond, ...) do { ++tests; if (!(cond)) { ++failures; printf("FALLO linea %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static const struct { const char *name; const WCHAR *progid; const WCHAR *clsid; } classes[] =
{
    { "msxml3",        L"Msxml2.DOMDocument.3.0",     L"{f5078f32-c551-11d3-89b9-0000f81fe221}" },
    { "XMLHTTP",       L"Microsoft.XMLHTTP",          NULL },
    { "FileSystem",    L"Scripting.FileSystemObject", NULL },
    { "ShellLink",     NULL, L"{00021401-0000-0000-C000-000000000046}" },
    { "FilterGraph",   NULL, L"{e436ebb3-524f-11ce-9f53-0020af0ba770}" },
    { "WICFactory",    NULL, L"{cacaf262-9370-4615-a13b-9f5539da4c0a}" },
    { "MMDevice",      NULL, L"{bcde0395-e52f-467c-8e3d-c4579291692e}" },
    { "DirectSound8",  NULL, L"{3901cc3f-84b5-4fa4-ba35-aa8172b8a09b}" },
    { "DirectInput8",  NULL, L"{25e609e4-b259-11cf-bfc7-444553540000}" },
    { "WebBrowser",    NULL, L"{8856f961-340a-11d0-a96b-00c04fd705a2}" },
};

int main(void)
{
    WCHAR w[MAX_PATH], windows[MAX_PATH + 16];
    char a[MAX_PATH];
    BOOL wow = FALSE;
    UINT n, i;
    int has = sizeof(void *) == 8;

    if (!has && IsWow64Process(GetCurrentProcess(), &wow)) has = wow;
    GetSystemWindowsDirectoryW(windows, MAX_PATH);
    lstrcatW(windows, L"\\SysWOW64");

    SetLastError(0);
    n = GetSystemWow64DirectoryW(w, MAX_PATH);
    if (!has)
    {
        ok(n == 0 && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED, "un sistema de 32 bits no tiene SysWOW64: %u, %lu", n, GetLastError());
    }
    else
    {
        ok(n == (UINT)lstrlenW(windows) && !lstrcmpiW(w, windows), "W: %u %ls", n, n ? w : L"");
        ok(GetSystemWow64DirectoryW(NULL, 0) == n + 1, "W: tamano %u", GetSystemWow64DirectoryW(NULL, 0));
        ok(GetSystemWow64DirectoryW(w, n) == n + 1, "W: sin sitio para el cero");
        ok(GetSystemWow64DirectoryW(w, n + 1) == n, "W: justo");
        ok(GetSystemWow64DirectoryA(a, MAX_PATH) == n && lstrlenA(a) == (int)n, "A");
        ok(GetSystemWow64DirectoryA(NULL, 0) == n + 1, "A: tamano %u", GetSystemWow64DirectoryA(NULL, 0));
        ok(GetFileAttributesW(windows) != INVALID_FILE_ATTRIBUTES, "no existe");
    }

    CoInitialize(NULL);
    for (i = 0; i < ARRAYSIZE(classes); i++)
    {
        IUnknown *object = NULL;
        CLSID clsid;
        HRESULT hr = classes[i].progid ? CLSIDFromProgID(classes[i].progid, &clsid) : S_OK;

        if (classes[i].clsid && (FAILED(hr) || !classes[i].progid)) hr = CLSIDFromString((WCHAR *)classes[i].clsid, &clsid);
        if (SUCCEEDED(hr)) hr = CoCreateInstance(&clsid, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, (void **)&object);
        ok(SUCCEEDED(hr) && object, "%s: %08lx", classes[i].name, hr);
        if (object) IUnknown_Release(object);
    }
    CoUninitialize();

    printf("com%d: %d pruebas, %d fallos\n", (int)sizeof(void *) * 8, tests, failures);
    return failures;
}
