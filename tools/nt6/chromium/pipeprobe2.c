#include <windows.h>
#include <stdio.h>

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

static void probe(DWORD bufsize, DWORD writesize)
{
    char name[128];
    HANDLE server, client;
    OVERLAPPED ov = { 0 };
    static char data[262144];
    DWORD t0, t1, n = 0;
    BOOL ok;

    snprintf(name, sizeof(name), "\\\\.\\pipe\\pipeprobe2.%lu.%lu", GetCurrentProcessId(), bufsize);
    server = CreateNamedPipeA(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                              PIPE_TYPE_BYTE | PIPE_READMODE_BYTE, 1, bufsize, bufsize, 5000, NULL);
    client = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                         SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS | FILE_FLAG_OVERLAPPED, NULL);
    ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    t0 = GetTickCount();
    ok = WriteFile(server, data, writesize, NULL, &ov);
    t1 = GetTickCount();
    out("PIPEPROBE2 buffer=%lu escritura=%lu WriteFile=%d err=%lu tardo=%lums\n", bufsize, writesize, ok, ok ? 0 : GetLastError(), t1 - t0);
    if (!ok && GetLastError() == ERROR_IO_PENDING)
    {
        static char rbuf[262144];
        DWORD r = 0, total = 0;
        while (total < writesize)
        {
            if (!ReadFile(client, rbuf, sizeof(rbuf), &r, NULL))
            {
                OVERLAPPED rov = { 0 };
                rov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
                if (!ReadFile(client, rbuf, sizeof(rbuf), NULL, &rov) && GetLastError() == ERROR_IO_PENDING)
                    GetOverlappedResult(client, &rov, &r, TRUE);
                else
                    GetOverlappedResult(client, &rov, &r, FALSE);
                CloseHandle(rov.hEvent);
            }
            total += r;
            if (!r) break;
        }
        ok = GetOverlappedResult(server, &ov, &n, FALSE);
        out("PIPEPROBE2   leidos=%lu escritura_completa=%d bytes=%lu\n", total, ok, n);
    }
    CloseHandle(ov.hEvent);
    CloseHandle(client);
    CloseHandle(server);
}

int main(void)
{
    probe(4096, 1000);
    probe(4096, 65536);
    probe(0, 65536);
    probe(65536, 200000);
    out("PIPEPROBE2 fin\n");
    return 0;
}
