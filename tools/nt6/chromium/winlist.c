#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>

static char Target[MAX_PATH];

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

static BOOL is_target(DWORD pid)
{
    PROCESSENTRY32 pe;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    BOOL found = FALSE, ok;
    pe.dwSize = sizeof(pe);
    for (ok = Process32First(snap, &pe); ok; ok = Process32Next(snap, &pe))
        if (pe.th32ProcessID == pid && !_stricmp(pe.szExeFile, Target))
            found = TRUE;
    CloseHandle(snap);
    return found;
}

static BOOL CALLBACK enum_proc(HWND hwnd, LPARAM param)
{
    char cls[128], title[128];
    DWORD pid;
    RECT r;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!is_target(pid))
        return TRUE;
    GetClassNameA(hwnd, cls, sizeof(cls));
    GetWindowTextA(hwnd, title, sizeof(title));
    GetWindowRect(hwnd, &r);
    out("WINLIST pid=%lu hwnd=%p clase='%s' titulo='%s' visible=%d estilo=%08lx exestilo=%08lx rect=%ld,%ld,%ld,%ld\n",
        pid, hwnd, cls, title, IsWindowVisible(hwnd), GetWindowLongA(hwnd, GWL_STYLE), GetWindowLongA(hwnd, GWL_EXSTYLE),
        r.left, r.top, r.right, r.bottom);
    return TRUE;
}

int main(int argc, char **argv)
{
    lstrcpynA(Target, argc > 1 ? argv[1] : "chrome.exe", sizeof(Target));
    EnumWindows(enum_proc, 0);
    out("WINLIST fin\n");
    return 0;
}
