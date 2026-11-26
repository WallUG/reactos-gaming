/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Interrupt time queries and handle comparison
 */

#include "k32_vista.h"

static ULONGLONG
BasepReadInterruptTime(VOID)
{
    LARGE_INTEGER Time;

    do
    {
        Time.HighPart = SharedUserData->InterruptTime.High1Time;
        Time.LowPart = SharedUserData->InterruptTime.LowPart;
    } while (Time.HighPart != SharedUserData->InterruptTime.High2Time);

    return Time.QuadPart;
}

static ULONGLONG
BasepReadPreciseInterruptTime(VOID)
{
    LARGE_INTEGER Counter, Frequency;

    NtQueryPerformanceCounter(&Counter, &Frequency);
    if (Frequency.QuadPart <= 0)
        return BasepReadInterruptTime();

    return (ULONGLONG)(Counter.QuadPart / Frequency.QuadPart) * 10000000ULL +
           (ULONGLONG)(Counter.QuadPart % Frequency.QuadPart) * 10000000ULL / (ULONGLONG)Frequency.QuadPart;
}

VOID
WINAPI
QueryInterruptTime(
    _Out_ PULONGLONG lpInterruptTime)
{
    *lpInterruptTime = BasepReadInterruptTime();
}

VOID
WINAPI
QueryInterruptTimePrecise(
    _Out_ PULONGLONG lpInterruptTimePrecise)
{
    *lpInterruptTimePrecise = BasepReadPreciseInterruptTime();
}

BOOL
WINAPI
QueryUnbiasedInterruptTime(
    _Out_ PULONGLONG UnbiasedTime)
{
    if (!UnbiasedTime)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    *UnbiasedTime = BasepReadInterruptTime();
    return TRUE;
}

VOID
WINAPI
QueryUnbiasedInterruptTimePrecise(
    _Out_ PULONGLONG lpUnbiasedInterruptTimePrecise)
{
    *lpUnbiasedInterruptTimePrecise = BasepReadPreciseInterruptTime();
}

BOOL
WINAPI
CompareObjectHandles(
    _In_ HANDLE hFirstObjectHandle,
    _In_ HANDLE hSecondObjectHandle)
{
    NTSTATUS Status;

    Status = NtCompareObjects(hFirstObjectHandle, hSecondObjectHandle);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }
    return TRUE;
}

HANDLE
WINAPI
CreateRemoteThreadEx(
    _In_ HANDLE hProcess,
    _In_opt_ LPSECURITY_ATTRIBUTES lpThreadAttributes,
    _In_ SIZE_T dwStackSize,
    _In_ LPTHREAD_START_ROUTINE lpStartAddress,
    _In_opt_ LPVOID lpParameter,
    _In_ DWORD dwCreationFlags,
    _In_opt_ LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList,
    _Out_opt_ LPDWORD lpThreadId)
{
    UNREFERENCED_PARAMETER(lpAttributeList);
    return CreateRemoteThread(hProcess, lpThreadAttributes, dwStackSize, lpStartAddress,
                              lpParameter, dwCreationFlags, lpThreadId);
}
