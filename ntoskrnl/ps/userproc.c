/*
 * PROJECT:     ReactOS Gaming (NT6) Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     NtCreateUserProcess: a process and its first thread in one
 *              call, from the image the caller names. NtCreateThreadEx: one
 *              more thread, from the routine the caller names
 *
 * Adapted from LiberNT (ntos/ps/psuserprocess.c: PspCaptureAttributes,
 * PspOpenImageSection, PspWriteProcessParameters,
 * PspBuildProcessParameters32, PspHandOutImageHandles and
 * NtCreateUserProcess; ntos/ps/psthread.c: NtCreateThreadEx;
 * ntos/ps/<arch>/psctx.c:
 * PsArchInitializeUserThreadContext) to PspCreateProcess/PspCreateThread of
 * this kernel. The kernel writes the process parameters, and the 32-bit ones
 * too when the image makes a WoW64 process, so the creator does not need to
 * know which kind of process it made: that is how 32-bit code starts 64-bit
 * programs (kernel32 of SysWOW64 creates every process this way).
 *
 * Attributes that ask for something this kernel does not do (mitigations,
 * protection, jobs, handle lists, affinity...) fail the call with
 * STATUS_NOT_SUPPORTED rather than being dropped. The standard handles are
 * duplicated here when PS_ATTRIBUTE_STD_HANDLE_INFO asks for it, as Windows
 * does: a 32-bit creator cannot write them into a native child afterwards,
 * its parameters may lie above 4 GB.
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#define TAG_PS_USER_PROCESS 'pUsP'

/* The most attributes one call may pass */
#define PSP_MAX_ATTRIBUTES 32

/* Bounds of what is copied out of the caller for the new process */
#define PSP_MAX_PARAMETERS_LENGTH  (16 * 1024 * 1024)
#define PSP_MAX_ENVIRONMENT_LENGTH (32 * 1024 * 1024)

/* The first thread's stack when the image asks for less */
#define PSP_MIN_STACK_RESERVE (256 * 1024)

typedef struct _PSP_CREATE_ATTRIBUTES
{
    HANDLE ParentProcess;
    HANDLE DebugPort;
    HANDLE Token;
    PCLIENT_ID ClientId;                    /* the caller's, written back */
    PVOID *TebAddress;                      /* the caller's, written back */
    PSECTION_IMAGE_INFORMATION ImageInfo;   /* the caller's, written back */
    PWSTR ImageName;                        /* the caller's */
    SIZE_T ImageNameLength;
    ULONG ErrorMode;
    BOOLEAN HasErrorMode;
    BOOLEAN HasStdHandleInfo;
    USHORT MachineType;
    PS_STD_HANDLE_INFO StdHandleInfo;
} PSP_CREATE_ATTRIBUTES, *PPSP_CREATE_ATTRIBUTES;

/* PRIVATE FUNCTIONS **********************************************************/

/*
 * Reserves a stack in the current (attached) process, commits its top and
 * puts a guard page below what is committed, as user-mode stacks are made.
 * ZeroBits keeps a 32-bit stack below 2 GB.
 */
NTSTATUS
NTAPI
PspAllocateUserStack(IN SIZE_T Reserve,
                     IN SIZE_T Commit,
                     IN ULONG_PTR ZeroBits,
                     OUT PINITIAL_TEB InitialTeb)
{
    PVOID Base = NULL, Top;
    SIZE_T Size;
    ULONG OldProtect;
    BOOLEAN UseGuard;
    NTSTATUS Status;

    PAGED_CODE();

    Reserve = ROUND_UP(Reserve, MM_ALLOCATION_GRANULARITY);
    Commit = ROUND_UP(Commit, PAGE_SIZE);
    if (Commit >= Reserve) Commit = Reserve - PAGE_SIZE;

    Size = Reserve;
    Status = ZwAllocateVirtualMemory(NtCurrentProcess(), &Base, ZeroBits, &Size, MEM_RESERVE, PAGE_READWRITE);
    if (!NT_SUCCESS(Status)) return Status;

    /* Commit the top, and one page more for the guard when there is room */
    UseGuard = (Commit + PAGE_SIZE <= Reserve);
    Top = (PUCHAR)Base + Reserve - Commit - (UseGuard ? PAGE_SIZE : 0);
    Size = Commit + (UseGuard ? PAGE_SIZE : 0);
    Status = ZwAllocateVirtualMemory(NtCurrentProcess(), &Top, 0, &Size, MEM_COMMIT, PAGE_READWRITE);
    if (NT_SUCCESS(Status) && UseGuard)
    {
        Size = PAGE_SIZE;
        Status = ZwProtectVirtualMemory(NtCurrentProcess(), &Top, &Size, PAGE_READWRITE | PAGE_GUARD, &OldProtect);
    }

    if (!NT_SUCCESS(Status))
    {
        Size = 0;
        ZwFreeVirtualMemory(NtCurrentProcess(), &Base, &Size, MEM_RELEASE);
        return Status;
    }

    RtlZeroMemory(InitialTeb, sizeof(*InitialTeb));
    InitialTeb->StackBase = (PUCHAR)Base + Reserve;
    InitialTeb->StackLimit = (PUCHAR)Base + Reserve - Commit;
    InitialTeb->AllocatedStackBase = Base;
    return STATUS_SUCCESS;
}

VOID
NTAPI
PspFreeUserStack(IN PINITIAL_TEB InitialTeb)
{
    SIZE_T Size = 0;
    PVOID Base = InitialTeb->AllocatedStackBase;

    PAGED_CODE();

    if (Base) ZwFreeVirtualMemory(NtCurrentProcess(), &Base, &Size, MEM_RELEASE);
}

/*
 * Reads the attribute list the caller passed. Every attribute is read once,
 * into the kernel's own memory where the caller cannot change it, and one
 * that is not understood makes the whole call fail rather than being
 * silently dropped: a caller that asked for something has to be told that it
 * was not done.
 */
static
NTSTATUS
PspCaptureAttributes(IN PPS_ATTRIBUTE_LIST AttributeList OPTIONAL,
                     IN KPROCESSOR_MODE PreviousMode,
                     OUT PPSP_CREATE_ATTRIBUTES Attributes)
{
    PS_ATTRIBUTE Safe[PSP_MAX_ATTRIBUTES];
    SIZE_T TotalLength;
    ULONG Count = 0, Index;
    NTSTATUS Status = STATUS_SUCCESS;

    PAGED_CODE();

    RtlZeroMemory(Attributes, sizeof(*Attributes));
    if (AttributeList == NULL) return STATUS_SUCCESS;

    _SEH2_TRY
    {
        if (PreviousMode != KernelMode)
            ProbeForRead(AttributeList, sizeof(SIZE_T), sizeof(ULONG));
        TotalLength = AttributeList->TotalLength;

        if ((TotalLength < FIELD_OFFSET(PS_ATTRIBUTE_LIST, Attributes)) ||
            (((TotalLength - FIELD_OFFSET(PS_ATTRIBUTE_LIST, Attributes)) % sizeof(PS_ATTRIBUTE)) != 0) ||
            ((TotalLength - FIELD_OFFSET(PS_ATTRIBUTE_LIST, Attributes)) / sizeof(PS_ATTRIBUTE) > PSP_MAX_ATTRIBUTES))
        {
            _SEH2_YIELD(return STATUS_INVALID_PARAMETER);
        }

        Count = (ULONG)((TotalLength - FIELD_OFFSET(PS_ATTRIBUTE_LIST, Attributes)) / sizeof(PS_ATTRIBUTE));
        if (Count != 0)
        {
            if (PreviousMode != KernelMode)
                ProbeForRead(AttributeList->Attributes, Count * sizeof(PS_ATTRIBUTE), sizeof(ULONG));
            RtlCopyMemory(Safe, AttributeList->Attributes, Count * sizeof(PS_ATTRIBUTE));
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    for (Index = 0; Index < Count; Index++)
    {
        switch (Safe[Index].Attribute & PS_ATTRIBUTE_NUMBER_MASK)
        {
            case PsAttributeParentProcess:
                Attributes->ParentProcess = (HANDLE)Safe[Index].Value;
                break;

            case PsAttributeDebugPort:
                Attributes->DebugPort = (HANDLE)Safe[Index].Value;
                break;

            case PsAttributeToken:
                Attributes->Token = (HANDLE)Safe[Index].Value;
                break;

            case PsAttributeClientId:
                if (Safe[Index].Size != sizeof(CLIENT_ID)) return STATUS_INVALID_PARAMETER;
                Attributes->ClientId = Safe[Index].ValuePtr;
                break;

            case PsAttributeTebAddress:
                if (Safe[Index].Size != sizeof(PVOID)) return STATUS_INVALID_PARAMETER;
                Attributes->TebAddress = Safe[Index].ValuePtr;
                break;

            case PsAttributeImageName:
                if ((Safe[Index].Size == 0) ||
                    (Safe[Index].Size > UNICODE_STRING_MAX_BYTES) ||
                    ((Safe[Index].Size % sizeof(WCHAR)) != 0))
                {
                    return STATUS_INVALID_PARAMETER;
                }
                Attributes->ImageName = Safe[Index].ValuePtr;
                Attributes->ImageNameLength = Safe[Index].Size;
                break;

            case PsAttributeImageInfo:
                if (Safe[Index].Size != sizeof(SECTION_IMAGE_INFORMATION)) return STATUS_INVALID_PARAMETER;
                Attributes->ImageInfo = Safe[Index].ValuePtr;
                break;

            case PsAttributeErrorMode:
                Attributes->ErrorMode = (ULONG)Safe[Index].Value;
                Attributes->HasErrorMode = TRUE;
                break;

            case PsAttributeMachineType:
                Attributes->MachineType = (USHORT)Safe[Index].Value;
                break;

            case PsAttributeStdHandleInfo:
                if (Safe[Index].Size != sizeof(PS_STD_HANDLE_INFO)) return STATUS_INVALID_PARAMETER;
                _SEH2_TRY
                {
                    if (PreviousMode != KernelMode)
                        ProbeForRead(Safe[Index].ValuePtr, sizeof(PS_STD_HANDLE_INFO), sizeof(ULONG));
                    Attributes->StdHandleInfo = *(PPS_STD_HANDLE_INFO)Safe[Index].ValuePtr;
                }
                _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
                {
                    Status = _SEH2_GetExceptionCode();
                }
                _SEH2_END;
                if (!NT_SUCCESS(Status)) return Status;
                if (Attributes->StdHandleInfo.StdHandleState >= PsMaxStdHandleStates) return STATUS_INVALID_PARAMETER;
                Attributes->HasStdHandleInfo = TRUE;
                break;

            case PsAttributeSafeOpenPromptOriginClaim:
            case PsAttributePreferredNode:
                /*
                 * The prompt claim says where a prompt about an untrusted
                 * file came from, and the node is where memory would
                 * preferably come from: nothing for the kernel to act on.
                 */
                break;

            case PsAttributeMemoryReserve:
            case PsAttributePriorityClass:
            case PsAttributeHandleList:
            case PsAttributeGroupAffinity:
            case PsAttributeIdealProcessor:
            case PsAttributeUmsThread:
            case PsAttributeMitigationOptions:
            case PsAttributeProtectionLevel:
            case PsAttributeSecureProcess:
            case PsAttributeJobList:
            case PsAttributeChildProcessPolicy:
            case PsAttributeAllApplicationPackagesPolicy:
            case PsAttributeWin32kFilter:
            case PsAttributeBnoIsolation:
            case PsAttributeDesktopAppPolicy:
            case PsAttributeChpe:
            case PsAttributeMitigationAuditOptions:
            case PsAttributeComponentFilter:
            case PsAttributeEnableOptionalXStateFeatures:
                DPRINT1("NtCreateUserProcess/NtCreateThreadEx: attribute %p is not supported\n", (PVOID)Safe[Index].Attribute);
                return STATUS_NOT_SUPPORTED;

            default:
                return STATUS_INVALID_PARAMETER;
        }
    }

    return STATUS_SUCCESS;
}

/*
 * Opens the image and makes a section of it. The file is opened for the
 * caller, so its access is checked against the caller's token. Which step
 * failed is reported back in the creation state, because a caller tells a
 * missing file from a file that is not an image by that and nothing else.
 */
static
NTSTATUS
PspOpenImageSection(IN PUNICODE_STRING ImageName,
                    IN ACCESS_MASK AdditionalFileAccess,
                    OUT PHANDLE FileHandle,
                    OUT PVOID *Section,
                    OUT PS_CREATE_STATE *FailState)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK IoStatusBlock;
    HANDLE SectionHandle;
    HANDLE Handle;
    NTSTATUS Status;

    PAGED_CODE();

    *FileHandle = NULL;
    *Section = NULL;
    *FailState = PsCreateInitialState;

    InitializeObjectAttributes(&ObjectAttributes,
                               ImageName,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);

    /* As kernel32 opens an image it runs */
    Status = IoCreateFile(&Handle,
                          SYNCHRONIZE | FILE_EXECUTE | FILE_READ_ATTRIBUTES | FILE_READ_DATA |
                              AdditionalFileAccess,
                          &ObjectAttributes,
                          &IoStatusBlock,
                          NULL,
                          0,
                          FILE_SHARE_READ | FILE_SHARE_DELETE,
                          FILE_OPEN,
                          FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE,
                          NULL,
                          0,
                          CreateFileTypeNone,
                          NULL,
                          IO_FORCE_ACCESS_CHECK | IO_NO_PARAMETER_CHECKING);
    if (!NT_SUCCESS(Status))
    {
        *FailState = PsCreateFailOnFileOpen;
        return Status;
    }

    /* The file handle is the kernel's own, so the section is made from kernel mode */
    InitializeObjectAttributes(&ObjectAttributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    Status = ZwCreateSection(&SectionHandle,
                             SECTION_ALL_ACCESS,
                             &ObjectAttributes,
                             NULL,
                             PAGE_EXECUTE,
                             SEC_IMAGE,
                             Handle);
    if (NT_SUCCESS(Status))
    {
        Status = ObReferenceObjectByHandle(SectionHandle,
                                           SECTION_ALL_ACCESS,
                                           MmSectionObjectType,
                                           KernelMode,
                                           Section,
                                           NULL);
        ZwClose(SectionHandle);
    }

    if (!NT_SUCCESS(Status))
    {
        *FailState = ((Status == STATUS_INVALID_IMAGE_FORMAT) ||
                      (Status == STATUS_INVALID_IMAGE_NOT_MZ) ||
                      (Status == STATUS_INVALID_IMAGE_PROTECT)) ?
                     PsCreateFailExeFormat : PsCreateFailOnSectionCreate;
        ZwClose(Handle);
        return Status;
    }

    *FileHandle = Handle;
    return STATUS_SUCCESS;
}

/*
 * The image's file and section were opened by the kernel for itself; the
 * caller gets them back as handles of its own, in its own table unless it
 * runs in kernel mode.
 */
static
NTSTATUS
PspHandOutImageHandles(IN PVOID Section,
                       IN KPROCESSOR_MODE PreviousMode,
                       IN OUT PHANDLE FileHandle,
                       OUT PHANDLE SectionHandle)
{
    ULONG HandleAttributes = (PreviousMode == KernelMode) ? OBJ_KERNEL_HANDLE : 0;
    OBJECT_HANDLE_INFORMATION HandleInformation;
    PFILE_OBJECT FileObject;
    HANDLE File = NULL;
    NTSTATUS Status;

    PAGED_CODE();

    *SectionHandle = NULL;

    Status = ObReferenceObjectByHandle(*FileHandle,
                                       0,
                                       IoFileObjectType,
                                       KernelMode,
                                       (PVOID*)&FileObject,
                                       &HandleInformation);
    if (NT_SUCCESS(Status))
    {
        Status = ObOpenObjectByPointer(FileObject,
                                       HandleAttributes,
                                       NULL,
                                       HandleInformation.GrantedAccess,
                                       IoFileObjectType,
                                       KernelMode,
                                       &File);
        ObDereferenceObject(FileObject);
    }

    ZwClose(*FileHandle);
    *FileHandle = NULL;
    if (!NT_SUCCESS(Status)) return Status;

    Status = ObOpenObjectByPointer(Section,
                                   HandleAttributes,
                                   NULL,
                                   SECTION_ALL_ACCESS,
                                   MmSectionObjectType,
                                   KernelMode,
                                   SectionHandle);
    if (!NT_SUCCESS(Status))
    {
        ObCloseHandle(File, PreviousMode);
        return Status;
    }

    *FileHandle = File;
    return STATUS_SUCCESS;
}

/*
 * One string of the caller's block as an offset from the block: a normalized
 * block holds pointers into itself, a denormalized one offsets already. A
 * string that does not lie inside the block cannot be carried, so the block
 * is refused.
 */
static
BOOLEAN
PspDenormalizeParameterString(IN OUT PUNICODE_STRING String,
                              IN ULONG_PTR Block,
                              IN BOOLEAN Normalized,
                              IN SIZE_T Length)
{
    ULONG_PTR Offset;

    if (String->Buffer == NULL) return TRUE;

    Offset = (ULONG_PTR)String->Buffer;
    if (Normalized)
    {
        if (Offset < Block) return FALSE;
        Offset -= Block;
    }

    if ((Offset > Length) ||
        (String->MaximumLength > Length - Offset) ||
        (String->Length > String->MaximumLength))
    {
        return FALSE;
    }

    String->Buffer = (PWSTR)Offset;
    return TRUE;
}

static
VOID
PspNormalizeParameterString(IN OUT PUNICODE_STRING String,
                            IN ULONG_PTR Block)
{
    if (String->Buffer != NULL)
        String->Buffer = (PWSTR)(Block + (ULONG_PTR)String->Buffer);
}

#ifdef BUILD_WOW64_ENABLED
/*
 * One string of the 32-bit block, copied after the ones before it. Its place
 * in the caller's block was checked (PspDenormalizeParameterString); strings
 * that share their characters there take room of their own here, so a block
 * that runs out of room is refused.
 */
static
BOOLEAN
PspCopyParameterString32(OUT PWOW64_UNICODE_STRING Target,
                         IN PUNICODE_STRING Source,
                         IN PRTL_USER_PROCESS_PARAMETERS Captured,
                         IN OUT PUCHAR Block32,
                         IN ULONG Size32,
                         IN ULONG Base32,
                         IN OUT PULONG Offset32)
{
    ULONG Room = ALIGN_UP_BY(Source->MaximumLength, sizeof(ULONG));

    RtlZeroMemory(Target, sizeof(*Target));
    if (Source->Buffer == NULL) return TRUE;
    if (Room > Size32 - *Offset32) return FALSE;

    RtlCopyMemory(Block32 + *Offset32, (PUCHAR)Captured + (ULONG_PTR)Source->Buffer, Source->MaximumLength);
    Target->Length = Source->Length;
    Target->MaximumLength = Source->MaximumLength;
    Target->Buffer = Base32 + *Offset32;
    *Offset32 += Room;
    return TRUE;
}

/*
 * The 32-bit parameters of a WoW64 process, the NT 5.2 layout of
 * WOW64_USER_PROCESS_PARAMETERS followed by the strings, normalized at the
 * address they will have (Base32).
 */
static
NTSTATUS
PspBuildProcessParameters32(IN PRTL_USER_PROCESS_PARAMETERS Captured,
                            OUT PUCHAR Block32,
                            IN ULONG Size32,
                            IN ULONG Base32,
                            IN ULONG Environment32)
{
    PWOW64_USER_PROCESS_PARAMETERS Parameters32 = (PWOW64_USER_PROCESS_PARAMETERS)Block32;
    ULONG Offset32 = sizeof(WOW64_USER_PROCESS_PARAMETERS);

    RtlZeroMemory(Block32, Size32);

    Parameters32->Flags = Captured->Flags | RTL_USER_PROCESS_PARAMETERS_NORMALIZED;
    Parameters32->DebugFlags = Captured->DebugFlags;
    Parameters32->ConsoleHandle = HandleToUlong(Captured->ConsoleHandle);
    Parameters32->ConsoleFlags = Captured->ConsoleFlags;
    Parameters32->StandardInput = HandleToUlong(Captured->StandardInput);
    Parameters32->StandardOutput = HandleToUlong(Captured->StandardOutput);
    Parameters32->StandardError = HandleToUlong(Captured->StandardError);
    Parameters32->CurrentDirectory.Handle = HandleToUlong(Captured->CurrentDirectory.Handle);
    Parameters32->Environment = Environment32;
    Parameters32->StartingX = Captured->StartingX;
    Parameters32->StartingY = Captured->StartingY;
    Parameters32->CountX = Captured->CountX;
    Parameters32->CountY = Captured->CountY;
    Parameters32->CountCharsX = Captured->CountCharsX;
    Parameters32->CountCharsY = Captured->CountCharsY;
    Parameters32->FillAttribute = Captured->FillAttribute;
    Parameters32->WindowFlags = Captured->WindowFlags;
    Parameters32->ShowWindowFlags = Captured->ShowWindowFlags;

    if (!PspCopyParameterString32(&Parameters32->CurrentDirectory.DosPath, &Captured->CurrentDirectory.DosPath,
                                  Captured, Block32, Size32, Base32, &Offset32) ||
        !PspCopyParameterString32(&Parameters32->DllPath, &Captured->DllPath,
                                  Captured, Block32, Size32, Base32, &Offset32) ||
        !PspCopyParameterString32(&Parameters32->ImagePathName, &Captured->ImagePathName,
                                  Captured, Block32, Size32, Base32, &Offset32) ||
        !PspCopyParameterString32(&Parameters32->CommandLine, &Captured->CommandLine,
                                  Captured, Block32, Size32, Base32, &Offset32) ||
        !PspCopyParameterString32(&Parameters32->WindowTitle, &Captured->WindowTitle,
                                  Captured, Block32, Size32, Base32, &Offset32) ||
        !PspCopyParameterString32(&Parameters32->DesktopInfo, &Captured->DesktopInfo,
                                  Captured, Block32, Size32, Base32, &Offset32) ||
        !PspCopyParameterString32(&Parameters32->ShellInfo, &Captured->ShellInfo,
                                  Captured, Block32, Size32, Base32, &Offset32) ||
        !PspCopyParameterString32(&Parameters32->RuntimeData, &Captured->RuntimeData,
                                  Captured, Block32, Size32, Base32, &Offset32))
    {
        return STATUS_INVALID_PARAMETER;
    }

    Parameters32->MaximumLength = Size32;
    Parameters32->Length = Offset32;
    return STATUS_SUCCESS;
}
#endif

/*
 * The standard handles of the parameters, made handles of the new process:
 * duplicated from the caller, unless the mask says they are console handles
 * (their values mean the same in every process of the console). When they
 * are only to be duplicated for a subsystem the image is not of, the new
 * process gets none, as kernel32 used to leave them.
 */
static
NTSTATUS
PspDuplicateStdHandles(IN PEPROCESS Process,
                       IN OUT PRTL_USER_PROCESS_PARAMETERS Captured,
                       IN PPS_STD_HANDLE_INFO Info,
                       IN ULONG SubSystemType,
                       IN KPROCESSOR_MODE PreviousMode)
{
    PHANDLE Handles[3];
    HANDLE Target;
    BOOLEAN Duplicate;
    ULONG i;
    NTSTATUS Status;

    PAGED_CODE();

    switch (Info->StdHandleState)
    {
        case PsNeverDuplicate:
            return STATUS_SUCCESS;
        case PsRequestDuplicate:
            Duplicate = (Info->StdHandleSubsystemType == SubSystemType);
            break;
        case PsAlwaysDuplicate:
            Duplicate = TRUE;
            break;
        default:
            return STATUS_INVALID_PARAMETER;
    }

    Handles[0] = &Captured->StandardInput;
    Handles[1] = &Captured->StandardOutput;
    Handles[2] = &Captured->StandardError;
    for (i = 0; i < RTL_NUMBER_OF(Handles); i++)
    {
        if ((Info->PseudoHandleMask & (1 << i)) || (*Handles[i] == NULL)) continue;
        if (!Duplicate)
        {
            *Handles[i] = NULL;
            continue;
        }

        /* A handle that cannot be duplicated is not given, as kernel32 did */
        Status = ObDuplicateObject(PsGetCurrentProcess(),
                                   *Handles[i],
                                   Process,
                                   &Target,
                                   0,
                                   0,
                                   DUPLICATE_SAME_ACCESS | DUPLICATE_SAME_ATTRIBUTES,
                                   PreviousMode);
        *Handles[i] = NT_SUCCESS(Status) ? Target : NULL;
    }

    return STATUS_SUCCESS;
}

/*
 * Writes the process parameters into the new process, so that the loader
 * finds its command line and environment where the block says they are. The
 * block is taken from the caller first, because once the new process is
 * attached the caller's memory is out of reach; it is written normalized at
 * its address in the new process. A WoW64 process gets the 32-bit block as
 * well, below 2 GB, with the environment both share.
 */
static
NTSTATUS
PspWriteProcessParameters(IN PEPROCESS Process,
                          IN PRTL_USER_PROCESS_PARAMETERS Parameters,
                          IN PPS_STD_HANDLE_INFO StdHandleInfo OPTIONAL,
                          IN ULONG SubSystemType,
                          IN KPROCESSOR_MODE PreviousMode,
                          OUT PVOID *Remote,
                          OUT PULONG Remote32)
{
    PRTL_USER_PROCESS_PARAMETERS Captured = NULL;
    PWCHAR Environment = NULL;
    SIZE_T EnvironmentSize = 0;
    PVOID EnvironmentBase = NULL;
    KAPC_STATE ApcState;
    SIZE_T AllocationSize;
    SIZE_T Length = 0;
    SIZE_T Allocated = 0;
    PVOID Base = NULL;
    ULONG_PTR ZeroBits = 0;
    PUCHAR Block32 = NULL;
    PVOID Base32 = NULL;
    SIZE_T Size32 = 0;
    BOOLEAN Normalized;
    NTSTATUS Status = STATUS_SUCCESS;

    PAGED_CODE();

    *Remote = NULL;
    *Remote32 = 0;
    if (Parameters == NULL) return STATUS_SUCCESS;

    _SEH2_TRY
    {
        if (PreviousMode != KernelMode)
            ProbeForRead(Parameters, sizeof(RTL_USER_PROCESS_PARAMETERS), sizeof(ULONG));

        Length = Parameters->Length;
        if ((Length < sizeof(RTL_USER_PROCESS_PARAMETERS)) || (Length > PSP_MAX_PARAMETERS_LENGTH))
            _SEH2_YIELD(return STATUS_INVALID_PARAMETER);

        if (PreviousMode != KernelMode)
            ProbeForRead(Parameters, Length, sizeof(ULONG));

        Captured = ExAllocatePoolWithTag(PagedPool, Length, TAG_PS_USER_PROCESS);
        if (Captured == NULL)
            _SEH2_YIELD(return STATUS_INSUFFICIENT_RESOURCES);

        RtlCopyMemory(Captured, Parameters, Length);

        if (Captured->Environment != NULL)
        {
            PWCHAR Cursor = Captured->Environment;

            if (PreviousMode != KernelMode)
                ProbeForRead(Cursor, sizeof(WCHAR), sizeof(WCHAR));

            /* The block ends at the empty string after the last variable */
            while (*Cursor != UNICODE_NULL)
            {
                Cursor += wcslen(Cursor) + 1;
                if ((ULONG_PTR)Cursor - (ULONG_PTR)Captured->Environment > PSP_MAX_ENVIRONMENT_LENGTH)
                {
                    Status = STATUS_INVALID_PARAMETER;
                    break;
                }
            }

            if (NT_SUCCESS(Status))
            {
                EnvironmentSize = (PUCHAR)(Cursor + 1) - (PUCHAR)Captured->Environment;

                if (PreviousMode != KernelMode)
                    ProbeForRead(Captured->Environment, EnvironmentSize, sizeof(WCHAR));

                Environment = ExAllocatePoolWithTag(PagedPool, EnvironmentSize, TAG_PS_USER_PROCESS);
                if (Environment == NULL)
                    Status = STATUS_INSUFFICIENT_RESOURCES;
                else
                    RtlCopyMemory(Environment, Captured->Environment, EnvironmentSize);
            }
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    if (NT_SUCCESS(Status))
    {
        ULONG_PTR Block = (ULONG_PTR)Parameters;

        Normalized = (Captured->Flags & RTL_USER_PROCESS_PARAMETERS_NORMALIZED) != 0;
        if (!PspDenormalizeParameterString(&Captured->CurrentDirectory.DosPath, Block, Normalized, Length) ||
            !PspDenormalizeParameterString(&Captured->DllPath, Block, Normalized, Length) ||
            !PspDenormalizeParameterString(&Captured->ImagePathName, Block, Normalized, Length) ||
            !PspDenormalizeParameterString(&Captured->CommandLine, Block, Normalized, Length) ||
            !PspDenormalizeParameterString(&Captured->WindowTitle, Block, Normalized, Length) ||
            !PspDenormalizeParameterString(&Captured->DesktopInfo, Block, Normalized, Length) ||
            !PspDenormalizeParameterString(&Captured->ShellInfo, Block, Normalized, Length) ||
            !PspDenormalizeParameterString(&Captured->RuntimeData, Block, Normalized, Length))
        {
            Status = STATUS_INVALID_PARAMETER;
        }
        Captured->Flags &= ~RTL_USER_PROCESS_PARAMETERS_NORMALIZED;

        /* The drive directories are not carried over */
        RtlZeroMemory(Captured->CurrentDirectories, sizeof(Captured->CurrentDirectories));
    }

    /* Still in the caller's process, where its handles are */
    if (NT_SUCCESS(Status) && (StdHandleInfo != NULL))
        Status = PspDuplicateStdHandles(Process, Captured, StdHandleInfo, SubSystemType, PreviousMode);

#ifdef BUILD_WOW64_ENABLED
    if (NT_SUCCESS(Status) && (Process->Wow64Process != NULL))
    {
        /* What 32-bit code reaches stays below 2 GB */
        ZeroBits = MM_HIGHEST_USER_ADDRESS_WOW64;
        Size32 = sizeof(WOW64_USER_PROCESS_PARAMETERS) + ALIGN_UP_BY(Length, sizeof(ULONG));
        Block32 = ExAllocatePoolWithTag(PagedPool, Size32, TAG_PS_USER_PROCESS);
        if (Block32 == NULL) Status = STATUS_INSUFFICIENT_RESOURCES;
    }
#endif

    if (NT_SUCCESS(Status))
    {
        KeStackAttachProcess(&Process->Pcb, &ApcState);

        if (Environment != NULL)
        {
            AllocationSize = EnvironmentSize;
            Status = ZwAllocateVirtualMemory(NtCurrentProcess(),
                                             &EnvironmentBase,
                                             ZeroBits,
                                             &AllocationSize,
                                             MEM_COMMIT | MEM_RESERVE,
                                             PAGE_READWRITE);
        }

        if (NT_SUCCESS(Status))
        {
            AllocationSize = Length;
            Status = ZwAllocateVirtualMemory(NtCurrentProcess(),
                                             &Base,
                                             0,
                                             &AllocationSize,
                                             MEM_COMMIT | MEM_RESERVE,
                                             PAGE_READWRITE);
            Allocated = AllocationSize;
        }

#ifdef BUILD_WOW64_ENABLED
        if (NT_SUCCESS(Status) && (Block32 != NULL))
        {
            AllocationSize = Size32;
            Status = ZwAllocateVirtualMemory(NtCurrentProcess(),
                                             &Base32,
                                             ZeroBits,
                                             &AllocationSize,
                                             MEM_COMMIT | MEM_RESERVE,
                                             PAGE_READWRITE);
        }
#endif

        if (NT_SUCCESS(Status))
        {
            Captured->MaximumLength = (ULONG)Allocated;
            Captured->Environment = EnvironmentBase;
            Captured->EnvironmentSize = EnvironmentSize;

#ifdef BUILD_WOW64_ENABLED
            if (Block32 != NULL)
            {
                Status = PspBuildProcessParameters32(Captured,
                                                     Block32,
                                                     (ULONG)Size32,
                                                     PtrToUlong(Base32),
                                                     PtrToUlong(EnvironmentBase));
            }
#endif
        }

        if (NT_SUCCESS(Status))
        {
            PspNormalizeParameterString(&Captured->CurrentDirectory.DosPath, (ULONG_PTR)Base);
            PspNormalizeParameterString(&Captured->DllPath, (ULONG_PTR)Base);
            PspNormalizeParameterString(&Captured->ImagePathName, (ULONG_PTR)Base);
            PspNormalizeParameterString(&Captured->CommandLine, (ULONG_PTR)Base);
            PspNormalizeParameterString(&Captured->WindowTitle, (ULONG_PTR)Base);
            PspNormalizeParameterString(&Captured->DesktopInfo, (ULONG_PTR)Base);
            PspNormalizeParameterString(&Captured->ShellInfo, (ULONG_PTR)Base);
            PspNormalizeParameterString(&Captured->RuntimeData, (ULONG_PTR)Base);
            Captured->Flags |= RTL_USER_PROCESS_PARAMETERS_NORMALIZED;

            _SEH2_TRY
            {
                if (Environment != NULL)
                    RtlCopyMemory(EnvironmentBase, Environment, EnvironmentSize);

                RtlCopyMemory(Base, Captured, Length);
                Process->Peb->ProcessParameters = Base;

#ifdef BUILD_WOW64_ENABLED
                if (Block32 != NULL)
                {
                    RtlCopyMemory(Base32, Block32, Size32);
                    ((PEB32 *)Process->Wow64Process->Peb)->ProcessParameters = PtrToUlong(Base32);
                }
#endif
            }
            _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
            {
                Status = _SEH2_GetExceptionCode();
            }
            _SEH2_END;
        }

        KeUnstackDetachProcess(&ApcState);
    }

    if (Environment != NULL) ExFreePoolWithTag(Environment, TAG_PS_USER_PROCESS);
    if (Captured != NULL) ExFreePoolWithTag(Captured, TAG_PS_USER_PROCESS);
    if (Block32 != NULL) ExFreePoolWithTag(Block32, TAG_PS_USER_PROCESS);

    if (NT_SUCCESS(Status))
    {
        *Remote = Base;
        *Remote32 = PtrToUlong(Base32);
    }

    return Status;
}

/*
 * Gives the new process the token the caller named. The process stays in the
 * session of its creator: a token of another session would need the process
 * moved there, which this kernel does not do, so it is refused.
 */
static
NTSTATUS
PspSetCreateToken(IN PEPROCESS Process,
                  IN HANDLE TokenHandle,
                  IN KPROCESSOR_MODE PreviousMode)
{
    PACCESS_TOKEN Token;
    ULONG SessionId;
    NTSTATUS Status;

    PAGED_CODE();

    Status = ObReferenceObjectByHandle(TokenHandle,
                                       TOKEN_ASSIGN_PRIMARY,
                                       SeTokenObjectType,
                                       PreviousMode,
                                       (PVOID*)&Token,
                                       NULL);
    if (!NT_SUCCESS(Status)) return Status;

    Status = SeQuerySessionIdToken(Token, &SessionId);
    if (NT_SUCCESS(Status) && (SessionId != PsGetProcessSessionId(Process)))
    {
        DPRINT1("NtCreateUserProcess: a token of session %lu for a process of session %lu\n",
                SessionId, PsGetProcessSessionId(Process));
        Status = STATUS_NOT_SUPPORTED;
    }
    if (NT_SUCCESS(Status)) Status = PspSetPrimaryToken(Process, NULL, Token);

    ObDereferenceObject(Token);
    return Status;
}

/* The context of the first thread: the image entry point through the native RtlUserThreadStart */
static
VOID
PspInitializeUserThreadContext(OUT PCONTEXT Context,
                               IN PVOID StartRoutine,
                               IN PVOID Argument,
                               IN PVOID StackBase)
{
    RtlZeroMemory(Context, sizeof(*Context));
    Context->ContextFlags = CONTEXT_FULL;
#if defined(_M_AMD64)
    /*
     * RtlUserThreadStart(RCX = routine, RDX = parameter). A WoW64 process
     * gets its 32-bit context from this one (PspSetupWow64Thread): an entry
     * point below 4 GB is a 32-bit routine and the PEB becomes the PEB32.
     */
    Context->Rip = (ULONG64)PspRtlUserThreadStart;
    Context->Rax = (ULONG64)StartRoutine;   /* only for the kernel to know it, as in EAX of i386 */
    Context->Rcx = (ULONG64)StartRoutine;
    Context->Rdx = (ULONG64)Argument;
    /* The kernel takes the home space (5 slots) off it, which leaves it as after a call */
    Context->Rsp = ALIGN_DOWN_BY((ULONG_PTR)StackBase, 16);
    Context->SegCs = KGDT64_R3_CODE | RPL_MASK;
    Context->SegDs = KGDT64_R3_DATA | RPL_MASK;
    Context->SegEs = KGDT64_R3_DATA | RPL_MASK;
    Context->SegFs = KGDT64_R3_CMTEB | RPL_MASK;
    Context->SegGs = KGDT64_R3_DATA | RPL_MASK;
    Context->SegSs = KGDT64_R3_DATA | RPL_MASK;
    Context->EFlags = EFLAGS_INTERRUPT_MASK;
    Context->MxCsr = INITIAL_MXCSR;
#elif defined(_M_IX86)
    /* RtlUserThreadStart(EAX = routine, EBX = parameter), with two free slots for its SEH record */
    Context->Eip = (ULONG)PspRtlUserThreadStart;
    Context->Eax = (ULONG)StartRoutine;
    Context->Ebx = (ULONG)Argument;
    Context->Esp = (ULONG)StackBase - 3 * sizeof(ULONG);
    Context->SegCs = KGDT_R3_CODE | RPL_MASK;
    Context->SegDs = KGDT_R3_DATA | RPL_MASK;
    Context->SegEs = KGDT_R3_DATA | RPL_MASK;
    Context->SegFs = KGDT_R3_TEB | RPL_MASK;
    Context->SegSs = KGDT_R3_DATA | RPL_MASK;
    Context->EFlags = EFLAGS_INTERRUPT_MASK;
#else
#error NtCreateUserProcess: no thread context for this architecture
#endif
}

/* Can this kernel run the image at all: a native one, or an i386 one under WoW64 */
static
BOOLEAN
PspIsRunnableMachine(IN USHORT Machine)
{
#if defined(_M_AMD64)
    if (Machine == IMAGE_FILE_MACHINE_AMD64) return TRUE;
#ifdef BUILD_WOW64_ENABLED
    if (Machine == IMAGE_FILE_MACHINE_I386) return TRUE;
#endif
    return FALSE;
#elif defined(_M_IX86)
    return (Machine == IMAGE_FILE_MACHINE_I386);
#else
    return FALSE;
#endif
}

/* SYSTEM CALLS ***************************************************************/

/*
 * Makes a process and the thread that will run it, from the image the
 * attribute list names. The creation record the caller passes is both the
 * input and the answer: it says what sort of creation this is going in, and
 * on the way out it says how far the creation got and what it produced.
 */
NTSTATUS
NTAPI
NtCreateUserProcess(OUT PHANDLE ProcessHandle,
                    OUT PHANDLE ThreadHandle,
                    IN ACCESS_MASK ProcessDesiredAccess,
                    IN ACCESS_MASK ThreadDesiredAccess,
                    IN POBJECT_ATTRIBUTES ProcessObjectAttributes OPTIONAL,
                    IN POBJECT_ATTRIBUTES ThreadObjectAttributes OPTIONAL,
                    IN ULONG ProcessFlags,
                    IN ULONG ThreadFlags,
                    IN PRTL_USER_PROCESS_PARAMETERS ProcessParameters OPTIONAL,
                    IN OUT PPS_CREATE_INFO CreateInfo,
                    IN OUT PPS_ATTRIBUTE_LIST AttributeList OPTIONAL)
{
    KPROCESSOR_MODE PreviousMode = ExGetPreviousMode();
    PSP_CREATE_ATTRIBUTES Attributes;
    PS_CREATE_INFO Info;
    PS_CREATE_STATE FailState;
    SECTION_IMAGE_INFORMATION ImageInformation;
    UNICODE_STRING ImageName = { 0, 0, NULL };
    INITIAL_TEB InitialTeb;
    KAPC_STATE ApcState;
    CONTEXT Context;
    CLIENT_ID ClientId;
    HANDLE NewProcess = NULL;
    HANDLE NewThread = NULL;
    HANDLE FileHandle = NULL;
    HANDLE SectionHandle = NULL;
    PVOID Section = NULL;
    PEPROCESS Process = NULL;
    PVOID RemoteParameters = NULL;
    ULONG RemoteParameters32 = 0;
    ULONG ParameterFlags = 0;
    PTEB Teb = NULL;
    NTSTATUS Status;

    PAGED_CODE();

    _SEH2_TRY
    {
        if (PreviousMode != KernelMode)
        {
            ProbeForWriteHandle(ProcessHandle);
            ProbeForWriteHandle(ThreadHandle);
            ProbeForWrite(CreateInfo, sizeof(PS_CREATE_INFO), sizeof(ULONG));
        }
        Info = *CreateInfo;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    if ((Info.Size != sizeof(PS_CREATE_INFO)) || (Info.State != PsCreateInitialState))
        return STATUS_INVALID_PARAMETER;

    /* The first thread of a process cannot be hidden from its debugger */
    if (ThreadFlags & THREAD_CREATE_FLAGS_HIDE_FROM_DEBUGGER) return STATUS_INVALID_PARAMETER;
    if (ThreadFlags & ~THREAD_CREATE_FLAGS_CREATE_SUSPENDED) return STATUS_NOT_SUPPORTED;
    if (ProcessFlags & ~PROCESS_CREATE_FLAGS_LEGAL_MASK) return STATUS_INVALID_PARAMETER;

    if (PspRtlUserThreadStart == NULL) return STATUS_NOT_SUPPORTED;

    Status = PspCaptureAttributes(AttributeList, PreviousMode, &Attributes);
    if (!NT_SUCCESS(Status)) return Status;
    if (Attributes.ImageName == NULL) return STATUS_INVALID_PARAMETER;

    /* The name is the caller's: it is read once, into the kernel's memory */
    ImageName.Buffer = ExAllocatePoolWithTag(PagedPool, Attributes.ImageNameLength, TAG_PS_USER_PROCESS);
    if (ImageName.Buffer == NULL) return STATUS_INSUFFICIENT_RESOURCES;
    _SEH2_TRY
    {
        if (PreviousMode != KernelMode)
            ProbeForRead(Attributes.ImageName, Attributes.ImageNameLength, sizeof(WCHAR));
        RtlCopyMemory(ImageName.Buffer, Attributes.ImageName, Attributes.ImageNameLength);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(ImageName.Buffer, TAG_PS_USER_PROCESS);
        return Status;
    }
    ImageName.Length = ImageName.MaximumLength = (USHORT)Attributes.ImageNameLength;

    Status = PspOpenImageSection(&ImageName,
                                 Info.InitState.AdditionalFileAccess,
                                 &FileHandle,
                                 &Section,
                                 &FailState);
    ExFreePoolWithTag(ImageName.Buffer, TAG_PS_USER_PROCESS);
    if (NT_SUCCESS(Status))
    {
        Status = MmGetSectionImageInformation(Section, &ImageInformation);
        if (NT_SUCCESS(Status) &&
            (!PspIsRunnableMachine(ImageInformation.Machine) ||
             ((Attributes.MachineType != 0) && (Attributes.MachineType != ImageInformation.Machine))))
        {
            FailState = PsCreateFailMachineMismatch;
            Status = STATUS_INVALID_IMAGE_FORMAT;
        }
        if (!NT_SUCCESS(Status))
        {
            ObDereferenceObject(Section);
            ZwClose(FileHandle);
        }
    }

    if (!NT_SUCCESS(Status))
    {
        /*
         * The caller is told which step failed, which is the only way it can
         * tell a missing image from one it cannot run.
         */
        RtlZeroMemory(&Info.InitState, sizeof(Info.InitState));
        Info.State = FailState;
        _SEH2_TRY
        {
            *CreateInfo = Info;
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            /* The status already says the creation failed */
        }
        _SEH2_END;
        return Status;
    }

    Status = PspCreateProcess(&NewProcess,
                              ProcessDesiredAccess,
                              ProcessObjectAttributes,
                              Attributes.ParentProcess ? Attributes.ParentProcess : NtCurrentProcess(),
                              ProcessFlags,
                              NULL,
                              Attributes.DebugPort,
                              NULL,
                              FALSE,
                              Section,
                              &Process);
    if (!NT_SUCCESS(Status))
    {
        ObDereferenceObject(Section);
        ZwClose(FileHandle);
        return Status;
    }

    if (Attributes.Token != NULL) Status = PspSetCreateToken(Process, Attributes.Token, PreviousMode);
    if (NT_SUCCESS(Status) && Attributes.HasErrorMode)
        Process->DefaultHardErrorProcessing = Attributes.ErrorMode;

    if (NT_SUCCESS(Status))
    {
        Status = PspWriteProcessParameters(Process,
                                           ProcessParameters,
                                           Attributes.HasStdHandleInfo ? &Attributes.StdHandleInfo : NULL,
                                           ImageInformation.SubSystemType,
                                           PreviousMode,
                                           &RemoteParameters,
                                           &RemoteParameters32);
    }

    /* The stack of the first thread, as kernel32 sizes it */
    if (NT_SUCCESS(Status))
    {
        KeStackAttachProcess(&Process->Pcb, &ApcState);
        Status = PspAllocateUserStack(max(ImageInformation.MaximumStackSize, PSP_MIN_STACK_RESERVE),
                                      max(ImageInformation.CommittedStackSize, PAGE_SIZE),
                                      0,
                                      &InitialTeb);
        KeUnstackDetachProcess(&ApcState);
    }

    /*
     * The thread is made last, because it is what starts the process
     * running: nothing of the process may still need changing by then.
     */
    if (NT_SUCCESS(Status))
    {
        PspInitializeUserThreadContext(&Context,
                                       ImageInformation.TransferAddress,
                                       Process->Peb,
                                       InitialTeb.StackBase);
        Status = PspCreateThread(&NewThread,
                                 ThreadDesiredAccess,
                                 ThreadObjectAttributes,
                                 NULL,
                                 Process,
                                 &ClientId,
                                 &Context,
                                 &InitialTeb,
                                 ThreadFlags,
                                 NULL,
                                 NULL,
                                 &Teb);
    }

    /* Where the thread's own block landed and the IDs go back once the thread exists */
    if (NT_SUCCESS(Status))
    {
        _SEH2_TRY
        {
            if (Attributes.ClientId != NULL)
            {
                if (PreviousMode != KernelMode)
                    ProbeForWrite(Attributes.ClientId, sizeof(CLIENT_ID), sizeof(ULONG));
                *Attributes.ClientId = ClientId;
            }
            if (Attributes.TebAddress != NULL)
            {
                if (PreviousMode != KernelMode)
                    ProbeForWrite(Attributes.TebAddress, sizeof(PVOID), sizeof(ULONG));
                *Attributes.TebAddress = Teb;
            }
            if (Attributes.ImageInfo != NULL)
            {
                if (PreviousMode != KernelMode)
                    ProbeForWrite(Attributes.ImageInfo, sizeof(SECTION_IMAGE_INFORMATION), sizeof(ULONG));
                *Attributes.ImageInfo = ImageInformation;
            }
            if (ProcessParameters != NULL) ParameterFlags = ProcessParameters->Flags;
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = _SEH2_GetExceptionCode();
        }
        _SEH2_END;
    }

    /* The image's file and section go back as handles of the caller's own */
    if (NT_SUCCESS(Status))
        Status = PspHandOutImageHandles(Section, PreviousMode, &FileHandle, &SectionHandle);
    ObDereferenceObject(Section);

    if (!NT_SUCCESS(Status))
    {
        PspTerminateProcess(Process, Status);
        ObDereferenceObject(Process);
        if (NewThread != NULL) ObCloseHandle(NewThread, PreviousMode);
        ObCloseHandle(NewProcess, PreviousMode);
        if (FileHandle != NULL) ZwClose(FileHandle);
        return Status;
    }

    /*
     * The creation worked, so the caller is handed what it needs to go on
     * with: the two handles, and in the record the file and the section it
     * ended up with along with where the process's own blocks landed.
     */
    RtlZeroMemory(&Info.SuccessState, sizeof(Info.SuccessState));
    Info.State = PsCreateSuccess;
    Info.SuccessState.FileHandle = FileHandle;
    Info.SuccessState.SectionHandle = SectionHandle;
    Info.SuccessState.UserProcessParametersNative = (ULONGLONG)(ULONG_PTR)RemoteParameters;
    Info.SuccessState.UserProcessParametersWow64 = RemoteParameters32;
    Info.SuccessState.CurrentParameterFlags = ParameterFlags;
    Info.SuccessState.PebAddressNative = (ULONGLONG)(ULONG_PTR)Process->Peb;
#ifdef BUILD_WOW64_ENABLED
    if (Process->Wow64Process != NULL)
        Info.SuccessState.PebAddressWow64 = PtrToUlong(Process->Wow64Process->Peb);
#endif
    ObDereferenceObject(Process);

    _SEH2_TRY
    {
        *CreateInfo = Info;
        *ProcessHandle = NewProcess;
        *ThreadHandle = NewThread;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    return Status;
}

/*
 * The stack a thread gets when the caller leaves a size out is the one the
 * image of the process asks for.
 */
static
NTSTATUS
PspGetThreadStackSize(IN PEPROCESS Process,
                      IN BOOLEAN Wow64Thread,
                      IN OUT PSIZE_T Reserve,
                      IN OUT PSIZE_T Commit)
{
    SECTION_IMAGE_INFORMATION ImageInformation;
    SIZE_T ImageReserve = 0, ImageCommit = 0;

    PAGED_CODE();

    if ((*Reserve > (ULONG_PTR)MmHighestUserAddress) || (*Commit > (ULONG_PTR)MmHighestUserAddress))
        return STATUS_INVALID_PARAMETER;

#ifdef BUILD_WOW64_ENABLED
    if (Wow64Thread)
    {
        ImageReserve = Process->Wow64Process->StackReserve32;
        ImageCommit = Process->Wow64Process->StackCommit32;
    }
    else
#endif
    if ((Process->SectionObject != NULL) &&
        NT_SUCCESS(MmGetSectionImageInformation(Process->SectionObject, &ImageInformation)))
    {
        ImageReserve = ImageInformation.MaximumStackSize;
        ImageCommit = ImageInformation.CommittedStackSize;
    }

    if (*Reserve == 0) *Reserve = max(ImageReserve, PSP_MIN_STACK_RESERVE);
    if (*Commit == 0) *Commit = ImageCommit;
    if (*Commit == 0) *Commit = PAGE_SIZE;

    /* A caller that wants more in use than reserved gets it, in steps of 1 MB */
    if (*Commit >= *Reserve) *Reserve = ROUND_UP(*Commit, 1024 * 1024);
    return STATUS_SUCCESS;
}

/*
 * Makes one more thread. Unlike NtCreateThread, the caller only names the
 * routine: the stack and the context are made here, which is what lets a
 * 64-bit program start a 32-bit routine in a WoW64 process.
 */
NTSTATUS
NTAPI
NtCreateThreadEx(OUT PHANDLE ThreadHandle,
                 IN ACCESS_MASK DesiredAccess,
                 IN POBJECT_ATTRIBUTES ObjectAttributes OPTIONAL,
                 IN HANDLE ProcessHandle,
                 IN PVOID StartRoutine,
                 IN PVOID Argument OPTIONAL,
                 IN ULONG CreateFlags,
                 IN SIZE_T ZeroBits,
                 IN SIZE_T StackSize,
                 IN SIZE_T MaximumStackSize,
                 IN OUT PPS_ATTRIBUTE_LIST AttributeList OPTIONAL)
{
    KPROCESSOR_MODE PreviousMode = ExGetPreviousMode();
    PSP_CREATE_ATTRIBUTES Attributes;
    BOOLEAN Wow64Thread = FALSE;
    INITIAL_TEB InitialTeb;
    KAPC_STATE ApcState;
    PEPROCESS Process;
    CONTEXT Context;
    CLIENT_ID ClientId;
    PTEB Teb = NULL;
    NTSTATUS Status;

    PAGED_CODE();

    if (CreateFlags & ~(THREAD_CREATE_FLAGS_CREATE_SUSPENDED |
                        THREAD_CREATE_FLAGS_SKIP_THREAD_ATTACH |
                        THREAD_CREATE_FLAGS_HIDE_FROM_DEBUGGER))
    {
        return STATUS_INVALID_PARAMETER;
    }
    if (PspRtlUserThreadStart == NULL) return STATUS_NOT_SUPPORTED;

    Status = PspCaptureAttributes(AttributeList, PreviousMode, &Attributes);
    if (!NT_SUCCESS(Status)) return Status;

    /* What only means something for a process */
    if ((Attributes.ParentProcess != NULL) || (Attributes.DebugPort != NULL) ||
        (Attributes.Token != NULL) || (Attributes.ImageName != NULL) ||
        (Attributes.ImageInfo != NULL) || (Attributes.MachineType != 0) ||
        Attributes.HasErrorMode || Attributes.HasStdHandleInfo)
    {
        return STATUS_INVALID_PARAMETER;
    }

    if (PreviousMode != KernelMode)
    {
        _SEH2_TRY
        {
            ProbeForWriteHandle(ThreadHandle);
            if (Attributes.ClientId != NULL)
                ProbeForWrite(Attributes.ClientId, sizeof(CLIENT_ID), sizeof(ULONG));
            if (Attributes.TebAddress != NULL)
                ProbeForWrite(Attributes.TebAddress, sizeof(PVOID), sizeof(ULONG));
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            _SEH2_YIELD(return _SEH2_GetExceptionCode());
        }
        _SEH2_END;
    }

    Status = ObReferenceObjectByHandle(ProcessHandle,
                                       PROCESS_CREATE_THREAD,
                                       PsProcessType,
                                       PreviousMode,
                                       (PVOID*)&Process,
                                       NULL);
    if (!NT_SUCCESS(Status)) return Status;

    if (!ExAcquireRundownProtection(&Process->RundownProtect))
    {
        ObDereferenceObject(Process);
        return STATUS_PROCESS_IS_TERMINATING;
    }

    /* The system process has no user mode to start a thread in */
    if (Process->Peb == NULL)
    {
        Status = STATUS_INVALID_HANDLE;
        goto Done;
    }

#ifdef BUILD_WOW64_ENABLED
    /* The stack of 32-bit code is below 2 GB */
    if (PspIsWow64StartRoutine(Process, StartRoutine))
    {
        Wow64Thread = TRUE;
        if ((ZeroBits == 0) || (ZeroBits > MM_HIGHEST_USER_ADDRESS_WOW64))
            ZeroBits = MM_HIGHEST_USER_ADDRESS_WOW64;
    }
#endif

    Status = PspGetThreadStackSize(Process, Wow64Thread, &MaximumStackSize, &StackSize);
    if (!NT_SUCCESS(Status)) goto Done;

    KeStackAttachProcess(&Process->Pcb, &ApcState);
    Status = PspAllocateUserStack(MaximumStackSize, StackSize, ZeroBits, &InitialTeb);
    KeUnstackDetachProcess(&ApcState);
    if (!NT_SUCCESS(Status)) goto Done;

#ifdef BUILD_WOW64_ENABLED
    if (Wow64Thread)
        PspInitializeWow64ThreadContext(Process, &Context, StartRoutine, Argument, InitialTeb.StackBase);
    else
#endif
        PspInitializeUserThreadContext(&Context, StartRoutine, Argument, InitialTeb.StackBase);

    Status = PspCreateThread(ThreadHandle,
                             DesiredAccess,
                             ObjectAttributes,
                             NULL,
                             Process,
                             &ClientId,
                             &Context,
                             &InitialTeb,
                             CreateFlags,
                             NULL,
                             NULL,
                             &Teb);
    if (!NT_SUCCESS(Status))
    {
        KeStackAttachProcess(&Process->Pcb, &ApcState);
        PspFreeUserStack(&InitialTeb);
        KeUnstackDetachProcess(&ApcState);
        goto Done;
    }

    /* The thread is there and may be running: from here on nothing fails */
    _SEH2_TRY
    {
        if (Attributes.ClientId != NULL) *Attributes.ClientId = ClientId;
        if (Attributes.TebAddress != NULL) *Attributes.TebAddress = Teb;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        /* It was good memory a moment ago */
    }
    _SEH2_END;

Done:
    ExReleaseRundownProtection(&Process->RundownProtect);
    ObDereferenceObject(Process);
    return Status;
}

/* EOF */
