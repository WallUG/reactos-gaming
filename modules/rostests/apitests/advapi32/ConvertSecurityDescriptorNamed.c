/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for ConvertSecurityDescriptorToAccessNamed and
 *              GetAccessPermissionsForObject
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "precomp.h"
#include <aclapi.h>
#include <accctrl.h>

/*
 * The SDK of this tree does not declare these functions.
 */
DWORD WINAPI ConvertSecurityDescriptorToAccessNamedA(
    PSECURITY_DESCRIPTOR psd,
    LPCSTR               pObjectName,
    PTRUSTEE_ACCESSA     pTrusteeAccess,
    LPDWORD              lpcTrusteeAccess,
    LPDWORD              lpcAccessEntries);
DWORD WINAPI ConvertSecurityDescriptorToAccessNamedW(
    PSECURITY_DESCRIPTOR psd,
    LPCWSTR              pObjectName,
    PTRUSTEE_ACCESSW     pTrusteeAccess,
    LPDWORD              lpcTrusteeAccess,
    LPDWORD              lpcAccessEntries);
DWORD WINAPI GetAccessPermissionsForObjectA(
    LPCSTR         lpObjectName,
    SE_OBJECT_TYPE ObjectType,
    PSECURITY_DESCRIPTOR psd,
    PTRUSTEE_ACCESSA pTrusteeAccess,
    LPDWORD        lpcTrusteeAccess);
DWORD WINAPI GetAccessPermissionsForObjectW(
    LPCWSTR        lpObjectName,
    SE_OBJECT_TYPE ObjectType,
    PSECURITY_DESCRIPTOR psd,
    PTRUSTEE_ACCESSW pTrusteeAccess,
    LPDWORD        lpcTrusteeAccess);
BOOL WINAPI ConvertAccessToSecurityDescriptorW(DWORD dwAccess,
                                               LPWSTR pszName,
                                               DWORD dwNameType,
                                               PSECURITY_DESCRIPTOR pOldSecurityDescriptor,
                                               PSECURITY_DESCRIPTOR *pNewSecurityDescriptor,
                                               LPBOOL lpbSecurityDescriptorAllocated);

static void Test_ConvertSecurityDescriptorToAccessNamedW_NullParams(void)
{
    DWORD ret;

    ret = ConvertSecurityDescriptorToAccessNamedW(NULL, L"object",
                                                  NULL, NULL, NULL);
    ok(ret != ERROR_SUCCESS, "ConvertSecurityDescriptorToAccessNamedW with "
                             "NULL psd should fail, got %lu\n", ret);

    ret = ConvertSecurityDescriptorToAccessNamedW(NULL, NULL,
                                                  NULL, NULL, NULL);
    ok(ret != ERROR_SUCCESS, "ConvertSecurityDescriptorToAccessNamedW with "
                             "all NULL should fail, got %lu\n", ret);
}

static void Test_GetAccessPermissionsForObjectW_NullParams(void)
{
    DWORD ret;

    ret = GetAccessPermissionsForObjectW(NULL, SE_FILE_OBJECT, NULL,
                                         NULL, NULL);
    ok(ret != ERROR_SUCCESS, "GetAccessPermissionsForObjectW with NULL psd "
                             "should fail, got %lu\n", ret);

    ret = GetAccessPermissionsForObjectW(NULL, SE_FILE_OBJECT, NULL,
                                         NULL, NULL);
    ok(ret != ERROR_SUCCESS, "GetAccessPermissionsForObjectW all NULL should "
                             "fail, got %lu\n", ret);
}

static void Test_ConvertSecurityDescriptorToAccessNamedW_Valid(void)
{
    PSECURITY_DESCRIPTOR pDescriptor = NULL;
    BOOL bAllocated = FALSE;
    DWORD dwAccess = FILE_READ_DATA | FILE_WRITE_DATA;
    DWORD ret;
    DWORD cEntries = 0;
    TRUSTEE_ACCESSW ta[4];

    /* Build a descriptor that grants access to Administrators */
    ok(ConvertAccessToSecurityDescriptorW(dwAccess, L"Administrators",
                                          TRUSTEE_IS_GROUP, NULL,
                                          &pDescriptor, &bAllocated),
       "ConvertAccessToSecurityDescriptorW failed: %lu\n", GetLastError());
    if (pDescriptor == NULL)
    {
        skip("ConvertAccessToSecurityDescriptorW failed\n");
        return;
    }

    /* Query with a NULL buffer should report the required size or fail */
    ZeroMemory(ta, sizeof(ta));
    cEntries = 4;
    ret = ConvertSecurityDescriptorToAccessNamedW(pDescriptor, L"File:C:\\test",
                                                  ta, &cEntries, &cEntries);
    ok(ret == ERROR_SUCCESS || ret == ERROR_INSUFFICIENT_BUFFER,
       "ConvertSecurityDescriptorToAccessNamedW should succeed or report "
       "insufficient buffer, got %lu\n", ret);

    LocalFree(pDescriptor);
}

static void Test_GetAccessPermissionsForObjectW_Valid(void)
{
    PSECURITY_DESCRIPTOR pDescriptor = NULL;
    BOOL bAllocated = FALSE;
    DWORD dwAccess = FILE_READ_DATA | FILE_WRITE_DATA;
    DWORD ret;
    DWORD cEntries = 0;
    TRUSTEE_ACCESSW ta[4];

    /* Build a descriptor that grants access to Administrators */
    ok(ConvertAccessToSecurityDescriptorW(dwAccess, L"Administrators",
                                          TRUSTEE_IS_GROUP, NULL,
                                          &pDescriptor, &bAllocated),
       "ConvertAccessToSecurityDescriptorW failed: %lu\n", GetLastError());
    if (pDescriptor == NULL)
    {
        skip("ConvertAccessToSecurityDescriptorW failed\n");
        return;
    }

    ZeroMemory(ta, sizeof(ta));
    cEntries = 4;
    ret = GetAccessPermissionsForObjectW(L"File:C:\\test", SE_FILE_OBJECT,
                                         pDescriptor, ta, &cEntries);
    ok(ret == ERROR_SUCCESS || ret == ERROR_INSUFFICIENT_BUFFER,
       "GetAccessPermissionsForObjectW should succeed or report insufficient "
       "buffer, got %lu\n", ret);

    LocalFree(pDescriptor);
}

START_TEST(ConvertSecurityDescriptorNamed)
{
    Test_ConvertSecurityDescriptorToAccessNamedW_NullParams();
    Test_GetAccessPermissionsForObjectW_NullParams();
    Test_ConvertSecurityDescriptorToAccessNamedW_Valid();
    Test_GetAccessPermissionsForObjectW_Valid();
}
