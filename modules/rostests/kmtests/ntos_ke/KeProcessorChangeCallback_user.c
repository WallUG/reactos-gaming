/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the processor change callback contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(KeProcessorChangeCallback)
{
    DWORD Error;

    /* The kernel part of the test registers a callback of processor changes,
     * asks the kernel to notify it of the processors that already exist, and
     * checks that the notification is coherent, that a deregistered callback
     * is not called anymore and that an invalid handle does not fail. */
    Error = KmtLoadAndOpenDriver(L"KeProcessorChangeCallback", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
