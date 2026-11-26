/*
 * PROJECT:     ReactOS CNG Key Storage
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NCrypt router for a system without key storage providers
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <winerror.h>

typedef LONG SECURITY_STATUS;
typedef ULONG_PTR NCRYPT_HANDLE;
typedef ULONG_PTR NCRYPT_PROV_HANDLE;
typedef ULONG_PTR NCRYPT_KEY_HANDLE;

SECURITY_STATUS
WINAPI
NCryptOpenStorageProvider(
    NCRYPT_PROV_HANDLE *phProvider,
    LPCWSTR pszProviderName,
    DWORD dwFlags)
{
    if (!phProvider)
        return NTE_INVALID_PARAMETER;

    *phProvider = 0;
    return NTE_PROV_DLL_NOT_FOUND;
}

SECURITY_STATUS
WINAPI
NCryptIsAlgSupported(
    NCRYPT_PROV_HANDLE hProvider,
    LPCWSTR pszAlgId,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptOpenKey(
    NCRYPT_PROV_HANDLE hProvider,
    NCRYPT_KEY_HANDLE *phKey,
    LPCWSTR pszKeyName,
    DWORD dwLegacyKeySpec,
    DWORD dwFlags)
{
    if (phKey)
        *phKey = 0;
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptCreatePersistedKey(
    NCRYPT_PROV_HANDLE hProvider,
    NCRYPT_KEY_HANDLE *phKey,
    LPCWSTR pszAlgId,
    LPCWSTR pszKeyName,
    DWORD dwLegacyKeySpec,
    DWORD dwFlags)
{
    if (phKey)
        *phKey = 0;
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptImportKey(
    NCRYPT_PROV_HANDLE hProvider,
    NCRYPT_KEY_HANDLE hImportKey,
    LPCWSTR pszBlobType,
    PVOID pParameterList,
    NCRYPT_KEY_HANDLE *phKey,
    PBYTE pbData,
    DWORD cbData,
    DWORD dwFlags)
{
    if (phKey)
        *phKey = 0;
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptFinalizeKey(
    NCRYPT_KEY_HANDLE hKey,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptExportKey(
    NCRYPT_KEY_HANDLE hKey,
    NCRYPT_KEY_HANDLE hExportKey,
    LPCWSTR pszBlobType,
    PVOID pParameterList,
    PBYTE pbOutput,
    DWORD cbOutput,
    DWORD *pcbResult,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptGetProperty(
    NCRYPT_HANDLE hObject,
    LPCWSTR pszProperty,
    PBYTE pbOutput,
    DWORD cbOutput,
    DWORD *pcbResult,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptSetProperty(
    NCRYPT_HANDLE hObject,
    LPCWSTR pszProperty,
    PBYTE pbInput,
    DWORD cbInput,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptSignHash(
    NCRYPT_KEY_HANDLE hKey,
    VOID *pPaddingInfo,
    PBYTE pbHashValue,
    DWORD cbHashValue,
    PBYTE pbSignature,
    DWORD cbSignature,
    DWORD *pcbResult,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptEncrypt(
    NCRYPT_KEY_HANDLE hKey,
    PBYTE pbInput,
    DWORD cbInput,
    VOID *pPaddingInfo,
    PBYTE pbOutput,
    DWORD cbOutput,
    DWORD *pcbResult,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptDecrypt(
    NCRYPT_KEY_HANDLE hKey,
    PBYTE pbInput,
    DWORD cbInput,
    VOID *pPaddingInfo,
    PBYTE pbOutput,
    DWORD cbOutput,
    DWORD *pcbResult,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptCreateClaim(
    NCRYPT_KEY_HANDLE hSubjectKey,
    NCRYPT_KEY_HANDLE hAuthorityKey,
    DWORD dwClaimType,
    PVOID pParameterList,
    PBYTE pbClaimBlob,
    DWORD cbClaimBlob,
    DWORD *pcbResult,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptDeleteKey(
    NCRYPT_KEY_HANDLE hKey,
    DWORD dwFlags)
{
    return NTE_INVALID_HANDLE;
}

SECURITY_STATUS
WINAPI
NCryptFreeObject(
    NCRYPT_HANDLE hObject)
{
    return NTE_INVALID_HANDLE;
}
