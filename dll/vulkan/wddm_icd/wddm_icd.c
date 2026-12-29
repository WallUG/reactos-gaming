/*
 * PROJECT:         ReactOS
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         The Vulkan ICD over WDDM (R7, D-1)
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

/*
 * The status codes come from the NDK (ndk/umtypes.h), not from windows.h: the
 * two of them define the same codes and windows.h has to be told to leave them
 * alone.
 */
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ndk/umtypes.h>
#include <ntstatus.h>
#include <string.h>

#include "wddm_icd.h"

/*
 * The ICD de Vulkan sobre WDDM.
 *
 * An ICD of Vulkan is a DLL that the loader of Vulkan loads and that it calls
 * through three entry points: the negotiation of the version of the interface
 * and the two functions to look up the functions of Vulkan. This ICD speaks the
 * version 5 of that interface.
 *
 * The tree has no loader of Vulkan and no miniport of WDDM that executes the
 * queue of commands, so this ICD does NOT create a real VkInstance or a real
 * VkDevice and it does not present anything (that is the E6.15c). What it does
 * is:
 *
 * - Answer the loader with the three functions of the interface.
 * - Expose the extension VK_REACTOS_wddm_debug, with which an application can
 *   see the commands of WDDM that a command buffer holds once they have been
 *   translated. The translation itself is NOT done here: it is done by the
 *   nucleo de traduccion (sdk/lib/wddm_vulkan), which is the single source of
 *   truth for it.
 *
 * The objects of WDDM that the extension exposes (the adapter, the device, the
 * context and the fences) are simulated: their handles are constants of the
 * ICD, because the kernel of this tree has no miniport to open an adapter
 * with (deviation D70).
 */

/* The adapter that the ICD exposes (deviation D70). */
static const WDDM_ICD_ADAPTER_INFO WddmIcdAdapterInfo =
{
    1,              /* Adapter */
    1,              /* DeviceCount */
    0x00060000,     /* DriverVersion */
    0,              /* VendorId */
    0               /* DeviceId */
};

/* The handles of WDDM that the ICD assigns to the simulated objects. */
#define WDDM_ICD_SIMULATED_DEVICE_HANDLE   2
#define WDDM_ICD_SIMULATED_CONTEXT_HANDLE  3
#define WDDM_ICD_SIMULATED_FENCE_BASE      0x100

/* The state of the ICD: the devices that are alive and the lock that guards it. */
static CRITICAL_SECTION WddmIcdLock;
static WDDM_ICD_DEVICE *WddmIcdDevices[WDDM_ICD_MAX_DEVICES];
static UINT WddmIcdDeviceCount;

/* A function of the ICD, with the name by which the loader looks it up. */
typedef struct
{
    const char *Name;
    PFN_vkVoidFunction Function;
} WDDM_ICD_FUNCTION;

static
WDDM_ICD_DEVICE *
WddmIcdFindDevice(
    _In_ VkDevice Device)
{
    UINT Index;

    if (Device == NULL)
        return NULL;

    for (Index = 0; Index < WddmIcdDeviceCount; Index++)
    {
        if (WddmIcdDevices[Index] == (WDDM_ICD_DEVICE *)Device)
            return WddmIcdDevices[Index];
    }

    return NULL;
}

static
WDDM_ICD_COMMAND_BUFFER *
WddmIcdFindCommandBuffer(
    _In_opt_ WDDM_ICD_DEVICE *Device,
    _In_ VkCommandBuffer CommandBuffer)
{
    UINT Index;

    if (Device == NULL || CommandBuffer == NULL)
        return NULL;

    for (Index = 0; Index < Device->BufferCount; Index++)
    {
        if (Device->Buffers[Index] == (WDDM_ICD_COMMAND_BUFFER *)CommandBuffer)
            return Device->Buffers[Index];
    }

    return NULL;
}

static
VkResult
WddmIcdStatusToResult(
    _In_ NTSTATUS Status)
{
    if (NT_SUCCESS(Status))
        return VK_SUCCESS;
    if (Status == STATUS_INVALID_PARAMETER)
        return VK_ERROR_INITIALIZATION_FAILED;
    if (Status == STATUS_NOT_SUPPORTED)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    if (Status == STATUS_INSUFFICIENT_RESOURCES)
        return VK_ERROR_OUT_OF_HOST_MEMORY;

    return VK_ERROR_DEVICE_LOST;
}

/*
 * The extension VK_REACTOS_wddm_debug.
 */

static
VKAPI_ATTR VkResult VKAPI_CALL
WddmIcdGetAdapterInfo(
    _Out_ WDDM_ICD_ADAPTER_INFO *pInfo)
{
    if (pInfo == NULL)
        return VK_ERROR_INITIALIZATION_FAILED;

    *pInfo = WddmIcdAdapterInfo;

    return VK_SUCCESS;
}

static
VKAPI_ATTR VkDevice VKAPI_CALL
WddmIcdCreateDevice(
    _Out_opt_ WDDM_ICD_DEVICE_INFO *pInfo)
{
    WDDM_ICD_DEVICE *Device;

    EnterCriticalSection(&WddmIcdLock);

    if (WddmIcdDeviceCount >= WDDM_ICD_MAX_DEVICES)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return NULL;
    }

    Device = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Device));
    if (Device == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return NULL;
    }

    Device->LoaderMagic = WDDM_ICD_LOADER_MAGIC;
    Device->Info.Adapter = WddmIcdAdapterInfo.Adapter;
    Device->Info.Device = WDDM_ICD_SIMULATED_DEVICE_HANDLE;
    Device->Info.Context = WDDM_ICD_SIMULATED_CONTEXT_HANDLE;
    Device->Info.ContextPriority = 0;

    WddmIcdDevices[WddmIcdDeviceCount++] = Device;

    if (pInfo != NULL)
        *pInfo = Device->Info;

    LeaveCriticalSection(&WddmIcdLock);

    return (VkDevice)Device;
}

static
VKAPI_ATTR void VKAPI_CALL
WddmIcdDestroyDevice(
    _In_ VkDevice Device)
{
    UINT Index, Other;

    EnterCriticalSection(&WddmIcdLock);

    for (Index = 0; Index < WddmIcdDeviceCount; Index++)
    {
        WDDM_ICD_DEVICE *Existing = WddmIcdDevices[Index];

        if (Existing != (WDDM_ICD_DEVICE *)Device)
            continue;

        for (Other = 0; Other < Existing->BufferCount; Other++)
        {
            if (Existing->Buffers[Other] != NULL)
                HeapFree(GetProcessHeap(), 0, Existing->Buffers[Other]);
        }

        for (Other = Index + 1; Other < WddmIcdDeviceCount; Other++)
            WddmIcdDevices[Other - 1] = WddmIcdDevices[Other];

        WddmIcdDeviceCount--;
        HeapFree(GetProcessHeap(), 0, Existing);
        break;
    }

    LeaveCriticalSection(&WddmIcdLock);
}

static
VKAPI_ATTR VkCommandBuffer VKAPI_CALL
WddmIcdCreateCommandBuffer(
    _In_ VkDevice Device)
{
    WDDM_ICD_DEVICE *WddmDevice;
    WDDM_ICD_COMMAND_BUFFER *Buffer;

    EnterCriticalSection(&WddmIcdLock);

    WddmDevice = WddmIcdFindDevice(Device);
    if (WddmDevice == NULL || WddmDevice->BufferCount >= WDDM_ICD_MAX_COMMAND_BUFFERS)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return NULL;
    }

    Buffer = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Buffer));
    if (Buffer == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return NULL;
    }

    Buffer->LoaderMagic = WDDM_ICD_LOADER_MAGIC;
    WddmDevice->Buffers[WddmDevice->BufferCount++] = Buffer;

    LeaveCriticalSection(&WddmIcdLock);

    return (VkCommandBuffer)Buffer;
}

static
VKAPI_ATTR void VKAPI_CALL
WddmIcdDestroyCommandBuffer(
    _In_ VkDevice Device,
    _In_ VkCommandBuffer CommandBuffer)
{
    WDDM_ICD_DEVICE *WddmDevice;
    UINT Index, Other;

    EnterCriticalSection(&WddmIcdLock);

    WddmDevice = WddmIcdFindDevice(Device);
    if (WddmDevice == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return;
    }

    for (Index = 0; Index < WddmDevice->BufferCount; Index++)
    {
        WDDM_ICD_COMMAND_BUFFER *Existing = WddmDevice->Buffers[Index];

        if (Existing != (WDDM_ICD_COMMAND_BUFFER *)CommandBuffer)
            continue;

        for (Other = Index + 1; Other < WddmDevice->BufferCount; Other++)
            WddmDevice->Buffers[Other - 1] = WddmDevice->Buffers[Other];

        WddmDevice->BufferCount--;
        HeapFree(GetProcessHeap(), 0, Existing);
        break;
    }

    LeaveCriticalSection(&WddmIcdLock);
}

static
VKAPI_ATTR VkResult VKAPI_CALL
WddmIcdRecordCommand(
    _In_ VkDevice Device,
    _In_ VkCommandBuffer CommandBuffer,
    _In_ WDDM_VULKAN_COMMAND_TYPE Type,
    _In_opt_ const VOID *pInput,
    _In_ UINT InputSize)
{
    WDDM_ICD_COMMAND_BUFFER *Buffer;
    NTSTATUS Status;

    EnterCriticalSection(&WddmIcdLock);

    Buffer = WddmIcdFindCommandBuffer(WddmIcdFindDevice(Device), CommandBuffer);
    if (Buffer == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    if (Buffer->RecordCount >= WDDM_ICD_MAX_RECORDED_COMMANDS)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }

    /* The translation is the one of the nucleo, not a copy of it. */
    Status = WddmVulkanTranslateCommand(Type,
                                        pInput,
                                        InputSize,
                                        &Buffer->Records[Buffer->RecordCount]);
    if (!NT_SUCCESS(Status))
    {
        LeaveCriticalSection(&WddmIcdLock);
        return WddmIcdStatusToResult(Status);
    }

    Buffer->RecordCount++;

    LeaveCriticalSection(&WddmIcdLock);

    return VK_SUCCESS;
}

static
VKAPI_ATTR VkResult VKAPI_CALL
WddmIcdSubmit(
    _In_ VkDevice Device,
    _In_ VkCommandBuffer CommandBuffer)
{
    WDDM_ICD_DEVICE *WddmDevice;
    WDDM_ICD_COMMAND_BUFFER *Buffer;

    EnterCriticalSection(&WddmIcdLock);

    WddmDevice = WddmIcdFindDevice(Device);
    Buffer = WddmIcdFindCommandBuffer(WddmDevice, CommandBuffer);
    if (Buffer == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    WddmDevice->Stats.SubmitCount++;
    WddmDevice->Stats.CommandCount = Buffer->RecordCount;
    WddmDevice->Stats.TotalCommandCount += Buffer->RecordCount;

    LeaveCriticalSection(&WddmIcdLock);

    return VK_SUCCESS;
}

static
VKAPI_ATTR VkResult VKAPI_CALL
WddmIcdGetRecordedCommands(
    _In_ VkDevice Device,
    _In_ VkCommandBuffer CommandBuffer,
    _Inout_ uint32_t *pCommandCount,
    _Out_writes_bytes_opt_(*pCommandCount * sizeof(WDDM_VULKAN_COMMAND_RECORD))
        WDDM_VULKAN_COMMAND_RECORD *pCommands)
{
    WDDM_ICD_COMMAND_BUFFER *Buffer;
    uint32_t Requested, Total, Copied;

    if (pCommandCount == NULL)
        return VK_ERROR_INITIALIZATION_FAILED;

    EnterCriticalSection(&WddmIcdLock);

    Buffer = WddmIcdFindCommandBuffer(WddmIcdFindDevice(Device), CommandBuffer);
    if (Buffer == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    Requested = *pCommandCount;
    Total = (uint32_t)Buffer->RecordCount;

    /* On output the caller gets how many commands the buffer holds. */
    *pCommandCount = Total;

    if (pCommands == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_SUCCESS;
    }

    Copied = (Requested < Total) ? Requested : Total;
    if (Copied > 0)
    {
        CopyMemory(pCommands,
                   Buffer->Records,
                   Copied * sizeof(WDDM_VULKAN_COMMAND_RECORD));
    }

    LeaveCriticalSection(&WddmIcdLock);

    return (Copied < Total) ? VK_INCOMPLETE : VK_SUCCESS;
}

static
VKAPI_ATTR VkResult VKAPI_CALL
WddmIcdGetSubmitStats(
    _In_ VkDevice Device,
    _Out_ WDDM_ICD_SUBMIT_STATS *pStats)
{
    WDDM_ICD_DEVICE *WddmDevice;

    if (pStats == NULL)
        return VK_ERROR_INITIALIZATION_FAILED;

    EnterCriticalSection(&WddmIcdLock);

    WddmDevice = WddmIcdFindDevice(Device);
    if (WddmDevice == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    *pStats = WddmDevice->Stats;

    LeaveCriticalSection(&WddmIcdLock);

    return VK_SUCCESS;
}

static
VKAPI_ATTR VkResult VKAPI_CALL
WddmIcdGetDeviceInfo(
    _In_ VkDevice Device,
    _Out_ WDDM_ICD_DEVICE_INFO *pInfo)
{
    WDDM_ICD_DEVICE *WddmDevice;

    if (pInfo == NULL)
        return VK_ERROR_INITIALIZATION_FAILED;

    EnterCriticalSection(&WddmIcdLock);

    WddmDevice = WddmIcdFindDevice(Device);
    if (WddmDevice == NULL)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    *pInfo = WddmDevice->Info;

    LeaveCriticalSection(&WddmIcdLock);

    return VK_SUCCESS;
}

static
VKAPI_ATTR VkFence VKAPI_CALL
WddmIcdCreateFence(
    _In_ VkDevice Device)
{
    WDDM_ICD_DEVICE *WddmDevice;
    UINT Index;

    EnterCriticalSection(&WddmIcdLock);

    WddmDevice = WddmIcdFindDevice(Device);
    if (WddmDevice == NULL || WddmDevice->FenceCount >= WDDM_ICD_MAX_FENCES)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return 0;
    }

    Index = WddmDevice->FenceCount++;
    WddmDevice->Fences[Index].SyncObject = WDDM_ICD_SIMULATED_FENCE_BASE + Index;
    WddmDevice->Fences[Index].Signaled = 0;

    LeaveCriticalSection(&WddmIcdLock);

    /* The handle of a fence is its index plus one: the zero is not a fence. */
    return (VkFence)(Index + 1);
}

static
VKAPI_ATTR void VKAPI_CALL
WddmIcdDestroyFence(
    _In_ VkDevice Device,
    _In_ VkFence Fence)
{
    WDDM_ICD_DEVICE *WddmDevice;
    UINT64 Index, Other;

    EnterCriticalSection(&WddmIcdLock);

    WddmDevice = WddmIcdFindDevice(Device);
    if (WddmDevice == NULL || Fence == 0)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return;
    }

    Index = (UINT64)Fence - 1;
    if (Index >= WddmDevice->FenceCount)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return;
    }

    for (Other = Index + 1; Other < WddmDevice->FenceCount; Other++)
        WddmDevice->Fences[Other - 1] = WddmDevice->Fences[Other];

    WddmDevice->FenceCount--;

    LeaveCriticalSection(&WddmIcdLock);
}

static
VKAPI_ATTR VkResult VKAPI_CALL
WddmIcdGetFenceInfo(
    _In_ VkDevice Device,
    _In_ VkFence Fence,
    _Out_ WDDM_ICD_FENCE_INFO *pInfo)
{
    WDDM_ICD_DEVICE *WddmDevice;
    UINT64 Index;

    if (pInfo == NULL)
        return VK_ERROR_INITIALIZATION_FAILED;

    EnterCriticalSection(&WddmIcdLock);

    WddmDevice = WddmIcdFindDevice(Device);
    if (WddmDevice == NULL || Fence == 0)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    Index = (UINT64)Fence - 1;
    if (Index >= WddmDevice->FenceCount)
    {
        LeaveCriticalSection(&WddmIcdLock);
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    pInfo->SyncObject = WddmDevice->Fences[Index].SyncObject;
    pInfo->Signaled = WddmDevice->Fences[Index].Signaled;

    LeaveCriticalSection(&WddmIcdLock);

    return VK_SUCCESS;
}

/*
 * The tables of the functions of the extension. The one of the instance has
 * every function of VK_REACTOS_wddm_debug; the one of the physical device
 * only has the functions of that level.
 */
static const WDDM_ICD_FUNCTION WddmIcdInstanceFunctions[] =
{
    { "vkReactosWddmGetAdapterInfo",       (PFN_vkVoidFunction)WddmIcdGetAdapterInfo },
    { "vkReactosWddmGetRecordedCommands",  (PFN_vkVoidFunction)WddmIcdGetRecordedCommands },
    { "vkReactosWddmGetSubmitStats",       (PFN_vkVoidFunction)WddmIcdGetSubmitStats },
    { "vkReactosWddmGetDeviceInfo",        (PFN_vkVoidFunction)WddmIcdGetDeviceInfo },
    { "vkReactosWddmGetFenceInfo",         (PFN_vkVoidFunction)WddmIcdGetFenceInfo },
    { "vkReactosWddmCreateDevice",         (PFN_vkVoidFunction)WddmIcdCreateDevice },
    { "vkReactosWddmDestroyDevice",        (PFN_vkVoidFunction)WddmIcdDestroyDevice },
    { "vkReactosWddmCreateCommandBuffer",  (PFN_vkVoidFunction)WddmIcdCreateCommandBuffer },
    { "vkReactosWddmDestroyCommandBuffer", (PFN_vkVoidFunction)WddmIcdDestroyCommandBuffer },
    { "vkReactosWddmRecordCommand",        (PFN_vkVoidFunction)WddmIcdRecordCommand },
    { "vkReactosWddmSubmit",               (PFN_vkVoidFunction)WddmIcdSubmit },
    { "vkReactosWddmCreateFence",          (PFN_vkVoidFunction)WddmIcdCreateFence },
    { "vkReactosWddmDestroyFence",         (PFN_vkVoidFunction)WddmIcdDestroyFence }
};

static const WDDM_ICD_FUNCTION WddmIcdPhysicalDeviceFunctions[] =
{
    { "vkReactosWddmGetAdapterInfo", (PFN_vkVoidFunction)WddmIcdGetAdapterInfo }
};

static
PFN_vkVoidFunction
WddmIcdLookupFunction(
    _In_ const WDDM_ICD_FUNCTION *Table,
    _In_ UINT Count,
    _In_ const char *Name)
{
    UINT Index;

    for (Index = 0; Index < Count; Index++)
    {
        if (strcmp(Table[Index].Name, Name) == 0)
            return Table[Index].Function;
    }

    return NULL;
}

/*
 * The interface with the loader of Vulkan.
 */

VKAPI_ATTR
VkResult VKAPI_CALL
vk_icdNegotiateLoaderICDInterfaceVersion(
    _Inout_ uint32_t *pVersion)
{
    if (pVersion == NULL)
        return VK_ERROR_INITIALIZATION_FAILED;

    /* The loader proposes the version that it speaks: if it is below the
     * minimum of the ICD, there is no version that both understand. */
    if (*pVersion < WDDM_ICD_MIN_LOADER_INTERFACE_VERSION)
    {
        *pVersion = 0;
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    /* The ICD speaks up to the version 5: if the loader proposes more, the
     * answer is the version that the ICD can do. */
    if (*pVersion > WDDM_ICD_LOADER_INTERFACE_VERSION)
        *pVersion = WDDM_ICD_LOADER_INTERFACE_VERSION;

    return VK_SUCCESS;
}

VKAPI_ATTR
void VKAPI_CALL
vk_icdGetInstanceProcAddr(
    _In_opt_ VkInstance Instance,
    _In_opt_ const char *pName,
    _Out_opt_ PFN_vkVoidFunction *pFunction)
{
    (void)Instance;

    if (pFunction == NULL)
        return;

    *pFunction = NULL;

    if (pName == NULL)
        return;

    *pFunction = WddmIcdLookupFunction(WddmIcdInstanceFunctions,
                                       sizeof(WddmIcdInstanceFunctions) / sizeof(WddmIcdInstanceFunctions[0]),
                                       pName);
}

VKAPI_ATTR
void VKAPI_CALL
vk_icdGetPhysicalDeviceProcAddr(
    _In_opt_ VkInstance Instance,
    _In_opt_ const char *pName,
    _Out_opt_ PFN_vkVoidFunction *pFunction)
{
    (void)Instance;

    if (pFunction == NULL)
        return;

    *pFunction = NULL;

    if (pName == NULL)
        return;

    *pFunction = WddmIcdLookupFunction(WddmIcdPhysicalDeviceFunctions,
                                       sizeof(WddmIcdPhysicalDeviceFunctions) / sizeof(WddmIcdPhysicalDeviceFunctions[0]),
                                       pName);
}

BOOL WINAPI
DllMain(
    HINSTANCE Instance,
    DWORD Reason,
    LPVOID Reserved)
{
    (void)Reserved;

    switch (Reason)
    {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(Instance);
            InitializeCriticalSection(&WddmIcdLock);
            break;

        case DLL_PROCESS_DETACH:
            DeleteCriticalSection(&WddmIcdLock);
            break;
    }

    return TRUE;
}
