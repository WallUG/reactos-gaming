/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6.2+ process and thread information APIs
 */

#include "k32_win8.h"

#define PROTECTION_LEVEL_NONE 0xFFFFFFFE

typedef struct _PROCESS_PROTECTION_LEVEL_INFORMATION
{
    DWORD ProtectionLevel;
} PROCESS_PROTECTION_LEVEL_INFORMATION;

#define PROCESS_MACHINE_ATTRIBUTE_USER_ENABLED    0x00000001
#define PROCESS_MACHINE_ATTRIBUTE_KERNEL_ENABLED  0x00000002
#define PROCESS_MACHINE_ATTRIBUTE_WOW64_CONTAINER 0x00000004

VOID
WINAPI
GetCurrentThreadStackLimits(
    _Out_ PULONG_PTR LowLimit,
    _Out_ PULONG_PTR HighLimit)
{
    PTEB Teb = NtCurrentTeb();

    *LowLimit = (ULONG_PTR)Teb->DeallocationStack;
    *HighLimit = (ULONG_PTR)Teb->NtTib.StackBase;
}

static
BOOL
BasepCheckProcessHandle(
    _In_ HANDLE hProcess)
{
    PROCESS_BASIC_INFORMATION BasicInfo;
    NTSTATUS Status;

    Status = NtQueryInformationProcess(hProcess,
                                       ProcessBasicInformation,
                                       &BasicInfo,
                                       sizeof(BasicInfo),
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }
    return TRUE;
}

/* The address of the 32-bit PEB of a WoW64 process, 0 for the native ones */
static
NTSTATUS
BasepQueryWow64Process(
    _In_ HANDLE hProcess,
    _Out_ PULONG_PTR Wow64)
{
    *Wow64 = 0;
    return NtQueryInformationProcess(hProcess,
                                     ProcessWow64Information,
                                     Wow64,
                                     sizeof(*Wow64),
                                     NULL);
}

BOOL
WINAPI
GetProcessInformation(
    _In_ HANDLE hProcess,
    _In_ PROCESS_INFORMATION_CLASS ProcessInformationClass,
    _Out_writes_bytes_(ProcessInformationSize) LPVOID ProcessInformation,
    _In_ DWORD ProcessInformationSize)
{
    NTSTATUS Status;

    switch (ProcessInformationClass)
    {
        case ProcessMemoryPriority:
        {
            PMEMORY_PRIORITY_INFORMATION Info = ProcessInformation;
            ULONG PagePriority;

            if (ProcessInformationSize != sizeof(*Info))
                break;

            Status = NtQueryInformationProcess(hProcess,
                                               ProcessPagePriority,
                                               &PagePriority,
                                               sizeof(PagePriority),
                                               NULL);
            if (!NT_SUCCESS(Status))
            {
                BaseSetLastNTError(Status);
                return FALSE;
            }
            Info->MemoryPriority = PagePriority;
            return TRUE;
        }

        case ProcessProtectionLevelInfo:
        {
            PROCESS_PROTECTION_LEVEL_INFORMATION *Info = ProcessInformation;

            if (ProcessInformationSize != sizeof(*Info))
                break;
            if (!BasepCheckProcessHandle(hProcess))
                return FALSE;

            Info->ProtectionLevel = PROTECTION_LEVEL_NONE;
            return TRUE;
        }

        case ProcessMachineTypeInfo:
        {
            PPROCESS_MACHINE_INFORMATION Info = ProcessInformation;
            ULONG_PTR Wow64;
            BOOLEAN Is64BitSystem = TRUE;

            if (ProcessInformationSize != sizeof(*Info))
                break;

#ifndef _WIN64
            /* The system is a 64-bit one if this process runs in WoW64 */
            Is64BitSystem = NT_SUCCESS(BasepQueryWow64Process(NtCurrentProcess(), &Wow64)) && Wow64;
#endif
            Status = BasepQueryWow64Process(hProcess, &Wow64);
            if (!NT_SUCCESS(Status))
            {
                BaseSetLastNTError(Status);
                return FALSE;
            }

            Info->Res0 = 0;
            Info->MachineAttributes = PROCESS_MACHINE_ATTRIBUTE_USER_ENABLED;
            if (Wow64)
            {
                Info->ProcessMachine = IMAGE_FILE_MACHINE_I386;
                Info->MachineAttributes |= PROCESS_MACHINE_ATTRIBUTE_WOW64_CONTAINER;
            }
            else
            {
                Info->ProcessMachine = Is64BitSystem ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386;
                Info->MachineAttributes |= PROCESS_MACHINE_ATTRIBUTE_KERNEL_ENABLED;
            }
            return TRUE;
        }

        default:
            break;
    }

    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

BOOL
WINAPI
SetProcessInformation(
    _In_ HANDLE hProcess,
    _In_ PROCESS_INFORMATION_CLASS ProcessInformationClass,
    _In_reads_bytes_(ProcessInformationSize) LPVOID ProcessInformation,
    _In_ DWORD ProcessInformationSize)
{
    NTSTATUS Status;

    if (ProcessInformationClass == ProcessMemoryPriority &&
        ProcessInformationSize == sizeof(MEMORY_PRIORITY_INFORMATION))
    {
        PMEMORY_PRIORITY_INFORMATION Info = ProcessInformation;
        ULONG PagePriority = Info->MemoryPriority;

        Status = NtSetInformationProcess(hProcess,
                                         ProcessPagePriority,
                                         &PagePriority,
                                         sizeof(PagePriority));
        if (!NT_SUCCESS(Status))
        {
            BaseSetLastNTError(Status);
            return FALSE;
        }
        return TRUE;
    }

    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

BOOL
WINAPI
SetThreadInformation(
    _In_ HANDLE hThread,
    _In_ THREAD_INFORMATION_CLASS ThreadInformationClass,
    _In_reads_bytes_(ThreadInformationSize) LPVOID ThreadInformation,
    _In_ DWORD ThreadInformationSize)
{
    NTSTATUS Status;

    if (ThreadInformationClass == ThreadMemoryPriority &&
        ThreadInformationSize == sizeof(MEMORY_PRIORITY_INFORMATION))
    {
        PMEMORY_PRIORITY_INFORMATION Info = ThreadInformation;
        ULONG PagePriority = Info->MemoryPriority;

        Status = NtSetInformationThread(hThread,
                                        ThreadPagePriority,
                                        &PagePriority,
                                        sizeof(PagePriority));
        if (!NT_SUCCESS(Status))
        {
            BaseSetLastNTError(Status);
            return FALSE;
        }
        return TRUE;
    }

    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

static volatile LONG BasepMitigationFlags[64];

static
SIZE_T
BasepMitigationPolicySize(
    _In_ PROCESS_MITIGATION_POLICY MitigationPolicy,
    _In_ SIZE_T Requested)
{
    switch (MitigationPolicy)
    {
        case ProcessDEPPolicy:
            return sizeof(PROCESS_MITIGATION_DEP_POLICY);

        case ProcessMitigationOptionsMask:
            if (Requested == sizeof(ULONG64) || Requested == 2 * sizeof(ULONG64))
                return Requested;
            return 0;

        case ProcessASLRPolicy:
        case ProcessDynamicCodePolicy:
        case ProcessStrictHandleCheckPolicy:
        case ProcessSystemCallDisablePolicy:
        case ProcessExtensionPointDisablePolicy:
        case ProcessControlFlowGuardPolicy:
        case ProcessSignaturePolicy:
        case ProcessFontDisablePolicy:
        case ProcessImageLoadPolicy:
        case ProcessSystemCallFilterPolicy:
        case ProcessPayloadRestrictionPolicy:
        case ProcessChildProcessPolicy:
        case ProcessSideChannelIsolationPolicy:
        case ProcessUserShadowStackPolicy:
        case ProcessRedirectionTrustPolicy:
        case ProcessUserPointerAuthPolicy:
        case ProcessSEHOPPolicy:
            return sizeof(DWORD);

        default:
            return 0;
    }
}

BOOL
WINAPI
GetProcessMitigationPolicy(
    _In_ HANDLE hProcess,
    _In_ PROCESS_MITIGATION_POLICY MitigationPolicy,
    _Out_writes_bytes_(dwLength) PVOID lpBuffer,
    _In_ SIZE_T dwLength)
{
    SIZE_T Size;
    NTSTATUS Status;

    Size = BasepMitigationPolicySize(MitigationPolicy, dwLength);
    if (Size == 0 || Size != dwLength || !lpBuffer)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (MitigationPolicy == ProcessDEPPolicy)
    {
        PPROCESS_MITIGATION_DEP_POLICY Dep = lpBuffer;
        ULONG ExecuteFlags;

        Status = NtQueryInformationProcess(hProcess,
                                           ProcessExecuteFlags,
                                           &ExecuteFlags,
                                           sizeof(ExecuteFlags),
                                           NULL);
        if (!NT_SUCCESS(Status))
        {
            BaseSetLastNTError(Status);
            return FALSE;
        }

        RtlZeroMemory(Dep, sizeof(*Dep));
        Dep->Enable = !!(ExecuteFlags & MEM_EXECUTE_OPTION_DISABLE);
        Dep->DisableAtlThunkEmulation = !!(ExecuteFlags & MEM_EXECUTE_OPTION_DISABLE_THUNK_EMULATION);
        Dep->Permanent = !!(ExecuteFlags & MEM_EXECUTE_OPTION_PERMANENT);
        return TRUE;
    }

    if (!BasepCheckProcessHandle(hProcess))
        return FALSE;

    RtlZeroMemory(lpBuffer, dwLength);
    if (MitigationPolicy != ProcessMitigationOptionsMask &&
        (ULONG)MitigationPolicy < ARRAYSIZE(BasepMitigationFlags) &&
        (hProcess == NtCurrentProcess() || GetProcessId(hProcess) == GetCurrentProcessId()))
    {
        *(PDWORD)lpBuffer = (DWORD)BasepMitigationFlags[MitigationPolicy];
    }
    return TRUE;
}

BOOL
WINAPI
SetProcessMitigationPolicy(
    _In_ PROCESS_MITIGATION_POLICY MitigationPolicy,
    _In_reads_bytes_(dwLength) PVOID lpBuffer,
    _In_ SIZE_T dwLength)
{
    SIZE_T Size;
    NTSTATUS Status;

    Size = BasepMitigationPolicySize(MitigationPolicy, dwLength);
    if (Size == 0 || Size != dwLength || !lpBuffer ||
        MitigationPolicy == ProcessMitigationOptionsMask)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (MitigationPolicy == ProcessDEPPolicy)
    {
        PPROCESS_MITIGATION_DEP_POLICY Dep = lpBuffer;
        ULONG ExecuteFlags;

        if (Dep->ReservedFlags)
        {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }

        if (Dep->Enable)
        {
            ExecuteFlags = MEM_EXECUTE_OPTION_DISABLE;
            if (Dep->DisableAtlThunkEmulation)
                ExecuteFlags |= MEM_EXECUTE_OPTION_DISABLE_THUNK_EMULATION;
            if (Dep->Permanent)
                ExecuteFlags |= MEM_EXECUTE_OPTION_PERMANENT;
        }
        else
        {
            ExecuteFlags = MEM_EXECUTE_OPTION_ENABLE;
        }

        Status = NtSetInformationProcess(NtCurrentProcess(),
                                         ProcessExecuteFlags,
                                         &ExecuteFlags,
                                         sizeof(ExecuteFlags));
        if (!NT_SUCCESS(Status))
        {
            BaseSetLastNTError(Status);
            return FALSE;
        }
        return TRUE;
    }

    if ((ULONG)MitigationPolicy >= ARRAYSIZE(BasepMitigationFlags))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    InterlockedOr(&BasepMitigationFlags[MitigationPolicy], (LONG)*(PDWORD)lpBuffer);
    return TRUE;
}

BOOL
WINAPI
SetProcessDEPPolicy(
    _In_ DWORD dwFlags)
{
    ULONG ExecuteFlags;
    NTSTATUS Status;

    if (dwFlags & ~(PROCESS_DEP_ENABLE | PROCESS_DEP_DISABLE_ATL_THUNK_EMULATION))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (dwFlags & PROCESS_DEP_ENABLE)
        ExecuteFlags = MEM_EXECUTE_OPTION_DISABLE | MEM_EXECUTE_OPTION_PERMANENT;
    else
        ExecuteFlags = MEM_EXECUTE_OPTION_ENABLE;

    if (dwFlags & PROCESS_DEP_DISABLE_ATL_THUNK_EMULATION)
        ExecuteFlags |= MEM_EXECUTE_OPTION_DISABLE_THUNK_EMULATION;

    Status = NtSetInformationProcess(NtCurrentProcess(),
                                     ProcessExecuteFlags,
                                     &ExecuteFlags,
                                     sizeof(ExecuteFlags));
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }
    return TRUE;
}
