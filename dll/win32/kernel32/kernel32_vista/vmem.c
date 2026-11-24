/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6.2+ virtual memory APIs
 */

#include "k32_win8.h"

DWORD
WINAPI
DiscardVirtualMemory(
    _Inout_updates_(Size) PVOID VirtualAddress,
    _In_ SIZE_T Size)
{
    PVOID BaseAddress = VirtualAddress;
    SIZE_T RegionSize = Size;
    NTSTATUS Status;

    Status = NtAllocateVirtualMemory(NtCurrentProcess(),
                                     &BaseAddress,
                                     0,
                                     &RegionSize,
                                     MEM_RESET,
                                     PAGE_NOACCESS);
    return RtlNtStatusToDosError(Status);
}

BOOL
WINAPI
PrefetchVirtualMemory(
    _In_ HANDLE hProcess,
    _In_ ULONG_PTR NumberOfEntries,
    _In_reads_(NumberOfEntries) PWIN32_MEMORY_RANGE_ENTRY VirtualAddresses,
    _In_ ULONG Flags)
{
    MEMORY_BASIC_INFORMATION MemInfo;
    ULONG_PTR i;
    NTSTATUS Status;

    if (Flags != 0 || NumberOfEntries == 0 || !VirtualAddresses)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    for (i = 0; i < NumberOfEntries; i++)
    {
        Status = NtQueryVirtualMemory(hProcess,
                                      VirtualAddresses[i].VirtualAddress,
                                      MemoryBasicInformation,
                                      &MemInfo,
                                      sizeof(MemInfo),
                                      NULL);
        if (!NT_SUCCESS(Status))
        {
            BaseSetLastNTError(Status);
            return FALSE;
        }
    }

    return TRUE;
}
