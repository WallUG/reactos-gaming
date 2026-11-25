#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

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

int main(void)
{
    const char *path = "C:\\nt6app\\lockprobe.dat";
    HANDLE h1, h2;
    OVERLAPPED ov1 = {0}, ov2 = {0};
    DWORD n, wait;
    BOOL ok;

    h1 = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, 0, NULL);
    h2 = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    out("LOCKPROBE abrir h1=%d h2=%d\n", h1 != INVALID_HANDLE_VALUE, h2 != INVALID_HANDLE_VALUE);

    ok = LockFileEx(h1, LOCKFILE_EXCLUSIVE_LOCK, 0, 100, 0, &ov1);
    out("LOCKPROBE lock_h1=%d err=%lu\n", ok, ok ? 0 : GetLastError());

    ov2.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    ok = LockFileEx(h2, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 100, 0, &ov2);
    out("LOCKPROBE lock_h2_inmediato=%d err=%lu\n", ok, ok ? 0 : GetLastError());

    ResetEvent(ov2.hEvent);
    ok = LockFileEx(h2, LOCKFILE_EXCLUSIVE_LOCK, 0, 100, 0, &ov2);
    out("LOCKPROBE lock_h2_espera=%d err=%lu\n", ok, ok ? 0 : GetLastError());

    wait = WaitForSingleObject(ov2.hEvent, 500);
    out("LOCKPROBE espera_antes_unlock=%lu\n", wait);

    ok = UnlockFileEx(h1, 0, 100, 0, &ov1);
    out("LOCKPROBE unlock_h1=%d err=%lu\n", ok, ok ? 0 : GetLastError());

    wait = WaitForSingleObject(ov2.hEvent, 5000);
    ok = GetOverlappedResult(h2, &ov2, &n, FALSE);
    out("LOCKPROBE espera_despues_unlock=%lu resultado=%d err=%lu\n", wait, ok, ok ? 0 : GetLastError());

    ok = LockFileEx(h1, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 100, 0, &ov1);
    out("LOCKPROBE h1_tras_h2=%d err=%lu\n", ok, ok ? 0 : GetLastError());

    CloseHandle(h2);
    CloseHandle(h1);
    DeleteFileA(path);
    out("LOCKPROBE fin\n");
    return 0;
}
