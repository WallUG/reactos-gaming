/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Implementation of the Vista resource enumeration and timer
 *              creation APIs
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "k32_vista.h"
#include <winuser.h>
#include <ndk/exfuncs.h>

#define NDEBUG
#include <debug.h>

/*
 * The SDK of this tree does not declare the resource enumeration flags, nor
 * the Ex variants of the enumeration functions.
 */
#define RESOURCE_ENUM_INVALID 0
#define RESOURCE_ENUM_ANSI    1
#define RESOURCE_ENUM_UNICODE 2

/* Not declared by the SDK of this tree */
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x2

typedef struct _ENUMRESOURCE_CONTEXT
{
    ENUMRESNAMEPROCA AnsiNameCallback;
    ENUMRESTYPEPROCA AnsiTypeCallback;
    ENUMRESLANGPROCA AnsiLanguageCallback;
    LPARAM UserParam;
} ENUMRESOURCE_CONTEXT, *PENUMRESOURCE_CONTEXT;

static BOOL Nt6StringToAnsi(LPCWSTR String, LPSTR Buffer, DWORD BufferSize)
{
    if (WideCharToMultiByte(CP_ACP, 0, String, -1, Buffer, BufferSize, NULL, NULL) == 0)
        return FALSE;

    return TRUE;
}

static BOOL CALLBACK
Nt6EnumResourceNamesExCallback(HMODULE hModule, LPCWSTR lpType, LPWSTR lpName, LPARAM lParam)
{
    PENUMRESOURCE_CONTEXT Context = (PENUMRESOURCE_CONTEXT)lParam;
    CHAR TypeBuffer[512];
    CHAR NameBuffer[512];

    if (IS_INTRESOURCE(lpType))
    {
        if (IS_INTRESOURCE(lpName))
            return Context->AnsiNameCallback(hModule, MAKEINTRESOURCEA(lpType),
                                             MAKEINTRESOURCEA(lpName), Context->UserParam);

        if (!Nt6StringToAnsi(lpName, NameBuffer, sizeof(NameBuffer)))
            return FALSE;

        return Context->AnsiNameCallback(hModule, MAKEINTRESOURCEA(lpType), NameBuffer,
                                         Context->UserParam);
    }

    if (!Nt6StringToAnsi(lpType, TypeBuffer, sizeof(TypeBuffer)))
        return FALSE;

    if (IS_INTRESOURCE(lpName))
        return Context->AnsiNameCallback(hModule, TypeBuffer,
                                         MAKEINTRESOURCEA(lpName), Context->UserParam);

    if (!Nt6StringToAnsi(lpName, NameBuffer, sizeof(NameBuffer)))
        return FALSE;

    return Context->AnsiNameCallback(hModule, TypeBuffer, NameBuffer, Context->UserParam);
}

static BOOL CALLBACK
Nt6EnumResourceTypesExCallback(HMODULE hModule, LPWSTR lpType, LPARAM lParam)
{
    PENUMRESOURCE_CONTEXT Context = (PENUMRESOURCE_CONTEXT)lParam;
    CHAR TypeBuffer[512];

    if (IS_INTRESOURCE(lpType))
        return Context->AnsiTypeCallback(hModule, MAKEINTRESOURCEA(lpType),
                                         Context->UserParam);

    if (!Nt6StringToAnsi(lpType, TypeBuffer, sizeof(TypeBuffer)))
        return FALSE;

    return Context->AnsiTypeCallback(hModule, TypeBuffer, Context->UserParam);
}

static BOOL CALLBACK
Nt6EnumResourceLanguagesExCallback(HMODULE hModule, LPCWSTR lpType, LPCWSTR lpName,
                                    WORD wLanguage, LPARAM lParam)
{
    PENUMRESOURCE_CONTEXT Context = (PENUMRESOURCE_CONTEXT)lParam;
    CHAR TypeBuffer[512];
    CHAR NameBuffer[512];

    if (IS_INTRESOURCE(lpType))
    {
        if (!IS_INTRESOURCE(lpName))
            return FALSE;
        return Context->AnsiLanguageCallback(hModule, MAKEINTRESOURCEA(lpType),
                                             MAKEINTRESOURCEA(lpName), wLanguage,
                                             Context->UserParam);
    }

    if (!Nt6StringToAnsi(lpType, TypeBuffer, sizeof(TypeBuffer)))
        return FALSE;

    if (IS_INTRESOURCE(lpName))
        return Context->AnsiLanguageCallback(hModule, TypeBuffer,
                                             MAKEINTRESOURCEA(lpName), wLanguage,
                                             Context->UserParam);

    if (!Nt6StringToAnsi(lpName, NameBuffer, sizeof(NameBuffer)))
        return FALSE;

    return Context->AnsiLanguageCallback(hModule, TypeBuffer, NameBuffer, wLanguage,
                                         Context->UserParam);
}

BOOL WINAPI DECLSPEC_HOTPATCH
EnumResourceNamesExW(HMODULE hModule,
                      LPCWSTR lpType,
                      LPCWSTR lpName,
                      ENUMRESNAMEPROCW lpEnumFunc,
                      LPARAM lParam,
                      DWORD wCharType,
                      DWORD dwFlags)
{
    ENUMRESOURCE_CONTEXT Context = {0};

    if (lpEnumFunc == NULL || dwFlags != 0)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (wCharType == RESOURCE_ENUM_ANSI)
    {
        Context.AnsiNameCallback = (ENUMRESNAMEPROCA)lpEnumFunc;
        Context.UserParam = lParam;

        return EnumResourceNamesW(hModule, lpType, Nt6EnumResourceNamesExCallback,
                                  (LPARAM)&Context);
    }

    if (wCharType != RESOURCE_ENUM_UNICODE && wCharType != RESOURCE_ENUM_INVALID)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return EnumResourceNamesW(hModule, lpType, lpEnumFunc, lParam);

    Context.AnsiNameCallback = (ENUMRESNAMEPROCA)lpEnumFunc;
    Context.UserParam = lParam;

    return EnumResourceNamesW(hModule, lpType, Nt6EnumResourceNamesExCallback,
                              (LPARAM)&Context);
}

BOOL WINAPI DECLSPEC_HOTPATCH
EnumResourceNamesExA(HMODULE hModule,
                      LPCSTR lpType,
                      LPCSTR lpName,
                      ENUMRESNAMEPROCA lpEnumFunc,
                      LPARAM lParam,
                      DWORD wCharType,
                      DWORD dwFlags)
{
    if (lpEnumFunc == NULL || dwFlags != 0 || wCharType != RESOURCE_ENUM_ANSI)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return EnumResourceNamesA(hModule, lpType, lpEnumFunc, lParam);
}

BOOL WINAPI DECLSPEC_HOTPATCH
EnumResourceTypesExW(HMODULE hModule,
                      ENUMRESTYPEPROCW lpEnumFunc,
                      LPARAM lParam,
                      DWORD wCharType,
                      DWORD dwFlags)
{
    ENUMRESOURCE_CONTEXT Context = {0};

    if (lpEnumFunc == NULL || dwFlags != 0)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (wCharType == RESOURCE_ENUM_ANSI)
    {
        Context.AnsiTypeCallback = (ENUMRESTYPEPROCA)lpEnumFunc;
        Context.UserParam = lParam;

        return EnumResourceTypesW(hModule, Nt6EnumResourceTypesExCallback, (LPARAM)&Context);
    }

    if (wCharType != RESOURCE_ENUM_UNICODE && wCharType != RESOURCE_ENUM_INVALID)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return EnumResourceTypesW(hModule, lpEnumFunc, lParam);

    Context.AnsiTypeCallback = (ENUMRESTYPEPROCA)lpEnumFunc;
    Context.UserParam = lParam;

    return EnumResourceTypesW(hModule, Nt6EnumResourceTypesExCallback, (LPARAM)&Context);
}

BOOL WINAPI DECLSPEC_HOTPATCH
EnumResourceTypesExA(HMODULE hModule,
                      ENUMRESTYPEPROCA lpEnumFunc,
                      LPARAM lParam,
                      DWORD wCharType,
                      DWORD dwFlags)
{
    if (lpEnumFunc == NULL || dwFlags != 0 || wCharType != RESOURCE_ENUM_ANSI)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return EnumResourceTypesA(hModule, lpEnumFunc, lParam);
}

BOOL WINAPI DECLSPEC_HOTPATCH
EnumResourceLanguagesExW(HMODULE hModule,
                         LPCWSTR lpType,
                         LPCWSTR lpName,
                         ENUMRESLANGPROCW lpEnumFunc,
                         LPARAM lParam,
                         DWORD wCharType,
                         DWORD dwFlags)
{
    ENUMRESOURCE_CONTEXT Context = {0};

    if (lpEnumFunc == NULL || dwFlags != 0)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (wCharType == RESOURCE_ENUM_ANSI)
    {
        Context.AnsiLanguageCallback = (ENUMRESLANGPROCA)lpEnumFunc;
        Context.UserParam = lParam;

        return EnumResourceLanguagesW(hModule, lpType, lpName,
                                      Nt6EnumResourceLanguagesExCallback,
                                      (LPARAM)&Context);
    }

    if (wCharType != RESOURCE_ENUM_UNICODE && wCharType != RESOURCE_ENUM_INVALID)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return EnumResourceLanguagesW(hModule, lpType, lpName, lpEnumFunc, lParam);

    Context.AnsiLanguageCallback = (ENUMRESLANGPROCA)lpEnumFunc;
    Context.UserParam = lParam;

    return EnumResourceLanguagesW(hModule, lpType, lpName,
                                  Nt6EnumResourceLanguagesExCallback,
                                  (LPARAM)&Context);
}

BOOL WINAPI DECLSPEC_HOTPATCH
EnumResourceLanguagesExA(HMODULE hModule,
                         LPCSTR lpType,
                         LPCSTR lpName,
                         ENUMRESLANGPROCA lpEnumFunc,
                         LPARAM lParam,
                         DWORD wCharType,
                         DWORD dwFlags)
{
    if (lpEnumFunc == NULL || dwFlags != 0 || wCharType != RESOURCE_ENUM_ANSI)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return EnumResourceLanguagesA(hModule, lpType, lpName, lpEnumFunc, lParam);
}

/*
 * CreateWaitableTimerEx creates the timer with the access that the caller
 * asks for, which CreateWaitableTimer can not do (it always asks for
 * TIMER_ALL_ACCESS). The creation flags say whether the timer is a manual
 * reset one.
 */
static HANDLE
Nt6CreateWaitableTimerEx(LPSECURITY_ATTRIBUTES lpTimerAttributes,
                         LPCWSTR lpName,
                         DWORD dwFlags,
                         DWORD dwDesiredAccess)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING ObjectName;
    NTSTATUS Status;
    HANDLE Handle = NULL;
    TIMER_TYPE TimerType;

    if (dwFlags & ~(CREATE_WAITABLE_TIMER_MANUAL_RESET | CREATE_WAITABLE_TIMER_HIGH_RESOLUTION))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    if (dwDesiredAccess == 0)
        dwDesiredAccess = TIMER_ALL_ACCESS;

    /* Without the manual reset flag the timer is a synchronization one, that
     * is the behaviour of CreateWaitableTimer with bManualReset = FALSE. */
    TimerType = (dwFlags & CREATE_WAITABLE_TIMER_MANUAL_RESET) ?
                NotificationTimer : SynchronizationTimer;

    RtlInitUnicodeString(&ObjectName, lpName);
    InitializeObjectAttributes(&ObjectAttributes, &ObjectName,
                                (lpName != NULL) ? OBJ_CASE_INSENSITIVE : 0,
                                NULL, NULL);

    if (lpTimerAttributes != NULL)
    {
        ObjectAttributes.SecurityDescriptor = lpTimerAttributes->lpSecurityDescriptor;
    }

    Status = NtCreateTimer(&Handle, dwDesiredAccess, &ObjectAttributes, TimerType);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return NULL;
    }

    return Handle;
}

HANDLE WINAPI DECLSPEC_HOTPATCH
CreateWaitableTimerExW(LPSECURITY_ATTRIBUTES lpTimerAttributes,
                       LPCWSTR lpName,
                       DWORD dwFlags,
                       DWORD dwDesiredAccess)
{
    return Nt6CreateWaitableTimerEx(lpTimerAttributes, lpName, dwFlags,
                                    dwDesiredAccess);
}

HANDLE WINAPI DECLSPEC_HOTPATCH
CreateWaitableTimerExA(LPSECURITY_ATTRIBUTES lpTimerAttributes,
                       LPCSTR lpName,
                       DWORD dwFlags,
                       DWORD dwDesiredAccess)
{
    WCHAR NameBuffer[512];
    LPCWSTR Name = NULL;

    if (lpName != NULL)
    {
        if (!MultiByteToWideChar(CP_ACP, 0, lpName, -1, NameBuffer, ARRAYSIZE(NameBuffer)))
            return NULL;
        Name = NameBuffer;
    }

    return Nt6CreateWaitableTimerEx(lpTimerAttributes, Name, dwFlags,
                                    dwDesiredAccess);
}
