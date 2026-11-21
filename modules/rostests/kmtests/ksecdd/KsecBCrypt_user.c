/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the kernel mode CNG (BCrypt) exports of ksecdd.sys
 */

#include <kmt_test.h>

START_TEST(KsecBCrypt)
{
    DWORD Error;

    Error = KmtLoadAndOpenDriver(L"KsecBCrypt", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
