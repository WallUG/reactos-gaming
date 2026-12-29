/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     DISPLIB static library
 * COPYRIGHT:   Copyright 2023 Justin Miller <justinmiller100@gmail.com>
 */

#include <ntddk.h>
#include <windef.h>
#include <winerror.h>
#include <stdio.h>
#include <dispmprt.h>
#include <wdm.h>
#include <reactos/rddm/rddm_private.h>
#define NDEBUG
#include <debug.h>

VOID
RDDM_UnloadDxgkrnl(_In_ PUNICODE_STRING DxgkrnlServiceName)
{
    RtlInitUnicodeString(DxgkrnlServiceName,
                         L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\DXGKrnl");
    ZwUnloadDriver(DxgkrnlServiceName);
}

typedef enum _RDDM_INTERFACE_CHOICE
{
  FullWddm,
  KmDod
} RDDM_INTERFACE_CHOICE;

RDDM_INTERFACE_CHOICE RddmChoice = 0;

/*
 * At least Two IOCTRL varients exist, for now just implement the Full WDDM.
 */
ULONG
RDDM_FindIoControlCode()
{
    if (RddmChoice == FullWddm || RddmChoice == KmDod)
    {
        return IOCTL_VIDEO_DDI_FUNC_REGISTER;
    }
    else
    {
        UNIMPLEMENTED;
        return 0;
    }
}

/*
 * Some information:
 * First off, unless this library is totally implemented 100% stable, WDDM drivers
 * compiled with the ReactOS toolchain will never start. This is because
 * as far as i can tell the managment of DXGKRNL is mostly done within this library
 * Starting the driver, prepping function call backs to pass to dxgkrnl are all done here.
 *
 * this also means that DXGKRNL as a service doesn't start unless a driver has invoked it
 * as of this recent commit this behavior is now true on ReactOS as well :).
 */

NTSTATUS
DxgkInitialize(
  _In_ PDRIVER_OBJECT              DriverObject,
  _In_ PUNICODE_STRING             RegistryPath,
  _In_ PDRIVER_INITIALIZATION_DATA DriverInitializationData)
{
    /* This is internal and gets filled out VIA a IOCTRL */
    NTSTATUS (*DpiInitialize)(PDRIVER_OBJECT, PUNICODE_STRING, PDRIVER_INITIALIZATION_DATA);
    UNICODE_STRING DxgkrnlServiceName;
    PFILE_OBJECT FileObject = NULL;
    PDEVICE_OBJECT DxgkrnlDeviceObject = NULL;
    IO_STATUS_BLOCK IoStatusBlock;
    UNICODE_STRING DeviceName;
    NTSTATUS Status;
    KEVENT Event;
    IRP *Irp;
    BOOLEAN DxgkrnlLoadedHere = FALSE;

    DPRINT1("Displib: DxgkInitialize - Starting a WDDM Driver\n");
    if (!DriverObject || !RegistryPath)
    {
        DPRINT1("DriverObject or RegistryPath is NULL\n");
        return STATUS_INVALID_PARAMETER;
    }

    if (!DriverInitializationData)
    {
        DPRINT1("DriverInitializationData is NULL\n");
        return STATUS_INVALID_PARAMETER;
    }

    /* It appears Windows will actually fail if the Miniport is below a specific version - we don't care */
    DPRINT1("Displib: This WDDM Miniport version is %X\r\n", DriverInitializationData->Version);

    /* First load DXGKrnl itself */
    RtlInitUnicodeString(&DxgkrnlServiceName, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\DXGKrnl");
    Status = ZwLoadDriver(&DxgkrnlServiceName);
    if (NT_SUCCESS(Status))
    {
        DxgkrnlLoadedHere = TRUE;
    }
    else
    {
        /* If DXGKrnl is already loaded ZwLoadDriver fails, but the device is there */
        DPRINT1("Displib: ZwLoadDriver(DXGKrnl) devolvio 0x%lx, se sigue si el device existe\r\n", Status);
    }

    /* Go ahead and grab the DxgkrnlDeviceObject */
    RtlInitUnicodeString(&DeviceName, L"\\Device\\DxgKrnl");
    Status = IoGetDeviceObjectPointer(&DeviceName,
                                      FILE_ALL_ACCESS,
                                      &FileObject,
                                      &DxgkrnlDeviceObject);
    if (Status != STATUS_SUCCESS)
    {
        DPRINT1("Displib: IoGetDeviceObjectPointer(\\Device\\DxgKrnl) fallo 0x%lx\r\n", Status);
        if (DxgkrnlLoadedHere)
        {
            RDDM_UnloadDxgkrnl(&DxgkrnlServiceName);
        }
        return Status;
    }

    /* Grab a function pointer to DpiInitialize via IOCTRL */
    KeInitializeEvent(&Event, NotificationEvent, 0);
    Irp = IoBuildDeviceIoControlRequest(RDDM_FindIoControlCode(),
                                        DxgkrnlDeviceObject,
                                        NULL,
                                        0,
                                        &DpiInitialize,
                                        sizeof(DpiInitialize),
                                        TRUE,
                                        &Event,
                                        &IoStatusBlock);

    /* Can't continue without being able to call this routine */
    if (!Irp)
    {
      DPRINT1("Displib: IoBuildDeviceIoControlRequest no devolvio IRP\r\n");
      Status = STATUS_INSUFFICIENT_RESOURCES;
      ObDereferenceObject(FileObject);
      if (DxgkrnlLoadedHere)
      {
          RDDM_UnloadDxgkrnl(&DxgkrnlServiceName);
      }
      return Status;
    }

    Status = IofCallDriver(DxgkrnlDeviceObject, Irp);
    if (Status == STATUS_PENDING)
    {
        /* The IOCTL was queued: the event is signaled when it completes */
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
    }
    Status = IoStatusBlock.Status;
    ObDereferenceObject(FileObject);

    /* Execute the thing */
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Displib: IOCTL_VIDEO_DDI_FUNC_REGISTER fallo 0x%lx\r\n", Status);
        if (DxgkrnlLoadedHere)
        {
            RDDM_UnloadDxgkrnl(&DxgkrnlServiceName);
        }
        return Status;
    }

    DPRINT1("Displib: Custom RDDM Driver has passed - IOCTL_VIDEO_DDI_FUNC_REGISTER sent\r\n");
    Status = DpiInitialize(DriverObject, RegistryPath, DriverInitializationData);
    DPRINT1("Displib: return from DpiInitialize: 0x%lx\r\n", Status);
    return Status;
}

#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WIN8)

NTSTATUS
DxgkInitializeDisplayOnlyDriver(
  _In_ PDRIVER_OBJECT              DriverObject,
  _In_ PUNICODE_STRING             RegistryPath,
  _In_ PKMDDOD_INITIALIZATION_DATA KmdDodInitializationData)
{
    DRIVER_INITIALIZATION_DATA InitData;

    RddmChoice = KmDod;

    if (!KmdDodInitializationData)
        return STATUS_INVALID_PARAMETER;

    /*
     * El layout de KMDDOD no es el de WDDM completo, asi que la conversion
     * se hace campo a campo. Con un cast los callbacks de VidPn
     * (CommitVidPn y PresentDisplayOnly) acababan en los offsets de otros
     * campos y dxgkrnl nunca llamaba al miniport.
     */
    RtlZeroMemory(&InitData, sizeof(InitData));

    InitData.Version = KmdDodInitializationData->Version;
    InitData.DxgkDdiAddDevice = KmdDodInitializationData->DxgkDdiAddDevice;
    InitData.DxgkDdiStartDevice = KmdDodInitializationData->DxgkDdiStartDevice;
    InitData.DxgkDdiStopDevice = KmdDodInitializationData->DxgkDdiStopDevice;
    InitData.DxgkDdiRemoveDevice = KmdDodInitializationData->DxgkDdiRemoveDevice;
    InitData.DxgkDdiDispatchIoRequest = KmdDodInitializationData->DxgkDdiDispatchIoRequest;
    InitData.DxgkDdiInterruptRoutine = KmdDodInitializationData->DxgkDdiInterruptRoutine;
    InitData.DxgkDdiDpcRoutine = KmdDodInitializationData->DxgkDdiDpcRoutine;
    InitData.DxgkDdiQueryChildRelations = KmdDodInitializationData->DxgkDdiQueryChildRelations;
    InitData.DxgkDdiQueryChildStatus = KmdDodInitializationData->DxgkDdiQueryChildStatus;
    InitData.DxgkDdiQueryDeviceDescriptor = KmdDodInitializationData->DxgkDdiQueryDeviceDescriptor;
    InitData.DxgkDdiSetPowerState = KmdDodInitializationData->DxgkDdiSetPowerState;
    InitData.DxgkDdiNotifyAcpiEvent = KmdDodInitializationData->DxgkDdiNotifyAcpiEvent;
    InitData.DxgkDdiResetDevice = KmdDodInitializationData->DxgkDdiResetDevice;
    InitData.DxgkDdiUnload = KmdDodInitializationData->DxgkDdiUnload;
    InitData.DxgkDdiQueryInterface = KmdDodInitializationData->DxgkDdiQueryInterface;
    InitData.DxgkDdiControlEtwLogging = KmdDodInitializationData->DxgkDdiControlEtwLogging;
    InitData.DxgkDdiQueryAdapterInfo = KmdDodInitializationData->DxgkDdiQueryAdapterInfo;
    InitData.DxgkDdiSetPalette = KmdDodInitializationData->DxgkDdiSetPalette;
    InitData.DxgkDdiSetPointerPosition = KmdDodInitializationData->DxgkDdiSetPointerPosition;
    InitData.DxgkDdiSetPointerShape = KmdDodInitializationData->DxgkDdiSetPointerShape;
    InitData.DxgkDdiEscape = KmdDodInitializationData->DxgkDdiEscape;
    InitData.DxgkDdiCollectDbgInfo = KmdDodInitializationData->DxgkDdiCollectDbgInfo;
    InitData.DxgkDdiIsSupportedVidPn = KmdDodInitializationData->DxgkDdiIsSupportedVidPn;
    InitData.DxgkDdiRecommendFunctionalVidPn = KmdDodInitializationData->DxgkDdiRecommendFunctionalVidPn;
    InitData.DxgkDdiEnumVidPnCofuncModality = KmdDodInitializationData->DxgkDdiEnumVidPnCofuncModality;
    InitData.DxgkDdiSetVidPnSourceVisibility = KmdDodInitializationData->DxgkDdiSetVidPnSourceVisibility;
    InitData.DxgkDdiCommitVidPn = KmdDodInitializationData->DxgkDdiCommitVidPn;
    InitData.DxgkDdiUpdateActiveVidPnPresentPath = KmdDodInitializationData->DxgkDdiUpdateActiveVidPnPresentPath;
    InitData.DxgkDdiRecommendMonitorModes = KmdDodInitializationData->DxgkDdiRecommendMonitorModes;
    InitData.DxgkDdiGetScanLine = KmdDodInitializationData->DxgkDdiGetScanLine;
    InitData.DxgkDdiQueryVidPnHWCapability = KmdDodInitializationData->DxgkDdiQueryVidPnHWCapability;
    InitData.DxgkDdiStopDeviceAndReleasePostDisplayOwnership = KmdDodInitializationData->DxgkDdiStopDeviceAndReleasePostDisplayOwnership;
    InitData.DxgkDdiSystemDisplayEnable = KmdDodInitializationData->DxgkDdiSystemDisplayEnable;
    InitData.DxgkDdiSystemDisplayWrite = KmdDodInitializationData->DxgkDdiSystemDisplayWrite;
    InitData.DxgkDdiGetChildContainerId = KmdDodInitializationData->DxgkDdiGetChildContainerId;
    InitData.DxgkDdiSetPowerComponentFState = KmdDodInitializationData->DxgkDdiSetPowerComponentFState;
    InitData.DxgkDdiPowerRuntimeControlRequest = KmdDodInitializationData->DxgkDdiPowerRuntimeControlRequest;
    InitData.DxgkDdiNotifySurpriseRemoval = KmdDodInitializationData->DxgkDdiNotifySurpriseRemoval;
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_0)
    InitData.DxgkDdiPowerRuntimeSetDeviceHandle = KmdDodInitializationData->DxgkDdiPowerRuntimeSetDeviceHandle;
#endif
    InitData.DxgkDdiPresentDisplayOnly = KmdDodInitializationData->DxgkDdiPresentDisplayOnly;
    InitData.DxgkDdiQueryDisplayConfig = KmdDodInitializationData->DxgkDdiQueryDisplayConfig;
    InitData.DxgkDdiPresentSurface = KmdDodInitializationData->DxgkDdiPresentSurface;

    return DxgkInitialize(DriverObject, RegistryPath, &InitData);
}

#endif
