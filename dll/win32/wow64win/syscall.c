/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     WoW64 layer of win32k: the table of the system calls
 *
 * wow64.dll sends the 32-bit system calls of table 1 (win32k) here. The
 * table follows w32ksvc32.h, the order in which the i386 user32, gdi32 and
 * win32u of this tree number them; CMake makes it (w32ksyscalls.h) with the
 * thunk of each service that has one (user.c, gdi.c), as LiberNT does. A
 * service without one says so and raises the stub exception; it never
 * pretends to succeed.
 */

#include "wow64win.h"

/* The table as wow64.dll reads it (SYSTEM_SERVICE_TABLE of Wine's winternl.h) */
typedef struct _WOW64WIN_SERVICE_TABLE
{
    ULONG_PTR *ServiceTable;
    ULONG_PTR *CounterTable;
    ULONG_PTR ServiceLimit;
    BYTE *ArgumentTable;
} WOW64WIN_SERVICE_TABLE;

#define EXCEPTION_WINE_STUB 0x80000100

/*
 * A service without its thunk cannot be called from 32-bit code: whatever it
 * returned would be taken for its result. As LiberNT (stub_syscall), it
 * raises the stub exception, which reaches the 32-bit caller.
 */
static DECLSPEC_NORETURN void wow64win_unthunked(const char *name)
{
    EXCEPTION_RECORD record;

    DbgPrint("wow64win: no 32-bit thunk for %s\n", name);
    record.ExceptionCode = EXCEPTION_WINE_STUB;
    record.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
    record.ExceptionRecord = NULL;
    record.ExceptionAddress = (PVOID)wow64win_unthunked;
    record.NumberParameters = 2;
    record.ExceptionInformation[0] = (ULONG_PTR)"win32u";
    record.ExceptionInformation[1] = (ULONG_PTR)name;
    for (;;) RtlRaiseException(&record);
}

#define WOW64WIN_THUNK(name, count) NTSTATUS WINAPI wow64_##name(UINT *args);
#define WOW64WIN_UNTHUNKED(name, count) \
    static NTSTATUS WINAPI wow64_unthunked_##name(UINT *args) { (void)args; wow64win_unthunked(#name); }
#include "w32ksyscalls.h"
#undef WOW64WIN_THUNK
#undef WOW64WIN_UNTHUNKED

static void * const win32_syscalls[] =
{
#define WOW64WIN_THUNK(name, count) wow64_##name,
#define WOW64WIN_UNTHUNKED(name, count) wow64_unthunked_##name,
#include "w32ksyscalls.h"
#undef WOW64WIN_THUNK
#undef WOW64WIN_UNTHUNKED
};

static BYTE arguments[] =
{
#define WOW64WIN_THUNK(name, count) (count) * sizeof(ULONG),
#define WOW64WIN_UNTHUNKED(name, count) (count) * sizeof(ULONG),
#include "w32ksyscalls.h"
#undef WOW64WIN_THUNK
#undef WOW64WIN_UNTHUNKED
};

#define WOW64WIN_SERVICE_COUNT (sizeof(win32_syscalls) / sizeof(win32_syscalls[0]))
C_ASSERT(sizeof(arguments) == WOW64WIN_SERVICE_COUNT);

const WOW64WIN_SERVICE_TABLE sdwhwin32 =
{
    (ULONG_PTR *)win32_syscalls,
    NULL,
    WOW64WIN_SERVICE_COUNT,
    arguments
};

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        LdrDisableThreadCalloutsForDll(inst);

        /*
         * win32k calls back into user mode through the native PEB: here,
         * on to the 32-bit user32 (callback.c). As LiberNT.
         */
        NtCurrentPeb()->KernelCallbackTable = Wow64UserCallbacks;
    }
    return TRUE;
}
