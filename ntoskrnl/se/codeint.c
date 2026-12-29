/*
 * PROJECT:     ReactOS Kernel (based on the LiberNT sources, ntos/mm/nt/ntci.c)
 * LICENSE:     GPL-3.0-only (https://spdx.org/licenses/GPL-3.0-only)
 * PURPOSE:     Signatures of the drivers that the kernel loads
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF
 *
 * A driver is trusted when it comes from this same build, when it carries a
 * signature of Microsoft (the one of its hardware program is one of them), or
 * when a catalog signed by Microsoft in CatRoot lists it. What happens with the
 * others is up to the DriverSignaturePolicy value of Control\CI:
 *
 *   0  nobody looks at the signatures
 *   1  the driver is loaded and the debug log says that nobody signed it (default)
 *   2  the driver is not loaded: STATUS_INVALID_IMAGE_HASH
 */

/* INCLUDES *******************************************************************/

#include <ntoskrnl.h>
#include <reactos/ci.h>
#include <ci_catalog.h>

#define NDEBUG
#include <debug.h>

/* GLOBALS ********************************************************************/

#define TAG_CODE_INTEGRITY 'iCeS'

#define SEP_CI_LISTING     (16 * 1024)
#define SEP_CI_MAX_CATALOG (64 * 1024 * 1024)

typedef enum _SEP_CI_POLICY
{
    SepCiIgnore,
    SepCiAudit,
    SepCiEnforce
} SEP_CI_POLICY;

typedef enum _SEP_CI_SIGNER
{
    SepCiNobody,
    SepCiThisBuild,
    SepCiMicrosoft,
    SepCiCatalog
} SEP_CI_SIGNER;

typedef struct _SEP_CI_FILE
{
    HANDLE Handle;
    HANDLE Event;
    NTSTATUS Status;
} SEP_CI_FILE, *PSEP_CI_FILE;

/* Whoever enforces the policy waits for the answer */
typedef struct _SEP_CI_ANSWER
{
    KEVENT Event;
    SEP_CI_SIGNER Signer;
    NTSTATUS Status;
} SEP_CI_ANSWER, *PSEP_CI_ANSWER;

typedef struct _SEP_CI_REQUEST
{
    LIST_ENTRY ListEntry;
    HANDLE File;
    PSEP_CI_ANSWER Answer;
    UNICODE_STRING FileName;
    WCHAR Buffer[ANYSIZE_ARRAY];
} SEP_CI_REQUEST, *PSEP_CI_REQUEST;

static EX_PUSH_LOCK SepCiLock;
static LIST_ENTRY SepCiRequests = { &SepCiRequests, &SepCiRequests };
static BOOLEAN SepCiThreadActive;

/* PRIVATE FUNCTIONS **********************************************************/

void *
CiAllocate(size_t Count, size_t Size)
{
    PVOID Buffer;

    if (!Count || !Size || Count > (SIZE_T)-1 / Size)
        return NULL;

    Buffer = ExAllocatePoolWithTag(PagedPool, Count * Size, TAG_CODE_INTEGRITY);
    if (Buffer)
        RtlZeroMemory(Buffer, Count * Size);

    return Buffer;
}

void
CiFree(void *Allocation)
{
    if (Allocation)
        ExFreePoolWithTag(Allocation, TAG_CODE_INTEGRITY);
}

static
int
SepCiReadFile(void *Context, uint64_t Offset, void *Buffer, size_t Length)
{
    PSEP_CI_FILE File = Context;
    LARGE_INTEGER ByteOffset;
    IO_STATUS_BLOCK IoStatus;

    if (Length > MAXLONG || Offset > (uint64_t)MAXLONGLONG - Length)
    {
        File->Status = STATUS_INVALID_PARAMETER;
        return 0;
    }

    ByteOffset.QuadPart = Offset;
    File->Status = ZwReadFile(File->Handle,
                              File->Event,
                              NULL,
                              NULL,
                              &IoStatus,
                              Buffer,
                              (ULONG)Length,
                              &ByteOffset,
                              NULL);
    if (File->Status == STATUS_PENDING)
    {
        /* The file object is the one of the loader, which is not synchronous */
        ZwWaitForSingleObject(File->Event, FALSE, NULL);
        File->Status = IoStatus.Status;
    }

    if (NT_SUCCESS(File->Status) && IoStatus.Information != Length)
        File->Status = STATUS_END_OF_FILE;

    return NT_SUCCESS(File->Status);
}

static
BOOLEAN
SepCiBuildListsImage(
    _In_ PSEP_CI_FILE File,
    _In_ ULONGLONG Size)
{
    SIZE_T Low = 0, High = RTL_NUMBER_OF(SepSystemImageCatalog), Middle;
    ULONGLONG Extent = 0;
    UCHAR Digest[32];

    PAGED_CODE();

    /* Without a digest it only tells how much of the file counts, which is cheap */
    if (!CiCatalogImage(SepCiReadFile, File, Size, &Extent, NULL))
        return FALSE;

    while (Low < High)
    {
        Middle = Low + (High - Low) / 2;
        if (SepSystemImageCatalog[Middle].Size < Extent)
            Low = Middle + 1;
        else
            High = Middle;
    }

    if (Low == RTL_NUMBER_OF(SepSystemImageCatalog) || SepSystemImageCatalog[Low].Size != Extent)
        return FALSE;

    if (!CiCatalogImage(SepCiReadFile, File, Size, &Extent, Digest))
        return FALSE;

    for (; Low < RTL_NUMBER_OF(SepSystemImageCatalog) && SepSystemImageCatalog[Low].Size == Extent; Low++)
    {
        if (RtlEqualMemory(Digest, SepSystemImageCatalog[Low].Hash, sizeof(Digest)))
            return TRUE;
    }

    return FALSE;
}

static
BOOLEAN
SepCiCatalogListsImage(
    _In_ HANDLE Directory,
    _In_ PFILE_DIRECTORY_INFORMATION Entry,
    _In_reads_(32) const UCHAR *Sha256,
    _In_reads_(20) const UCHAR *Sha1,
    _In_ ULONGLONG Now)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK IoStatus;
    UNICODE_STRING Name;
    LARGE_INTEGER Offset;
    BOOLEAN Listed = FALSE;
    PUCHAR Catalog;
    HANDLE Handle;
    NTSTATUS Status;
    ULONG Size;

    PAGED_CODE();

    Size = Entry->EndOfFile.LowPart;
    Name.Buffer = Entry->FileName;
    Name.Length = Name.MaximumLength = (USHORT)Entry->FileNameLength;
    InitializeObjectAttributes(&ObjectAttributes, &Name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, Directory, NULL);
    Status = ZwOpenFile(&Handle,
                        FILE_READ_DATA | SYNCHRONIZE,
                        &ObjectAttributes,
                        &IoStatus,
                        FILE_SHARE_READ,
                        FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(Status))
        return FALSE;

    Catalog = ExAllocatePoolWithTag(PagedPool, Size, TAG_CODE_INTEGRITY);
    if (Catalog)
    {
        Offset.QuadPart = 0;
        Status = ZwReadFile(Handle, NULL, NULL, NULL, &IoStatus, Catalog, Size, &Offset, NULL);
        if (NT_SUCCESS(Status) && IoStatus.Information == Size)
            Listed = CiCatalogListsImage(Catalog, Size, Sha256, Sha1, Now) != 0;
        ExFreePoolWithTag(Catalog, TAG_CODE_INTEGRITY);
    }

    ZwClose(Handle);
    return Listed;
}

static
BOOLEAN
SepCiCatalogsListImage(
    _In_ PSEP_CI_FILE File,
    _In_ ULONGLONG Size,
    _In_ ULONGLONG Now)
{
    UNICODE_STRING Path = RTL_CONSTANT_STRING(L"\\SystemRoot\\System32\\CatRoot\\{F750E6C3-38EE-11D1-85E5-00C04FC295EE}");
    UNICODE_STRING Pattern = RTL_CONSTANT_STRING(L"*.cat");
    PFILE_DIRECTORY_INFORMATION Entry;
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK IoStatus;
    UCHAR Sha256[64], Sha1[64];
    BOOLEAN Listed = FALSE, First = TRUE;
    PUCHAR Listing;
    HANDLE Directory;
    NTSTATUS Status;

    PAGED_CODE();

    if (!CiImageDigest(SepCiReadFile, File, Size, 0, Sha256) || !CiImageDigest(SepCiReadFile, File, Size, 1, Sha1))
        return FALSE;

    InitializeObjectAttributes(&ObjectAttributes, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    Status = ZwOpenFile(&Directory,
                        FILE_LIST_DIRECTORY | SYNCHRONIZE,
                        &ObjectAttributes,
                        &IoStatus,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(Status))
        return FALSE;

    /* TODO: keep an index of the digests of the catalogs instead of reading all of them */
    Listing = ExAllocatePoolWithTag(PagedPool, SEP_CI_LISTING, TAG_CODE_INTEGRITY);
    while (Listing && !Listed)
    {
        Status = ZwQueryDirectoryFile(Directory,
                                      NULL,
                                      NULL,
                                      NULL,
                                      &IoStatus,
                                      Listing,
                                      SEP_CI_LISTING,
                                      FileDirectoryInformation,
                                      FALSE,
                                      First ? &Pattern : NULL,
                                      First);
        First = FALSE;
        if (!NT_SUCCESS(Status))
            break;

        Entry = (PFILE_DIRECTORY_INFORMATION)Listing;
        for (;;)
        {
            if (!(Entry->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                Entry->EndOfFile.QuadPart > 0 &&
                Entry->EndOfFile.QuadPart <= SEP_CI_MAX_CATALOG &&
                Entry->FileNameLength <= MAXUSHORT)
            {
                Listed = SepCiCatalogListsImage(Directory, Entry, Sha256, Sha1, Now);
            }

            if (Listed || !Entry->NextEntryOffset)
                break;

            Entry = (PFILE_DIRECTORY_INFORMATION)((PUCHAR)Entry + Entry->NextEntryOffset);
        }
    }

    if (Listing)
        ExFreePoolWithTag(Listing, TAG_CODE_INTEGRITY);
    ZwClose(Directory);
    return Listed;
}

static
NTSTATUS
SepCiFindSigner(
    _In_ HANDLE Handle,
    _Out_ SEP_CI_SIGNER *Signer)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    FILE_STANDARD_INFORMATION Information;
    IO_STATUS_BLOCK IoStatus;
    LARGE_INTEGER Time;
    SEP_CI_FILE File;
    ULONGLONG Size, Now;
    NTSTATUS Status;

    PAGED_CODE();

    *Signer = SepCiNobody;
    InitializeObjectAttributes(&ObjectAttributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);

    Status = ZwQueryInformationFile(Handle, &IoStatus, &Information, sizeof(Information), FileStandardInformation);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = ZwCreateEvent(&File.Event, EVENT_ALL_ACCESS, &ObjectAttributes, SynchronizationEvent, FALSE);
    if (!NT_SUCCESS(Status))
        return Status;

    File.Handle = Handle;
    File.Status = STATUS_SUCCESS;
    Size = Information.EndOfFile.QuadPart;

    /* A signature counts since 1970 */
    KeQuerySystemTime(&Time);
    Now = Time.QuadPart / 10000000ULL - 11644473600ULL;

    if (SepCiBuildListsImage(&File, Size))
        *Signer = SepCiThisBuild;
    else if (NT_SUCCESS(File.Status) && CiVerifyMicrosoftImage(SepCiReadFile, &File, Size, Now))
        *Signer = SepCiMicrosoft;
    else if (NT_SUCCESS(File.Status) && SepCiCatalogsListImage(&File, Size, Now))
        *Signer = SepCiCatalog;

    ZwClose(File.Event);
    return File.Status;
}

static
VOID
SepCiProcessRequests(
    _In_ BOOLEAN OwnThread)
{
    PSEP_CI_REQUEST Request;
    SEP_CI_SIGNER Signer;
    NTSTATUS Status;

    PAGED_CODE();

    for (;;)
    {
        KeEnterCriticalRegion();
        ExAcquirePushLockExclusive(&SepCiLock);
        if (IsListEmpty(&SepCiRequests))
        {
            SepCiThreadActive = FALSE;
            Request = NULL;
        }
        else
        {
            Request = CONTAINING_RECORD(RemoveHeadList(&SepCiRequests), SEP_CI_REQUEST, ListEntry);
        }
        ExReleasePushLockExclusive(&SepCiLock);
        KeLeaveCriticalRegion();

        if (!Request)
            break;

        /* Not in the way of the rest of the boot unless somebody waits */
        if (OwnThread) KeSetPriorityThread(KeGetCurrentThread(), Request->Answer ? LOW_REALTIME_PRIORITY - 1 : LOW_PRIORITY + 4);

        Status = SepCiFindSigner(Request->File, &Signer);
        ZwClose(Request->File);

        if (!NT_SUCCESS(Status))
            DPRINT1("The signature of %wZ could not be checked: 0x%lx\n", &Request->FileName, Status);
        else if (Signer == SepCiNobody)
            DPRINT1("%wZ does not have a signature of Microsoft\n", &Request->FileName);
        else if (Signer != SepCiThisBuild)
            DPRINT1("%wZ is signed by Microsoft%s\n", &Request->FileName, Signer == SepCiCatalog ? " in a catalog" : "");

        if (Request->Answer)
        {
            Request->Answer->Signer = Signer;
            Request->Answer->Status = Status;
            KeSetEvent(&Request->Answer->Event, IO_NO_INCREMENT, FALSE);
        }
        ExFreePoolWithTag(Request, TAG_CODE_INTEGRITY);
    }
}

/*
 * The verification needs more stack than what may be left where a driver is
 * loaded, and nobody has to wait for it when the policy is only to report.
 */
static
VOID
NTAPI
SepCiThread(
    _In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);

    SepCiProcessRequests(TRUE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static
VOID
SepCiQueueRequest(
    _In_ PSEP_CI_REQUEST Request)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    BOOLEAN Start;
    HANDLE Thread;

    PAGED_CODE();

    KeEnterCriticalRegion();
    ExAcquirePushLockExclusive(&SepCiLock);
    InsertTailList(&SepCiRequests, &Request->ListEntry);
    Start = !SepCiThreadActive;
    SepCiThreadActive = TRUE;
    ExReleasePushLockExclusive(&SepCiLock);
    KeLeaveCriticalRegion();

    if (!Start)
        return;

    InitializeObjectAttributes(&ObjectAttributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(PsCreateSystemThread(&Thread, THREAD_ALL_ACCESS, &ObjectAttributes, NULL, NULL, SepCiThread, NULL)))
        ZwClose(Thread);
    else
        SepCiProcessRequests(FALSE);
}

static
SEP_CI_POLICY
SepCiQueryPolicy(VOID)
{
    UNICODE_STRING KeyName = RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\CI");
    UNICODE_STRING ValueName = RTL_CONSTANT_STRING(L"DriverSignaturePolicy");
    UCHAR Buffer[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION Information = (PKEY_VALUE_PARTIAL_INFORMATION)Buffer;
    OBJECT_ATTRIBUTES ObjectAttributes;
    ULONG Policy = SepCiAudit, Length;
    HANDLE Key;

    PAGED_CODE();

    InitializeObjectAttributes(&ObjectAttributes, &KeyName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&Key, KEY_QUERY_VALUE, &ObjectAttributes)))
        return SepCiAudit;

    if (NT_SUCCESS(ZwQueryValueKey(Key, &ValueName, KeyValuePartialInformation, Buffer, sizeof(Buffer), &Length)) &&
        Information->Type == REG_DWORD &&
        Information->DataLength == sizeof(ULONG))
    {
        Policy = *(ULONG UNALIGNED *)Information->Data;
    }

    ZwClose(Key);
    return Policy <= SepCiEnforce ? (SEP_CI_POLICY)Policy : SepCiAudit;
}

/* FUNCTIONS ******************************************************************/

/**
 * @brief
 * Looks at the signature of a driver that is about to be loaded.
 *
 * @param[in] FileHandle
 * The file, that nobody can write to while the loader has it open.
 *
 * @param[in] FileName
 * Its name, for the debug log.
 *
 * @return
 * STATUS_SUCCESS if it can be loaded. STATUS_INVALID_IMAGE_HASH if the policy
 * demands a signature and it does not have one, or whatever prevented to find out.
 */
NTSTATUS
NTAPI
SeValidateDriverImage(
    _In_ HANDLE FileHandle,
    _In_ PCUNICODE_STRING FileName)
{
    SEP_CI_POLICY Policy;
    PSEP_CI_REQUEST Request;
    SEP_CI_ANSWER Answer;
    PFILE_OBJECT FileObject;
    NTSTATUS Status;

    PAGED_CODE();

    Policy = SepCiQueryPolicy();
    if (Policy == SepCiIgnore)
        return STATUS_SUCCESS;

    Request = ExAllocatePoolWithTag(PagedPool,
                                    FIELD_OFFSET(SEP_CI_REQUEST, Buffer) + FileName->Length,
                                    TAG_CODE_INTEGRITY);
    if (!Request)
        return Policy == SepCiEnforce ? STATUS_INSUFFICIENT_RESOURCES : STATUS_SUCCESS;

    Request->Answer = NULL;
    Request->FileName.Buffer = Request->Buffer;
    Request->FileName.Length = Request->FileName.MaximumLength = FileName->Length;
    RtlCopyMemory(Request->Buffer, FileName->Buffer, FileName->Length);
    if (Policy == SepCiEnforce)
    {
        KeInitializeEvent(&Answer.Event, NotificationEvent, FALSE);
        Request->Answer = &Answer;
    }

    /* The loader closes its handle as soon as it is done */
    Status = ObReferenceObjectByHandle(FileHandle, 0, IoFileObjectType, KernelMode, (PVOID *)&FileObject, NULL);
    if (NT_SUCCESS(Status))
    {
        Status = ObOpenObjectByPointer(FileObject,
                                       OBJ_KERNEL_HANDLE,
                                       NULL,
                                       FILE_READ_DATA | SYNCHRONIZE,
                                       IoFileObjectType,
                                       KernelMode,
                                       &Request->File);
        ObDereferenceObject(FileObject);
    }
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("The signature of %wZ is not going to be checked: 0x%lx\n", FileName, Status);
        ExFreePoolWithTag(Request, TAG_CODE_INTEGRITY);
        return Policy == SepCiEnforce ? Status : STATUS_SUCCESS;
    }

    SepCiQueueRequest(Request);
    if (Policy != SepCiEnforce)
        return STATUS_SUCCESS;

    KeWaitForSingleObject(&Answer.Event, Executive, KernelMode, FALSE, NULL);
    if (!NT_SUCCESS(Answer.Status))
        return Answer.Status;

    if (Answer.Signer == SepCiNobody)
    {
        DPRINT1("%wZ is not loaded\n", FileName);
        return STATUS_INVALID_IMAGE_HASH;
    }

    return STATUS_SUCCESS;
}

/**
 * @brief
 * What SystemCodeIntegrityInformation says about the drivers.
 */
ULONG
NTAPI
SeQueryCodeIntegrityOptions(VOID)
{
    PAGED_CODE();

    return SepCiQueryPolicy() == SepCiEnforce ? CODEINTEGRITY_OPTION_ENABLED : 0;
}
