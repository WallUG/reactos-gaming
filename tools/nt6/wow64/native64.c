/* amd64 test program: started from 32-bit code (WoW64), it reports what it got.
   Exit code 0 when it is a native process with the native environment and a
   usable standard output. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    BOOL wow = TRUE;
    char dir[MAX_PATH] = "", cwd[MAX_PATH] = "", arch[32] = "", w6432[32] = "";
    DWORD type = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));

    IsWow64Process(GetCurrentProcess(), &wow);
    GetSystemDirectoryA(dir, sizeof(dir));
    GetCurrentDirectoryA(sizeof(cwd), cwd);
    GetEnvironmentVariableA("PROCESSOR_ARCHITECTURE", arch, sizeof(arch));
    GetEnvironmentVariableA("PROCESSOR_ARCHITEW6432", w6432, sizeof(w6432));
    printf("native64: sizeof(void*)=%u wow64=%d argc=%d arg1=%s system=%s cwd=%s arch=%s w6432=%s stdout-type=%lu\n",
           (unsigned)sizeof(void *), wow, argc, argc > 1 ? argv[1] : "-", dir, cwd, arch, w6432, type);
    fflush(stdout);
    if (sizeof(void *) != 8 || wow) return 1;
    if (strcmp(arch, "AMD64") || w6432[0]) return 4;
    if (type == FILE_TYPE_UNKNOWN) return 5;
    return 0;
}
