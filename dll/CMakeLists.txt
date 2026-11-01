
add_subdirectory(3rdparty)
add_subdirectory(appcompat)
add_subdirectory(cpl)
add_subdirectory(directx)
add_subdirectory(keyboard)
add_subdirectory(nls)
add_subdirectory(np)
add_subdirectory(ntdll)
add_subdirectory(opengl)
add_subdirectory(shellext)
# The ICD of Vulkan over WDDM is part of the WDDM work, which only exists in
# the builds with the Vista export set (like the dxgkrnl driver).
if(DLL_EXPORT_VERSION GREATER_EQUAL 0x600)
    add_subdirectory(vulkan)
endif()
add_subdirectory(win32)
