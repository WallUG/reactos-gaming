; The three functions that the loader of Vulkan looks up in the module of an
; ICD (the interface of the loader, version 5). The extension
; VK_REACTOS_wddm_debug is not exported by name: the loader finds it through
; vk_icdGetInstanceProcAddr, which is how it works in Windows.

@ stdcall vk_icdNegotiateLoaderICDInterfaceVersion(ptr)
@ stdcall vk_icdGetInstanceProcAddr(long str ptr)
@ stdcall vk_icdGetPhysicalDeviceProcAddr(long str ptr)
