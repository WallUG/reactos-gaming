#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>

static const char *Path = "C:\\nt6app\\lockclose.dat";
static HANDLE Waiter;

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

static DWORD WINAPI LockThread(void *param)
{
    OVERLAPPED ov = {0};
    BOOL ok = LockFileEx(Waiter, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &ov);
    out("LOCKCLOSE hilo LockFileEx=%d err=%lu\n", ok, ok ? 0 : GetLastError());
    if (ok)
        UnlockFileEx(Waiter, 0, 1, 0, &ov);
    return 0;
}

static void scenario(int close_waiter)
{
    OVERLAPPED ov = {0};
    HANDLE owner, thread;
    DWORD start, wait;
    BOOL ok;

    owner = CreateFileA(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    Waiter = CreateFileA(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    ok = LockFileEx(owner, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &ov);
    out("LOCKCLOSE escenario=%s lock_dueno=%d\n", close_waiter ? "cerrar_el_que_espera" : "cerrar_el_dueno", ok);
    thread = CreateThread(NULL, 0, LockThread, NULL, 0, NULL);
    Sleep(500);

    start = GetTickCount();
    if (close_waiter)
    {
        ok = CloseHandle(Waiter);
        out("LOCKCLOSE CloseHandle(que_espera)=%d ms=%lu\n", ok, GetTickCount() - start);
    }
    else
    {
        ok = CloseHandle(owner);
        out("LOCKCLOSE CloseHandle(dueno)=%d ms=%lu\n", ok, GetTickCount() - start);
    }
    wait = WaitForSingleObject(thread, 5000);
    out("LOCKCLOSE hilo_termino=%lu\n", wait);
    if (close_waiter)
    {
        UnlockFileEx(owner, 0, 1, 0, &ov);
        CloseHandle(owner);
    }
    else
    {
        CloseHandle(Waiter);
    }
    CloseHandle(thread);
}

int main(void)
{
    scenario(0);
    scenario(1);
    DeleteFileA(Path);
    out("LOCKCLOSE fin\n");
    return 0;
}
