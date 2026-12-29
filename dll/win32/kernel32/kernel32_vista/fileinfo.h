/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Shared helpers for the file information by handle APIs
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#pragma once

#include "k32_vista.h"

/*
 * The NDK of this tree targets NT 5.2 and does not declare the file
 * information classes that were added later. These two are the ones the
 * Vista era file information APIs need.
 */
#define FILE_RENAME_FLAG_REPLACE_IF_EXISTS 0x00000001
#define FILE_RENAME_FLAG_POSIX_SEMANTICS    0x00000002

typedef struct _FILE_RENAME_INFORMATION_EX
{
    ULONG Flags;
    HANDLE RootDirectory;
    ULONG FileNameLength;
    WCHAR FileName[1];
} FILE_RENAME_INFORMATION_EX, *PFILE_RENAME_INFORMATION_EX;

typedef struct _FILE_NORMALIZED_NAME_INFORMATION
{
    ULONG FileNameLength;
    WCHAR FileName[1];
} FILE_NORMALIZED_NAME_INFORMATION, *PFILE_NORMALIZED_NAME_INFORMATION;

/*
 * Checks that the name of a FILE_RENAME_INFORMATION fits in the buffer that
 * the caller gave. The name is a counted string, so a copy that is null
 * terminated is built for the conversion.
 */
BOOL
Nt6FileRenameInfoIsValid(
    _In_ PFILE_RENAME_INFORMATION RenameInfo,
    _In_ DWORD BufferSize);

/*
 * Renames a file through NtSetInformationFile. The Win32 API takes a DOS path
 * while the kernel expects an NT path, so the path is converted and the
 * FILE_RENAME_INFORMATION is rebuilt.
 */
BOOL
Nt6RenameFileByHandle(
    _In_ HANDLE hFile,
    _In_reads_bytes_(DosPathLength) PCWSTR DosPath,
    _In_ ULONG DosPathLength,
    _In_ BOOLEAN ReplaceIfExists,
    _In_opt_ HANDLE RootDirectory);
