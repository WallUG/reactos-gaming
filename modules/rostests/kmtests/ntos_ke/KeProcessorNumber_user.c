/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor numbering contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(KeProcessorNumber)
{
    DWORD Error;

    /* The kernel part of the test asks the kernel for the processor number
       of every active processor and for the index of every processor
       number, and checks that the two agree. */
    Error = KmtLoadAndOpenDriver(L"KeProcessorNumber", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
