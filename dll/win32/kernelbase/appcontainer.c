/*
 * PROJECT:     ReactOS Kernel Base
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     AppContainer SID registration
 */

#include <windows.h>

HRESULT WINAPI
AppContainerRegisterSid(PSID Sid, PCWSTR Moniker, PCWSTR DisplayName)
{
    UNREFERENCED_PARAMETER(Sid);
    UNREFERENCED_PARAMETER(Moniker);
    UNREFERENCED_PARAMETER(DisplayName);
    return E_NOTIMPL;
}

HRESULT WINAPI
AppContainerUnregisterSid(PSID Sid)
{
    UNREFERENCED_PARAMETER(Sid);
    return E_NOTIMPL;
}

HRESULT WINAPI
AppContainerLookupMoniker(PSID Sid, PWSTR *Moniker)
{
    UNREFERENCED_PARAMETER(Sid);
    if (Moniker)
        *Moniker = NULL;
    return E_NOTIMPL;
}

BOOLEAN WINAPI
AppContainerFreeMemory(PVOID Memory)
{
    if (!Memory)
        return FALSE;
    return LocalFree(Memory) == NULL;
}
