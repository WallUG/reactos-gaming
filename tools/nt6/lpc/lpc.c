/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     LPC ports whose clients and servers go away in the middle
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o lpc64.exe lpc.c -lntdll (and i686 for x86)
 */

#include <windows.h>
#include <winternl.h>
#include <stdio.h>

static unsigned Tests, Failures;

/* The debugger port too: the system may not live long enough to write the file */
static void Say(const char *Format, ...)
{
    char Text[256];
    va_list Arguments;

    va_start(Arguments, Format);
    vsnprintf(Text, sizeof(Text), Format, Arguments);
    va_end(Arguments);
    fputs(Text, stdout);
    fflush(stdout);
    OutputDebugStringA(Text);
}

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; Say("FALLO %d: ", __LINE__); Say(__VA_ARGS__); } } while (0)

typedef struct
{
    USHORT DataLength, TotalLength, Type, DataInfoOffset;
    struct { HANDLE Process, Thread; } Client;
    ULONG MessageId;
    union { SIZE_T ViewSize; ULONG CallbackId; } u;
} HEADER;

typedef struct { HEADER h; ULONG Data[16]; } MESSAGE;

enum { REQUEST = 1, DATAGRAM = 3, PORT_CLOSED = 5, CLIENT_DIED = 6, CONNECTION = 10 };

NTSTATUS NTAPI NtCreatePort(PHANDLE, POBJECT_ATTRIBUTES, ULONG, ULONG, ULONG);
NTSTATUS NTAPI NtConnectPort(PHANDLE, PUNICODE_STRING, PSECURITY_QUALITY_OF_SERVICE, PVOID, PVOID, PULONG, PVOID, PULONG);
NTSTATUS NTAPI NtAcceptConnectPort(PHANDLE, PVOID, HEADER *, BOOLEAN, PVOID, PVOID);
NTSTATUS NTAPI NtCompleteConnectPort(HANDLE);
NTSTATUS NTAPI NtReplyWaitReceivePort(HANDLE, PVOID *, HEADER *, HEADER *);
NTSTATUS NTAPI NtRequestWaitReplyPort(HANDLE, HEADER *, HEADER *);
NTSTATUS NTAPI NtRequestPort(HANDLE, HEADER *);

static UNICODE_STRING PortName;
static HANDLE Port;

static struct
{
    volatile LONG Closed, Datagrams, BadContext, Requests, Hold;
} Server;

#define CONTEXT_OF(n) ((PVOID)(ULONG_PTR)(0x10000 + (n) * 16))
#define IS_CONTEXT(p) (((ULONG_PTR)(p) & 0xF) == 0 && (ULONG_PTR)(p) >= 0x10000 && (ULONG_PTR)(p) < 0x1000000)

/* A thread that is still starting owns locks of the process: only one that is
 * already at work can be killed */
static volatile LONG Started;

static HANDLE Start(LPTHREAD_START_ROUTINE Routine, void *Parameter)
{
    LONG Before = Started;
    /* The stack of a thread that is killed stays */
    HANDLE Thread = CreateThread(NULL, 0x10000, Routine, Parameter, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);

    while (Thread && Started == Before) Sleep(0);
    return Thread;
}

/* Data[0]: number of the client; Data[1]: value whose complement is the answer */
static DWORD WINAPI Receiver(void *Unused)
{
    MESSAGE Message;
    HEADER *Reply = NULL;
    PVOID Context;
    HANDLE Handle;

    InterlockedIncrement(&Started);
    for (;;)
    {
        Context = NULL;
        if (NtReplyWaitReceivePort(Port, &Context, Reply, &Message.h) < 0) { Reply = NULL; continue; }
        Reply = NULL;
        switch (Message.h.Type & 0xFF)
        {
            case CONNECTION:
                if (NtAcceptConnectPort(&Handle, CONTEXT_OF(Message.Data[0]), &Message.h, TRUE, NULL, NULL) >= 0)
                    NtCompleteConnectPort(Handle);
                break;

            case REQUEST:
                InterlockedIncrement(&Server.Requests);
                if (!IS_CONTEXT(Context)) InterlockedIncrement(&Server.BadContext);
                if (Server.Hold) Sleep(GetTickCount() % 3);
                Message.Data[1] = ~Message.Data[1];
                Reply = &Message.h;
                break;

            case DATAGRAM:
                InterlockedIncrement(&Server.Datagrams);
                if (Context != CONTEXT_OF(Message.Data[0])) InterlockedIncrement(&Server.BadContext);
                break;

            case PORT_CLOSED:
                InterlockedIncrement(&Server.Closed);
                if (!IS_CONTEXT(Context)) InterlockedIncrement(&Server.BadContext);
                break;
        }
    }
    return 0;
}

static HANDLE Connect(ULONG Number)
{
    SECURITY_QUALITY_OF_SERVICE Qos = { sizeof(Qos), SecurityImpersonation, SECURITY_STATIC_TRACKING, TRUE };
    ULONG Info[4] = { Number }, Length = sizeof(Info);
    HANDLE Handle = NULL;
    NTSTATUS Status = NtConnectPort(&Handle, &PortName, &Qos, NULL, NULL, NULL, Info, &Length);

    return Status >= 0 ? Handle : NULL;
}

static void Fill(MESSAGE *Message, ULONG Type, ULONG Number, ULONG Value)
{
    memset(Message, 0, sizeof(*Message));
    Message->h.DataLength = sizeof(Message->Data);
    Message->h.TotalLength = sizeof(*Message);
    Message->h.Type = Type;
    Message->Data[0] = Number;
    Message->Data[1] = Value;
}

static BOOL Ask(HANDLE Client, ULONG Number, ULONG Value)
{
    MESSAGE Request, Reply;

    Fill(&Request, 0, Number, Value);
    memset(&Reply, 0, sizeof(Reply));
    return NtRequestWaitReplyPort(Client, &Request.h, &Reply.h) >= 0 && Reply.Data[1] == ~Value;
}

static volatile LONG Answered, Wrong;

static DWORD WINAPI AskOnce(void *Client)
{
    if (Ask(Client, 1, GetCurrentThreadId())) InterlockedIncrement(&Answered); else InterlockedIncrement(&Wrong);
    return 0;
}

static DWORD WINAPI AskForever(void *Client)
{
    ULONG n = 0;

    InterlockedIncrement(&Started);
    for (;;) if (Ask(Client, 1, n++)) InterlockedIncrement(&Answered); else InterlockedIncrement(&Wrong);
    return 0;
}

/* A receiver that is killed while it waits must not take a message with it */
static void DeadReceivers(void)
{
    HANDLE Threads[4], Client, Asker;
    int i, Round, Lost = 0;

    for (i = 0; i < 4; i++) Threads[i] = Start(Receiver, NULL);
    Client = Connect(1);
    ok(Client != NULL, "no hay conexion\n");
    if (!Client) return;
    ok(Ask(Client, 1, 5), "sin respuesta\n");
    for (Round = 0; Round < 20 && Lost < 3; Round++)
    {
        for (i = 0; i < 3; i++) { TerminateThread(Threads[i], 0); WaitForSingleObject(Threads[i], INFINITE); CloseHandle(Threads[i]); }
        Asker = CreateThread(NULL, 0, AskOnce, Client, 0, NULL);
        if (WaitForSingleObject(Asker, 2000)) { Lost++; TerminateThread(Asker, 0); }
        CloseHandle(Asker);
        for (i = 0; i < 3; i++) Threads[i] = Start(Receiver, NULL);
        Sleep(20);
    }
    ok(!Lost, "%d de %d peticiones sin atender tras matar a quien esperaba\n", Lost, Round);
    ok(!Wrong, "%ld respuestas malas\n", Wrong);
    CloseHandle(Client);
    for (i = 0; i < 4; i++) CloseHandle(Threads[i]);
}

/* The sender closes its port before the server reads what it sent */
static void ClosedSenders(void)
{
    LONG Before, Bad = Server.BadContext, Sent = 0;
    DWORD Time = GetTickCount();
    MESSAGE Message;
    HANDLE Client;
    ULONG i;

    /* The one of the client that was there before */
    Sleep(500);
    Before = Server.Closed;

    for (i = 0; i < 3000; i++)
    {
        if (!(Client = Connect(i))) continue;
        Fill(&Message, DATAGRAM, i, i);
        if (NtRequestPort(Client, &Message.h) >= 0) Sent++;
        NtClose(Client);
    }
    Say("  %ld conexiones de usar y tirar en %lu ms\n", Sent, GetTickCount() - Time - 500);
    Sleep(500);
    ok(Sent == 3000, "solo %ld conexiones\n", Sent);
    ok(Server.Datagrams == Sent, "%ld avisos de %ld\n", Server.Datagrams, Sent);
    ok(Server.BadContext == Bad, "%ld mensajes con el contexto de otro\n", Server.BadContext - Bad);
    ok(Server.Closed - Before == Sent, "%ld avisos de puerto cerrado de %ld\n", Server.Closed - Before, Sent);
}

/* Threads that die in the middle of a request, with the answer on its way */
static void DeadSenders(void)
{
    HANDLE Threads[6], Client = Connect(1), Asker;
    DWORD Time = GetTickCount();
    int i, Killed = 0;

    Answered = Wrong = 0;
    Server.Hold = 1;
    for (i = 0; i < 6; i++) Threads[i] = Start(AskForever, Client);
    while (GetTickCount() - Time < 6000)
    {
        i = Killed++ % 6;
        TerminateThread(Threads[i], 0);
        CloseHandle(Threads[i]);
        Threads[i] = Start(AskForever, Client);
        if (!(Killed % 8)) Sleep(1);
    }
    for (i = 0; i < 6; i++) { TerminateThread(Threads[i], 0); WaitForSingleObject(Threads[i], 5000); CloseHandle(Threads[i]); }
    Server.Hold = 0;
    Say("  %d hilos muertos a media peticion, %ld respuestas\n", Killed, Answered);
    ok(!Wrong, "%ld respuestas malas\n", Wrong);
    Asker = CreateThread(NULL, 0, AskOnce, Client, 0, NULL);
    ok(!WaitForSingleObject(Asker, 5000), "el servidor ya no contesta\n");
    CloseHandle(Asker);
    CloseHandle(Client);
}

/* The same against CSRSS, which every process talks to */
static DWORD WINAPI AskCsr(void *Unused)
{
    DWORD Level, Flags;

    for (;;) GetProcessShutdownParameters(&Level, &Flags);
    return 0;
}

static volatile LONG Children, Failed;
static struct { const char *Doing; DWORD Child; } Stage[4];

static DWORD WINAPI Spawner(void *Parameter)
{
    char Path[MAX_PATH], Line[MAX_PATH + 16];
    DWORD Time = GetTickCount(), Seed = (DWORD)(ULONG_PTR)Parameter * 7919;
    int n = (int)(ULONG_PTR)Parameter - 1;

    GetModuleFileNameA(NULL, Path, sizeof(Path));
    while (GetTickCount() - Time < 20000)
    {
        STARTUPINFOA Startup = { sizeof(Startup) };
        PROCESS_INFORMATION Process;

        Seed = Seed * 1103515245 + 12345;
        sprintf(Line, "\"%s\" hijo %lu", Path, (Seed >> 16) & 1);
        Stage[n].Doing = "crea";
        if (!CreateProcessA(Path, Line, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process)) { InterlockedIncrement(&Failed); continue; }
        Stage[n].Child = Process.dwProcessId;
        Stage[n].Doing = (Seed >> 16) & 1 ? "espera a uno que sale solo" : "espera";
        if (WaitForSingleObject(Process.hProcess, (Seed >> 18) % 60)) TerminateProcess(Process.hProcess, 0);
        if (WaitForSingleObject(Process.hProcess, 10000)) InterlockedIncrement(&Failed);
        Stage[n].Doing = "cierra";
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
        InterlockedIncrement(&Children);
    }
    return 0;
}

static void Processes(void)
{
    HANDLE Threads[4];
    DWORD Level, Flags;
    int i;

    for (i = 0; i < 4; i++) Threads[i] = CreateThread(NULL, 0, Spawner, (void *)(ULONG_PTR)(i + 1), 0, NULL);
    if (WaitForMultipleObjects(4, Threads, TRUE, 60000))
    {
        for (i = 0; i < 4; i++) Say("  hilo %d: %s, proceso %#lx\n", i, Stage[i].Doing, Stage[i].Child);
        ok(FALSE, "atascado con %ld procesos\n", Children);
        return;
    }
    Say("  %ld procesos cerrados mientras hablan con CSRSS\n", Children);
    ok(!Failed, "%ld procesos no arrancan o no terminan\n", Failed);
    ok(GetProcessShutdownParameters(&Level, &Flags), "CSRSS ya no contesta\n");
}

int main(int argc, char **argv)
{
    OBJECT_ATTRIBUTES Attributes;
    WCHAR Name[64];
    BOOL Wow64 = FALSE;
    NTSTATUS Status;

    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    if (argc > 2)
    {
        int i;

        for (i = 0; i < 3; i++) CreateThread(NULL, 0, AskCsr, NULL, 0, NULL);
        Sleep(20);
        if (atoi(argv[2])) return 0;
        Sleep(INFINITE);
    }
    IsWow64Process(GetCurrentProcess(), &Wow64);
    if (!Wow64)
    {
        wsprintfW(Name, L"\\nt6lpc%lu", GetCurrentProcessId());
        RtlInitUnicodeString(&PortName, Name);
        InitializeObjectAttributes(&Attributes, &PortName, 0, NULL, NULL);
        Status = NtCreatePort(&Port, &Attributes, 64, sizeof(MESSAGE), 0);
        ok(Status >= 0, "NtCreatePort: %#lx\n", Status);
        if (Status >= 0)
        {
            Say("receptores muertos\n"); DeadReceivers();
            Say("emisores cerrados\n"); ClosedSenders();
            Say("emisores muertos\n"); DeadSenders();
        }
    }
    Say("procesos\n"); Processes();
    Say("lpc: %u pruebas, %u fallos\n", Tests, Failures);
    ExitProcess(Failures != 0);
}
