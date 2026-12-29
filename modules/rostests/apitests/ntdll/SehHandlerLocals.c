/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Test that exception filters and handlers see the locals of their function
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

/* Imported from LiberNT, where it covers the handler. The filter, the initial
 * values and the tried code that never returns are additions of this tree. */

#include "precomp.h"

#include <pseh/pseh2.h>

typedef struct _SEH_LOCALS
{
    ULONG_PTR First;
    ULONG_PTR Second;
    ULONG_PTR Third;
    ULONG HandlerRuns;
    ULONG Cleanups;
} SEH_LOCALS, *PSEH_LOCALS;

static
DECLSPEC_NOINLINE
VOID
FaultAt(
    _In_ volatile ULONG *Address)
{
    *Address = 0;
}

static
DECLSPEC_NOINLINE
ULONG
Combine(
    _In_ ULONG First,
    _In_ ULONG Second,
    _In_ ULONG Third,
    _In_ ULONG Fourth)
{
    return First + 10 * Second + 100 * Third + 1000 * Fourth;
}

static
DECLSPEC_NOINLINE
NTSTATUS
ReturnFromHandler(
    _Inout_ PSEH_LOCALS Locals,
    _In_ volatile ULONG *Address)
{
    Locals->First = 1;
    Locals->Second = Locals->First + 1;
    Locals->Third = Locals->Second + 1;

    _SEH2_TRY
    {
        FaultAt(Address);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Locals->HandlerRuns++;
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    Locals->Third = 0;
    return STATUS_SUCCESS;
}

static
DECLSPEC_NOINLINE
NTSTATUS
LeaveHandlerThroughGoto(
    _Inout_ PSEH_LOCALS Locals,
    _In_ volatile ULONG *Address)
{
    PSEH_LOCALS Current = Locals;
    PULONG Cleanups = &Locals->Cleanups;
    NTSTATUS Status = STATUS_SUCCESS;

    Current->First = 4;
    Current->Second = Current->First + 1;

    _SEH2_TRY
    {
        FaultAt(Address);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
        goto Exit;
    }
    _SEH2_END;

    Current->Third = 0;

Exit:
    Current->Third = Current->Second + 1;
    Current->HandlerRuns++;
    (*Cleanups)++;
    return Status;
}

static
DECLSPEC_NOINLINE
LONG
FilterLocals(
    _Out_ PULONG Seen,
    _In_ ULONG Value,
    _In_ ULONG Expected,
    _In_ NTSTATUS Code)
{
    *Seen = Value;
    if (Value != Expected || Code != STATUS_ACCESS_VIOLATION)
        return EXCEPTION_CONTINUE_SEARCH;
    return EXCEPTION_EXECUTE_HANDLER;
}

/* The loop keeps the values in registers up to the end of the tried code, which
 * is where GCC used to place the copies that ran in the filter */
static
DECLSPEC_NOINLINE
ULONG
FilterReadsLocals(
    _In_ volatile ULONG *Address,
    _In_ ULONG Count,
    _In_ ULONG Seed,
    _Out_ PULONG Seen)
{
    ULONG Total = Seed * 3;
    ULONG Index, Result = 0;

    _SEH2_TRY
    {
        for (Index = 0; Index < Count; Index++)
            Result += Combine(Index, Seed, Total, Count);

        FaultAt(Address);
    }
    _SEH2_EXCEPT(FilterLocals(Seen, Total, Seed * 3, _SEH2_GetExceptionCode()))
    {
        Result = Combine(Total, Seed, Count, 1);
    }
    _SEH2_END;

    return Result;
}

/* The tried code assigns Buffer, but the exception comes first */
static
DECLSPEC_NOINLINE
PVOID
HandlerReadsInitialValue(
    _In_ volatile ULONG *Address,
    _In_ PVOID Initial,
    _Out_ PNTSTATUS Status)
{
    PVOID Buffer = Initial;
    PVOID Other = NULL;

    _SEH2_TRY
    {
        FaultAt(Address);
        Buffer = NtCurrentTeb();
        Other = Buffer;
        FaultAt(Address);
        *Status = STATUS_SUCCESS;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        *Status = _SEH2_GetExceptionCode();
        if (Other != NULL)
            Buffer = Other;
    }
    _SEH2_END;

    return Buffer;
}

/* The end of the tried code is not reachable */
static
DECLSPEC_NOINLINE
NTSTATUS
HandlerOfCodeThatNeverReturns(
    _In_ NTSTATUS Raise,
    _Inout_ PULONG Finally)
{
    NTSTATUS Status = STATUS_SUCCESS;

    _SEH2_TRY
    {
        _SEH2_TRY
        {
            RtlRaiseStatus(Raise);
        }
        _SEH2_FINALLY
        {
            (*Finally)++;
        }
        _SEH2_END;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    return Status;
}

START_TEST(SehHandlerLocals)
{
    SEH_LOCALS Locals;
    NTSTATUS Status;
    ULONG Result, Seen;
    PVOID Buffer;

    RtlZeroMemory(&Locals, sizeof(Locals));
    Status = ReturnFromHandler(&Locals, NULL);
    ok_hex(Status, STATUS_ACCESS_VIOLATION);
    ok_size_t(Locals.First, 1);
    ok_size_t(Locals.Second, 2);
    ok_size_t(Locals.Third, 3);
    ok_int(Locals.HandlerRuns, 1);

    RtlZeroMemory(&Locals, sizeof(Locals));
    Status = LeaveHandlerThroughGoto(&Locals, NULL);
    ok_hex(Status, STATUS_ACCESS_VIOLATION);
    ok_size_t(Locals.First, 4);
    ok_size_t(Locals.Second, 5);
    ok_size_t(Locals.Third, 6);
    ok_int(Locals.HandlerRuns, 1);
    ok_int(Locals.Cleanups, 1);

    Seen = 0;
    Result = FilterReadsLocals(NULL, 5, 2, &Seen);
    ok_int(Seen, 6);
    ok_int(Result, 6 + 10 * 2 + 100 * 5 + 1000);

    Status = STATUS_SUCCESS;
    Buffer = HandlerReadsInitialValue(NULL, NULL, &Status);
    ok_hex(Status, STATUS_ACCESS_VIOLATION);
    ok_ptr(Buffer, NULL);

    Status = STATUS_SUCCESS;
    Buffer = HandlerReadsInitialValue(NULL, &Locals, &Status);
    ok_hex(Status, STATUS_ACCESS_VIOLATION);
    ok_ptr(Buffer, &Locals);

    Result = 0;
    Status = HandlerOfCodeThatNeverReturns(STATUS_INSUFFICIENT_RESOURCES, &Result);
    ok_hex(Status, STATUS_INSUFFICIENT_RESOURCES);
    ok_int(Result, 1);
}
