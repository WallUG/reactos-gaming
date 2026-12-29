/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     What games and launchers ask of the sockets, on the loopback
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o sock64.exe sock.c -lws2_32 -lmswsock -liphlpapi (and i686 for x86)
 *
 * sock.exe [name]    also resolves the name
 */

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <iphlpapi.h>
#include <windows.h>
#include <winternl.h>
#include <stdio.h>

#define SECONDS 6
#define THREADS 4

static unsigned Tests, Failures;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

/* What is under winsock, which some libraries (wepoll, libuv, mio) use directly */
#define IOCTL_AFD_POLL 0x00012024
#define AFD_POLL_RECEIVE 0x0001
#define AFD_POLL_LOCAL_CLOSE 0x0020
#ifndef SIO_BASE_HANDLE
#define SIO_BASE_HANDLE 0x48000022
#endif

typedef struct
{
    HANDLE Handle;
    ULONG Events;
    NTSTATUS Status;
} POLL_HANDLE;

typedef struct
{
    LARGE_INTEGER Timeout;
    ULONG Count;
    ULONG Exclusive;
    POLL_HANDLE Handles[1];
} POLL_INFO;

static NTSTATUS (NTAPI *pNtDeviceIoControlFile)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, ULONG,
                                                PVOID, ULONG, PVOID, ULONG);
static NTSTATUS (NTAPI *pNtCreateFile)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
                                       ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);

static SOCKET Listener(struct sockaddr_in *Address)
{
    SOCKET Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int Length = sizeof(*Address);

    memset(Address, 0, sizeof(*Address));
    Address->sin_family = AF_INET;
    Address->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok(!bind(Socket, (struct sockaddr *)Address, sizeof(*Address)), "bind: %d\n", WSAGetLastError());
    ok(!listen(Socket, 8), "listen: %d\n", WSAGetLastError());
    ok(!getsockname(Socket, (struct sockaddr *)Address, &Length) && Address->sin_port, "getsockname: %d\n", WSAGetLastError());
    return Socket;
}

static int Wait(SOCKET Socket, int Write, int Milliseconds)
{
    struct timeval Time = { Milliseconds / 1000, Milliseconds % 1000 * 1000 };
    fd_set Set;

    FD_ZERO(&Set);
    FD_SET(Socket, &Set);
    return select(0, Write ? NULL : &Set, Write ? &Set : NULL, NULL, &Time);
}

static void Classic(void)
{
    struct sockaddr_in Address, Peer;
    SOCKET Listen = Listener(&Address), Client, Server;
    WSANETWORKEVENTS Events;
    int Result, Length = sizeof(Peer);
    char Data[32] = "";
    DWORD Start, Time;
    u_long One = 1;
    HANDLE Event;

    Client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    ok(!ioctlsocket(Client, FIONBIO, &One), "FIONBIO: %d\n", WSAGetLastError());
    Result = connect(Client, (struct sockaddr *)&Address, sizeof(Address));
    ok(!Result || WSAGetLastError() == WSAEWOULDBLOCK, "connect: %d\n", WSAGetLastError());
    ok((Result = Wait(Listen, 0, 3000)) == 1, "select para accept: %d (%d)\n", Result, WSAGetLastError());
    Server = accept(Listen, (struct sockaddr *)&Peer, &Length);
    ok(Server != INVALID_SOCKET, "accept: %d\n", WSAGetLastError());
    ok(Length == sizeof(Peer) && Peer.sin_addr.s_addr == htonl(INADDR_LOOPBACK), "direccion de accept\n");
    ok((Result = Wait(Client, 1, 3000)) == 1, "select para connect: %d (%d)\n", Result, WSAGetLastError());

    Start = GetTickCount();
    Result = Wait(Client, 0, 200);
    Time = GetTickCount() - Start;
    ok(Result == 0 && Time >= 150 && Time < 1500, "select sin datos: %d en %lu ms\n", Result, Time);
    Result = recv(Client, Data, sizeof(Data), 0);
    ok(Result == -1 && WSAGetLastError() == WSAEWOULDBLOCK, "recv sin datos: %d (%d)\n", Result, WSAGetLastError());

    ok(send(Server, "hola", 4, 0) == 4, "send: %d\n", WSAGetLastError());
    ok((Result = Wait(Client, 0, 3000)) == 1, "select con datos: %d (%d)\n", Result, WSAGetLastError());
    ok(recv(Client, Data, sizeof(Data), 0) == 4 && !memcmp(Data, "hola", 4), "recv: %d\n", WSAGetLastError());

    Event = WSACreateEvent();
    ok(!WSAEventSelect(Client, Event, FD_READ | FD_CLOSE), "WSAEventSelect: %d\n", WSAGetLastError());
    ok(WaitForSingleObject(Event, 100) == WAIT_TIMEOUT, "evento sin datos\n");
    send(Server, "otra", 4, 0);
    ok(WaitForSingleObject(Event, 3000) == WAIT_OBJECT_0, "evento con datos\n");
    memset(&Events, 0xcc, sizeof(Events));
    ok(!WSAEnumNetworkEvents(Client, Event, &Events), "WSAEnumNetworkEvents: %d\n", WSAGetLastError());
    ok(Events.lNetworkEvents == FD_READ && !Events.iErrorCode[FD_READ_BIT], "sucesos %lx error %d\n",
       Events.lNetworkEvents, Events.iErrorCode[FD_READ_BIT]);
    ok(WaitForSingleObject(Event, 0) == WAIT_TIMEOUT, "el evento sigue puesto\n");
    ok(recv(Client, Data, sizeof(Data), 0) == 4 && !memcmp(Data, "otra", 4), "recv: %d\n", WSAGetLastError());
    closesocket(Server);
    ok(WaitForSingleObject(Event, 3000) == WAIT_OBJECT_0, "evento al cerrar\n");
    ok(!WSAEnumNetworkEvents(Client, Event, &Events) && Events.lNetworkEvents == FD_CLOSE, "sucesos al cerrar %lx\n",
       Events.lNetworkEvents);

    closesocket(Client);
    closesocket(Listen);
    CloseHandle(Event);
}

/* Overlapped with a completion port: what Chrome and Steam do */
static void Overlapped(void)
{
    static GUID AcceptGuid = WSAID_ACCEPTEX, ConnectGuid = WSAID_CONNECTEX;
    struct sockaddr_in Address, Any = { AF_INET };
    SOCKET Listen = Listener(&Address), Client, Server;
    OVERLAPPED Accept = { 0 }, Connect = { 0 }, Receive = { 0 }, Send = { 0 }, *Done;
    char Output[128], First[5] = "", Second[16] = "";
    WSABUF Buffers[2], Out[2] = { { 4, "Reac" }, { 7, "tOS NT6" } };
    HANDLE Port = CreateIoCompletionPort((HANDLE)Listen, NULL, 1, 0);
    struct sockaddr *Local, *Remote;
    int LocalLength, RemoteLength, i, Seen = 0;
    DWORD Bytes, Flags = 0;
    LPFN_ACCEPTEX AcceptEx_;
    LPFN_CONNECTEX ConnectEx_;
    ULONG_PTR Key;
    BOOL Result;

    ok(Port != NULL, "puerto de finalizacion: %lu\n", GetLastError());
    ok(!WSAIoctl(Listen, SIO_GET_EXTENSION_FUNCTION_POINTER, &AcceptGuid, sizeof(AcceptGuid), &AcceptEx_,
                 sizeof(AcceptEx_), &Bytes, NULL, NULL), "AcceptEx no esta: %d\n", WSAGetLastError());
    Server = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
    Client = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
    ok(!WSAIoctl(Client, SIO_GET_EXTENSION_FUNCTION_POINTER, &ConnectGuid, sizeof(ConnectGuid), &ConnectEx_,
                 sizeof(ConnectEx_), &Bytes, NULL, NULL), "ConnectEx no esta: %d\n", WSAGetLastError());
    Result = AcceptEx_(Listen, Server, Output, 0, sizeof(struct sockaddr_in) + 16, sizeof(struct sockaddr_in) + 16,
                       &Bytes, &Accept);
    ok(Result || WSAGetLastError() == ERROR_IO_PENDING, "AcceptEx: %d\n", WSAGetLastError());

    bind(Client, (struct sockaddr *)&Any, sizeof(Any));
    ok(CreateIoCompletionPort((HANDLE)Client, Port, 2, 0) == Port, "puerto del cliente\n");
    Result = ConnectEx_(Client, (struct sockaddr *)&Address, sizeof(Address), NULL, 0, NULL, &Connect);
    ok(Result || WSAGetLastError() == ERROR_IO_PENDING, "ConnectEx: %d\n", WSAGetLastError());
    for (i = 0; i < 2; i++)
    {
        Done = NULL;
        Result = GetQueuedCompletionStatus(Port, &Bytes, &Key, &Done, 3000);
        ok(Result && ((Done == &Accept && Key == 1) || (Done == &Connect && Key == 2)), "conexion %d: %d error %lu\n",
           i, Result, GetLastError());
        Seen |= Done == &Accept ? 1 : Done == &Connect ? 2 : 0;
    }
    ok(Seen == 3, "terminan %x\n", Seen);
    if (Seen != 3) return;

    ok(!setsockopt(Server, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT, (char *)&Listen, sizeof(Listen)),
       "SO_UPDATE_ACCEPT_CONTEXT: %d\n", WSAGetLastError());
    ok(!setsockopt(Client, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, NULL, 0),
       "SO_UPDATE_CONNECT_CONTEXT: %d\n", WSAGetLastError());
    GetAcceptExSockaddrs(Output, 0, sizeof(struct sockaddr_in) + 16, sizeof(struct sockaddr_in) + 16,
                         &Local, &LocalLength, &Remote, &RemoteLength);
    ok(((struct sockaddr_in *)Local)->sin_port == Address.sin_port, "puerto local de AcceptEx: %u, no %u\n",
       ntohs(((struct sockaddr_in *)Local)->sin_port), ntohs(Address.sin_port));

    Buffers[0].buf = First;
    Buffers[0].len = sizeof(First);
    Buffers[1].buf = Second;
    Buffers[1].len = sizeof(Second);
    i = WSARecv(Client, Buffers, 2, &Bytes, &Flags, &Receive, NULL);
    ok(!i || WSAGetLastError() == ERROR_IO_PENDING, "WSARecv: %d\n", WSAGetLastError());
    Send.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    i = WSASend(Server, Out, 2, &Bytes, 0, &Send, NULL);
    ok(!i || WSAGetLastError() == ERROR_IO_PENDING, "WSASend: %d\n", WSAGetLastError());
    ok(WSAGetOverlappedResult(Server, &Send, &Bytes, TRUE, &Flags) && Bytes == 11, "WSASend manda %lu\n", Bytes);
    Done = NULL;
    Result = GetQueuedCompletionStatus(Port, &Bytes, &Key, &Done, 3000);
    ok(Result && Done == &Receive && Bytes == 11, "WSARecv termina: %d, %lu bytes, error %lu\n", Result, Bytes, GetLastError());
    ok(!memcmp(First, "React", 5) && !memcmp(Second, "OS NT6", 6), "WSARecv trae otra cosa\n");

    closesocket(Server);
    closesocket(Client);
    closesocket(Listen);
    CloseHandle(Send.hEvent);
    CloseHandle(Port);
}

static void Direct(void)
{
    static WCHAR Name[] = L"\\Device\\Afd\\Prueba";
    UNICODE_STRING String = { sizeof(Name) - sizeof(WCHAR), sizeof(Name), Name };
    OBJECT_ATTRIBUTES Attributes;
    struct sockaddr_in Address = { AF_INET };
    SOCKET Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), Base = INVALID_SOCKET;
    int Length = sizeof(Address);
    IO_STATUS_BLOCK Status = { { 0 } };
    HANDLE Afd = NULL, Event = CreateEventW(NULL, FALSE, FALSE, NULL);
    POLL_INFO Poll;
    NTSTATUS Result;
    DWORD Bytes;

    InitializeObjectAttributes(&Attributes, &String, 0, NULL, NULL);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(Socket, (struct sockaddr *)&Address, sizeof(Address));
    getsockname(Socket, (struct sockaddr *)&Address, &Length);
    ok(!WSAIoctl(Socket, SIO_BASE_HANDLE, NULL, 0, &Base, sizeof(Base), &Bytes, NULL, NULL) && Base == Socket,
       "SIO_BASE_HANDLE: %d\n", WSAGetLastError());
    Result = pNtCreateFile(&Afd, SYNCHRONIZE, &Attributes, &Status, NULL, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           FILE_OPEN, 0, NULL, 0);
    ok(!Result, "abrir AFD: %lx\n", Result);
    if (Result) return;

    memset(&Poll, 0, sizeof(Poll));
    Poll.Timeout.QuadPart = -1000000;
    Poll.Count = 1;
    Poll.Handles[0].Handle = (HANDLE)Socket;
    Poll.Handles[0].Events = AFD_POLL_RECEIVE | AFD_POLL_LOCAL_CLOSE;
    Result = pNtDeviceIoControlFile(Afd, Event, NULL, NULL, &Status, IOCTL_AFD_POLL, &Poll, sizeof(Poll), &Poll, sizeof(Poll));
    ok(Result == STATUS_PENDING, "sondeo: %lx\n", Result);
    ok(WaitForSingleObject(Event, 3000) == WAIT_OBJECT_0 && Status.Status == STATUS_TIMEOUT, "sondeo vencido: %lx\n", Status.Status);

    sendto(Socket, "eco", 3, 0, (struct sockaddr *)&Address, sizeof(Address));
    Poll.Timeout.QuadPart = -30000000;
    Poll.Count = 1;
    Poll.Handles[0].Handle = (HANDLE)Socket;
    Poll.Handles[0].Events = AFD_POLL_RECEIVE | AFD_POLL_LOCAL_CLOSE;
    Result = pNtDeviceIoControlFile(Afd, Event, NULL, NULL, &Status, IOCTL_AFD_POLL, &Poll, sizeof(Poll), &Poll, sizeof(Poll));
    if (Result == STATUS_PENDING) WaitForSingleObject(Event, 3000);
    ok(!Status.Status && Poll.Count == 1 && Poll.Handles[0].Events == AFD_POLL_RECEIVE &&
       Poll.Handles[0].Handle == (HANDLE)Socket, "sondeo con datos: %lx, %lu, %lx\n", Status.Status, Poll.Count, Poll.Handles[0].Events);

    Poll.Timeout.QuadPart = -30000000;
    Poll.Handles[0].Events = AFD_POLL_LOCAL_CLOSE;
    ResetEvent(Event);
    Result = pNtDeviceIoControlFile(Afd, Event, NULL, NULL, &Status, IOCTL_AFD_POLL, &Poll, sizeof(Poll), &Poll, sizeof(Poll));
    ok(Result == STATUS_PENDING, "sondeo del cierre: %lx\n", Result);
    closesocket(Socket);
    ok(WaitForSingleObject(Event, 2000) == WAIT_OBJECT_0 && !Status.Status && Poll.Handles[0].Events == AFD_POLL_LOCAL_CLOSE,
       "sondeo de un socket que se cierra: %lx, %lx\n", Status.Status, Poll.Handles[0].Events);
    CloseHandle(Afd);
    CloseHandle(Event);
}

static void Information(const char *Name)
{
    static BYTE Buffer[65536];
    IP_ADAPTER_INFO *Adapter = (IP_ADAPTER_INFO *)Buffer;
    IP_ADAPTER_ADDRESSES *Addresses = (IP_ADAPTER_ADDRESSES *)Buffer;
    FIXED_INFO *Fixed = (FIXED_INFO *)Buffer;
    MIB_TCPTABLE *Table = (MIB_TCPTABLE *)Buffer;
    MIB_IPFORWARDROW Route;
    struct addrinfo Hints = { 0 }, *Info = NULL;
    ULONG Size = sizeof(Buffer);
    DWORD Result, Best = 0;
    char Host[256] = "";
    struct sockaddr_in Address;
    SOCKET Listen = Listener(&Address);

    Result = GetAdaptersInfo(Adapter, &Size);
    ok(!Result && Adapter->AddressLength == 6 && strcmp(Adapter->IpAddressList.IpAddress.String, "0.0.0.0"),
       "GetAdaptersInfo: %lu\n", Result);
    if (!Result) printf("  adaptador %s, %s, puerta %s\n", Adapter->Description, Adapter->IpAddressList.IpAddress.String,
                        Adapter->GatewayList.IpAddress.String);
    Size = sizeof(Buffer);
    Result = GetAdaptersAddresses(AF_UNSPEC, 0, NULL, Addresses, &Size);
    ok(!Result && Addresses->FirstUnicastAddress, "GetAdaptersAddresses: %lu\n", Result);
    Size = sizeof(Buffer);
    Result = GetNetworkParams(Fixed, &Size);
    ok(!Result && Fixed->DnsServerList.IpAddress.String[0], "GetNetworkParams: %lu\n", Result);
    if (!Result) printf("  servidor de nombres %s\n", Fixed->DnsServerList.IpAddress.String);
    Size = sizeof(Buffer);
    Result = GetTcpTable(Table, &Size, FALSE);
    ok(!Result && Table->dwNumEntries, "GetTcpTable: %lu, %lu conexiones\n", Result, Table->dwNumEntries);
    closesocket(Listen);
    Result = GetBestInterface(inet_addr("8.8.8.8"), &Best);
    ok(!Result && Best, "GetBestInterface: %lu\n", Result);
    Result = GetBestRoute(inet_addr("8.8.8.8"), 0, &Route);
    ok(!Result && Route.dwForwardNextHop, "GetBestRoute: %lu\n", Result);

    ok(!gethostname(Host, sizeof(Host)) && Host[0], "gethostname: %d\n", WSAGetLastError());
    Hints.ai_family = AF_INET;
    Hints.ai_socktype = SOCK_STREAM;
    Result = getaddrinfo("localhost", "80", &Hints, &Info);
    ok(!Result && Info && ((struct sockaddr_in *)Info->ai_addr)->sin_addr.s_addr == htonl(INADDR_LOOPBACK),
       "getaddrinfo(localhost): %lu\n", Result);
    if (Name)
    {
        Info = NULL;
        Result = getaddrinfo(Name, "80", &Hints, &Info);
        ok(!Result && Info, "getaddrinfo(%s): %lu\n", Name, Result);
        if (!Result) printf("  %s es %s\n", Name, inet_ntoa(((struct sockaddr_in *)Info->ai_addr)->sin_addr));
    }
}

/* Polls that expire while data arrives from another processor */
static volatile LONG Rounds, Late, Bad;

static DWORD WINAPI Races(void *Parameter)
{
    struct sockaddr_in Address = { AF_INET };
    SOCKET In = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), Out = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int Length = sizeof(Address), i = 0, Result;
    DWORD Start = GetTickCount();
    char Data[64];

    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(In, (struct sockaddr *)&Address, sizeof(Address));
    getsockname(In, (struct sockaddr *)&Address, &Length);
    while (GetTickCount() - Start < SECONDS * 1000)
    {
        if (i++ & 1) sendto(Out, "x", 1, 0, (struct sockaddr *)&Address, sizeof(Address));
        Result = Wait(In, 0, i % 7);
        if (Result == 1)
        {
            if (recvfrom(In, Data, sizeof(Data), 0, NULL, NULL) != 1) InterlockedIncrement(&Bad);
        }
        else if (Result < 0) InterlockedIncrement(&Bad);
        else if (!(i & 1) && Wait(In, 0, 2000) != 1) InterlockedIncrement(&Late);
        else if (!(i & 1)) recvfrom(In, Data, sizeof(Data), 0, NULL, NULL);
        InterlockedIncrement(&Rounds);
    }
    closesocket(In);
    closesocket(Out);
    return 0;
}

int main(int argc, char **argv)
{
    HMODULE Ntdll = GetModuleHandleW(L"ntdll.dll");
    HANDLE Threads[THREADS];
    WSADATA Data;
    int i;

    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    pNtDeviceIoControlFile = (void *)GetProcAddress(Ntdll, "NtDeviceIoControlFile");
    pNtCreateFile = (void *)GetProcAddress(Ntdll, "NtCreateFile");
    WSAStartup(MAKEWORD(2, 2), &Data);
    Classic();
    Overlapped();
    Direct();
    Information(argc > 1 ? argv[1] : NULL);
    for (i = 0; i < THREADS; i++) Threads[i] = CreateThread(NULL, 0, Races, NULL, 0, NULL);
    ok(WaitForMultipleObjects(THREADS, Threads, TRUE, SECONDS * 5000) == WAIT_OBJECT_0, "un select no vuelve\n");
    printf("  %ld sondeos por segundo en %d hilos\n", Rounds / SECONDS, THREADS);
    ok(Rounds > 100 && !Late && !Bad, "%ld sondeos, %ld sin avisar, %ld con error (%d)\n", Rounds, Late, Bad, WSAGetLastError());
    printf("sockets: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
