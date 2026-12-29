/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6.2+ packaged application APIs
 */

#include "k32_win8.h"

LONG
WINAPI
GetPackagePathByFullName(
    _In_ PCWSTR packageFullName,
    _Inout_ UINT32 *pathLength,
    _Out_writes_opt_(*pathLength) PWSTR path)
{
    if (!packageFullName || !pathLength || (*pathLength && !path))
        return ERROR_INVALID_PARAMETER;

    return ERROR_NOT_FOUND;
}

LONG
WINAPI
GetPackagesByPackageFamily(
    _In_ PCWSTR packageFamilyName,
    _Inout_ UINT32 *count,
    _Out_writes_opt_(*count) PWSTR *packageFullNames,
    _Inout_ UINT32 *bufferLength,
    _Out_writes_opt_(*bufferLength) WCHAR *buffer)
{
    if (!packageFamilyName || !count || !bufferLength ||
        (*count && !packageFullNames) || (*bufferLength && !buffer))
    {
        return ERROR_INVALID_PARAMETER;
    }

    *count = 0;
    *bufferLength = 0;
    return ERROR_SUCCESS;
}
