#include <windows.h>
#include <winternl.h>
#include <stdio.h>

typedef NTSTATUS (NTAPI *PNTQIP)(HANDLE, ULONG, PVOID, ULONG, PULONG);

static void out(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
}

int main(void)
{
    PNTQIP query = (PNTQIP)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationProcess");
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    PROCESS_BASIC_INFORMATION pbi;
    ULONG len = 0;
    char cmd[] = "C:\\Windows\\system32\\cmd.exe /c exit 3";
    DWORD zero = 0, value = 0xFFFFFFFF;
    SIZE_T done = 0;
    MEMORY_BASIC_INFORMATION mbi;
    NTSTATUS status;
    BOOL ok;

    ok = CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi);
    out("PEBPROBE CreateProcess=%d err=%lu\n", ok, ok ? 0 : GetLastError());
    if (!ok)
        return 1;
    status = query(pi.hProcess, 0, &pbi, sizeof(pbi), &len);
    out("PEBPROBE NtQueryInformationProcess=%lx len=%lu peb=%p\n", status, len, pbi.PebBaseAddress);
    VirtualQueryEx(pi.hProcess, (PBYTE)pbi.PebBaseAddress + 0x1E8, &mbi, sizeof(mbi));
    out("PEBPROBE region base=%p size=%lx protect=%lx state=%lx\n", mbi.BaseAddress, (ULONG)mbi.RegionSize, mbi.Protect, mbi.State);
    ok = ReadProcessMemory(pi.hProcess, (PBYTE)pbi.PebBaseAddress + 0x1E8, &value, 4, &done);
    out("PEBPROBE Read=%d err=%lu valor=%08lx\n", ok, ok ? 0 : GetLastError(), value);
    done = 0;
    ok = WriteProcessMemory(pi.hProcess, (PBYTE)pbi.PebBaseAddress + 0x1E8, &zero, 4, &done);
    out("PEBPROBE Write=%d err=%lu escritos=%lu\n", ok, ok ? 0 : GetLastError(), (ULONG)done);
    ResumeThread(pi.hThread);
    WaitForSingleObject(pi.hProcess, 10000);
    GetExitCodeProcess(pi.hProcess, &value);
    out("PEBPROBE hijo salida=%lu\n", value);
    return 0;
}
