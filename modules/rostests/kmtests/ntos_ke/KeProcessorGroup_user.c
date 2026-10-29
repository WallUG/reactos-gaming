/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor group enumeration contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(KeProcessorGroup)
{
    DWORD Error;

    /* The kernel part of the test asks the kernel how many processor groups
       there are, how many processors each one has, and which processor is
       the current one, and checks that the answers agree with each other. */
    Error = KmtLoadAndOpenDriver(L"KeProcessorGroup", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
