/*
 * PROJECT:         ReactOS
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Internal interface of the Vulkan ICD over WDDM (R7, D-1)
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#ifndef WDDM_ICD_INTERNAL_H
#define WDDM_ICD_INTERNAL_H

/*
 * The public interface of the ICD lives in sdk/include/reactos/rddm/wddm_icd.h:
 * this header only has what el ICD necesita por dentro (los objetos simulados
 * y sus limites).
 */

#include <reactos/rddm/wddm_icd.h>

/*
 * The magic that the loader of Vulkan puts in the first field of a dispatchable
 * object (0x01CDC0DE). Los objetos simulados del ICD lo llevan, para que un
 * cargador real los reconozca cuando el ICD sea el que se registre.
 */
#define WDDM_ICD_LOADER_MAGIC 0x01CDC0DEULL

/* How many devices, command buffers and fences the ICD can have at the same time. */
#define WDDM_ICD_MAX_DEVICES         4
#define WDDM_ICD_MAX_COMMAND_BUFFERS 4
#define WDDM_ICD_MAX_FENCES          8

typedef struct WDDM_ICD_COMMAND_BUFFER WDDM_ICD_COMMAND_BUFFER;
typedef struct WDDM_ICD_DEVICE WDDM_ICD_DEVICE;

/* A command buffer of WDDM simulado: los comandos ya traducidos. */
struct WDDM_ICD_COMMAND_BUFFER
{
    UINT64 LoaderMagic;
    WDDM_VULKAN_COMMAND_RECORD Records[WDDM_ICD_MAX_RECORDED_COMMANDS];
    UINT RecordCount;
};

/* The object of synchronization that backs a fence. */
typedef struct
{
    UINT32 SyncObject;
    UINT32 Signaled;
} WDDM_ICD_FENCE;

/* A device of WDDM simulado. */
struct WDDM_ICD_DEVICE
{
    UINT64 LoaderMagic;
    WDDM_ICD_DEVICE_INFO Info;
    WDDM_ICD_SUBMIT_STATS Stats;
    WDDM_ICD_COMMAND_BUFFER *Buffers[WDDM_ICD_MAX_COMMAND_BUFFERS];
    UINT BufferCount;
    WDDM_ICD_FENCE Fences[WDDM_ICD_MAX_FENCES];
    UINT FenceCount;
};

#endif /* WDDM_ICD_INTERNAL_H */
