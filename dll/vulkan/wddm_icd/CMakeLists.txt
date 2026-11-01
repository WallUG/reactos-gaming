# The ICD de Vulkan sobre WDDM (el segmento R7). It is the module that the
# loader of Vulkan would load: it exports the three functions of the loader
# interface (version 5) and serves the extension VK_REACTOS_wddm_debug.

spec2def(wddm_icd.dll wddm_icd.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    wddm_icd.c)

add_library(wddm_icd MODULE
    ${SOURCE}
    ${CMAKE_CURRENT_BINARY_DIR}/wddm_icd_stubs.c
    ${CMAKE_CURRENT_BINARY_DIR}/wddm_icd.def)

set_module_type(wddm_icd win32dll)
target_link_libraries(wddm_icd wddm_vulkan)
add_importlibs(wddm_icd msvcrt kernel32 ntdll)
add_cd_file(TARGET wddm_icd DESTINATION reactos/system32 FOR all)
