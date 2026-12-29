/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Vulkan: instance, devices, compute, clear and present on a window
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -I dll/win32/vulkan-1/include -o vk64.exe vk.c
 *     -lgdi32 -luser32
 */

#include <windows.h>
#include <stdio.h>
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

static unsigned Tests, Failures;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)
#define must(Call) do { r = (Call); ok(r == VK_SUCCESS, #Call " = %d\n", r); if (r != VK_SUCCESS) return; } while (0)

#define SIZE 128
#define COUNT 1024

#define GLOBAL(F) F(vkCreateInstance) F(vkEnumerateInstanceExtensionProperties) F(vkEnumerateInstanceVersion)
#define INSTANCE(F) \
    F(vkEnumeratePhysicalDevices) F(vkGetPhysicalDeviceProperties) F(vkGetPhysicalDeviceQueueFamilyProperties) \
    F(vkGetPhysicalDeviceMemoryProperties) F(vkCreateDevice) F(vkDestroyInstance) F(vkGetDeviceProcAddr) \
    F(vkCreateWin32SurfaceKHR) F(vkDestroySurfaceKHR) F(vkGetPhysicalDeviceSurfaceSupportKHR) \
    F(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) F(vkGetPhysicalDeviceSurfaceFormatsKHR)
#define DEVICE(F) \
    F(vkGetDeviceQueue) F(vkDestroyDevice) F(vkCreateBuffer) F(vkGetBufferMemoryRequirements) F(vkAllocateMemory) \
    F(vkBindBufferMemory) F(vkMapMemory) F(vkCreateDescriptorSetLayout) F(vkCreatePipelineLayout) \
    F(vkCreateShaderModule) F(vkCreateComputePipelines) F(vkCreateDescriptorPool) F(vkAllocateDescriptorSets) \
    F(vkUpdateDescriptorSets) F(vkCreateCommandPool) F(vkAllocateCommandBuffers) F(vkBeginCommandBuffer) \
    F(vkEndCommandBuffer) F(vkCmdBindPipeline) F(vkCmdBindDescriptorSets) F(vkCmdDispatch) F(vkCreateFence) \
    F(vkQueueSubmit) F(vkWaitForFences) F(vkResetFences) F(vkCreateSwapchainKHR) F(vkDestroySwapchainKHR) \
    F(vkGetSwapchainImagesKHR) F(vkCreateSemaphore) F(vkAcquireNextImageKHR) F(vkQueuePresentKHR) \
    F(vkCmdPipelineBarrier) F(vkCmdClearColorImage) F(vkDeviceWaitIdle) F(vkResetCommandBuffer)

#define DECLARE(Name) static PFN_##Name p_##Name;
GLOBAL(DECLARE) INSTANCE(DECLARE) DEVICE(DECLARE)

/* value[i] = i * i + 7, glslangValidator -V --target-env vulkan1.0 -Os -g0 */
static const uint32_t Compute[] =
{
    0x07230203,0x00010000,0x0008000b,0x00000020,0x00000000,0x00020011,0x00000001,0x0006000b,
    0x00000001,0x4c534c47,0x6474732e,0x3035342e,0x00000000,0x0003000e,0x00000000,0x00000001,
    0x0006000f,0x00000005,0x00000004,0x6e69616d,0x00000000,0x0000000f,0x00060010,0x00000004,
    0x00000011,0x00000010,0x00000001,0x00000001,0x00040047,0x00000007,0x00000006,0x00000004,
    0x00030047,0x00000008,0x00000003,0x00050048,0x00000008,0x00000000,0x00000023,0x00000000,
    0x00040047,0x0000000a,0x00000021,0x00000000,0x00040047,0x0000000a,0x00000022,0x00000000,
    0x00040047,0x0000000f,0x0000000b,0x0000001c,0x00040047,0x0000001f,0x0000000b,0x00000019,
    0x00020013,0x00000002,0x00030021,0x00000003,0x00000002,0x00040015,0x00000006,0x00000020,
    0x00000000,0x0003001d,0x00000007,0x00000006,0x0003001e,0x00000008,0x00000007,0x00040020,
    0x00000009,0x00000002,0x00000008,0x0004003b,0x00000009,0x0000000a,0x00000002,0x00040015,
    0x0000000b,0x00000020,0x00000001,0x0004002b,0x0000000b,0x0000000c,0x00000000,0x00040017,
    0x0000000d,0x00000006,0x00000003,0x00040020,0x0000000e,0x00000001,0x0000000d,0x0004003b,
    0x0000000e,0x0000000f,0x00000001,0x0004002b,0x00000006,0x00000010,0x00000000,0x00040020,
    0x00000011,0x00000001,0x00000006,0x0004002b,0x00000006,0x00000019,0x00000007,0x00040020,
    0x0000001b,0x00000002,0x00000006,0x0004002b,0x00000006,0x0000001d,0x00000010,0x0004002b,
    0x00000006,0x0000001e,0x00000001,0x0006002c,0x0000000d,0x0000001f,0x0000001d,0x0000001e,
    0x0000001e,0x00050036,0x00000002,0x00000004,0x00000000,0x00000003,0x000200f8,0x00000005,
    0x00050041,0x00000011,0x00000012,0x0000000f,0x00000010,0x0004003d,0x00000006,0x00000013,
    0x00000012,0x00050084,0x00000006,0x00000018,0x00000013,0x00000013,0x00050080,0x00000006,
    0x0000001a,0x00000018,0x00000019,0x00060041,0x0000001b,0x0000001c,0x0000000a,0x0000000c,
    0x00000013,0x0003003e,0x0000001c,0x0000001a,0x000100fd,0x00010038
};

static PFN_vkGetInstanceProcAddr GetInstanceProc;
static VkInstance Instance;
static VkPhysicalDevice Physical;
static VkDevice Device;
static VkQueue Queue;
static VkCommandBuffer Commands;
static VkFence Fence;
static uint32_t Family;

static void Submit(VkSemaphore Wait, VkSemaphore Signal)
{
    VkPipelineStageFlags Stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo Info = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    VkResult r;

    Info.commandBufferCount = 1;
    Info.pCommandBuffers = &Commands;
    if (Wait) { Info.waitSemaphoreCount = 1; Info.pWaitSemaphores = &Wait; Info.pWaitDstStageMask = &Stage; }
    if (Signal) { Info.signalSemaphoreCount = 1; Info.pSignalSemaphores = &Signal; }
    must(p_vkQueueSubmit(Queue, 1, &Info, Fence));
    must(p_vkWaitForFences(Device, 1, &Fence, VK_TRUE, 10000000000ull));
    must(p_vkResetFences(Device, 1, &Fence));
}

static void Dispatch(void)
{
    VkBufferCreateInfo BufferInfo = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    VkMemoryAllocateInfo MemoryInfo = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    VkDescriptorSetLayoutBinding Binding = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayoutCreateInfo SetInfo = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    VkPipelineLayoutCreateInfo LayoutInfo = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    VkShaderModuleCreateInfo ModuleInfo = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    VkComputePipelineCreateInfo PipelineInfo = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    VkDescriptorPoolSize PoolSize = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPoolCreateInfo PoolInfo = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    VkDescriptorSetAllocateInfo AllocateInfo = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    VkWriteDescriptorSet Write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    VkCommandBufferBeginInfo Begin = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    const VkMemoryPropertyFlags Wanted = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VkPhysicalDeviceMemoryProperties Memory;
    VkMemoryRequirements Needs;
    VkDescriptorBufferInfo Range = { 0 };
    VkDescriptorSetLayout SetLayout;
    VkPipelineLayout Layout;
    VkShaderModule Module;
    VkPipeline Pipeline;
    VkDescriptorPool Pool;
    VkDescriptorSet Set;
    VkDeviceMemory Block;
    VkBuffer Buffer;
    uint32_t *Data, i, Bad = 0;
    VkResult r;

    BufferInfo.size = COUNT * sizeof(uint32_t);
    BufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    must(p_vkCreateBuffer(Device, &BufferInfo, NULL, &Buffer));
    p_vkGetBufferMemoryRequirements(Device, Buffer, &Needs);
    p_vkGetPhysicalDeviceMemoryProperties(Physical, &Memory);
    for (i = 0; i < Memory.memoryTypeCount; i++)
        if ((Needs.memoryTypeBits & (1u << i)) && (Memory.memoryTypes[i].propertyFlags & Wanted) == Wanted) break;
    ok(i < Memory.memoryTypeCount, "no hay memoria visible\n");
    MemoryInfo.allocationSize = Needs.size;
    MemoryInfo.memoryTypeIndex = i;
    must(p_vkAllocateMemory(Device, &MemoryInfo, NULL, &Block));
    must(p_vkBindBufferMemory(Device, Buffer, Block, 0));
    must(p_vkMapMemory(Device, Block, 0, VK_WHOLE_SIZE, 0, (void **)&Data));
    memset(Data, 0xCC, COUNT * sizeof(uint32_t));

    SetInfo.bindingCount = 1;
    SetInfo.pBindings = &Binding;
    must(p_vkCreateDescriptorSetLayout(Device, &SetInfo, NULL, &SetLayout));
    LayoutInfo.setLayoutCount = 1;
    LayoutInfo.pSetLayouts = &SetLayout;
    must(p_vkCreatePipelineLayout(Device, &LayoutInfo, NULL, &Layout));
    ModuleInfo.codeSize = sizeof(Compute);
    ModuleInfo.pCode = Compute;
    must(p_vkCreateShaderModule(Device, &ModuleInfo, NULL, &Module));
    PipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    PipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    PipelineInfo.stage.module = Module;
    PipelineInfo.stage.pName = "main";
    PipelineInfo.layout = Layout;
    must(p_vkCreateComputePipelines(Device, VK_NULL_HANDLE, 1, &PipelineInfo, NULL, &Pipeline));

    PoolInfo.maxSets = 1;
    PoolInfo.poolSizeCount = 1;
    PoolInfo.pPoolSizes = &PoolSize;
    must(p_vkCreateDescriptorPool(Device, &PoolInfo, NULL, &Pool));
    AllocateInfo.descriptorPool = Pool;
    AllocateInfo.descriptorSetCount = 1;
    AllocateInfo.pSetLayouts = &SetLayout;
    must(p_vkAllocateDescriptorSets(Device, &AllocateInfo, &Set));
    Range.buffer = Buffer;
    Range.range = VK_WHOLE_SIZE;
    Write.dstSet = Set;
    Write.descriptorCount = 1;
    Write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    Write.pBufferInfo = &Range;
    p_vkUpdateDescriptorSets(Device, 1, &Write, 0, NULL);

    must(p_vkBeginCommandBuffer(Commands, &Begin));
    p_vkCmdBindPipeline(Commands, VK_PIPELINE_BIND_POINT_COMPUTE, Pipeline);
    p_vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_COMPUTE, Layout, 0, 1, &Set, 0, NULL);
    p_vkCmdDispatch(Commands, COUNT / 16, 1, 1);
    must(p_vkEndCommandBuffer(Commands));
    Submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    for (i = 0; i < COUNT; i++) Bad += Data[i] != i * i + 7;
    ok(!Bad, "computo: %u valores mal, el primero es %u\n", Bad, Data[0]);
}

static void Barrier(VkImage Image, VkImageLayout From, VkImageLayout To)
{
    VkImageMemoryBarrier Info = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };

    Info.srcAccessMask = From == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT;
    Info.dstAccessMask = From == VK_IMAGE_LAYOUT_UNDEFINED ? VK_ACCESS_TRANSFER_WRITE_BIT : 0;
    Info.oldLayout = From;
    Info.newLayout = To;
    Info.srcQueueFamilyIndex = Info.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    Info.image = Image;
    Info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    Info.subresourceRange.levelCount = Info.subresourceRange.layerCount = 1;
    p_vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
                           0, NULL, 0, NULL, 1, &Info);
}

static void Present(HWND Window, VkSurfaceKHR Surface)
{
    static const struct { float Color[4]; COLORREF Expected; } Frames[] =
        { { { 1, 0, 0, 1 }, RGB(255, 0, 0) }, { { 0, 1, 0, 1 }, RGB(0, 255, 0) }, { { 0, 0, 1, 1 }, RGB(0, 0, 255) } };
    VkSwapchainCreateInfoKHR Info = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    VkSemaphoreCreateInfo SemaphoreInfo = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkCommandBufferBeginInfo Begin = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VkImageSubresourceRange All = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkSemaphore Acquired, Drawn;
    VkSurfaceCapabilitiesKHR Caps;
    VkSurfaceFormatKHR Formats[32];
    VkImage Images[8];
    VkSwapchainKHR Chain;
    VkBool32 Supported = VK_FALSE;
    uint32_t Count = ARRAYSIZE(Formats), Index;
    POINT Point = { 60, 60 };
    HDC Screen = GetDC(NULL);
    DWORD Start;
    VkResult r;
    int i, j;

    must(p_vkGetPhysicalDeviceSurfaceSupportKHR(Physical, Family, Surface, &Supported));
    ok(Supported, "la cola no presenta\n");
    must(p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(Physical, Surface, &Caps));
    ok(Caps.currentExtent.width == SIZE && Caps.currentExtent.height == SIZE, "tamano %ux%u\n",
       Caps.currentExtent.width, Caps.currentExtent.height);
    r = p_vkGetPhysicalDeviceSurfaceFormatsKHR(Physical, Surface, &Count, Formats);
    ok(r >= 0 && Count, "formatos: %d, %u\n", r, Count);
    if (r < 0 || !Count) return;

    Info.surface = Surface;
    Info.minImageCount = max(Caps.minImageCount, 2);
    Info.imageFormat = Formats[0].format;
    Info.imageColorSpace = Formats[0].colorSpace;
    Info.imageExtent = Caps.currentExtent;
    Info.imageArrayLayers = 1;
    Info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    Info.preTransform = Caps.currentTransform;
    Info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    Info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    must(p_vkCreateSwapchainKHR(Device, &Info, NULL, &Chain));
    Count = ARRAYSIZE(Images);
    must(p_vkGetSwapchainImagesKHR(Device, Chain, &Count, Images));
    must(p_vkCreateSemaphore(Device, &SemaphoreInfo, NULL, &Acquired));
    must(p_vkCreateSemaphore(Device, &SemaphoreInfo, NULL, &Drawn));
    ClientToScreen(Window, &Point);

    Start = GetTickCount();
    for (i = 0; i < 60; i++)
    {
        VkPresentInfoKHR PresentInfo = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        VkClearColorValue Color;
        COLORREF Seen = CLR_INVALID;

        memcpy(&Color, Frames[i % 3].Color, sizeof(Color));
        r = p_vkAcquireNextImageKHR(Device, Chain, 5000000000ull, Acquired, VK_NULL_HANDLE, &Index);
        if (r != VK_SUCCESS) { ok(0, "cuadro %d: vkAcquireNextImageKHR = %d\n", i, r); return; }
        p_vkResetCommandBuffer(Commands, 0);
        p_vkBeginCommandBuffer(Commands, &Begin);
        Barrier(Images[Index], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        p_vkCmdClearColorImage(Commands, Images[Index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &Color, 1, &All);
        Barrier(Images[Index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        p_vkEndCommandBuffer(Commands);
        Submit(Acquired, Drawn);
        PresentInfo.waitSemaphoreCount = 1;
        PresentInfo.pWaitSemaphores = &Drawn;
        PresentInfo.swapchainCount = 1;
        PresentInfo.pSwapchains = &Chain;
        PresentInfo.pImageIndices = &Index;
        r = p_vkQueuePresentKHR(Queue, &PresentInfo);
        if (r != VK_SUCCESS) { ok(0, "cuadro %d: vkQueuePresentKHR = %d\n", i, r); return; }
        if (i % 20) continue;
        for (j = 0; j < 40 && Seen != Frames[i % 3].Expected; j++)
        {
            if (j) Sleep(25);
            Seen = GetPixel(Screen, Point.x, Point.y);
        }
        ok(Seen == Frames[i % 3].Expected, "cuadro %d: pantalla %06lx, no %06lx\n", i, Seen, Frames[i % 3].Expected);
    }
    printf("  60 cuadros en %lu ms\n", GetTickCount() - Start);
    p_vkDeviceWaitIdle(Device);
    p_vkDestroySwapchainKHR(Device, Chain, NULL);
    ReleaseDC(NULL, Screen);
}

static void Run(HWND Window)
{
    static const char *InstanceExtensions[] = { "VK_KHR_surface", "VK_KHR_win32_surface" };
    static const char *DeviceExtensions[] = { "VK_KHR_swapchain" };
    static const float Priority = 1;
    VkApplicationInfo Application = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    VkInstanceCreateInfo InstanceInfo = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    VkWin32SurfaceCreateInfoKHR SurfaceInfo = { VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
    VkDeviceQueueCreateInfo QueueInfo = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    VkDeviceCreateInfo DeviceInfo = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    VkCommandPoolCreateInfo PoolInfo = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    VkCommandBufferAllocateInfo CommandInfo = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    VkFenceCreateInfo FenceInfo = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkPhysicalDeviceProperties Properties;
    VkQueueFamilyProperties Families[8];
    VkCommandPool Pool;
    VkSurfaceKHR Surface;
    uint32_t Count = 0, Version = 0;
    VkResult r;

    must(p_vkEnumerateInstanceVersion(&Version));
    must(p_vkEnumerateInstanceExtensionProperties(NULL, &Count, NULL));
    ok(Count >= 2, "%u extensiones de instancia\n", Count);
    Application.apiVersion = VK_API_VERSION_1_1;
    InstanceInfo.pApplicationInfo = &Application;
    InstanceInfo.enabledExtensionCount = ARRAYSIZE(InstanceExtensions);
    InstanceInfo.ppEnabledExtensionNames = InstanceExtensions;
    must(p_vkCreateInstance(&InstanceInfo, NULL, &Instance));

#define LOAD_INSTANCE(Name) p_##Name = (PFN_##Name)GetInstanceProc(Instance, #Name); ok(p_##Name != NULL, "falta " #Name "\n");
    INSTANCE(LOAD_INSTANCE)
    if (Failures) return;

    Count = 1;
    r = p_vkEnumeratePhysicalDevices(Instance, &Count, &Physical);
    ok(r >= 0 && Count == 1, "vkEnumeratePhysicalDevices = %d, %u\n", r, Count);
    if (r < 0 || !Count) return;
    p_vkGetPhysicalDeviceProperties(Physical, &Properties);
    printf("  %s, API %u.%u, cargador %u.%u\n", Properties.deviceName, VK_API_VERSION_MAJOR(Properties.apiVersion),
           VK_API_VERSION_MINOR(Properties.apiVersion), VK_API_VERSION_MAJOR(Version), VK_API_VERSION_MINOR(Version));
    Count = ARRAYSIZE(Families);
    p_vkGetPhysicalDeviceQueueFamilyProperties(Physical, &Count, Families);
    for (Family = 0; Family < Count; Family++)
        if ((Families[Family].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) break;
    ok(Family < Count, "no hay cola de graficos y computo\n");
    if (Family == Count) return;

    QueueInfo.queueFamilyIndex = Family;
    QueueInfo.queueCount = 1;
    QueueInfo.pQueuePriorities = &Priority;
    DeviceInfo.queueCreateInfoCount = 1;
    DeviceInfo.pQueueCreateInfos = &QueueInfo;
    DeviceInfo.enabledExtensionCount = ARRAYSIZE(DeviceExtensions);
    DeviceInfo.ppEnabledExtensionNames = DeviceExtensions;
    must(p_vkCreateDevice(Physical, &DeviceInfo, NULL, &Device));

#define LOAD_DEVICE(Name) p_##Name = (PFN_##Name)p_vkGetDeviceProcAddr(Device, #Name); ok(p_##Name != NULL, "falta " #Name "\n");
    DEVICE(LOAD_DEVICE)
    if (Failures) return;

    p_vkGetDeviceQueue(Device, Family, 0, &Queue);
    PoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    PoolInfo.queueFamilyIndex = Family;
    must(p_vkCreateCommandPool(Device, &PoolInfo, NULL, &Pool));
    CommandInfo.commandPool = Pool;
    CommandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    CommandInfo.commandBufferCount = 1;
    must(p_vkAllocateCommandBuffers(Device, &CommandInfo, &Commands));
    must(p_vkCreateFence(Device, &FenceInfo, NULL, &Fence));

    Dispatch();

    SurfaceInfo.hinstance = GetModuleHandleA(NULL);
    SurfaceInfo.hwnd = Window;
    must(p_vkCreateWin32SurfaceKHR(Instance, &SurfaceInfo, NULL, &Surface));
    Present(Window, Surface);
    p_vkDestroySurfaceKHR(Instance, Surface, NULL);
    p_vkDestroyDevice(Device, NULL);
    p_vkDestroyInstance(Instance, NULL);
}

int main(void)
{
    HMODULE Module = LoadLibraryA("vulkan-1.dll");
    HWND Window;
    MSG Message;

    ok(Module != NULL, "vulkan-1.dll: error %lu\n", GetLastError());
    if (Module)
    {
        GetInstanceProc = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(Module, "vkGetInstanceProcAddr");
        ok(GetInstanceProc != NULL, "falta vkGetInstanceProcAddr\n");
    }
    if (GetInstanceProc)
    {
#define LOAD_GLOBAL(Name) p_##Name = (PFN_##Name)GetInstanceProc(NULL, #Name); ok(p_##Name != NULL, "falta " #Name "\n");
        GLOBAL(LOAD_GLOBAL)
        Window = CreateWindowA("STATIC", "vk", WS_POPUP | WS_VISIBLE, 40, 40, SIZE, SIZE, NULL, NULL, NULL, NULL);
        SetWindowPos(Window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        while (PeekMessageA(&Message, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&Message);
        if (!Failures) Run(Window);
    }
    printf("vk: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
