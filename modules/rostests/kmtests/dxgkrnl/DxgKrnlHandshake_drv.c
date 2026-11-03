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

static
ULONG
TestRequestOsNddiVersion(
    _In_ PDEVICE_OBJECT DeviceObject)
{
    ULONG OsNddiVersion = 0;
    IO_STATUS_BLOCK IoStatusBlock;
    KEVENT Event;
    PIRP Irp;
    NTSTATUS Status;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);

    Irp = IoBuildDeviceIoControlRequest(IOCTL_VIDEO_DDI_GET_OS_NDDI_VERSION,
                                        DeviceObject,
                                        NULL,
                                        0,
                                        &OsNddiVersion,
                                        sizeof(OsNddiVersion),
                                        FALSE,
                                        &Event,
                                        &IoStatusBlock);
    if (!Irp)
    {
        ok(FALSE, "IoBuildDeviceIoControlRequest(IOCTL_VIDEO_DDI_GET_OS_NDDI_VERSION) failed\n");
        return 0;
    }

    Status = IofCallDriver(DeviceObject, Irp);
    ok_eq_hex(Status, STATUS_SUCCESS);

    /* El IOCTL se completa de forma asincrona: el IO_STATUS_BLOCK se
       escribe y el evento se senala al completarse el IRP, no al devolver la
       llamada, asi que hay que esperar antes de leerlos. */
    Status = KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
    ok_eq_hex(Status, STATUS_SUCCESS);

    ok_eq_hex(IoStatusBlock.Status, STATUS_SUCCESS);
    ok_eq_ulong(IoStatusBlock.Information, sizeof(OsNddiVersion));

    return OsNddiVersion;
}

static ULONG MiniportAddDeviceCalls;
static ULONG MiniportStartDeviceCalls;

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

    MiniportStartDeviceCalls++;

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

    /* El IOCTL se completa de forma asincrona: hay que esperar al evento
       antes de leer el IO_STATUS_BLOCK. */
    Status = KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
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
    InitData.DxgkDdiAddDevice = TestMiniportAddDevice;
    InitData.DxgkDdiStartDevice = TestMiniportStartDevice;

    /* Por debajo del minimo admitido (WDDM 1.0 = 0x1000) se rechaza. */
    MiniportAddDeviceCalls = 0;
    MiniportStartDeviceCalls = 0;
    InitData.Version = 0x0FFF;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_NOT_SUPPORTED);
    ok_eq_ulong(MiniportAddDeviceCalls, 0);
    ok_eq_ulong(MiniportStartDeviceCalls, 0);

    /* Las generaciones negociadas (WDDM 1.0/1.1/1.2 y Vista) pasan el
       registro. Los contadores se reinician entre casos porque
       DpiInitialize vuelve a instalar los dispatches y a recrear el
       adaptador sintetico en cada llamada. */
    InitData.Version = DXGKDDI_INTERFACE_VERSION_WDDM1_0;
    MiniportAddDeviceCalls = 0;
    MiniportStartDeviceCalls = 0;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_ulong(MiniportAddDeviceCalls, 1);
    ok_eq_ulong(MiniportStartDeviceCalls, 1);

    InitData.Version = DXGKDDI_INTERFACE_VERSION_WDDM1_1;
    MiniportAddDeviceCalls = 0;
    MiniportStartDeviceCalls = 0;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_ulong(MiniportAddDeviceCalls, 1);
    ok_eq_ulong(MiniportStartDeviceCalls, 1);

    InitData.Version = DXGKDDI_INTERFACE_VERSION_WDDM1_2;
    MiniportAddDeviceCalls = 0;
    MiniportStartDeviceCalls = 0;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_ulong(MiniportAddDeviceCalls, 1);
    ok_eq_ulong(MiniportStartDeviceCalls, 1);

    InitData.Version = DXGKDDI_INTERFACE_VERSION_VISTA;
    InitData.DxgkDdiAddDevice = NULL;
    MiniportAddDeviceCalls = 0;
    MiniportStartDeviceCalls = 0;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
    ok_eq_ulong(MiniportAddDeviceCalls, 0);
    ok_eq_ulong(MiniportStartDeviceCalls, 0);

    SavedAddDevice = DriverObject->DriverExtension->AddDevice;
    SavedUnload = DriverObject->DriverUnload;

    InitData.DxgkDdiAddDevice = TestMiniportAddDevice;
    MiniportAddDeviceCalls = 0;
    MiniportStartDeviceCalls = 0;
    Status = DpiInitialize(DriverObject, (PUNICODE_STRING)RegistryPath, &InitData);
    ok_eq_hex(Status, STATUS_SUCCESS);

    /* El DriverObject que se pasa es el del miniport: DpiInitialize no debe
       tocarlo, los dispatches se instalan en el DriverObject de dxgkrnl. */
    ok(DriverObject->DriverExtension->AddDevice == SavedAddDevice,
       "DpiInitialize installed its AddDevice in the miniport DriverObject\n");
    ok(DriverObject->DriverUnload == SavedUnload,
       "DpiInitialize installed its unload routine in the miniport DriverObject\n");

    /* Al registrarse el miniport, dxgkrnl crea el adaptador sintetico y le
       pasa por AddDevice y StartDevice. */
    ok_eq_ulong(MiniportAddDeviceCalls, 1);
    ok_eq_ulong(MiniportStartDeviceCalls, 1);

    /* La version de NDDI que publica el kernel: la del ABI del kernel, no la
       del DDI del miniport que se acaba de negociar arriba. Tiene que ser una
       de las oficiales (ver d3dukmdt.h) y, sobre todo, tiene que ser la que
       el kernel dice en runtime (RtlGetNtDdiVersion): si dxgkrnl devolviera
       la de su propia compilacion (0x06000000 en la variante 0x600), el valor
       no seria el del kernel que esta corriendo (0x05020400). */
    {
        ULONG OsNddiVersion = TestRequestOsNddiVersion(DeviceObject);
        ULONG KernelNddiVersion = 0;

        RtlGetNtDdiVersion(&KernelNddiVersion);

        ok(IS_OFFICIAL_NDDI_VERSION(OsNddiVersion),
           "OsNddiVersion = 0x%lx, expected one of the official NDDI versions\n",
           OsNddiVersion);
        ok_eq_ulong(OsNddiVersion, KernelNddiVersion);
    }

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
