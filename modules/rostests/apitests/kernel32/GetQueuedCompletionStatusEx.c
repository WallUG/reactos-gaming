/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for GetQueuedCompletionStatusEx
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "precomp.h"

typedef BOOL(WINAPI *FN_GetQueuedCompletionStatusEx)(HANDLE, LPOVERLAPPED_ENTRY, ULONG,
                                                     PULONG, DWORD, BOOL);
typedef NTSTATUS(NTAPI *FN_NtSetIoCompletion)(HANDLE, PVOID, PVOID, NTSTATUS, ULONG_PTR);

static FN_GetQueuedCompletionStatusEx pGetQueuedCompletionStatusEx;
static FN_NtSetIoCompletion pNtSetIoCompletion;
static LONG ApcCount;

static VOID CALLBACK
TestApc(ULONG_PTR Parameter)
{
    InterlockedIncrement(&ApcCount);
}

static DWORD WINAPI
DelayedPost(LPVOID Parameter)
{
    Sleep(100);
    PostQueuedCompletionStatus((HANDLE)Parameter, 77, 0xBEEF, (LPOVERLAPPED)0x7777);
    return 0;
}

static void
TestParameters(HANDLE Port)
{
    OVERLAPPED_ENTRY Entries[4];
    ULONG Removed;
    BOOL Ret;

    Removed = 0xDEAD;
    SetLastError(0xDEADBEEF);
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 0, &Removed, 0, FALSE);
    ok(Ret == FALSE, "ulCount 0: Ret = %d\n", Ret);
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "ulCount 0: error %lu\n", GetLastError());

    Removed = 0xDEAD;
    SetLastError(0xDEADBEEF);
    Ret = pGetQueuedCompletionStatusEx(NULL, Entries, 4, &Removed, 0, FALSE);
    ok(Ret == FALSE, "NULL port: Ret = %d\n", Ret);
    ok(GetLastError() == ERROR_INVALID_HANDLE, "NULL port: error %lu\n", GetLastError());
    ok(Removed == 0, "NULL port: Removed = %lu\n", Removed);
}

static void
TestTimeout(HANDLE Port)
{
    OVERLAPPED_ENTRY Entries[4];
    ULONG Removed;
    DWORD Start, Elapsed;
    BOOL Ret;

    Removed = 0xDEAD;
    SetLastError(0xDEADBEEF);
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 4, &Removed, 0, FALSE);
    ok(Ret == FALSE, "timeout 0: Ret = %d\n", Ret);
    ok(GetLastError() == WAIT_TIMEOUT, "timeout 0: error %lu\n", GetLastError());
    ok(Removed == 0, "timeout 0: Removed = %lu\n", Removed);

    Removed = 0xDEAD;
    SetLastError(0xDEADBEEF);
    Start = GetTickCount();
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 4, &Removed, 200, FALSE);
    Elapsed = GetTickCount() - Start;
    ok(Ret == FALSE, "timeout 200: Ret = %d\n", Ret);
    ok(GetLastError() == WAIT_TIMEOUT, "timeout 200: error %lu\n", GetLastError());
    ok(Removed == 0, "timeout 200: Removed = %lu\n", Removed);
    ok(Elapsed >= 150 && Elapsed < 2000, "timeout 200: waited %lu ms\n", Elapsed);
}

static void
TestBatch(HANDLE Port)
{
    OVERLAPPED_ENTRY Entries[8];
    ULONG Removed, i;
    BOOL Ret;

    for (i = 0; i < 5; i++)
    {
        Ret = PostQueuedCompletionStatus(Port, 100 + i, 0x10 + i, (LPOVERLAPPED)(ULONG_PTR)(0x1000 + i));
        ok(Ret == TRUE, "Post %lu failed: %lu\n", i, GetLastError());
    }

    memset(Entries, 0xCC, sizeof(Entries));
    Removed = 0xDEAD;
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 3, &Removed, 0, FALSE);
    ok(Ret == TRUE, "batch 1: Ret = %d, error %lu\n", Ret, GetLastError());
    ok(Removed == 3, "batch 1: Removed = %lu\n", Removed);
    for (i = 0; i < 3 && i < Removed; i++)
    {
        ok(Entries[i].lpCompletionKey == 0x10 + i, "batch 1 [%lu]: key %Ix\n", i, Entries[i].lpCompletionKey);
        ok(Entries[i].lpOverlapped == (LPOVERLAPPED)(ULONG_PTR)(0x1000 + i), "batch 1 [%lu]: overlapped %p\n", i, Entries[i].lpOverlapped);
        ok(Entries[i].dwNumberOfBytesTransferred == 100 + i, "batch 1 [%lu]: bytes %lu\n", i, Entries[i].dwNumberOfBytesTransferred);
        ok(Entries[i].Internal == 0, "batch 1 [%lu]: Internal %Ix\n", i, Entries[i].Internal);
    }
    ok(Entries[3].lpCompletionKey == (ULONG_PTR)0xCCCCCCCC, "batch 1: entry 3 was written\n");

    memset(Entries, 0xCC, sizeof(Entries));
    Removed = 0xDEAD;
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 8, &Removed, 1000, FALSE);
    ok(Ret == TRUE, "batch 2: Ret = %d, error %lu\n", Ret, GetLastError());
    ok(Removed == 2, "batch 2: Removed = %lu\n", Removed);
    for (i = 0; i < 2 && i < Removed; i++)
    {
        ok(Entries[i].lpCompletionKey == 0x13 + i, "batch 2 [%lu]: key %Ix\n", i, Entries[i].lpCompletionKey);
        ok(Entries[i].lpOverlapped == (LPOVERLAPPED)(ULONG_PTR)(0x1003 + i), "batch 2 [%lu]: overlapped %p\n", i, Entries[i].lpOverlapped);
        ok(Entries[i].dwNumberOfBytesTransferred == 103 + i, "batch 2 [%lu]: bytes %lu\n", i, Entries[i].dwNumberOfBytesTransferred);
    }

    Removed = 0xDEAD;
    SetLastError(0xDEADBEEF);
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 8, &Removed, 0, FALSE);
    ok(Ret == FALSE, "drained: Ret = %d\n", Ret);
    ok(GetLastError() == WAIT_TIMEOUT, "drained: error %lu\n", GetLastError());
    ok(Removed == 0, "drained: Removed = %lu\n", Removed);
}

static void
TestFailedPacket(HANDLE Port)
{
    OVERLAPPED_ENTRY Entries[2];
    ULONG Removed;
    NTSTATUS Status;
    BOOL Ret;

    if (!pNtSetIoCompletion)
    {
        skip("NtSetIoCompletion not found\n");
        return;
    }

    Status = pNtSetIoCompletion(Port, (PVOID)0x55, (PVOID)0x5555, STATUS_UNSUCCESSFUL, 9);
    ok(Status == STATUS_SUCCESS, "NtSetIoCompletion: 0x%lx\n", Status);

    Removed = 0xDEAD;
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 2, &Removed, 0, FALSE);
    ok(Ret == TRUE, "failed packet: Ret = %d, error %lu\n", Ret, GetLastError());
    ok(Removed == 1, "failed packet: Removed = %lu\n", Removed);
    ok(Entries[0].lpCompletionKey == 0x55, "failed packet: key %Ix\n", Entries[0].lpCompletionKey);
    ok(Entries[0].Internal == (ULONG_PTR)STATUS_UNSUCCESSFUL, "failed packet: Internal %Ix\n", Entries[0].Internal);
    ok(Entries[0].dwNumberOfBytesTransferred == 9, "failed packet: bytes %lu\n", Entries[0].dwNumberOfBytesTransferred);
}

static void
TestWakeUp(HANDLE Port)
{
    OVERLAPPED_ENTRY Entries[4];
    ULONG Removed;
    HANDLE Thread;
    BOOL Ret;

    Thread = CreateThread(NULL, 0, DelayedPost, Port, 0, NULL);
    ok(Thread != NULL, "CreateThread failed: %lu\n", GetLastError());
    if (!Thread)
        return;

    Removed = 0xDEAD;
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 4, &Removed, 5000, FALSE);
    ok(Ret == TRUE, "wake up: Ret = %d, error %lu\n", Ret, GetLastError());
    ok(Removed == 1, "wake up: Removed = %lu\n", Removed);
    ok(Entries[0].lpCompletionKey == 0xBEEF, "wake up: key %Ix\n", Entries[0].lpCompletionKey);
    ok(Entries[0].lpOverlapped == (LPOVERLAPPED)0x7777, "wake up: overlapped %p\n", Entries[0].lpOverlapped);
    ok(Entries[0].dwNumberOfBytesTransferred == 77, "wake up: bytes %lu\n", Entries[0].dwNumberOfBytesTransferred);

    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
}

static void
TestAlertable(HANDLE Port)
{
    OVERLAPPED_ENTRY Entries[4];
    ULONG Removed;
    BOOL Ret;

    ApcCount = 0;
    ok(QueueUserAPC(TestApc, GetCurrentThread(), 0), "QueueUserAPC failed: %lu\n", GetLastError());

    Removed = 0xDEAD;
    SetLastError(0xDEADBEEF);
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 4, &Removed, 5000, TRUE);
    ok(Ret == FALSE, "alertable APC: Ret = %d\n", Ret);
    ok(GetLastError() == WAIT_IO_COMPLETION, "alertable APC: error %lu\n", GetLastError());
    ok(Removed == 0, "alertable APC: Removed = %lu\n", Removed);
    ok(ApcCount == 1, "alertable APC: ApcCount = %ld\n", ApcCount);

    ok(PostQueuedCompletionStatus(Port, 1, 2, (LPOVERLAPPED)3), "Post failed: %lu\n", GetLastError());
    Removed = 0xDEAD;
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 4, &Removed, 5000, TRUE);
    ok(Ret == TRUE, "alertable entry: Ret = %d, error %lu\n", Ret, GetLastError());
    ok(Removed == 1, "alertable entry: Removed = %lu\n", Removed);
    ok(Entries[0].lpCompletionKey == 2, "alertable entry: key %Ix\n", Entries[0].lpCompletionKey);

    ApcCount = 0;
    ok(QueueUserAPC(TestApc, GetCurrentThread(), 0), "QueueUserAPC failed: %lu\n", GetLastError());
    ok(PostQueuedCompletionStatus(Port, 4, 5, (LPOVERLAPPED)6), "Post failed: %lu\n", GetLastError());
    Removed = 0xDEAD;
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 4, &Removed, 0, TRUE);
    ok(Ret == TRUE, "alertable entry + APC: Ret = %d, error %lu\n", Ret, GetLastError());
    ok(Removed == 1, "alertable entry + APC: Removed = %lu\n", Removed);
    ok(Entries[0].lpCompletionKey == 5, "alertable entry + APC: key %Ix\n", Entries[0].lpCompletionKey);
    ok(ApcCount == 0, "alertable entry + APC: ApcCount = %ld\n", ApcCount);
    SleepEx(0, TRUE);
    ok(ApcCount == 1, "alertable entry + APC: ApcCount after SleepEx = %ld\n", ApcCount);

    Removed = 0xDEAD;
    SetLastError(0xDEADBEEF);
    Ret = pGetQueuedCompletionStatusEx(Port, Entries, 4, &Removed, 50, TRUE);
    ok(Ret == FALSE, "alertable timeout: Ret = %d\n", Ret);
    ok(GetLastError() == WAIT_TIMEOUT, "alertable timeout: error %lu\n", GetLastError());
}

START_TEST(GetQueuedCompletionStatusEx)
{
    HANDLE Port;

    pGetQueuedCompletionStatusEx = (FN_GetQueuedCompletionStatusEx)
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetQueuedCompletionStatusEx");
    pNtSetIoCompletion = (FN_NtSetIoCompletion)
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetIoCompletion");
    if (!pGetQueuedCompletionStatusEx)
    {
        skip("GetQueuedCompletionStatusEx is not exported\n");
        return;
    }

    Port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 0);
    ok(Port != NULL, "CreateIoCompletionPort failed: %lu\n", GetLastError());
    if (!Port)
        return;

    TestParameters(Port);
    TestTimeout(Port);
    TestBatch(Port);
    TestFailedPacket(Port);
    TestWakeUp(Port);
    TestAlertable(Port);

    CloseHandle(Port);
}
