/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS Ancillary Function Driver DLL
 * FILE:        dll/win32/msafd/misc/stubs.c
 * PURPOSE:     Stubs
 * PROGRAMMERS: Casper S. Hornstrup (chorns@users.sourceforge.net)
 * REVISIONS:
 *   CSH 01/09-2000 Created
 */

#include <msafd.h>

INT
WSPAPI
WSPCancelBlockingCall(
    OUT LPINT lpErrno)
{
    UNIMPLEMENTED;

    return 0;
}


BOOL
WSPAPI
WSPGetQOSByName(
    IN      SOCKET s,
    IN OUT  LPWSABUF lpQOSName,
    OUT     LPQOS lpQOS,
    OUT     LPINT lpErrno)
{
    UNIMPLEMENTED;

    return FALSE;
}


SOCKET
WSPAPI
WSPJoinLeaf(
    IN  SOCKET s,
    IN  CONST SOCKADDR *name,
    IN  INT namelen,
    IN  LPWSABUF lpCallerData,
    OUT LPWSABUF lpCalleeData,
    IN  LPQOS lpSQOS,
    IN  LPQOS lpGQOS,
    IN  DWORD dwFlags,
    OUT LPINT lpErrno)
{
    UNIMPLEMENTED;

    return (SOCKET)0;
}

BOOL
WSPAPI
WSPAcceptEx(
    IN SOCKET sListenSocket,
    IN SOCKET sAcceptSocket,
    OUT PVOID lpOutputBuffer,
    IN DWORD dwReceiveDataLength,
    IN DWORD dwLocalAddressLength,
    IN DWORD dwRemoteAddressLength,
    OUT LPDWORD lpdwBytesReceived,
    IN OUT LPOVERLAPPED lpOverlapped)
{
    static LONG ReportedReceive;
    AFD_SUPER_ACCEPT_INFO AcceptInfo;
    PSOCKET_INFORMATION ListenSocket, AcceptSocket;
    PIO_STATUS_BLOCK IoStatusBlock;
    HANDLE Event;
    PVOID ApcContext;
    NTSTATUS Status;

    if (!lpOverlapped || !lpOutputBuffer)
    {
        SetLastError(WSA_INVALID_PARAMETER);
        return FALSE;
    }

    ListenSocket = GetSocketStructure(sListenSocket);
    AcceptSocket = GetSocketStructure(sAcceptSocket);
    if (!ListenSocket || !AcceptSocket)
    {
        SetLastError(WSAENOTSOCK);
        return FALSE;
    }

    if (!ListenSocket->SharedData->Listening ||
        AcceptSocket->SharedData->State != SocketOpen)
    {
        SetLastError(WSAEINVAL);
        return FALSE;
    }

    if (dwLocalAddressLength < sizeof(SOCKADDR) + sizeof(INT) ||
        dwRemoteAddressLength < sizeof(SOCKADDR) + sizeof(INT))
    {
        SetLastError(WSAEFAULT);
        return FALSE;
    }

    if (dwReceiveDataLength && !InterlockedExchange(&ReportedReceive, 1))
        ERR("AcceptEx with %lu receive bytes, completing without initial data\n", dwReceiveDataLength);

    AcceptInfo.AcceptHandle = (HANDLE)sAcceptSocket;
    AcceptInfo.OutputBuffer = lpOutputBuffer;
    AcceptInfo.ReceiveDataLength = dwReceiveDataLength;
    AcceptInfo.LocalAddressLength = dwLocalAddressLength;
    AcceptInfo.RemoteAddressLength = dwRemoteAddressLength;

    Event = (HANDLE)((ULONG_PTR)lpOverlapped->hEvent & ~(ULONG_PTR)1);
    ApcContext = ((ULONG_PTR)lpOverlapped->hEvent & 1) ? NULL : lpOverlapped;

    IoStatusBlock = (PIO_STATUS_BLOCK)lpOverlapped;
    IoStatusBlock->Status = STATUS_PENDING;
    IoStatusBlock->Information = 0;

    Status = NtDeviceIoControlFile((HANDLE)sListenSocket,
                                   Event,
                                   NULL,
                                   ApcContext,
                                   IoStatusBlock,
                                   IOCTL_AFD_SUPER_ACCEPT,
                                   &AcceptInfo,
                                   sizeof(AcceptInfo),
                                   NULL,
                                   0);

    if (Status == STATUS_PENDING)
    {
        SetLastError(ERROR_IO_PENDING);
        return FALSE;
    }

    if (!NT_SUCCESS(Status))
    {
        SetLastError(TranslateNtStatusError(Status));
        return FALSE;
    }

    if (lpdwBytesReceived)
        *lpdwBytesReceived = 0;

    SetLastError(NO_ERROR);
    return TRUE;
}

BOOL
WSPAPI
WSPDisconnectEx(
  IN SOCKET hSocket,
  IN LPOVERLAPPED lpOverlapped,
  IN DWORD dwFlags,
  IN DWORD reserved)
{
    PSOCKET_INFORMATION Socket;
    AFD_DISCONNECT_INFO DisconnectInfo;
    IO_STATUS_BLOCK LocalIosb;
    PIO_STATUS_BLOCK IoStatusBlock;
    HANDLE Event = NULL;
    PVOID ApcContext = NULL;
    BOOLEAN CreatedEvent = FALSE;
    NTSTATUS Status;

    if (reserved != 0 || (dwFlags & ~TF_REUSE_SOCKET))
    {
        SetLastError(WSAEINVAL);
        return FALSE;
    }

    Socket = GetSocketStructure(hSocket);
    if (!Socket)
    {
        SetLastError(WSAENOTSOCK);
        return FALSE;
    }

    if (Socket->SharedData->State != SocketConnected)
    {
        SetLastError(WSAENOTCONN);
        return FALSE;
    }

    DisconnectInfo.DisconnectType = AFD_DISCONNECT_SEND | AFD_DISCONNECT_RECV;
    DisconnectInfo.Timeout.QuadPart = -1000000LL;
    Socket->SharedData->SendShutdown = TRUE;
    Socket->SharedData->ReceiveShutdown = TRUE;

    if (lpOverlapped)
    {
        Event = (HANDLE)((ULONG_PTR)lpOverlapped->hEvent & ~(ULONG_PTR)1);
        ApcContext = ((ULONG_PTR)lpOverlapped->hEvent & 1) ? NULL : lpOverlapped;
        IoStatusBlock = (PIO_STATUS_BLOCK)lpOverlapped;
        IoStatusBlock->Status = STATUS_PENDING;
        IoStatusBlock->Information = 0;
    }
    else
    {
        Status = NtCreateEvent(&Event,
                               EVENT_ALL_ACCESS,
                               NULL,
                               SynchronizationEvent,
                               FALSE);
        if (!NT_SUCCESS(Status))
        {
            SetLastError(TranslateNtStatusError(Status));
            return FALSE;
        }
        CreatedEvent = TRUE;
        IoStatusBlock = &LocalIosb;
        IoStatusBlock->Status = STATUS_PENDING;
        IoStatusBlock->Information = 0;
    }

    Status = NtDeviceIoControlFile((HANDLE)hSocket,
                                   Event,
                                   NULL,
                                   ApcContext,
                                   IoStatusBlock,
                                   IOCTL_AFD_DISCONNECT,
                                   &DisconnectInfo,
                                   sizeof(DisconnectInfo),
                                   NULL,
                                   0);

    if (lpOverlapped)
    {
        if (Status == STATUS_PENDING)
        {
            SetLastError(ERROR_IO_PENDING);
            return FALSE;
        }

        if (!NT_SUCCESS(Status))
        {
            SetLastError(TranslateNtStatusError(Status));
            return FALSE;
        }

        SetLastError(NO_ERROR);
        return TRUE;
    }

    if (Status == STATUS_PENDING)
    {
        MsafdWaitForAlert(Event);
        Status = IoStatusBlock->Status;
    }

    if (CreatedEvent)
        NtClose(Event);

    if (!NT_SUCCESS(Status))
    {
        SetLastError(TranslateNtStatusError(Status));
        return FALSE;
    }

    SetLastError(NO_ERROR);
    return TRUE;
}

VOID
WSPAPI
WSPGetAcceptExSockaddrs(
    IN PVOID lpOutputBuffer,
    IN DWORD dwReceiveDataLength,
    IN DWORD dwLocalAddressLength,
    IN DWORD dwRemoteAddressLength,
    OUT struct sockaddr **LocalSockaddr,
    OUT LPINT LocalSockaddrLength,
    OUT struct sockaddr **RemoteSockaddr,
    OUT LPINT RemoteSockaddrLength)
{
    PCHAR Buffer = (PCHAR)lpOutputBuffer + dwReceiveDataLength;

    UNREFERENCED_PARAMETER(dwRemoteAddressLength);

    *LocalSockaddrLength = *(PINT)Buffer;
    *LocalSockaddr = (struct sockaddr *)(Buffer + sizeof(INT));

    Buffer += dwLocalAddressLength;

    *RemoteSockaddrLength = *(PINT)Buffer;
    *RemoteSockaddr = (struct sockaddr *)(Buffer + sizeof(INT));
}

/* EOF */
