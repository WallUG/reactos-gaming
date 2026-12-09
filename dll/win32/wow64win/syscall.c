/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     WoW64 table of the win32k system calls
 *
 * wow64.dll sends the 32-bit system calls of table 1 (win32k) here. The
 * table follows w32ksvc32.h, the order in which the i386 user32, gdi32 and
 * win32u of this tree number them; the amd64 kernel numbers them after
 * w32ksvc64.h, so every entry has to call the native service by its name.
 *
 * The thunks themselves (arguments and structures converted between the two
 * layouts, and the win32k callbacks into 32-bit code) are not written yet. A
 * service without one reports its name and fails with STATUS_NOT_IMPLEMENTED;
 * it never pretends to succeed. LiberNT's wow64win targets Wine's win32u
 * interface, which is not the one of this win32k, so it is not reused here.
 */

#include <stdarg.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winnt.h"
#include "winternl.h"

static NTSTATUS wow64win_unthunked(const char *name)
{
    DbgPrint("wow64win: no 32-bit thunk for Nt%s yet\n", name);
    return STATUS_NOT_IMPLEMENTED;
}

/* w32ksvc32.h as the i386 build reads it: without its _WIN64 entries */
#pragma push_macro("_WIN64")
#undef _WIN64

#define SVC_(name, argcount) \
    static NTSTATUS WINAPI wow64win_##name(UINT *args) { (void)args; return wow64win_unthunked(#name); }
#include <w32ksvc32.h>
#undef SVC_

static void * const win32_syscalls[] =
{
#define SVC_(name, argcount) wow64win_##name,
#include <w32ksvc32.h>
#undef SVC_
};

static BYTE arguments[] =
{
#define SVC_(name, argcount) (argcount) * sizeof(ULONG),
#include <w32ksvc32.h>
#undef SVC_
};

#pragma pop_macro("_WIN64")

#define WOW64WIN_SERVICE_COUNT (sizeof(win32_syscalls) / sizeof(win32_syscalls[0]))
C_ASSERT(sizeof(arguments) == WOW64WIN_SERVICE_COUNT);

const SYSTEM_SERVICE_TABLE sdwhwin32 =
{
    (ULONG_PTR *)win32_syscalls,
    NULL,
    WOW64WIN_SERVICE_COUNT,
    arguments
};

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH) LdrDisableThreadCalloutsForDll(inst);
    return TRUE;
}
