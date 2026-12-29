/*
 * NtCreateThreadEx: el nucleo hace la pila y el contexto del hilo.
 *
 * Uso: thrdex [otro thrdex, de 32 bits, en el que crear tambien un hilo]
 */
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <string.h>

#define SUSPENDED 1
#define SKIP_ATTACH 2
#define HIDDEN 4
#define ATTRIBUTE_CLIENT_ID 0x10003
#define ATTRIBUTE_TEB 0x10004
#define ATTRIBUTE_PARENT 0x60000

typedef struct { ULONG_PTR Attribute; SIZE_T Size; ULONG_PTR Value; SIZE_T *ReturnLength; } ATTRIBUTE;
typedef struct { SIZE_T TotalLength; ATTRIBUTE Attributes[2]; } ATTRIBUTE_LIST;
typedef struct { HANDLE Process, Thread; } IDS;
typedef struct { ULONGLONG Routine; DWORD Pid; } SHARED;

static NTSTATUS (NTAPI *CreateEx)(HANDLE *, ACCESS_MASK, void *, HANDLE, void *, void *, ULONG, SIZE_T, SIZE_T, SIZE_T, void *);
static NTSTATUS (NTAPI *QueryThread)(HANDLE, ULONG, void *, ULONG, ULONG *);
static int Tests, Failures;
static volatile LONG Attached, Ran;
static struct { DWORD Id; void *Teb; SIZE_T Reserve, Commit; } Seen;

static void NTAPI OnThread(void *Module, DWORD Reason, void *Reserved)
{
    if (Reason == DLL_THREAD_ATTACH) InterlockedIncrement(&Attached);
}
PIMAGE_TLS_CALLBACK Callback __attribute__((section(".CRT$XLM"), used)) = OnThread;

static void check(int Ok, const char *Format, ...)
{
    va_list Args;
    Tests++;
    if (!Ok) Failures++;
    printf(Ok ? "ok    " : "FALLO ");
    va_start(Args, Format);
    vprintf(Format, Args);
    va_end(Args);
    printf("\n");
}

static DWORD WINAPI Routine(void *Argument)
{
    MEMORY_BASIC_INFORMATION Info;
    char *Base, *Address;

    Seen.Id = GetCurrentThreadId();
    Seen.Teb = NtCurrentTeb();
    VirtualQuery(&Info, &Info, sizeof(Info));
    Base = Info.AllocationBase;
    Seen.Commit = Seen.Reserve = 0;
    for (Address = Base; VirtualQuery(Address, &Info, sizeof(Info)) && Info.AllocationBase == Base; Address += Info.RegionSize)
    {
        Seen.Reserve += Info.RegionSize;
        if (Info.State == MEM_COMMIT) Seen.Commit += Info.RegionSize;
    }
    InterlockedIncrement(&Ran);
    return (DWORD)(ULONG_PTR)Argument + 1;
}

static DWORD Finish(HANDLE Thread)
{
    DWORD Code = 0xDEAD;

    if (WaitForSingleObject(Thread, 10000) == WAIT_OBJECT_0) GetExitCodeThread(Thread, &Code);
    CloseHandle(Thread);
    return Code;
}

/* Un proceso que dice donde tiene GetCurrentProcessId y espera */
static int Child(void)
{
    HANDLE Map = OpenFileMappingA(FILE_MAP_WRITE, FALSE, "nt6thrdex"), Ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, "nt6thrdexlisto");
    SHARED *Shared = MapViewOfFile(Map, FILE_MAP_WRITE, 0, 0, sizeof(*Shared));

    Shared->Routine = (ULONG_PTR)GetProcAddress(GetModuleHandleA("kernel32"), "GetCurrentProcessId");
    Shared->Pid = GetCurrentProcessId();
    SetEvent(Ready);
    Sleep(60000);
    return 0;
}

static void Remote(const char *Program)
{
    HANDLE Map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "nt6thrdex");
    HANDLE Ready = CreateEventA(NULL, FALSE, FALSE, "nt6thrdexlisto"), Thread = NULL;
    SHARED *Shared = MapViewOfFile(Map, FILE_MAP_WRITE, 0, 0, sizeof(*Shared));
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    char Command[MAX_PATH + 16];
    NTSTATUS Status;
    DWORD Code;

    snprintf(Command, sizeof(Command), "\"%s\" hijo", Program);
    if (!CreateProcessA(NULL, Command, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process))
    {
        check(0, "crear %s: %lu", Command, GetLastError());
        return;
    }
    check(WaitForSingleObject(Ready, 20000) == WAIT_OBJECT_0, "el otro proceso esta listo");
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, Process.hProcess, (void *)(ULONG_PTR)Shared->Routine, NULL, 0, 0, 0, 0, NULL);
    check(Status == 0, "hilo en otro proceso: %08lx", Status);
    if (Status == 0)
    {
        Code = Finish(Thread);
        check(Code == Shared->Pid, "corre en el otro proceso: %lu %lu", Code, Shared->Pid);
    }
    TerminateProcess(Process.hProcess, 0);
    WaitForSingleObject(Process.hProcess, 5000);
    CloseHandle(Process.hProcess);
    CloseHandle(Process.hThread);
    UnmapViewOfFile(Shared);
    CloseHandle(Map);
    CloseHandle(Ready);
}

int main(int argc, char **argv)
{
    IMAGE_DOS_HEADER *Dos = (IMAGE_DOS_HEADER *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *Headers = (IMAGE_NT_HEADERS *)((char *)Dos + Dos->e_lfanew);
    MEMORYSTATUSEX Before = { sizeof(Before) }, After = { sizeof(After) };
    ATTRIBUTE_LIST List;
    HANDLE Thread = NULL, Zero;
    IDS Ids = { 0 };
    void *Teb = NULL, *Start;
    BOOLEAN Hidden __attribute__((aligned(4)));   /* si no, STATUS_DATATYPE_MISALIGNMENT */
    NTSTATUS Status;
    DWORD Code;
    char Self[MAX_PATH];
    int i, Good;

    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    if (argc > 1 && !strcmp(argv[1], "hijo")) return Child();

    CreateEx = (void *)GetProcAddress(GetModuleHandleA("ntdll"), "NtCreateThreadEx");
    QueryThread = (void *)GetProcAddress(GetModuleHandleA("ntdll"), "NtQueryInformationThread");
    setvbuf(stdout, NULL, _IONBF, 0);

    List.TotalLength = sizeof(List);
    List.Attributes[0] = (ATTRIBUTE){ ATTRIBUTE_CLIENT_ID, sizeof(Ids), (ULONG_PTR)&Ids, NULL };
    List.Attributes[1] = (ATTRIBUTE){ ATTRIBUTE_TEB, sizeof(Teb), (ULONG_PTR)&Teb, NULL };
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, (void *)41, 0, 0, 0, 0, &List);
    check(Status == 0, "NtCreateThreadEx: %08lx", Status);
    if (Status != 0) goto Done;
    Status = QueryThread(Thread, 9, &Start, sizeof(Start), NULL);
    check(Status == 0 && Start == (void *)Routine, "la rutina del hilo: %08lx %p", Status, Start);
    Hidden = 9;
    Status = QueryThread(Thread, 17, &Hidden, sizeof(Hidden), NULL);
    check(Status == 0 && Hidden == 0, "visible para el depurador: %08lx %u", Status, Hidden);
    Code = Finish(Thread);
    check(Code == 42, "recibe su argumento y devuelve su codigo: %lu", Code);
    check((ULONG_PTR)Ids.Thread == Seen.Id && (ULONG_PTR)Ids.Process == GetCurrentProcessId(), "identificadores: %p %p", Ids.Process, Ids.Thread);
    check(Teb == Seen.Teb, "TEB: %p %p", Teb, Seen.Teb);
    check(Seen.Reserve == max(Headers->OptionalHeader.SizeOfStackReserve, 0x10000), "pila de la imagen: %Ix de %Ix",
          Seen.Reserve, (SIZE_T)Headers->OptionalHeader.SizeOfStackReserve);
    check(Attached == 1, "las DLL y la imagen se enteran: %ld", Attached);

    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, NULL, 0, 0, 0x20000, 0x300000, NULL);
    Code = Status == 0 ? Finish(Thread) : 0;
    check(Code == 1 && Seen.Reserve == 0x300000 && Seen.Commit >= 0x20000 && Seen.Commit < 0x40000,
          "pila de 3 MB: %08lx %Ix, %Ix en uso", Status, Seen.Reserve, Seen.Commit);
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, NULL, 0, 0, 0x280000, 0, NULL);
    Code = Status == 0 ? Finish(Thread) : 0;
    check(Code == 1 && Seen.Reserve >= 0x300000 && Seen.Commit >= 0x280000,
          "mas en uso que reservado: %08lx %Ix, %Ix en uso", Status, Seen.Reserve, Seen.Commit);

    Ran = Attached = 0;
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, NULL, SUSPENDED, 0, 0, 0, NULL);
    Sleep(200);
    check(Status == 0 && Ran == 0, "suspendido: %08lx %ld", Status, Ran);
    Good = ResumeThread(Thread);
    Code = Finish(Thread);
    check(Good == 1 && Code == 1 && Ran == 1 && Attached == 1, "y luego corre: %d %ld", Good, Ran);

    Attached = 0;
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, NULL, SKIP_ATTACH, 0, 0, 0, NULL);
    Code = Status == 0 ? Finish(Thread) : 0;
    check(Code == 1 && Attached == 0, "sin avisar a nadie: %08lx %ld", Status, Attached);

    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, NULL, HIDDEN | SUSPENDED, 0, 0, 0, NULL);
    Hidden = 0;
    if (Status == 0) Status = QueryThread(Thread, 17, &Hidden, sizeof(Hidden), NULL);
    check(Status == 0 && Hidden == 1, "oculto al depurador: %08lx %u", Status, Hidden);
    ResumeThread(Thread);
    check(Finish(Thread) == 1, "el oculto tambien corre");

    Thread = NULL;
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, NULL, 0x80000000, 0, 0, 0, NULL);
    check(Status == (NTSTATUS)0xC000000D && !Thread, "banderas desconocidas: %08lx", Status);
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, (HANDLE)0x7654, Routine, NULL, 0, 0, 0, 0, NULL);
    check(Status == (NTSTATUS)0xC0000008 && !Thread, "proceso que no existe: %08lx", Status);
    Zero = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, GetCurrentProcessId());
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, Zero, Routine, NULL, 0, 0, 0, 0, NULL);
    check(Status == (NTSTATUS)0xC0000022 && !Thread, "proceso sin permiso: %08lx", Status);
    CloseHandle(Zero);
    Zero = OpenProcess(PROCESS_CREATE_THREAD, FALSE, GetCurrentProcessId());
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, Zero, Routine, NULL, 0, 0, 0, 0, NULL);
    check(Status == 0 && Finish(Thread) == 1, "basta con poder crear hilos: %08lx", Status);
    CloseHandle(Zero);
    Thread = NULL;
    List.TotalLength = FIELD_OFFSET(ATTRIBUTE_LIST, Attributes[1]);
    List.Attributes[0] = (ATTRIBUTE){ ATTRIBUTE_PARENT, sizeof(HANDLE), (ULONG_PTR)GetCurrentProcess(), NULL };
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, NULL, 0, 0, 0, 0, &List);
    check(Status == (NTSTATUS)0xC000000D && !Thread, "atributo de procesos: %08lx", Status);
    List.TotalLength = 3;
    Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, NULL, 0, 0, 0, 0, &List);
    check(Status < 0 && !Thread, "lista mal hecha: %08lx", Status);

    /* La pila se va con el hilo */
    GlobalMemoryStatusEx(&Before);
    for (i = Good = 0; i < 400; i++)
    {
        Status = CreateEx(&Thread, THREAD_ALL_ACCESS, NULL, GetCurrentProcess(), Routine, (void *)(ULONG_PTR)i, 0, 0, 0, 0x100000, NULL);
        if (Status == 0 && Finish(Thread) == (DWORD)i + 1) Good++;
    }
    GlobalMemoryStatusEx(&After);
    check(Good == 400, "400 hilos seguidos: %d", Good);
    check(Before.ullAvailVirtual - After.ullAvailVirtual < 0x1000000 || After.ullAvailVirtual > Before.ullAvailVirtual,
          "no quedan pilas: %I64d KB", (LONGLONG)(Before.ullAvailVirtual - After.ullAvailVirtual) / 1024);

    GetModuleFileNameA(NULL, Self, sizeof(Self));
    Remote(Self);
    if (argc > 1) Remote(argv[1]);

Done:
    printf("NtCreateThreadEx: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures;
}
