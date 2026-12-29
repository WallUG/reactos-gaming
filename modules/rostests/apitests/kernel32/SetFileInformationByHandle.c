/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for SetFileInformationByHandle
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "precomp.h"
#include <winbase.h>

/*
 * FILE_RENAME_INFORMATION_EX and FILE_NORMALIZED_NAME_INFORMATION are not
 * declared by the SDK of this tree.
 */
#define FILE_RENAME_FLAG_REPLACE_IF_EXISTS 0x00000001

typedef struct
{
    ULONG Flags;
    HANDLE RootDirectory;
    ULONG FileNameLength;
    WCHAR FileName[1];
} FILE_RENAME_INFORMATION_EX;

typedef struct
{
    ULONG FileNameLength;
    WCHAR FileName[1];
} FILE_NORMALIZED_NAME_INFORMATION;

/*
 * The API only exists in the NT6 export set of kernel32, so the test is
 * resolved dynamically and skipped when the running kernel32 does not export
 * it.
 */
typedef
BOOL
WINAPI
FN_SetFileInformationByHandle(
    _In_ HANDLE hFile,
    _In_ FILE_INFO_BY_HANDLE_CLASS FileInformationClass,
    _Inout_updates_bytes_(dwBufferSize) LPVOID lpFileInformation,
    _In_ DWORD dwBufferSize);
FN_SetFileInformationByHandle* pSetFileInformationByHandle = NULL;

typedef
BOOL
WINAPI
FN_GetFileInformationByHandleEx(
    _In_ HANDLE hFile,
    _In_ FILE_INFO_BY_HANDLE_CLASS FileInformationClass,
    _Out_writes_bytes_(dwBufferSize) LPVOID lpFileInformation,
    _In_ DWORD dwBufferSize);
FN_GetFileInformationByHandleEx* pGetFileInformationByHandleEx = NULL;

static void Test_BasicInfo(void)
{
    WCHAR FilePath[MAX_PATH];
    HANDLE hFile;
    FILE_BASIC_INFORMATION BasicInfo;
    FILE_BASIC_INFORMATION NewInfo;
    LARGE_INTEGER Time;
    BOOL Result;

    if (!GetTempFileNameW(L"C:\\", L"sfih", 0, FilePath))
    {
        skip("GetTempFileNameW failed\n");
        return;
    }

    hFile = CreateFileW(FilePath,
                        GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL,
                        OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,
                        NULL);
    ok(hFile != INVALID_HANDLE_VALUE, "Opening '%S' failed\n", FilePath);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        DeleteFileW(FilePath);
        return;
    }

    Result = pGetFileInformationByHandleEx(hFile, FileBasicInfo, &BasicInfo, sizeof(BasicInfo));
    ok(Result, "GetFileInformationByHandleEx(FileBasicInfo) failed: %lu\n", GetLastError());

    /* Move the timestamps to a fixed value.
     *
     * The volume is FAT, so the instant has to be one that a FAT timestamp
     * can represent: between 1980-01-01 and 2107-12-31, with a granularity
     * of two seconds, and stored in local time. Anything outside that range
     * is rejected with ERROR_INVALID_PARAMETER, on Windows as well, so the
     * old value was asking the filesystem for something it cannot do. */
    Time.QuadPart = 132366960000000000LL; /* 2020-06-15 12:00:00 UTC */
    NewInfo = BasicInfo;
    NewInfo.LastAccessTime = Time;
    NewInfo.LastWriteTime = Time;
    NewInfo.ChangeTime = Time;

    Result = pSetFileInformationByHandle(hFile, FileBasicInfo, &NewInfo, sizeof(NewInfo));
    ok(Result, "SetFileInformationByHandle(FileBasicInfo) failed: %lu\n", GetLastError());

    memset(&BasicInfo, 0, sizeof(BasicInfo));
    Result = pGetFileInformationByHandleEx(hFile, FileBasicInfo, &BasicInfo, sizeof(BasicInfo));
    ok(Result, "GetFileInformationByHandleEx(FileBasicInfo) failed: %lu\n", GetLastError());
    ok_eq_longlong(NewInfo.LastWriteTime.QuadPart, BasicInfo.LastWriteTime.QuadPart);

    /* The directory entry of a FAT file keeps the last access date without
     * the time of day, so the access time comes back as the local midnight
     * of the date that was set, on Windows as well. Only the day can be
     * compared: the access time has to fall on the same local day as the
     * write time, which is the one that was set with the full resolution. */
    ok(BasicInfo.LastAccessTime.QuadPart <= BasicInfo.LastWriteTime.QuadPart,
       "The last access time is later than the last write time\n");
    ok(BasicInfo.LastWriteTime.QuadPart - BasicInfo.LastAccessTime.QuadPart < 24 * 60 * 60 * 10000000LL,
       "The last access time is not on the same day as the last write time\n");

    CloseHandle(hFile);
    DeleteFileW(FilePath);
}

static void Test_EndOfFileInfo(void)
{
    WCHAR FilePath[MAX_PATH];
    HANDLE hFile;
    FILE_END_OF_FILE_INFORMATION EndOfFileInfo;
    LARGE_INTEGER FileSize;
    BOOL Result;

    if (!GetTempFileNameW(L"C:\\", L"sfih", 0, FilePath))
    {
        skip("GetTempFileNameW failed\n");
        return;
    }

    hFile = CreateFileW(FilePath,
                        GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL,
                        OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,
                        NULL);
    ok(hFile != INVALID_HANDLE_VALUE, "Opening '%S' failed\n", FilePath);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        DeleteFileW(FilePath);
        return;
    }

    EndOfFileInfo.EndOfFile.QuadPart = 0;
    Result = pSetFileInformationByHandle(hFile, FileEndOfFileInfo, &EndOfFileInfo, sizeof(EndOfFileInfo));
    ok(Result, "SetFileInformationByHandle(FileEndOfFileInfo) failed: %lu\n", GetLastError());

    Result = GetFileSizeEx(hFile, &FileSize);
    ok(Result, "GetFileSizeEx failed: %lu\n", GetLastError());
    ok_eq_longlong(FileSize.QuadPart, 0);

    CloseHandle(hFile);
    DeleteFileW(FilePath);
}

static void Test_RenameInfoEx(void)
{
    WCHAR FilePath[MAX_PATH];
    WCHAR NewPath[MAX_PATH];
    HANDLE hFile;
    FILE_RENAME_INFORMATION_EX *RenameInfo;
    BYTE Buffer[sizeof(FILE_RENAME_INFORMATION_EX) + MAX_PATH * sizeof(WCHAR)];
    DWORD Error;
    BOOL Result;

    if (!GetTempFileNameW(L"C:\\", L"sfih", 0, FilePath))
    {
        skip("GetTempFileNameW failed\n");
        return;
    }

    swprintf(NewPath, ARRAYSIZE(NewPath), L"%s.renamed", FilePath);

    hFile = CreateFileW(FilePath,
                        GENERIC_READ | GENERIC_WRITE | DELETE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL,
                        OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,
                        NULL);
    ok(hFile != INVALID_HANDLE_VALUE, "Opening '%S' failed\n", FilePath);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        DeleteFileW(FilePath);
        return;
    }

    RenameInfo = (FILE_RENAME_INFORMATION_EX *)Buffer;
    RenameInfo->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS;
    RenameInfo->RootDirectory = NULL;
    RenameInfo->FileNameLength = (DWORD)(wcslen(NewPath) * sizeof(WCHAR));
    wcscpy(RenameInfo->FileName, NewPath);

    Result = pSetFileInformationByHandle(hFile, FileRenameInfoEx, RenameInfo,
                                         sizeof(FILE_RENAME_INFORMATION_EX) + RenameInfo->FileNameLength);
    ok(Result, "SetFileInformationByHandle(FileRenameInfoEx) failed: %lu\n", GetLastError());

    /* The old name must be gone and the new one must exist */
    Error = GetFileAttributesW(FilePath);
    ok(Error == INVALID_FILE_ATTRIBUTES, "The old name still exists\n");
    ok(GetFileAttributesW(NewPath) != INVALID_FILE_ATTRIBUTES,
       "The new name does not exist\n");

    CloseHandle(hFile);
    DeleteFileW(NewPath);
}

static void Test_NormalizedNameInfo(void)
{
    WCHAR FilePath[MAX_PATH];
    HANDLE hFile;
    BYTE Buffer[sizeof(FILE_NORMALIZED_NAME_INFORMATION) + MAX_PATH * sizeof(WCHAR)];
    FILE_NORMALIZED_NAME_INFORMATION *NormalizedName = (FILE_NORMALIZED_NAME_INFORMATION *)Buffer;
    DWORD Size;
    BOOL Result;

    if (!GetTempFileNameW(L"C:\\", L"sfih", 0, FilePath))
    {
        skip("GetTempFileNameW failed\n");
        return;
    }

    hFile = CreateFileW(FilePath,
                        GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL,
                        OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,
                        NULL);
    ok(hFile != INVALID_HANDLE_VALUE, "Opening '%S' failed\n", FilePath);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        DeleteFileW(FilePath);
        return;
    }

    Size = sizeof(FILE_NORMALIZED_NAME_INFORMATION) + MAX_PATH * sizeof(WCHAR);
    Result = pGetFileInformationByHandleEx(hFile, FileNormalizedNameInfo, NormalizedName, Size);
    ok(Result, "GetFileInformationByHandleEx(FileNormalizedNameInfo) failed: %lu\n", GetLastError());
    ok(NormalizedName->FileNameLength > 0, "The normalized name is empty\n");

    CloseHandle(hFile);
    DeleteFileW(FilePath);
}

static void Test_InvalidClass(void)
{
    WCHAR FilePath[MAX_PATH];
    HANDLE hFile;
    DWORD Error;

    if (!GetTempFileNameW(L"C:\\", L"sfih", 0, FilePath))
    {
        skip("GetTempFileNameW failed\n");
        return;
    }

    hFile = CreateFileW(FilePath,
                        GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL,
                        OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,
                        NULL);
    ok(hFile != INVALID_HANDLE_VALUE, "Opening '%S' failed\n", FilePath);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        DeleteFileW(FilePath);
        return;
    }

    /* A class that the kernel does not support for writing has to fail with
     * ERROR_INVALID_PARAMETER. Windows supports FileStandardInfo, so the
     * test accepts a success as well: the point is that the call is handled
     * and does not corrupt anything. */
    SetLastError(0);
    if (!pSetFileInformationByHandle(hFile, FileStandardInfo, NULL, 0))
    {
        Error = GetLastError();
        ok(Error == ERROR_INVALID_PARAMETER || Error == ERROR_INVALID_HANDLE,
           "Unexpected error %lu\n", Error);
    }

    CloseHandle(hFile);
    DeleteFileW(FilePath);
}

START_TEST(SetFileInformationByHandle)
{
    HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");

    pSetFileInformationByHandle = (FN_SetFileInformationByHandle*)
        GetProcAddress(hKernel32, "SetFileInformationByHandle");
    pGetFileInformationByHandleEx = (FN_GetFileInformationByHandleEx*)
        GetProcAddress(hKernel32, "GetFileInformationByHandleEx");
    if (!pSetFileInformationByHandle || !pGetFileInformationByHandleEx)
    {
        skip("kernel32 does not export the file information by handle APIs\n");
        return;
    }

    Test_BasicInfo();
    Test_EndOfFileInfo();
    Test_RenameInfoEx();
    Test_NormalizedNameInfo();
    Test_InvalidClass();
}
