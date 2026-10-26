/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Header file for RDDM Undocumented shared info
 * COPYRIGHT:   Copyright 2024 Justin Miller <justin.miller@reactos.org>
 */

#pragma once

/* Create an IO request to fill out the function pointer list */
#define IOCTL_VIDEO_DDI_FUNC_REGISTER \
	CTL_CODE( FILE_DEVICE_VIDEO, 0xF, METHOD_NEITHER, FILE_ANY_ACCESS  )

/* Obtain the win32k<->dxgkrnl callback table (CORE-20027). The payload is a
 * DXGKRNL_WIN32K_INTERFACE_REQUEST: win32k fills it in from its own
 * REACTOS_WIN32K_DXGKRNL_INTERFACE. The table holds kernel addresses, so
 * only a kernel mode caller may use this IOCTL. */
#define IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE \
	CTL_CODE( FILE_DEVICE_VIDEO, 0x10, METHOD_NEITHER, FILE_ANY_ACCESS  )

