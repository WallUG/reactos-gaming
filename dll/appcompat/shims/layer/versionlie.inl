/*
 * PROJECT:     ReactOS 'Layers' Shim library
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Version lie implementation helper
 * COPYRIGHT:   Copyright 2016,2017 Mark Jansen <mark.jansen@reactos.org>
 */

#include <setup_shim.inl>

DWORD WINAPI SHIM_OBJ_NAME(APIHook_GetVersion)()
{
    return VERSION_INFO.FullVersion;
}

BOOL WINAPI SHIM_OBJ_NAME(APIHook_GetVersionExA)(LPOSVERSIONINFOEXA lpOsVersionInfo)
{
    if (CALL_SHIM(0, GETVERSIONEXAPROC)(lpOsVersionInfo))
    {
        return FakeVersion(lpOsVersionInfo, &VERSION_INFO);
    }
    return FALSE;
}

/* We do not care about the actual type, FakeVersion will correctly handle it either way */
BOOL WINAPI SHIM_OBJ_NAME(APIHook_GetVersionExW)(LPOSVERSIONINFOEXA lpOsVersionInfo)
{
    if (CALL_SHIM(1, GETVERSIONEXAPROC)(lpOsVersionInfo))
    {
        return FakeVersion(lpOsVersionInfo, &VERSION_INFO);
    }
    return FALSE;
}

#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER 0xC000000DL
#define STATUS_SUCCESS 0
#endif

/* We do not care about the actual type, FakeVersion will correctly handle it either way */
DWORD WINAPI SHIM_OBJ_NAME(APIHook_RtlGetVersion)(LPOSVERSIONINFOEXA lpOsVersionInfo)
{
    if (CALL_SHIM(3, GETVERSIONEXAPROC)(lpOsVersionInfo) == STATUS_SUCCESS)
    {
        return FakeVersion(lpOsVersionInfo, &VERSION_INFO) ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
    }
    return STATUS_INVALID_PARAMETER;
}

BOOL WINAPI SHIM_OBJ_NAME(APIHook_VerifyVersionInfoW)(LPOSVERSIONINFOEXW lpVersionInfo, DWORD dwTypeMask, DWORDLONG dwlConditionMask)
{
    if (!lpVersionInfo || !dwTypeMask)
    {
        SetLastError(ERROR_BAD_ARGUMENTS);
        return FALSE;
    }
    if (VersionLieVerify(&VERSION_INFO, lpVersionInfo, dwTypeMask, dwlConditionMask))
        return TRUE;
    SetLastError(ERROR_OLD_WIN_VERSION);
    return FALSE;
}

BOOL WINAPI SHIM_OBJ_NAME(APIHook_VerifyVersionInfoA)(LPOSVERSIONINFOEXA lpVersionInfo, DWORD dwTypeMask, DWORDLONG dwlConditionMask)
{
    OSVERSIONINFOEXW Wanted = { sizeof(Wanted) };

    if (!lpVersionInfo || !dwTypeMask)
    {
        SetLastError(ERROR_BAD_ARGUMENTS);
        return FALSE;
    }
    Wanted.dwMajorVersion = lpVersionInfo->dwMajorVersion;
    Wanted.dwMinorVersion = lpVersionInfo->dwMinorVersion;
    Wanted.dwBuildNumber = lpVersionInfo->dwBuildNumber;
    Wanted.dwPlatformId = lpVersionInfo->dwPlatformId;
    Wanted.wServicePackMajor = lpVersionInfo->wServicePackMajor;
    Wanted.wServicePackMinor = lpVersionInfo->wServicePackMinor;
    Wanted.wSuiteMask = lpVersionInfo->wSuiteMask;
    Wanted.wProductType = lpVersionInfo->wProductType;
    if (VersionLieVerify(&VERSION_INFO, &Wanted, dwTypeMask, dwlConditionMask))
        return TRUE;
    SetLastError(ERROR_OLD_WIN_VERSION);
    return FALSE;
}

LONG WINAPI SHIM_OBJ_NAME(APIHook_RtlVerifyVersionInfo)(LPOSVERSIONINFOEXW lpVersionInfo, DWORD dwTypeMask, DWORDLONG dwlConditionMask)
{
    if (!lpVersionInfo || !dwTypeMask)
        return STATUS_INVALID_PARAMETER;
    return VersionLieVerify(&VERSION_INFO, lpVersionInfo, dwTypeMask, dwlConditionMask) ? STATUS_SUCCESS : (LONG)0xC0000059L;
}

BOOL WINAPI SHIM_OBJ_NAME(Notify)(DWORD fdwReason, PVOID ptr)
{
    if (fdwReason == SHIM_NOTIFY_ATTACH && VERSION_INFO.wServicePackMajor)
    {
        static CONST WCHAR szServicePack[] = {'S','e','r','v','i','c','e',' ','P','a','c','k',' ','%','u',0};
        HRESULT hr = StringCbPrintfA(VERSION_INFO.szCSDVersionA, sizeof(VERSION_INFO.szCSDVersionA),
            "Service Pack %u", VERSION_INFO.wServicePackMajor);
        if (FAILED(hr))
            return FALSE;
        hr = StringCbPrintfW(VERSION_INFO.szCSDVersionW, sizeof(VERSION_INFO.szCSDVersionW),
            szServicePack, VERSION_INFO.wServicePackMajor);
        if (FAILED(hr))
            return FALSE;
    }
    return TRUE;
}


#define SHIM_NUM_HOOKS  7
#define SHIM_SETUP_HOOKS \
    SHIM_HOOK(0, "KERNEL32.DLL", "GetVersionExA", SHIM_OBJ_NAME(APIHook_GetVersionExA)) \
    SHIM_HOOK(1, "KERNEL32.DLL", "GetVersionExW", SHIM_OBJ_NAME(APIHook_GetVersionExW)) \
    SHIM_HOOK(2, "KERNEL32.DLL", "GetVersion", SHIM_OBJ_NAME(APIHook_GetVersion)) \
    SHIM_HOOK(3, "NTDLL.DLL", "RtlGetVersion", SHIM_OBJ_NAME(APIHook_RtlGetVersion)) \
    SHIM_HOOK(4, "KERNEL32.DLL", "VerifyVersionInfoW", SHIM_OBJ_NAME(APIHook_VerifyVersionInfoW)) \
    SHIM_HOOK(5, "KERNEL32.DLL", "VerifyVersionInfoA", SHIM_OBJ_NAME(APIHook_VerifyVersionInfoA)) \
    SHIM_HOOK(6, "NTDLL.DLL", "RtlVerifyVersionInfo", SHIM_OBJ_NAME(APIHook_RtlVerifyVersionInfo))
#define SHIM_NOTIFY_FN SHIM_OBJ_NAME(Notify)

#include <implement_shim.inl>

#undef VERSION_INFO

