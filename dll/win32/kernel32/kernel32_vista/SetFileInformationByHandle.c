/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Implementation of SetFileInformationByHandle
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "k32_vista.h"

#define NDEBUG
#include <debug.h>

/*
 * The Win32 API takes a DOS path in the FILE_RENAME_INFORMATION, while the
 * kernel expects an NT path. The structure is rebuilt with the converted
 * name.
 */
static BOOL WINAPI
SetFileRenameInformation(HANDLE hFile, LPVOID lpFileInformation, DWORD dwBufferSize)
{
    FILE_RENAME_INFORMATION *RenameInfo = (FILE_RENAME_INFORMATION *)lpFileInformation;
    NTSTATUS Status;
    IO_STATUS_BLOCK IoStatusBlock;
    UNICODE_STRING NtName;
    PBYTE Buffer;
    PFILE_RENAME_INFORMATION NtRenameInfo;
    ULONG BufferSize;
    BOOLEAN Success = FALSE;

    if (dwBufferSize < sizeof(FILE_RENAME_INFORMATION) ||
        RenameInfo->FileNameLength > (dwBufferSize - FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName)) / sizeof(WCHAR))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Status = RtlDosPathNameToNtPathName_U_WithStatus(RenameInfo->FileName, &NtName, NULL, NULL);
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

    NtRenameInfo = (PFILE_RENAME_INFORMATION)Buffer;
    NtRenameInfo->ReplaceIfExists = RenameInfo->ReplaceIfExists;
    NtRenameInfo->RootDirectory = RenameInfo->RootDirectory;
    NtRenameInfo->FileNameLength = NtName.Length;
    RtlCopyMemory(NtRenameInfo->FileName, NtName.Buffer, NtName.Length);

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

/***********************************************************************
 *	SetFileInformationByHandle   (kernelbase.@)
 *
 *	Maps the Win32 FILE_INFO_BY_HANDLE_CLASS values to the NT
 *	FILE_INFORMATION_CLASS values and forwards the request to
 *	NtSetInformationFile.
 */
BOOL WINAPI DECLSPEC_HOTPATCH SetFileInformationByHandle(HANDLE hFile,
                                                          FILE_INFO_BY_HANDLE_CLASS FileInformationClass,
                                                          LPVOID lpFileInformation,
                                                          DWORD dwBufferSize)
{
    NTSTATUS Status;
    IO_STATUS_BLOCK IoStatusBlock;
    FILE_INFORMATION_CLASS InformationClass;

    switch (FileInformationClass)
    {
        case FileBasicInfo:
            InformationClass = FileBasicInformation;
            break;

        case FileNameInfo:
            /* A FILE_NAME_INFO is not a FILE_RENAME_INFORMATION: the name is
             * at a different offset and there is no root directory, so it
             * cannot be forwarded as it is. */
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;

        case FileRenameInfo:
            /* The caller provides a DOS path, the kernel expects an NT path */
            return SetFileRenameInformation(hFile, lpFileInformation, dwBufferSize);

        case FileDispositionInfo:
            InformationClass = FileDispositionInformation;
            break;

        case FileEndOfFileInfo:
            InformationClass = FileEndOfFileInformation;
            break;

        case FileAllocationInfo:
            InformationClass = FileAllocationInformation;
            break;

        case FileStandardInfo:
        case FileStreamInfo:
        case FileCompressionInfo:
        case FileIdInfo:
        case FileIoPriorityHintInfo:
        default:
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
    }

    Status = NtSetInformationFile(hFile, &IoStatusBlock, lpFileInformation,
                                  dwBufferSize, InformationClass);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}
