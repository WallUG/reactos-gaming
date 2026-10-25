
# WDDM headers require the Vista SDK level, the tree defaults to 0x502.
remove_definitions(-D_WIN32_WINNT=0x502)
add_definitions(-D_WIN32_WINNT=0x600)

spec2def(dxgkrnl.sys dxgkrnl.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    dxgkrnl.c)

add_library(dxgkrnl MODULE
    ${SOURCE}
    dxgkrnl.rc
    ${CMAKE_CURRENT_BINARY_DIR}/dxgkrnl_stubs.c
    ${CMAKE_CURRENT_BINARY_DIR}/dxgkrnl.def)

add_pch(dxgkrnl dxgkrnl.h SOURCE)

set_module_type(dxgkrnl kernelmodedriver)
add_importlibs(dxgkrnl ntoskrnl hal)
# Without NO_CAB: the driver has to go into reactos.cab, otherwise it stays
# loose on the CD and is never installed on the target system.
add_cd_file(TARGET dxgkrnl DESTINATION reactos/system32/drivers FOR all)
