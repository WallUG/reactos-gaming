/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6.1+ processor group count APIs
 */

#include "k32_win8.h"

static
DWORD
BasepGetProcessorCount(
    _In_ WORD GroupNumber)
{
    SYSTEM_BASIC_INFORMATION BasicInfo;
    NTSTATUS Status;

    if (GroupNumber != 0 && GroupNumber != ALL_PROCESSOR_GROUPS)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    Status = NtQuerySystemInformation(SystemBasicInformation,
                                      &BasicInfo,
                                      sizeof(BasicInfo),
                                      NULL);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return 0;
    }

    return (DWORD)(UCHAR)BasicInfo.NumberOfProcessors;
}

DWORD
WINAPI
GetActiveProcessorCount(
    _In_ WORD GroupNumber)
{
    return BasepGetProcessorCount(GroupNumber);
}

DWORD
WINAPI
GetMaximumProcessorCount(
    _In_ WORD GroupNumber)
{
    return BasepGetProcessorCount(GroupNumber);
}

WORD
WINAPI
GetMaximumProcessorGroupCount(VOID)
{
    return 1;
}

BOOL
WINAPI
GetThreadGroupAffinity(
    _In_ HANDLE hThread,
    _Out_ PGROUP_AFFINITY GroupAffinity)
{
    THREAD_BASIC_INFORMATION BasicInfo;
    NTSTATUS Status;

    Status = NtQueryInformationThread(hThread,
                                      ThreadBasicInformation,
                                      &BasicInfo,
                                      sizeof(BasicInfo),
                                      NULL);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }

    RtlZeroMemory(GroupAffinity, sizeof(*GroupAffinity));
    GroupAffinity->Mask = BasicInfo.AffinityMask;
    GroupAffinity->Group = 0;
    return TRUE;
}
