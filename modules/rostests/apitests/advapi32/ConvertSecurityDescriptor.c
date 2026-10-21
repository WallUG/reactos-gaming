/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for ConvertSecurityDescriptorToAccess and
 *              ConvertAccessToSecurityDescriptor
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "precomp.h"
#include <aclapi.h>
#include <accctrl.h>

/*
 * The SDK of this tree does not declare these two functions.
 */
BOOL WINAPI ConvertAccessToSecurityDescriptorW(DWORD dwAccess,
                                              LPWSTR pszName,
                                              DWORD dwNameType,
                                              PSECURITY_DESCRIPTOR pOldSecurityDescriptor,
                                              PSECURITY_DESCRIPTOR *pNewSecurityDescriptor,
                                              LPBOOL lpbSecurityDescriptorAllocated);
BOOL WINAPI ConvertSecurityDescriptorToAccessW(PSECURITY_DESCRIPTOR pSecurityDescriptor,
                                               LPDWORD lpdwAccess,
                                               LPWSTR pszName,
                                               DWORD dwNameType);

static void Test_ConvertAccessToSecurityDescriptor(void)
{
    PSECURITY_DESCRIPTOR pDescriptor = NULL;
    BOOL bAllocated = FALSE;
    DWORD dwAccess = GENERIC_READ | GENERIC_WRITE;
    PACL pDacl = NULL;
    BOOL bDaclPresent = FALSE;
    BOOL bDaclDefaulted = FALSE;

    ok(ConvertAccessToSecurityDescriptorW(dwAccess, L"Administrators",
                                          TRUSTEE_IS_GROUP, NULL,
                                          &pDescriptor, &bAllocated),
       "ConvertAccessToSecurityDescriptorW failed: %lu\n", GetLastError());
    if (pDescriptor == NULL)
    {
        skip("ConvertAccessToSecurityDescriptorW failed\n");
        return;
    }

    ok(bAllocated, "The security descriptor should be reported as allocated\n");

    ok(GetSecurityDescriptorDacl(pDescriptor, &bDaclPresent, &pDacl, &bDaclDefaulted),
       "GetSecurityDescriptorDacl failed: %lu\n", GetLastError());
    ok(bDaclPresent, "The DACL should be present\n");
    ok(pDacl != NULL, "The DACL should not be NULL\n");
    if (pDacl != NULL)
    {
        ok_eq_ulong(pDacl->AceCount, 1);
    }

    /* An invalid name has to be rejected */
    ok(!ConvertAccessToSecurityDescriptorW(dwAccess, L"NoSuchUserHere1234",
                                           TRUSTEE_IS_USER, NULL,
                                           &pDescriptor, &bAllocated),
       "ConvertAccessToSecurityDescriptorW should fail with an unknown name\n");

    LocalFree(pDescriptor);
}

static void Test_ConvertSecurityDescriptorToAccess(void)
{
    PSECURITY_DESCRIPTOR pDescriptor = NULL;
    BOOL bAllocated = FALSE;
    DWORD dwAccess = 0;
    DWORD dwCreated = FILE_READ_DATA | FILE_WRITE_DATA;

    /* Build a descriptor that grants the access to the group, and check that
     * the conversion gives it back */
    ok(ConvertAccessToSecurityDescriptorW(dwCreated, L"Administrators",
                                          TRUSTEE_IS_GROUP, NULL,
                                          &pDescriptor, &bAllocated),
       "ConvertAccessToSecurityDescriptorW failed: %lu\n", GetLastError());
    if (pDescriptor == NULL)
    {
        skip("ConvertAccessToSecurityDescriptorW failed\n");
        return;
    }

    dwAccess = 0;
    ok(ConvertSecurityDescriptorToAccessW(pDescriptor, &dwAccess, L"Administrators",
                                          TRUSTEE_IS_GROUP),
       "ConvertSecurityDescriptorToAccessW failed: %lu\n", GetLastError());
    ok_eq_ulong(dwAccess, dwCreated);

    /* Another trustee has no access on that descriptor */
    dwAccess = 0xFFFFFFFF;
    ok(ConvertSecurityDescriptorToAccessW(pDescriptor, &dwAccess, L"Guests",
                                          TRUSTEE_IS_GROUP),
       "ConvertSecurityDescriptorToAccessW failed: %lu\n", GetLastError());
    ok_eq_ulong(dwAccess, 0);

    LocalFree(pDescriptor);
}

static void Test_ConvertSecurityDescriptorToAccessOtherTrustee(void)
{
    PSECURITY_DESCRIPTOR pDescriptor = NULL;
    BOOL bAllocated = FALSE;
    DWORD dwAccess = 0xFFFFFFFF;

    /* The descriptor only grants the access to the group that created it, so
     * another trustee has no access at all */
    ok(ConvertAccessToSecurityDescriptorW(FILE_READ_DATA, L"Administrators",
                                          TRUSTEE_IS_GROUP, NULL,
                                          &pDescriptor, &bAllocated),
       "ConvertAccessToSecurityDescriptorW failed: %lu\n", GetLastError());
    if (pDescriptor == NULL)
    {
        skip("ConvertAccessToSecurityDescriptorW failed\n");
        return;
    }

    ok(ConvertSecurityDescriptorToAccessW(pDescriptor, &dwAccess, L"Guests",
                                          TRUSTEE_IS_GROUP),
       "ConvertSecurityDescriptorToAccessW failed: %lu\n", GetLastError());
    ok_eq_ulong(dwAccess, 0);

    LocalFree(pDescriptor);
}

START_TEST(ConvertSecurityDescriptor)
{
    Test_ConvertAccessToSecurityDescriptor();
    Test_ConvertSecurityDescriptorToAccess();
    Test_ConvertSecurityDescriptorToAccessOtherTrustee();
}
