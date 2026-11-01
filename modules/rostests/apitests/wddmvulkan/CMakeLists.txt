list(APPEND SOURCE
    testlist.c
    wddmvulkan.c)

add_executable(wddmvulkan_apitest
    ${SOURCE})

target_link_libraries(wddmvulkan_apitest wine ${PSEH_LIB} wddm_vulkan)
set_module_type(wddmvulkan_apitest win32cui)
add_importlibs(wddmvulkan_apitest msvcrt kernel32 ntdll)
add_rostests_file(TARGET wddmvulkan_apitest)
