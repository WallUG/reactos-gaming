/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the DxgKrnl <-> miniport handshake of the RDDM contract
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

START_TEST(DxgKrnlHandshake)
{
    DWORD Error;

    /* The kernel part of the test loads DxgKrnl, opens \Device\DxgKrnl,
       asks for the DpiInitialize pointer with IOCTL_VIDEO_DDI_FUNC_REGISTER
       and calls it with a fake miniport. */
    Error = KmtLoadAndOpenDriver(L"DxgKrnlHandshake", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    KmtCloseDriver();
    KmtUnloadDriver();
}
