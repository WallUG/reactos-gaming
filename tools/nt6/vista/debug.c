/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     CloseHandle of a handle that is not one, with and without a debugger
 *
 * Under a debugger NtClose raises STATUS_INVALID_HANDLE in the caller. The copy
 * protection of many games looks at that.
 */
#include <windows.h>
#include <stdio.h>

static int tests, failures;
#define ok(cond, ...) do { ++tests; if (!(cond)) { ++failures; printf("FALLO linea %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

int main(int argc, char **argv)
{
    char path[MAX_PATH], command[MAX_PATH + 8];
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    DEBUG_EVENT event;
    DWORD code = 0, status;
    int raised = 0, done = 0;
    void *address = NULL;

    SetLastError(0);
    if (argc > 1)
    {
        /* The debugger handles the first exception, and CloseHandle returns */
        BOOL result = CloseHandle((HANDLE)(ULONG_PTR)0x12344);
        return !result && GetLastError() == ERROR_INVALID_HANDLE ? 42 : 7;
    }

    ok(!CloseHandle((HANDLE)(ULONG_PTR)0x12344) && GetLastError() == ERROR_INVALID_HANDLE, "sin depurador: %lu", GetLastError());

    GetModuleFileNameA(NULL, path, MAX_PATH);
    sprintf(command, "\"%s\" x", path);
    if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, DEBUG_ONLY_THIS_PROCESS, NULL, NULL, &si, &pi))
        return printf("FALLO: CreateProcess %lu\n", GetLastError()), 1;
    while (!done && WaitForDebugEvent(&event, 10000))
    {
        status = DBG_CONTINUE;
        if (event.dwDebugEventCode == EXCEPTION_DEBUG_EVENT)
        {
            code = event.u.Exception.ExceptionRecord.ExceptionCode;
            if (code == EXCEPTION_INVALID_HANDLE)
            {
                ++raised;
                address = event.u.Exception.ExceptionRecord.ExceptionAddress;
            }
            else if (code != EXCEPTION_BREAKPOINT && code != 0x4000001F)
            {
                printf("  excepcion %08lx en %p\n", code, event.u.Exception.ExceptionRecord.ExceptionAddress);
                status = DBG_EXCEPTION_NOT_HANDLED;
            }
        }
        if (event.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT) CloseHandle(event.u.CreateProcessInfo.hFile);
        if (event.dwDebugEventCode == LOAD_DLL_DEBUG_EVENT) CloseHandle(event.u.LoadDll.hFile);
        if (event.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT) { code = event.u.ExitProcess.dwExitCode; done = 1; }
        ContinueDebugEvent(event.dwProcessId, event.dwThreadId, status);
    }
    ok(done, "el depurador no ve el final: %lu", GetLastError());
    ok(raised == 1, "STATUS_INVALID_HANDLE %d veces", raised);
    ok(address != NULL, "sin direccion");
    ok(code == 42, "el hijo sale con %lu", code);
    printf("%d pruebas, %d fallos\n", tests, failures);
    if (!done) TerminateProcess(pi.hProcess, 1);
    return failures;
}
