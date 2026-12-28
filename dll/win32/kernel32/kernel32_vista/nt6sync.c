/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT 6.0 error modes, thread pool callbacks, cancellation of
 *              synchronous I/O and barrier between processors
 */

#include "k32_vista.h"
#include <ndk/nt6funcs.h>

NTSTATUS NTAPI TpCallbackMayRunLong(PTP_CALLBACK_INSTANCE Instance);

/* ntdll keeps the mode of a thread in the RTL_SEM_* bits */
#define BASEP_ERROR_MODES (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX)

static
DWORD
BasepErrorModeFromRtl(
    _In_ ULONG Mode)
{
    DWORD Result = 0;

    if (Mode & RTL_SEM_FAILCRITICALERRORS) Result |= SEM_FAILCRITICALERRORS;
    if (Mode & RTL_SEM_NOGPFAULTERRORBOX) Result |= SEM_NOGPFAULTERRORBOX;
    if (Mode & RTL_SEM_NOALIGNMENTFAULTEXCEPT) Result |= SEM_NOOPENFILEERRORBOX;
    return Result;
}

DWORD
WINAPI
GetThreadErrorMode(VOID)
{
    return BasepErrorModeFromRtl(RtlGetThreadErrorMode());
}

BOOL
WINAPI
SetThreadErrorMode(
    _In_ DWORD dwNewMode,
    _Out_opt_ LPDWORD lpOldMode)
{
    ULONG Mode = 0, OldMode;
    NTSTATUS Status;

    if (dwNewMode & ~BASEP_ERROR_MODES)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (dwNewMode & SEM_FAILCRITICALERRORS) Mode |= RTL_SEM_FAILCRITICALERRORS;
    if (dwNewMode & SEM_NOGPFAULTERRORBOX) Mode |= RTL_SEM_NOGPFAULTERRORBOX;
    if (dwNewMode & SEM_NOOPENFILEERRORBOX) Mode |= RTL_SEM_NOALIGNMENTFAULTEXCEPT;

    Status = RtlSetThreadErrorMode(Mode, &OldMode);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }

    if (lpOldMode)
        *lpOldMode = BasepErrorModeFromRtl(OldMode);
    return TRUE;
}

BOOL
WINAPI
CallbackMayRunLong(
    _Inout_ PTP_CALLBACK_INSTANCE pci)
{
    NTSTATUS Status = TpCallbackMayRunLong(pci);

    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }
    return TRUE;
}

BOOL
WINAPI
CancelSynchronousIo(
    _In_ HANDLE hThread)
{
    IO_STATUS_BLOCK IoStatusBlock;
    NTSTATUS Status;

    Status = NtCancelSynchronousIoFile(hThread, NULL, &IoStatusBlock);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }
    return TRUE;
}

VOID
WINAPI
FlushProcessWriteBuffers(VOID)
{
    NtFlushProcessWriteBuffers();
}
