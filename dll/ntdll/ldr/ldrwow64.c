/*
 * PROJECT:     ReactOS Gaming (NT6) NT User-Mode Library
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The native loader side of WoW64
 *
 * In a WoW64 process the native ntdll only brings the WoW64 runtime up: it
 * completes LdrSystemDllInitBlock with the entry points of the i386 ntdll
 * (which the kernel mapped, PspMapWow64SystemDll), gives the process the
 * process parameters the side that lacks them needs, loads wow64.dll and
 * hands every thread to Wow64LdrpInitialize. Adapted from LiberNT
 * (dll/ntdll/ldr/ldrinit.c, LdrpInitializeWow64 and LdrpGetWow64Export; the
 * 32-bit parameters follow ntos/ps/psuserprocess.c,
 * PspBuildProcessParameters32) to the NtCreateProcess model of this tree, in
 * which the parent writes the parameters of one side only.
 */

#include <ntdll.h>

#ifdef _WIN64

#include <reactos/wow64shared.h>

#define NDEBUG
#include <debug.h>

/*
 * The kernel writes the place of the i386 ntdll (ntdll_handle) and its
 * RtlUserThreadStart; LdrpInitializeWow64 writes the other entry points.
 */
SYSTEM_DLL_INIT_BLOCK LdrSystemDllInitBlock = { sizeof(SYSTEM_DLL_INIT_BLOCK) };

/* Called by KiUserExceptionDispatcher before it dispatches (dispatch.S) */
extern PVOID LdrpWow64PrepareForException;

/* wow64.dll!Wow64LdrpInitialize, which every thread is handed to */
VOID (NTAPI *LdrpWow64LdrpInitialize)(PCONTEXT Context);

/* A thread of a WoW64 process has a TEB32; the kernel links the two TEBs */
BOOLEAN
NTAPI
LdrpIsWow64Process(VOID)
{
    return WOW64_TEB_WOWTEBOFFSET(NtCurrentTeb()) != 0;
}

static
PEB32 *
LdrpGetPeb32(VOID)
{
    ULONG_PTR Peb32 = 0;

    if (!NT_SUCCESS(NtQueryInformationProcess(NtCurrentProcess(),
                                              ProcessWow64Information,
                                              &Peb32,
                                              sizeof(Peb32),
                                              NULL)))
    {
        return NULL;
    }
    return (PEB32 *)Peb32;
}

/* Length of an environment block, its final double NUL included */
static
SIZE_T
LdrpEnvironmentSize(IN PCWSTR Environment)
{
    PCWSTR Current = Environment;

    if (Environment == NULL) return 0;
    while (*Current) Current += wcslen(Current) + 1;
    return (Current + 1 - Environment) * sizeof(WCHAR);
}

/* The size a string takes in a parameter block: what it holds and a NUL */
static
SIZE_T
LdrpParameterStringSize(IN USHORT Length, IN USHORT MaximumLength, IN ULONG_PTR Buffer)
{
    if (Buffer == 0) return 0;
    return ALIGN_UP_BY(max((SIZE_T)MaximumLength, (SIZE_T)Length + sizeof(WCHAR)), sizeof(ULONG_PTR));
}

static
VOID
LdrpCopyString64To32(OUT PWOW64_UNICODE_STRING Target,
                     IN PCUNICODE_STRING Source,
                     IN PUCHAR Block,
                     IN OUT PSIZE_T Offset)
{
    SIZE_T Size = LdrpParameterStringSize(Source->Length, Source->MaximumLength, (ULONG_PTR)Source->Buffer);

    RtlZeroMemory(Target, sizeof(*Target));
    if (Size == 0) return;

    RtlCopyMemory(Block + *Offset, Source->Buffer, Source->Length);
    *(PWCHAR)(Block + *Offset + Source->Length) = UNICODE_NULL;
    Target->Length = Source->Length;
    Target->MaximumLength = (USHORT)min(Size, MAXUSHORT);
    Target->Buffer = PtrToUlong(Block + *Offset);
    *Offset += Size;
}

static
VOID
LdrpCopyString32To64(OUT PUNICODE_STRING Target,
                     IN PWOW64_UNICODE_STRING Source,
                     IN ULONG_PTR SourceBase,
                     IN PUCHAR Block,
                     IN OUT PSIZE_T Offset)
{
    SIZE_T Size = LdrpParameterStringSize(Source->Length, Source->MaximumLength, Source->Buffer);
    PCWSTR Buffer = (PCWSTR)(SourceBase + Source->Buffer);

    RtlZeroMemory(Target, sizeof(*Target));
    if (Size == 0) return;

    RtlCopyMemory(Block + *Offset, Buffer, Source->Length);
    *(PWCHAR)(Block + *Offset + Source->Length) = UNICODE_NULL;
    Target->Length = Source->Length;
    Target->MaximumLength = (USHORT)min(Size, MAXUSHORT);
    Target->Buffer = (PWSTR)(Block + *Offset);
    *Offset += Size;
}

/*
 * A 64-bit parent wrote the native parameters: give the PEB32 a 32-bit copy,
 * in the 32-bit address space, for the i386 loader and kernel32.
 */
static
NTSTATUS
LdrpCreateWow64Parameters32(IN PEB32 *Peb32,
                            IN PRTL_USER_PROCESS_PARAMETERS Parameters)
{
    PWOW64_USER_PROCESS_PARAMETERS Parameters32;
    SIZE_T EnvironmentSize, Size, Offset;
    BOOLEAN CopyEnvironment;
    PVOID Base = NULL;
    NTSTATUS Status;

    /* The parameters are normalized by now (RtlNormalizeProcessParams) */
    EnvironmentSize = LdrpEnvironmentSize(Parameters->Environment);
    CopyEnvironment = (Parameters->Environment != NULL) &&
                      ((ULONG_PTR)Parameters->Environment + EnvironmentSize - 1 > WOW64_HIGHEST_USER_ADDRESS);

    Size = sizeof(WOW64_USER_PROCESS_PARAMETERS) +
           LdrpParameterStringSize(Parameters->CurrentDirectory.DosPath.Length, Parameters->CurrentDirectory.DosPath.MaximumLength, (ULONG_PTR)Parameters->CurrentDirectory.DosPath.Buffer) +
           LdrpParameterStringSize(Parameters->DllPath.Length, Parameters->DllPath.MaximumLength, (ULONG_PTR)Parameters->DllPath.Buffer) +
           LdrpParameterStringSize(Parameters->ImagePathName.Length, Parameters->ImagePathName.MaximumLength, (ULONG_PTR)Parameters->ImagePathName.Buffer) +
           LdrpParameterStringSize(Parameters->CommandLine.Length, Parameters->CommandLine.MaximumLength, (ULONG_PTR)Parameters->CommandLine.Buffer) +
           LdrpParameterStringSize(Parameters->WindowTitle.Length, Parameters->WindowTitle.MaximumLength, (ULONG_PTR)Parameters->WindowTitle.Buffer) +
           LdrpParameterStringSize(Parameters->DesktopInfo.Length, Parameters->DesktopInfo.MaximumLength, (ULONG_PTR)Parameters->DesktopInfo.Buffer) +
           LdrpParameterStringSize(Parameters->ShellInfo.Length, Parameters->ShellInfo.MaximumLength, (ULONG_PTR)Parameters->ShellInfo.Buffer) +
           LdrpParameterStringSize(Parameters->RuntimeData.Length, Parameters->RuntimeData.MaximumLength, (ULONG_PTR)Parameters->RuntimeData.Buffer) +
           (CopyEnvironment ? ALIGN_UP_BY(EnvironmentSize, sizeof(ULONG_PTR)) : 0);

    Status = NtAllocateVirtualMemory(NtCurrentProcess(),
                                     &Base,
                                     WOW64_HIGHEST_USER_ADDRESS,
                                     &Size,
                                     MEM_RESERVE | MEM_COMMIT,
                                     PAGE_READWRITE);
    if (!NT_SUCCESS(Status)) return Status;

    Parameters32 = Base;
    Offset = sizeof(WOW64_USER_PROCESS_PARAMETERS);

    Parameters32->Flags = Parameters->Flags | RTL_USER_PROCESS_PARAMETERS_NORMALIZED;
    Parameters32->DebugFlags = Parameters->DebugFlags;
    Parameters32->ConsoleHandle = HandleToUlong(Parameters->ConsoleHandle);
    Parameters32->ConsoleFlags = Parameters->ConsoleFlags;
    Parameters32->StandardInput = HandleToUlong(Parameters->StandardInput);
    Parameters32->StandardOutput = HandleToUlong(Parameters->StandardOutput);
    Parameters32->StandardError = HandleToUlong(Parameters->StandardError);
    Parameters32->CurrentDirectory.Handle = HandleToUlong(Parameters->CurrentDirectory.Handle);
    Parameters32->StartingX = Parameters->StartingX;
    Parameters32->StartingY = Parameters->StartingY;
    Parameters32->CountX = Parameters->CountX;
    Parameters32->CountY = Parameters->CountY;
    Parameters32->CountCharsX = Parameters->CountCharsX;
    Parameters32->CountCharsY = Parameters->CountCharsY;
    Parameters32->FillAttribute = Parameters->FillAttribute;
    Parameters32->WindowFlags = Parameters->WindowFlags;
    Parameters32->ShowWindowFlags = Parameters->ShowWindowFlags;

    LdrpCopyString64To32(&Parameters32->CurrentDirectory.DosPath, &Parameters->CurrentDirectory.DosPath, Base, &Offset);
    LdrpCopyString64To32(&Parameters32->DllPath, &Parameters->DllPath, Base, &Offset);
    LdrpCopyString64To32(&Parameters32->ImagePathName, &Parameters->ImagePathName, Base, &Offset);
    LdrpCopyString64To32(&Parameters32->CommandLine, &Parameters->CommandLine, Base, &Offset);
    LdrpCopyString64To32(&Parameters32->WindowTitle, &Parameters->WindowTitle, Base, &Offset);
    LdrpCopyString64To32(&Parameters32->DesktopInfo, &Parameters->DesktopInfo, Base, &Offset);
    LdrpCopyString64To32(&Parameters32->ShellInfo, &Parameters->ShellInfo, Base, &Offset);
    LdrpCopyString64To32(&Parameters32->RuntimeData, &Parameters->RuntimeData, Base, &Offset);

    /* The environment is shared when 32-bit code can reach it */
    if (CopyEnvironment)
    {
        RtlCopyMemory((PUCHAR)Base + Offset, Parameters->Environment, EnvironmentSize);
        Parameters32->Environment = PtrToUlong((PUCHAR)Base + Offset);
        Offset += ALIGN_UP_BY(EnvironmentSize, sizeof(ULONG_PTR));
    }
    else
    {
        Parameters32->Environment = PtrToUlong(Parameters->Environment);
    }

    Parameters32->MaximumLength = (ULONG)Size;
    Parameters32->Length = (ULONG)Offset;
    Peb32->ProcessParameters = PtrToUlong(Parameters32);
    return STATUS_SUCCESS;
}

/*
 * A 32-bit parent wrote the 32-bit parameters only: give the native PEB a
 * native copy, before the native loader reads it.
 */
NTSTATUS
NTAPI
LdrpCreateWow64NativeParameters(VOID)
{
    PEB32 *Peb32 = LdrpGetPeb32();
    PWOW64_USER_PROCESS_PARAMETERS Parameters32;
    PRTL_USER_PROCESS_PARAMETERS Parameters;
    ULONG_PTR SourceBase;
    SIZE_T Size, Offset;
    PVOID Base = NULL;
    NTSTATUS Status;

    if ((Peb32 == NULL) || (Peb32->ProcessParameters == 0)) return STATUS_INVALID_PARAMETER;
    Parameters32 = ULongToPtr(Peb32->ProcessParameters);

    /* Strings of a block that is not normalized are offsets from the block */
    SourceBase = (Parameters32->Flags & RTL_USER_PROCESS_PARAMETERS_NORMALIZED) ? 0 : (ULONG_PTR)Parameters32;

    Size = sizeof(RTL_USER_PROCESS_PARAMETERS) +
           LdrpParameterStringSize(Parameters32->CurrentDirectory.DosPath.Length, Parameters32->CurrentDirectory.DosPath.MaximumLength, Parameters32->CurrentDirectory.DosPath.Buffer) +
           LdrpParameterStringSize(Parameters32->DllPath.Length, Parameters32->DllPath.MaximumLength, Parameters32->DllPath.Buffer) +
           LdrpParameterStringSize(Parameters32->ImagePathName.Length, Parameters32->ImagePathName.MaximumLength, Parameters32->ImagePathName.Buffer) +
           LdrpParameterStringSize(Parameters32->CommandLine.Length, Parameters32->CommandLine.MaximumLength, Parameters32->CommandLine.Buffer) +
           LdrpParameterStringSize(Parameters32->WindowTitle.Length, Parameters32->WindowTitle.MaximumLength, Parameters32->WindowTitle.Buffer) +
           LdrpParameterStringSize(Parameters32->DesktopInfo.Length, Parameters32->DesktopInfo.MaximumLength, Parameters32->DesktopInfo.Buffer) +
           LdrpParameterStringSize(Parameters32->ShellInfo.Length, Parameters32->ShellInfo.MaximumLength, Parameters32->ShellInfo.Buffer) +
           LdrpParameterStringSize(Parameters32->RuntimeData.Length, Parameters32->RuntimeData.MaximumLength, Parameters32->RuntimeData.Buffer);

    Status = NtAllocateVirtualMemory(NtCurrentProcess(),
                                     &Base,
                                     0,
                                     &Size,
                                     MEM_RESERVE | MEM_COMMIT,
                                     PAGE_READWRITE);
    if (!NT_SUCCESS(Status)) return Status;

    Parameters = Base;
    Offset = sizeof(RTL_USER_PROCESS_PARAMETERS);

    Parameters->Flags = Parameters32->Flags | RTL_USER_PROCESS_PARAMETERS_NORMALIZED;
    Parameters->DebugFlags = Parameters32->DebugFlags;
    Parameters->ConsoleHandle = LongToHandle((LONG)Parameters32->ConsoleHandle);
    Parameters->ConsoleFlags = Parameters32->ConsoleFlags;
    Parameters->StandardInput = LongToHandle((LONG)Parameters32->StandardInput);
    Parameters->StandardOutput = LongToHandle((LONG)Parameters32->StandardOutput);
    Parameters->StandardError = LongToHandle((LONG)Parameters32->StandardError);
    Parameters->CurrentDirectory.Handle = LongToHandle((LONG)Parameters32->CurrentDirectory.Handle);
    Parameters->StartingX = Parameters32->StartingX;
    Parameters->StartingY = Parameters32->StartingY;
    Parameters->CountX = Parameters32->CountX;
    Parameters->CountY = Parameters32->CountY;
    Parameters->CountCharsX = Parameters32->CountCharsX;
    Parameters->CountCharsY = Parameters32->CountCharsY;
    Parameters->FillAttribute = Parameters32->FillAttribute;
    Parameters->WindowFlags = Parameters32->WindowFlags;
    Parameters->ShowWindowFlags = Parameters32->ShowWindowFlags;
    Parameters->Environment = (PWSTR)(SourceBase ? SourceBase + Parameters32->Environment
                                                 : (ULONG_PTR)Parameters32->Environment);

    LdrpCopyString32To64(&Parameters->CurrentDirectory.DosPath, &Parameters32->CurrentDirectory.DosPath, SourceBase, Base, &Offset);
    LdrpCopyString32To64(&Parameters->DllPath, &Parameters32->DllPath, SourceBase, Base, &Offset);
    LdrpCopyString32To64(&Parameters->ImagePathName, &Parameters32->ImagePathName, SourceBase, Base, &Offset);
    LdrpCopyString32To64(&Parameters->CommandLine, &Parameters32->CommandLine, SourceBase, Base, &Offset);
    LdrpCopyString32To64(&Parameters->WindowTitle, &Parameters32->WindowTitle, SourceBase, Base, &Offset);
    LdrpCopyString32To64(&Parameters->DesktopInfo, &Parameters32->DesktopInfo, SourceBase, Base, &Offset);
    LdrpCopyString32To64(&Parameters->ShellInfo, &Parameters32->ShellInfo, SourceBase, Base, &Offset);
    LdrpCopyString32To64(&Parameters->RuntimeData, &Parameters32->RuntimeData, SourceBase, Base, &Offset);

    Parameters->MaximumLength = (ULONG)Size;
    Parameters->Length = (ULONG)Offset;
    NtCurrentPeb()->ProcessParameters = Parameters;
    return STATUS_SUCCESS;
}

/* An export of the i386 ntdll, as an address 32-bit code can use */
static
NTSTATUS
LdrpGetWow64Export(IN PVOID Module,
                   IN PCSTR Name,
                   OUT PULONG64 Address,
                   IN BOOLEAN Required)
{
    PVOID Routine = RtlFindExportedRoutineByName(Module, Name);

    if (Routine == NULL)
    {
        *Address = 0;
        if (Required) DPRINT1("LDR: WoW64: the i386 ntdll has no %s\n", Name);
        return Required ? STATUS_ENTRYPOINT_NOT_FOUND : STATUS_SUCCESS;
    }

    if ((ULONG_PTR)Routine > MAXULONG) return STATUS_INVALID_ADDRESS;
    *Address = (ULONG_PTR)Routine;
    return STATUS_SUCCESS;
}

/*
 * Brings WoW64 up for the process, at the end of the native process
 * initialization. The native loader goes no further in a WoW64 process: the
 * image and its imports are 32-bit, the i386 ntdll loads them.
 */
NTSTATUS
NTAPI
LdrpInitializeWow64(VOID)
{
    UNICODE_STRING Path, SystemRoot;
    WCHAR PathBuffer[MAX_PATH];
    PIMAGE_NT_HEADERS32 NtHeader;
    PVOID Ntdll32, Wow64Module;
    PVOID Wow64LdrpInitialize, Wow64PrepareForException;
    PEB32 *Peb32;
    NTSTATUS Status;

    /* The kernel mapped the i386 ntdll (PspMapWow64SystemDll) */
    Ntdll32 = (PVOID)(ULONG_PTR)LdrSystemDllInitBlock.ntdll_handle;
    if (Ntdll32 == NULL) return STATUS_INVALID_IMAGE_FORMAT;

    NtHeader = (PIMAGE_NT_HEADERS32)RtlImageNtHeader(Ntdll32);
    if ((NtHeader == NULL) ||
        (NtHeader->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) ||
        (NtHeader->FileHeader.Machine != IMAGE_FILE_MACHINE_I386))
    {
        return STATUS_INVALID_IMAGE_FORMAT;
    }

    /* Nothing has run in it yet; relocate it when it is not at its base */
    if ((ULONG_PTR)Ntdll32 != NtHeader->OptionalHeader.ImageBase)
    {
        Status = LdrpSetProtection(Ntdll32, FALSE);
        if (NT_SUCCESS(Status))
        {
            Status = LdrRelocateImageWithBias(Ntdll32,
                                              0,
                                              NULL,
                                              STATUS_SUCCESS,
                                              STATUS_CONFLICTING_ADDRESSES,
                                              STATUS_INVALID_IMAGE_FORMAT);
        }
        if (NT_SUCCESS(Status)) Status = LdrpSetProtection(Ntdll32, TRUE);
        if (!NT_SUCCESS(Status)) return Status;
    }

    /* Where wow64 starts 32-bit code */
    Status = LdrpGetWow64Export(Ntdll32, "LdrInitializeThunk", &LdrSystemDllInitBlock.pLdrInitializeThunk, TRUE);
    if (NT_SUCCESS(Status))
        Status = LdrpGetWow64Export(Ntdll32, "KiUserExceptionDispatcher", &LdrSystemDllInitBlock.pKiUserExceptionDispatcher, TRUE);
    if (NT_SUCCESS(Status))
        Status = LdrpGetWow64Export(Ntdll32, "KiUserApcDispatcher", &LdrSystemDllInitBlock.pKiUserApcDispatcher, TRUE);
    if (NT_SUCCESS(Status))
        Status = LdrpGetWow64Export(Ntdll32, "KiUserCallbackDispatcher", &LdrSystemDllInitBlock.pKiUserCallbackDispatcher, TRUE);
    if (NT_SUCCESS(Status))
        Status = LdrpGetWow64Export(Ntdll32, "RtlUserThreadStart", &LdrSystemDllInitBlock.pRtlUserThreadStart, TRUE);
    if (!NT_SUCCESS(Status)) return Status;

    /* The side the parent did not write */
    Peb32 = LdrpGetPeb32();
    if (Peb32 == NULL) return STATUS_INVALID_IMAGE_FORMAT;
    if (Peb32->ProcessParameters == 0)
    {
        Status = LdrpCreateWow64Parameters32(Peb32, NtCurrentPeb()->ProcessParameters);
        if (!NT_SUCCESS(Status)) return Status;
    }

    /* The runtime, from the native system directory */
    RtlInitEmptyUnicodeString(&Path, PathBuffer, sizeof(PathBuffer));
    RtlInitUnicodeString(&SystemRoot, SharedUserData->NtSystemRoot);
    Status = RtlAppendUnicodeStringToString(&Path, &SystemRoot);
    if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(&Path, L"\\System32\\wow64.dll");
    if (NT_SUCCESS(Status)) Status = LdrLoadDll(NULL, NULL, &Path, &Wow64Module);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("LDR: WoW64: cannot load %wZ (0x%lx)\n", &Path, Status);
        return Status;
    }

    Wow64LdrpInitialize = RtlFindExportedRoutineByName(Wow64Module, "Wow64LdrpInitialize");
    Wow64PrepareForException = RtlFindExportedRoutineByName(Wow64Module, "Wow64PrepareForException");
    if ((Wow64LdrpInitialize == NULL) || (Wow64PrepareForException == NULL)) return STATUS_ENTRYPOINT_NOT_FOUND;

    LdrpWow64PrepareForException = Wow64PrepareForException;
    LdrpWow64LdrpInitialize = (VOID (NTAPI *)(PCONTEXT))Wow64LdrpInitialize;
    return STATUS_SUCCESS;
}

#endif /* _WIN64 */
