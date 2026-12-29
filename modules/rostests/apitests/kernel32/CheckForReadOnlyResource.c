/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for CheckForReadOnlyResource and WerpNotify* APIs
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "precomp.h"

/*
 * These APIs are only exported by the NT 6.0 export set of kernel32, so they
 * are resolved dynamically.
 */
typedef LONG(WINAPI *FN_CheckForReadOnlyResource)(PVOID);
typedef DWORD(WINAPI *FN_WerpNotifyLoadStringResource)(PVOID, ULONG, ULONG, ULONG);
typedef DWORD(WINAPI *FN_WerpNotifyLoadStringResourceEx)(PVOID, ULONG, ULONG, ULONG, ULONG);
typedef DWORD(WINAPI *FN_WerpNotifyUseStringResource)(PVOID, ULONG, ULONG, ULONG);

static FN_CheckForReadOnlyResource pCheckForReadOnlyResource;
static FN_WerpNotifyLoadStringResource pWerpNotifyLoadStringResource;
static FN_WerpNotifyLoadStringResourceEx pWerpNotifyLoadStringResourceEx;
static FN_WerpNotifyUseStringResource pWerpNotifyUseStringResource;

static void Test_CheckForReadOnlyResource(void)
{
    HMODULE hKernel32;
    LONG ret;

    hKernel32 = GetModuleHandleW(L"kernel32");
    ok(hKernel32 != NULL, "GetModuleHandleW(kernel32) failed\n");
    if (hKernel32 == NULL)
        return;

    pCheckForReadOnlyResource = (FN_CheckForReadOnlyResource)
        GetProcAddress(hKernel32, "CheckForReadOnlyResource");
    ok(pCheckForReadOnlyResource != NULL,
       "CheckForReadOnlyResource not exported by kernel32\n");
    if (pCheckForReadOnlyResource == NULL)
        return;

    /* Calling with NULL should not crash and should return a valid disposition */
    ret = pCheckForReadOnlyResource(NULL);
    ok(ret == EXCEPTION_CONTINUE_SEARCH ||
           ret == EXCEPTION_CONTINUE_EXECUTION,
       "CheckForReadOnlyResource(NULL) returned %ld, expected "
       "EXCEPTION_CONTINUE_SEARCH or EXCEPTION_CONTINUE_EXECUTION\n", ret);
}

static void Test_WerpNotifyLoadStringResource(void)
{
    HMODULE hKernel32;

    hKernel32 = GetModuleHandleW(L"kernel32");
    ok(hKernel32 != NULL, "GetModuleHandleW(kernel32) failed\n");
    if (hKernel32 == NULL)
        return;

    pWerpNotifyLoadStringResource = (FN_WerpNotifyLoadStringResource)
        GetProcAddress(hKernel32, "WerpNotifyLoadStringResource");
    ok(pWerpNotifyLoadStringResource != NULL,
       "WerpNotifyLoadStringResource not exported by kernel32\n");
    if (pWerpNotifyLoadStringResource == NULL)
        return;

    /* WER is not implemented, so this is a no-op that returns success */
    ok(pWerpNotifyLoadStringResource(NULL, 0, 0, 0) == ERROR_SUCCESS,
       "WerpNotifyLoadStringResource should return ERROR_SUCCESS\n");
}

static void Test_WerpNotifyLoadStringResourceEx(void)
{
    HMODULE hKernel32;

    hKernel32 = GetModuleHandleW(L"kernel32");
    ok(hKernel32 != NULL, "GetModuleHandleW(kernel32) failed\n");
    if (hKernel32 == NULL)
        return;

    pWerpNotifyLoadStringResourceEx = (FN_WerpNotifyLoadStringResourceEx)
        GetProcAddress(hKernel32, "WerpNotifyLoadStringResourceEx");
    ok(pWerpNotifyLoadStringResourceEx != NULL,
       "WerpNotifyLoadStringResourceEx not exported by kernel32\n");
    if (pWerpNotifyLoadStringResourceEx == NULL)
        return;

    ok(pWerpNotifyLoadStringResourceEx(NULL, 0, 0, 0, 0) == ERROR_SUCCESS,
       "WerpNotifyLoadStringResourceEx should return ERROR_SUCCESS\n");
}

static void Test_WerpNotifyUseStringResource(void)
{
    HMODULE hKernel32;

    hKernel32 = GetModuleHandleW(L"kernel32");
    ok(hKernel32 != NULL, "GetModuleHandleW(kernel32) failed\n");
    if (hKernel32 == NULL)
        return;

    pWerpNotifyUseStringResource = (FN_WerpNotifyUseStringResource)
        GetProcAddress(hKernel32, "WerpNotifyUseStringResource");
    ok(pWerpNotifyUseStringResource != NULL,
       "WerpNotifyUseStringResource not exported by kernel32\n");
    if (pWerpNotifyUseStringResource == NULL)
        return;

    ok(pWerpNotifyUseStringResource(NULL, 0, 0, 0) == ERROR_SUCCESS,
       "WerpNotifyUseStringResource should return ERROR_SUCCESS\n");
}

START_TEST(CheckForReadOnlyResource)
{
    Test_CheckForReadOnlyResource();
    Test_WerpNotifyLoadStringResource();
    Test_WerpNotifyLoadStringResourceEx();
    Test_WerpNotifyUseStringResource();
}
