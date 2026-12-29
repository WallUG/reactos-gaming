/*
 * PROJECT:         ReactOS
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Translation of the WDDM commands to the Vulkan commands
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#ifndef WDDM_VULKAN_H
#define WDDM_VULKAN_H

/*
 * It has to be included after windows.h (user mode) or ntddk.h (kernel mode):
 * the types it uses (UINT, UINT32, UINT64, VOID) come from there. NTSTATUS
 * comes from ndk/umtypes.h in user mode and from ntddk.h in kernel mode.
 *
 * The translation of the commands of WDDM to the commands of Vulkan (the
 * segment R7, item D-1 of docs/nt6/WDDM-ROADMAP.md).
 *
 * The kernel of this tree has no command engine (the command list is not
 * executed by any miniport yet), so the translation is the part that can be
 * built and checked without a GPU: it turns a command of WDDM into the record
 * of the Vulkan command that would carry it out.
 */

/* The commands of WDDM that the translation knows. */
typedef enum
{
    WDDM_VULKAN_COMMAND_FILL_BUFFER = 1,
    WDDM_VULKAN_COMMAND_PIPELINE_BARRIER = 2,
    WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP = 3
} WDDM_VULKAN_COMMAND_TYPE;

/*
 * WDDM_FILL_BUFFER translated to vkCmdFillBuffer(buffer, offset, size, data).
 */
typedef struct
{
    UINT64 Buffer;
    UINT64 Offset;
    UINT64 Size;
    UINT32 Data;
} WDDM_VULKAN_FILL_BUFFER;

/*
 * WDDM_PIPELINE_BARRIER translated to vkCmdPipelineBarrier(srcStageMask,
 * dstStageMask, dependencyFlags, memoryBarrierCount, pMemoryBarriers, ...).
 */
typedef struct
{
    UINT32 SrcStageMask;
    UINT32 DstStageMask;
    UINT32 AccessMask;
    UINT32 SrcQueueFamilyIndex;
    UINT32 DstQueueFamilyIndex;
} WDDM_VULKAN_PIPELINE_BARRIER;

/*
 * WDDM_WRITE_TIMESTAMP translated to vkCmdWriteTimestamp(pipelineStage, ...).
 */
typedef struct
{
    UINT64 Buffer;
    UINT64 Offset;
    UINT64 Value;
    UINT32 PipelineStage;
} WDDM_VULKAN_WRITE_TIMESTAMP;

/*
 * The record of a translated command: the type, the size of the whole record
 * and the arguments. It is what the extension VK_REACTOS_wddm_debug exposes
 * (the name of the extension is in dll/vulkan/wddm_icd/wddm_icd.h).
 */
#define WDDM_VULKAN_COMMAND_MAX_ARGUMENTS 8

typedef struct
{
    UINT Type;
    UINT Size;
    UINT64 Argument[WDDM_VULKAN_COMMAND_MAX_ARGUMENTS];
} WDDM_VULKAN_COMMAND_RECORD;

/*
 * Translates one command of WDDM into its record of Vulkan.
 *
 * - Input is the command of WDDM, whose type says what it is and whose size
 *   has to be the size of the structure of that type.
 * - Output is the record of the Vulkan command.
 *
 * Returns STATUS_SUCCESS, STATUS_INVALID_PARAMETER (the command is malformed
 * or its size does not match) or STATUS_NOT_SUPPORTED (the command has no
 * translation yet).
 */
NTSTATUS WddmVulkanTranslateCommand(
    _In_ WDDM_VULKAN_COMMAND_TYPE Type,
    _In_opt_ const VOID *Input,
    _In_ UINT InputSize,
    _Out_ WDDM_VULKAN_COMMAND_RECORD *Record);

/* The name of the command, for the debug extension. */
PCSTR WddmVulkanCommandTypeName(
    _In_ WDDM_VULKAN_COMMAND_TYPE Type);

/* How many arguments the record of that command has. */
UINT WddmVulkanCommandArgumentCount(
    _In_ WDDM_VULKAN_COMMAND_TYPE Type);

#endif /* WDDM_VULKAN_H */
