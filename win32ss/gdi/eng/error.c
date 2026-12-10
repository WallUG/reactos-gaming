#include <win32k.h>
#ifdef _WIN64
#include <reactos/wow64shared.h> /* WOW64_TEB_WOWTEBOFFSET */
#endif

/*
 * @implemented
 * https://learn.microsoft.com/en-us/windows/win32/api/winddi/nf-winddi-enggetlasterror
 */
ULONG
APIENTRY
EngGetLastError(VOID)
{
    PTEB pTeb = NtCurrentTeb();
    return (pTeb ? pTeb->LastErrorValue : ERROR_SUCCESS);
}

/*
 * @implemented
 * https://learn.microsoft.com/en-us/windows/win32/api/winddi/nf-winddi-engsetlasterror
 */
VOID
APIENTRY
EngSetLastError(_In_ ULONG iError)
{
    PTEB pTeb = NtCurrentTeb();
    if (pTeb)
    {
        pTeb->LastErrorValue = iError;
#ifdef _WIN64
        /*
         * The 32-bit code of a WoW64 thread reads its error from the TEB32
         * (GetLastError of the 32-bit kernel32). As LiberNT (8b16d041f6c),
         * with the TEB32 where WowTebOffset says.
         */
        if (PsGetCurrentProcessWow64Process())
        {
            _SEH2_TRY
            {
                LONG WowTebOffset = WOW64_TEB_WOWTEBOFFSET(pTeb);

                if (WowTebOffset > 0)
                    ((PTEB32)((PUCHAR)pTeb + WowTebOffset))->LastErrorValue = iError;
            }
            _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
            {
            }
            _SEH2_END;
        }
#endif
    }
}

VOID
FASTCALL
SetLastNtError(_In_ NTSTATUS Status)
{
    EngSetLastError(RtlNtStatusToDosError(Status));
}
