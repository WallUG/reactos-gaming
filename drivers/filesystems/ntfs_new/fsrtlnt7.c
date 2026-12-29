/*
 * PROJECT:     ReactOS Gaming (NT6) NTFS driver
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     FsRtl routines that the kernel exports from NT 6.1 and 6.2 on
 *
 * They come from the kernel of LiberNT and live in the driver, so the kernel
 * keeps the exports of NT 6.0.
 */

#include "ntfspch.h"

BOOLEAN
NTAPI
FsRtlOplockIsSharedRequest(
    _In_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PREQUEST_OPLOCK_INPUT_BUFFER Input;

    PAGED_CODE();

    if (Stack->MajorFunction != IRP_MJ_FILE_SYSTEM_CONTROL) return FALSE;

    if (Stack->Parameters.FileSystemControl.FsControlCode ==
        FSCTL_REQUEST_OPLOCK_LEVEL_2)
    {
        return TRUE;
    }

    if (Stack->Parameters.FileSystemControl.FsControlCode !=
        FSCTL_REQUEST_OPLOCK)
    {
        return FALSE;
    }

    if (Stack->Parameters.FileSystemControl.InputBufferLength <
        sizeof(REQUEST_OPLOCK_INPUT_BUFFER))
    {
        return FALSE;
    }

    Input = (PREQUEST_OPLOCK_INPUT_BUFFER)Irp->AssociatedIrp.SystemBuffer;
    if (Input == NULL) return FALSE;

    if (!FlagOn(Input->Flags, REQUEST_OPLOCK_INPUT_FLAG_REQUEST)) return FALSE;

    return FlagOn(Input->RequestedOplockLevel, OPLOCK_LEVEL_CACHE_WRITE) ?
        FALSE : TRUE;
}

BOOLEAN
NTAPI
FsRtlCheckLockForOplockRequest(
    _In_ PFILE_LOCK FileLock,
    _In_ PLARGE_INTEGER AllocationSize)
{
    UNREFERENCED_PARAMETER(AllocationSize);

    return !FsRtlAreThereCurrentFileLocks(FileLock);
}

static
NTSTATUS
FsRtlpQueryStorageProperty(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ STORAGE_PROPERTY_ID PropertyId,
    _Out_writes_bytes_(Length) PVOID Descriptor,
    _In_ ULONG Length)
{
    STORAGE_PROPERTY_QUERY Query;
    IO_STATUS_BLOCK IoStatus;
    KEVENT Event;
    PIRP Irp;
    NTSTATUS Status;

    RtlZeroMemory(&Query, sizeof(Query));
    Query.PropertyId = PropertyId;
    Query.QueryType = PropertyStandardQuery;

    RtlZeroMemory(Descriptor, Length);
    KeInitializeEvent(&Event, NotificationEvent, FALSE);

    Irp = IoBuildDeviceIoControlRequest(IOCTL_STORAGE_QUERY_PROPERTY,
                                        DeviceObject,
                                        &Query,
                                        sizeof(Query),
                                        Descriptor,
                                        Length,
                                        FALSE,
                                        &Event,
                                        &IoStatus);

    if (Irp == NULL) return STATUS_INSUFFICIENT_RESOURCES;

    Status = IoCallDriver(DeviceObject, Irp);

    if (Status == STATUS_PENDING)
    {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = IoStatus.Status;
    }

    return Status;
}

static
NTSTATUS
FsRtlpQueryPartitionStart(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Out_ PULONGLONG Start)
{
    PARTITION_INFORMATION_EX Partition;
    IO_STATUS_BLOCK IoStatus;
    KEVENT Event;
    PIRP Irp;
    NTSTATUS Status;

    PAGED_CODE();

    *Start = 0;
    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Irp = IoBuildDeviceIoControlRequest(IOCTL_DISK_GET_PARTITION_INFO_EX,
                                        DeviceObject,
                                        NULL,
                                        0,
                                        &Partition,
                                        sizeof(Partition),
                                        FALSE,
                                        &Event,
                                        &IoStatus);
    if (Irp == NULL) return STATUS_INSUFFICIENT_RESOURCES;

    Status = IoCallDriver(DeviceObject, Irp);
    if (Status == STATUS_PENDING)
    {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = IoStatus.Status;
    }
    if (NT_SUCCESS(Status) && IoStatus.Information < sizeof(Partition)) Status = STATUS_INFO_LENGTH_MISMATCH;
    if (NT_SUCCESS(Status)) *Start = (ULONGLONG)Partition.StartingOffset.QuadPart;
    return Status;
}

NTSTATUS
NTAPI
FsRtlGetSectorSizeInformation(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Out_ PFILE_FS_SECTOR_SIZE_INFORMATION SectorSizeInfo)
{
    STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR Alignment;
    DEVICE_SEEK_PENALTY_DESCRIPTOR SeekPenalty;
    DEVICE_TRIM_DESCRIPTOR Trim;
    ULONGLONG PartitionStart;
    NTSTATUS Status;

    PAGED_CODE();

    if ((DeviceObject == NULL) || (SectorSizeInfo == NULL))
    {
        return STATUS_INVALID_PARAMETER;
    }

    Status = FsRtlpQueryStorageProperty(DeviceObject,
                                        StorageAccessAlignmentProperty,
                                        &Alignment,
                                        sizeof(Alignment));

    if (!NT_SUCCESS(Status)) return Status;

    if ((Alignment.BytesPerLogicalSector == 0) ||
        (Alignment.BytesPerPhysicalSector == 0))
    {
        return STATUS_INVALID_DEVICE_REQUEST;
    }

    RtlZeroMemory(SectorSizeInfo, sizeof(*SectorSizeInfo));

    SectorSizeInfo->LogicalBytesPerSector = Alignment.BytesPerLogicalSector;
    SectorSizeInfo->PhysicalBytesPerSectorForAtomicity =
        Alignment.BytesPerPhysicalSector;
    SectorSizeInfo->PhysicalBytesPerSectorForPerformance =
        Alignment.BytesPerPhysicalSector;
    SectorSizeInfo->FileSystemEffectivePhysicalBytesPerSectorForAtomicity =
        Alignment.BytesPerPhysicalSector;
    SectorSizeInfo->ByteOffsetForSectorAlignment =
        Alignment.BytesOffsetForSectorAlignment;
    SectorSizeInfo->ByteOffsetForPartitionAlignment = SSINFO_OFFSET_UNKNOWN;

    if (Alignment.BytesOffsetForSectorAlignment == 0)
    {
        SectorSizeInfo->Flags |= SSINFO_FLAGS_ALIGNED_DEVICE;
    }

    if (Alignment.BytesOffsetForSectorAlignment != SSINFO_OFFSET_UNKNOWN &&
        NT_SUCCESS(FsRtlpQueryPartitionStart(DeviceObject, &PartitionStart)))
    {
        ULONG Physical = Alignment.BytesPerPhysicalSector;
        ULONG Offset = (ULONG)((Physical - ((PartitionStart + Physical - Alignment.BytesOffsetForSectorAlignment % Physical) %
                                            Physical)) % Physical);

        ASSERT(Offset < Physical);
        SectorSizeInfo->ByteOffsetForPartitionAlignment = Offset;
        if (Offset == 0)
        {
            SectorSizeInfo->Flags |= SSINFO_FLAGS_PARTITION_ALIGNED_ON_DEVICE;
        }
    }

    if (NT_SUCCESS(FsRtlpQueryStorageProperty(DeviceObject,
                                              StorageDeviceSeekPenaltyProperty,
                                              &SeekPenalty,
                                              sizeof(SeekPenalty))) &&
        !SeekPenalty.IncursSeekPenalty)
    {
        SectorSizeInfo->Flags |= SSINFO_FLAGS_NO_SEEK_PENALTY;
    }

    if (NT_SUCCESS(FsRtlpQueryStorageProperty(DeviceObject,
                                              StorageDeviceTrimProperty,
                                              &Trim,
                                              sizeof(Trim))) &&
        Trim.TrimEnabled)
    {
        SectorSizeInfo->Flags |= SSINFO_FLAGS_TRIM_ENABLED;
    }

    return STATUS_SUCCESS;
}
