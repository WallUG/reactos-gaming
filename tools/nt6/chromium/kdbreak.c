#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>

typedef LONG (NTAPI *PNT_SYSTEM_DEBUG_CONTROL)(ULONG, PVOID, ULONG, PVOID, ULONG, PULONG);

static void out(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
}

static BOOL enable_debug_privilege(void)
{
    HANDLE token;
    TOKEN_PRIVILEGES tp;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return FALSE;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    LookupPrivilegeValueA(NULL, "SeDebugPrivilege", &tp.Privileges[0].Luid);
    AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), NULL, NULL);
    CloseHandle(token);
    return GetLastError() == ERROR_SUCCESS;
}

int main(int argc, char **argv)
{
    PNT_SYSTEM_DEBUG_CONTROL control;
    PROCESSENTRY32 pe;
    HANDLE snap;
    BOOL ok;
    int threads = 0;

    if (argc < 2)
        return 1;

    out("KDBREAK privilegio=%d\n", enable_debug_privilege());
    control = (PNT_SYSTEM_DEBUG_CONTROL)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtSystemDebugControl");
    snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    pe.dwSize = sizeof(pe);
    for (ok = Process32First(snap, &pe); ok; ok = Process32Next(snap, &pe))
    {
        ULONG pid = pe.th32ProcessID;

        if (_stricmp(pe.szExeFile, argv[1]))
            continue;
        out("KDBREAK pilas pid=%lu estado=0x%08lx\n", pid, control ? control(6, &pid, sizeof(pid), NULL, 0, NULL) : -1);
        threads++;
    }
    CloseHandle(snap);
    out("KDBREAK procesos=%d\n", threads);
    return 0;
}
