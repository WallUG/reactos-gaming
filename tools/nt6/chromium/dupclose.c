#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static const char *Path = "C:\\nt6app\\dupclose.dat";
static HANDLE File, Other;

static void out(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
    fflush(stdout);
}

static DWORD WINAPI Blocked(void *param)
{
    OVERLAPPED ov = {0};
    ov.Offset = 100;
    out("DUPCLOSE hilo bloqueado LockFileEx=%d\n", LockFileEx(File, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &ov));
    return 0;
}

static int child(DWORD pid, HANDLE remote)
{
    HANDLE parent = OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid), local = NULL;
    DWORD start;
    BOOL ok = DuplicateHandle(parent, remote, GetCurrentProcess(), &local, 0, FALSE, DUPLICATE_SAME_ACCESS);
    out("DUPCLOSE hijo duplicar=%d\n", ok);
    start = GetTickCount();
    ok = CloseHandle(local);
    out("DUPCLOSE hijo CloseHandle=%d ms=%lu\n", ok, GetTickCount() - start);
    return 0;
}

int main(int argc, char **argv)
{
    OVERLAPPED ov = {0};
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    char cmd[512];
    HANDLE thread;

    if (argc == 4 && !strcmp(argv[1], "--hijo"))
        return child(strtoul(argv[2], NULL, 10), (HANDLE)(ULONG_PTR)strtoul(argv[3], NULL, 10));

    File = CreateFileA(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    Other = CreateFileA(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    out("DUPCLOSE lock_propio=%d\n", LockFileEx(File, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &ov));
    ov.Offset = 100;
    out("DUPCLOSE lock_otro=%d\n", LockFileEx(Other, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &ov));
    thread = CreateThread(NULL, 0, Blocked, NULL, 0, NULL);
    Sleep(500);

    GetModuleFileNameA(NULL, cmd, sizeof(cmd));
    snprintf(cmd + strlen(cmd), sizeof(cmd) - strlen(cmd), " --hijo %lu %lu", GetCurrentProcessId(), (ULONG)(ULONG_PTR)File);
    CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    out("DUPCLOSE hijo_termino=%lu\n", WaitForSingleObject(pi.hProcess, 10000));

    UnlockFileEx(Other, 0, 1, 0, &ov);
    out("DUPCLOSE hilo_termino=%lu\n", WaitForSingleObject(thread, 5000));
    if (WaitForSingleObject(pi.hProcess, 0) != WAIT_OBJECT_0)
        TerminateProcess(pi.hProcess, 1);
    out("DUPCLOSE fin\n");
    return 0;
}
