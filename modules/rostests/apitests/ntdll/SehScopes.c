/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Test that each exception reaches the handler of the code that raised it
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming
 */

#include "precomp.h"

#include <pseh/pseh2.h>

static
DECLSPEC_NOINLINE
VOID
RaiseIfError(
    _In_ NTSTATUS Status)
{
    if (!NT_SUCCESS(Status))
        RtlRaiseStatus(Status);
}

static
DECLSPEC_NOINLINE
ULONG
SumOfTwelve(
    _In_ ULONG A,
    _In_ ULONG B,
    _In_ ULONG C,
    _In_ ULONG D,
    _In_ ULONG E,
    _In_ ULONG F,
    _In_ ULONG G,
    _In_ ULONG H,
    _In_ ULONG I,
    _In_ ULONG J,
    _In_ ULONG K,
    _In_ ULONG L)
{
    return A + B + C + D + E + F + G + H + I + J + K + L;
}

/* A compiler takes the calls that do not return for unlikely code. It moves them
 * to the end of the function and it makes one of the two, which are the same. */
static
DECLSPEC_NOINLINE
ULONG
RaiseInTwoTriedCodes(
    _In_ ULONG First,
    _In_ ULONG Second,
    _In_ ULONG Limit,
    _Out_ PULONG Sum)
{
    ULONG Handled = 0;

    *Sum = 0;

    _SEH2_TRY
    {
        if (First >= Limit)
            RtlRaiseStatus(STATUS_ACCESS_VIOLATION);
        *Sum += First;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Handled |= 1;
    }
    _SEH2_END;

    _SEH2_TRY
    {
        if (Second >= Limit)
            RtlRaiseStatus(STATUS_ACCESS_VIOLATION);
        *Sum += Second;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Handled |= 2;
    }
    _SEH2_END;

    return Handled;
}

/* The return address of the first call is where the tried code starts, and the
 * one of the second call is where it ends */
static
DECLSPEC_NOINLINE
VOID
CallsAroundTheStart(
    _In_ NTSTATUS Before,
    _In_ NTSTATUS Inside,
    _In_ NTSTATUS After,
    _Inout_ PULONG Handled)
{
    RaiseIfError(Before);
    _SEH2_TRY
    {
        RaiseIfError(Inside);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        (*Handled)++;
    }
    _SEH2_END;
    RaiseIfError(After);
}

static
ULONG
TestCallsAroundTheStart(
    _In_ NTSTATUS Before,
    _In_ NTSTATUS Inside,
    _In_ NTSTATUS After,
    _Out_ PNTSTATUS Escaped)
{
    ULONG Handled = 0;

    *Escaped = STATUS_SUCCESS;
    _SEH2_TRY
    {
        CallsAroundTheStart(Before, Inside, After, &Handled);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        *Escaped = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    return Handled;
}

/* The termination handler and the filter pass arguments on the stack while the
 * dispatcher that called them is still running */
static
DECLSPEC_NOINLINE
NTSTATUS
StackArgumentsInHandlers(
    _In_ ULONG Base,
    _Out_ PULONG FinallySum,
    _Out_ PULONG FilterSum)
{
    NTSTATUS Status = STATUS_SUCCESS;

    _SEH2_TRY
    {
        _SEH2_TRY
        {
            RaiseIfError(STATUS_UNSUCCESSFUL);
        }
        _SEH2_FINALLY
        {
            *FinallySum = SumOfTwelve(Base, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12);
        }
        _SEH2_END;
    }
    _SEH2_EXCEPT((*FilterSum = SumOfTwelve(Base, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1)) != 0 ?
                 EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    return Status;
}

/* The handler is in the function whose termination handler raises, and that one
 * runs on the stack of the dispatcher */
static
DECLSPEC_NOINLINE
NTSTATUS
RaiseInFinally(
    _In_ ULONG Count,
    _Inout_ PULONG Runs)
{
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG Index;

    for (Index = 0; Index < Count; Index++)
    {
        _SEH2_TRY
        {
            _SEH2_TRY
            {
                RaiseIfError(STATUS_UNSUCCESSFUL);
            }
            _SEH2_FINALLY
            {
                (*Runs)++;
                RaiseIfError(STATUS_NO_MEMORY);
            }
            _SEH2_END;
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = _SEH2_GetExceptionCode();
        }
        _SEH2_END;
    }

    return Status;
}

/* A jump out of the tried code runs the termination handler, which has to see
 * what the tried code did */
static
DECLSPEC_NOINLINE
ULONG
ReturnFromTriedCode(
    _In_ ULONG Value,
    _In_ ULONG Limit,
    _Out_ PULONG Seen)
{
    ULONG Result = 0;

    _SEH2_TRY
    {
        Result = Value * 3;
        if (Value > Limit)
            _SEH2_YIELD(return Result);
        Result++;
    }
    _SEH2_FINALLY
    {
        *Seen = Result + (_SEH2_AbnormalTermination() ? 1000 : 0);
    }
    _SEH2_END;

    return 0;
}

static
DECLSPEC_NOINLINE
ULONG
LeaveNestedTriedCode(
    _In_ ULONG Value,
    _Out_ PULONG Order)
{
    *Order = 0;

    _SEH2_TRY
    {
        _SEH2_TRY
        {
            if (Value & 1)
                _SEH2_YIELD(goto Leave);
            if (Value & 2)
                _SEH2_YIELD(return 2);
            *Order = 1;
        }
        _SEH2_FINALLY
        {
            *Order = *Order * 10 + 2;
        }
        _SEH2_END;

        if (Value & 4)
            _SEH2_YIELD(goto Leave);
    }
    _SEH2_FINALLY
    {
        *Order = *Order * 10 + 3;
    }
    _SEH2_END;

    return 0;

Leave:
    return 1;
}

static
DECLSPEC_NOINLINE
NTSTATUS
RaiseInFinallyAfterReturn(
    _Inout_ PULONG Runs)
{
    _SEH2_TRY
    {
        _SEH2_TRY
        {
            _SEH2_YIELD(return STATUS_SUCCESS);
        }
        _SEH2_FINALLY
        {
            (*Runs)++;
            RaiseIfError(STATUS_NO_MEMORY);
        }
        _SEH2_END;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    return STATUS_UNSUCCESSFUL;
}

/* What the jump leads to is not a part of the tried code */
static
DECLSPEC_NOINLINE
VOID
RaiseAfterLeaving(
    _In_ BOOLEAN Raise,
    _Inout_ PULONG Handled)
{
    _SEH2_TRY
    {
        if (Raise)
            _SEH2_YIELD(goto Leave);
        RaiseIfError(STATUS_UNSUCCESSFUL);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        (*Handled)++;
    }
    _SEH2_END;
    return;

Leave:
    RaiseIfError(STATUS_NO_MEMORY);
}

START_TEST(SehScopes)
{
    ULONG Handled, Sum, FilterSum;
    NTSTATUS Status;

    Handled = 0xFF;
    _SEH2_TRY
    {
        Handled = RaiseInTwoTriedCodes(1, 2, 10, &Sum);
        ok_int(Handled, 0);
        ok_int(Sum, 3);
        Handled = RaiseInTwoTriedCodes(10, 2, 10, &Sum);
        ok_int(Handled, 1);
        ok_int(Sum, 2);
        Handled = RaiseInTwoTriedCodes(1, 10, 10, &Sum);
        ok_int(Handled, 2);
        ok_int(Sum, 1);
        Handled = RaiseInTwoTriedCodes(10, 10, 10, &Sum);
        ok_int(Handled, 3);
        ok_int(Sum, 0);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        ok(FALSE, "The exception 0x%lx left its function\n", _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    Handled = TestCallsAroundTheStart(STATUS_SUCCESS, STATUS_SUCCESS, STATUS_SUCCESS, &Status);
    ok_int(Handled, 0);
    ok_hex(Status, STATUS_SUCCESS);
    Handled = TestCallsAroundTheStart(STATUS_UNSUCCESSFUL, STATUS_SUCCESS, STATUS_SUCCESS, &Status);
    ok_int(Handled, 0);
    ok_hex(Status, STATUS_UNSUCCESSFUL);
    Handled = TestCallsAroundTheStart(STATUS_SUCCESS, STATUS_UNSUCCESSFUL, STATUS_SUCCESS, &Status);
    ok_int(Handled, 1);
    ok_hex(Status, STATUS_SUCCESS);
    Handled = TestCallsAroundTheStart(STATUS_SUCCESS, STATUS_SUCCESS, STATUS_UNSUCCESSFUL, &Status);
    ok_int(Handled, 0);
    ok_hex(Status, STATUS_UNSUCCESSFUL);

    Sum = FilterSum = 0;
    Status = StackArgumentsInHandlers(1, &Sum, &FilterSum);
    ok_hex(Status, STATUS_UNSUCCESSFUL);
    ok_int(Sum, 78);
    ok_int(FilterSum, 12);

    Sum = 0;
    Status = RaiseInFinally(1, &Sum);
    ok_hex(Status, STATUS_NO_MEMORY);
    ok_int(Sum, 1);

    /* Enough for the default stack to run out if each turn left something on it */
    Sum = 0;
    Status = RaiseInFinally(2000, &Sum);
    ok_hex(Status, STATUS_NO_MEMORY);
    ok_int(Sum, 2000);

    Sum = 0;
    ok_int(ReturnFromTriedCode(1, 10, &Sum), 0);
    ok_int(Sum, 4);
    ok_int(ReturnFromTriedCode(20, 10, &Sum), 60);
    ok_int(Sum, 1060);

    ok_int(LeaveNestedTriedCode(0, &Sum), 0);
    ok_int(Sum, 123);
    ok_int(LeaveNestedTriedCode(1, &Sum), 1);
    ok_int(Sum, 23);
    ok_int(LeaveNestedTriedCode(2, &Sum), 2);
    ok_int(Sum, 23);
    ok_int(LeaveNestedTriedCode(4, &Sum), 1);
    ok_int(Sum, 123);

    Sum = 0;
    Status = RaiseInFinallyAfterReturn(&Sum);
    ok_hex(Status, STATUS_NO_MEMORY);
    ok_int(Sum, 1);

    Handled = 0;
    RaiseAfterLeaving(FALSE, &Handled);
    ok_int(Handled, 1);

    Handled = 0;
    Status = STATUS_SUCCESS;
    _SEH2_TRY
    {
        RaiseAfterLeaving(TRUE, &Handled);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    ok_int(Handled, 0);
    ok_hex(Status, STATUS_NO_MEMORY);
}
