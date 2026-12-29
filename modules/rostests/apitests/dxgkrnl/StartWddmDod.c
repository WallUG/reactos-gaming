/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test that the RDDM display-only miniport service loads and runs
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <winsvc.h>
#include <strsafe.h>

#define WDDMDOD_SERVICE_NAME L"WddmDod"
#define WDDMDOD_STATE_TIMEOUT 15000

static
BOOL
WaitForServiceState(SC_HANDLE hService, DWORD ExpectedState, DWORD Timeout)
{
    SERVICE_STATUS_PROCESS ServiceStatus;
    DWORD dwBytesNeeded = 0;
    DWORD dwStarted = GetTickCount();

    for (;;)
    {
        if (QueryServiceStatusEx(hService,
                                 SC_STATUS_PROCESS_INFO,
                                 (LPBYTE)&ServiceStatus,
                                 sizeof(ServiceStatus),
                                 &dwBytesNeeded))
        {
            if (ServiceStatus.dwCurrentState == ExpectedState)
                return TRUE;

            if (ServiceStatus.dwCurrentState == SERVICE_STOPPED)
                return FALSE;
        }

        if (GetTickCount() - dwStarted >= Timeout)
            return FALSE;

        Sleep(100);
    }
}

START_TEST(StartWddmDod)
{
    SC_HANDLE hScm;
    SC_HANDLE hService;
    SERVICE_STATUS_PROCESS ServiceStatus;
    DWORD dwBytesNeeded = 0;
    DWORD dwError;
    WCHAR wszDriverPath[MAX_PATH];

    hScm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    ok(hScm != NULL, "OpenSCManagerW failed with error %lu\n", GetLastError());
    if (!hScm)
        return;

    hService = OpenServiceW(hScm,
                            WDDMDOD_SERVICE_NAME,
                            SERVICE_START | SERVICE_QUERY_STATUS);
    ok(hService != NULL,
       "OpenServiceW(%ls) failed with error %lu\n",
       WDDMDOD_SERVICE_NAME,
       GetLastError());
    if (!hService)
    {
        CloseServiceHandle(hScm);
        return;
    }

    SetLastError(ERROR_SUCCESS);
    if (!StartServiceW(hService, 0, NULL))
    {
        dwError = GetLastError();
        ok(dwError == ERROR_SERVICE_ALREADY_RUNNING,
           "StartServiceW(%ls) failed with error %lu\n",
           WDDMDOD_SERVICE_NAME,
           dwError);
    }

    /* The driver only reaches RUNNING if it registered with dxgkrnl: the
       DriverEntry returns the status of DxgkInitializeDisplayOnlyDriver. */
    ok(WaitForServiceState(hService, SERVICE_RUNNING, WDDMDOD_STATE_TIMEOUT),
       "The %ls service did not reach the RUNNING state\n",
       WDDMDOD_SERVICE_NAME);

    if (QueryServiceStatusEx(hService,
                             SC_STATUS_PROCESS_INFO,
                             (LPBYTE)&ServiceStatus,
                             sizeof(ServiceStatus),
                             &dwBytesNeeded))
    {
        ok(ServiceStatus.dwCurrentState == SERVICE_RUNNING,
           "The %ls service is in state %lu, expected %lu\n",
           WDDMDOD_SERVICE_NAME,
           ServiceStatus.dwCurrentState,
           (DWORD)SERVICE_RUNNING);
    }
    else
    {
        ok(FALSE,
           "QueryServiceStatusEx(%ls) failed with error %lu\n",
           WDDMDOD_SERVICE_NAME,
           GetLastError());
    }

    if (GetWindowsDirectoryW(wszDriverPath, MAX_PATH))
    {
        if (SUCCEEDED(StringCbCatW(wszDriverPath, MAX_PATH,
                                   L"\\system32\\drivers\\wddm_dod.sys")))
        {
            ok(GetFileAttributesW(wszDriverPath) != INVALID_FILE_ATTRIBUTES,
               "The driver file %ls is missing\n",
               wszDriverPath);
        }
        else
        {
            ok(FALSE, "The driver path does not fit in MAX_PATH\n");
        }
    }
    else
    {
        ok(FALSE, "GetWindowsDirectoryW failed with error %lu\n", GetLastError());
    }

    CloseServiceHandle(hService);
    CloseServiceHandle(hScm);
}
