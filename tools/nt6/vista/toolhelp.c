/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Toolhelp: processes, threads, modules of both bitnesses and heaps
 */
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>

static int tests, failures;
#define ok(cond, ...) do { ++tests; if (!(cond)) { ++failures; printf("FALLO linea %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static void processes(const char *self)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS | TH32CS_SNAPTHREAD, 0);
    PROCESSENTRY32 a = { sizeof(a) };
    PROCESSENTRY32W w = { sizeof(w) };
    THREADENTRY32 t = { sizeof(t) };
    int count = 0, foundA = 0, foundW = 0, thread = 0;

    ok(snapshot != INVALID_HANDLE_VALUE, "CreateToolhelp32Snapshot %lu", GetLastError());
    if (Process32First(snapshot, &a)) do
    {
        count++;
        if (a.th32ProcessID == GetCurrentProcessId())
            foundA = !lstrcmpiA(a.szExeFile, self) && a.cntThreads >= 1 && a.th32ParentProcessID && a.pcPriClassBase == 8;
        if (!a.th32ProcessID) ok(!lstrcmpA(a.szExeFile, "[System Process]"), "el proceso 0 es '%s'", a.szExeFile);
    }
    while (Process32Next(snapshot, &a));
    ok(count > 8, "%d procesos", count);
    ok(foundA, "A: no esta %s", self);
    if (Process32FirstW(snapshot, &w)) do
    {
        char name[MAX_PATH];
        wsprintfA(name, "%S", w.szExeFile);
        if (w.th32ProcessID == GetCurrentProcessId()) foundW = !lstrcmpiA(name, self);
    }
    while (Process32NextW(snapshot, &w));
    ok(foundW, "W: no esta %s", self);
    if (Thread32First(snapshot, &t)) do
    {
        if (t.th32ThreadID == GetCurrentThreadId()) thread = t.th32OwnerProcessID == GetCurrentProcessId();
    }
    while (Thread32Next(snapshot, &t));
    ok(thread, "no esta este hilo");
    CloseHandle(snapshot);
}

/* Counts the modules of a process, and looks for ntdll, wow64 and the program */
static int modules(DWORD pid, DWORD flags, int *ntdll, int *wow64, void **base, char *path)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(flags, pid);
    MODULEENTRY32 m = { sizeof(m) };
    int count = 0;

    *ntdll = *wow64 = 0;
    *base = NULL;
    path[0] = 0;
    if (snapshot == INVALID_HANDLE_VALUE) return -1;
    if (Module32First(snapshot, &m)) do
    {
        count++;
        if (!lstrcmpiA(m.szModule, "ntdll.dll")) ++*ntdll;
        if (!lstrcmpiA(m.szModule, "wow64.dll")) ++*wow64;
        if (!lstrcmpiA(m.szModule, "kernel32.dll")) { *base = m.modBaseAddr; lstrcpyA(path, m.szExePath); }
    }
    while (Module32Next(snapshot, &m));
    CloseHandle(snapshot);
    return count;
}

int main(int argc, char **argv)
{
    char self[MAX_PATH], path[MAX_PATH], *name, command[MAX_PATH];
    int count, ntdll, wow64;
    void *base;
    HANDLE snapshot;
    HEAPLIST32 list = { sizeof(list) };
    HEAPENTRY32 entry = { sizeof(entry) };

    GetModuleFileNameA(NULL, self, MAX_PATH);
    name = strrchr(self, '\\') + 1;
    processes(name);

    count = modules(0, TH32CS_SNAPMODULE, &ntdll, &wow64, &base, path);
    ok(count > 3 && ntdll == 1, "%d modulos, ntdll %d veces", count, ntdll);
    ok(base == GetModuleHandleA("kernel32"), "kernel32 en %p, y no en %p", base, GetModuleHandleA("kernel32"));

    snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPHEAPLIST, GetCurrentProcessId());
    if (!Heap32ListFirst(snapshot, &list) && GetLastError() == ERROR_NO_MORE_FILES)
    {
        puts("       la lista de montones no esta implementada");
    }
    else
    {
        ok(list.th32ProcessID == GetCurrentProcessId() && list.th32HeapID, "monton %Ix del proceso %lu", (SIZE_T)list.th32HeapID, list.th32ProcessID);
        ok(Heap32First(&entry, list.th32ProcessID, list.th32HeapID) && entry.dwBlockSize, "Heap32First %lu", GetLastError());
    }
    CloseHandle(snapshot);

    /* The first argument is a 32-bit program, for the 64-bit one to look at */
    if (sizeof(void *) == 8 && argc > 1)
    {
        STARTUPINFOA si = { sizeof(si) };
        PROCESS_INFORMATION pi;

        lstrcpyA(command, argv[1]);
        if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
            return printf("FALLO: CreateProcess %lu\n", GetLastError()), 1;
        Sleep(1500);
        count = modules(pi.dwProcessId, TH32CS_SNAPMODULE, &ntdll, &wow64, &base, path);
        ok(ntdll == 1 && wow64 == 1 && !base, "SNAPMODULE: %d modulos, ntdll %d, wow64 %d, kernel32 %p", count, ntdll, wow64, base);
        count = modules(pi.dwProcessId, TH32CS_SNAPMODULE32 | TH32CS_SNAPMODULE, &ntdll, &wow64, &base, path);
        ok(ntdll == 2 && wow64 == 1, "SNAPMODULE32: %d modulos, ntdll %d", count, ntdll);
        ok(base && (ULONG_PTR)base < 0x80000000u && strstr(path, "SysWOW64"), "kernel32 de 32 bits: %p %s", base, path);
        TerminateProcess(pi.hProcess, 0);
    }

    printf("toolhelp%d: %d pruebas, %d fallos\n", (int)sizeof(void *) * 8, tests, failures);
    return failures;
}
