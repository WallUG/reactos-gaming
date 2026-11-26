#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    PROCESSENTRY32 pe;
    HANDLE snap, proc, file;
    char path[MAX_PATH];
    int count = 0;

    if (argc < 3)
        return 1;

    {
        HANDLE token;
        TOKEN_PRIVILEGES tp;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        {
            tp.PrivilegeCount = 1;
            tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            LookupPrivilegeValueA(NULL, "SeDebugPrivilege", &tp.Privileges[0].Luid);
            AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), NULL, NULL);
            CloseHandle(token);
        }
    }

    snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32First(snap, &pe); ok; ok = Process32Next(snap, &pe))
    {
        if (_stricmp(pe.szExeFile, argv[1]))
            continue;
        proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pe.th32ProcessID);
        snprintf(path, sizeof(path), "%s\\%s-%lu-%lu.dmp", argv[2], argv[1], pe.th32ProcessID, GetTickCount() / 1000);
        file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        {
            FILETIME c, e, k, u;
            ULONGLONG ms = 0;
            if (proc && GetProcessTimes(proc, &c, &e, &k, &u))
                ms = ((((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime)) / 10000;
            printf("DUMPPROC pid=%lu hilos=%lu cpu_ms=%llu abrir=%p archivo=%p", pe.th32ProcessID, pe.cntThreads, ms, proc, file);
        }
        if (proc && file != INVALID_HANDLE_VALUE)
            printf(" dump=%d err=%lu", MiniDumpWriteDump(proc, pe.th32ProcessID, file, MiniDumpNormal, NULL, NULL, NULL), GetLastError());
        printf("\n");
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        if (proc)
            CloseHandle(proc);
        count++;
    }
    CloseHandle(snap);
    printf("DUMPPROC total=%d\n", count);
    return 0;
}
