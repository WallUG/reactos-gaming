/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the targeted DPC contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(KeTargetProcessorDpc)
{
    DWORD Error;

    /* The kernel part of the test directs a DPC to a processor, checks that
     * the DPC runs on that processor and that the requests that cannot be
     * satisfied are rejected without an exception. */
    Error = KmtLoadAndOpenDriver(L"KeTargetProcessorDpc", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
