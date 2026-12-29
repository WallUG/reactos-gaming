/*
 * PROJECT:     ReactOS Gaming (NT6) NTFS driver
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The NtfsTxf* functions for a kernel without a transaction manager
 *
 * LiberNT implements transactional NTFS in txf.c over its kernel transaction
 * manager, which this kernel does not have. No file object can carry a
 * transaction here, so these are the paths that txf.c takes without one, and
 * the volumes do not report FILE_SUPPORTS_TRANSACTIONS.
 */

#include "ntfspch.h"

VOID
NtfsTxfInitializeVolume(_Inout_ PVolumeContextBlock VolCB)
{
    ExInitializeFastMutex(&VolCB->TxfMutex);
    InitializeListHead(&VolCB->TxfTransactions);
    VolCB->TxfActiveCount = 0;
    VolCB->TxfNextId = 0;
    VolCB->TxfStagingLock.Value = 0;
    VolCB->TxfStagingReady = FALSE;
    RtlInitEmptyUnicodeString(&VolCB->TxfDeviceName, NULL, 0);
    VolCB->TxfRecoveryThread = NULL;
    VolCB->TxfRecoveryPending = FALSE;
}

BOOLEAN
NtfsTxfVolumeSupported(_In_ PVolumeContextBlock VolCB)
{
    UNREFERENCED_PARAMETER(VolCB);
    return FALSE;
}

NTSTATUS
NtfsTxfPrepareCreate(_In_ PDEVICE_OBJECT VolumeDeviceObject,
                     _In_ PIRP Irp,
                     _Inout_ PNTFS_TXF_OPEN Open)
{
    UNREFERENCED_PARAMETER(VolumeDeviceObject);
    UNREFERENCED_PARAMETER(Irp);
    UNREFERENCED_PARAMETER(Open);
    return STATUS_SUCCESS;
}

NTSTATUS
NtfsTxfCheckOpen(_In_ PVolumeContextBlock VolCB,
                 _Inout_ PFileContextBlock FileCB,
                 _In_ PIO_STACK_LOCATION IrpSp,
                 _Inout_ PNTFS_TXF_OPEN Open)
{
    UNREFERENCED_PARAMETER(VolCB);
    UNREFERENCED_PARAMETER(FileCB);
    UNREFERENCED_PARAMETER(IrpSp);
    ASSERT(Open->Txf == NULL);
    return STATUS_SUCCESS;
}

VOID
NtfsTxfReleaseOpen(_Inout_ PNTFS_TXF_OPEN Open)
{
    ASSERT(Open->Txf == NULL && Open->LogicalName.Buffer == NULL);
    UNREFERENCED_PARAMETER(Open);
}

VOID
NtfsTxfReleaseFileContext(_In_ PVolumeContextBlock VolCB,
                          _Inout_ PFileContextBlock FileCB)
{
    UNREFERENCED_PARAMETER(VolCB);
    ASSERT(FileCB->Txf == NULL);
    UNREFERENCED_PARAMETER(FileCB);
}

VOID
NtfsTxfCleanup(_In_ PVolumeContextBlock VolCB,
               _Inout_ PFileContextBlock FileCB)
{
    UNREFERENCED_PARAMETER(VolCB);
    UNREFERENCED_PARAMETER(FileCB);
}

NTSTATUS
NtfsTxfSetDisposition(_In_ PVolumeContextBlock VolCB,
                      _Inout_ PFileContextBlock FileCB,
                      _In_ ULONG Flags,
                      _Out_ PBOOLEAN Handled)
{
    UNREFERENCED_PARAMETER(VolCB);
    UNREFERENCED_PARAMETER(FileCB);
    UNREFERENCED_PARAMETER(Flags);
    *Handled = FALSE;
    return STATUS_SUCCESS;
}

NTSTATUS
NtfsTxfRename(_In_ PVolumeContextBlock VolCB,
              _Inout_ PFileContextBlock FileCB,
              _In_opt_ PFileContextBlock TargetFileCB,
              _In_ PCUNICODE_STRING LeafName,
              _In_ BOOLEAN ReplaceIfExists,
              _In_ BOOLEAN Link)
{
    UNREFERENCED_PARAMETER(VolCB);
    UNREFERENCED_PARAMETER(FileCB);
    UNREFERENCED_PARAMETER(TargetFileCB);
    UNREFERENCED_PARAMETER(LeafName);
    UNREFERENCED_PARAMETER(ReplaceIfExists);
    UNREFERENCED_PARAMETER(Link);

    /* Only called for a handle that belongs to a transaction */
    ASSERT(FALSE);
    return STATUS_TRANSACTION_NOT_ACTIVE;
}

NTSTATUS
NtfsTxfCheckNewName(_In_ PVolumeContextBlock VolCB,
                    _In_ PCUNICODE_STRING NewName)
{
    UNREFERENCED_PARAMETER(VolCB);
    UNREFERENCED_PARAMETER(NewName);
    return STATUS_SUCCESS;
}

PCUNICODE_STRING
NtfsTxfDisplayName(_In_ PFileContextBlock FileCB)
{
    return &FileCB->FileName;
}

NTSTATUS
NtfsTxfNormalizedName(_In_ PVolumeContextBlock VolCB,
                      _In_ PFileContextBlock FileCB,
                      _Out_writes_(Capacity) PWCHAR Path,
                      _In_ ULONG Capacity,
                      _Out_ PULONG PathLength)
{
    UNREFERENCED_PARAMETER(VolCB);
    UNREFERENCED_PARAMETER(FileCB);
    UNREFERENCED_PARAMETER(Path);
    UNREFERENCED_PARAMETER(Capacity);

    /* Only called for a handle that belongs to a transaction */
    ASSERT(FALSE);
    *PathLength = 0;
    return STATUS_TRANSACTION_NOT_ACTIVE;
}

BOOLEAN
NtfsTxfKeepDirectoryEntry(_In_ PVolumeContextBlock VolCB,
                          _In_ PFileContextBlock FileCB,
                          _In_reads_(NameLength) PCWSTR Name,
                          _In_ USHORT NameLength)
{
    UNREFERENCED_PARAMETER(VolCB);
    UNREFERENCED_PARAMETER(FileCB);
    UNREFERENCED_PARAMETER(Name);
    UNREFERENCED_PARAMETER(NameLength);
    return TRUE;
}

NTSTATUS
NtfsTxfNextDirectoryEntry(_In_ PVolumeContextBlock VolCB,
                          _Inout_ PFileContextBlock FileCB,
                          _In_opt_ PUNICODE_STRING FileNameFilter,
                          _In_ FILE_INFORMATION_CLASS InformationClass,
                          _Out_writes_bytes_(*Length) PVOID Buffer,
                          _Inout_ PULONG Length,
                          _Out_ PULONG EntrySize)
{
    UNREFERENCED_PARAMETER(VolCB);
    UNREFERENCED_PARAMETER(FileCB);
    UNREFERENCED_PARAMETER(FileNameFilter);
    UNREFERENCED_PARAMETER(InformationClass);
    UNREFERENCED_PARAMETER(Buffer);
    UNREFERENCED_PARAMETER(Length);
    UNREFERENCED_PARAMETER(EntrySize);
    return STATUS_NO_MORE_FILES;
}
