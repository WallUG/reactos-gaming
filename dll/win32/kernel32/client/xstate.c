/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Contexts with extended processor state (the AVX registers)
 * COPYRIGHT:   Copyright 1997 Alexandre Julliard and the Wine project
 *              (kernelbase/memory.c, by way of LiberNT)
 */

#include <k32.h>

/* As ntdll has them (rtl/xstate.c): winnt.h does not */
typedef struct _CONTEXT_CHUNK
{
    LONG Offset;
    DWORD Length;
} CONTEXT_CHUNK;

typedef struct _CONTEXT_EX
{
    CONTEXT_CHUNK All;
    CONTEXT_CHUNK Legacy;
    CONTEXT_CHUNK XState;
} CONTEXT_EX, *PCONTEXT_EX;

NTSYSAPI ULONG64 NTAPI RtlGetEnabledExtendedFeatures(ULONG64 FeatureMask);
NTSYSAPI NTSTATUS NTAPI RtlGetExtendedContextLength2(ULONG ContextFlags, PULONG Length, ULONG64 CompactionMask);
NTSYSAPI NTSTATUS NTAPI RtlInitializeExtendedContext2(PVOID Context, ULONG ContextFlags, PCONTEXT_EX *ContextEx, ULONG64 CompactionMask);
NTSYSAPI NTSTATUS NTAPI RtlCopyContext(PCONTEXT Destination, ULONG ContextFlags, PCONTEXT Source);
NTSYSAPI PVOID NTAPI RtlLocateExtendedFeature(PCONTEXT_EX ContextEx, ULONG FeatureId, PULONG Length);
NTSYSAPI ULONG64 NTAPI RtlGetExtendedFeaturesMask(PCONTEXT_EX ContextEx);
NTSYSAPI VOID NTAPI RtlSetExtendedFeaturesMask(PCONTEXT_EX ContextEx, ULONG64 FeatureMask);

#define XSTATE_FLAG 0x40

#ifdef _M_AMD64
#define CONTEXT_ARCHITECTURE CONTEXT_AMD64
#define CONTEXT_LEGACY_STATE CONTEXT_FLOATING_POINT
#define LEGACY_STATE(Context) ((PUCHAR)&(Context)->FltSave)
#define SSE_REGISTERS 16
#else
#define CONTEXT_ARCHITECTURE CONTEXT_i386
#define CONTEXT_LEGACY_STATE CONTEXT_EXTENDED_REGISTERS
#define LEGACY_STATE(Context) ((PUCHAR)(Context)->ExtendedRegisters)
#define SSE_REGISTERS 8
#endif

#define HAS_STATE(Context) \
    (((Context)->ContextFlags & (CONTEXT_ARCHITECTURE | XSTATE_FLAG)) == (CONTEXT_ARCHITECTURE | XSTATE_FLAG))

DWORD64
WINAPI
GetEnabledXStateFeatures(VOID)
{
    return RtlGetEnabledExtendedFeatures(~(ULONG64)0);
}

static
BOOL
BasepInitializeContext(
    _Out_writes_bytes_opt_(*ContextLength) PVOID Buffer,
    _In_ DWORD ContextFlags,
    _Out_ PCONTEXT *Context,
    _Inout_ PDWORD ContextLength,
    _In_ ULONG64 XStateCompactionMask)
{
    ULONG OriginalLength = *ContextLength;
    PCONTEXT_EX ContextEx;
    NTSTATUS Status;

    Status = RtlGetExtendedContextLength2(ContextFlags, ContextLength, XStateCompactionMask);
    if (Status == STATUS_NOT_SUPPORTED && (ContextFlags & XSTATE_FLAG))
    {
        /* A processor without AVX: a context without that part */
        ContextFlags &= ~XSTATE_FLAG;
        Status = RtlGetExtendedContextLength2(ContextFlags, ContextLength, XStateCompactionMask);
    }
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }

    if (!Buffer || OriginalLength < *ContextLength)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }

    Status = RtlInitializeExtendedContext2(Buffer, ContextFlags, &ContextEx, XStateCompactionMask);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }

    *Context = (PCONTEXT)((PUCHAR)ContextEx + ContextEx->Legacy.Offset);
    return TRUE;
}

BOOL
WINAPI
InitializeContext(
    _Out_writes_bytes_opt_(*ContextLength) PVOID Buffer,
    _In_ DWORD ContextFlags,
    _Out_ PCONTEXT *Context,
    _Inout_ PDWORD ContextLength)
{
    return BasepInitializeContext(Buffer, ContextFlags, Context, ContextLength, ~(ULONG64)0);
}

BOOL
WINAPI
CopyContext(
    _Inout_ PCONTEXT Destination,
    _In_ DWORD ContextFlags,
    _In_ PCONTEXT Source)
{
    NTSTATUS Status = RtlCopyContext(Destination, ContextFlags, Source);

    if (NT_SUCCESS(Status)) return TRUE;
    BaseSetLastNTError(Status);
    return FALSE;
}

PVOID
WINAPI
LocateXStateFeature(
    _In_ PCONTEXT Context,
    _In_ DWORD FeatureId,
    _Out_opt_ PDWORD Length)
{
    if (!(Context->ContextFlags & CONTEXT_ARCHITECTURE)) return NULL;

    if (FeatureId >= XSTATE_AVX)
        return HAS_STATE(Context) ? RtlLocateExtendedFeature((PCONTEXT_EX)(Context + 1), FeatureId, Length) : NULL;

    if (FeatureId == XSTATE_LEGACY_SSE)
    {
        if (Length) *Length = sizeof(M128A) * SSE_REGISTERS;
        return LEGACY_STATE(Context) + FIELD_OFFSET(XSAVE_FORMAT, XmmRegisters);
    }

    if (Length) *Length = FIELD_OFFSET(XSAVE_FORMAT, XmmRegisters);
    return LEGACY_STATE(Context);
}

BOOL
WINAPI
GetXStateFeaturesMask(
    _In_ PCONTEXT Context,
    _Out_ PDWORD64 FeatureMask)
{
    if (!(Context->ContextFlags & CONTEXT_ARCHITECTURE)) return FALSE;

    *FeatureMask = 0;
    if ((Context->ContextFlags & CONTEXT_LEGACY_STATE) == CONTEXT_LEGACY_STATE) *FeatureMask = XSTATE_MASK_LEGACY;
    if (HAS_STATE(Context)) *FeatureMask |= RtlGetExtendedFeaturesMask((PCONTEXT_EX)(Context + 1));
    return TRUE;
}

BOOL
WINAPI
SetXStateFeaturesMask(
    _Inout_ PCONTEXT Context,
    _In_ DWORD64 FeatureMask)
{
    if (!(Context->ContextFlags & CONTEXT_ARCHITECTURE)) return FALSE;

    if (FeatureMask & XSTATE_MASK_LEGACY) Context->ContextFlags |= CONTEXT_LEGACY_STATE;
    if (!HAS_STATE(Context)) return !(FeatureMask & ~(DWORD64)XSTATE_MASK_LEGACY);

    RtlSetExtendedFeaturesMask((PCONTEXT_EX)(Context + 1), FeatureMask);
    return TRUE;
}
