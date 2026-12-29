/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the extended processor state contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(KeExtendedProcessorState)
{
    DWORD Error;

    /* The kernel part of the test saves and restores the extended state of
     * the processor, checks that the state really comes back and that the
     * requests that cannot be satisfied are rejected without an exception. */
    Error = KmtLoadAndOpenDriver(L"KeExtendedProcessorState", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
