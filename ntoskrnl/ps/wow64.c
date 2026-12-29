/*
 * PROJECT:     ReactOS Gaming (NT6) Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     WoW64: the i386 ntdll of 32-bit processes, the threads that
 *              run 32-bit code and their 32-bit context
 *
 * Modelled on LiberNT: ntos/ps/psstartup.c (PspLocateWow64SystemDll,
 * PspMapWow64SystemDll), ntos/ps/psuserprocess.c (PspCreateWow64CpuArea),
 * ntos/ps/psthread.c (the two kinds of 32-bit threads) and
 * ntos/ps/psthreadctx.c, ntos/ps/amd64/psarchctx.c (ThreadWow64Context),
 * adapted to the NtCreateProcess/NtCreateThread model of this kernel.
 *
 * A WoW64 thread runs 32-bit code in compatibility mode, switching to 64-bit
 * code itself (wow64cpu) for every system call. It has two stacks: the 32-bit
 * one, below 2 GB, and the native one, at whose top the kernel puts the CPU
 * area: the i386 context the thread runs 32-bit code from, which native TEB
 * TlsSlots[WOW64_TLS_CPURESERVED] points to.
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

#ifdef BUILD_WOW64_ENABLED

#include <reactos/wow64shared.h>

#define PSP_WOW64_CODE_SELECTOR (KGDT64_R3_CMCODE | RPL_MASK)
#define PSP_WOW64_DATA_SELECTOR (KGDT64_R3_DATA | RPL_MASK)
#define PSP_WOW64_TEB_SELECTOR  (KGDT64_R3_CMTEB | RPL_MASK)
#define PSP_WOW64_MXCSR         0x1F80

/* The native stack of a thread a 32-bit caller creates: only wow64 runs on it */
#define PSP_WOW64_NATIVE_STACK_RESERVE (256 * 1024)
#define PSP_WOW64_NATIVE_STACK_COMMIT  (4 * PAGE_SIZE)

/* The 32-bit stack, when the image does not say */
#define PSP_WOW64_DEFAULT_STACK_RESERVE (1024 * 1024)
#define PSP_WOW64_DEFAULT_STACK_COMMIT  PAGE_SIZE

extern PVOID PspSystemDllBase;

static const UNICODE_STRING PspWow64SystemDllName =
    RTL_CONSTANT_STRING(L"\\SystemRoot\\SysWOW64\\ntdll.dll");

/* The i386 ntdll, kept as one section; a system without it runs no 32-bit process */
static PVOID PspWow64SystemDllSection;
static ULONG PspWow64RtlUserThreadStartRva;

/* In the native ntdll: where the 32-bit ntdll is recorded, and the thread exit */
static PVOID PspSystemDllInitBlock;
static PVOID PspSystemDllExitThread;

/* PRIVATE FUNCTIONS **********************************************************/

/*
 * Finds the i386 ntdll at boot and keeps a section of it, with the offset of
 * its RtlUserThreadStart. Without it, or without the native ntdll exports the
 * WoW64 start needs, 32-bit images cannot become processes.
 */
CODE_SEG("INIT")
VOID
NTAPI
PspLocateWow64SystemDll(VOID)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK IoStatusBlock;
    SECTION_IMAGE_INFORMATION ImageInformation;
    LARGE_INTEGER Offset, MaximumSize;
    SIZE_T ViewSize = 0;
    PVOID Base = NULL;
    PVOID Routine = NULL;
    HANDLE FileHandle;
    NTSTATUS Status;

    PAGED_CODE();

    PspSystemDllInitBlock = RtlFindExportedRoutineByName(PspSystemDllBase, "LdrSystemDllInitBlock");
    PspSystemDllExitThread = RtlFindExportedRoutineByName(PspSystemDllBase, "RtlExitUserThread");
    if ((PspSystemDllInitBlock == NULL) || (PspSystemDllExitThread == NULL))
    {
        DPRINT1("WoW64: the native ntdll has no LdrSystemDllInitBlock/RtlExitUserThread\n");
        return;
    }

    InitializeObjectAttributes(&ObjectAttributes,
                               (PUNICODE_STRING)&PspWow64SystemDllName,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);
    Status = ZwOpenFile(&FileHandle,
                        FILE_READ_ACCESS | FILE_EXECUTE | SYNCHRONIZE,
                        &ObjectAttributes,
                        &IoStatusBlock,
                        FILE_SHARE_READ | FILE_SHARE_DELETE,
                        FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("WoW64: no %wZ (0x%lx), 32-bit programs will not run\n", &PspWow64SystemDllName, Status);
        return;
    }

    /* An image section takes its size from the file (MmCreateImageSection reads it) */
    MaximumSize.QuadPart = 0;
    Status = MmCreateSection(&PspWow64SystemDllSection,
                             SECTION_ALL_ACCESS,
                             NULL,
                             &MaximumSize,
                             PAGE_EXECUTE,
                             SEC_IMAGE,
                             FileHandle,
                             NULL);
    ZwClose(FileHandle);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("WoW64: cannot make a section of %wZ (0x%lx)\n", &PspWow64SystemDllName, Status);
        PspWow64SystemDllSection = NULL;
        return;
    }

    Status = MmGetSectionImageInformation(PspWow64SystemDllSection, &ImageInformation);
    if (!NT_SUCCESS(Status) || (ImageInformation.Machine != IMAGE_FILE_MACHINE_I386))
    {
        DPRINT1("WoW64: %wZ is not an i386 image\n", &PspWow64SystemDllName);
        goto Fail;
    }

    /* Look the 32-bit thread start up in a view of it */
    Offset.QuadPart = 0;
    Status = MmMapViewOfSection(PspWow64SystemDllSection,
                                PsGetCurrentProcess(),
                                &Base,
                                MM_HIGHEST_USER_ADDRESS_WOW64,
                                0,
                                &Offset,
                                &ViewSize,
                                ViewShare,
                                0,
                                PAGE_READWRITE);
    if (Status == STATUS_IMAGE_NOT_AT_BASE) Status = STATUS_SUCCESS;
    if (NT_SUCCESS(Status))
    {
        Routine = RtlFindExportedRoutineByName(Base, "RtlUserThreadStart");
        MmUnmapViewOfSection(PsGetCurrentProcess(), Base);
    }

    if (Routine == NULL)
    {
        DPRINT1("WoW64: %wZ has no RtlUserThreadStart (0x%lx)\n", &PspWow64SystemDllName, Status);
        goto Fail;
    }

    PspWow64RtlUserThreadStartRva = (ULONG)((ULONG_PTR)Routine - (ULONG_PTR)Base);
    DPRINT1("WoW64: %wZ located, RtlUserThreadStart at +0x%lx\n",
            &PspWow64SystemDllName, PspWow64RtlUserThreadStartRva);
    return;

Fail:
    ObDereferenceObject(PspWow64SystemDllSection);
    PspWow64SystemDllSection = NULL;
}

/*
 * Maps the i386 ntdll into a new WoW64 process, below 2 GB, and records it in
 * the LdrSystemDllInitBlock of the native ntdll, where the native loader
 * finds it. The native loader relocates it when it is not at its base.
 */
NTSTATUS
NTAPI
PspMapWow64SystemDll(IN PEPROCESS Process,
                     IN PVOID NativeSystemDllBase)
{
    PWOW64_PROCESS Wow64Process = Process->Wow64Process;
    PSYSTEM_DLL_INIT_BLOCK InitBlock;
    LARGE_INTEGER Offset;
    KAPC_STATE ApcState;
    SIZE_T ViewSize = 0;
    PVOID Base = NULL;
    NTSTATUS Status;

    PAGED_CODE();
    ASSERT(Wow64Process != NULL);

    if ((PspWow64SystemDllSection == NULL) || (NativeSystemDllBase == NULL))
        return STATUS_INVALID_IMAGE_FORMAT;

    Offset.QuadPart = 0;
    Status = MmMapViewOfSection(PspWow64SystemDllSection,
                                Process,
                                &Base,
                                MM_HIGHEST_USER_ADDRESS_WOW64,
                                0,
                                &Offset,
                                &ViewSize,
                                ViewShare,
                                0,
                                PAGE_READWRITE);
    if (Status == STATUS_IMAGE_NOT_AT_BASE) Status = STATUS_SUCCESS;
    if (!NT_SUCCESS(Status)) return Status;

    if ((ULONG_PTR)Base + ViewSize > (ULONG_PTR)MM_HIGHEST_USER_ADDRESS_WOW64 + 1)
    {
        MmUnmapViewOfSection(Process, Base);
        return STATUS_CONFLICTING_ADDRESSES;
    }

    /* The block is in the native ntdll of that process, wherever it landed */
    InitBlock = (PSYSTEM_DLL_INIT_BLOCK)((ULONG_PTR)NativeSystemDllBase +
                                         ((ULONG_PTR)PspSystemDllInitBlock - (ULONG_PTR)PspSystemDllBase));

    KeStackAttachProcess(&Process->Pcb, &ApcState);
    _SEH2_TRY
    {
        InitBlock->ntdll_handle = (ULONG_PTR)Base;
        InitBlock->pRtlUserThreadStart = (ULONG_PTR)Base + PspWow64RtlUserThreadStartRva;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    KeUnstackDetachProcess(&ApcState);

    if (!NT_SUCCESS(Status))
    {
        MmUnmapViewOfSection(Process, Base);
        return Status;
    }

    Wow64Process->Ntdll32Base = PtrToUlong(Base);
    Wow64Process->RtlUserThreadStart32 = PtrToUlong(Base) + PspWow64RtlUserThreadStartRva;
    return STATUS_SUCCESS;
}

/* PUBLIC-TO-PS FUNCTIONS *****************************************************/

/*
 * Decides whether a new thread of a WoW64 process runs 32-bit code and, if
 * so, makes its stacks, writes its CPU area and gives back the native
 * context it starts from (native LdrInitializeThunk then wow64, which runs
 * the 32-bit context of the CPU area and never returns to this one).
 *
 * A 32-bit thread is either asked for with a 32-bit context (code selector
 * KGDT64_R3_CMCODE), which is how wow64 passes NtCreateThread on for a 32-bit
 * caller; the caller's stack is then the 32-bit one. Or it is asked for with
 * a native context whose start routine (RCX, as kernel32 sets it) is a 32-bit
 * address, which is how a 64-bit caller starts a 32-bit routine (the first
 * thread of a 32-bit process, CreateRemoteThread); the caller's stack is then
 * the native one and the thread starts at the 32-bit RtlUserThreadStart.
 */
NTSTATUS
NTAPI
PspSetupWow64Thread(IN PEPROCESS Process,
                    IN PCONTEXT ThreadContext,
                    IN PINITIAL_TEB InitialTeb,
                    OUT PCONTEXT NativeContext,
                    OUT PINITIAL_TEB NativeTeb,
                    OUT PINITIAL_TEB Wow64Teb,
                    OUT PVOID *CpuArea,
                    OUT PULONG Wow64StartAddress,
                    OUT PBOOLEAN IsWow64Thread)
{
    PWOW64_PROCESS Wow64Process = Process->Wow64Process;
    WOW64_CPU_INIT CpuInit;
    PXSAVE_FORMAT FxSave = (PXSAVE_FORMAT)CpuInit.Context.ExtendedRegisters;
    CONTEXT Captured;
    KAPC_STATE ApcState;
    BOOLEAN FromCompatContext;
    ULONG_PTR Area;
    NTSTATUS Status = STATUS_SUCCESS;

    PAGED_CODE();

    *IsWow64Thread = FALSE;
    *CpuArea = NULL;
    *Wow64StartAddress = 0;
    RtlZeroMemory(Wow64Teb, sizeof(*Wow64Teb));
    *NativeTeb = *InitialTeb;

    if (Wow64Process == NULL) return STATUS_SUCCESS;

    /* The context may come from user mode */
    _SEH2_TRY
    {
        Captured = *ThreadContext;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    FromCompatContext = (Captured.SegCs == PSP_WOW64_CODE_SELECTOR);
    if (!FromCompatContext && ((Captured.Rcx == 0) || (Captured.Rcx > MM_HIGHEST_USER_ADDRESS_WOW64)))
    {
        /* A native routine: a native thread */
        return STATUS_SUCCESS;
    }

    if (Wow64Process->RtlUserThreadStart32 == 0) return STATUS_INVALID_IMAGE_FORMAT;

    RtlZeroMemory(&CpuInit, sizeof(CpuInit));
    CpuInit.Cpu.Machine = IMAGE_FILE_MACHINE_I386;
    CpuInit.Context.ContextFlags = WOW64_I386_CONTEXT_ALL;
    CpuInit.Context.FloatSave.ControlWord = 0x27F;
    CpuInit.Context.FloatSave.TagWord = 0xFFFF;
    FxSave->ControlWord = 0x27F;
    FxSave->MxCsr = PSP_WOW64_MXCSR;
    CpuInit.Context.EFlags = 0x202;
    CpuInit.Context.SegCs = PSP_WOW64_CODE_SELECTOR;
    CpuInit.Context.SegDs = PSP_WOW64_DATA_SELECTOR;
    CpuInit.Context.SegEs = PSP_WOW64_DATA_SELECTOR;
    CpuInit.Context.SegGs = PSP_WOW64_DATA_SELECTOR;
    CpuInit.Context.SegSs = PSP_WOW64_DATA_SELECTOR;
    CpuInit.Context.SegFs = PSP_WOW64_TEB_SELECTOR;

    KeStackAttachProcess(&Process->Pcb, &ApcState);

    if (FromCompatContext)
    {
        /* The caller made the 32-bit stack; the native one is ours to make */
        *Wow64Teb = *InitialTeb;
        Status = PspAllocateUserStack(PSP_WOW64_NATIVE_STACK_RESERVE,
                                       PSP_WOW64_NATIVE_STACK_COMMIT,
                                       0,
                                       NativeTeb);

        CpuInit.Context.Eip = (ULONG)Captured.Rip;
        CpuInit.Context.Esp = (ULONG)Captured.Rsp;
        CpuInit.Context.Eax = (ULONG)Captured.Rax;
        CpuInit.Context.Ebx = (ULONG)Captured.Rbx;
        CpuInit.Context.Ecx = (ULONG)Captured.Rcx;
        CpuInit.Context.Edx = (ULONG)Captured.Rdx;
        CpuInit.Context.Esi = (ULONG)Captured.Rsi;
        CpuInit.Context.Edi = (ULONG)Captured.Rdi;
        CpuInit.Context.Ebp = (ULONG)Captured.Rbp;
        /* As in i386, EAX has the routine the thread is for */
        *Wow64StartAddress = (ULONG)(Captured.Rax ? Captured.Rax : Captured.Rip);
    }
    else
    {
        /* The caller made the native stack; the 32-bit one is ours to make */
        Status = PspAllocateUserStack(Wow64Process->StackReserve32 ? Wow64Process->StackReserve32 : PSP_WOW64_DEFAULT_STACK_RESERVE,
                                       Wow64Process->StackCommit32 ? Wow64Process->StackCommit32 : PSP_WOW64_DEFAULT_STACK_COMMIT,
                                       MM_HIGHEST_USER_ADDRESS_WOW64,
                                       Wow64Teb);

        /* RtlUserThreadStart(EAX = routine, EBX = parameter), with two free slots for its SEH record */
        CpuInit.Context.Eip = Wow64Process->RtlUserThreadStart32;
        CpuInit.Context.Eax = (ULONG)Captured.Rcx;
        CpuInit.Context.Ebx = (Captured.Rdx == (ULONG_PTR)Process->Peb) ?
                              PtrToUlong(Wow64Process->Peb) : (ULONG)Captured.Rdx;
        CpuInit.Context.Esp = PtrToUlong(Wow64Teb->StackBase) - 3 * sizeof(ULONG);
        *Wow64StartAddress = (ULONG)Captured.Rcx;
    }

    if (NT_SUCCESS(Status))
    {
        /* The CPU area sits on top of the native stack, which starts below it */
        Area = ALIGN_DOWN_BY((ULONG_PTR)NativeTeb->StackBase - sizeof(CpuInit), 16);
        _SEH2_TRY
        {
            RtlCopyMemory((PVOID)Area, &CpuInit, sizeof(CpuInit));
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = _SEH2_GetExceptionCode();
        }
        _SEH2_END;
    }

    if (!NT_SUCCESS(Status))
    {
        if (FromCompatContext) PspFreeUserStack(NativeTeb);
        else PspFreeUserStack(Wow64Teb);
        KeUnstackDetachProcess(&ApcState);
        return Status;
    }

    KeUnstackDetachProcess(&ApcState);

    NativeTeb->StackBase = (PVOID)Area;
    *CpuArea = (PVOID)Area;

    /*
     * The native context only runs the native loader, which hands the thread
     * to wow64; wow64 runs the 32-bit context and does not come back. Should
     * it ever come back, the thread ends.
     */
    RtlZeroMemory(NativeContext, sizeof(*NativeContext));
    NativeContext->ContextFlags = CONTEXT_FULL;
    NativeContext->Rip = (ULONG_PTR)PspSystemDllExitThread;
    NativeContext->Rcx = (ULONG_PTR)STATUS_INVALID_IMAGE_FORMAT;
    /* The kernel takes the home space (5 slots) off it, which leaves it as after a call */
    NativeContext->Rsp = ALIGN_DOWN_BY(Area, 16);
    NativeContext->EFlags = 0x202;
    NativeContext->SegCs = KGDT64_R3_CODE | RPL_MASK;
    NativeContext->SegDs = KGDT64_R3_DATA | RPL_MASK;
    NativeContext->SegEs = KGDT64_R3_DATA | RPL_MASK;
    NativeContext->SegFs = KGDT64_R3_CMTEB | RPL_MASK;
    NativeContext->SegGs = KGDT64_R3_DATA | RPL_MASK;
    NativeContext->SegSs = KGDT64_R3_DATA | RPL_MASK;
    NativeContext->MxCsr = INITIAL_MXCSR;

    *IsWow64Thread = TRUE;
    return STATUS_SUCCESS;
}

/* Whether a routine of a WoW64 process is 32-bit code */
BOOLEAN
NTAPI
PspIsWow64StartRoutine(IN PEPROCESS Process,
                       IN PVOID StartRoutine)
{
    return (Process->Wow64Process != NULL) &&
           (StartRoutine != NULL) &&
           ((ULONG_PTR)StartRoutine <= MM_HIGHEST_USER_ADDRESS_WOW64);
}

/* The context of a 32-bit thread as 32-bit code would make it, with its stack already there */
VOID
NTAPI
PspInitializeWow64ThreadContext(IN PEPROCESS Process,
                                OUT PCONTEXT Context,
                                IN PVOID StartRoutine,
                                IN PVOID Argument,
                                IN PVOID StackBase)
{
    RtlZeroMemory(Context, sizeof(*Context));
    Context->ContextFlags = CONTEXT_FULL;
    Context->SegCs = PSP_WOW64_CODE_SELECTOR;
    /* RtlUserThreadStart(EAX = routine, EBX = parameter), with two free slots for its SEH record */
    Context->Rip = Process->Wow64Process->RtlUserThreadStart32;
    Context->Rax = PtrToUlong(StartRoutine);
    Context->Rbx = PtrToUlong(Argument);
    Context->Rsp = PtrToUlong(StackBase) - 3 * sizeof(ULONG);
}

/* Undoes PspSetupWow64Thread when the thread cannot be created after all */
VOID
NTAPI
PspCleanupWow64Thread(IN PEPROCESS Process,
                      IN PINITIAL_TEB NativeTeb,
                      IN PINITIAL_TEB Wow64Teb,
                      IN BOOLEAN NativeStackIsOurs)
{
    KAPC_STATE ApcState;

    KeStackAttachProcess(&Process->Pcb, &ApcState);
    if (NativeStackIsOurs) PspFreeUserStack(NativeTeb);
    else PspFreeUserStack(Wow64Teb);
    KeUnstackDetachProcess(&ApcState);
}

/* FX save format <-> i386 FNSAVE format, for the live 32-bit state */
static
USHORT
PspFullFpuTagWord(IN PXSAVE_FORMAT FxSave)
{
    USHORT Tag = 0;
    ULONG Top = (FxSave->StatusWord >> 11) & 7;
    ULONG i;

    for (i = 0; i < 8; i++)
    {
        ULONG Value;

        if (!(FxSave->TagWord & (1 << i)))
        {
            Value = 3; /* empty */
        }
        else
        {
            const M128A *Register = &FxSave->FloatRegisters[(i - Top) & 7];
            USHORT Exponent = (USHORT)(Register->High & 0x7FFF);

            if (Exponent == 0x7FFF) Value = 2;
            else if (Exponent == 0) Value = Register->Low ? 2 : 1;
            else Value = (Register->Low >> 63) ? 0 : 2;
        }
        Tag |= (USHORT)(Value << (2 * i));
    }
    return Tag;
}

static
VOID
PspFxSaveToFpuSave(IN PXSAVE_FORMAT FxSave,
                   OUT WOW64_I386_FLOATING_SAVE_AREA *FpuSave)
{
    ULONG i;

    FpuSave->ControlWord = FxSave->ControlWord;
    FpuSave->StatusWord = FxSave->StatusWord;
    FpuSave->TagWord = 0xFFFF0000 | PspFullFpuTagWord(FxSave);
    FpuSave->ErrorOffset = FxSave->ErrorOffset;
    FpuSave->ErrorSelector = FxSave->ErrorSelector | ((ULONG)(FxSave->ErrorOpcode & 0x7FF) << 16);
    FpuSave->DataOffset = FxSave->DataOffset;
    FpuSave->DataSelector = FxSave->DataSelector;
    FpuSave->Cr0NpxState = 0;
    for (i = 0; i < 8; i++)
        RtlCopyMemory(&FpuSave->RegisterArea[i * 10], &FxSave->FloatRegisters[i], 10);
}

static
VOID
PspFpuSaveToFxSave(IN WOW64_I386_FLOATING_SAVE_AREA *FpuSave,
                   IN OUT PXSAVE_FORMAT FxSave)
{
    ULONG i;

    FxSave->ControlWord = (USHORT)FpuSave->ControlWord;
    FxSave->StatusWord = (USHORT)FpuSave->StatusWord;
    FxSave->TagWord = 0;
    for (i = 0; i < 8; i++)
    {
        if (((FpuSave->TagWord >> (2 * i)) & 3) != 3)
            FxSave->TagWord |= (UCHAR)(1 << i);
    }
    FxSave->ErrorOpcode = (USHORT)((FpuSave->ErrorSelector >> 16) & 0x7FF);
    FxSave->ErrorOffset = FpuSave->ErrorOffset;
    FxSave->ErrorSelector = (USHORT)FpuSave->ErrorSelector;
    FxSave->DataOffset = FpuSave->DataOffset;
    FxSave->DataSelector = (USHORT)FpuSave->DataSelector;
    for (i = 0; i < 8; i++)
    {
        RtlZeroMemory(&FxSave->FloatRegisters[i], sizeof(M128A));
        RtlCopyMemory(&FxSave->FloatRegisters[i], &FpuSave->RegisterArea[i * 10], 10);
    }
}

/* Copies the parts ContextFlags names from Source to Target, but for the x87 and SSE registers */
static
VOID
PspMergeWow64Context(OUT PWOW64_I386_CONTEXT Target,
                     IN PWOW64_I386_CONTEXT Source)
{
    ULONG Flags = Source->ContextFlags;

    if ((Flags & WOW64_I386_CONTEXT_CONTROL) == WOW64_I386_CONTEXT_CONTROL)
    {
        Target->Ebp = Source->Ebp;
        Target->Eip = Source->Eip;
        Target->EFlags = (Source->EFlags & 0x003F0FD5) | 0x202;
        Target->Esp = Source->Esp;
        /* 32-bit code keeps its own selectors */
        Target->SegCs = PSP_WOW64_CODE_SELECTOR;
        Target->SegSs = PSP_WOW64_DATA_SELECTOR;
    }
    if ((Flags & WOW64_I386_CONTEXT_INTEGER) == WOW64_I386_CONTEXT_INTEGER)
    {
        Target->Edi = Source->Edi;
        Target->Esi = Source->Esi;
        Target->Ebx = Source->Ebx;
        Target->Edx = Source->Edx;
        Target->Ecx = Source->Ecx;
        Target->Eax = Source->Eax;
    }
    if ((Flags & WOW64_I386_CONTEXT_SEGMENTS) == WOW64_I386_CONTEXT_SEGMENTS)
    {
        Target->SegGs = PSP_WOW64_DATA_SELECTOR;
        Target->SegFs = PSP_WOW64_TEB_SELECTOR;
        Target->SegEs = PSP_WOW64_DATA_SELECTOR;
        Target->SegDs = PSP_WOW64_DATA_SELECTOR;
    }
    if ((Flags & WOW64_I386_CONTEXT_DEBUG_REGISTERS) == WOW64_I386_CONTEXT_DEBUG_REGISTERS)
    {
        Target->Dr0 = Source->Dr0;
        Target->Dr1 = Source->Dr1;
        Target->Dr2 = Source->Dr2;
        Target->Dr3 = Source->Dr3;
        Target->Dr6 = Source->Dr6;
        Target->Dr7 = Source->Dr7;
    }
}

/*
 * The same for the x87 and SSE registers. As on i386, FloatSave has the last
 * word on the x87 ones when both parts are there.
 */
static
VOID
PspMergeWow64Floating(IN OUT PXSAVE_FORMAT Target,
                      IN PWOW64_I386_CONTEXT Source)
{
    ULONG Flags = Source->ContextFlags;

    if ((Flags & WOW64_I386_CONTEXT_EXTENDED_REGISTERS) == WOW64_I386_CONTEXT_EXTENDED_REGISTERS)
        RtlCopyMemory(Target, Source->ExtendedRegisters, sizeof(Source->ExtendedRegisters));
    if ((Flags & WOW64_I386_CONTEXT_FLOATING_POINT) == WOW64_I386_CONTEXT_FLOATING_POINT)
        PspFpuSaveToFxSave(&Source->FloatSave, Target);

    /* A reserved bit makes FXRSTOR fault */
    Target->MxCsr &= KiMxCsrMask;
}

/*
 * The 32-bit state of a thread stopped in 32-bit code is in its trap frame;
 * stopped anywhere else, it is the one the 32-bit code left in the CPU area.
 * STATUS_NOT_FOUND tells the caller to use the CPU area.
 */
static
NTSTATUS
PspCopyLiveWow64Context(IN PETHREAD Thread,
                        IN OUT PWOW64_I386_CONTEXT Context,
                        IN BOOLEAN Set)
{
    ULONG Flags = Context->ContextFlags;
    CONTEXT Native;
    NTSTATUS Status;

    /* A thread asking about itself is in a system call, so in 64-bit code */
    if (Thread == PsGetCurrentThread()) return STATUS_NOT_FOUND;

    RtlZeroMemory(&Native, sizeof(Native));
    Native.ContextFlags = CONTEXT_ALL;
    Status = PspGetOrSetUserContextThread(Thread, &Native, NULL, FALSE);
    if (!NT_SUCCESS(Status)) return Status;
    if (Native.SegCs != PSP_WOW64_CODE_SELECTOR) return STATUS_NOT_FOUND;

    if (!Set)
    {
        if ((Flags & WOW64_I386_CONTEXT_CONTROL) == WOW64_I386_CONTEXT_CONTROL)
        {
            Context->Ebp = (ULONG)Native.Rbp;
            Context->Eip = (ULONG)Native.Rip;
            Context->SegCs = Native.SegCs;
            Context->EFlags = Native.EFlags;
            Context->Esp = (ULONG)Native.Rsp;
            Context->SegSs = Native.SegSs;
        }
        if ((Flags & WOW64_I386_CONTEXT_INTEGER) == WOW64_I386_CONTEXT_INTEGER)
        {
            Context->Edi = (ULONG)Native.Rdi;
            Context->Esi = (ULONG)Native.Rsi;
            Context->Ebx = (ULONG)Native.Rbx;
            Context->Edx = (ULONG)Native.Rdx;
            Context->Ecx = (ULONG)Native.Rcx;
            Context->Eax = (ULONG)Native.Rax;
        }
        if ((Flags & WOW64_I386_CONTEXT_SEGMENTS) == WOW64_I386_CONTEXT_SEGMENTS)
        {
            Context->SegGs = Native.SegGs;
            Context->SegFs = Native.SegFs;
            Context->SegEs = Native.SegEs;
            Context->SegDs = Native.SegDs;
        }
        if ((Flags & WOW64_I386_CONTEXT_FLOATING_POINT) == WOW64_I386_CONTEXT_FLOATING_POINT)
            PspFxSaveToFpuSave(&Native.FltSave, &Context->FloatSave);
        if ((Flags & WOW64_I386_CONTEXT_DEBUG_REGISTERS) == WOW64_I386_CONTEXT_DEBUG_REGISTERS)
        {
            Context->Dr0 = (ULONG)Native.Dr0;
            Context->Dr1 = (ULONG)Native.Dr1;
            Context->Dr2 = (ULONG)Native.Dr2;
            Context->Dr3 = (ULONG)Native.Dr3;
            Context->Dr6 = (ULONG)Native.Dr6;
            Context->Dr7 = (ULONG)Native.Dr7;
        }
        if ((Flags & WOW64_I386_CONTEXT_EXTENDED_REGISTERS) == WOW64_I386_CONTEXT_EXTENDED_REGISTERS)
            RtlCopyMemory(Context->ExtendedRegisters, &Native.FltSave, sizeof(Context->ExtendedRegisters));
        return STATUS_SUCCESS;
    }

    if ((Flags & WOW64_I386_CONTEXT_CONTROL) == WOW64_I386_CONTEXT_CONTROL)
    {
        Native.Rbp = Context->Ebp;
        Native.Rip = Context->Eip;
        Native.EFlags = Context->EFlags;
        Native.Rsp = Context->Esp;
    }
    if ((Flags & WOW64_I386_CONTEXT_INTEGER) == WOW64_I386_CONTEXT_INTEGER)
    {
        Native.Rdi = Context->Edi;
        Native.Rsi = Context->Esi;
        Native.Rbx = Context->Ebx;
        Native.Rdx = Context->Edx;
        Native.Rcx = Context->Ecx;
        Native.Rax = Context->Eax;
    }
    if ((Flags & WOW64_I386_CONTEXT_DEBUG_REGISTERS) == WOW64_I386_CONTEXT_DEBUG_REGISTERS)
    {
        Native.Dr0 = Context->Dr0;
        Native.Dr1 = Context->Dr1;
        Native.Dr2 = Context->Dr2;
        Native.Dr3 = Context->Dr3;
        Native.Dr6 = Context->Dr6;
        Native.Dr7 = Context->Dr7;
    }
    PspMergeWow64Floating(&Native.FltSave, Context);
    Native.MxCsr = Native.FltSave.MxCsr;

    /* It stays in 32-bit code */
    Native.SegCs = PSP_WOW64_CODE_SELECTOR;
    Native.SegSs = PSP_WOW64_DATA_SELECTOR;
    Native.ContextFlags = CONTEXT_ALL;
    return PspGetOrSetUserContextThread(Thread, &Native, NULL, TRUE);
}

/*
 * ThreadWow64Context: the 32-bit context of a thread of a WoW64 process.
 *
 * The 64-bit code a system call runs in does not use the x87 registers, nor
 * the upper halves of the YMM ones, and the SSE ones it does use are those a
 * 32-bit function does not keep either. So what the 32-bit code left in them
 * is still in the processor, and the CPU area only has the ones to go back
 * with, when RESET_FLOATING says so (see wow64cpu).
 */
NTSTATUS
NTAPI
PspGetSetWow64Context(IN PETHREAD Thread,
                      IN OUT PWOW64_I386_CONTEXT Context,
                      IN PVOID XState OPTIONAL,
                      IN BOOLEAN Set)
{
    PEPROCESS Process = THREAD_TO_PROCESS(Thread);
    PTEB Teb = (PTEB)Thread->Tcb.Teb;
    PWOW64_CPU_INIT CpuArea;
    KAPC_STATE ApcState;
    ULONG Flags = Context->ContextFlags;
    BOOLEAN Floating;
    CONTEXT Native;
    NTSTATUS Status;

    PAGED_CODE();

    if ((Process->Wow64Process == NULL) || (Teb == NULL)) return STATUS_INVALID_PARAMETER;

    if (XState != NULL)
    {
        /* Only the extended state */
        RtlZeroMemory(&Native, sizeof(Native));
        Native.ContextFlags = CONTEXT_AMD64;
        Status = PspGetOrSetUserContextThread(Thread, &Native, XState, Set);
        if (!NT_SUCCESS(Status)) return Status;
    }

    Status = PspCopyLiveWow64Context(Thread, Context, Set);
    if (Status != STATUS_NOT_FOUND) return Status;
    Status = STATUS_SUCCESS;

    Floating = (((Flags & WOW64_I386_CONTEXT_FLOATING_POINT) == WOW64_I386_CONTEXT_FLOATING_POINT) ||
                ((Flags & WOW64_I386_CONTEXT_EXTENDED_REGISTERS) == WOW64_I386_CONTEXT_EXTENDED_REGISTERS));
    if (Floating)
    {
        RtlZeroMemory(&Native, sizeof(Native));
        Native.ContextFlags = CONTEXT_FLOATING_POINT;
        Status = PspGetOrSetUserContextThread(Thread, &Native, NULL, FALSE);
        if (!NT_SUCCESS(Status)) return Status;
    }

    KeStackAttachProcess(&Process->Pcb, &ApcState);
    _SEH2_TRY
    {
        CpuArea = (PWOW64_CPU_INIT)Teb->TlsSlots[WOW64_TLS_CPURESERVED];
        ProbeForRead(CpuArea, FIELD_OFFSET(WOW64_CPU_INIT, ContextEx), sizeof(USHORT));

        if (CpuArea->Cpu.Machine != IMAGE_FILE_MACHINE_I386)
        {
            Status = STATUS_INVALID_PARAMETER;
        }
        else if (Set)
        {
            ProbeForWrite(CpuArea, FIELD_OFFSET(WOW64_CPU_INIT, ContextEx), sizeof(USHORT));
            if (Floating)
            {
                if (CpuArea->Cpu.Flags & WOW64_CPURESERVED_FLAG_RESET_FLOATING)
                    RtlCopyMemory(&Native.FltSave, CpuArea->Context.ExtendedRegisters, sizeof(Native.FltSave));
                PspMergeWow64Floating(&Native.FltSave, Context);
                RtlCopyMemory(CpuArea->Context.ExtendedRegisters, &Native.FltSave, sizeof(Native.FltSave));
                CpuArea->Cpu.Flags |= WOW64_CPURESERVED_FLAG_RESET_FLOATING;
            }
            PspMergeWow64Context(&CpuArea->Context, Context);
            /* Return to 32-bit code with every register of the new context */
            CpuArea->Cpu.Flags |= WOW64_CPURESERVED_FLAG_RESET_STATE;
        }
        else
        {
            *Context = CpuArea->Context;
            Context->ContextFlags = Flags;
            if (Floating)
            {
                if (CpuArea->Cpu.Flags & WOW64_CPURESERVED_FLAG_RESET_FLOATING)
                    RtlCopyMemory(&Native.FltSave, CpuArea->Context.ExtendedRegisters, sizeof(Native.FltSave));
                else
                    RtlCopyMemory(Context->ExtendedRegisters, &Native.FltSave, sizeof(Native.FltSave));
                PspFxSaveToFpuSave(&Native.FltSave, &Context->FloatSave);
            }
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    KeUnstackDetachProcess(&ApcState);

    return Status;
}

#endif /* BUILD_WOW64_ENABLED */
