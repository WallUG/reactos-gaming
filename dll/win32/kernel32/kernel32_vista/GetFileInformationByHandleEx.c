
#include "k32_vista.h"
#include "fileinfo.h"

#include <ndk/rtlfuncs.h>
#include <ndk/iofuncs.h>

#define NDEBUG
#include <debug.h>

#undef FIXME
#define FIXME DPRINT1

/* Taken from Wine kernel32/file.c */

/***********************************************************************
 *	GetFileInformationByHandleEx   (kernelbase.@)
 */
BOOL WINAPI DECLSPEC_HOTPATCH GetFileInformationByHandleEx(HANDLE handle, FILE_INFO_BY_HANDLE_CLASS class,
    LPVOID info, DWORD size)
{
    NTSTATUS status;
    IO_STATUS_BLOCK io;

    switch (class)
    {
    case FileRemoteProtocolInfo:
    case FileStorageInfo:
    case FileDispositionInfoEx:
    case FileCaseSensitiveInfo:
        /* These need the matching NT file information classes, which the
         * kernel does not implement yet (Etapa 5). */
        FIXME("%p, %u, %p, %lu\n", handle, class, info, size);
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;

    case FileRenameInfoEx:
    {
        /* The Ex variant only adds the flags in front of the same layout */
        FILE_RENAME_INFORMATION_EX *RenameInfoEx = (FILE_RENAME_INFORMATION_EX *)info;

        if (!Nt6FileRenameInfoIsValid((FILE_RENAME_INFORMATION *)RenameInfoEx, size))
        {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }

        return Nt6RenameFileByHandle(handle, RenameInfoEx->FileName,
                                     RenameInfoEx->FileNameLength,
                                     (RenameInfoEx->Flags & FILE_RENAME_FLAG_REPLACE_IF_EXISTS) ?
                                         TRUE : FALSE,
                                     RenameInfoEx->RootDirectory);
    }

    case FileNormalizedNameInfo:
    {
        /* The normalized name is the NT path of the object */
        FILE_NORMALIZED_NAME_INFORMATION *NormalizedName = (FILE_NORMALIZED_NAME_INFORMATION *)info;
        PWSTR Buffer;
        DWORD Length;
        DWORD Required;

        if (size < FIELD_OFFSET(FILE_NORMALIZED_NAME_INFORMATION, FileName))
        {
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
            return FALSE;
        }

        /* The length that is needed is asked for first */
        Length = GetFinalPathNameByHandleW(handle, NULL, 0, VOLUME_NAME_NT);
        if (Length == 0)
            return FALSE;

        Required = FIELD_OFFSET(FILE_NORMALIZED_NAME_INFORMATION, FileName) +
                   Length * sizeof(WCHAR);
        if (Required > size)
        {
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
            return FALSE;
        }

        Buffer = RtlAllocateHeap(RtlGetProcessHeap(), 0, Length * sizeof(WCHAR));
        if (Buffer == NULL)
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }

        Length = GetFinalPathNameByHandleW(handle, Buffer, Length, VOLUME_NAME_NT);
        if (Length == 0)
        {
            RtlFreeHeap(RtlGetProcessHeap(), 0, Buffer);
            return FALSE;
        }

        NormalizedName->FileNameLength = Length * sizeof(WCHAR);
        RtlCopyMemory(NormalizedName->FileName, Buffer, Length * sizeof(WCHAR));

        RtlFreeHeap(RtlGetProcessHeap(), 0, Buffer);

        status = STATUS_SUCCESS;
        break;
    }

    case FileStreamInfo:
        status = NtQueryInformationFile(handle, &io, info, size, FileStreamInformation);
        break;

    case FileCompressionInfo:
        status = NtQueryInformationFile(handle, &io, info, size, FileCompressionInformation);
        break;

    case FileAlignmentInfo:
        status = NtQueryInformationFile(handle, &io, info, size, FileAlignmentInformation);
        break;

    case FileAttributeTagInfo:
        status = NtQueryInformationFile(handle, &io, info, size, FileAttributeTagInformation);
        break;

    case FileBasicInfo:
        status = NtQueryInformationFile(handle, &io, info, size, FileBasicInformation);
        break;

    case FileStandardInfo:
        status = NtQueryInformationFile(handle, &io, info, size, FileStandardInformation);
        break;

    case FileNameInfo:
        status = NtQueryInformationFile(handle, &io, info, size, FileNameInformation);
        break;

    case FileIdInfo:
        status = NtQueryInformationFile(handle, &io, info, size, FileIdInformation);
        break;

    case FileIdBothDirectoryRestartInfo:
    case FileIdBothDirectoryInfo:
        status = NtQueryDirectoryFile(handle, NULL, NULL, NULL, &io, info, size,
            FileIdBothDirectoryInformation, FALSE, NULL,
            (class == FileIdBothDirectoryRestartInfo));
        break;

    case FileFullDirectoryInfo:
    case FileFullDirectoryRestartInfo:
        status = NtQueryDirectoryFile(handle, NULL, NULL, NULL, &io, info, size,
            FileFullDirectoryInformation, FALSE, NULL,
            (class == FileFullDirectoryRestartInfo));
        break;

    case FileIdExtdDirectoryInfo:
    case FileIdExtdDirectoryRestartInfo:
        status = NtQueryDirectoryFile(handle, NULL, NULL, NULL, &io, info, size,
            FileIdExtdDirectoryInformation, FALSE, NULL,
            (class == FileIdExtdDirectoryRestartInfo));
        break;

    case FileRenameInfo:
    case FileDispositionInfo:
    case FileAllocationInfo:
    case FileIoPriorityHintInfo:
    case FileEndOfFileInfo:
    default:
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

#ifdef __REACTOS__
    if (!NT_SUCCESS(status))
    {
        SetLastError(RtlNtStatusToDosError(status));
        return FALSE;
    }

    return TRUE;
#else
    return set_ntstatus(status);
#endif
}
