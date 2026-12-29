/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Registry change notifications (RegNotifyChangeKeyValue and NtNotifyChangeKey)
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o notify64.exe notify.c -lntdll (and i686 for x86)
 */

#include <windows.h>
#include <winternl.h>
#include <stdio.h>

static unsigned Tests, Failures;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

#ifndef REG_NOTIFY_THREAD_AGNOSTIC
#define REG_NOTIFY_THREAD_AGNOSTIC 0x10000000
#endif
#define NOTIFY_CLEANUP  0x0000010B
#define NOTIFY_ENUM_DIR 0x0000010C
#define ROOT "Software\\NT6Notify"

typedef VOID (NTAPI *APC)(PVOID, PIO_STATUS_BLOCK, ULONG);
NTSTATUS NTAPI NtNotifyChangeKey(HANDLE, HANDLE, APC, PVOID, PIO_STATUS_BLOCK, ULONG, BOOLEAN, PVOID, ULONG, BOOLEAN);
NTSTATUS NTAPI NtNotifyChangeMultipleKeys(HANDLE, ULONG, OBJECT_ATTRIBUTES *, HANDLE, APC, PVOID, PIO_STATUS_BLOCK, ULONG, BOOLEAN, PVOID, ULONG, BOOLEAN);

static HANDLE Event;

static BOOL Signaled(DWORD Milliseconds) { return WaitForSingleObject(Event, Milliseconds) == WAIT_OBJECT_0; }

static HKEY Open(const char *Name)
{
    HKEY Key = NULL;
    LONG Error = RegCreateKeyExA(HKEY_CURRENT_USER, Name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, NULL);

    if (Error) printf("RegCreateKeyEx %s: %ld\n", Name, Error);
    return Key;
}

static void Write(const char *Name, DWORD Value)
{
    HKEY Key = Open(Name);

    RegSetValueExA(Key, "Valor", 0, REG_DWORD, (BYTE *)&Value, sizeof(Value));
    RegCloseKey(Key);
}

static LONG Watch(HKEY Key, BOOL Tree, DWORD Filter)
{
    return RegNotifyChangeKeyValue(Key, Tree, Filter, Event, TRUE);
}

/* What is told and what is not, for each filter */
static void Filters(void)
{
    BYTE Descriptor[1024];
    DWORD Size = sizeof(Descriptor);
    HKEY Key = Open(ROOT), Other;
    LONG Error;

    Error = Watch(Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET);
    ok(!Error, "RegNotifyChangeKeyValue: %ld\n", Error);
    if (Error) { RegCloseKey(Key); return; }
    ok(!Signaled(100), "avisa sin cambios\n");
    Write(ROOT "\\Hijo", 1);
    ok(!Signaled(100), "avisa de un valor de una subclave\n");
    Write(ROOT, 1);
    ok(Signaled(1000), "no avisa de un valor\n");
    RegCloseKey(Key);

    Key = Open(ROOT);
    ResetEvent(Event);
    Watch(Key, TRUE, REG_NOTIFY_CHANGE_LAST_SET);
    Write(ROOT "\\Hijo\\Nieto", 1);
    ok(Signaled(1000), "no avisa de un valor del arbol\n");
    RegCloseKey(Key);

    Key = Open(ROOT);
    Watch(Key, FALSE, REG_NOTIFY_CHANGE_NAME);
    Write(ROOT, 2);
    ok(!Signaled(100), "avisa de un valor a quien solo mira nombres\n");
    RegCloseKey(Open(ROOT "\\Hijo\\Nieto2"));
    ok(!Signaled(100), "avisa de una subclave de otra clave\n");
    RegCloseKey(Open(ROOT "\\Hijo2"));
    ok(Signaled(1000), "no avisa de una subclave nueva\n");
    Watch(Key, FALSE, REG_NOTIFY_CHANGE_NAME);
    RegDeleteKeyA(HKEY_CURRENT_USER, ROOT "\\Hijo2");
    ok(Signaled(1000), "no avisa de una subclave borrada\n");
    RegCloseKey(Key);

    Key = Open(ROOT);
    ResetEvent(Event);
    Watch(Key, FALSE, REG_NOTIFY_CHANGE_SECURITY);
    Other = Open(ROOT);
    Error = RegGetKeySecurity(Other, DACL_SECURITY_INFORMATION, Descriptor, &Size);
    if (!Error) Error = RegSetKeySecurity(Other, DACL_SECURITY_INFORMATION, Descriptor);
    ok(Error || Signaled(1000), "no avisa de la seguridad\n");
    RegCloseKey(Other);
    RegCloseKey(Key);
}

/* A handle remembers what changes between two calls */
static void Pending(void)
{
    HKEY Key = Open(ROOT);

    ResetEvent(Event);
    Watch(Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET);
    Write(ROOT, 3);
    ok(Signaled(1000), "primer aviso\n");
    ok(!Watch(Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET) && !Signaled(100), "avisa dos veces del mismo cambio\n");
    Write(ROOT, 4);
    ok(Signaled(1000), "segundo aviso\n");
    Write(ROOT, 5);
    ok(!Watch(Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET) && Signaled(1000), "pierde el cambio entre dos llamadas\n");
    RegCloseKey(Key);
}

/* The watch ends with its key and with its handle */
static void Ends(void)
{
    HKEY Key = Open(ROOT "\\Fin"), Many[12];
    HANDLE Events[12];
    int i, n = 0;

    ResetEvent(Event);
    ok(!Watch(Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET) && !Signaled(100), "avisa sin cambios\n");
    RegCloseKey(Key);
    ok(Signaled(1000), "cerrar la clave no termina el aviso\n");

    /* More handles than the control block keeps apart from its list */
    for (i = 0; i < 12; i++)
    {
        Many[i] = Open(ROOT "\\Fin");
        Events[i] = CreateEventA(NULL, FALSE, FALSE, NULL);
        RegNotifyChangeKeyValue(Many[i], FALSE, REG_NOTIFY_CHANGE_LAST_SET, Events[i], TRUE);
    }
    RegDeleteKeyA(HKEY_CURRENT_USER, ROOT "\\Fin");
    for (i = 0; i < 12; i++)
    {
        if (WaitForSingleObject(Events[i], 1000) == WAIT_OBJECT_0) n++;
        ok(RegNotifyChangeKeyValue(Many[i], FALSE, REG_NOTIFY_CHANGE_LAST_SET, Events[i], TRUE) == ERROR_KEY_DELETED, "vigila una clave borrada\n");
        RegCloseKey(Many[i]);
        CloseHandle(Events[i]);
    }
    ok(n == 12, "borrar la clave termina %d de 12 avisos\n", n);
}

static DWORD Agnostic;

static DWORD WINAPI Leaver(void *Key)
{
    return Watch(Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET | Agnostic);
}

static volatile LONG Returned;

static DWORD WINAPI Waiter(void *Parameter)
{
    HKEY Key = Open(ROOT);
    LONG Error = RegNotifyChangeKeyValue(Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET, NULL, FALSE);

    Returned = 1;
    RegCloseKey(Key);
    return Error;
}

/* The answer belongs to the thread that asked */
static void Threads(void)
{
    HKEY Key = Open(ROOT);
    HANDLE Thread;
    DWORD Code;

    ResetEvent(Event);
    Thread = CreateThread(NULL, 0, Leaver, Key, 0, NULL);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    ok(Signaled(1000), "el hilo acaba y su aviso no\n");
    RegCloseKey(Key);

    Key = Open(ROOT);
    Agnostic = REG_NOTIFY_THREAD_AGNOSTIC;
    Thread = CreateThread(NULL, 0, Leaver, Key, 0, NULL);
    WaitForSingleObject(Thread, INFINITE);
    GetExitCodeThread(Thread, &Code);
    CloseHandle(Thread);
    ok(!Code, "REG_NOTIFY_THREAD_AGNOSTIC: %lu\n", Code);
    if (!Code)
    {
        ok(!Signaled(200), "REG_NOTIFY_THREAD_AGNOSTIC acaba con el hilo\n");
        Write(ROOT, 6);
        ok(Signaled(1000), "REG_NOTIFY_THREAD_AGNOSTIC no avisa\n");
    }
    RegCloseKey(Key);

    Thread = CreateThread(NULL, 0, Waiter, NULL, 0, NULL);
    Sleep(300);
    ok(!Returned, "la llamada sincrona no espera\n");
    Write(ROOT, 7);
    ok(WaitForSingleObject(Thread, 2000) == WAIT_OBJECT_0, "la llamada sincrona no vuelve\n");
    GetExitCodeThread(Thread, &Code);
    ok(!Code, "la llamada sincrona: %lu\n", Code);
    CloseHandle(Thread);

    Thread = CreateThread(NULL, 0, Waiter, NULL, 0, NULL);
    Sleep(300);
    TerminateThread(Thread, 77);
    ok(WaitForSingleObject(Thread, 2000) == WAIT_OBJECT_0, "no se puede acabar con un hilo que espera\n");
    CloseHandle(Thread);
    Write(ROOT, 8);
}

static struct { PVOID Context; IO_STATUS_BLOCK *Block; LONG Status; int Calls; } Got;

static VOID NTAPI Routine(PVOID Context, PIO_STATUS_BLOCK Block, ULONG Reserved)
{
    Got.Context = Context;
    Got.Block = Block;
    Got.Status = Block->Status;
    Got.Calls++;
}

static void Native(void)
{
    struct { IO_STATUS_BLOCK Block; DWORD Guard[2]; } Io;
    OBJECT_ATTRIBUTES Attributes;
    UNICODE_STRING Name;
    HKEY Key = Open(ROOT), Machine;
    NTSTATUS Status;

    memset(&Io, 0x5A, sizeof(Io));
    ResetEvent(Event);
    Status = NtNotifyChangeKey(Key, Event, NULL, NULL, &Io.Block, REG_NOTIFY_CHANGE_LAST_SET, FALSE, NULL, 0, TRUE);
    ok(Status == STATUS_PENDING, "NtNotifyChangeKey: %#lx\n", (long)Status);
    Write(ROOT, 9);
    ok(Signaled(1000) && Io.Block.Status == NOTIFY_ENUM_DIR && !Io.Block.Information, "estado %#lx, %#lx\n", (long)Io.Block.Status, (long)Io.Block.Information);
    ok(Io.Guard[0] == 0x5A5A5A5A && Io.Guard[1] == 0x5A5A5A5A, "escribe fuera del IO_STATUS_BLOCK\n");

    memset(&Io, 0x5A, sizeof(Io));
    Status = NtNotifyChangeKey(Key, NULL, Routine, (PVOID)0x1234, &Io.Block, REG_NOTIFY_CHANGE_LAST_SET, FALSE, NULL, 0, TRUE);
    ok(Status == STATUS_PENDING, "con APC: %#lx\n", (long)Status);
    ok(SleepEx(50, TRUE) == 0 && !Got.Calls, "la APC llega sin cambios\n");
    Write(ROOT, 10);
    ok(SleepEx(1000, TRUE) == WAIT_IO_COMPLETION, "la APC no llega\n");
    ok(Got.Calls == 1 && Got.Context == (PVOID)0x1234 && Got.Block == &Io.Block && Got.Status == NOTIFY_ENUM_DIR,
       "APC: %d veces, contexto %p, estado %#lx\n", Got.Calls, Got.Context, Got.Status);
    ok(Io.Guard[0] == 0x5A5A5A5A && Io.Guard[1] == 0x5A5A5A5A, "escribe fuera del IO_STATUS_BLOCK\n");

    Status = NtNotifyChangeKey(Key, Event, NULL, NULL, &Io.Block, 0x100, FALSE, NULL, 0, TRUE);
    ok(Status == STATUS_INVALID_PARAMETER, "filtro no valido: %#lx\n", (long)Status);

    /* The way HKEY_CLASSES_ROOT watches its two halves */
    RegCreateKeyExA(HKEY_LOCAL_MACHINE, ROOT, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Machine, NULL);
    RtlInitUnicodeString(&Name, L"\\Registry\\Machine\\Software\\NT6Notify");
    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    ResetEvent(Event);
    Status = NtNotifyChangeMultipleKeys(Key, 1, &Attributes, Event, NULL, NULL, &Io.Block, REG_NOTIFY_CHANGE_LAST_SET, FALSE, NULL, 0, TRUE);
    ok(Status == STATUS_PENDING, "NtNotifyChangeMultipleKeys: %#lx\n", (long)Status);
    ok(!Signaled(100), "avisa sin cambios\n");
    RegSetValueExA(Machine, "Valor", 0, REG_SZ, (BYTE *)"a", 2);
    ok(Signaled(1000), "la segunda clave no avisa\n");
    ResetEvent(Event);
    NtNotifyChangeMultipleKeys(Key, 1, &Attributes, Event, NULL, NULL, &Io.Block, REG_NOTIFY_CHANGE_LAST_SET, FALSE, NULL, 0, TRUE);
    Write(ROOT, 11);
    ok(Signaled(1000), "la primera clave no avisa\n");
    RegCloseKey(Machine);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, ROOT);
    RegCloseKey(Key);
}

static volatile LONG Stop, Rounds, Lost;

/* Every write after the call has to wake the event up */
static DWORD WINAPI Racer(void *Parameter)
{
    char Name[64];
    HANDLE Changed = CreateEventA(NULL, FALSE, FALSE, NULL), Ready = CreateEventA(NULL, FALSE, FALSE, NULL);
    HKEY Key, Writer;
    DWORD i = 0;

    sprintf(Name, ROOT "\\Carrera%d", (int)(INT_PTR)Parameter & 1);
    Writer = Open(Name);
    while (!Stop)
    {
        Key = Open(Name);
        RegNotifyChangeKeyValue(Key, TRUE, REG_NOTIFY_CHANGE_LAST_SET, Changed, TRUE);
        i++;
        RegSetValueExA(Writer, "Valor", 0, REG_DWORD, (BYTE *)&i, sizeof(i));
        if (WaitForSingleObject(Changed, 5000)) InterlockedIncrement(&Lost);
        /* The two threads of a key write at once: the second call answers at once or waits for the next write */
        RegNotifyChangeKeyValue(Key, TRUE, REG_NOTIFY_CHANGE_LAST_SET, Changed, TRUE);
        i++;
        RegSetValueExA(Writer, "Valor", 0, REG_DWORD, (BYTE *)&i, sizeof(i));
        if (WaitForSingleObject(Changed, 5000)) InterlockedIncrement(&Lost);
        if (i & 4) RegNotifyChangeKeyValue(Key, TRUE, REG_NOTIFY_CHANGE_LAST_SET, Changed, TRUE);
        RegCloseKey(Key);
        if (i & 4) WaitForSingleObject(Changed, 5000);
        InterlockedIncrement(&Rounds);
    }
    RegCloseKey(Writer);
    CloseHandle(Changed);
    CloseHandle(Ready);
    return 0;
}

int main(void)
{
    HANDLE Pool[4];
    int i;

    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    Event = CreateEventA(NULL, FALSE, FALSE, NULL);
    Filters();
    if (Failures && Tests == 1) goto End;
    Pending();
    Ends();
    Threads();
    Native();

    for (i = 0; i < 4; i++) Pool[i] = CreateThread(NULL, 0, Racer, (void *)(INT_PTR)i, 0, NULL);
    Sleep(4000);
    Stop = 1;
    WaitForMultipleObjects(4, Pool, TRUE, INFINITE);
    ok(!Lost, "%ld avisos perdidos en %ld vueltas\n", Lost, Rounds);
    printf("  %ld vueltas en 4 hilos\n", Rounds);

    RegDeleteKeyA(HKEY_CURRENT_USER, ROOT "\\Carrera0");
    RegDeleteKeyA(HKEY_CURRENT_USER, ROOT "\\Carrera1");
    RegDeleteKeyA(HKEY_CURRENT_USER, ROOT "\\Hijo\\Nieto2");
    RegDeleteKeyA(HKEY_CURRENT_USER, ROOT "\\Hijo\\Nieto");
    RegDeleteKeyA(HKEY_CURRENT_USER, ROOT "\\Hijo");
    RegDeleteKeyA(HKEY_CURRENT_USER, ROOT);
End:
    printf("avisos del registro: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
