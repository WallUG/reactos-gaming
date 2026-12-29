/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for the API set redirection
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>

/*
 * The API set redirection is only active for the processes that declare a
 * Windows 7 or newer compatibility version in their manifest, which is what
 * this test binary does (apiset.exe.manifest).
 *
 * The redirection has to resolve the API set to the module that hosts the
 * function, and the function has to be found there.
 */

static void Test_ApiSetAtoms(void)
{
    HMODULE hModule;

    /* api-ms-win-core-atoms-l1-1-0 is hosted by kernel32 */
    hModule = LoadLibraryW(L"api-ms-win-core-atoms-l1-1-0");
    ok(hModule != NULL, "LoadLibraryW(api-ms-win-core-atoms-l1-1-0) failed: %lu\n",
       GetLastError());
    if (hModule == NULL)
        return;

    ok(GetProcAddress(hModule, "AddAtomW") != NULL,
       "AddAtomW was not found in the redirected module\n");

    FreeLibrary(hModule);
}

static void Test_ApiSetFileTime(void)
{
    HMODULE hModule;

    /* api-ms-win-core-com-l1-1-0 is hosted by ole32 */
    hModule = LoadLibraryW(L"api-ms-win-core-com-l1-1-0");
    ok(hModule != NULL, "LoadLibraryW(api-ms-win-core-com-l1-1-0) failed: %lu\n",
       GetLastError());
    if (hModule == NULL)
        return;

    ok(GetProcAddress(hModule, "CoInitializeEx") != NULL,
       "CoInitializeEx was not found in the redirected module\n");

    FreeLibrary(hModule);
}

START_TEST(ApiSet)
{
    Test_ApiSetAtoms();
    Test_ApiSetFileTime();
}
