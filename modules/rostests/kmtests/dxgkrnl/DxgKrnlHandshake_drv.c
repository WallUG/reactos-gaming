/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the DxgKrnl <-> miniport handshake of the RDDM contract
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>
#include <windef.h>
#include <d3dkmddi.h>
#include <dispmprt.h>
#include <reactos/rddm/rddm_private.h>

#define NDEBUG
#include <debug.h>

typedef NTSTATUS (*PDPI_INITIALIZE)(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PDRIVER_INITIALIZATION_DATA DriverInitializationData);

static ULONG MiniportAddDeviceCalls;

static
NTSTATUS
NTAPI
TestMiniportAddDevice(
    _In_ CONST PDEVICE_OBJECT PhysicalDeviceObject,
    _Out_ PVOID *MiniportDeviceContext)
{
    UNREFERENCED_PARAMETER(PhysicalDeviceObject);

    MiniportAddDeviceCalls++;

    if (MiniportDeviceContext)
        *MiniportDeviceContext = (PVOID)0xD0D0D0D0;

    return STATUS_SUCCESS;
}

static
NTSTATUS
NTAPI
TestMiniportStartDevice(
    _In_ CONST PVOID MiniportDeviceContext,
    _In_ PDXGK_START_INFO DxgkStartInfo,
    _In_ PDXGKRNL_INTERFACE DxgkInterface,
    _Out_ PULONG NumberOfVideoPresentSources,
    _Out_ PULONG NumberOfVideoPresentChildren)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(DxgkStartInfo);
    UNREFERENCED_PARAMETER(DxgkInterface);

    if (NumberOfVideoPresentSources)
        *NumberOfVideoPresentSources = 1;
    if (NumberOfVideoPresentChildren)
        *NumberOfVideoPresentChildren = 1;

    return STATUS_SUCCESS;
}

static
PDPI_INITIALIZE
TestRequestDpiInitialize(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ BOOLEAN InternalDeviceIoControl)
{
    PDPI_INITIALIZE DpiInitialize = NULL;
    IO_STATUS_BLOCK IoStatusBlock;
    KEVENT Event;
    PIRP Irp;
    NTSTATUS Status;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);

    Irp = IoBuildDeviceIoControlRequest(IOCTL_VIDEO_DDI_FUNC_REGISTER,
                                        DeviceObject,
                                        NULL,
                                        0,
                                        &DpiInitialize,
                                        sizeof(DpiInitialize),
                                        InternalDeviceIoControl,
                                        &Event,
                                        &IoStatusBlock);
    if (!Irp)
    {
        ok(FALSE, "IoBuildDeviceIoControlRequest(IOCTL_VIDEO_DDI_FUNC_REGISTER) failed\n");
        return NULL;
    }

    Status = IofCallDriver(DeviceObject, Irp);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_hex(IoStatusBlock.Status, STATUS_SUCCESS);
    ok_eq_ulong(IoStatusBlock.Information, sizeof(DpiInitialize));

    if (!DpiInitialize)
    {
        ok(FALSE, "The IOCTL did not return a DpiInitialize pointer\n");
        return NULL;
    }

    ok((ULONG_PTR)DpiInitialize > MM_USER_PROBE_ADDRESS,
       "DpiInitialize = %p, expected a kernel address\n",
       (PVOID)DpiInitialize);

    return DpiInitialize;
}

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    UNICODE_STRING ServiceName =
        RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\DXGKrnl");
    UNICODE_STRING ControlDeviceName = RTL_CONSTANT_STRING(L"\\Device\\DxgKrnl");
    DRIVER_INITIALIZATION_DATA InitData;
    PDPI_INITIALIZE DpiInitialize;
    PDRIVER_ADD_DEVICE SavedAddDevice;
    PDRIVER_UNLOAD SavedUnload;
    PFILE_OBJECT FileObject = NULL;
    PDEVICE_OBJECT DeviceObject = NULL;
    PDEVICE_OBJECT FakePdo = NULL;
    PDEVICE_OBJECT Fdo = NULL;
    PDEVICE_OBJECT Device;
    NTSTATUS Status;
    BOOLEAN LoadedHere = FALSE;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"DxgKrnlHandshake";

    Status = ZwLoadDriver(&ServiceName);
    if (Status == STATUS_SUCCESS)
    {
        LoadedHere = TRUE;
    }
    else if (Status != STATUS_IMAGE_ALREADY_LOADED)
    {
        ok(FALSE, "ZwLoadDriver(DXGKrnl) failed with status 0x%lx\n", Status);
        return STATUS_SUCCESS;
    }

    Status = IoGetDeviceObjectPointer(&ControlDeviceName,
                                      FILE_ALL_ACCESS,
                                      &FileObject,
                                      &DeviceObject);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto cleanup;

    DpiInitialize = TestRequestDpiInitialize(DeviceObject, FALSE);
    if (!DpiInitialize)
        goto cleanup;

    DpiInitialize = TestRequestDpiInitialize(DeviceObject, TRUE);
    if (!DpiInitialize)
        goto cleanup;

    RtlZeroMemory(&InitData, sizeof(InitData));
    InitData.Version = 0x1000;
    InitData.DxgkDdiAddDevice = TestMiniportAddDevice;
    InitData.DxgkDdiStartDevice = TestMiniportStartDevice;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_NOT_SUPPORTED);

    InitData.Version = DXGKDDI_INTERFACE_VERSION_VISTA;
    InitData.DxgkDdiAddDevice = NULL;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);

    SavedAddDevice = DriverObject->DriverExtension->AddDevice;
    SavedUnload = DriverObject->DriverUnload;

    InitData.DxgkDdiAddDevice = TestMiniportAddDevice;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_SUCCESS);

    ok(DriverObject->DriverExtension->AddDevice != SavedAddDevice,
       "DpiInitialize did not install the AddDevice of DxgKrnl\n");
    ok(DriverObject->DriverUnload != SavedUnload,
       "DpiInitialize did not install the unload routine of DxgKrnl\n");

    Status = IoCreateDevice(DriverObject,
                            0,
                            NULL,
                            FILE_DEVICE_UNKNOWN,
                            0,
                            FALSE,
                            &FakePdo);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto restore;

    Status = DriverObject->DriverExtension->AddDevice(DriverObject, FakePdo);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_ulong(MiniportAddDeviceCalls, 1);

    for (Device = DriverObject->DeviceObject; Device; Device = Device->NextDevice)
    {
        if (Device != FakePdo)
        {
            Fdo = Device;
            break;
        }
    }
    ok(Fdo != NULL, "DxgKrnl did not create the FDO of the adapter\n");

restore:
    DriverObject->DriverExtension->AddDevice = SavedAddDevice;
    DriverObject->DriverUnload = SavedUnload;

    if (Fdo)
        IoDeleteDevice(Fdo);
    if (FakePdo)
        IoDeleteDevice(FakePdo);

cleanup:
    if (FileObject)
        ObDereferenceObject(FileObject);

    if (LoadedHere)
    {
        Status = ZwUnloadDriver(&ServiceName);
        ok_eq_hex(Status, STATUS_SUCCESS);
    }

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
