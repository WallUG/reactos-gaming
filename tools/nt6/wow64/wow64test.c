/* i386 test program for WoW64: threads, TLS, virtual memory, files,
   registry and exceptions. Prints one line per check and a summary. */
#include <windows.h>
#include <stdio.h>

static DWORD tls_index;
static volatile LONG thread_count;
static int failures;

#define CHECK(cond, ...) do { \
    if (cond) printf("ok   " __VA_ARGS__); \
    else { printf("FAIL " __VA_ARGS__); failures++; } \
    printf("\n"); fflush(stdout); } while (0)

static DWORD WINAPI worker(LPVOID param)
{
    if (!TlsSetValue(tls_index, param)) return 1;
    Sleep(20);
    if (TlsGetValue(tls_index) != param) return 2;
    InterlockedIncrement(&thread_count);
    return 100 + (DWORD)(ULONG_PTR)param;
}

extern char fault_insn[], fault_resume[];
static volatile LONG veh_hits;

static LONG CALLBACK veh(EXCEPTION_POINTERS *info)
{
    EXCEPTION_RECORD *rec = info->ExceptionRecord;
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        rec->ExceptionAddress == (PVOID)fault_insn)
    {
        InterlockedIncrement(&veh_hits);
        info->ContextRecord->Eip = (DWORD)(ULONG_PTR)fault_resume;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (rec->ExceptionCode == 0xE0001234)
    {
        InterlockedIncrement(&veh_hits);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void cause_fault(void)
{
    __asm__ volatile(".globl _fault_insn\n_fault_insn:\n\t"
                     "movl $0x1234, 0x10\n\t"
                     ".globl _fault_resume\n_fault_resume:\n\t" ::: "memory");
}

int main(int argc, char **argv)
{
    char dir[MAX_PATH], buf[256], path[MAX_PATH];
    SYSTEM_INFO si;
    BOOL wow = FALSE;
    HANDLE threads[4], file;
    DWORD code, n, i, type, size;
    BYTE *mem;
    MEMORY_BASIC_INFORMATION mbi;
    HKEY key;
    PVOID handler;
    const char *tmpdir = argc > 1 ? argv[1] : "C:\\";

    printf("wow64test: start (sizeof(void*)=%u)\n", (unsigned)sizeof(void *));
    fflush(stdout);

    CHECK(IsWow64Process(GetCurrentProcess(), &wow) && wow, "IsWow64Process -> %d", wow);
    GetSystemDirectoryA(dir, sizeof(dir));
    /* System32, as in Windows: file redirection turns it into SysWOW64 */
    CHECK(strlen(dir) > 9 && !_stricmp(dir + strlen(dir) - 9, "\\System32"),
          "GetSystemDirectory -> %s", dir);
    GetSystemInfo(&si);
    CHECK(si.dwPageSize == 4096 && (ULONG_PTR)si.lpMaximumApplicationAddress <= 0x7FFEFFFF,
          "GetSystemInfo page %lu max %p cpus %lu", si.dwPageSize,
          si.lpMaximumApplicationAddress, si.dwNumberOfProcessors);

    /* threads and TLS */
    tls_index = TlsAlloc();
    CHECK(tls_index != TLS_OUT_OF_INDEXES, "TlsAlloc -> %lu", tls_index);
    TlsSetValue(tls_index, (LPVOID)0x55);
    for (i = 0; i < 4; i++)
        threads[i] = CreateThread(NULL, 0, worker, (LPVOID)(ULONG_PTR)(i + 1), 0, NULL);
    code = WaitForMultipleObjects(4, threads, TRUE, 20000);
    CHECK(code == WAIT_OBJECT_0, "WaitForMultipleObjects -> %lu", code);
    for (i = 0; i < 4; i++)
    {
        DWORD exit_code = 0;
        GetExitCodeThread(threads[i], &exit_code);
        CHECK(exit_code == 101 + i, "thread %lu exit code %lu", i, exit_code);
        CloseHandle(threads[i]);
    }
    CHECK(thread_count == 4 && TlsGetValue(tls_index) == (LPVOID)0x55,
          "threads ran %ld, main TLS kept", thread_count);

    /* virtual memory */
    mem = VirtualAlloc(NULL, 1 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(mem && (ULONG_PTR)mem < 0x80000000, "VirtualAlloc -> %p", mem);
    if (mem)
    {
        DWORD old;
        memset(mem, 0x5A, 1 << 20);
        CHECK(VirtualQuery(mem, &mbi, sizeof(mbi)) && mbi.RegionSize >= (1 << 20) &&
              mbi.State == MEM_COMMIT, "VirtualQuery size %lx state %lx", (ULONG)mbi.RegionSize, mbi.State);
        CHECK(VirtualProtect(mem, 4096, PAGE_READONLY, &old) && old == PAGE_READWRITE,
              "VirtualProtect old %lx", old);
        CHECK(VirtualFree(mem, 0, MEM_RELEASE), "VirtualFree");
    }

    /* files */
    snprintf(path, sizeof(path), "%swow64test.tmp", tmpdir);
    file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(file != INVALID_HANDLE_VALUE, "CreateFile %s (error %lu)", path, GetLastError());
    if (file != INVALID_HANDLE_VALUE)
    {
        static const char text[] = "wow64 file data";
        CHECK(WriteFile(file, text, sizeof(text), &n, NULL) && n == sizeof(text), "WriteFile %lu", n);
        SetFilePointer(file, 0, NULL, FILE_BEGIN);
        memset(buf, 0, sizeof(buf));
        CHECK(ReadFile(file, buf, sizeof(buf), &n, NULL) && n == sizeof(text) && !strcmp(buf, text),
              "ReadFile %lu '%s'", n, buf);
        CHECK(GetFileSize(file, NULL) == sizeof(text), "GetFileSize");
        CloseHandle(file);
        CHECK(DeleteFileA(path), "DeleteFile");
    }

    /* registry */
    CHECK(RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\Wow64Test", 0, NULL, 0, KEY_ALL_ACCESS,
                          NULL, &key, NULL) == ERROR_SUCCESS, "RegCreateKeyEx");
    {
        DWORD value = 0x12345678, out = 0;
        size = sizeof(out);
        CHECK(RegSetValueExA(key, "Value", 0, REG_DWORD, (BYTE *)&value, sizeof(value)) == ERROR_SUCCESS,
              "RegSetValueEx");
        CHECK(RegQueryValueExA(key, "Value", NULL, &type, (BYTE *)&out, &size) == ERROR_SUCCESS &&
              type == REG_DWORD && out == value, "RegQueryValueEx %lx", out);
        RegCloseKey(key);
        CHECK(RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\Wow64Test") == ERROR_SUCCESS, "RegDeleteKey");
    }
    size = sizeof(buf);
    memset(buf, 0, sizeof(buf));
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows NT\\CurrentVersion", 0,
                      KEY_READ, &key) == ERROR_SUCCESS)
    {
        LONG r = RegQueryValueExA(key, "ProductName", NULL, &type, (BYTE *)buf, &size);
        CHECK(r == ERROR_SUCCESS, "HKLM ProductName '%s' (%ld)", buf, r);
        RegCloseKey(key);
    }
    else CHECK(0, "RegOpenKeyEx HKLM CurrentVersion");

    /* exceptions: a hardware fault and a raised one, through a vectored handler */
    handler = AddVectoredExceptionHandler(1, veh);
    CHECK(handler != NULL, "AddVectoredExceptionHandler");
    cause_fault();
    CHECK(veh_hits == 1, "access violation handled (%ld)", veh_hits);
    RaiseException(0xE0001234, 0, 0, NULL);
    CHECK(veh_hits == 2, "RaiseException handled (%ld)", veh_hits);
    RemoveVectoredExceptionHandler(handler);

    printf("wow64test: done, %d failure(s)\n", failures);
    fflush(stdout);
    return failures;
}
