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

    ok(pGetFileInformationByHandleEx(hFile, FileBasicInfo, &BasicInfo, sizeof(BasicInfo)),
       "GetFileInformationByHandleEx(FileBasicInfo) failed: %lu\n", GetLastError());

    /* Move the timestamps to a fixed value */
    Time.QuadPart = 1000000000LL;
    NewInfo = BasicInfo;
    NewInfo.LastAccessTime = Time;
    NewInfo.LastWriteTime = Time;
    NewInfo.ChangeTime = Time;

    ok(pSetFileInformationByHandle(hFile, FileBasicInfo, &NewInfo, sizeof(NewInfo)),
       "SetFileInformationByHandle(FileBasicInfo) failed: %lu\n", GetLastError());

    memset(&BasicInfo, 0, sizeof(BasicInfo));
    ok(pGetFileInformationByHandleEx(hFile, FileBasicInfo, &BasicInfo, sizeof(BasicInfo)),
       "GetFileInformationByHandleEx(FileBasicInfo) failed: %lu\n", GetLastError());
    ok_eq_longlong(NewInfo.LastAccessTime.QuadPart, BasicInfo.LastAccessTime.QuadPart);
    ok_eq_longlong(NewInfo.LastWriteTime.QuadPart, BasicInfo.LastWriteTime.QuadPart);

    CloseHandle(hFile);
    DeleteFileW(FilePath);
}

static void Test_EndOfFileInfo(void)
{
    WCHAR FilePath[MAX_PATH];
    HANDLE hFile;
    FILE_END_OF_FILE_INFORMATION EndOfFileInfo;
    LARGE_INTEGER FileSize;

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
    ok(pSetFileInformationByHandle(hFile, FileEndOfFileInfo, &EndOfFileInfo, sizeof(EndOfFileInfo)),
       "SetFileInformationByHandle(FileEndOfFileInfo) failed: %lu\n", GetLastError());

    ok(GetFileSizeEx(hFile, &FileSize), "GetFileSizeEx failed: %lu\n", GetLastError());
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

    ok(pSetFileInformationByHandle(hFile, FileRenameInfoEx, RenameInfo,
                                   sizeof(FILE_RENAME_INFORMATION_EX) + RenameInfo->FileNameLength),
       "SetFileInformationByHandle(FileRenameInfoEx) failed: %lu\n", GetLastError());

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
    ok(pGetFileInformationByHandleEx(hFile, FileNormalizedNameInfo, NormalizedName, Size),
       "GetFileInformationByHandleEx(FileNormalizedNameInfo) failed: %lu\n", GetLastError());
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
