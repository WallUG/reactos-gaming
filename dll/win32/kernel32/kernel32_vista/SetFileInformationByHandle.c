/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Implementation of SetFileInformationByHandle
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "k32_vista.h"
#include "fileinfo.h"

#define NDEBUG
#include <debug.h>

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
    FILE_RENAME_INFORMATION *RenameInfo;
    FILE_RENAME_INFORMATION_EX *RenameInfoEx;

    switch (FileInformationClass)
    {
        case FileBasicInfo:
            InformationClass = FileBasicInformation;
            break;

        case FileRenameInfo:
        {
            /* The caller provides a DOS path, the kernel expects an NT path */
            if (dwBufferSize < FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName))
            {
                SetLastError(ERROR_INVALID_PARAMETER);
                return FALSE;
            }

            RenameInfo = (FILE_RENAME_INFORMATION *)lpFileInformation;
            if (!Nt6FileRenameInfoIsValid(RenameInfo, dwBufferSize))
            {
                SetLastError(ERROR_INVALID_PARAMETER);
                return FALSE;
            }

            return Nt6RenameFileByHandle(hFile, RenameInfo->FileName,
                                         RenameInfo->FileNameLength,
                                         RenameInfo->ReplaceIfExists,
                                         RenameInfo->RootDirectory);
        }

        case FileRenameInfoEx:
        {
            /* The Ex variant only adds the flags in front of the same layout */
            if (dwBufferSize < FIELD_OFFSET(FILE_RENAME_INFORMATION_EX, FileName))
            {
                SetLastError(ERROR_INVALID_PARAMETER);
                return FALSE;
            }

            RenameInfoEx = (FILE_RENAME_INFORMATION_EX *)lpFileInformation;
            if (!Nt6FileRenameInfoIsValid((FILE_RENAME_INFORMATION *)RenameInfoEx,
                                          dwBufferSize))
            {
                SetLastError(ERROR_INVALID_PARAMETER);
                return FALSE;
            }

            return Nt6RenameFileByHandle(hFile, RenameInfoEx->FileName,
                                         RenameInfoEx->FileNameLength,
                                         (RenameInfoEx->Flags & FILE_RENAME_FLAG_REPLACE_IF_EXISTS) ?
                                             TRUE : FALSE,
                                         RenameInfoEx->RootDirectory);
        }

        case FileNameInfo:
            /* A FILE_NAME_INFO is not a FILE_RENAME_INFORMATION: the name is
             * at a different offset and there is no root directory, so it
             * cannot be forwarded as it is. */
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;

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
