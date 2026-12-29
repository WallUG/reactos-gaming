/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/ps/amd64/psctx.c
 * PURPOSE:         Process Manager: Set/Get Context for i386
 * PROGRAMMERS:     Alex Ionescu (alex.ionescu@reactos.org)
 *                  Timo Kreuzer (timo.kreuzer@reactos.org)
 */

/* INCLUDES *******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* FUNCTIONS ******************************************************************/


/*
 * The extended state of a context (the upper halves of the YMM registers),
 * which its CONTEXT_EX describes: copied here from user mode, and from or to
 * the processor by the thread it belongs to. From LiberNT.
 */
typedef struct _PSP_XSTATE_REQUEST
{
    PUCHAR UserXState;
    ULONG Length;
    BOOLEAN SetContext;
    NTSTATUS Status;
    UCHAR XState[ANYSIZE_ARRAY];
} PSP_XSTATE_REQUEST, *PPSP_XSTATE_REQUEST;

NTSTATUS
NTAPI
PspCaptureXStateContext(
    _In_ PCONTEXT_EX ContextEx,
    _In_ KPROCESSOR_MODE PreviousMode,
    _In_ BOOLEAN SetContext,
    _Out_ PVOID *XState)
{
    PPSP_XSTATE_REQUEST Request;
    PXSAVE_AREA_HEADER Header;
    PUCHAR UserXState = NULL;
    ULONG Length = 0;
    NTSTATUS Status = STATUS_SUCCESS;

    PAGED_CODE();

    *XState = NULL;

    if (!KiGetUserXStateFeatures())
        return STATUS_NOT_SUPPORTED;

    _SEH2_TRY
    {
        if (PreviousMode != KernelMode)
            ProbeForRead(ContextEx, sizeof(*ContextEx), sizeof(ULONG));

        Length = ContextEx->XState.Length;
        UserXState = (PUCHAR)ContextEx + ContextEx->XState.Offset;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    if (Length < sizeof(XSAVE_AREA_HEADER))
        return STATUS_INVALID_PARAMETER;

    /* No more than this is used, however large the area is */
    Length = min(Length, KiGetUserXStateMaximumLength());

    Request = ExAllocatePoolWithTag(NonPagedPool,
                                    FIELD_OFFSET(PSP_XSTATE_REQUEST, XState) +
                                        Length + KiGetUserXStateScratchSize(),
                                    TAG_XSTATE_SAVE);
    if (Request == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;

    Request->UserXState = UserXState;
    Request->Length = Length;
    Request->SetContext = SetContext;
    Request->Status = STATUS_SUCCESS;

    _SEH2_TRY
    {
        if (PreviousMode != KernelMode)
        {
            if (SetContext)
                ProbeForRead(UserXState, Length, sizeof(ULONG));
            else
                ProbeForWrite(UserXState, Length, sizeof(ULONG));
        }

        /* A get only takes the features asked for from the header */
        RtlCopyMemory(Request->XState,
                      UserXState,
                      SetContext ? Length : sizeof(XSAVE_AREA_HEADER));
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    if (NT_SUCCESS(Status) && SetContext)
    {
        Header = (PXSAVE_AREA_HEADER)Request->XState;
        if (Length < KiGetUserXStateLength(Header->CompactionMask,
                                           Header->Mask & KiGetUserXStateSetFeatures(Header)))
        {
            Status = STATUS_BUFFER_OVERFLOW;
        }
    }

    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(Request, TAG_XSTATE_SAVE);
        return Status;
    }

    *XState = Request;
    return STATUS_SUCCESS;
}

/* Runs on the thread: its user extended state is the one live in the processor */
static
VOID
PspTransferXState(
    _Inout_ PPSP_XSTATE_REQUEST Request)
{
    if (Request->SetContext)
    {
        KiRestoreUserXState(Request->XState, Request->XState + Request->Length);
        return;
    }

    Request->Status = KiSaveUserXState(Request->XState,
                                       Request->Length,
                                       Request->XState + Request->Length);
}

NTSTATUS
NTAPI
PspCompleteXStateContext(
    _In_opt_ PVOID XState,
    _In_ BOOLEAN CopyOut)
{
    PPSP_XSTATE_REQUEST Request = XState;
    PXSAVE_AREA_HEADER Header;
    NTSTATUS Status;
    ULONG Length;

    PAGED_CODE();

    if (Request == NULL)
        return STATUS_SUCCESS;

    Status = Request->Status;

    if (CopyOut && !Request->SetContext &&
        (NT_SUCCESS(Status) || Status == STATUS_BUFFER_OVERFLOW))
    {
        /* Only the header and the features found in use are written back */
        Header = (PXSAVE_AREA_HEADER)Request->XState;
        Length = sizeof(XSAVE_AREA_HEADER);
        if (NT_SUCCESS(Status))
            Length = KiGetUserXStateLength(Header->CompactionMask, Header->Mask);

        _SEH2_TRY
        {
            RtlCopyMemory(Request->UserXState, Request->XState, min(Length, Request->Length));
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            Status = _SEH2_GetExceptionCode();
        }
        _SEH2_END;
    }

    ExFreePoolWithTag(Request, TAG_XSTATE_SAVE);
    return Status;
}

_IRQL_requires_(APC_LEVEL)
VOID
NTAPI
PspGetOrSetContextKernelRoutine(
    _In_ PKAPC Apc,
    _Inout_ PKNORMAL_ROUTINE* NormalRoutine,
    _Inout_ PVOID* NormalContext,
    _Inout_ PVOID* SystemArgument1,
    _Inout_ PVOID* SystemArgument2)
{
    PGET_SET_CTX_CONTEXT GetSetContext;
    PKTHREAD Thread;
    PKTRAP_FRAME TrapFrame = NULL;

    PAGED_CODE();

    /* Get the Context Structure */
    GetSetContext = CONTAINING_RECORD(Apc, GET_SET_CTX_CONTEXT, Apc);
    Thread = Apc->SystemArgument2;
    NT_ASSERT(KeGetCurrentThread() == Thread);

    /* If this is a kernel-mode request, grab the saved trap frame */
    if (GetSetContext->Mode == KernelMode)
    {
        TrapFrame = Thread->TrapFrame;
    }

    /* If we don't have one, grab it from the stack */
    if (TrapFrame == NULL)
    {
        /* Get the thread's base trap frame */
        TrapFrame = KeGetTrapFrame(KeGetCurrentThread());
    }

    /* Check if it's a set or get */
    if (Apc->SystemArgument1 != 0)
    {
        /* Set the nonvolatiles on the stack, target frame is the trap frame */
        KiSetTrapContext(TrapFrame, &GetSetContext->Context, GetSetContext->Mode);
    }
    else
    {
        /* Get the nonvolatiles from the stack */
        KiGetTrapContext(TrapFrame, &GetSetContext->Context);
    }

    /* The registers the trap frame does not have */
    if (GetSetContext->XState != NULL) PspTransferXState(GetSetContext->XState);

    /* Notify the Native API that we are done */
    KeSetEvent(&GetSetContext->Event, IO_NO_INCREMENT, FALSE);
}

/* EOF */
