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

/* Obtain the NDDI (NT Device Driver Interface) version of the running kernel:
 * the ABI version the kernel targets, as opposed to the WDDM DDI version the
 * miniport negotiates. The payload is a single output ULONG. The handshake
 * itself (DRIVER_INITIALIZATION_DATA / DXGKRNL_INTERFACE) has no place to
 * carry it, and Windows answers it with DRIVER_OBJECT.TargetDdiVersion, which
 * ReactOS does not have; until we have it, this is the channel. */
#define IOCTL_VIDEO_DDI_GET_OS_NDDI_VERSION \
	CTL_CODE( FILE_DEVICE_VIDEO, 0x11, METHOD_NEITHER, FILE_ANY_ACCESS  )

/* Ask dxgkrnl for the shadow of the primary surface of a classic WDDM
 * miniport: system memory where GDI draws, which dxgkrnl copies to the
 * scanout. Fails with STATUS_DEVICE_NOT_READY when no such miniport has
 * started. Kernel mode callers only; the payload is a single output
 * DXGKRNL_SHADOW_PRIMARY. */
#define IOCTL_VIDEO_DDI_GET_SHADOW_PRIMARY \
	CTL_CODE( FILE_DEVICE_VIDEO, 0x12, METHOD_NEITHER, FILE_ANY_ACCESS  )

/* Espera hasta que la generacion de la sombra cambie (entrada/salida ULONG). */
#define IOCTL_VIDEO_DDI_WAIT_SHADOW_CHANGE \
	CTL_CODE( FILE_DEVICE_VIDEO, 0x13, METHOD_NEITHER, FILE_ANY_ACCESS  )

/* Libera la sombra anterior despues de que win32k haya cambiado de PDEV. */
#define IOCTL_VIDEO_DDI_RELEASE_RETIRED_SHADOW \
	CTL_CODE( FILE_DEVICE_VIDEO, 0x14, METHOD_NEITHER, FILE_ANY_ACCESS  )

/* Enumera los modos soportados por el monitor conectado al adaptador WDDM. */
#define IOCTL_VIDEO_DDI_GET_DISPLAY_MODES \
	CTL_CODE( FILE_DEVICE_VIDEO, 0x15, METHOD_NEITHER, FILE_ANY_ACCESS  )

/* Solicita un cambio de resolucion al adaptador WDDM y espera la nueva sombra. */
#define IOCTL_VIDEO_DDI_SET_DISPLAY_MODE \
	CTL_CODE( FILE_DEVICE_VIDEO, 0x16, METHOD_NEITHER, FILE_ANY_ACCESS  )

#define DXGKRNL_MAX_DISPLAY_MODES 32

typedef struct _DXGKRNL_DISPLAY_MODE_ENTRY
{
    ULONG Width;
    ULONG Height;
    ULONG BitsPerPixel;
    ULONG Frequency;
} DXGKRNL_DISPLAY_MODE_ENTRY, *PDXGKRNL_DISPLAY_MODE_ENTRY;

typedef struct _DXGKRNL_DISPLAY_MODES
{
    ULONG Size;
    ULONG Count;
    DXGKRNL_DISPLAY_MODE_ENTRY Modes[DXGKRNL_MAX_DISPLAY_MODES];
} DXGKRNL_DISPLAY_MODES, *PDXGKRNL_DISPLAY_MODES;

typedef struct _DXGKRNL_SET_DISPLAY_MODE
{
    ULONG Size;
    ULONG Width;
    ULONG Height;
    ULONG Frequency;
    ULONG Generation;
} DXGKRNL_SET_DISPLAY_MODE, *PDXGKRNL_SET_DISPLAY_MODE;

typedef struct _DXGKRNL_SHADOW_PRIMARY
{
    ULONG Size;
    PVOID Bits;
    ULONG Width;
    ULONG Height;
    ULONG Pitch;
    ULONG BitsPerPixel;
    ULONG Frequency;
    ULONG Generation;
    PVOID PhysicalDeviceObject;
    WCHAR DeviceDescription[128];
    WCHAR DeviceKey[256];
} DXGKRNL_SHADOW_PRIMARY, *PDXGKRNL_SHADOW_PRIMARY;
