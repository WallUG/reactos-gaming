
# WDDM headers require the Vista SDK level, the tree defaults to 0x502.
remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(-D_WIN32_WINNT=0x600)

# The KMDOD (display only) miniports need the Win8 WDDM contract: the
# structures that cross the DDI boundary (DXGK_START_INFO, DXGKRNL_INTERFACE)
# have to be the same on both sides.
remove_definitions(-DDXGKDDI_INTERFACE_VERSION=0x1052)
# WDDM 1.3 (0x4002): es la version que anuncia el miniport real de Windows
# (por ejemplo el de NVIDIA). La DXGKRNL_INTERFACE tiene que llevar el
# layout de esa generacion, porque el miniport lee los campos que su
# Version conoce.
add_definitions(-DDXGKDDI_INTERFACE_VERSION=0x4002)

spec2def(dxgkrnl.sys dxgkrnl.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    dxgkrnl.c
    dxgkrnlcb.c
    dxgnvlog.c
    dxgwvidpn.c
    dxgwddm.c
    dxgprobe.c
    dxgsysdisp.c
    dxgsync.c
    dxgalloc.c
    dxgsched.c
    dxgvidpn.c
    dxgpresent.c
    dxgcompositor.c
    wddminterface.c)

add_library(dxgkrnl MODULE
    ${SOURCE}
    dxgkrnl.rc
    ${CMAKE_CURRENT_BINARY_DIR}/dxgkrnl_stubs.c
    ${CMAKE_CURRENT_BINARY_DIR}/dxgkrnl.def)

add_pch(dxgkrnl dxgkrnl.h SOURCE)

set_module_type(dxgkrnl kernelmodedriver)
target_link_libraries(dxgkrnl pseh)
add_importlibs(dxgkrnl ntoskrnl hal)
# Without NO_CAB: the driver has to go into reactos.cab, otherwise it stays
# loose on the CD and is never installed on the target system.
add_cd_file(TARGET dxgkrnl DESTINATION reactos/system32/drivers FOR all)
