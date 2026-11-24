/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6.1+ power request APIs
 */

#include "k32_win8.h"

HANDLE
WINAPI
PowerCreateRequest(
    _In_ PREASON_CONTEXT Context)
{
    HANDLE Handle;
    NTSTATUS Status;

    if (!Context ||
        Context->Version != POWER_REQUEST_CONTEXT_VERSION ||
        (Context->Flags != POWER_REQUEST_CONTEXT_SIMPLE_STRING &&
         Context->Flags != POWER_REQUEST_CONTEXT_DETAILED_STRING))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }

    Status = NtCreateEvent(&Handle,
                           EVENT_ALL_ACCESS,
                           NULL,
                           NotificationEvent,
                           FALSE);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return INVALID_HANDLE_VALUE;
    }

    return Handle;
}

static
BOOL
BasepPowerRequestUpdate(
    _In_ HANDLE PowerRequest,
    _In_ POWER_REQUEST_TYPE RequestType,
    _In_ BOOLEAN Set)
{
    NTSTATUS Status;

    if (RequestType > PowerRequestExecutionRequired)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (Set)
        Status = NtSetEvent(PowerRequest, NULL);
    else
        Status = NtResetEvent(PowerRequest, NULL);

    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }

    return TRUE;
}

BOOL
WINAPI
PowerSetRequest(
    _In_ HANDLE PowerRequest,
    _In_ POWER_REQUEST_TYPE RequestType)
{
    return BasepPowerRequestUpdate(PowerRequest, RequestType, TRUE);
}

BOOL
WINAPI
PowerClearRequest(
    _In_ HANDLE PowerRequest,
    _In_ POWER_REQUEST_TYPE RequestType)
{
    return BasepPowerRequestUpdate(PowerRequest, RequestType, FALSE);
}
