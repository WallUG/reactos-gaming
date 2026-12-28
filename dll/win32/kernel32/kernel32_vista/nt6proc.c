/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     NT 6.0 data execution prevention, NUMA, WoW64 contexts, fail
 *              fast, restart registration and installed memory
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF (GetPhysicallyInstalledSystemMemory,
 *              GetProcessDEPPolicy, from LiberNT)
 */

#include "k32_vista.h"

#ifndef STATUS_FAIL_FAST_EXCEPTION
#define STATUS_FAIL_FAST_EXCEPTION ((NTSTATUS)0xC0000602L)
#endif
#define FAIL_FAST_GENERATE_EXCEPTION_ADDRESS 0x1

/* DATA EXECUTION PREVENTION **************************************************/

BOOL
WINAPI
GetProcessDEPPolicy(
    _In_ HANDLE hProcess,
    _Out_ LPDWORD lpFlags,
    _Out_ PBOOL lpPermanent)
{
    ULONG ExecuteFlags = 0;
    NTSTATUS Status;

    if (!lpFlags || !lpPermanent)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

#ifdef _WIN64
    /* Only for 32-bit processes */
    {
        ULONG_PTR Peb32 = 0;

        Status = NtQueryInformationProcess(hProcess, ProcessWow64Information, &Peb32, sizeof(Peb32), NULL);
        if (NT_SUCCESS(Status) && !Peb32)
            Status = STATUS_NOT_SUPPORTED;
        if (!NT_SUCCESS(Status))
        {
            BaseSetLastNTError(Status);
            return FALSE;
        }
    }
#endif

    Status = NtQueryInformationProcess(hProcess, ProcessExecuteFlags, &ExecuteFlags, sizeof(ExecuteFlags), NULL);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }

    *lpFlags = 0;
    if (!(ExecuteFlags & MEM_EXECUTE_OPTION_ENABLE))
    {
        *lpFlags |= PROCESS_DEP_ENABLE;
        if (ExecuteFlags & MEM_EXECUTE_OPTION_DISABLE_THUNK_EMULATION)
            *lpFlags |= PROCESS_DEP_DISABLE_ATL_THUNK_EMULATION;
    }
    *lpPermanent = (ExecuteFlags & MEM_EXECUTE_OPTION_PERMANENT) != 0;
    return TRUE;
}

DEP_SYSTEM_POLICY_TYPE
WINAPI
GetSystemDEPPolicy(VOID)
{
    return (DEP_SYSTEM_POLICY_TYPE)SharedUserData->NXSupportPolicy;
}

/* Missing in the winbase.h of this tree */
BOOL WINAPI GetNumaHighestNodeNumber(PULONG HighestNodeNumber);

/* NUMA ***********************************************************************/

/* The preferred node is a hint, which this kernel does not use. */
static
BOOL
BasepCheckNode(
    _In_ DWORD Node)
{
    ULONG HighestNode;

    if (Node == NUMA_NO_PREFERRED_NODE)
        return TRUE;
    if (!GetNumaHighestNodeNumber(&HighestNode))
        return FALSE;
    if (Node > HighestNode)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

LPVOID
WINAPI
VirtualAllocExNuma(
    _In_ HANDLE hProcess,
    _In_opt_ LPVOID lpAddress,
    _In_ SIZE_T dwSize,
    _In_ DWORD flAllocationType,
    _In_ DWORD flProtect,
    _In_ DWORD nndPreferred)
{
    return BasepCheckNode(nndPreferred) ?
           VirtualAllocEx(hProcess, lpAddress, dwSize, flAllocationType, flProtect) : NULL;
}

LPVOID
WINAPI
MapViewOfFileExNuma(
    _In_ HANDLE hFileMappingObject,
    _In_ DWORD dwDesiredAccess,
    _In_ DWORD dwFileOffsetHigh,
    _In_ DWORD dwFileOffsetLow,
    _In_ SIZE_T dwNumberOfBytesToMap,
    _In_opt_ LPVOID lpBaseAddress,
    _In_ DWORD nndPreferred)
{
    return BasepCheckNode(nndPreferred) ?
           MapViewOfFileEx(hFileMappingObject, dwDesiredAccess, dwFileOffsetHigh, dwFileOffsetLow,
                           dwNumberOfBytesToMap, lpBaseAddress) : NULL;
}

HANDLE
WINAPI
CreateFileMappingNumaW(
    _In_ HANDLE hFile,
    _In_opt_ LPSECURITY_ATTRIBUTES lpFileMappingAttributes,
    _In_ DWORD flProtect,
    _In_ DWORD dwMaximumSizeHigh,
    _In_ DWORD dwMaximumSizeLow,
    _In_opt_ LPCWSTR lpName,
    _In_ DWORD nndPreferred)
{
    return BasepCheckNode(nndPreferred) ?
           CreateFileMappingW(hFile, lpFileMappingAttributes, flProtect, dwMaximumSizeHigh, dwMaximumSizeLow,
                              lpName) : NULL;
}

HANDLE
WINAPI
CreateFileMappingNumaA(
    _In_ HANDLE hFile,
    _In_opt_ LPSECURITY_ATTRIBUTES lpFileMappingAttributes,
    _In_ DWORD flProtect,
    _In_ DWORD dwMaximumSizeHigh,
    _In_ DWORD dwMaximumSizeLow,
    _In_opt_ LPCSTR lpName,
    _In_ DWORD nndPreferred)
{
    return BasepCheckNode(nndPreferred) ?
           CreateFileMappingA(hFile, lpFileMappingAttributes, flProtect, dwMaximumSizeHigh, dwMaximumSizeLow,
                              lpName) : NULL;
}

BOOL
WINAPI
AllocateUserPhysicalPagesNuma(
    _In_ HANDLE hProcess,
    _Inout_ PULONG_PTR NumberOfPages,
    _Out_ PULONG_PTR PageArray,
    _In_ DWORD nndPreferred)
{
    return BasepCheckNode(nndPreferred) && AllocateUserPhysicalPages(hProcess, NumberOfPages, PageArray);
}

/* CONTEXTS OF WOW64 THREADS **************************************************/

#ifdef _WIN64
BOOL
WINAPI
Wow64GetThreadContext(
    _In_ HANDLE hThread,
    _Inout_ PWOW64_CONTEXT lpContext)
{
    NTSTATUS Status;

    Status = NtQueryInformationThread(hThread, ThreadWow64Context, lpContext, sizeof(*lpContext), NULL);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }
    return TRUE;
}

BOOL
WINAPI
Wow64SetThreadContext(
    _In_ HANDLE hThread,
    _In_ const WOW64_CONTEXT *lpContext)
{
    NTSTATUS Status;

    Status = NtSetInformationThread(hThread, ThreadWow64Context, (PVOID)lpContext, sizeof(*lpContext));
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }
    return TRUE;
}
#else
/* The contexts of WoW64 are the ones of i386 */
BOOL
WINAPI
Wow64GetThreadContext(
    _In_ HANDLE hThread,
    _Inout_ PWOW64_CONTEXT lpContext)
{
    return GetThreadContext(hThread, (LPCONTEXT)lpContext);
}

BOOL
WINAPI
Wow64SetThreadContext(
    _In_ HANDLE hThread,
    _In_ const WOW64_CONTEXT *lpContext)
{
    return SetThreadContext(hThread, (const CONTEXT *)lpContext);
}
#endif

DWORD
WINAPI
Wow64SuspendThread(
    _In_ HANDLE hThread)
{
    return SuspendThread(hThread);
}

/* PROCESS ********************************************************************/

VOID
WINAPI
RaiseFailFastException(
    _In_opt_ PEXCEPTION_RECORD pExceptionRecord,
    _In_opt_ PCONTEXT pContextRecord,
    _In_ DWORD dwFlags)
{
    EXCEPTION_RECORD ExceptionRecord;
    CONTEXT Context;

    if (!pContextRecord)
    {
        RtlCaptureContext(&Context);
        pContextRecord = &Context;
    }
    if (!pExceptionRecord)
    {
        RtlZeroMemory(&ExceptionRecord, sizeof(ExceptionRecord));
        ExceptionRecord.ExceptionCode = STATUS_FAIL_FAST_EXCEPTION;
        ExceptionRecord.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
        ExceptionRecord.ExceptionAddress = _ReturnAddress();
        pExceptionRecord = &ExceptionRecord;
    }
    else if (dwFlags & FAIL_FAST_GENERATE_EXCEPTION_ADDRESS)
    {
        ExceptionRecord = *pExceptionRecord;
        ExceptionRecord.ExceptionAddress = _ReturnAddress();
        pExceptionRecord = &ExceptionRecord;
    }

    /* As a second chance: no handler of the process runs */
    NtRaiseException(pExceptionRecord, pContextRecord, FALSE);
    NtTerminateProcess(NtCurrentProcess(), pExceptionRecord->ExceptionCode);
}

BOOL
WINAPI
SetStdHandleEx(
    _In_ DWORD nStdHandle,
    _In_ HANDLE hHandle,
    _Out_opt_ PHANDLE phPrevValue)
{
    PRTL_USER_PROCESS_PARAMETERS Parameters = NtCurrentPeb()->ProcessParameters;
    PHANDLE Handle;

    switch (nStdHandle)
    {
        case STD_INPUT_HANDLE:  Handle = &Parameters->StandardInput;  break;
        case STD_OUTPUT_HANDLE: Handle = &Parameters->StandardOutput; break;
        case STD_ERROR_HANDLE:  Handle = &Parameters->StandardError;  break;
        default:
            SetLastError(ERROR_INVALID_HANDLE);
            return FALSE;
    }

    if (phPrevValue)
        *phPrevValue = *Handle;
    *Handle = hHandle;
    return TRUE;
}

HRESULT
WINAPI
UnregisterApplicationRestart(VOID)
{
    /* RegisterApplicationRestart() does not keep anything */
    return S_OK;
}

HRESULT
WINAPI
UnregisterApplicationRecoveryCallback(VOID)
{
    return S_OK;
}

HRESULT
WINAPI
GetApplicationRestartSettings(
    _In_ HANDLE hProcess,
    _Out_opt_ PWSTR pwzCommandline,
    _Inout_ PDWORD pcchSize,
    _Out_opt_ PDWORD pdwFlags)
{
    UNREFERENCED_PARAMETER(hProcess);
    UNREFERENCED_PARAMETER(pwzCommandline);
    UNREFERENCED_PARAMETER(pdwFlags);

    /* No process is registered */
    if (!pcchSize)
        return E_INVALIDARG;
    return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}

/* INSTALLED MEMORY ***********************************************************/

/* The sum of the memory devices of the SMBIOS table */
BOOL
WINAPI
GetPhysicallyInstalledSystemMemory(
    _Out_ PULONGLONG TotalMemoryInKilobytes)
{
    PUCHAR Buffer, Entry, End, Strings;
    DWORD BufferSize, ReturnedSize, TableSize, ExtendedSize;
    ULONGLONG TotalMemory = 0;
    MEMORYSTATUSEX MemoryStatus;
    USHORT DeviceSize;
    BOOL Result = FALSE;

    if (!TotalMemoryInKilobytes)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    BufferSize = GetSystemFirmwareTable('RSMB', 0, NULL, 0);
    if (!BufferSize)
        return FALSE;
    Buffer = RtlAllocateHeap(RtlGetProcessHeap(), 0, BufferSize);
    if (!Buffer)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    ReturnedSize = GetSystemFirmwareTable('RSMB', 0, Buffer, BufferSize);
    if (ReturnedSize < 8 || ReturnedSize > BufferSize)
        goto Exit;
    RtlCopyMemory(&TableSize, Buffer + 4, sizeof(TableSize));
    if (TableSize > ReturnedSize - 8)
        goto Exit;

    Entry = Buffer + 8;
    End = Entry + TableSize;
    while (Entry < End)
    {
        if (End - Entry < 4 || Entry[1] < 4 || Entry[1] > End - Entry)
            goto Exit;
        Strings = Entry + Entry[1];
        while (End - Strings >= 2 && (Strings[0] || Strings[1]))
            ++Strings;
        if (End - Strings < 2)
            goto Exit;
        if (Entry[0] == 127)
            break;
        if (Entry[0] == 17 && Entry[1] >= 0x0e)
        {
            RtlCopyMemory(&DeviceSize, Entry + 0x0c, sizeof(DeviceSize));
            if (DeviceSize == 0xffff)
                goto Exit;
            if (DeviceSize == 0x7fff)
            {
                if (Entry[1] < 0x20)
                    goto Exit;
                RtlCopyMemory(&ExtendedSize, Entry + 0x1c, sizeof(ExtendedSize));
                TotalMemory += (ULONGLONG)(ExtendedSize & 0x7fffffff) * 1024;
            }
            else if (DeviceSize & 0x8000)
            {
                TotalMemory += DeviceSize & 0x7fff;
            }
            else
            {
                TotalMemory += (ULONGLONG)DeviceSize * 1024;
            }
        }
        Entry = Strings + 2;
    }

    MemoryStatus.dwLength = sizeof(MemoryStatus);
    if (GlobalMemoryStatusEx(&MemoryStatus) && TotalMemory >= MemoryStatus.ullTotalPhys / 1024)
    {
        *TotalMemoryInKilobytes = TotalMemory;
        Result = TRUE;
    }

Exit:
    RtlFreeHeap(RtlGetProcessHeap(), 0, Buffer);
    if (!Result)
        SetLastError(ERROR_INVALID_DATA);
    return Result;
}
