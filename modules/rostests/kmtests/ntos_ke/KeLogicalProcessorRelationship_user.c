/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor relationship contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(KeLogicalProcessorRelationship)
{
    DWORD Error;

    /* The kernel part of the test asks the kernel about the relationships of
       the processors, with every kind of relation, and checks that the sizes
       of the buffer, the sizes of the entries and the contents of the buffer
       agree with each other. */
    Error = KmtLoadAndOpenDriver(L"KeLogicalProcessorRelationship", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
