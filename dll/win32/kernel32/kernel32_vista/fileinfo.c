/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Shared helpers for the file information by handle APIs
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "fileinfo.h"

#define NDEBUG
#include <debug.h>

BOOL
Nt6FileRenameInfoIsValid(
    _In_ PFILE_RENAME_INFORMATION RenameInfo,
    _In_ DWORD BufferSize)
{
    ULONG AvailableBytes;

    if (RenameInfo == NULL)
        return FALSE;

    if (BufferSize < FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName))
        return FALSE;

    AvailableBytes = BufferSize - FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName);
    if (RenameInfo->FileNameLength == 0 ||
        (RenameInfo->FileNameLength & (sizeof(WCHAR) - 1)) != 0 ||
        RenameInfo->FileNameLength > AvailableBytes)
        return FALSE;

    return TRUE;
}

BOOL
Nt6RenameFileByHandle(
    _In_ HANDLE hFile,
    _In_reads_bytes_(DosPathLength) PCWSTR DosPath,
    _In_ ULONG DosPathLength,
    _In_ BOOLEAN ReplaceIfExists,
    _In_opt_ HANDLE RootDirectory)
{
    NTSTATUS Status;
    IO_STATUS_BLOCK IoStatusBlock;
    UNICODE_STRING NtName;
    PWSTR DosPathCopy;
    PBYTE Buffer;
    PFILE_RENAME_INFORMATION RenameInfo;
    ULONG BufferSize;
    BOOL Success = FALSE;

    DosPathCopy = RtlAllocateHeap(RtlGetProcessHeap(), 0, DosPathLength + sizeof(WCHAR));
    if (DosPathCopy == NULL)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    RtlCopyMemory(DosPathCopy, DosPath, DosPathLength);
    DosPathCopy[DosPathLength / sizeof(WCHAR)] = UNICODE_NULL;

    Status = RtlDosPathNameToNtPathName_U_WithStatus(DosPathCopy, &NtName, NULL, NULL);
    RtlFreeHeap(RtlGetProcessHeap(), 0, DosPathCopy);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    BufferSize = FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName) + NtName.Length;
    Buffer = RtlAllocateHeap(RtlGetProcessHeap(), 0, BufferSize);
    if (Buffer == NULL)
    {
        RtlFreeUnicodeString(&NtName);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    RenameInfo = (PFILE_RENAME_INFORMATION)Buffer;
    RenameInfo->ReplaceIfExists = ReplaceIfExists;
    RenameInfo->RootDirectory = RootDirectory;
    RenameInfo->FileNameLength = NtName.Length;
    RtlCopyMemory(RenameInfo->FileName, NtName.Buffer, NtName.Length);

    Status = NtSetInformationFile(hFile, &IoStatusBlock, Buffer, BufferSize,
                                  FileRenameInformation);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
    }
    else
    {
        Success = TRUE;
    }

    RtlFreeHeap(RtlGetProcessHeap(), 0, Buffer);
    RtlFreeUnicodeString(&NtName);

    return Success;
}
