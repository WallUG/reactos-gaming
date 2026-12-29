/*
 * COPYRIGHT:       See COPYING in the top level directory
 * PROJECT:         ReactOS WinSock DLL
 * FILE:            stubs.c
 * PURPOSE:         WSAIoctl wrappers for Microsoft extensions to Winsock
 * PROGRAMMERS:     KJK::Hyperion <hackbunny@reactos.com>
 * REVISIONS:
 */

#include "precomp.h"

#include <winsock2.h>
#include <mswsock.h>

LPFN_TRANSMITFILE pfnTransmitFile = NULL;
LPFN_ACCEPTEX pfnAcceptEx = NULL;
/*
 * @implemented
 */
BOOL
WINAPI
TransmitFile(SOCKET Socket,
             HANDLE File,
             DWORD NumberOfBytesToWrite,
             DWORD NumberOfBytesPerSend,
             LPOVERLAPPED Overlapped,
             LPTRANSMIT_FILE_BUFFERS TransmitBuffers,
             DWORD Flags)
{
    GUID TransmitFileGUID = WSAID_TRANSMITFILE;
    DWORD cbBytesReturned;

    if (WSAIoctl(Socket,
                 SIO_GET_EXTENSION_FUNCTION_POINTER,
                 &TransmitFileGUID,
                 sizeof(TransmitFileGUID),
                 &pfnTransmitFile,
                 sizeof(pfnTransmitFile),
                 &cbBytesReturned,
                 NULL,
                 NULL) == SOCKET_ERROR)
    {
        return FALSE;
    }

    return pfnTransmitFile(Socket,
                           File,
                           NumberOfBytesToWrite,
                           NumberOfBytesPerSend,
                           Overlapped,
                           TransmitBuffers,
                           Flags);
}

/*
* @implemented
*/
BOOL
WINAPI
AcceptEx(SOCKET ListenSocket,
         SOCKET AcceptSocket,
         PVOID OutputBuffer,
         DWORD ReceiveDataLength,
         DWORD LocalAddressLength,
         DWORD RemoteAddressLength,
         LPDWORD BytesReceived,
         LPOVERLAPPED Overlapped)
{
    GUID AcceptExGUID = WSAID_ACCEPTEX;
    DWORD cbBytesReturned;

    if (WSAIoctl(ListenSocket,
                 SIO_GET_EXTENSION_FUNCTION_POINTER,
                 &AcceptExGUID,
                 sizeof(AcceptExGUID),
                 &pfnAcceptEx,
                 sizeof(pfnAcceptEx),
                 &cbBytesReturned,
                 NULL,
                 NULL) == SOCKET_ERROR)
    {
        return FALSE;
    }

    return pfnAcceptEx(ListenSocket,
                       AcceptSocket,
                       OutputBuffer,
                       ReceiveDataLength,
                       LocalAddressLength,
                       RemoteAddressLength,
                       BytesReceived,
                       Overlapped);
}


/*
* @implemented
*/
VOID
WINAPI
GetAcceptExSockaddrs(PVOID OutputBuffer,
                     DWORD ReceiveDataLength,
                     DWORD LocalAddressLength,
                     DWORD RemoteAddressLength,
                     LPSOCKADDR* LocalSockaddr,
                     LPINT LocalSockaddrLength,
                     LPSOCKADDR* RemoteSockaddr,
                     LPINT RemoteSockaddrLength)
{
    /* The caller may have asked winsock for AcceptEx, without the one of this
     * library: there is no socket to ask here. AFD leaves the length of each
     * address before it (WriteAcceptAddress). */
    PCHAR Buffer = (PCHAR)OutputBuffer + ReceiveDataLength;

    UNREFERENCED_PARAMETER(RemoteAddressLength);

    *LocalSockaddrLength = *(PINT)Buffer;
    *LocalSockaddr = (LPSOCKADDR)(Buffer + sizeof(INT));

    Buffer += LocalAddressLength;

    *RemoteSockaddrLength = *(PINT)Buffer;
    *RemoteSockaddr = (LPSOCKADDR)(Buffer + sizeof(INT));
}
/* EOF */
