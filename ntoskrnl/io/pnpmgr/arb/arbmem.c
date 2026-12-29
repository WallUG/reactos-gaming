/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     PnP manager Root Memory Arbiter
 * COPYRIGHT:   Copyright 2025-2026 Justin Miller <justin.miller@reactos.org>
 */

/* INCLUDES *****************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* GLOBALS *******************************************************************/

extern ARBITER_INSTANCE IopRootMemArbiter;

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

NTSTATUS
NTAPI
IopArbMemUnpackRequirements(
    _In_ PIO_RESOURCE_DESCRIPTOR IoDescriptor,
    _Out_ PUINT64 OutMinimumAddress,
    _Out_ PUINT64 OutMaximumAddress,
    _Out_ PUINT64 OutLength,
    _Out_ PUINT64 OutAlignment)
{
    PAGED_CODE();

    if (!IoDescriptor || !OutMinimumAddress || !OutMaximumAddress || !OutLength || !OutAlignment)
        return STATUS_INVALID_PARAMETER;

    if (IoDescriptor->Type != CmResourceTypeMemory &&
        IoDescriptor->Type != CmResourceTypeMemoryLarge)
    {
        return STATUS_INVALID_PARAMETER;
    }

    *OutLength = RtlIoDecodeMemIoResource(IoDescriptor,
                                          OutAlignment,
                                          OutMinimumAddress,
                                          OutMaximumAddress);
    if (*OutLength != 0 && *OutAlignment == 0)
        *OutAlignment = 1;

    if ((IoDescriptor->Flags & CM_RESOURCE_MEMORY_24) && *OutMaximumAddress > 0xFFFFFFULL)
        *OutMaximumAddress = 0xFFFFFFULL;

    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
IopArbMemPackResource(
    _In_ PIO_RESOURCE_DESCRIPTOR IoDescriptor,
    _In_ UINT64 Start,
    _Out_ PCM_PARTIAL_RESOURCE_DESCRIPTOR CmDescriptor)
{
    UINT64 Length;

    PAGED_CODE();

    if (!IoDescriptor || !CmDescriptor)
        return STATUS_INVALID_PARAMETER;

    if (IoDescriptor->Type != CmResourceTypeMemory &&
        IoDescriptor->Type != CmResourceTypeMemoryLarge)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Length = RtlIoDecodeMemIoResource(IoDescriptor, NULL, NULL, NULL);
    CmDescriptor->ShareDisposition = IoDescriptor->ShareDisposition;
    CmDescriptor->Flags = IoDescriptor->Flags;

    return RtlCmEncodeMemIoResource(CmDescriptor, IoDescriptor->Type, Length, Start);
}

NTSTATUS
NTAPI
IopArbMemUnpackResource(
    _In_ PCM_PARTIAL_RESOURCE_DESCRIPTOR CmDescriptor,
    _Out_ PUINT64 Start,
    _Out_ PUINT64 OutLength)
{
    PAGED_CODE();

    if (!CmDescriptor || !Start || !OutLength)
        return STATUS_INVALID_PARAMETER;

    if (CmDescriptor->Type != CmResourceTypeMemory &&
        CmDescriptor->Type != CmResourceTypeMemoryLarge)
    {
        return STATUS_INVALID_PARAMETER;
    }

    *OutLength = RtlCmDecodeMemIoResource(CmDescriptor, Start);
    return STATUS_SUCCESS;
}

INT32
NTAPI
IopArbMemScoreRequirement(
    _In_ PIO_RESOURCE_DESCRIPTOR IoDescriptor)
{
    UINT64 Minimum, Maximum, Length, Alignment;
    UINT64 Start, Rem, Score;

    PAGED_CODE();

    if (!IoDescriptor)
        return -1;

    if (IoDescriptor->Type != CmResourceTypeMemory &&
        IoDescriptor->Type != CmResourceTypeMemoryLarge)
    {
        return -1;
    }

    Length = RtlIoDecodeMemIoResource(IoDescriptor, &Alignment, &Minimum, &Maximum);
    if ((IoDescriptor->Flags & CM_RESOURCE_MEMORY_24) && Maximum > 0xFFFFFFULL)
        Maximum = 0xFFFFFFULL;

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

NTSTATUS
NTAPI
IopArbMemInitialize(VOID)
{
    NTSTATUS Status = STATUS_UNSUCCESSFUL;

    PAGED_CODE();
    IopRootMemArbiter.Name = L"RootMemory";
    IopRootMemArbiter.UnpackRequirement = IopArbMemUnpackRequirements;
    IopRootMemArbiter.PackResource = IopArbMemPackResource;
    IopRootMemArbiter.UnpackResource = IopArbMemUnpackResource;
    IopRootMemArbiter.ScoreRequirement = IopArbMemScoreRequirement;

    Status = ArbiterLibInitializeInstance(&IopRootMemArbiter,
                                          NULL,
                                          CmResourceTypeMemory,
                                          IopRootMemArbiter.Name,
                                          L"Root",
                                          NULL);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("IopArbMemInitialize: Failed with %X", Status);
    }

    return Status;
}
