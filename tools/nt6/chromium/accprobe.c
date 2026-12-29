#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

static void probe(const char *label, DWORD access, DWORD pid)
{
    HANDLE h;
    FILETIME c, e, k, u;
    DWORD code, len = MAX_PATH;
    WCHAR path[MAX_PATH];

    SetLastError(0);
    h = OpenProcess(access, FALSE, pid);
    printf("ACCPROBE %-28s OpenProcess(0x%04lx)=%p err=%lu\n", label, access, h, h ? 0UL : GetLastError());
    if (!h)
        return;
    SetLastError(0);
    printf("ACCPROBE %-28s GetProcessTimes=%d err=%lu\n", label, GetProcessTimes(h, &c, &e, &k, &u), GetLastError());
    SetLastError(0);
    printf("ACCPROBE %-28s GetExitCodeProcess=%d err=%lu\n", label, GetExitCodeProcess(h, &code), GetLastError());
    SetLastError(0);
    printf("ACCPROBE %-28s QueryFullProcessImageNameW=%d err=%lu\n", label, QueryFullProcessImageNameW(h, 0, path, &len), GetLastError());
    SetLastError(0);
    printf("ACCPROBE %-28s GetProcessId=%lu err=%lu\n", label, GetProcessId(h), GetLastError());
    SetLastError(0);
    printf("ACCPROBE %-28s GetPriorityClass=0x%lx err=%lu\n", label, GetPriorityClass(h), GetLastError());
    CloseHandle(h);
}

int main(void)
{
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    WCHAR cmd[] = L"cmd.exe /c ping -n 5 127.0.0.1 > nul";

    printf("ACCPROBE-START\n");
    probe("propio LIMITED", PROCESS_QUERY_LIMITED_INFORMATION, GetCurrentProcessId());
    probe("propio QUERY", PROCESS_QUERY_INFORMATION, GetCurrentProcessId());
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
    {
        probe("hijo LIMITED", PROCESS_QUERY_LIMITED_INFORMATION, pi.dwProcessId);
        probe("hijo LIMITED|SYNC", PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, pi.dwProcessId);
        TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    {
        HANDLE dup;
        FILETIME c, e, k, u;
        DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &dup,
                        PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0);
        SetLastError(0);
        printf("ACCPROBE dup LIMITED GetProcessTimes=%d err=%lu\n", GetProcessTimes(dup, &c, &e, &k, &u), GetLastError());
    }
    printf("ACCPROBE-END\n");
    return 0;
}
