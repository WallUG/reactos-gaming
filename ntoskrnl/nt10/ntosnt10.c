/*
 * PROJECT:     ReactOS Gaming Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Routines newer than NT 6.0 that need the internals of the kernel
 * COPYRIGHT:   Copyright 2026 LiberNT and ReactOS contributors
 */

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#include "nt10int.h"

#define NDEBUG
#include <debug.h>

#define TAG_IO_FULL_DRIVER_PATH 'pDoI'

extern ULONG KeLargestCacheLine;

/* PRIVATE FUNCTIONS *********************************************************/

BOOLEAN
NTAPI
PopFxQueryPdo(
    _In_ PDEVICE_OBJECT Pdo,
    _Out_ PBOOLEAN Started)
{
    PDEVICE_NODE DeviceNode = IopGetDeviceNode(Pdo);

    if (!DeviceNode) return FALSE;

    *Started = (DeviceNode->State >= DeviceNodeStarted) &&
               (DeviceNode->State <= DeviceNodeEnumerateCompletion);
    return TRUE;
}

/* PUBLIC FUNCTIONS **********************************************************/

/* BasicDisplay only asks the video BIOS for its modes if there is one */
FIRMWARE_TYPE
NTAPI
ExGetFirmwareType(VOID)
{
    return ExpFirmwareType;
}

/* The caller frees the buffer of FullPath (WDK) */
NTSTATUS
NTAPI
IoQueryFullDriverPath(
    _In_ PDRIVER_OBJECT DriverObject,
    _Out_ PUNICODE_STRING FullPath)
{
    PLDR_DATA_TABLE_ENTRY Entry = DriverObject->DriverSection;
    PWCHAR Buffer;

    PAGED_CODE();

    if (!Entry) return STATUS_INVALID_PARAMETER;
    if (Entry->FullDllName.Length == 0) return STATUS_NOT_FOUND;

    Buffer = ExAllocatePoolWithTag(PagedPool,
                                   Entry->FullDllName.Length + sizeof(WCHAR),
                                   TAG_IO_FULL_DRIVER_PATH);
    if (!Buffer) return STATUS_INSUFFICIENT_RESOURCES;

    RtlCopyMemory(Buffer, Entry->FullDllName.Buffer, Entry->FullDllName.Length);
    Buffer[Entry->FullDllName.Length / sizeof(WCHAR)] = UNICODE_NULL;

    FullPath->Buffer = Buffer;
    FullPath->Length = Entry->FullDllName.Length;
    FullPath->MaximumLength = Entry->FullDllName.Length + sizeof(WCHAR);
    return STATUS_SUCCESS;
}

/* Writes the range back and drops it from every cache of the system */
VOID
FASTCALL
KeInvalidateRangeAllCaches(
    _In_ PVOID BaseAddress,
    _In_ ULONG Length)
{
    ULONG_PTR Address, EndAddress;
    ULONG CacheLineSize = KeLargestCacheLine ? KeLargestCacheLine : 64;
    int CpuInfo[4];

    if (Length == 0) return;

    /* Without CLFLUSH all there is is the whole cache */
    __cpuid(CpuInfo, 1);
    if (!(CpuInfo[3] & (1UL << 19)))
    {
        KeInvalidateAllCaches();
        return;
    }

    Address = (ULONG_PTR)BaseAddress & ~((ULONG_PTR)CacheLineSize - 1);
    EndAddress = (ULONG_PTR)BaseAddress + Length;

    KeMemoryBarrier();
    for (; Address < EndAddress; Address += CacheLineSize)
    {
        __asm__ __volatile__("clflush (%0)" : : "r"(Address) : "memory");
    }
    KeMemoryBarrier();
}

/* EOF */
