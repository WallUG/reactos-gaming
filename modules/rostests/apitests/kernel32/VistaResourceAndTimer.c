/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for the Vista resource enumeration and timer APIs
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "precomp.h"
#include <winuser.h>

#define RESOURCE_ENUM_ANSI    1
#define RESOURCE_ENUM_UNICODE 2

typedef BOOL(CALLBACK *ENUMRESOURCENAMEPROCW)(HMODULE, LPCWSTR, LPWSTR, LONG_PTR);
typedef BOOL(CALLBACK *ENUMRESOURCENAMEPROCA)(HMODULE, LPCSTR, LPSTR, LONG_PTR);
typedef BOOL(CALLBACK *ENUMRESTYPEPROCW)(HMODULE, LPWSTR, LONG_PTR);
typedef BOOL(CALLBACK *ENUMRESLANGPROCW)(HMODULE, LPCWSTR, LPCWSTR, WORD, LONG_PTR);

/*
 * These APIs are only exported by the NT 6.0 export set of kernel32, so they
 * are resolved dynamically.
 */
typedef BOOL(WINAPI *FN_EnumResourceNamesExW)(HMODULE, LPCWSTR, LPCWSTR,
                                              ENUMRESOURCENAMEPROCW, LPARAM, DWORD, DWORD);
typedef BOOL(WINAPI *FN_EnumResourceTypesExW)(HMODULE, ENUMRESTYPEPROCW, LPARAM, DWORD, DWORD);
typedef BOOL(WINAPI *FN_EnumResourceLanguagesExW)(HMODULE, LPCWSTR, LPCWSTR,
                                                  ENUMRESLANGPROCW, LPARAM, DWORD, DWORD);
typedef HANDLE(WINAPI *FN_CreateWaitableTimerExW)(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);

static FN_EnumResourceNamesExW pEnumResourceNamesExW;
static FN_EnumResourceTypesExW pEnumResourceTypesExW;
static FN_EnumResourceLanguagesExW pEnumResourceLanguagesExW;
static FN_CreateWaitableTimerExW pCreateWaitableTimerExW;

static DWORD EnumResourceNamesCount;
static DWORD EnumResourceTypesCount;
static DWORD EnumResourceLanguagesCount;

static BOOL CALLBACK
CountResourceNames(HMODULE hModule, LPCWSTR lpType, LPWSTR lpName, LPARAM lParam)
{
    EnumResourceNamesCount++;
    return TRUE;
}

static BOOL CALLBACK
CountResourceTypes(HMODULE hModule, LPWSTR lpType, LPARAM lParam)
{
    EnumResourceTypesCount++;
    return TRUE;
}

static BOOL CALLBACK
CountResourceLanguages(HMODULE hModule, LPCWSTR lpType, LPCWSTR lpName,
                       WORD wLanguage, LPARAM lParam)
{
    EnumResourceLanguagesCount++;
    return TRUE;
}

static void Test_EnumResourceNamesEx(void)
{
    HMODULE hModule = GetModuleHandleW(NULL);

    EnumResourceNamesCount = 0;
    ok(pEnumResourceNamesExW(hModule, (LPCWSTR)(ULONG_PTR)RT_VERSION, NULL,
                              CountResourceNames, 0,
                              RESOURCE_ENUM_UNICODE, 0),
       "EnumResourceNamesExW failed: %lu\n", GetLastError());
    ok(EnumResourceNamesCount > 0, "No resource name was enumerated\n");

    /* The reserved flags have to be rejected */
    ok(!pEnumResourceNamesExW(hModule, (LPCWSTR)(ULONG_PTR)RT_VERSION, NULL,
                               CountResourceNames, 0,
                               RESOURCE_ENUM_UNICODE, 1),
       "EnumResourceNamesExW should fail with reserved flags\n");
}

static void Test_EnumResourceTypesEx(void)
{
    HMODULE hModule = GetModuleHandleW(NULL);

    EnumResourceTypesCount = 0;
    ok(pEnumResourceTypesExW(hModule, CountResourceTypes, 0,
                              RESOURCE_ENUM_UNICODE, 0),
       "EnumResourceTypesExW failed: %lu\n", GetLastError());
    ok(EnumResourceTypesCount > 0, "No resource type was enumerated\n");
}

static void Test_EnumResourceLanguagesEx(void)
{
    HMODULE hModule = GetModuleHandleW(NULL);

    EnumResourceLanguagesCount = 0;
    ok(pEnumResourceLanguagesExW(hModule, (LPCWSTR)(ULONG_PTR)RT_VERSION, NULL,
                                 CountResourceLanguages, 0,
                                 RESOURCE_ENUM_UNICODE, 0),
       "EnumResourceLanguagesExW failed: %lu\n", GetLastError());
}

static void Test_CreateWaitableTimerEx(void)
{
    HANDLE hTimer;

    hTimer = pCreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
    ok(hTimer != NULL, "CreateWaitableTimerExW failed: %lu\n", GetLastError());
    if (hTimer != NULL)
    {
        CloseHandle(hTimer);
    }

    /* The reserved flags have to be rejected */
    ok(pCreateWaitableTimerExW(NULL, NULL, 0x80000000, TIMER_ALL_ACCESS) == NULL,
       "CreateWaitableTimerExW should fail with invalid flags\n");
}

START_TEST(VistaResourceAndTimer)
{
    HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");

    pEnumResourceNamesExW = (FN_EnumResourceNamesExW)
        GetProcAddress(hKernel32, "EnumResourceNamesExW");
    pEnumResourceTypesExW = (FN_EnumResourceTypesExW)
        GetProcAddress(hKernel32, "EnumResourceTypesExW");
    pEnumResourceLanguagesExW = (FN_EnumResourceLanguagesExW)
        GetProcAddress(hKernel32, "EnumResourceLanguagesExW");
    pCreateWaitableTimerExW = (FN_CreateWaitableTimerExW)
        GetProcAddress(hKernel32, "CreateWaitableTimerExW");
    if (!pEnumResourceNamesExW || !pEnumResourceTypesExW ||
        !pEnumResourceLanguagesExW || !pCreateWaitableTimerExW)
    {
        skip("kernel32 does not export the Vista resource and timer APIs\n");
        return;
    }

    Test_EnumResourceNamesEx();
    Test_EnumResourceTypesEx();
    Test_EnumResourceLanguagesEx();
    Test_CreateWaitableTimerEx();
}
