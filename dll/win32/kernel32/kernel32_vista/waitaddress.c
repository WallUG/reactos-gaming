/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6.2+ WaitOnAddress
 */

#include "k32_vista.h"

NTSTATUS
NTAPI
RtlWaitOnAddress(
    _In_ PVOID Address,
    _In_ PVOID CompareAddress,
    _In_ SIZE_T AddressSize,
    _In_opt_ PLARGE_INTEGER Timeout);

BOOL
WINAPI
WaitOnAddress(
    _In_ volatile VOID *Address,
    _In_ PVOID CompareAddress,
    _In_ SIZE_T AddressSize,
    _In_opt_ DWORD dwMilliseconds)
{
    LARGE_INTEGER Time;
    NTSTATUS Status;

    Time.QuadPart = -(LONGLONG)dwMilliseconds * 10000;
    Status = RtlWaitOnAddress((PVOID)Address,
                              CompareAddress,
                              AddressSize,
                              dwMilliseconds == INFINITE ? NULL : &Time);
    if (Status == STATUS_TIMEOUT)
    {
        SetLastError(ERROR_TIMEOUT);
        return FALSE;
    }
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }
    return TRUE;
}
