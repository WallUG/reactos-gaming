/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6.1+ ResolveLocaleName
 */

#include "k32_vista.h"

int
WINAPI
ResolveLocaleName(
    _In_opt_ LPCWSTR lpNameToResolve,
    _Out_writes_opt_(cchLocaleName) LPWSTR lpLocaleName,
    _In_ int cchLocaleName)
{
    LCID Lcid;

    if (cchLocaleName < 0 || (cchLocaleName > 0 && !lpLocaleName))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    Lcid = LocaleNameToLCID(lpNameToResolve, 0);
    if (Lcid == 0)
        return 0;

    if (cchLocaleName == 0)
        lpLocaleName = NULL;

    return LCIDToLocaleName(Lcid, lpLocaleName, cchLocaleName, 0);
}
