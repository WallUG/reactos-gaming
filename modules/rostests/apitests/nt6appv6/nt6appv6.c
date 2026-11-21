/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Common-controls 6.0 declared by the embedded manifest of the application
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <winuser.h>

#define V6_BUTTON L"6.0.2600.2982!Button"
#define V6_DIR    L"6.0.2600.2982"

struct strsection_header
{
    DWORD magic;
    ULONG size;
    DWORD unk1[3];
    ULONG count;
    ULONG index_offset;
    DWORD unk2[2];
    ULONG global_offset;
    ULONG global_len;
};

struct wndclass_redirect_data
{
    ULONG size;
    DWORD res;
    ULONG name_len;
    ULONG name_offset;
    ULONG module_len;
    ULONG module_offset;
};

static BOOL IsComctl32V6(HMODULE hModule, WCHAR *Path, DWORD cchPath)
{
    if (!GetModuleFileNameW(hModule, Path, cchPath))
        return FALSE;
    _wcslwr(Path);
    return wcsstr(Path, L"\\winsxs\\") != NULL && wcsstr(Path, V6_DIR) != NULL;
}

static void Test_ProcessContextFromEmbeddedManifest(void)
{
    ACTCTX_SECTION_KEYED_DATA KeyedData = { 0 };
    struct strsection_header *header;
    struct wndclass_redirect_data *classData;
    LPCWSTR VersionedClass, ClassLib;
    BOOL res;

    KeyedData.cbSize = sizeof(KeyedData);
    res = FindActCtxSectionStringW(FIND_ACTCTX_SECTION_KEY_RETURN_HACTCTX,
                                   NULL,
                                   ACTIVATION_CONTEXT_SECTION_WINDOW_CLASS_REDIRECTION,
                                   L"Button",
                                   &KeyedData);
    ok(res == TRUE, "FindActCtxSectionStringW(Button) failed: %lu\n", GetLastError());
    if (!res)
        return;

    ok(KeyedData.ulDataFormatVersion == 1, "Wrong format version: %lu\n", KeyedData.ulDataFormatVersion);
    ok(KeyedData.hActCtx != NULL, "Expected a non null activation context\n");
    header = (struct strsection_header *)KeyedData.lpSectionBase;
    classData = (struct wndclass_redirect_data *)KeyedData.lpData;
    ok(header != NULL && classData != NULL, "Expected section data\n");
    if (header == NULL || classData == NULL)
        return;

    VersionedClass = (LPCWSTR)((BYTE *)classData + classData->name_offset);
    ClassLib = (LPCWSTR)((BYTE *)header + classData->module_offset);
    ok(wcscmp(VersionedClass, V6_BUTTON) == 0, "Got %S, expected %S\n", VersionedClass, V6_BUTTON);
    ok(_wcsicmp(ClassLib, L"comctl32.dll") == 0, "Got %S, expected comctl32.dll\n", ClassLib);
}

static void Test_GetClassInfoUsesComctl32V6(void)
{
    WNDCLASSEXW wc;
    WCHAR Path[MAX_PATH] = L"(none)";
    HMODULE hProcModule = NULL;

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    ok(GetClassInfoExW(NULL, L"Button", &wc) != FALSE, "GetClassInfoExW(Button) failed: %lu\n",
       GetLastError());
    ok(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                          GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCWSTR)wc.lpfnWndProc, &hProcModule),
       "No module for the window procedure %p: %lu\n", wc.lpfnWndProc, GetLastError());
    ok(hProcModule != NULL && IsComctl32V6(hProcModule, Path, ARRAYSIZE(Path)),
       "The window procedure of Button is in %S, expected the 6.0 common-controls of winsxs\n",
       Path);

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    ok(GetClassInfoExW(NULL, V6_BUTTON, &wc) != FALSE, "GetClassInfoExW(%S) failed: %lu\n",
       V6_BUTTON, GetLastError());
}

static void Test_LoadLibraryComctl32IsV6(void)
{
    HMODULE hModule;
    WCHAR Path[MAX_PATH];

    hModule = LoadLibraryW(L"comctl32.dll");
    ok(hModule != NULL, "LoadLibraryW(comctl32.dll) failed: %lu\n", GetLastError());
    if (hModule == NULL)
        return;
    ok(IsComctl32V6(hModule, Path, ARRAYSIZE(Path)),
       "comctl32.dll loaded from %S, expected the 6.0 common-controls of winsxs\n", Path);
    FreeLibrary(hModule);
}

START_TEST(Nt6AppV6)
{
    Test_ProcessContextFromEmbeddedManifest();
    Test_GetClassInfoUsesComctl32V6();
    Test_LoadLibraryComctl32IsV6();
}
