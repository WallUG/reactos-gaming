/* i386 test program for WoW64: asynchronous (overlapped) file and pipe I/O.
   The OVERLAPPED block is the IO_STATUS_BLOCK32 the kernel completes into. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond, ...) do { \
    if (cond) printf("ok   " __VA_ARGS__); \
    else { printf("FAIL " __VA_ARGS__); failures++; } \
    printf("\n"); fflush(stdout); } while (0)

static volatile LONG apc_calls;
static DWORD apc_bytes, apc_error;

static VOID CALLBACK read_done(DWORD error, DWORD bytes, LPOVERLAPPED ov)
{
    apc_error = error;
    apc_bytes = bytes;
    InterlockedIncrement(&apc_calls);
}

static DWORD WINAPI pipe_client(LPVOID name)
{
    HANDLE h;
    DWORD n;
    char msg[] = "pipe message from client";

    Sleep(300);
    h = CreateFileA((const char *)name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 1;
    Sleep(300);                      /* the server read is pending meanwhile */
    WriteFile(h, msg, sizeof(msg), &n, NULL);
    Sleep(300);
    WriteFile(h, msg, sizeof(msg), &n, NULL);  /* for ReadFileEx */
    Sleep(500);
    CloseHandle(h);
    return 0;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "C:\\";
    char path[MAX_PATH], data[64] = "overlapped data for wow64", buf[64];
    static const char pipe_name[] = "\\\\.\\pipe\\wow64aio";
    OVERLAPPED ov;
    HANDLE file, pipe, event, thread;
    DWORD n = 0;
    BOOL ok;

    printf("wow64aio: start\n"); fflush(stdout);

    /* A file opened for asynchronous I/O */
    snprintf(path, sizeof(path), "%swow64aio.tmp", dir);
    file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                       FILE_FLAG_OVERLAPPED, NULL);
    CHECK(file != INVALID_HANDLE_VALUE, "CreateFile overlapped %s (%lu)", path, GetLastError());
    event = CreateEventA(NULL, TRUE, FALSE, NULL);

    memset(&ov, 0, sizeof(ov));
    ov.hEvent = event;
    ov.Internal = 0xDEADBEEF;
    ok = WriteFile(file, data, sizeof(data), NULL, &ov);
    CHECK(ok || GetLastError() == ERROR_IO_PENDING, "WriteFile overlapped (%d, %lu)", ok, GetLastError());
    CHECK(GetOverlappedResult(file, &ov, &n, TRUE) && n == sizeof(data), "GetOverlappedResult write %lu", n);
    CHECK(ov.Internal == 0 && ov.InternalHigh == sizeof(data),
          "OVERLAPPED after write: Internal %lx InternalHigh %lu", (ULONG)ov.Internal, (ULONG)ov.InternalHigh);

    memset(&ov, 0, sizeof(ov));
    ov.hEvent = event;
    ResetEvent(event);
    memset(buf, 0, sizeof(buf));
    ok = ReadFile(file, buf, sizeof(buf), NULL, &ov);
    CHECK(ok || GetLastError() == ERROR_IO_PENDING, "ReadFile overlapped (%d, %lu)", ok, GetLastError());
    CHECK(GetOverlappedResult(file, &ov, &n, TRUE) && n == sizeof(data) && !strcmp(buf, data),
          "GetOverlappedResult read %lu '%s'", n, buf);
    CloseHandle(file);
    DeleteFileA(path);

    /* A pipe: the read really stays pending after the call returned */
    pipe = CreateNamedPipeA(pipe_name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                            PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, NULL);
    CHECK(pipe != INVALID_HANDLE_VALUE, "CreateNamedPipe (%lu)", GetLastError());
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = event;
    ResetEvent(event);
    ok = ConnectNamedPipe(pipe, &ov);
    n = GetLastError();
    CHECK(!ok && (n == ERROR_IO_PENDING || n == ERROR_PIPE_CONNECTED), "ConnectNamedPipe pending (%lu)", n);
    thread = CreateThread(NULL, 0, pipe_client, (LPVOID)pipe_name, 0, NULL);
    if (n == ERROR_IO_PENDING)
        CHECK(GetOverlappedResult(pipe, &ov, &n, TRUE), "client connected");

    memset(&ov, 0, sizeof(ov));
    ov.hEvent = event;
    ResetEvent(event);
    memset(buf, 0, sizeof(buf));
    ok = ReadFile(pipe, buf, sizeof(buf), NULL, &ov);
    CHECK(!ok && GetLastError() == ERROR_IO_PENDING, "pipe ReadFile pending (%d, %lu)", ok, GetLastError());
    CHECK(WaitForSingleObject(event, 5000) == WAIT_OBJECT_0, "pipe read completed");
    CHECK(ov.Internal == 0 && ov.InternalHigh > 0 && !strcmp(buf, "pipe message from client"),
          "OVERLAPPED after pipe read: Internal %lx InternalHigh %lu '%s'",
          (ULONG)ov.Internal, (ULONG)ov.InternalHigh, buf);

    /* ReadFileEx: the completion routine runs in this 32-bit thread */
    memset(&ov, 0, sizeof(ov));
    memset(buf, 0, sizeof(buf));
    ok = ReadFileEx(pipe, buf, sizeof(buf), &ov, read_done);
    CHECK(ok, "ReadFileEx (%lu)", GetLastError());
    while (!apc_calls && SleepEx(5000, TRUE) == WAIT_IO_COMPLETION) {}
    CHECK(apc_calls == 1 && apc_error == 0 && apc_bytes > 0, "completion routine: calls %ld error %lu bytes %lu",
          apc_calls, apc_error, apc_bytes);

    WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    CloseHandle(pipe);
    CloseHandle(event);

    printf("wow64aio: done, %d failure(s)\n", failures);
    fflush(stdout);
    return failures;
}
