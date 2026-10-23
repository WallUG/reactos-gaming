/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test for GetTrusteeFormA/W, GetTrusteeNameA/W,
 *                  GetTrusteeTypeA/W
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "precomp.h"
#include <accctrl.h>

/*
 * The SDK of this tree does not declare these functions.
 */
TRUSTEE_FORM WINAPI GetTrusteeFormA(PTRUSTEEA pTrustee);
TRUSTEE_FORM WINAPI GetTrusteeFormW(PTRUSTEEW pTrustee);
LPSTR WINAPI GetTrusteeNameA(PTRUSTEE_A pTrustee);
LPWSTR WINAPI GetTrusteeNameW(PTRUSTEE_W pTrustee);
TRUSTEE_TYPE WINAPI GetTrusteeTypeA(PTRUSTEE_A pTrustee);
TRUSTEE_TYPE WINAPI GetTrusteeTypeW(PTRUSTEE_W pTrustee);

static void Test_GetTrusteeFormA_Valid(void)
{
    TRUSTEE_A trustee;

    ZeroMemory(&trustee, sizeof(trustee));
    trustee.TrusteeForm = TRUSTEE_IS_NAME;
    trustee.TrusteeType = TRUSTEE_IS_USER;
    trustee.ptstrName = (LPSTR)"Everyone";

    ok(GetTrusteeFormA(&trustee) == TRUSTEE_IS_NAME,
       "GetTrusteeFormA should return TRUSTEE_IS_NAME, got %lu\n",
       (ULONG)GetTrusteeFormA(&trustee));
}

static void Test_GetTrusteeFormA_Null(void)
{
    ok(GetTrusteeFormA(NULL) == TRUSTEE_BAD_FORM,
       "GetTrusteeFormA(NULL) should return TRUSTEE_BAD_FORM\n");
}

static void Test_GetTrusteeFormA_InvalidForm(void)
{
    TRUSTEE_A trustee;

    ZeroMemory(&trustee, sizeof(trustee));
    trustee.TrusteeForm = (TRUSTEE_FORM)0xDEADBEEF;

    /* Should not crash: invalid TrusteeForm should be handled gracefully */
    ok(GetTrusteeFormA(&trustee) == TRUSTEE_BAD_FORM,
       "GetTrusteeFormA with invalid TrusteeForm should return TRUSTEE_BAD_FORM, "
       "got %lu\n", (ULONG)GetTrusteeFormA(&trustee));
}

static void Test_GetTrusteeFormW_Valid(void)
{
    TRUSTEE_W trustee;

    ZeroMemory(&trustee, sizeof(trustee));
    trustee.TrusteeForm = TRUSTEE_IS_NAME;
    trustee.TrusteeType = TRUSTEE_IS_USER;
    trustee.ptstrName = (LPWSTR)L"Everyone";

    ok(GetTrusteeFormW(&trustee) == TRUSTEE_IS_NAME,
       "GetTrusteeFormW should return TRUSTEE_IS_NAME, got %lu\n",
       (ULONG)GetTrusteeFormW(&trustee));
}

static void Test_GetTrusteeFormW_Null(void)
{
    ok(GetTrusteeFormW(NULL) == TRUSTEE_BAD_FORM,
       "GetTrusteeFormW(NULL) should return TRUSTEE_BAD_FORM\n");
}

static void Test_GetTrusteeNameA_Null(void)
{
    ok(GetTrusteeNameA(NULL) == NULL,
       "GetTrusteeNameA(NULL) should return NULL\n");
}

static void Test_GetTrusteeNameW_Null(void)
{
    ok(GetTrusteeNameW(NULL) == NULL,
       "GetTrusteeNameW(NULL) should return NULL\n");
}

static void Test_GetTrusteeTypeA_Null(void)
{
    ok(GetTrusteeTypeA(NULL) == TRUSTEE_IS_UNKNOWN,
       "GetTrusteeTypeA(NULL) should return TRUSTEE_IS_UNKNOWN\n");
}

static void Test_GetTrusteeTypeW_Null(void)
{
    ok(GetTrusteeTypeW(NULL) == TRUSTEE_IS_UNKNOWN,
       "GetTrusteeTypeW(NULL) should return TRUSTEE_IS_UNKNOWN\n");
}

START_TEST(GetTrusteeForm)
{
    Test_GetTrusteeFormA_Valid();
    Test_GetTrusteeFormA_Null();
    Test_GetTrusteeFormA_InvalidForm();
    Test_GetTrusteeFormW_Valid();
    Test_GetTrusteeFormW_Null();
    Test_GetTrusteeNameA_Null();
    Test_GetTrusteeNameW_Null();
    Test_GetTrusteeTypeA_Null();
    Test_GetTrusteeTypeW_Null();
}
