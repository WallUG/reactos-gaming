/*
 * PROJECT:         ReactOS
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Translation of the WDDM commands to the Vulkan commands
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <ndk/umtypes.h>
#include <ntstatus.h>
#include <reactos/rddm/wddm_vulkan.h>

/*
 * The translation of the commands of WDDM to the commands of Vulkan.
 *
 * Each command of WDDM is validated and then written as the record of the
 * Vulkan command that carries it out. The arguments of the record are the
 * values of the command, in the order in which the Vulkan function takes
 * them.
 */

static
NTSTATUS
TranslateFillBuffer(
    _In_ const WDDM_VULKAN_FILL_BUFFER *Fill,
    _Out_ WDDM_VULKAN_COMMAND_RECORD *Record)
{
    /* vkCmdFillBuffer fills Size bytes; a command of size zero has no
     * meaning, and the range has to fit in the buffer. */
    if (Fill->Size == 0)
        return STATUS_INVALID_PARAMETER;
    if (Fill->Offset + Fill->Size < Fill->Offset)
        return STATUS_INVALID_PARAMETER;

    Record->Argument[0] = Fill->Buffer;
    Record->Argument[1] = Fill->Offset;
    Record->Argument[2] = Fill->Size;
    Record->Argument[3] = Fill->Data;

    return STATUS_SUCCESS;
}

static
NTSTATUS
TranslatePipelineBarrier(
    _In_ const WDDM_VULKAN_PIPELINE_BARRIER *Barrier,
    _Out_ WDDM_VULKAN_COMMAND_RECORD *Record)
{
    /* vkCmdPipelineBarrier needs the destination stage: without it the
     * barrier does not order anything. */
    if (Barrier->DstStageMask == 0)
        return STATUS_INVALID_PARAMETER;

    Record->Argument[0] = Barrier->SrcStageMask;
    Record->Argument[1] = Barrier->DstStageMask;
    Record->Argument[2] = Barrier->AccessMask;
    Record->Argument[3] = Barrier->SrcQueueFamilyIndex;
    Record->Argument[4] = Barrier->DstQueueFamilyIndex;

    return STATUS_SUCCESS;
}

static
NTSTATUS
TranslateWriteTimestamp(
    _In_ const WDDM_VULKAN_WRITE_TIMESTAMP *Timestamp,
    _Out_ WDDM_VULKAN_COMMAND_RECORD *Record)
{
    /* vkCmdWriteTimestamp writes into a buffer: without buffer there is
     * nowhere to write it. */
    if (Timestamp->Buffer == 0)
        return STATUS_INVALID_PARAMETER;

    Record->Argument[0] = Timestamp->Buffer;
    Record->Argument[1] = Timestamp->Offset;
    Record->Argument[2] = Timestamp->Value;
    Record->Argument[3] = Timestamp->PipelineStage;

    return STATUS_SUCCESS;
}

NTSTATUS
WddmVulkanTranslateCommand(
    _In_ WDDM_VULKAN_COMMAND_TYPE Type,
    _In_opt_ const VOID *Input,
    _In_ UINT InputSize,
    _Out_ WDDM_VULKAN_COMMAND_RECORD *Record)
{
    NTSTATUS Status;

    if (Record == NULL)
        return STATUS_INVALID_PARAMETER;
    if (Input == NULL)
        return STATUS_INVALID_PARAMETER;

    RtlZeroMemory(Record, sizeof(*Record));

    switch (Type)
    {
        case WDDM_VULKAN_COMMAND_FILL_BUFFER:
            if (InputSize != sizeof(WDDM_VULKAN_FILL_BUFFER))
                return STATUS_INVALID_PARAMETER;
            Status = TranslateFillBuffer(Input, Record);
            break;

        case WDDM_VULKAN_COMMAND_PIPELINE_BARRIER:
            if (InputSize != sizeof(WDDM_VULKAN_PIPELINE_BARRIER))
                return STATUS_INVALID_PARAMETER;
            Status = TranslatePipelineBarrier(Input, Record);
            break;

        case WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP:
            if (InputSize != sizeof(WDDM_VULKAN_WRITE_TIMESTAMP))
                return STATUS_INVALID_PARAMETER;
            Status = TranslateWriteTimestamp(Input, Record);
            break;

        default:
            return STATUS_NOT_SUPPORTED;
    }

    if (!NT_SUCCESS(Status))
        return Status;

    Record->Type = (UINT)Type;
    Record->Size = (UINT)sizeof(*Record);

    return STATUS_SUCCESS;
}

PCSTR
WddmVulkanCommandTypeName(
    _In_ WDDM_VULKAN_COMMAND_TYPE Type)
{
    switch (Type)
    {
        case WDDM_VULKAN_COMMAND_FILL_BUFFER:
            return "FillBuffer";
        case WDDM_VULKAN_COMMAND_PIPELINE_BARRIER:
            return "PipelineBarrier";
        case WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP:
            return "WriteTimestamp";
        default:
            return "Unknown";
    }
}

UINT
WddmVulkanCommandArgumentCount(
    _In_ WDDM_VULKAN_COMMAND_TYPE Type)
{
    switch (Type)
    {
        case WDDM_VULKAN_COMMAND_FILL_BUFFER:
            return 4;
        case WDDM_VULKAN_COMMAND_PIPELINE_BARRIER:
            return 5;
        case WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP:
            return 4;
        default:
            return 0;
    }
}
