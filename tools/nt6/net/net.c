/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Network under load from several threads at a time
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o net64.exe net.c -lws2_32 (and i686 for x86)
 *
 * net.exe [address] [port]    echo.py answers on the host
 *
 * With two processors a driver that relies on NDIS to serialize its calls can
 * believe that its queue is full when it is empty, and never sends again.
 */

#include <winsock2.h>
#include <windows.h>
#include <stdio.h>

#define THREADS 4
#define SECONDS 8
#define TCP_BYTES (8 * 1024 * 1024)

static unsigned Tests, Failures;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

static struct sockaddr_in Server;
static volatile LONG Answered, Lost, Corrupt, Received, Broken, Error;

static void Fill(unsigned char *Buffer, int Length, DWORD Seed)
{
    int i;

    for (i = 0; i < Length; i++) Buffer[i] = (unsigned char)((Seed = Seed * 1103515245 + 12345) >> 16);
}

/* One datagram at a time: whatever is lost is lost by the system or the driver */
static DWORD WINAPI Datagrams(void *Parameter)
{
    SOCKET Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    DWORD Start = GetTickCount(), n = (DWORD)(ULONG_PTR)Parameter << 24, Timeout = 500;
    static const int Sizes[] = { 32, 700, 1400, 64 };
    unsigned char Out[1400], In[1500];

    setsockopt(Socket, SOL_SOCKET, SO_RCVTIMEO, (char *)&Timeout, sizeof(Timeout));
    connect(Socket, (struct sockaddr *)&Server, sizeof(Server));
    while (GetTickCount() - Start < SECONDS * 1000)
    {
        int Length = Sizes[n & 3], Got;

        Fill(Out, Length, ++n);
        memcpy(Out, &n, sizeof(n));
        if (send(Socket, (char *)Out, Length, 0) != Length) 
        {
            Error = WSAGetLastError();
            InterlockedIncrement(&Lost);
            Sleep(10);
            continue;
        }
        /* An answer that is late belongs to a datagram that was counted already */
        do Got = recv(Socket, (char *)In, sizeof(In), 0);
        while (Got >= 4 && memcmp(In, &n, sizeof(n)));
        if (Got <= 0) { Error = WSAGetLastError(); InterlockedIncrement(&Lost); }
        else if (Got != Length || memcmp(In, Out, Got)) InterlockedIncrement(&Corrupt);
        else InterlockedIncrement(&Answered);
    }
    closesocket(Socket);
    return 0;
}

static DWORD WINAPI Sender(void *Parameter)
{
    SOCKET Socket = (SOCKET)Parameter;
    unsigned char Block[16384];
    int Sent = 0, Now;

    while (Sent < TCP_BYTES)
    {
        Fill(Block, sizeof(Block), Sent);
        Now = 0;
        while (Now < (int)sizeof(Block))
        {
            int Part = send(Socket, (char *)Block + Now, sizeof(Block) - Now, 0);
            if (Part <= 0) return 1;
            Now += Part;
        }
        Sent += sizeof(Block);
    }
    return 0;
}

static DWORD WINAPI Stream(void *Parameter)
{
    SOCKET Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    unsigned char Block[16384], In[16384];
    int Got = 0, Now, Part;
    DWORD Timeout = 10000;
    HANDLE Thread;

    if (connect(Socket, (struct sockaddr *)&Server, sizeof(Server)))
    {
        Error = WSAGetLastError();
        InterlockedIncrement(&Broken);
        return 1;
    }
    setsockopt(Socket, SOL_SOCKET, SO_RCVTIMEO, (char *)&Timeout, sizeof(Timeout));
    Thread = CreateThread(NULL, 0, Sender, (void *)Socket, 0, NULL);
    while (Got < TCP_BYTES)
    {
        for (Now = 0; Now < (int)sizeof(In); Now += Part)
            if ((Part = recv(Socket, (char *)In + Now, sizeof(In) - Now, 0)) <= 0) break;
        if (Now < (int)sizeof(In)) { Error = WSAGetLastError(); InterlockedIncrement(&Broken); break; }
        Fill(Block, sizeof(Block), Got);
        if (memcmp(Block, In, sizeof(In))) InterlockedIncrement(&Corrupt);
        Got += Now;
        InterlockedExchangeAdd(&Received, Now);
    }
    closesocket(Socket);
    WaitForSingleObject(Thread, 5000);
    return 0;
}

int main(int argc, char **argv)
{
    HANDLE Threads[THREADS];
    WSADATA Data;
    DWORD Start, Time;
    int i;

    WSAStartup(MAKEWORD(2, 2), &Data);
    Server.sin_family = AF_INET;
    Server.sin_addr.s_addr = inet_addr(argc > 1 ? argv[1] : "10.0.2.2");
    Server.sin_port = htons(argc > 2 ? atoi(argv[2]) : 5599);

    for (i = 0; i < THREADS; i++) Threads[i] = CreateThread(NULL, 0, Datagrams, (void *)(ULONG_PTR)(i + 1), 0, NULL);
    WaitForMultipleObjects(THREADS, Threads, TRUE, INFINITE);
    printf("  UDP: %ld ecos por segundo en %d hilos, %ld perdidos\n", Answered / SECONDS, THREADS, Lost);
    ok(Answered > 1000, "%ld ecos\n", Answered);
    ok(Lost <= Answered / 1000, "%ld perdidos de %ld (error %ld)\n", Lost, Answered + Lost, Error);
    ok(!Corrupt, "%ld con otro contenido\n", Corrupt);

    Corrupt = 0;
    Start = GetTickCount();
    for (i = 0; i < THREADS; i++) Threads[i] = CreateThread(NULL, 0, Stream, NULL, 0, NULL);
    WaitForMultipleObjects(THREADS, Threads, TRUE, INFINITE);
    Time = GetTickCount() - Start;
    printf("  TCP: %.1f MB/s de ida y vuelta en %d conexiones\n", Received / 1048.576 / (Time ? Time : 1), THREADS);
    ok(!Broken, "%ld conexiones cortadas (error %ld)\n", Broken, Error);
    ok(!Corrupt, "%ld bloques con otro contenido\n", Corrupt);
    ok(Received == THREADS * TCP_BYTES, "%ld bytes de %d\n", Received, THREADS * TCP_BYTES);

    printf("red: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
