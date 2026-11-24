#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static int child(const char *arg)
{
    HANDLE h = (HANDLE)(ULONG_PTR)strtoul(arg, NULL, 10);
    DWORD flags = 0;
    BOOL info = GetHandleInformation(h, &flags);
    printf("INHPROBE hijo handle=%p GetHandleInformation=%d flags=%lu err=%lu\n", h, info, flags, info ? 0UL : GetLastError());
    printf("INHPROBE hijo CloseHandle=%d err=%lu\n", CloseHandle(h), GetLastError());
    return 0;
}

static void launch(const char *label, BOOL use_list, BOOL inherit_flag)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, inherit_flag };
    HANDLE ev = CreateEventW(&sa, TRUE, FALSE, NULL);
    STARTUPINFOEXW si;
    PROCESS_INFORMATION pi;
    SIZE_T size = 0;
    WCHAR self[MAX_PATH], cmd[MAX_PATH + 32];
    BOOL ok;

    GetModuleFileNameW(NULL, self, MAX_PATH);
    swprintf(cmd, MAX_PATH + 32, L"\"%ls\" %lu", self, (ULONG)(ULONG_PTR)ev);
    ZeroMemory(&si, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    if (use_list)
    {
        InitializeProcThreadAttributeList(NULL, 1, 0, &size);
        si.lpAttributeList = HeapAlloc(GetProcessHeap(), 0, size);
        InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &ev, sizeof(ev), NULL, NULL);
    }
    SetLastError(0);
    ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE,
                        use_list ? EXTENDED_STARTUPINFO_PRESENT : 0, NULL, NULL,
                        &si.StartupInfo, &pi);
    printf("INHPROBE %-30s CreateProcess=%d err=%lu handle=%p\n", label, ok, ok ? 0UL : GetLastError(), ev);
    fflush(stdout);
    if (ok)
    {
        WaitForSingleObject(pi.hProcess, 10000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(ev);
}

int main(int argc, char **argv)
{
    if (argc > 1)
        return child(argv[1]);
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("INHPROBE-START\n");
    launch("sin lista, heredable", FALSE, TRUE);
    launch("HANDLE_LIST, heredable", TRUE, TRUE);
    launch("HANDLE_LIST, no heredable", TRUE, FALSE);
    printf("INHPROBE-END\n");
    return 0;
}
