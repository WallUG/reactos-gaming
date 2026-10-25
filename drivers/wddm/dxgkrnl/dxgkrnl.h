#pragma once

#include <ntddk.h>
#include <windef.h>
#include <stdio.h>
#include <dispmprt.h>
#include <d3dkmddi.h>

/* Fase 1 operativa: estado global DxgKrnl + extension por FDO.
 * Sin miniport (QEMU std VGA es XDDM) todo es fallback 1x1, pero los paths
 * son reales: attach, START_DEVICE con DXGK_START_INFO/DXGKRNL_INTERFACE,
 * invocacion al miniport si DxgkInitialize lo registro, forward PnP. */
typedef struct _DXGKRNL_FDO_EXTENSION
{
    PDEVICE_OBJECT LowerDevice;
    PDEVICE_OBJECT PhysicalDeviceObject;
    PVOID MiniportDeviceContext;
    BOOLEAN Started;
    ULONG NumberOfVideoPresentSources;
    ULONG NumberOfChildren;
} DXGKRNL_FDO_EXTENSION, *PDXGKRNL_FDO_EXTENSION;

extern PDRIVER_OBJECT g_DxgkrnlDriverObject;
extern DRIVER_INITIALIZATION_DATA g_MiniportInitData;
extern BOOLEAN g_DxgkrnlInitialized;

NTSTATUS
NTAPI
DxgkAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT PhysicalDeviceObject);