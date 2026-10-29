/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor node contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(KeProcessorNode)
{
    DWORD Error;

    /* The kernel part of the test asks the kernel how many processor nodes
       there are, which processors are active in the only one and how many
       processors it can hold, and checks that the answers agree with each
       other. */
    Error = KmtLoadAndOpenDriver(L"KeProcessorNode", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
