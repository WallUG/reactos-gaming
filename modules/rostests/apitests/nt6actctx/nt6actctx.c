/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for the NT 6.0 activation context and the API sets
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <winuser.h>

/*
 * The common-controls manifest of ReactOS declares 28 window classes (Windows
 * declares 27: ReactOS adds "ButtonListBox") and none of them versioned,
 * because the implicit activation context of the tree is built with the
 * common-controls 5.82 manifest. The 6.0 manifest is prepared in the tree but
 * it is not the implicit one: see D13.
 */

#define STRSECTION_MAGIC   0x64487353 /* dHsS */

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
    ULONG name_offset;   /* versioned name offset */
    ULONG module_len;
    ULONG module_offset; /* container name offset to the section base */
};

#define EXPECTED_CLASSES 28

static void Test_DefaultActCtxHasUnversionedClasses(void)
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
    ok(res == TRUE, "FindActCtxSectionString failed for the default context\n");
    if (!res)
        return;

    ok(KeyedData.ulDataFormatVersion == 1, "Wrong format version: %lu\n", KeyedData.ulDataFormatVersion);
    ok(KeyedData.hActCtx != NULL, "Expected a non null activation context\n");
    ok(KeyedData.lpSectionBase != NULL, "Expected non null lpSectionBase\n");
    ok(KeyedData.lpData != NULL, "Expected non null lpData\n");

    header = (struct strsection_header *)KeyedData.lpSectionBase;
    classData = (struct wndclass_redirect_data *)KeyedData.lpData;
    if (header == NULL || classData == NULL)
        return;

    ok(header->magic == STRSECTION_MAGIC, "Wrong section magic: %lx\n", header->magic);
    ok(header->count == EXPECTED_CLASSES,
       "Expected %d classes in the default context, got %lu\n",
       EXPECTED_CLASSES, header->count);

    VersionedClass = (LPCWSTR)((BYTE *)classData + classData->name_offset);
    ClassLib = (LPCWSTR)((BYTE *)header + classData->module_offset);
    ok(wcscmp(ClassLib, L"comctl32.dll") == 0, "Got %S, expected comctl32.dll\n", ClassLib);
    ok(wcscmp(VersionedClass, L"Button") == 0,
       "Expected the class Button, got %S\n", VersionedClass);
}

static void Test_V6ManifestIsPreparedButNotActive(void)
{
    WNDCLASSEXW wc;

    ok(LoadLibraryW(L"comctl32.dll") != NULL, "LoadLibraryW(comctl32.dll) failed: %lu\n",
       GetLastError());

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    ok(GetClassInfoExW(NULL, L"6.0.2600.2982!Button", &wc) != FALSE,
       "comctl32 did not register the versioned class\n");

    /* The 6.0 manifest is prepared in the source tree
     * (media/systemcompatible-nt6.manifest) but it is not installed: while
     * the activation context does not resolve versioned assemblies, putting
     * it in the implicit context breaks the loader (D13). */
}

static void Test_ApiSetWithInTreeHost(void)
{
    HMODULE hModule;
    ATOM Atom;

    hModule = LoadLibraryW(L"ext-ms-win-kernel32-package-current-l1-1-0");
    ok(hModule != NULL, "LoadLibraryW(ext-ms-win-kernel32-package-current-l1-1-0) failed: %lu\n",
       GetLastError());
    if (hModule == NULL)
        return;

    Atom = AddAtomW(L"Nt6ActCtxTestAtom");
    ok(Atom != 0, "AddAtomW failed: %lu\n", GetLastError());
    if (Atom != 0)
        DeleteAtom(Atom);

    FreeLibrary(hModule);
}

START_TEST(Nt6ActCtx)
{
    Test_DefaultActCtxHasUnversionedClasses();
    Test_V6ManifestIsPreparedButNotActive();
    Test_ApiSetWithInTreeHost();
}
