/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for the Vulkan ICD over WDDM (R7)
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <ndk/umtypes.h>
#include <ntstatus.h>
#include <string.h>
#include <reactos/rddm/wddm_icd.h>
#include <reactos/rddm/wddm_vulkan.h>

/*
 * The ICD de Vulkan sobre WDDM (dll/vulkan/wddm_icd): the three functions of
 * the loader interface (version 5) and the extension VK_REACTOS_wddm_debug.
 *
 * The test loads the DLL of the test tree (suppl/wddm_icd.dll) the same way
 * that the loader of Vulkan loads an ICD: with LoadLibrary and GetProcAddress.
 */

static HMODULE WddmIcdModule;
static PFN_vk_icdNegotiateLoaderICDInterfaceVersion WddmIcdNegotiate;
static PFN_vk_icdGetInstanceProcAddr WddmIcdGetInstanceProcAddr;
static PFN_vk_icdGetPhysicalDeviceProcAddr WddmIcdGetPhysicalDeviceProcAddr;

static
PFN_vkVoidFunction
WddmIcdLookup(
    _In_ const char *Name)
{
    PFN_vkVoidFunction Function = NULL;

    WddmIcdGetInstanceProcAddr(NULL, Name, &Function);

    return Function;
}

static
BOOL
WddmIcdLoad(void)
{
    WCHAR Path[MAX_PATH];
    WCHAR *Slash;

    if (!GetModuleFileNameW(NULL, Path, MAX_PATH))
    {
        ok(FALSE, "GetModuleFileNameW failed with error %lu\n", GetLastError());
        return FALSE;
    }

    Slash = wcsrchr(Path, L'\\');
    if (Slash == NULL)
    {
        ok(FALSE, "The path of the test has no backslash: %S\n", Path);
        return FALSE;
    }

    Slash[1] = L'\0';
    wcscat(Path, L"suppl\\wddm_icd.dll");

    WddmIcdModule = LoadLibraryW(Path);
    if (WddmIcdModule == NULL)
    {
        ok(FALSE, "LoadLibraryW(%S) failed with error %lu\n", Path, GetLastError());
        return FALSE;
    }

    WddmIcdNegotiate = (PFN_vk_icdNegotiateLoaderICDInterfaceVersion)
        GetProcAddress(WddmIcdModule, "vk_icdNegotiateLoaderICDInterfaceVersion");
    WddmIcdGetInstanceProcAddr = (PFN_vk_icdGetInstanceProcAddr)
        GetProcAddress(WddmIcdModule, "vk_icdGetInstanceProcAddr");
    WddmIcdGetPhysicalDeviceProcAddr = (PFN_vk_icdGetPhysicalDeviceProcAddr)
        GetProcAddress(WddmIcdModule, "vk_icdGetPhysicalDeviceProcAddr");

    ok(WddmIcdNegotiate != NULL, "The ICD does not export vk_icdNegotiateLoaderICDInterfaceVersion\n");
    ok(WddmIcdGetInstanceProcAddr != NULL, "The ICD does not export vk_icdGetInstanceProcAddr\n");
    ok(WddmIcdGetPhysicalDeviceProcAddr != NULL, "The ICD does not export vk_icdGetPhysicalDeviceProcAddr\n");

    return WddmIcdNegotiate != NULL &&
           WddmIcdGetInstanceProcAddr != NULL &&
           WddmIcdGetPhysicalDeviceProcAddr != NULL;
}

static
void
Test_Negotiation(void)
{
    uint32_t Version;
    VkResult Result;

    /* The loader proposes the version that it speaks and the ICD answers it. */
    Version = 3;
    Result = WddmIcdNegotiate(&Version);
    ok(Result == VK_SUCCESS, "The negotiation of the version 3 failed: %d\n", (int)Result);
    ok(Version == 3, "The ICD answered the version %u, expected 3\n", Version);

    Version = 1;
    Result = WddmIcdNegotiate(&Version);
    ok(Result == VK_SUCCESS, "The negotiation of the version 1 failed: %d\n", (int)Result);
    ok(Version == 1, "The ICD answered the version %u, expected 1\n", Version);

    /* A version below the minimum of the ICD has to be rejected. */
    Version = 0;
    Result = WddmIcdNegotiate(&Version);
    ok(Result != VK_SUCCESS, "The negotiation of the version 0 was accepted\n");
    ok(Version == 0, "The ICD answered the version %u, expected 0\n", Version);

    /* The ICD speaks up to the version 5: that is what it answers. */
    Version = 99;
    Result = WddmIcdNegotiate(&Version);
    ok(Result == VK_SUCCESS, "The negotiation of the version 99 failed: %d\n", (int)Result);
    ok(Version == WDDM_ICD_LOADER_INTERFACE_VERSION,
       "The ICD answered the version %u, expected %u\n",
       Version, (unsigned)WDDM_ICD_LOADER_INTERFACE_VERSION);
}

static
void
Test_FunctionLookup(void)
{
    static const char *ExtensionFunctions[] =
    {
        "vkReactosWddmGetRecordedCommands",
        "vkReactosWddmGetSubmitStats",
        "vkReactosWddmGetDeviceInfo",
        "vkReactosWddmGetFenceInfo",
        "vkReactosWddmGetAdapterInfo",
        "vkReactosWddmCreateDevice",
        "vkReactosWddmDestroyDevice",
        "vkReactosWddmCreateCommandBuffer",
        "vkReactosWddmDestroyCommandBuffer",
        "vkReactosWddmRecordCommand",
        "vkReactosWddmSubmit",
        "vkReactosWddmCreateFence",
        "vkReactosWddmDestroyFence"
    };
    PFN_vkVoidFunction Function;
    UINT Index;

    for (Index = 0; Index < sizeof(ExtensionFunctions) / sizeof(ExtensionFunctions[0]); Index++)
    {
        Function = WddmIcdLookup(ExtensionFunctions[Index]);
        ok(Function != NULL, "The function %s was not found\n", ExtensionFunctions[Index]);
    }

    /* The function that does not exist has to come back as NULL. */
    Function = WddmIcdLookup("vkNoSuchFunction");
    ok(Function == NULL, "A function that does not exist was found\n");

    /* The physical device only has the functions of its own level. */
    Function = NULL;
    WddmIcdGetPhysicalDeviceProcAddr(NULL, "vkReactosWddmGetAdapterInfo", &Function);
    ok(Function != NULL, "The adapter info was not found\n");

    Function = NULL;
    WddmIcdGetPhysicalDeviceProcAddr(NULL, "vkReactosWddmGetRecordedCommands", &Function);
    ok(Function == NULL, "A function of the device was found in the physical device\n");
}

static
void
WddmIcdCheckRecord(
    _In_ const char *Name,
    _In_ const WDDM_VULKAN_COMMAND_RECORD *Actual,
    _In_ WDDM_VULKAN_COMMAND_TYPE Type,
    _In_ const VOID *Input,
    _In_ UINT InputSize)
{
    WDDM_VULKAN_COMMAND_RECORD Expected;

    ok(WddmVulkanTranslateCommand(Type, Input, InputSize, &Expected) == STATUS_SUCCESS,
       "The translation of %s failed\n", Name);
    ok(Actual->Type == Expected.Type, "Wrong type for %s: %u\n", Name, Actual->Type);
    ok(Actual->Size == Expected.Size, "Wrong size for %s: %u\n", Name, Actual->Size);
    ok(memcmp(Actual->Argument, Expected.Argument, sizeof(Expected.Argument)) == 0,
       "The arguments of %s are not the ones of the nucleo de traduccion\n", Name);
}

static
void
Test_TranslatedCommands(void)
{
    PFN_vkReactosWddmCreateDevice CreateDevice;
    PFN_vkReactosWddmDestroyDevice DestroyDevice;
    PFN_vkReactosWddmCreateCommandBuffer CreateCommandBuffer;
    PFN_vkReactosWddmDestroyCommandBuffer DestroyCommandBuffer;
    PFN_vkReactosWddmRecordCommand RecordCommand;
    PFN_vkReactosWddmGetRecordedCommands GetRecordedCommands;
    PFN_vkReactosWddmSubmit Submit;
    PFN_vkReactosWddmGetSubmitStats GetSubmitStats;
    PFN_vkReactosWddmGetDeviceInfo GetDeviceInfo;
    PFN_vkReactosWddmCreateFence CreateFence;
    PFN_vkReactosWddmDestroyFence DestroyFence;
    PFN_vkReactosWddmGetFenceInfo GetFenceInfo;
    WDDM_ICD_DEVICE_INFO DeviceInfo;
    WDDM_ICD_SUBMIT_STATS Stats;
    WDDM_ICD_FENCE_INFO FenceInfo;
    WDDM_VULKAN_FILL_BUFFER Fill;
    WDDM_VULKAN_PIPELINE_BARRIER Barrier;
    WDDM_VULKAN_WRITE_TIMESTAMP Timestamp;
    WDDM_VULKAN_COMMAND_RECORD Records[3];
    VkDevice Device;
    VkCommandBuffer CommandBuffer;
    VkFence Fence;
    uint32_t Count;
    VkResult Result;

    CreateDevice = (PFN_vkReactosWddmCreateDevice)WddmIcdLookup("vkReactosWddmCreateDevice");
    DestroyDevice = (PFN_vkReactosWddmDestroyDevice)WddmIcdLookup("vkReactosWddmDestroyDevice");
    CreateCommandBuffer = (PFN_vkReactosWddmCreateCommandBuffer)WddmIcdLookup("vkReactosWddmCreateCommandBuffer");
    DestroyCommandBuffer = (PFN_vkReactosWddmDestroyCommandBuffer)WddmIcdLookup("vkReactosWddmDestroyCommandBuffer");
    RecordCommand = (PFN_vkReactosWddmRecordCommand)WddmIcdLookup("vkReactosWddmRecordCommand");
    GetRecordedCommands = (PFN_vkReactosWddmGetRecordedCommands)WddmIcdLookup("vkReactosWddmGetRecordedCommands");
    Submit = (PFN_vkReactosWddmSubmit)WddmIcdLookup("vkReactosWddmSubmit");
    GetSubmitStats = (PFN_vkReactosWddmGetSubmitStats)WddmIcdLookup("vkReactosWddmGetSubmitStats");
    GetDeviceInfo = (PFN_vkReactosWddmGetDeviceInfo)WddmIcdLookup("vkReactosWddmGetDeviceInfo");
    CreateFence = (PFN_vkReactosWddmCreateFence)WddmIcdLookup("vkReactosWddmCreateFence");
    DestroyFence = (PFN_vkReactosWddmDestroyFence)WddmIcdLookup("vkReactosWddmDestroyFence");
    GetFenceInfo = (PFN_vkReactosWddmGetFenceInfo)WddmIcdLookup("vkReactosWddmGetFenceInfo");

    if (CreateDevice == NULL || DestroyDevice == NULL ||
        CreateCommandBuffer == NULL || DestroyCommandBuffer == NULL ||
        RecordCommand == NULL || GetRecordedCommands == NULL ||
        Submit == NULL || GetSubmitStats == NULL || GetDeviceInfo == NULL ||
        CreateFence == NULL || DestroyFence == NULL || GetFenceInfo == NULL)
    {
        ok(FALSE, "The functions of the extension were not found\n");
        return;
    }

    ZeroMemory(&DeviceInfo, sizeof(DeviceInfo));
    Device = CreateDevice(&DeviceInfo);
    ok(Device != NULL, "The device was not created\n");
    if (Device == NULL)
        return;

    ok(DeviceInfo.Adapter != 0, "The adapter of the device is zero\n");
    ok(DeviceInfo.Device != 0, "The device of the device is zero\n");
    ok(DeviceInfo.Context != 0, "The context of the device is zero\n");

    /* The info of the device has to be the one that the ICD reports. */
    ZeroMemory(&DeviceInfo, sizeof(DeviceInfo));
    Result = GetDeviceInfo(Device, &DeviceInfo);
    ok(Result == VK_SUCCESS, "The info of the device was not read: %d\n", (int)Result);
    ok(DeviceInfo.Adapter != 0, "The adapter of the device is zero\n");
    ok(DeviceInfo.Context != 0, "The context of the device is zero\n");

    CommandBuffer = CreateCommandBuffer(Device);
    ok(CommandBuffer != NULL, "The command buffer was not created\n");
    if (CommandBuffer == NULL)
    {
        DestroyDevice(Device);
        return;
    }

    /* The three commands that the nucleo de traduccion knows. */
    ZeroMemory(&Fill, sizeof(Fill));
    Fill.Buffer = 0x1000;
    Fill.Offset = 0x40;
    Fill.Size = 0x200;
    Fill.Data = 0xAB;

    Result = RecordCommand(Device, CommandBuffer,
                            WDDM_VULKAN_COMMAND_FILL_BUFFER, &Fill, sizeof(Fill));
    ok(Result == VK_SUCCESS, "The command FillBuffer was not recorded: %d\n", (int)Result);

    ZeroMemory(&Barrier, sizeof(Barrier));
    Barrier.SrcStageMask = 0x1;
    Barrier.DstStageMask = 0x2;
    Barrier.AccessMask = 0x4;
    Barrier.DstQueueFamilyIndex = 1;

    Result = RecordCommand(Device, CommandBuffer,
                            WDDM_VULKAN_COMMAND_PIPELINE_BARRIER, &Barrier, sizeof(Barrier));
    ok(Result == VK_SUCCESS, "The command PipelineBarrier was not recorded: %d\n", (int)Result);

    ZeroMemory(&Timestamp, sizeof(Timestamp));
    Timestamp.Buffer = 0x2000;
    Timestamp.Offset = 0x8;
    Timestamp.PipelineStage = 0x10;

    Result = RecordCommand(Device, CommandBuffer,
                            WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP, &Timestamp, sizeof(Timestamp));
    ok(Result == VK_SUCCESS, "The command WriteTimestamp was not recorded: %d\n", (int)Result);

    /* The commands that the ICD has recorded have to be the ones of the nucleo. */
    ZeroMemory(Records, sizeof(Records));
    Count = 3;
    Result = GetRecordedCommands(Device, CommandBuffer, &Count, Records);
    ok(Result == VK_SUCCESS, "The recorded commands were not read: %d\n", (int)Result);
    ok(Count == 3, "The command buffer holds %u commands, expected 3\n", Count);

    WddmIcdCheckRecord("FillBuffer", &Records[0],
                       WDDM_VULKAN_COMMAND_FILL_BUFFER, &Fill, sizeof(Fill));
    WddmIcdCheckRecord("PipelineBarrier", &Records[1],
                       WDDM_VULKAN_COMMAND_PIPELINE_BARRIER, &Barrier, sizeof(Barrier));
    WddmIcdCheckRecord("WriteTimestamp", &Records[2],
                       WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP, &Timestamp, sizeof(Timestamp));

    /* If the caller asks for fewer commands than the buffer holds, it gets
     * VK_INCOMPLETE and the total count. */
    Count = 1;
    Result = GetRecordedCommands(Device, CommandBuffer, &Count, Records);
    ok(Result == VK_INCOMPLETE, "The truncated read did not return VK_INCOMPLETE: %d\n", (int)Result);
    ok(Count == 3, "The truncated read returned the count %u, expected 3\n", Count);

    /* The counters of the submissions. */
    Result = Submit(Device, CommandBuffer);
    ok(Result == VK_SUCCESS, "The submission failed: %d\n", (int)Result);

    ZeroMemory(&Stats, sizeof(Stats));
    Result = GetSubmitStats(Device, &Stats);
    ok(Result == VK_SUCCESS, "The counters were not read: %d\n", (int)Result);
    ok(Stats.SubmitCount == 1, "There were %u submissions, expected 1\n", Stats.SubmitCount);
    ok(Stats.CommandCount == 3, "The last submission had %u commands, expected 3\n", Stats.CommandCount);
    ok(Stats.TotalCommandCount == 3, "There were %u commands in total, expected 3\n", Stats.TotalCommandCount);

    /* The fences. */
    Fence = CreateFence(Device);
    ok(Fence != 0, "The fence was not created\n");

    ZeroMemory(&FenceInfo, sizeof(FenceInfo));
    Result = GetFenceInfo(Device, Fence, &FenceInfo);
    ok(Result == VK_SUCCESS, "The info of the fence was not read: %d\n", (int)Result);
    ok(FenceInfo.SyncObject != 0, "The object of synchronization of the fence is zero\n");
    ok(FenceInfo.Signaled == 0, "The fence is signaled\n");

    DestroyFence(Device, Fence);

    /* The errors: a device that does not exist and a command that the nucleo
     * does not know. */
    Result = RecordCommand(NULL, CommandBuffer,
                            WDDM_VULKAN_COMMAND_FILL_BUFFER, &Fill, sizeof(Fill));
    ok(Result != VK_SUCCESS, "A command was recorded in a device that does not exist\n");

    Result = RecordCommand(Device, CommandBuffer,
                            (WDDM_VULKAN_COMMAND_TYPE)99, &Fill, sizeof(Fill));
    ok(Result != VK_SUCCESS, "A command that the nucleo does not know was recorded\n");

    Count = 3;
    Result = GetRecordedCommands(Device, CommandBuffer, &Count, Records);
    ok(Result == VK_SUCCESS, "The recorded commands were not read: %d\n", (int)Result);
    ok(Count == 3, "The command buffer holds %u commands, expected 3\n", Count);

    DestroyCommandBuffer(Device, CommandBuffer);
    DestroyDevice(Device);
}

START_TEST(WddmIcd)
{
    if (!WddmIcdLoad())
        return;

    Test_Negotiation();
    Test_FunctionLookup();
    Test_TranslatedCommands();

    FreeLibrary(WddmIcdModule);
    WddmIcdModule = NULL;
}
