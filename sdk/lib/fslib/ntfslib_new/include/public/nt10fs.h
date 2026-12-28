/*
 * PROJECT:     ReactOS Gaming (NT6) NTFS driver
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Declarations later than NT 6.0 that the driver of LiberNT uses
 *
 * The driver is built for the kernel structures of NT 6.0. These are only the
 * types and codes of requests that newer programs send; they come from the
 * headers of LiberNT.
 */

#pragma once

/* This kernel has no pool that forbids execution */
#define NonPagedPoolNx NonPagedPool

/* The first field is a union with the flags of FileRenameInformationEx */
#define NtfsRenameFlags(Information) (*(PULONG)(Information))

/* Information classes, with the values of Windows */
#define FileIdInformation                          ((FILE_INFORMATION_CLASS)59)
#define FileDispositionInformationEx               ((FILE_INFORMATION_CLASS)64)
#define FileRenameInformationEx                    ((FILE_INFORMATION_CLASS)65)
#define FileStatInformation                        ((FILE_INFORMATION_CLASS)68)
#define FileStatLxInformation                      ((FILE_INFORMATION_CLASS)70)
#define FileCaseSensitiveInformation               ((FILE_INFORMATION_CLASS)71)
#define FileFsSectorSizeInformation                ((FS_INFORMATION_CLASS)11)
#define FileFsFullSizeInformationEx                ((FS_INFORMATION_CLASS)14)

#ifndef FILE_CS_FLAG_CASE_SENSITIVE_DIR
#define FILE_CS_FLAG_CASE_SENSITIVE_DIR     0x00000001
#endif
#ifndef FILE_DISPOSITION_DELETE
#define FILE_DISPOSITION_DELETE                     0x00000001
#endif
#ifndef FILE_DISPOSITION_FORCE_IMAGE_SECTION_CHECK
#define FILE_DISPOSITION_FORCE_IMAGE_SECTION_CHECK  0x00000004
#endif
#ifndef FILE_DISPOSITION_IGNORE_READONLY_ATTRIBUTE
#define FILE_DISPOSITION_IGNORE_READONLY_ATTRIBUTE  0x00000010
#endif
#ifndef FILE_DISPOSITION_ON_CLOSE
#define FILE_DISPOSITION_ON_CLOSE                   0x00000008
#endif
#ifndef FILE_DISPOSITION_POSIX_SEMANTICS
#define FILE_DISPOSITION_POSIX_SEMANTICS            0x00000002
#endif
#ifndef FILE_RENAME_FORCE_RESIZE_SR
#define FILE_RENAME_FORCE_RESIZE_SR                       0x00000180
#endif
#ifndef FILE_RENAME_IGNORE_READONLY_ATTRIBUTE
#define FILE_RENAME_IGNORE_READONLY_ATTRIBUTE             0x00000040
#endif
#ifndef FILE_RENAME_POSIX_SEMANTICS
#define FILE_RENAME_POSIX_SEMANTICS                       0x00000002
#endif
#ifndef FILE_RENAME_PRESERVE_AVAILABLE_SPACE
#define FILE_RENAME_PRESERVE_AVAILABLE_SPACE              0x00000030
#endif
#ifndef FILE_RENAME_REPLACE_IF_EXISTS
#define FILE_RENAME_REPLACE_IF_EXISTS                     0x00000001
#endif
#ifndef FILE_RENAME_SUPPRESS_PIN_STATE_INHERITANCE
#define FILE_RENAME_SUPPRESS_PIN_STATE_INHERITANCE        0x00000004
#endif
#ifndef FILE_RENAME_SUPPRESS_STORAGE_RESERVE_INHERITANCE
#define FILE_RENAME_SUPPRESS_STORAGE_RESERVE_INHERITANCE  0x00000008
#endif
#ifndef FILE_SUPPORTS_CASE_SENSITIVE_DIRS
#define FILE_SUPPORTS_CASE_SENSITIVE_DIRS   0x00002000
#endif
#ifndef FILE_SUPPORTS_POSIX_UNLINK_RENAME
#define FILE_SUPPORTS_POSIX_UNLINK_RENAME 0x00000400
#endif
#ifndef FSCTL_REQUEST_OPLOCK
#define FSCTL_REQUEST_OPLOCK                CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 144, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif
#ifndef IO_REPARSE_TAG_WOF
#define IO_REPARSE_TAG_WOF 0x80000017L
#endif
#ifndef MdlMappingNoExecute
#define MdlMappingNoExecute 0x40000000
#endif
#ifndef REQUEST_OPLOCK_INPUT_FLAG_REQUEST
#define REQUEST_OPLOCK_INPUT_FLAG_REQUEST               (0x00000001)
#endif
#ifndef WOF_PROVIDER_FILE
#define WOF_PROVIDER_FILE 0x00000002
#endif

#ifndef LX_FILE_METADATA_HAS_UID
#define LX_FILE_METADATA_HAS_UID 0x1
#endif
#ifndef LX_FILE_METADATA_HAS_GID
#define LX_FILE_METADATA_HAS_GID 0x2
#endif
#ifndef LX_FILE_METADATA_HAS_MODE
#define LX_FILE_METADATA_HAS_MODE 0x4
#endif
#ifndef LX_FILE_METADATA_HAS_DEVICE_ID
#define LX_FILE_METADATA_HAS_DEVICE_ID 0x8
#endif
#ifndef LX_FILE_CASE_SENSITIVE_DIR
#define LX_FILE_CASE_SENSITIVE_DIR 0x10
#endif
#ifndef LX_FILE_METADATA_UID_EA_NAME
#define LX_FILE_METADATA_UID_EA_NAME "$LXUID"
#endif
#ifndef LX_FILE_METADATA_GID_EA_NAME
#define LX_FILE_METADATA_GID_EA_NAME "$LXGID"
#endif
#ifndef LX_FILE_METADATA_MODE_EA_NAME
#define LX_FILE_METADATA_MODE_EA_NAME "$LXMOD"
#endif
#ifndef LX_FILE_METADATA_DEVICE_ID_EA_NAME
#define LX_FILE_METADATA_DEVICE_ID_EA_NAME "$LXDEV"
#endif
#ifndef SSINFO_FLAGS_ALIGNED_DEVICE
#define SSINFO_FLAGS_ALIGNED_DEVICE                 0x00000001
#endif
#ifndef SSINFO_FLAGS_PARTITION_ALIGNED_ON_DEVICE
#define SSINFO_FLAGS_PARTITION_ALIGNED_ON_DEVICE    0x00000002
#endif
#ifndef SSINFO_FLAGS_NO_SEEK_PENALTY
#define SSINFO_FLAGS_NO_SEEK_PENALTY                0x00000004
#endif
#ifndef SSINFO_FLAGS_TRIM_ENABLED
#define SSINFO_FLAGS_TRIM_ENABLED                   0x00000008
#endif
#ifndef SSINFO_OFFSET_UNKNOWN
#define SSINFO_OFFSET_UNKNOWN (0xffffffff)
#endif
#ifndef OPLOCK_LEVEL_CACHE_WRITE
#define OPLOCK_LEVEL_CACHE_WRITE        (0x00000004)
#endif

typedef struct _FILE_ID_128 {
    UCHAR Identifier[16];
} FILE_ID_128, *PFILE_ID_128;

typedef struct _FILE_CASE_SENSITIVE_INFORMATION {
    ULONG Flags;
} FILE_CASE_SENSITIVE_INFORMATION, *PFILE_CASE_SENSITIVE_INFORMATION;

typedef struct _FILE_DISPOSITION_INFORMATION_EX {
    ULONG Flags;
} FILE_DISPOSITION_INFORMATION_EX, *PFILE_DISPOSITION_INFORMATION_EX;

typedef struct _FILE_PROVIDER_EXTERNAL_INFO_V1 {
  ULONG Version;
  ULONG Algorithm;
  ULONG Flags;
} FILE_PROVIDER_EXTERNAL_INFO_V1, *PFILE_PROVIDER_EXTERNAL_INFO_V1;

typedef struct _MFT_ENUM_DATA_V0 {
  ULONGLONG StartFileReferenceNumber;
  USN LowUsn;
  USN HighUsn;
} MFT_ENUM_DATA_V0, *PMFT_ENUM_DATA_V0;

typedef struct _MFT_ENUM_DATA_V1 {
  ULONGLONG StartFileReferenceNumber;
  USN LowUsn;
  USN HighUsn;
  USHORT MinMajorVersion;
  USHORT MaxMajorVersion;
} MFT_ENUM_DATA_V1, *PMFT_ENUM_DATA_V1;

typedef struct _FILE_FS_FULL_SIZE_INFORMATION_EX {
  ULONGLONG ActualTotalAllocationUnits;
  ULONGLONG ActualAvailableAllocationUnits;
  ULONGLONG ActualPoolUnavailableAllocationUnits;
  ULONGLONG CallerTotalAllocationUnits;
  ULONGLONG CallerAvailableAllocationUnits;
  ULONGLONG CallerPoolUnavailableAllocationUnits;
  ULONGLONG UsedAllocationUnits;
  ULONGLONG TotalReservedAllocationUnits;
  ULONGLONG VolumeStorageReserveAllocationUnits;
  ULONGLONG AvailableCommittedAllocationUnits;
  ULONGLONG PoolAvailableAllocationUnits;
  ULONG SectorsPerAllocationUnit;
  ULONG BytesPerSector;
} FILE_FS_FULL_SIZE_INFORMATION_EX, *PFILE_FS_FULL_SIZE_INFORMATION_EX;

typedef struct _FILE_FS_SECTOR_SIZE_INFORMATION {
  ULONG LogicalBytesPerSector;
  ULONG PhysicalBytesPerSectorForAtomicity;
  ULONG PhysicalBytesPerSectorForPerformance;
  ULONG FileSystemEffectivePhysicalBytesPerSectorForAtomicity;
  ULONG Flags;
  ULONG ByteOffsetForSectorAlignment;
  ULONG ByteOffsetForPartitionAlignment;
} FILE_FS_SECTOR_SIZE_INFORMATION, *PFILE_FS_SECTOR_SIZE_INFORMATION;

typedef struct _FILE_ID_INFORMATION {
    ULONGLONG VolumeSerialNumber;
    FILE_ID_128 FileId;
} FILE_ID_INFORMATION, *PFILE_ID_INFORMATION;

typedef struct _FILE_PROVIDER_EXTERNAL_INFO_V0 {
  ULONG Version;
  ULONG Algorithm;
} FILE_PROVIDER_EXTERNAL_INFO_V0, *PFILE_PROVIDER_EXTERNAL_INFO_V0;

typedef struct _FILE_STAT_LX_INFORMATION {
    LARGE_INTEGER FileId;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG FileAttributes;
    ULONG ReparseTag;
    ULONG NumberOfLinks;
    ACCESS_MASK EffectiveAccess;
    ULONG LxFlags;
    ULONG LxUid;
    ULONG LxGid;
    ULONG LxMode;
    ULONG LxDeviceIdMajor;
    ULONG LxDeviceIdMinor;
} FILE_STAT_LX_INFORMATION, *PFILE_STAT_LX_INFORMATION;

typedef struct _REQUEST_OPLOCK_INPUT_BUFFER {
  USHORT StructureVersion;
  USHORT StructureLength;
  ULONG RequestedOplockLevel;
  ULONG Flags;
} REQUEST_OPLOCK_INPUT_BUFFER, *PREQUEST_OPLOCK_INPUT_BUFFER;

typedef struct USN_RECORD_V2 {
  ULONG RecordLength;
  USHORT MajorVersion;
  USHORT MinorVersion;
  ULONGLONG FileReferenceNumber;
  ULONGLONG ParentFileReferenceNumber;
  USN Usn;
  LARGE_INTEGER TimeStamp;
  ULONG Reason;
  ULONG SourceInfo;
  ULONG SecurityId;
  ULONG FileAttributes;
  USHORT FileNameLength;
  USHORT FileNameOffset;
  WCHAR FileName[1];
} USN_RECORD_V2, *PUSN_RECORD_V2;

typedef struct _WOF_EXTERNAL_INFO {
  ULONG Version;
  ULONG Provider;
} WOF_EXTERNAL_INFO, *PWOF_EXTERNAL_INFO;

typedef struct READ_FILE_USN_DATA {
  USHORT MinMajorVersion;
  USHORT MaxMajorVersion;
} READ_FILE_USN_DATA, *PREAD_FILE_USN_DATA;

typedef struct _READ_USN_JOURNAL_DATA_V0 {
  USN StartUsn;
  ULONG ReasonMask;
  ULONG ReturnOnlyOnClose;
  ULONGLONG Timeout;
  ULONGLONG BytesToWaitFor;
  ULONGLONG UsnJournalID;
} READ_USN_JOURNAL_DATA_V0, *PREAD_USN_JOURNAL_DATA_V0;

typedef struct _READ_USN_JOURNAL_DATA_V1 {
  USN StartUsn;
  ULONG ReasonMask;
  ULONG ReturnOnlyOnClose;
  ULONGLONG Timeout;
  ULONGLONG BytesToWaitFor;
  ULONGLONG UsnJournalID;
  USHORT MinMajorVersion;
  USHORT MaxMajorVersion;
} READ_USN_JOURNAL_DATA_V1, *PREAD_USN_JOURNAL_DATA_V1;

typedef struct _REQUEST_OPLOCK_OUTPUT_BUFFER {
  USHORT StructureVersion;
  USHORT StructureLength;
  ULONG OriginalOplockLevel;
  ULONG NewOplockLevel;
  ULONG Flags;
  ACCESS_MASK AccessMode;
  USHORT ShareMode;
} REQUEST_OPLOCK_OUTPUT_BUFFER, *PREQUEST_OPLOCK_OUTPUT_BUFFER;

typedef struct _USN_JOURNAL_DATA_V0 {
  ULONGLONG UsnJournalID;
  USN FirstUsn;
  USN NextUsn;
  USN LowestValidUsn;
  USN MaxUsn;
  ULONGLONG MaximumSize;
  ULONGLONG AllocationDelta;
} USN_JOURNAL_DATA_V0, *PUSN_JOURNAL_DATA_V0;

typedef struct _USN_JOURNAL_DATA_V1 {
  ULONGLONG UsnJournalID;
  USN FirstUsn;
  USN NextUsn;
  USN LowestValidUsn;
  USN MaxUsn;
  ULONGLONG MaximumSize;
  ULONGLONG AllocationDelta;
  USHORT MinSupportedMajorVersion;
  USHORT MaxSupportedMajorVersion;
} USN_JOURNAL_DATA_V1, *PUSN_JOURNAL_DATA_V1;

typedef struct _USN_JOURNAL_DATA_V2 {
  ULONGLONG UsnJournalID;
  USN FirstUsn;
  USN NextUsn;
  USN LowestValidUsn;
  USN MaxUsn;
  ULONGLONG MaximumSize;
  ULONGLONG AllocationDelta;
  USHORT MinSupportedMajorVersion;
  USHORT MaxSupportedMajorVersion;
  ULONG Flags;
  ULONGLONG RangeTrackChunkSize;
  LONGLONG RangeTrackFileSizeThreshold;
} USN_JOURNAL_DATA_V2, *PUSN_JOURNAL_DATA_V2;

typedef struct _USN_RECORD_V3 {
  ULONG RecordLength;
  USHORT MajorVersion;
  USHORT MinorVersion;
  FILE_ID_128 FileReferenceNumber;
  FILE_ID_128 ParentFileReferenceNumber;
  USN Usn;
  LARGE_INTEGER TimeStamp;
  ULONG Reason;
  ULONG SourceInfo;
  ULONG SecurityId;
  ULONG FileAttributes;
  USHORT FileNameLength;
  USHORT FileNameOffset;
  WCHAR FileName[1];
} USN_RECORD_V3, *PUSN_RECORD_V3;

typedef struct _FILE_STAT_INFORMATION {
    LARGE_INTEGER FileId;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG FileAttributes;
    ULONG ReparseTag;
    ULONG NumberOfLinks;
    ACCESS_MASK EffectiveAccess;
} FILE_STAT_INFORMATION, *PFILE_STAT_INFORMATION;

#ifndef __cplusplus

/* Exported by the kernel from NT 6.1 and 6.2 on; here they belong to the driver */
BOOLEAN
NTAPI
FsRtlOplockIsSharedRequest(
    _In_ PIRP Irp);

BOOLEAN
NTAPI
FsRtlCheckLockForOplockRequest(
    _In_ PFILE_LOCK FileLock,
    _In_ PLARGE_INTEGER AllocationSize);

NTSTATUS
NTAPI
FsRtlGetSectorSizeInformation(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Out_ PFILE_FS_SECTOR_SIZE_INFORMATION SectorSizeInfo);

#endif
