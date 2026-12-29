/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What a task manager asks about other programs: hung windows,
 *              the owner and the machine of a process, and the sessions
 *
 * session64.exe [path of session32.exe]    (it takes about 25 seconds)
 */
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>

static int tests, failures;
#define ok(cond, ...) do { ++tests; if (!(cond)) { ++failures; printf("FALLO linea %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

typedef struct { USHORT Machine, Res0; ULONG Attributes; } MACHINE;
typedef struct { DWORD SessionId; LPWSTR Station; int State; } SESSIONW;
typedef struct { DWORD SessionId; LPSTR Station; int State; } SESSIONA;

enum { GETMESSAGE, MSGWAIT, ASLEEP, KINDS };
static const char *Names[KINDS] = { "GetMessage", "MsgWaitForMultipleObjects", "Sleep" };
static volatile HWND Windows[KINDS];
static volatile LONG Leave;

static DWORD WINAPI window_thread(void *parameter)
{
    int kind = (int)(ULONG_PTR)parameter;
    HWND hwnd = CreateWindowA("STATIC", Names[kind], WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40 * kind, 40 * kind, 200, 100, NULL, NULL, NULL, NULL);
    MSG msg;

    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
    Windows[kind] = hwnd;
    if (kind == ASLEEP) while (!Leave) Sleep(100);
    else while (!Leave)
    {
        if (kind == GETMESSAGE) { if (GetMessageA(&msg, NULL, 0, 0) <= 0) break; DispatchMessageA(&msg); }
        else
        {
            MsgWaitForMultipleObjects(0, NULL, FALSE, INFINITE, QS_ALLINPUT);
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        }
    }
    DestroyWindow(hwnd);
    return 0;
}

static void hung(void)
{
    HANDLE threads[KINDS];
    DWORD_PTR result;
    int i;

    for (i = 0; i < KINDS; i++) threads[i] = CreateThread(NULL, 0, window_thread, (void *)(ULONG_PTR)i, 0, NULL);
    for (i = 0; i < KINDS; i++) while (!Windows[i]) Sleep(10);
    ok(!IsHungAppWindow(Windows[ASLEEP]), "una ventana recien creada no esta bloqueada");
    Sleep(22000);
    ok(!IsHungAppWindow(Windows[GETMESSAGE]), "en GetMessage no esta bloqueada");
    ok(!IsHungAppWindow(Windows[MSGWAIT]), "en MsgWaitForMultipleObjects no esta bloqueada");
    ok(IsHungAppWindow(Windows[ASLEEP]), "en Sleep si esta bloqueada");
    ok(SendMessageTimeoutA(Windows[GETMESSAGE], WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 2000, &result), "SMTO_ABORTIFHUNG a GetMessage: %lu", GetLastError());
    ok(SendMessageTimeoutA(Windows[MSGWAIT], WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 2000, &result), "SMTO_ABORTIFHUNG a MsgWait: %lu", GetLastError());
    ok(!SendMessageTimeoutA(Windows[ASLEEP], WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &result), "SMTO_ABORTIFHUNG a Sleep contesta");
    Leave = 1;
    for (i = 0; i < KINDS; i++) PostMessageA(Windows[i], WM_NULL, 0, 0);
    ok(WaitForMultipleObjects(KINDS, threads, TRUE, 5000) == WAIT_OBJECT_0, "los hilos no terminan");
}

static BOOL (WINAPI *pGetProcessInformation)(HANDLE, int, void *, DWORD);

static USHORT machine(HANDLE process)
{
    MACHINE info = { 0 };
    if (!pGetProcessInformation(process, 9 /* ProcessMachineTypeInfo */, &info, sizeof(info))) return 0;
    return info.Machine;
}

static void processes(const char *other)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0), process, token;
    PROCESSENTRY32 entry = { sizeof(entry) };
    BYTE buffer[256];
    BOOL wow = FALSE, services = FALSE;
    DWORD size;

    pGetProcessInformation = (void *)GetProcAddress(GetModuleHandleA("kernel32"), "GetProcessInformation");
    IsWow64Process(GetCurrentProcess(), &wow);
    ok(machine(GetCurrentProcess()) == (sizeof(void *) == 8 ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386), "maquina propia %x", machine(GetCurrentProcess()));

    if (Process32First(snapshot, &entry)) do
    {
        if (lstrcmpiA(entry.szExeFile, "services.exe")) continue;
        services = TRUE;
        process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        ok(process != NULL, "abrir services.exe: %lu", GetLastError());
        ok(machine(process) == (sizeof(void *) == 8 || wow ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386), "maquina de services.exe %x", machine(process));
        token = NULL;
        ok(OpenProcessToken(process, TOKEN_QUERY, &token), "token de services.exe: %lu", GetLastError());
        ok(GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size) &&
           IsWellKnownSid(((TOKEN_USER *)buffer)->User.Sid, WinLocalSystemSid), "services.exe no es de SYSTEM");
        CloseHandle(token);
        CloseHandle(process);
    }
    while (Process32Next(snapshot, &entry));
    CloseHandle(snapshot);
    ok(services, "no esta services.exe");

    if (other)
    {
        STARTUPINFOA si = { sizeof(si) };
        PROCESS_INFORMATION pi;
        char command[MAX_PATH];

        lstrcpyA(command, other);
        ok(CreateProcessA(NULL, command, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi), "%s: %lu", other, GetLastError());
        ok(machine(pi.hProcess) == IMAGE_FILE_MACHINE_I386, "maquina de %s %x", other, machine(pi.hProcess));
        TerminateProcess(pi.hProcess, 0);
    }
}

static void sessions(void)
{
    HMODULE wts = LoadLibraryA("wtsapi32.dll");
    BOOL (WINAPI *enumW)(HANDLE, DWORD, DWORD, SESSIONW **, DWORD *) = (void *)GetProcAddress(wts, "WTSEnumerateSessionsW");
    BOOL (WINAPI *enumA)(HANDLE, DWORD, DWORD, SESSIONA **, DWORD *) = (void *)GetProcAddress(wts, "WTSEnumerateSessionsA");
    void (WINAPI *release)(void *) = (void *)GetProcAddress(wts, "WTSFreeMemory");
    SESSIONW *w = NULL;
    SESSIONA *a = NULL;
    DWORD count = 0, mine = -1, i, active = 0;

    ProcessIdToSessionId(GetCurrentProcessId(), &mine);
    ok(enumW(NULL, 0, 1, &w, &count) && count, "WTSEnumerateSessionsW: %lu sesiones", count);
    for (i = 0; i < count; i++) if (w[i].SessionId == mine && !w[i].State && !lstrcmpiW(w[i].Station, L"Console")) active++;
    ok(active == 1, "W: la sesion %lu no esta activa", mine);
    release(w);
    count = active = 0;
    ok(enumA(NULL, 0, 1, &a, &count) && count, "WTSEnumerateSessionsA: %lu sesiones", count);
    for (i = 0; i < count; i++) if (a[i].SessionId == mine && !a[i].State && !lstrcmpiA(a[i].Station, "Console")) active++;
    ok(active == 1, "A: la sesion %lu no esta activa", mine);
    release(a);
    ok(!enumW(NULL, 0, 1, NULL, &count), "WTSEnumerateSessionsW sin puntero");
}

int main(int argc, char **argv)
{
    processes(argc > 1 ? argv[1] : NULL);
    sessions();
    hung();
    printf("session%d: %d pruebas, %d fallos\n", (int)sizeof(void *) * 8, tests, failures);
    return failures != 0;
}
