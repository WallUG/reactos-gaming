/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the thread affinity contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(KeThreadAffinity)
{
    DWORD Error;

    /* The kernel part of the test sets the system affinity of the thread,
       reverts it, does the same with the group variant and checks that a
       group that does not exist is rejected without changing anything. */
    Error = KmtLoadAndOpenDriver(L"KeThreadAffinity", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
