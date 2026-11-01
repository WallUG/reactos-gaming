/*
 * PROJECT:         ReactOS
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Public interface of the Vulkan ICD over WDDM (R7, D-1)
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#ifndef WDDM_ICD_H
#define WDDM_ICD_H

#include "wine/vulkan.h"

/*
 * The commands of WDDM that the ICD builds come from the nucleo de traduccion
 * (sdk/include/reactos/rddm/wddm_vulkan.h), que es la unica fuente de verdad
 * del tipo de comando y de su registro.
 */
#include <reactos/rddm/wddm_vulkan.h>

/*
 * The header of Khronos of this tree does not define the attributes of the
 * API: the ICD only needs them to be empty.
 */
#ifndef VKAPI_ATTR
#define VKAPI_ATTR
#endif

/*
 * The interface of an ICD of Vulkan with the loader: the three functions that
 * the loader looks up in the module of the ICD. The version of the interface
 * that this ICD speaks is the 5, the last one that the loader of Khronos
 * defines.
 */
#define WDDM_ICD_LOADER_INTERFACE_VERSION        5
#define WDDM_ICD_MIN_LOADER_INTERFACE_VERSION    1

typedef VkResult (VKAPI_PTR *PFN_vk_icdNegotiateLoaderICDInterfaceVersion)(uint32_t *pVersion);
typedef void (VKAPI_PTR *PFN_vk_icdGetInstanceProcAddr)(VkInstance instance,
                                                        const char *pName,
                                                        PFN_vkVoidFunction *pFunction);
typedef void (VKAPI_PTR *PFN_vk_icdGetPhysicalDeviceProcAddr)(VkInstance instance,
                                                              const char *pName,
                                                              PFN_vkVoidFunction *pFunction);

/*
 * The extension of the ICD that lets an application see what the ICD did with
 * the commands of Vulkan: the list of WDDM commands that a command buffer
 * holds, the counters of the submissions of the device and the handles of
 * WDDM that the device uses. It exists because the kernel of this tree has no
 * command engine (the command list is not executed by any miniport yet), so
 * the translation of the ICD and the objects of the kernel are the only things
 * that can be observed from user mode.
 */
#define WDDM_ICD_EXTENSION_NAME          "VK_REACTOS_wddm_debug"
#define WDDM_ICD_EXTENSION_SPEC_VERSION  1

/* The counters of the submissions of a device. */
typedef struct
{
    UINT SubmitCount;      /* The submissions since the device was created. */
    UINT CommandCount;     /* The commands of the last submission. */
    UINT TotalCommandCount;/* The commands of all the submissions. */
} WDDM_ICD_SUBMIT_STATS;

/*
 * The objects of WDDM that the device of the ICD uses: the adapter, the
 * device and the context of the queue. An application can check them against
 * the kernel with the calls D3DKMT of gdi32.dll.
 */
typedef struct
{
    UINT32 Adapter;        /* The handle of the adapter (D3DKMT_HANDLE). */
    UINT32 Device;         /* The handle of the device (D3DKMT_HANDLE). */
    UINT32 Context;        /* The handle of the context of the queue. */
    UINT32 ContextPriority;/* The priority of the context in the scheduler. */
} WDDM_ICD_DEVICE_INFO;

/*
 * The object of synchronization of WDDM that backs a fence of Vulkan and the
 * state of the fence.
 */
typedef struct
{
    UINT32 SyncObject;     /* The handle of the object (D3DKMT_HANDLE). */
    UINT32 Signaled;       /* Whether the fence is signaled. */
} WDDM_ICD_FENCE_INFO;

/*
 * The commands that a command buffer holds. The caller says how many commands
 * it can take; if it asks for more than the buffer has, the count that comes
 * back is the one of the buffer and VK_INCOMPLETE is returned.
 */
typedef VkResult (VKAPI_PTR *PFN_vkReactosWddmGetRecordedCommands)(VkDevice device,
                                                                    VkCommandBuffer commandBuffer,
                                                                    uint32_t *pCommandCount,
                                                                    WDDM_VULKAN_COMMAND_RECORD *pCommands);

/* The counters of the submissions of the device. */
typedef VkResult (VKAPI_PTR *PFN_vkReactosWddmGetSubmitStats)(VkDevice device,
                                                               WDDM_ICD_SUBMIT_STATS *pStats);

/* The objects of WDDM that the device uses. */
typedef VkResult (VKAPI_PTR *PFN_vkReactosWddmGetDeviceInfo)(VkDevice device,
                                                              WDDM_ICD_DEVICE_INFO *pInfo);

/* The object of synchronization that backs a fence and the state of the fence. */
typedef VkResult (VKAPI_PTR *PFN_vkReactosWddmGetFenceInfo)(VkDevice device,
                                                             VkFence fence,
                                                             WDDM_ICD_FENCE_INFO *pInfo);

#endif /* WDDM_ICD_H */
