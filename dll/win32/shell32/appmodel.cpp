/*
 * PROJECT:     ReactOS Shell
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Application user model IDs and per-window property stores
 */

#include "precomp.h"
#include <propsys.h>

WINE_DEFAULT_DEBUG_CHANNEL(shell);

#define APPUSERMODEL_ID_MAX 128

static const WCHAR WindowPropertyStoreProp[] = L"ReactOS Gaming.Shell.WindowPropertyStore";
static CRITICAL_SECTION AppIdLock = { NULL, -1, 0, 0, 0, 0 };
static PWSTR ExplicitAppId;

typedef HRESULT (WINAPI *PFN_PS_CREATE_MEMORY_PROPERTY_STORE)(REFIID, void **);

static HRESULT
CreateMemoryPropertyStore(IPropertyStore **Store)
{
    static PFN_PS_CREATE_MEMORY_PROPERTY_STORE Create;
    HMODULE Module;

    if (!Create)
    {
        Module = LoadLibraryW(L"propsys.dll");
        if (!Module)
            return HRESULT_FROM_WIN32(GetLastError());
        Create = (PFN_PS_CREATE_MEMORY_PROPERTY_STORE)GetProcAddress(Module, "PSCreateMemoryPropertyStore");
        if (!Create)
            return HRESULT_FROM_WIN32(GetLastError());
    }
    return Create(IID_IPropertyStore, (void **)Store);
}

EXTERN_C HRESULT
WINAPI
SetCurrentProcessExplicitAppUserModelID(PCWSTR AppID)
{
    PWSTR Copy;
    SIZE_T Length;

    if (!AppID)
        return E_INVALIDARG;

    Length = wcslen(AppID);
    if (Length == 0 || Length > APPUSERMODEL_ID_MAX)
        return E_INVALIDARG;

    Copy = (PWSTR)LocalAlloc(LMEM_FIXED, (Length + 1) * sizeof(WCHAR));
    if (!Copy)
        return E_OUTOFMEMORY;
    CopyMemory(Copy, AppID, (Length + 1) * sizeof(WCHAR));

    EnterCriticalSection(&AppIdLock);
    LocalFree(ExplicitAppId);
    ExplicitAppId = Copy;
    LeaveCriticalSection(&AppIdLock);
    return S_OK;
}

EXTERN_C HRESULT
WINAPI
GetCurrentProcessExplicitAppUserModelID(PWSTR *AppID)
{
    HRESULT hr;

    if (!AppID)
        return E_INVALIDARG;
    *AppID = NULL;

    EnterCriticalSection(&AppIdLock);
    hr = ExplicitAppId ? SHStrDupW(ExplicitAppId, AppID) : E_FAIL;
    LeaveCriticalSection(&AppIdLock);
    return hr;
}

EXTERN_C HRESULT
WINAPI
SHGetPropertyStoreForWindow(HWND hwnd, REFIID riid, void **ppv)
{
    IPropertyStore *Store;
    DWORD Pid = 0;
    HRESULT hr;

    if (!ppv)
        return E_INVALIDARG;
    *ppv = NULL;

    if (!IsWindow(hwnd))
        return E_INVALIDARG;

    GetWindowThreadProcessId(hwnd, &Pid);
    if (Pid == GetCurrentProcessId())
    {
        Store = (IPropertyStore *)GetPropW(hwnd, WindowPropertyStoreProp);
        if (Store)
            return Store->QueryInterface(riid, ppv);
    }

    hr = CreateMemoryPropertyStore(&Store);
    if (FAILED(hr))
        return hr;

    if (Pid == GetCurrentProcessId() && SetPropW(hwnd, WindowPropertyStoreProp, Store))
        Store->AddRef();

    hr = Store->QueryInterface(riid, ppv);
    Store->Release();
    return hr;
}

EXTERN_C HRESULT
WINAPI
SHCreateAssociationRegistration(REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;

    *ppv = NULL;
    TRACE("(%s, %p)\n", debugstr_guid(&riid), ppv);
    return E_NOTIMPL;
}
