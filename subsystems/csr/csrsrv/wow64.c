/*
 * PROJECT:     ReactOS Gaming (NT6) Client/Server Runtime SubSystem
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     CSR API messages of WoW64 (32-bit) clients
 *
 * Modelled on LiberNT (subsystems/csr/csrsrv/wow64.c and the 32-bit capture
 * in api.c). A 32-bit client builds the CSR structures in their i386 layout.
 * The WoW64 layer widens the envelope of every message (the port message and
 * CsrCaptureData/ApiNumber/Status/Reserved) and leaves the API data as the
 * client wrote it; this file turns that data into the layout the servers
 * read and back, captures 32-bit capture buffers, and converts the
 * connection data a WoW64 client exchanges with CSRSRV and the servers.
 *
 * The layouts come from wow64msg.h, which tools/nt6/gen_csrwow64.py
 * generates from the message headers and the offsets the i386 and amd64
 * compilers give.
 */

#include "srv.h"

#ifdef _WIN64

#include <wingdi.h>
#include <wincon.h>
#include <wincon_undoc.h>
#include <csr/csrwow64.h>
#include <win/base.h>
#include <win/basemsg.h>
#include <win/conmsg.h>
#include <win/winmsg.h>

#define NDEBUG
#include <debug.h>

typedef enum _CSR_WOW64_FIELD_KIND
{
    CsrWow64Data,       /* the same bytes in both layouts */
    CsrWow64Handle,     /* a handle: sign extended */
    CsrWow64Pointer     /* a pointer or a pointer-sized integer: zero extended */
} CSR_WOW64_FIELD_KIND;

typedef struct _CSR_WOW64_FIELD
{
    USHORT Offset64;
    USHORT Offset32;
    USHORT Size32;
    UCHAR Kind;
} CSR_WOW64_FIELD;

typedef struct _CSR_WOW64_MESSAGE
{
    const CSR_WOW64_FIELD *Fields;
    ULONG FieldCount;
    ULONG Size64;
    ULONG Size32;
} CSR_WOW64_MESSAGE;

#include "wow64msg.h"

static const CSR_WOW64_MESSAGE CsrpWow64ClientConnect = CSR_WOW64_LAYOUT_CSR_CLIENT_CONNECT;
static const CSR_WOW64_MESSAGE CsrpWow64ConsoleConnectInfo = CSR_WOW64_LAYOUT_CONSRV_API_CONNECTINFO;

/*
 * The connection data of USERSRV, USERSRV_API_CONNECTINFO: the USERCONNECT of
 * win32ss/include/ntuser.h, 0x124 bytes in i386 and 0x240 in amd64 (asserted
 * in dll/win32/wow64win). Its SHAREDINFO holds pointers and an array of
 * FNID_NUM (31) WNDMSG, which the generator cannot flatten, so the layout is
 * written here: the versions, psi, aheList, pDispInfo, ulSharedDelta, then
 * the 33 WNDMSG { maxMsgs; abMsgs; } of awmControl, DefWindowMsgs and
 * DefWindowSpecMsgs.
 */
#define CSR_WOW64_WNDMSG(i) \
    { 0x30 + 0x10 * (i), 0x1c + 0x8 * (i), 0x4, CsrWow64Data }, \
    { 0x38 + 0x10 * (i), 0x20 + 0x8 * (i), 0x4, CsrWow64Pointer }
static const CSR_WOW64_FIELD CsrpWow64Fields_USERSRV_API_CONNECTINFO[] =
{
    { 0x000, 0x000, 0x00c, CsrWow64Data },
    { 0x010, 0x00c, 0x004, CsrWow64Pointer },
    { 0x018, 0x010, 0x004, CsrWow64Pointer },
    { 0x020, 0x014, 0x004, CsrWow64Pointer },
    { 0x028, 0x018, 0x004, CsrWow64Pointer },
    CSR_WOW64_WNDMSG(0), /* siClient.awmControl[] */
    CSR_WOW64_WNDMSG(1),
    CSR_WOW64_WNDMSG(2),
    CSR_WOW64_WNDMSG(3),
    CSR_WOW64_WNDMSG(4),
    CSR_WOW64_WNDMSG(5),
    CSR_WOW64_WNDMSG(6),
    CSR_WOW64_WNDMSG(7),
    CSR_WOW64_WNDMSG(8),
    CSR_WOW64_WNDMSG(9),
    CSR_WOW64_WNDMSG(10),
    CSR_WOW64_WNDMSG(11),
    CSR_WOW64_WNDMSG(12),
    CSR_WOW64_WNDMSG(13),
    CSR_WOW64_WNDMSG(14),
    CSR_WOW64_WNDMSG(15),
    CSR_WOW64_WNDMSG(16),
    CSR_WOW64_WNDMSG(17),
    CSR_WOW64_WNDMSG(18),
    CSR_WOW64_WNDMSG(19),
    CSR_WOW64_WNDMSG(20),
    CSR_WOW64_WNDMSG(21),
    CSR_WOW64_WNDMSG(22),
    CSR_WOW64_WNDMSG(23),
    CSR_WOW64_WNDMSG(24),
    CSR_WOW64_WNDMSG(25),
    CSR_WOW64_WNDMSG(26),
    CSR_WOW64_WNDMSG(27),
    CSR_WOW64_WNDMSG(28),
    CSR_WOW64_WNDMSG(29),
    CSR_WOW64_WNDMSG(30),
    CSR_WOW64_WNDMSG(31), /* siClient.DefWindowMsgs */
    CSR_WOW64_WNDMSG(32), /* siClient.DefWindowSpecMsgs */
};
#undef CSR_WOW64_WNDMSG
static const CSR_WOW64_MESSAGE CsrpWow64UserConnectInfo =
{
    CsrpWow64Fields_USERSRV_API_CONNECTINFO,
    RTL_NUMBER_OF(CsrpWow64Fields_USERSRV_API_CONNECTINFO),
    0x240,
    0x124
};
static const CSR_WOW64_MESSAGE CsrpWow64BaseStaticServerData = CSR_WOW64_LAYOUT_BASE_STATIC_SERVER_DATA;

/* Tag of the PreviousCaptureBuffer of a server copy of a 32-bit capture buffer */
#define CSR_WOW64_CAPTURE_TAG 1

/* Where the API data starts in the two layouts of the message */
#define CSR_WOW64_DATA_OFFSET64 FIELD_OFFSET(CSR_API_MESSAGE, Data)
#define CSR_WOW64_DATA_OFFSET32 FIELD_OFFSET(CSR_API_MESSAGE32, Data)

/* The PEB32 the kernel gave the process tells it runs 32-bit code */
BOOLEAN
NTAPI
CsrWow64IsWow64Process(IN HANDLE ProcessHandle)
{
    ULONG_PTR Peb32 = 0;
    NTSTATUS Status;

    Status = NtQueryInformationProcess(ProcessHandle,
                                       ProcessWow64Information,
                                       &Peb32,
                                       sizeof(Peb32),
                                       NULL);
    return NT_SUCCESS(Status) && (Peb32 != 0);
}

static
const CSR_WOW64_MESSAGE *
CsrpWow64GetMessage(IN CSR_API_NUMBER ApiNumber)
{
    ULONG ServerId = CSR_API_NUMBER_TO_SERVER_ID(ApiNumber);
    ULONG ApiId = CSR_API_NUMBER_TO_API_ID(ApiNumber);
    const CSR_WOW64_MESSAGE *Message = NULL;

    switch (ServerId)
    {
        case CSRSRV_SERVERDLL_INDEX:
            if (ApiId == CsrpClientConnect) Message = &CsrpWow64ClientConnect;
            break;

        case BASESRV_SERVERDLL_INDEX:
            if ((ApiId >= BASESRV_FIRST_API_NUMBER) &&
                (ApiId - BASESRV_FIRST_API_NUMBER < RTL_NUMBER_OF(CsrpWow64BaseMessages)))
            {
                Message = &CsrpWow64BaseMessages[ApiId - BASESRV_FIRST_API_NUMBER];
            }
            break;

        case CONSRV_SERVERDLL_INDEX:
            if ((ApiId >= CONSRV_FIRST_API_NUMBER) &&
                (ApiId - CONSRV_FIRST_API_NUMBER < RTL_NUMBER_OF(CsrpWow64ConsoleMessages)))
            {
                Message = &CsrpWow64ConsoleMessages[ApiId - CONSRV_FIRST_API_NUMBER];
            }
            break;

        case USERSRV_SERVERDLL_INDEX:
            if ((ApiId >= USERSRV_FIRST_API_NUMBER) &&
                (ApiId - USERSRV_FIRST_API_NUMBER < RTL_NUMBER_OF(CsrpWow64UserMessages)))
            {
                Message = &CsrpWow64UserMessages[ApiId - USERSRV_FIRST_API_NUMBER];
            }
            break;
    }

    return (Message && Message->Fields) ? Message : NULL;
}

/* Copies a structure from one layout to the other, field by field */
static
VOID
CsrpWow64Convert(IN const CSR_WOW64_MESSAGE *Message,
                 IN OUT PUCHAR Data64,
                 IN OUT PUCHAR Data32,
                 IN BOOLEAN To64)
{
    ULONG Index;

    for (Index = 0; Index < Message->FieldCount; ++Index)
    {
        const CSR_WOW64_FIELD *Field = &Message->Fields[Index];
        PUCHAR Field64 = Data64 + Field->Offset64;
        PUCHAR Field32 = Data32 + Field->Offset32;

        if (Field->Kind == CsrWow64Data)
        {
            if (To64) RtlCopyMemory(Field64, Field32, Field->Size32);
            else RtlCopyMemory(Field32, Field64, Field->Size32);
        }
        else if (!To64)
        {
            *(ULONG UNALIGNED *)Field32 = (ULONG)*(ULONG_PTR UNALIGNED *)Field64;
        }
        else if (Field->Kind == CsrWow64Handle)
        {
            *(ULONG_PTR UNALIGNED *)Field64 = (ULONG_PTR)(LONG_PTR)*(LONG UNALIGNED *)Field32;
        }
        else
        {
            *(ULONG_PTR UNALIGNED *)Field64 = *(ULONG UNALIGNED *)Field32;
        }
    }
}

/* The request of a WoW64 client, from its i386 layout to the one the servers read */
VOID
NTAPI
CsrWow64MessageToServer(IN OUT PCSR_API_MESSAGE ApiMessage)
{
    const CSR_WOW64_MESSAGE *Message = CsrpWow64GetMessage(ApiMessage->ApiNumber);
    UCHAR Data32[RTL_FIELD_SIZE(CSR_API_MESSAGE, Data)];

    if (Message == NULL) return;

    RtlCopyMemory(Data32, &ApiMessage->Data, Message->Size32);
    RtlZeroMemory(&ApiMessage->Data, Message->Size64);
    CsrpWow64Convert(Message, (PUCHAR)&ApiMessage->Data, Data32, TRUE);
}

/* The reply, back to the i386 layout; the WoW64 layer narrows the envelope */
VOID
NTAPI
CsrWow64MessageToClient(IN OUT PCSR_API_MESSAGE ApiMessage)
{
    const CSR_WOW64_MESSAGE *Message = CsrpWow64GetMessage(ApiMessage->ApiNumber);
    UCHAR Data64[RTL_FIELD_SIZE(CSR_API_MESSAGE, Data)];

    if (Message == NULL) return;

    RtlCopyMemory(Data64, &ApiMessage->Data, Message->Size64);
    RtlZeroMemory(&ApiMessage->Data, Message->Size32);
    CsrpWow64Convert(Message, Data64, (PUCHAR)&ApiMessage->Data, FALSE);
}

/* The amd64 offset (in the message) of a pointer a WoW64 client names by its i386 offset */
static
ULONG
CsrpWow64PointerOffset(IN PCSR_API_MESSAGE ApiMessage,
                       IN ULONG Offset32)
{
    const CSR_WOW64_MESSAGE *Message = CsrpWow64GetMessage(ApiMessage->ApiNumber);
    ULONG Index;

    if ((Message == NULL) || (Offset32 < CSR_WOW64_DATA_OFFSET32)) return 0;

    for (Index = 0; Index < Message->FieldCount; ++Index)
    {
        const CSR_WOW64_FIELD *Field = &Message->Fields[Index];

        if ((Field->Kind == CsrWow64Pointer) &&
            (CSR_WOW64_DATA_OFFSET32 + Field->Offset32 == Offset32))
        {
            return CSR_WOW64_DATA_OFFSET64 + Field->Offset64;
        }
    }
    return 0;
}

/*
 * A 32-bit client turns its port memory addresses into server addresses
 * with a 32-bit delta: rebuild the server address from the client view
 * the process has in CSRSS.
 */
static
ULONG_PTR
CsrpWow64ServerAddress(IN PCSR_PROCESS CsrProcess,
                       IN ULONG Address32)
{
    return CsrProcess->ClientViewBase + (ULONG)(Address32 - (ULONG)CsrProcess->ClientViewBase);
}

/* CsrCaptureArguments for the 32-bit capture buffer of a WoW64 client */
BOOLEAN
NTAPI
CsrWow64CaptureArguments(IN PCSR_THREAD CsrThread,
                         IN PCSR_API_MESSAGE ApiMessage)
{
    PCSR_PROCESS CsrProcess = CsrThread->Process;
    PCSR_CAPTURE_BUFFER32 ClientCaptureBuffer;
    PCSR_CAPTURE_BUFFER ServerCaptureBuffer;
    ULONG_PTR ClientBufferAddress, EndOfClientBuffer, ClientDataAddress, ServerDataAddress;
    SIZE_T ClientHeaderSize, ClientDataLength, ServerHeaderSize, ServerLength;
    ULONG Length = 0, PointerCount = 0, Index;

    ClientBufferAddress = CsrpWow64ServerAddress(CsrProcess, (ULONG)(ULONG_PTR)ApiMessage->CsrCaptureData);
    ClientCaptureBuffer = (PCSR_CAPTURE_BUFFER32)ClientBufferAddress;

    _SEH2_TRY
    {
        if ((ClientBufferAddress < CsrProcess->ClientViewBase) ||
            (ClientBufferAddress + FIELD_OFFSET(CSR_CAPTURE_BUFFER32, PointerOffsetsArray) >= CsrProcess->ClientViewBounds))
        {
            ApiMessage->Status = STATUS_INVALID_PARAMETER;
            _SEH2_YIELD(return FALSE);
        }

        Length = ((volatile CSR_CAPTURE_BUFFER32 *)ClientCaptureBuffer)->Size;
        EndOfClientBuffer = ClientBufferAddress + Length;
        if ((EndOfClientBuffer < ClientBufferAddress) || (EndOfClientBuffer >= CsrProcess->ClientViewBounds))
        {
            ApiMessage->Status = STATUS_INVALID_PARAMETER;
            _SEH2_YIELD(return FALSE);
        }

        PointerCount = ((volatile CSR_CAPTURE_BUFFER32 *)ClientCaptureBuffer)->PointerCount;
        ClientHeaderSize = FIELD_OFFSET(CSR_CAPTURE_BUFFER32, PointerOffsetsArray) + PointerCount * sizeof(ULONG);
        if ((PointerCount > MAXUSHORT) || (ClientHeaderSize > Length))
        {
            ApiMessage->Status = STATUS_INVALID_PARAMETER;
            _SEH2_YIELD(return FALSE);
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        ApiMessage->Status = STATUS_INVALID_PARAMETER;
        _SEH2_YIELD(return FALSE);
    }
    _SEH2_END;

    /* The server copy has the amd64 header and offsets, then the same data */
    ClientDataLength = Length - ClientHeaderSize;
    ServerHeaderSize = FIELD_OFFSET(CSR_CAPTURE_BUFFER, PointerOffsetsArray) + PointerCount * sizeof(ULONG_PTR);
    ServerLength = ServerHeaderSize + ClientDataLength;
    ServerCaptureBuffer = RtlAllocateHeap(CsrHeap, HEAP_ZERO_MEMORY, ServerLength);
    if (ServerCaptureBuffer == NULL)
    {
        ApiMessage->Status = STATUS_NO_MEMORY;
        return FALSE;
    }

    ServerCaptureBuffer->Size = (ULONG)ServerLength;
    ServerCaptureBuffer->PointerCount = PointerCount;
    ClientDataAddress = ClientBufferAddress + ClientHeaderSize;
    ServerDataAddress = (ULONG_PTR)ServerCaptureBuffer + ServerHeaderSize;

    _SEH2_TRY
    {
        RtlMoveMemory((PVOID)ServerDataAddress, (PVOID)ClientDataAddress, ClientDataLength);

        for (Index = 0; Index < PointerCount; ++Index)
        {
            ULONG Offset32 = ((volatile CSR_CAPTURE_BUFFER32 *)ClientCaptureBuffer)->PointerOffsetsArray[Index];
            ULONG Offset64;
            PULONG_PTR MessagePointer;
            ULONG_PTR Pointer;

            if (Offset32 == 0) continue;

            Offset64 = CsrpWow64PointerOffset(ApiMessage, Offset32);
            if (Offset64 == 0)
            {
                DPRINT1("CSRSS: WoW64 capture of API %lx names a pointer at %lx it does not have\n",
                        ApiMessage->ApiNumber, Offset32);
                ApiMessage->Status = STATUS_INVALID_PARAMETER;
                break;
            }
            ServerCaptureBuffer->PointerOffsetsArray[Index] = Offset64;

            MessagePointer = (PULONG_PTR)((ULONG_PTR)ApiMessage + Offset64);
            Pointer = CsrpWow64ServerAddress(CsrProcess, (ULONG)*MessagePointer);
            if ((Pointer < ClientDataAddress) || (Pointer > EndOfClientBuffer - sizeof(ULONG)))
            {
                ApiMessage->Status = STATUS_INVALID_PARAMETER;
                break;
            }
            *MessagePointer = Pointer + (ServerDataAddress - ClientDataAddress);
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        ApiMessage->Status = STATUS_INVALID_PARAMETER;
    }
    _SEH2_END;

    if (ApiMessage->Status != STATUS_SUCCESS)
    {
        RtlFreeHeap(CsrHeap, 0, ServerCaptureBuffer);
        return FALSE;
    }

    ServerCaptureBuffer->PreviousCaptureBuffer = (PCSR_CAPTURE_BUFFER)(ClientBufferAddress | CSR_WOW64_CAPTURE_TAG);
    ApiMessage->CsrCaptureData = ServerCaptureBuffer;
    return TRUE;
}

/* Whether a captured buffer came from a WoW64 client */
BOOLEAN
NTAPI
CsrWow64IsCapturedBuffer(IN PCSR_CAPTURE_BUFFER ServerCaptureBuffer)
{
    return ((ULONG_PTR)ServerCaptureBuffer->PreviousCaptureBuffer & CSR_WOW64_CAPTURE_TAG) != 0;
}

/* CsrReleaseCapturedArguments for the 32-bit capture buffer of a WoW64 client */
VOID
NTAPI
CsrWow64ReleaseCapturedArguments(IN PCSR_API_MESSAGE ApiMessage)
{
    PCSR_CAPTURE_BUFFER ServerCaptureBuffer = ApiMessage->CsrCaptureData;
    ULONG_PTR ClientBufferAddress = (ULONG_PTR)ServerCaptureBuffer->PreviousCaptureBuffer & ~(ULONG_PTR)CSR_WOW64_CAPTURE_TAG;
    PCSR_CAPTURE_BUFFER32 ClientCaptureBuffer = (PCSR_CAPTURE_BUFFER32)ClientBufferAddress;
    ULONG PointerCount = ServerCaptureBuffer->PointerCount;
    SIZE_T ClientHeaderSize = FIELD_OFFSET(CSR_CAPTURE_BUFFER32, PointerOffsetsArray) + PointerCount * sizeof(ULONG);
    SIZE_T ServerHeaderSize = FIELD_OFFSET(CSR_CAPTURE_BUFFER, PointerOffsetsArray) + PointerCount * sizeof(ULONG_PTR);
    ULONG_PTR ClientDataAddress = ClientBufferAddress + ClientHeaderSize;
    ULONG_PTR ServerDataAddress = (ULONG_PTR)ServerCaptureBuffer + ServerHeaderSize;
    SIZE_T DataLength = ServerCaptureBuffer->Size - ServerHeaderSize;
    ULONG Index;

    /* The pointers go back to what the client wrote */
    for (Index = 0; Index < PointerCount; ++Index)
    {
        ULONG_PTR Offset64 = ServerCaptureBuffer->PointerOffsetsArray[Index];

        if (Offset64 == 0) continue;
        *(PULONG_PTR)((ULONG_PTR)ApiMessage + Offset64) -= (ServerDataAddress - ClientDataAddress);
    }

    /* The data, which the server may have written, goes back too */
    _SEH2_TRY
    {
        RtlMoveMemory((PVOID)ClientDataAddress, (PVOID)ServerDataAddress, DataLength);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        ApiMessage->Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    ApiMessage->CsrCaptureData = (PCSR_CAPTURE_BUFFER)ClientCaptureBuffer;
    RtlFreeHeap(CsrHeap, 0, ServerCaptureBuffer);
}

/*
 * The connection request of a WoW64 client: its CSR_API_CONNECTINFO is the
 * i386 one. Read what the client sent into Native, and write the answer
 * back in the client's layout.
 */
VOID
NTAPI
CsrWow64ConnectInfoToServer(IN PVOID ConnectionInfo,
                            OUT PCSR_API_CONNECTINFO Native)
{
    PCSR_API_CONNECTINFO32 Info32 = ConnectionInfo;

    RtlZeroMemory(Native, sizeof(*Native));
    Native->ObjectDirectory = LongToHandle((LONG)Info32->ObjectDirectory);
    Native->DebugFlags = Info32->DebugFlags;
    Native->SizeOfPebData = Info32->SizeOfPebData;
    Native->SizeOfTebData = Info32->SizeOfTebData;
    Native->NumberOfServerDllNames = Info32->NumberOfServerDllNames;
}

VOID
NTAPI
CsrWow64ConnectInfoToClient(IN PCSR_API_CONNECTINFO Native,
                            OUT PVOID ConnectionInfo)
{
    PCSR_API_CONNECTINFO32 Info32 = ConnectionInfo;

    Info32->ObjectDirectory = HandleToUlong(Native->ObjectDirectory);
    Info32->SharedSectionBase = PtrToUlong(Native->SharedSectionBase);
    Info32->SharedStaticServerData = PtrToUlong(Native->SharedStaticServerData);
    Info32->SharedSectionHeap = PtrToUlong(Native->SharedSectionHeap);
    Info32->DebugFlags = Native->DebugFlags;
    Info32->SizeOfPebData = Native->SizeOfPebData;
    Info32->SizeOfTebData = Native->SizeOfTebData;
    Info32->NumberOfServerDllNames = Native->NumberOfServerDllNames;
    Info32->ServerProcessId = HandleToUlong(Native->ServerProcessId);
}

/*
 * The connection data a WoW64 client gives a server (CsrClientConnectToServer)
 * in the layout that server reads. BASESRV's is a single ULONG, the same in
 * both; CONSRV's has handles and pointers. A server whose data is not known
 * here gets it as the client wrote it, and *Converted says so.
 */
NTSTATUS
NTAPI
CsrWow64CallConnect(IN PCSR_SERVER_DLL ServerDll,
                    IN PCSR_PROCESS CsrProcess,
                    IN OUT PVOID ConnectionInfo,
                    IN OUT PULONG ConnectionInfoSize)
{
    const CSR_WOW64_MESSAGE *Layout = NULL;
    PUCHAR Native;
    ULONG NativeSize;
    NTSTATUS Status;

    if (ServerDll->ServerId == CONSRV_SERVERDLL_INDEX) Layout = &CsrpWow64ConsoleConnectInfo;
    else if (ServerDll->ServerId == USERSRV_SERVERDLL_INDEX) Layout = &CsrpWow64UserConnectInfo;

    if (Layout == NULL)
        return ServerDll->ConnectCallback(CsrProcess, ConnectionInfo, ConnectionInfoSize);

    if (*ConnectionInfoSize != Layout->Size32) return STATUS_INVALID_PARAMETER;

    Native = RtlAllocateHeap(CsrHeap, HEAP_ZERO_MEMORY, Layout->Size64);
    if (Native == NULL) return STATUS_NO_MEMORY;

    CsrpWow64Convert(Layout, Native, ConnectionInfo, TRUE);
    NativeSize = Layout->Size64;
    Status = ServerDll->ConnectCallback(CsrProcess, Native, &NativeSize);
    CsrpWow64Convert(Layout, Native, ConnectionInfo, FALSE);
    RtlFreeHeap(CsrHeap, 0, Native);
    return Status;
}

/* A copy of a UNICODE_STRING in the shared heap, as a 32-bit client reads it */
static
BOOLEAN
CsrpWow64PutString(IN PVOID Heap,
                   OUT PUCHAR Target32,
                   IN PCWSTR String)
{
    SIZE_T Length = wcslen(String) * sizeof(WCHAR);
    PWCHAR Buffer = RtlAllocateHeap(Heap, HEAP_ZERO_MEMORY, Length + sizeof(UNICODE_NULL));

    if ((Buffer == NULL) || (Length > MAXUSHORT - sizeof(UNICODE_NULL))) return FALSE;
    RtlCopyMemory(Buffer, String, Length);
    ((PUSHORT)Target32)[0] = (USHORT)Length;
    ((PUSHORT)Target32)[1] = (USHORT)(Length + sizeof(UNICODE_NULL));
    ((PULONG)Target32)[1] = PtrToUlong(Buffer);
    return TRUE;
}

/*
 * The BASESRV static data as the i386 kernel32 of WoW64 reads it, in the
 * shared heap (below 2 GB, see CsrSrvCreateSharedSection). Its system
 * directory is SysWOW64, and its address space ends at 2 GB.
 *
 * It is a copy made when BASESRV loads: what BASESRV changes later in the
 * native data (NLS user information, time zone, ini mapping) does not reach
 * it yet.
 */
ULONG
NTAPI
CsrWow64CreateBaseStaticServerData(IN PVOID Heap,
                                   IN PVOID BaseStaticServerData)
{
    PBASE_STATIC_SERVER_DATA Native = BaseStaticServerData;
    WCHAR Directory[MAX_PATH];
    PUCHAR Data32;

    Data32 = RtlAllocateHeap(Heap, HEAP_ZERO_MEMORY, CsrpWow64BaseStaticServerData.Size32);
    if (Data32 == NULL) return 0;

    CsrpWow64Convert(&CsrpWow64BaseStaticServerData, (PUCHAR)Native, Data32, FALSE);

    /* The system directory of 32-bit code is SysWOW64 */
    _snwprintf(Directory, RTL_NUMBER_OF(Directory) - 1, L"%.*s\\SysWOW64",
               (int)(Native->WindowsDirectory.Length / sizeof(WCHAR)), Native->WindowsDirectory.Buffer);
    Directory[RTL_NUMBER_OF(Directory) - 1] = UNICODE_NULL;
    if (!CsrpWow64PutString(Heap, Data32 + CSR_WOW64_OFFSET32_BASE_STATIC_SERVER_DATA_WindowsSystemDirectory, Directory) ||
        !CsrpWow64PutString(Heap, Data32 + CSR_WOW64_OFFSET32_BASE_STATIC_SERVER_DATA_WindowsSys32x86Directory, Directory))
    {
        return 0;
    }

    /* The top of the 32-bit user space */
    *(PULONG)(Data32 + CSR_WOW64_OFFSET32_BASE_STATIC_SERVER_DATA_SysInfo_MaximumUserModeAddress) = 0x7FFEFFFF;

    return PtrToUlong(Data32);
}

#endif /* _WIN64 */
