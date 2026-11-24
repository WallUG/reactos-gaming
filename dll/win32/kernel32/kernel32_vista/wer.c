/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6.1+ WER runtime exception module registration
 */

#include "k32_win8.h"

typedef struct _WER_RUNTIME_EXCEPTION_MODULE
{
    PWSTR DllPath;
    PVOID Context;
} WER_RUNTIME_EXCEPTION_MODULE;

static WER_RUNTIME_EXCEPTION_MODULE BasepWerModules[WER_MAX_REGISTERED_RUNTIME_EXCEPTION_MODULES];
static SRWLOCK BasepWerLock = SRWLOCK_INIT;

static
INT
BasepWerFind(
    _In_ PCWSTR DllPath,
    _In_ PVOID Context)
{
    INT i;

    for (i = 0; i < WER_MAX_REGISTERED_RUNTIME_EXCEPTION_MODULES; i++)
    {
        if (BasepWerModules[i].DllPath &&
            BasepWerModules[i].Context == Context &&
            _wcsicmp(BasepWerModules[i].DllPath, DllPath) == 0)
        {
            return i;
        }
    }
    return -1;
}

HRESULT
WINAPI
WerRegisterRuntimeExceptionModule(
    _In_ PCWSTR pwszOutOfProcessCallbackDll,
    _In_ PVOID pContext)
{
    SIZE_T Length;
    PWSTR Copy;
    INT i;
    HRESULT hr;

    if (!pwszOutOfProcessCallbackDll || !pwszOutOfProcessCallbackDll[0])
        return E_INVALIDARG;

    Length = (wcslen(pwszOutOfProcessCallbackDll) + 1) * sizeof(WCHAR);
    if (Length > MAX_PATH * sizeof(WCHAR))
        return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);

    AcquireSRWLockExclusive(&BasepWerLock);

    if (BasepWerFind(pwszOutOfProcessCallbackDll, pContext) >= 0)
    {
        hr = HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
        goto Quit;
    }

    for (i = 0; i < WER_MAX_REGISTERED_RUNTIME_EXCEPTION_MODULES; i++)
    {
        if (!BasepWerModules[i].DllPath)
            break;
    }
    if (i == WER_MAX_REGISTERED_RUNTIME_EXCEPTION_MODULES)
    {
        hr = HRESULT_FROM_WIN32(ERROR_PARAMETER_QUOTA_EXCEEDED);
        goto Quit;
    }

    Copy = RtlAllocateHeap(RtlGetProcessHeap(), 0, Length);
    if (!Copy)
    {
        hr = E_OUTOFMEMORY;
        goto Quit;
    }
    RtlCopyMemory(Copy, pwszOutOfProcessCallbackDll, Length);

    BasepWerModules[i].DllPath = Copy;
    BasepWerModules[i].Context = pContext;
    hr = S_OK;

Quit:
    ReleaseSRWLockExclusive(&BasepWerLock);
    return hr;
}

HRESULT
WINAPI
WerUnregisterRuntimeExceptionModule(
    _In_ PCWSTR pwszOutOfProcessCallbackDll,
    _In_ PVOID pContext)
{
    INT i;
    HRESULT hr;

    if (!pwszOutOfProcessCallbackDll || !pwszOutOfProcessCallbackDll[0])
        return E_INVALIDARG;

    AcquireSRWLockExclusive(&BasepWerLock);

    i = BasepWerFind(pwszOutOfProcessCallbackDll, pContext);
    if (i < 0)
    {
        hr = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    }
    else
    {
        RtlFreeHeap(RtlGetProcessHeap(), 0, BasepWerModules[i].DllPath);
        BasepWerModules[i].DllPath = NULL;
        BasepWerModules[i].Context = NULL;
        hr = S_OK;
    }

    ReleaseSRWLockExclusive(&BasepWerLock);
    return hr;
}
