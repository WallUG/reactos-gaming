/*
 * PROJECT:         ReactOS
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Public interface of the Vulkan ICD over WDDM (R7, D-1)
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#ifndef WDDM_ICD_H
#define WDDM_ICD_H

/*
 * It has to be included after windows.h (user mode) or ntddk.h (kernel mode):
 * the types it uses (UINT, UINT32, UINT64, VOID, PCSTR, NTSTATUS) come from
 * there. The types of Vulkan come from the header of Khronos of this tree
 * (sdk/include/wine/vulkan.h).
 *
 * The interface of the ICD de Vulkan sobre WDDM (el segmento R7, el item D-1 de
 * docs/nt6/WDDM-ROADMAP.md):
 *
 * - La interfaz con el cargador de Vulkan: las tres funciones que el cargador
 *   busca en el modulo del ICD (la version 5 de la interfaz).
 * - La extension de depuracion VK_REACTOS_wddm_debug, que expone lo que el
 *   ICD ha hecho con los comandos de WDDM.
 *
 * El ICD de este arbol no crea instancia ni dispositivo de Vulkan reales (el
 * arbol no tiene cargador de Vulkan ni miniport de WDDM que ejecute la cola de
 * comandos): su trabajo es la interfaz del cargador y la simulacion de los
 * objetos de WDDM, cuya traduccion la hace el nucleo de traduccion
 * (reactos/rddm/wddm_vulkan.h).
 */

#include <wine/vulkan.h>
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
 * The adapter that the ICD exposes. It is the adapter of display of the
 * kernel, but its identifiers are constants of the ICD itself: the kernel of
 * this tree has no miniport to open an adapter with (deviation D70).
 */
typedef struct
{
    UINT32 Adapter;        /* The handle of the adapter (D3DKMT_HANDLE). */
    UINT32 DeviceCount;    /* How many devices the adapter has. */
    UINT32 DriverVersion;  /* The version of the driver of WDDM. */
    UINT32 VendorId;       /* The identifier of the vendor. */
    UINT32 DeviceId;       /* The identifier of the device. */
} WDDM_ICD_ADAPTER_INFO;

/* How many commands a simulated command buffer can hold. */
#define WDDM_ICD_MAX_RECORDED_COMMANDS 64

/*
 * The commands that a command buffer holds. The caller says how many commands
 * it can take; on output it gets how many commands the buffer holds. If the
 * buffer of the caller was too small, the commands that fit are copied and
 * VK_INCOMPLETE is returned.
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

/* The adapter that the ICD exposes (nivel de dispositivo fisico). */
typedef VkResult (VKAPI_PTR *PFN_vkReactosWddmGetAdapterInfo)(WDDM_ICD_ADAPTER_INFO *pInfo);

/*
 * The creation of the objects simulados. They are lo que hace falta para
 * poder observar la traduccion: un dispositivo, un command buffer donde se
 * registran los comandos de WDDM y un fence.
 */
typedef VkDevice (VKAPI_PTR *PFN_vkReactosWddmCreateDevice)(WDDM_ICD_DEVICE_INFO *pInfo);
typedef void (VKAPI_PTR *PFN_vkReactosWddmDestroyDevice)(VkDevice device);
typedef VkCommandBuffer (VKAPI_PTR *PFN_vkReactosWddmCreateCommandBuffer)(VkDevice device);
typedef void (VKAPI_PTR *PFN_vkReactosWddmDestroyCommandBuffer)(VkDevice device,
                                                                VkCommandBuffer commandBuffer);
typedef VkResult (VKAPI_PTR *PFN_vkReactosWddmRecordCommand)(VkDevice device,
                                                              VkCommandBuffer commandBuffer,
                                                              WDDM_VULKAN_COMMAND_TYPE Type,
                                                              const VOID *pInput,
                                                              UINT InputSize);
typedef VkResult (VKAPI_PTR *PFN_vkReactosWddmSubmit)(VkDevice device,
                                                      VkCommandBuffer commandBuffer);
typedef VkFence (VKAPI_PTR *PFN_vkReactosWddmCreateFence)(VkDevice device);
typedef void (VKAPI_PTR *PFN_vkReactosWddmDestroyFence)(VkDevice device,
                                                         VkFence fence);

#endif /* WDDM_ICD_H */
