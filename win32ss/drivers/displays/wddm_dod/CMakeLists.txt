# WDDM headers require the Vista SDK level, the tree defaults to 0x502.
remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(-D_WIN32_WINNT=0x600)

# The KMDOD (display only) route needs the Win8 WDDM contract, and the
# structures that cross the DDI boundary have to match the ones of dxgkrnl.
remove_definitions(-DDXGKDDI_INTERFACE_VERSION=0x1052)
# La misma version que dxgkrnl (E6.30): las estructuras que cruzan la
# frontera del DDI tienen que coincidir en las dos caras.
add_definitions(-DDXGKDDI_INTERFACE_VERSION=0x4002)

list(APPEND SOURCE
    wddm_dod.c)

add_library(wddm_dod MODULE
    ${SOURCE}
    wddm_dod.rc)

set_module_type(wddm_dod kernelmodedriver)
# hal: el bus PCI se lee con HalGetBusDataByOffset/HalSetBusDataByOffset (E6.27).
add_importlibs(wddm_dod ntoskrnl hal)
target_link_libraries(wddm_dod displib)
add_cd_file(TARGET wddm_dod DESTINATION reactos/system32/drivers FOR all)
