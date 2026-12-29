/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the NT 6.0 layout contract of ETHREAD and EPROCESS
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(PsProcessLayout)
{
    DWORD Error;

    /* The kernel part of the test checks that the executive thread and
       process objects have the Windows NT 6.0 sizes and offsets. */
    Error = KmtLoadAndOpenDriver(L"PsProcessLayout", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
