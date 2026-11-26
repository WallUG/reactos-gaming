#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <sddl.h>

static void out(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
    fflush(stdout);
}

static BOOL io_wait(HANDLE port, DWORD *bytes, DWORD timeout)
{
    ULONG_PTR key;
    LPOVERLAPPED ov;
    BOOL ok = GetQueuedCompletionStatus(port, bytes, &key, &ov, timeout);
    if (!ok)
        out("MOJOPROBE GetQueuedCompletionStatus fallo err=%lu ov=%p\n", GetLastError(), ov);
    return ok;
}

static int child(HANDLE h)
{
    HANDLE port = CreateIoCompletionPort(h, NULL, 1, 0);
    OVERLAPPED ov = {0};
    char msg[] = "HOLA-DESDE-HIJO", buf[64] = {0};
    DWORD n = 0;
    BOOL ok;

    out("MOJOPROBE hijo handle=%p tipo=%lu iocp=%p\n", h, GetFileType(h), port);
    ok = WriteFile(h, msg, sizeof(msg), NULL, &ov);
    out("MOJOPROBE hijo WriteFile=%d err=%lu\n", ok, ok ? 0 : GetLastError());
    if (io_wait(port, &n, 5000))
        out("MOJOPROBE hijo escribio %lu\n", n);

    memset(&ov, 0, sizeof(ov));
    ok = ReadFile(h, buf, sizeof(buf), NULL, &ov);
    out("MOJOPROBE hijo ReadFile=%d err=%lu\n", ok, ok ? 0 : GetLastError());
    if (io_wait(port, &n, 5000))
        out("MOJOPROBE hijo leyo %lu '%s'\n", n, buf);
    return 0;
}

static HANDLE restricted_token(void)
{
    HANDLE token = NULL, restricted = NULL;
    SID_AND_ATTRIBUTES restr[3];
    TOKEN_MANDATORY_LABEL label;
    PSID sids[4];
    const char *text[] = { "S-1-1-0", "S-1-5-32-545", "S-1-5-12", "S-1-16-4096" };
    int i;

    for (i = 0; i < 4; i++)
        ConvertStringSidToSidA(text[i], &sids[i]);
    for (i = 0; i < 3; i++)
    {
        restr[i].Sid = sids[i];
        restr[i].Attributes = 0;
    }
    OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &token);
    if (!CreateRestrictedToken(token, DISABLE_MAX_PRIVILEGE, 0, NULL, 0, NULL, 3, restr, &restricted))
        out("MOJOPROBE CreateRestrictedToken err=%lu\n", GetLastError());
    label.Label.Sid = sids[3];
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    if (!SetTokenInformation(restricted, TokenIntegrityLevel, &label, sizeof(label) + GetLengthSid(sids[3])))
        out("MOJOPROBE SetTokenInformation err=%lu\n", GetLastError());
    CloseHandle(token);
    return restricted;
}

int main(int argc, char **argv)
{
    char name[128], cmd[512], buf[64] = {0};
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE server, client, port, list[1];
    STARTUPINFOEXA si;
    PROCESS_INFORMATION pi;
    SIZE_T size = 0;
    OVERLAPPED ov = {0};
    DWORD n = 0;
    BOOL ok;
    int mode;

    if (argc == 3 && !strcmp(argv[1], "--hijo"))
        return child((HANDLE)(ULONG_PTR)strtoul(argv[2], NULL, 10));

    for (mode = 0; mode < 3; mode++)
    {
        snprintf(name, sizeof(name), "\\\\.\\pipe\\mojo.%lu.%lu.%d", GetCurrentProcessId(), GetTickCount(), mode);
        server = CreateNamedPipeA(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                  PIPE_TYPE_BYTE | PIPE_READMODE_BYTE, 1, 4096, 4096, 5000, NULL);
        client = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, &sa, OPEN_EXISTING,
                             SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS | FILE_FLAG_OVERLAPPED, NULL);
        ok = ConnectNamedPipe(server, &ov);
        out("MOJOPROBE modo=%s server=%p client=%p connect=%d err=%lu\n", mode == 2 ? "restringido_suspendido" : mode ? "lista_handles" : "herencia_simple",
            server, client, ok, ok ? 0 : GetLastError());
        port = CreateIoCompletionPort(server, NULL, 1, 0);

        memset(&si, 0, sizeof(si));
        si.StartupInfo.cb = sizeof(si);
        if (mode)
        {
            InitializeProcThreadAttributeList(NULL, 1, 0, &size);
            si.lpAttributeList = HeapAlloc(GetProcessHeap(), 0, size);
            InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
            list[0] = client;
            UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, sizeof(list), NULL, NULL);
        }
        GetModuleFileNameA(NULL, cmd, sizeof(cmd));
        snprintf(cmd + strlen(cmd), sizeof(cmd) - strlen(cmd), " --hijo %lu", (ULONG)(ULONG_PTR)client);
        if (mode == 2)
        {
            HANDLE restricted = restricted_token();
            ok = CreateProcessAsUserA(restricted, NULL, cmd, NULL, NULL, TRUE,
                                      EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED, NULL, NULL, &si.StartupInfo, &pi);
            if (ok)
                ResumeThread(pi.hThread);
            CloseHandle(restricted);
        }
        else
        {
            ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, mode ? EXTENDED_STARTUPINFO_PRESENT : 0, NULL, NULL,
                                &si.StartupInfo, &pi);
        }
        out("MOJOPROBE CreateProcess=%d err=%lu\n", ok, ok ? 0 : GetLastError());
        CloseHandle(client);

        memset(&ov, 0, sizeof(ov));
        ok = ReadFile(server, buf, sizeof(buf), NULL, &ov);
        out("MOJOPROBE padre ReadFile=%d err=%lu\n", ok, ok ? 0 : GetLastError());
        if (io_wait(port, &n, 10000))
            out("MOJOPROBE padre leyo %lu '%s'\n", n, buf);

        memset(&ov, 0, sizeof(ov));
        ok = WriteFile(server, "HOLA-DESDE-PADRE", 17, NULL, &ov);
        out("MOJOPROBE padre WriteFile=%d err=%lu\n", ok, ok ? 0 : GetLastError());
        if (io_wait(port, &n, 10000))
            out("MOJOPROBE padre escribio %lu\n", n);

        WaitForSingleObject(pi.hProcess, 10000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        CloseHandle(port);
        CloseHandle(server);
    }
    out("MOJOPROBE fin\n");
    return 0;
}
