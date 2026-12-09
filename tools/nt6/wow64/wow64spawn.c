/* i386 test program for WoW64: 32-bit code starting 32-bit and 64-bit programs
   (NtCreateUserProcess through the WoW64 layer), with and without handle
   inheritance; without it the kernel duplicates the standard handles.
   "wow64spawn child" is the 32-bit child: exit code 0 when it has the 32-bit
   environment of WoW64 and a usable standard output. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int failures;

static void run(const char *cmdline, BOOL inherit, DWORD expect)
{
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    DWORD code = 0xdeadbeef;
    char buf[MAX_PATH * 2];

    lstrcpynA(buf, cmdline, sizeof(buf));
    if (!CreateProcessA(NULL, buf, NULL, NULL, inherit, 0, NULL, NULL, &si, &pi))
    {
        printf("FAIL CreateProcess(%s, inherit %d): error %lu\n", cmdline, inherit, GetLastError());
        failures++;
        fflush(stdout);
        return;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code == expect) printf("ok   %s (inherit %d) -> exit %lu\n", cmdline, inherit, code);
    else { printf("FAIL %s (inherit %d) -> exit %lu (0x%lx)\n", cmdline, inherit, code, code); failures++; }
    fflush(stdout);
}

static int child(void)
{
    char arch[32] = "", w6432[32] = "";
    DWORD type = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));

    GetEnvironmentVariableA("PROCESSOR_ARCHITECTURE", arch, sizeof(arch));
    GetEnvironmentVariableA("PROCESSOR_ARCHITEW6432", w6432, sizeof(w6432));
    printf("wow64spawn child: sizeof(void*)=%u arch=%s w6432=%s stdout-type=%lu\n",
           (unsigned)sizeof(void *), arch, w6432, type);
    fflush(stdout);
    if (strcmp(arch, "x86") || strcmp(w6432, "AMD64")) return 4;
    if (type == FILE_TYPE_UNKNOWN) return 5;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "child")) return child();

    printf("wow64spawn: start\n"); fflush(stdout);
    run("C:\\wow64test.exe C:\\", TRUE, 0);         /* i386 from i386 */
    run("C:\\wow64spawn.exe child", TRUE, 0);
    run("C:\\native64.exe desde32", TRUE, 0);        /* amd64 from i386 */
    run("C:\\wow64spawn.exe child", FALSE, 0);      /* standard handles duplicated by the kernel */
    run("C:\\native64.exe sinherencia", FALSE, 0);
    printf("wow64spawn: done, %d failure(s)\n", failures);
    fflush(stdout);
    return failures;
}
