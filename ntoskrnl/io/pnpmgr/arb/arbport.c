/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     PnP manager Root Port Arbiter
 * COPYRIGHT:   Copyright 2025-2026 Justin Miller <justin.miller@reactos.org>
 */

/* INCLUDES *****************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* GLOBALS *******************************************************************/

extern ARBITER_INSTANCE IopRootPortArbiter;

#if (NTDDI_VERSION < NTDDI_VISTA)
ULONGLONG
NTAPI
RtlIoDecodeMemIoResource(
    _In_ PIO_RESOURCE_DESCRIPTOR Descriptor,
    _Out_opt_ PULONGLONG Alignment,
    _Out_opt_ PULONGLONG MinimumAddress,
    _Out_opt_ PULONGLONG MaximumAddress);

ULONGLONG
NTAPI
RtlCmDecodeMemIoResource(
    _In_ PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor,
    _Out_opt_ PULONGLONG Start);

NTSTATUS
NTAPI
RtlCmEncodeMemIoResource(
    _In_ PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor,
    _In_ UCHAR Type,
    _In_ ULONGLONG Length,
    _In_ ULONGLONG Start);
#endif

/* FUNCTIONS *****************************************************************/

static
UINT64
IopPortGetAliasStride(
    _In_ USHORT Flags)
{
    if (Flags & CM_RESOURCE_PORT_10_BIT_DECODE)
        return 0x400ULL;

    if (Flags & CM_RESOURCE_PORT_12_BIT_DECODE)
        return 0x1000ULL;

    return 0ULL;
}

NTSTATUS
NTAPI
IopPortMemUnpackRequirements(
    _In_ PIO_RESOURCE_DESCRIPTOR IoDescriptor,
    _Out_ PUINT64 OutMinimumAddress,
    _Out_ PUINT64 OutMaximumAddress,
    _Out_ PUINT64 OutLength,
    _Out_ PUINT64 OutAlignment)
{
    PAGED_CODE();

    if (!IoDescriptor || !OutMinimumAddress || !OutMaximumAddress || !OutLength || !OutAlignment)
        return STATUS_INVALID_PARAMETER;

    if (IoDescriptor->Type != CmResourceTypePort)
        return STATUS_INVALID_PARAMETER;

    *OutLength = RtlIoDecodeMemIoResource(IoDescriptor,
                                          OutAlignment,
                                          OutMinimumAddress,
                                          OutMaximumAddress);
    if (*OutLength != 0 && *OutAlignment == 0)
        *OutAlignment = 1;

    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
IopPortMemPackResource(
    _In_ PIO_RESOURCE_DESCRIPTOR IoDescriptor,
    _In_ UINT64 Start,
    _Out_ PCM_PARTIAL_RESOURCE_DESCRIPTOR CmDescriptor)
{
    UINT64 Length;

    PAGED_CODE();

    if (!IoDescriptor || !CmDescriptor || IoDescriptor->Type != CmResourceTypePort)
        return STATUS_INVALID_PARAMETER;

    Length = RtlIoDecodeMemIoResource(IoDescriptor, NULL, NULL, NULL);
    CmDescriptor->ShareDisposition = IoDescriptor->ShareDisposition;
    CmDescriptor->Flags = IoDescriptor->Flags;

    return RtlCmEncodeMemIoResource(CmDescriptor, CmResourceTypePort, Length, Start);
}

NTSTATUS
NTAPI
IopPortMemUnpackResource(
    _In_ PCM_PARTIAL_RESOURCE_DESCRIPTOR CmDescriptor,
    _Out_ PUINT64 Start,
    _Out_ PUINT64 OutLength)
{
    PAGED_CODE();

    if (!CmDescriptor || !Start || !OutLength || CmDescriptor->Type != CmResourceTypePort)
        return STATUS_INVALID_PARAMETER;

    *OutLength = RtlCmDecodeMemIoResource(CmDescriptor, Start);
    return STATUS_SUCCESS;
}

INT32
NTAPI
IopPortMemScoreRequirement(
    _In_ PIO_RESOURCE_DESCRIPTOR IoDescriptor)
{
    UINT64 Minimum, Maximum, Length, Alignment;
    UINT64 Start, Rem, Score;

    PAGED_CODE();

    if (!IoDescriptor || IoDescriptor->Type != CmResourceTypePort)
        return -1;

    Length = RtlIoDecodeMemIoResource(IoDescriptor, &Alignment, &Minimum, &Maximum);
    if (Length == 0)
        return 0;

    if (Alignment == 0)
        Alignment = 1;

    Start = Minimum;
    Rem = Start % Alignment;
    if (Rem != 0)
    {
        UINT64 Add = Alignment - Rem;
        if (Start > 0xFFFFFFFFFFFFFFFFULL - Add)
            return -1;
        Start += Add;
    }

    if (Start > Maximum || (Maximum - Start) < (Length - 1))
        return -1;

    Score = ((Maximum - Start) - (Length - 1)) / Alignment + 1;
    return (Score > MAXLONG) ? MAXLONG : (INT32)Score;
}

static
BOOLEAN
NTAPI
IopPortFindSuitableRange(
    _In_ PARBITER_INSTANCE Arbiter,
    _Inout_ PARBITER_ALLOCATION_STATE ArbState)
{
    UINT64 Stride;
    ULONG Flags = 0;

    PAGED_CODE();

    if (!ArbState->CurrentAlternative ||
        !ArbState->CurrentAlternative->Descriptor ||
        ArbState->CurrentAlternative->Length == 0)
    {
        return ArbiterLibFindSuitableRange(Arbiter, ArbState);
    }

    Stride = IopPortGetAliasStride(ArbState->CurrentAlternative->Descriptor->Flags);
    if (Stride == 0)
        return ArbiterLibFindSuitableRange(Arbiter, ArbState);

    if (ArbState->Flags & ARBITER_STATE_FLAG_NULL_CONFLICT_OK)
        Flags |= RTL_RANGE_LIST_NULL_CONFLICT_OK;
    if (ArbState->CurrentAlternative->Flags & ARBITER_ALTERNATIVE_FLAG_SHARED)
        Flags |= RTL_RANGE_LIST_SHARED_OK;

    for (;;)
    {
        UINT64 Offset;
        BOOLEAN AllAvailable = TRUE;

        if (!ArbiterLibFindSuitableRange(Arbiter, ArbState))
            return FALSE;

        for (Offset = Stride; ArbState->End + Offset <= 0xFFFFULL; Offset += Stride)
        {
            BOOLEAN Available = FALSE;
            NTSTATUS Status;

            Status = RtlIsRangeAvailable(Arbiter->PossibleAllocation,
                                         ArbState->Start + Offset,
                                         ArbState->End + Offset,
                                         Flags,
                                         ArbState->RangeAvailableAttributes,
                                         Arbiter->ConflictCallbackContext,
                                         Arbiter->ConflictCallback,
                                         &Available);
            if (!NT_SUCCESS(Status) || !Available)
            {
                AllAvailable = FALSE;
                break;
            }
        }

        if (AllAvailable)
            return TRUE;

        if (ArbState->Start <= ArbState->CurrentMinimum)
            return FALSE;

        ArbState->CurrentMaximum = ArbState->Start - 1;
    }
}

static
VOID
NTAPI
IopPortAddAllocation(
    _In_ PARBITER_INSTANCE Arbiter,
    _Inout_ PARBITER_ALLOCATION_STATE ArbState)
{
    UINT64 Stride, Offset;
    ULONG Flags = RTL_RANGE_LIST_ADD_IF_CONFLICT;
    PVOID Owner;

    PAGED_CODE();

    ArbiterLibAddAllocation(Arbiter, ArbState);

    if (!ArbState->CurrentAlternative ||
        !ArbState->CurrentAlternative->Descriptor ||
        ArbState->CurrentAlternative->Length == 0)
    {
        return;
    }

    Stride = IopPortGetAliasStride(ArbState->CurrentAlternative->Descriptor->Flags);
    if (Stride == 0)
        return;

    if (ArbState->CurrentAlternative->Flags & ARBITER_ALTERNATIVE_FLAG_SHARED)
        Flags |= RTL_RANGE_LIST_ADD_SHARED;

    Owner = ArbState->Entry ? ArbState->Entry->PhysicalDeviceObject : NULL;
    for (Offset = Stride; ArbState->End + Offset <= 0xFFFFULL; Offset += Stride)
    {
        RtlAddRange(Arbiter->PossibleAllocation,
                    ArbState->Start + Offset,
                    ArbState->End + Offset,
                    ArbState->RangeAttributes,
                    Flags,
                    NULL,
                    Owner);
    }
}

static
VOID
NTAPI
IopPortBacktrackAllocation(
    _In_ PARBITER_INSTANCE Arbiter,
    _Inout_ PARBITER_ALLOCATION_STATE ArbState)
{
    PAGED_CODE();

    if (ArbState->CurrentAlternative &&
        ArbState->CurrentAlternative->Descriptor &&
        ArbState->CurrentAlternative->Length != 0)
    {
        UINT64 Stride = IopPortGetAliasStride(ArbState->CurrentAlternative->Descriptor->Flags);
        if (Stride != 0)
        {
            PVOID Owner = ArbState->Entry ? ArbState->Entry->PhysicalDeviceObject : NULL;
            UINT64 Offset;

            for (Offset = Stride; ArbState->End + Offset <= 0xFFFFULL; Offset += Stride)
            {
                RtlDeleteRange(Arbiter->PossibleAllocation,
                               ArbState->Start + Offset,
                               ArbState->End + Offset,
                               Owner);
            }
        }
    }

    ArbiterLibBacktrackAllocation(Arbiter, ArbState);
}

NTSTATUS
NTAPI
IopArbPortInitialize(VOID)
{
    NTSTATUS Status = STATUS_UNSUCCESSFUL;

    PAGED_CODE();
    IopRootPortArbiter.Name = L"RootPort";
    IopRootPortArbiter.UnpackRequirement = IopPortMemUnpackRequirements;
    IopRootPortArbiter.PackResource = IopPortMemPackResource;
    IopRootPortArbiter.UnpackResource = IopPortMemUnpackResource;
    IopRootPortArbiter.ScoreRequirement = IopPortMemScoreRequirement;
    IopRootPortArbiter.FindSuitableRange = IopPortFindSuitableRange;
    IopRootPortArbiter.AddAllocation = IopPortAddAllocation;
    IopRootPortArbiter.BacktrackAllocation = IopPortBacktrackAllocation;

    Status = ArbiterLibInitializeInstance(&IopRootPortArbiter,
                                          NULL,
                                          CmResourceTypePort,
                                          IopRootPortArbiter.Name,
                                          L"Root",
                                          NULL);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("IopArbPortInitialize: Failed with %X", Status);
    }

    return Status;
}
