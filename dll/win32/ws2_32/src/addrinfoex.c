/*
 * PROJECT:     ReactOS WinSock 2 API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     GetAddrInfoExW, FreeAddrInfoExW and GetAddrInfoExCancel
 */

#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0600

#include <ws2_32.h>
#include <ws2tcpip.h>

typedef struct _WS_ADDRINFOEX_REQUEST
{
    LIST_ENTRY Links;
    PWSTR Name;
    PWSTR ServiceName;
    ADDRINFOEXW Hints;
    BOOL HasHints;
    PADDRINFOEXW *ppResult;
    LPOVERLAPPED Overlapped;
    LPLOOKUPSERVICE_COMPLETION_ROUTINE CompletionRoutine;
    volatile LONG Cancelled;
} WS_ADDRINFOEX_REQUEST, *PWS_ADDRINFOEX_REQUEST;

static LIST_ENTRY WsAddrInfoExPending = { &WsAddrInfoExPending, &WsAddrInfoExPending };
static SRWLOCK WsAddrInfoExLock = SRWLOCK_INIT;

VOID
WSAAPI
FreeAddrInfoExW(
    _In_opt_ PADDRINFOEXW pAddrInfoEx)
{
    PADDRINFOEXW Next;

    while (pAddrInfoEx)
    {
        Next = pAddrInfoEx->ai_next;
        HeapFree(GetProcessHeap(), 0, pAddrInfoEx->ai_canonname);
        HeapFree(GetProcessHeap(), 0, pAddrInfoEx->ai_addr);
        HeapFree(GetProcessHeap(), 0, pAddrInfoEx);
        pAddrInfoEx = Next;
    }
}

static
INT
WsConvertAddrInfoW(
    _In_ PADDRINFOW Source,
    _Out_ PADDRINFOEXW *ppResult)
{
    PADDRINFOEXW Head = NULL, *Tail = &Head, Entry;
    SIZE_T Length;

    for (; Source; Source = Source->ai_next)
    {
        Entry = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Entry));
        if (!Entry)
            goto NoMemory;
        *Tail = Entry;
        Tail = &Entry->ai_next;

        Entry->ai_flags = Source->ai_flags;
        Entry->ai_family = Source->ai_family;
        Entry->ai_socktype = Source->ai_socktype;
        Entry->ai_protocol = Source->ai_protocol;

        if (Source->ai_addr && Source->ai_addrlen)
        {
            Entry->ai_addr = HeapAlloc(GetProcessHeap(), 0, Source->ai_addrlen);
            if (!Entry->ai_addr)
                goto NoMemory;
            CopyMemory(Entry->ai_addr, Source->ai_addr, Source->ai_addrlen);
            Entry->ai_addrlen = Source->ai_addrlen;
        }

        if (Source->ai_canonname)
        {
            Length = (wcslen(Source->ai_canonname) + 1) * sizeof(WCHAR);
            Entry->ai_canonname = HeapAlloc(GetProcessHeap(), 0, Length);
            if (!Entry->ai_canonname)
                goto NoMemory;
            CopyMemory(Entry->ai_canonname, Source->ai_canonname, Length);
        }
    }

    *ppResult = Head;
    return NO_ERROR;

NoMemory:
    FreeAddrInfoExW(Head);
    return WSA_NOT_ENOUGH_MEMORY;
}

static
INT
WsGetAddrInfoExSync(
    _In_opt_ PCWSTR pName,
    _In_opt_ PCWSTR pServiceName,
    _In_opt_ const ADDRINFOEXW *hints,
    _Out_ PADDRINFOEXW *ppResult)
{
    ADDRINFOW HintsW, *ResultW = NULL;
    INT Error;

    if (hints)
    {
        ZeroMemory(&HintsW, sizeof(HintsW));
        HintsW.ai_flags = hints->ai_flags;
        HintsW.ai_family = hints->ai_family;
        HintsW.ai_socktype = hints->ai_socktype;
        HintsW.ai_protocol = hints->ai_protocol;
    }

    Error = GetAddrInfoW(pName, pServiceName, hints ? &HintsW : NULL, &ResultW);
    if (Error != NO_ERROR)
        return Error;

    Error = WsConvertAddrInfoW(ResultW, ppResult);
    freeaddrinfo((PADDRINFOA)ResultW);
    return Error;
}

static
PWSTR
WsDupString(
    _In_opt_ PCWSTR String,
    _Out_ PBOOL Failed)
{
    SIZE_T Length;
    PWSTR Copy;

    *Failed = FALSE;
    if (!String)
        return NULL;

    Length = (wcslen(String) + 1) * sizeof(WCHAR);
    Copy = HeapAlloc(GetProcessHeap(), 0, Length);
    if (!Copy)
        *Failed = TRUE;
    else
        CopyMemory(Copy, String, Length);
    return Copy;
}

static
VOID
WsFreeAddrInfoExRequest(
    _In_ PWS_ADDRINFOEX_REQUEST Request)
{
    HeapFree(GetProcessHeap(), 0, Request->Name);
    HeapFree(GetProcessHeap(), 0, Request->ServiceName);
    HeapFree(GetProcessHeap(), 0, Request);
}

static
DWORD
WINAPI
WsAddrInfoExWorker(
    _In_ PVOID Context)
{
    PWS_ADDRINFOEX_REQUEST Request = Context;
    LPOVERLAPPED Overlapped = Request->Overlapped;
    LPLOOKUPSERVICE_COMPLETION_ROUTINE CompletionRoutine = Request->CompletionRoutine;
    PADDRINFOEXW Result = NULL;
    INT Error;

    Error = WsGetAddrInfoExSync(Request->Name,
                                Request->ServiceName,
                                Request->HasHints ? &Request->Hints : NULL,
                                &Result);

    AcquireSRWLockExclusive(&WsAddrInfoExLock);
    RemoveEntryList(&Request->Links);
    ReleaseSRWLockExclusive(&WsAddrInfoExLock);

    if (Request->Cancelled)
    {
        FreeAddrInfoExW(Result);
        Result = NULL;
        Error = WSA_E_CANCELLED;
    }

    *Request->ppResult = Result;
    WsFreeAddrInfoExRequest(Request);

    Overlapped->Internal = (ULONG_PTR)Error;
    Overlapped->InternalHigh = 0;

    if (CompletionRoutine)
        CompletionRoutine(Error, 0, Overlapped);
    else if (Overlapped->hEvent)
        SetEvent(Overlapped->hEvent);

    return 0;
}

INT
WSAAPI
GetAddrInfoExW(
    _In_opt_ PCWSTR pName,
    _In_opt_ PCWSTR pServiceName,
    _In_ DWORD dwNameSpace,
    _In_opt_ LPGUID lpNspId,
    _In_opt_ const ADDRINFOEXW *hints,
    _Outptr_ PADDRINFOEXW *ppResult,
    _In_opt_ struct timeval *timeout,
    _In_opt_ LPOVERLAPPED lpOverlapped,
    _In_opt_ LPLOOKUPSERVICE_COMPLETION_ROUTINE lpCompletionRoutine,
    _Out_opt_ LPHANDLE lpHandle)
{
    PWS_ADDRINFOEX_REQUEST Request;
    BOOL NameFailed, ServiceFailed;
    INT Error;

    if (!ppResult ||
        (dwNameSpace != NS_ALL && dwNameSpace != NS_DNS) ||
        lpNspId ||
        (!lpOverlapped && (lpCompletionRoutine || lpHandle)) ||
        (lpOverlapped && !lpHandle))
    {
        WSASetLastError(WSAEINVAL);
        return WSAEINVAL;
    }

    *ppResult = NULL;

    if (!lpOverlapped)
    {
        Error = WsGetAddrInfoExSync(pName, pServiceName, hints, ppResult);
        WSASetLastError(Error);
        return Error;
    }

    Request = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Request));
    if (!Request)
    {
        WSASetLastError(WSA_NOT_ENOUGH_MEMORY);
        return WSA_NOT_ENOUGH_MEMORY;
    }

    Request->Name = WsDupString(pName, &NameFailed);
    Request->ServiceName = WsDupString(pServiceName, &ServiceFailed);
    if (NameFailed || ServiceFailed)
    {
        WsFreeAddrInfoExRequest(Request);
        WSASetLastError(WSA_NOT_ENOUGH_MEMORY);
        return WSA_NOT_ENOUGH_MEMORY;
    }

    if (hints)
    {
        Request->Hints.ai_flags = hints->ai_flags;
        Request->Hints.ai_family = hints->ai_family;
        Request->Hints.ai_socktype = hints->ai_socktype;
        Request->Hints.ai_protocol = hints->ai_protocol;
        Request->HasHints = TRUE;
    }
    Request->ppResult = ppResult;
    Request->Overlapped = lpOverlapped;
    Request->CompletionRoutine = lpCompletionRoutine;

    lpOverlapped->Internal = (ULONG_PTR)WSA_IO_PENDING;
    if (lpOverlapped->hEvent && !lpCompletionRoutine)
        ResetEvent(lpOverlapped->hEvent);

    AcquireSRWLockExclusive(&WsAddrInfoExLock);
    InsertTailList(&WsAddrInfoExPending, &Request->Links);
    *lpHandle = (HANDLE)Request;
    ReleaseSRWLockExclusive(&WsAddrInfoExLock);

    if (!QueueUserWorkItem(WsAddrInfoExWorker, Request, WT_EXECUTEDEFAULT))
    {
        Error = GetLastError();
        AcquireSRWLockExclusive(&WsAddrInfoExLock);
        RemoveEntryList(&Request->Links);
        ReleaseSRWLockExclusive(&WsAddrInfoExLock);
        WsFreeAddrInfoExRequest(Request);
        *lpHandle = NULL;
        WSASetLastError(Error);
        return Error;
    }

    WSASetLastError(WSA_IO_PENDING);
    return WSA_IO_PENDING;
}

INT
WSAAPI
GetAddrInfoExCancel(
    _In_ LPHANDLE lpHandle)
{
    PLIST_ENTRY Entry;
    INT Error = WSA_INVALID_HANDLE;

    if (!lpHandle)
    {
        WSASetLastError(WSA_INVALID_HANDLE);
        return WSA_INVALID_HANDLE;
    }

    AcquireSRWLockExclusive(&WsAddrInfoExLock);
    for (Entry = WsAddrInfoExPending.Flink; Entry != &WsAddrInfoExPending; Entry = Entry->Flink)
    {
        PWS_ADDRINFOEX_REQUEST Request = CONTAINING_RECORD(Entry, WS_ADDRINFOEX_REQUEST, Links);
        if ((HANDLE)Request == *lpHandle)
        {
            InterlockedExchange(&Request->Cancelled, TRUE);
            Error = NO_ERROR;
            break;
        }
    }
    ReleaseSRWLockExclusive(&WsAddrInfoExLock);

    WSASetLastError(Error);
    return Error;
}
